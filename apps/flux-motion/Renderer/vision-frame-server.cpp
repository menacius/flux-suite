#include "vision-frame-server.h"

#if defined(_WIN32)

#include "broadcaster-title-data.h"
#include "title-audio-capture.h"

#include "standalone-editor-host.h"
#include "standalone-obs-graphics-runtime.h"

#include "cache-manager.h"
#include "editor-host-interfaces.h"
#include "effect-extension-catalog.h"
#include "effect-runtime.h"
#include "layer-transform-3d.h"
#include "live-text-cue-utils.h"
#include "obs-title-preview-renderer.h"
#include "title-assets.h"
#include "title-data.h"
#include "title-format.h"
#include "title-localization.h"
#include "title-preview-renderer.h"
#include "title-source.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QEventLoop>
#include <QFileInfo>
#include <QFontDatabase>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QThread>

#include <graphics/graphics.h>
#include <obs.h>

#include <windows.h>

#include <dxgi1_2.h>
#include <fcntl.h>
#include <io.h>
#include <wrl/client.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <thread>

namespace {

constexpr int kVisionProtocol = 1;
constexpr std::size_t kSessions = 12; /* kept, of the clips drawn last */

void send(const QJsonObject &object)
{
    const QByteArray line = QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n';
    std::fwrite(line.constData(), 1, std::size_t(line.size()), stdout);
    std::fflush(stdout);
}

QString text(const std::string &value) { return QString::fromStdString(value); }

std::uint32_t adapter_index(const QString &luid)
{
    const QStringList parts = luid.split(QLatin1Char(':'));
    if (parts.size() != 2)
        return 0;
    const LONG high = LONG(parts[0].toLongLong(nullptr, 16));
    const DWORD low = DWORD(parts[1].toULongLong(nullptr, 16));
    Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))
        return 0;
    for (UINT index = 0;; ++index) {
        Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
        if (factory->EnumAdapters1(index, &adapter) == DXGI_ERROR_NOT_FOUND)
            return 0;
        DXGI_ADAPTER_DESC1 desc{};
        adapter->GetDesc1(&desc);
        if (desc.AdapterLuid.HighPart == high && desc.AdapterLuid.LowPart == low)
            return index;
    }
}

/* Shared memory somebody else made. */
class Mapping {
public:
    ~Mapping() { close(); }
    std::uint8_t *open(const QString &name, std::size_t size)
    {
        if (m_data && name == m_name && size <= m_size)
            return m_data;
        close();
        m_handle = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, reinterpret_cast<const wchar_t *>(name.utf16()));
        if (!m_handle)
            return nullptr;
        m_data = static_cast<std::uint8_t *>(MapViewOfFile(m_handle, FILE_MAP_ALL_ACCESS, 0, 0, size));
        if (!m_data) {
            close();
            return nullptr;
        }
        m_name = name;
        m_size = size;
        return m_data;
    }

private:
    void close()
    {
        if (m_data)
            UnmapViewOfFile(m_data);
        if (m_handle)
            CloseHandle(m_handle);
        m_data = nullptr;
        m_handle = nullptr;
        m_size = 0;
        m_name.clear();
    }
    HANDLE m_handle = nullptr;
    std::uint8_t *m_data = nullptr;
    std::size_t m_size = 0;
    QString m_name;
};

/* Where on its timeline a graphic is, `time` seconds after it came in, when it
 * has to be gone at `until`: a graphic that loops or holds does it for as long
 * as there is room, and its ending finishes exactly then. */
double title_time(const Title &title, double time, double until)
{
    const double length = std::max(0.0, title.duration);
    const bool loops = title.playback_mode == 1, holds = title.playback_mode == 2;
    if (until <= 0 || (!loops && !holds))
        return std::clamp(time, 0.0, length);
    const double begin = std::clamp(loops ? title.loop_start : title.pause_time, 0.0, length);
    const double end = std::clamp(loops ? title.loop_end : title.pause_time, begin, length);
    const double leave = until - (length - end); /* when the ending starts */
    if (time >= leave)
        return std::clamp(end + (time - leave), 0.0, length);
    if (time < begin)
        return std::max(0.0, time);
    const double cycle = end - begin, room = leave - begin;
    if (cycle <= 0.0001)
        return begin;
    /* Whole rounds, a little slower or faster, so that the ending goes on
     * from where the last one stops. */
    const double rounds = std::max(1.0, std::round(room / cycle));
    const double speed = room > cycle * 0.5 ? rounds * cycle / room : 1.0;
    return begin + std::fmod((time - begin) * speed, cycle);
}

class FrameServer {
public:
    ~FrameServer()
    {
        for (auto &[key, clip] : m_clips)
            destroy(clip);
    }

    QJsonObject handle(const QJsonObject &request)
    {
        const QString command = request.value("command").toString();
        QJsonObject answer;
        QString error;
        bool ok = false;
        if (command == QLatin1String("describe"))
            ok = describe(request, answer, error);
        else if (command == QLatin1String("frame"))
            ok = frame(request, answer, error);
        else if (command == QLatin1String("close"))
            ok = close(request.value("key").toString());
        else if (command == QLatin1String("audio"))
            ok = audio(request, answer, error);
        else if (command == QLatin1String("templates"))
            ok = templates(answer, error);
        else if (command == QLatin1String("titles"))
            ok = titles(answer);
        else if (command == QLatin1String("export"))
            ok = exportTitle(request, error);
        else
            error = QStringLiteral("Unknown command");
        answer.insert("id", request.value("id"));
        answer.insert("ok", ok);
        if (!ok)
            answer.insert("error", error);
        return answer;
    }

private:
    struct Input {
        Mapping memory;
        gs_texture_t *texture = nullptr;
        std::uint32_t width = 0, height = 0;
        double serial = -1;
    };
    struct Clip {
        QString path, stamp;
        std::shared_ptr<Title> title;
        std::vector<std::string> columns, defaults;
        QJsonObject settings;
        bool portrait = false, applied = false;
        TitleGpuRenderSession *session = nullptr;
        std::uint64_t revision = 0, used = 0;
        Mapping memory;
        std::map<QString, Input> inputs;
        std::vector<fxm::transform3d::CameraPlayback> cameras;
    };

    static QString stamp_of(const QString &path)
    {
        const QFileInfo info(path);
        return QStringLiteral("%1 %2").arg(info.size()).arg(info.lastModified().toMSecsSinceEpoch());
    }

    /* A title of its own from the file: what is done to it stays with it. */
    static std::shared_ptr<Title> import(const QString &path, QString &error)
    {
        std::string message;
        auto title = TitleDataStore::instance().import_title(path.toStdString(), &message, nullptr);
        if (!title) {
            error = message.empty() ? QStringLiteral("The graphic could not be opened.") : text(message);
            return nullptr;
        }
        /* The store does not keep it: each clip has its own. */
        TitleDataStore::instance().delete_title(title->id);
        return title;
    }

    static std::string column_name(const std::vector<std::shared_ptr<Layer>> &exposed, std::size_t column)
    {
        const auto &layer = exposed[column];
        std::string name = layer ? layer->name : std::string();
        if (name.empty() && layer)
            name = layer->type == LayerType::Image
                       ? QFileInfo(text(layer->image_path)).fileName().toStdString()
                       : layer->text_content.substr(0, layer->text_content.find('\n'));
        if (name.empty())
            name = layer && layer->type == LayerType::Image ? "Image" : "Text";
        const fxm::live_text::CueSlot slot = fxm::live_text::cue_slot_at(exposed, column);
        if (slot.valid())
            name = "[" + std::to_string(slot.value + 1) + "] " + fxm::live_text::chart_slot_part_name(slot.part);
        return name;
    }

    static QJsonObject info(const std::shared_ptr<Title> &title)
    {
        QJsonObject out{{"title", text(title->id)},
                        {"name", text(title->name)},
                        {"width", title->width},
                        {"height", title->height},
                        {"duration", title->duration},
                        {"frameRate", title->frame_rate},
                        {"mode", title->playback_mode},
                        {"hasAudio", title_has_audio(*title)},
                        {"portrait", fxm::title_format::has_portrait(*title)}};
        auto copy = std::make_shared<Title>(*title);
        const auto exposed = fxm::live_text::exposed_text_layers(copy);
        QJsonArray fields;
        if (!exposed.empty()) {
            fxm::live_text::normalize_live_text_rows(copy, exposed);
            for (std::size_t c = 0; c < exposed.size(); ++c) {
                const auto &layer = exposed[c];
                const auto &row = copy->live_text_rows.empty() ? std::vector<std::string>() : copy->live_text_rows[0];
                fields.append(QJsonObject{
                    {"id", text(fxm::live_text::cue_column_id(exposed, c))},
                    {"name", text(column_name(exposed, c))},
                    {"kind", layer && layer->type == LayerType::Image ? "image" : "text"},
                    {"value", c < row.size() ? text(row[c]) : QString()}});
            }
        }
        out.insert("fields", fields);
        const QJsonObject meta =
            QJsonDocument::fromJson(
                QByteArray::fromBase64(QByteArray::fromStdString(BroadcasterTitleData::title_meta(*title))))
                .object();
        out.insert("cameras", meta.value("cameras"));
        out.insert("places", meta.value("masks"));
        return out;
    }

    bool describe(const QJsonObject &request, QJsonObject &answer, QString &error)
    {
        const auto title = import(request.value("path").toString(), error);
        if (!title)
            return false;
        answer = info(title);
        return true;
    }

    void destroy(Clip &clip)
    {
        if (clip.session)
            title_gpu_render_session_destroy(clip.session);
        clip.session = nullptr;
        obs_enter_graphics();
        for (auto &[place, input] : clip.inputs)
            if (input.texture)
                gs_texture_destroy(input.texture);
        obs_leave_graphics();
        clip.inputs.clear();
    }

    bool close(const QString &key)
    {
        if (const auto found = m_clips.find(key); found != m_clips.end()) {
            destroy(found->second);
            m_clips.erase(found);
        }
        return true;
    }

    /* Puts the clip's texts and pictures in the title. */
    static void apply(Clip &clip, const QJsonObject &settings)
    {
        clip.settings = settings;
        clip.applied = true;
        ++clip.revision;
        if (clip.columns.empty())
            return;
        std::vector<std::string> row = clip.defaults;
        bool any = false;
        for (std::size_t c = 0; c < clip.columns.size(); ++c) {
            const QJsonValue value = settings.value(QStringLiteral("text.") + text(clip.columns[c]));
            if (value.isString()) {
                row[c] = value.toString().toStdString();
                any = true;
            }
        }
        if (!any && clip.revision == 1)
            return; /* as its author left it */
        if (clip.title->live_text_rows.empty())
            clip.title->live_text_rows.emplace_back();
        clip.title->live_text_rows[0] = row;
        title_source_apply_cue_row(clip.title, 0);
    }

    Clip *open(const QJsonObject &request, QString &error)
    {
        const QString key = request.value("key").toString(), path = request.value("path").toString();
        const bool portrait = request.value("portrait").toBool();
        const QString stamp = stamp_of(path);
        Clip &clip = m_clips[key];
        clip.used = ++m_clock;
        if (!clip.title || clip.path != path || clip.stamp != stamp || clip.portrait != portrait) {
            destroy(clip);
            clip.title = import(path, error);
            clip.path = path;
            clip.stamp = stamp;
            clip.portrait = portrait;
            clip.applied = false;
            clip.revision = 0;
            clip.columns.clear();
            clip.defaults.clear();
            if (!clip.title) {
                m_clips.erase(key);
                return nullptr;
            }
            if (portrait)
                fxm::title_format::project_portrait(*clip.title);
            const auto exposed = fxm::live_text::exposed_text_layers(clip.title);
            if (!exposed.empty()) {
                fxm::live_text::normalize_live_text_rows(clip.title, exposed);
                if (!clip.title->live_text_rows.empty())
                    clip.defaults = clip.title->live_text_rows[0];
                clip.defaults.resize(exposed.size());
                for (std::size_t c = 0; c < exposed.size(); ++c)
                    clip.columns.push_back(fxm::live_text::cue_column_id(exposed, c));
            }
            clip.session = title_gpu_render_session_create();
            title_gpu_render_session_set_realtime_output(clip.session, false);
            title_gpu_render_session_set_editor_video_decode_client(clip.session, true);
            while (m_clips.size() > kSessions) {
                auto oldest = m_clips.begin();
                for (auto it = m_clips.begin(); it != m_clips.end(); ++it)
                    if (it->second.used < oldest->second.used)
                        oldest = it;
                destroy(oldest->second);
                m_clips.erase(oldest);
            }
        }
        const QJsonObject settings = request.value("settings").toObject();
        if (!clip.applied || settings != clip.settings)
            apply(clip, settings);
        return &clip;
    }

    /* The camera the clip chose, and where it is in its move. */
    static void set_camera(Clip &clip, double time)
    {
        const std::string id = clip.settings.value("camera").toString().toStdString();
        const auto camera = std::find_if(clip.title->cameras.begin(), clip.title->cameras.end(),
                                         [&](const TitleCamera &c) { return c.id == id; });
        const bool chosen = !id.empty() && camera != clip.title->cameras.end();
        title_gpu_render_session_set_camera_override(clip.session, chosen ? id : std::string());
        std::vector<fxm::transform3d::CameraPlayback> cameras;
        if (chosen) {
            fxm::transform3d::CameraPlayback play;
            play.camera_id = id;
            const QJsonArray all =
                QJsonDocument::fromJson(QByteArray::fromBase64(QByteArray::fromStdString(
                                            BroadcasterTitleData::title_meta(*clip.title))))
                    .object()
                    .value("cameras")
                    .toArray();
            double begin = 0, end = 0;
            for (const QJsonValue &one : all)
                if (one.toObject().value("id").toString().toStdString() == id) {
                    begin = one.toObject().value("begin").toDouble();
                    end = one.toObject().value("end").toDouble();
                }
            play.timed = end > begin;
            const bool moves = clip.settings.value("move").toString(QStringLiteral("1")) != QLatin1String("0");
            play.time = moves ? std::clamp(begin + time, begin, end) : begin;
            const auto field = [&](const char *name, float otherwise) {
                const QString value =
                    clip.settings.value(QStringLiteral("cam.") + text(id) + QLatin1Char('.') + QLatin1String(name))
                        .toString();
                return value.isEmpty() ? otherwise : value.toFloat();
            };
            play.right = field("right", 0);
            play.up = field("up", 0);
            play.forward = field("forward", 0);
            play.pan = field("pan", 0);
            play.tilt = field("tilt", 0);
            play.zoom = field("zoom", 1);
            play.blur = field("blur", 1);
            play.focus = field("focus", 0);
            cameras.push_back(play);
        }
        if (cameras != clip.cameras) {
            clip.cameras = std::move(cameras);
            title_gpu_render_session_camera_moved(clip.session);
        }
    }

    /* The pictures the clip shows in its masks and screens. */
    static std::vector<TitleSceneInput> inputs(Clip &clip, const QJsonArray &asked)
    {
        std::vector<TitleSceneInput> out;
        std::map<QString, bool> kept;
        for (const QJsonValue &value : asked) {
            const QJsonObject one = value.toObject();
            const QString place = one.value("place").toString();
            const std::uint32_t width = std::uint32_t(one.value("width").toInt());
            const std::uint32_t height = std::uint32_t(one.value("height").toInt());
            if (!width || !height || width > 16384 || height > 16384)
                continue;
            Input &input = clip.inputs[place];
            const double serial = one.value("serial").toDouble();
            if (serial != input.serial || !input.texture) {
                const std::uint8_t *data =
                    input.memory.open(one.value("shm").toString(), std::size_t(width) * height * 4);
                if (!data)
                    continue;
                if (input.texture && (input.width != width || input.height != height)) {
                    gs_texture_destroy(input.texture);
                    input.texture = nullptr;
                }
                if (!input.texture)
                    input.texture = gs_texture_create(width, height, GS_BGRA, 1, nullptr, GS_DYNAMIC);
                if (!input.texture)
                    continue;
                gs_texture_set_image(input.texture, data, width * 4, false);
                input.width = width;
                input.height = height;
                input.serial = serial;
            }
            kept[place] = true;
            out.push_back({place.toStdString(), input.texture});
        }
        for (auto it = clip.inputs.begin(); it != clip.inputs.end();) {
            if (kept.count(it->first)) {
                ++it;
                continue;
            }
            if (it->second.texture)
                gs_texture_destroy(it->second.texture);
            it = clip.inputs.erase(it);
        }
        return out;
    }

    bool frame(const QJsonObject &request, QJsonObject &answer, QString &error)
    {
        Clip *clip = open(request, error);
        if (!clip)
            return false;
        const Title &title = *clip->title;
        const int width = std::max(1, title.width), height = std::max(1, title.height);
        const std::size_t size = std::size_t(width) * std::size_t(height) * 4;
        answer.insert("width", width);
        answer.insert("height", height);
        if (double(size) > request.value("capacity").toDouble()) {
            error = QStringLiteral("size"); /* ask again, with room for it */
            return false;
        }
        std::uint8_t *out = clip->memory.open(request.value("shm").toString(), size);
        if (!out) {
            error = QStringLiteral("The picture's memory could not be opened.");
            return false;
        }
        const double fps = std::clamp(request.value("fps").toDouble(30), 1.0, 240.0);
        const double wanted = request.value("time").toDouble();
        const double time = title_time(title, wanted, request.value("until").toDouble());
        title_gpu_render_session_set_render_request(
            clip->session, {std::uint32_t(width), std::uint32_t(height), 1.0 / fps});
        set_camera(*clip, wanted);
        const fxm::transform3d::ScopedCameraPlayback scope(clip->cameras);
        obs_enter_graphics();
        const std::vector<TitleSceneInput> pictures = inputs(*clip, request.value("inputs").toArray());
        obs_leave_graphics();

        QImage image;
        bool exact = false;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(90);
        while (!exact && std::chrono::steady_clock::now() < deadline) {
            const auto compiling = [&] {
                TitleGpuShaderCompileStatus status;
                return title_gpu_render_session_shader_compile_status(clip->session, status) &&
                       (status.active || status.queued);
            };
            if (!compiling()) {
                title_gpu_render_session_update(clip->session, title, time, clip->revision);
                obs_enter_graphics();
                const bool ready = title_gpu_render_session_set_scene_inputs(clip->session, title, time,
                                                                             clip->revision, pictures);
                obs_leave_graphics();
                image = title_gpu_render_session_readback(clip->session);
                TitleGpuRenderDiagnostics state;
                exact = ready && title_gpu_render_session_get_diagnostics(clip->session, state) && state.valid &&
                        state.has_published_frame && !state.last_draw_deferred && !state.frame_dirty &&
                        !state.state_transaction_pending && !compiling() &&
                        state.published_model_revision == clip->revision &&
                        std::abs(state.last_published_time - time) <= std::max(1e-6, 0.5 / fps) &&
                        image.size() == QSize(width, height);
            }
            if (!exact) {
                QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 2);
                QThread::msleep(2);
            }
        }
        if (!exact) {
            error = QStringLiteral("The graphic could not be drawn.");
            return false;
        }
        if (image.format() != QImage::Format_ARGB32_Premultiplied)
            image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        const std::size_t row = std::size_t(width) * 4;
        for (int y = 0; y < height; ++y)
            std::memcpy(out + std::size_t(y) * row, image.constScanLine(y), row);
        return true;
    }

    bool audio(const QJsonObject &request, QJsonObject &answer, QString &error)
    {
        const auto title = import(request.value("path").toString(), error);
        if (!title)
            return false;
        const bool sound = title_has_audio(*title);
        answer.insert("sound", sound);
        if (!sound)
            return true;
        constexpr std::uint32_t rate = 48000;
        const std::uint64_t frames = std::uint64_t(std::ceil(title->duration * rate));
        std::vector<float> pcm, out;
        if (!capture_title_audio(title, 0, frames, rate, std::chrono::seconds(120), pcm)) {
            error = QStringLiteral("The graphic's sound could not be read.");
            return false;
        }
        const double until = request.value("until").toDouble();
        if (title->playback_mode == 0 || until <= 0) {
            out = std::move(pcm);
        } else {
            /* As the picture goes: in, around, out. */
            const std::uint64_t count = std::uint64_t(std::ceil(std::min(until, 6.0 * 3600) * rate));
            out.resize(std::size_t(count) * 2);
            for (std::uint64_t i = 0; i < count; ++i) {
                const double at = title_time(*title, double(i) / rate, until);
                /* A graphic that holds is silent while it does. */
                const bool still = title->playback_mode == 2 && i &&
                                   at == title_time(*title, double(i - 1) / rate, until);
                const std::uint64_t from = std::min<std::uint64_t>(frames - 1, std::uint64_t(std::llround(at * rate)));
                for (std::size_t c = 0; c < 2 && !still && frames; ++c)
                    out[std::size_t(i) * 2 + c] = pcm[std::size_t(from) * 2 + c];
            }
        }
        return write_float_wav(request.value("out").toString(), rate, out, &error);
    }

    bool templates(QJsonObject &answer, QString &error)
    {
        if (!m_data)
            m_data = std::make_unique<BroadcasterTitleData>(BroadcasterTitleData::Hooks{});
        const auto result = m_data->handle("templates-list", {});
        if (!result || !result->first) {
            error = QStringLiteral("The template library could not be read.");
            return false;
        }
        std::string payload = result->second;
        if (payload.rfind("json:", 0) == 0)
            payload = QByteArray::fromBase64(QByteArray::fromStdString(payload.substr(5))).toStdString();
        const QJsonObject list = QJsonDocument::fromJson(QByteArray::fromStdString(payload)).object();
        answer.insert("root", list.value("root"));
        answer.insert("entries", list.value("entries"));
        return true;
    }

    bool titles(QJsonObject &answer)
    {
        TitleDataStore::instance().load();
        QJsonArray list;
        for (const auto &title : TitleDataStore::instance().titles())
            if (title)
                list.append(info(title));
        answer.insert("titles", list);
        return true;
    }

    bool exportTitle(const QJsonObject &request, QString &error)
    {
        std::string message;
        if (TitleDataStore::instance().export_title(request.value("title").toString().toStdString(),
                                                    request.value("out").toString().toStdString(), &message))
            return true;
        error = message.empty() ? QStringLiteral("The graphic could not be written.") : text(message);
        return false;
    }

    std::map<QString, Clip> m_clips;
    std::uint64_t m_clock = 0;
    std::unique_ptr<BroadcasterTitleData> m_data;
};

} // namespace

int run_vision_frame_server(const QString &obs_bin_root, const QString &config_root, const QString &project_scope,
                            const QString &data_root, const QString &adapter_luid, bool store)
{
    if (_setmode(_fileno(stdout), _O_BINARY) == -1 || _setmode(_fileno(stdin), _O_BINARY) == -1)
        return 40;
    /* The editor's names: its template library, and in store mode its titles. */
    QCoreApplication::setApplicationName(QStringLiteral("Flux Motion"));
    QTemporaryDir own;
    if (!store && !own.isValid())
        return 3;
    const QString root = store ? config_root : own.path();
    const QString scope = store ? project_scope : QStringLiteral("Flux Vision");
    const QString data = fxm::editor::resolve_standalone_data_root(data_root);
    fxm::editor::StandaloneEditorHost editor_host(nullptr);
    fxm::editor::StandaloneAssetPathProvider asset_paths(data.toStdString());
    fxm::editor::StandaloneHostContextProvider host_context(root.toStdString(), scope.toStdString());
    fxm::editor::StandaloneFrameRateProvider frame_rate;
    fxm::editor::StandaloneLogger logger;
    fxm::editor::StandaloneTranslationProvider translations(data.toStdString());
    fxm::set_logger(&logger);
    fxm::set_host_context_provider(&host_context);
    fxm::set_asset_path_provider(&asset_paths);
    fxm_set_asset_path_provider(&asset_paths);
    fxm_set_translation_provider(&translations);
    fxm::editor_host::set_editor_host(&editor_host);
    fxm::set_frame_rate_provider(&frame_rate);
    TitleDataStore::instance().load();

    int result = 0;
    {
        auto graphics = std::make_unique<fxm::editor::StandaloneObsGraphicsRuntime>(
            obs_bin_root, 1920, 1080, 60, 1, adapter_index(adapter_luid));
        if (!graphics->ready()) {
            std::fprintf(stderr, "%s\n", graphics->error().toUtf8().constData());
            result = 41;
        } else {
            fxm::rendering::set_title_preview_renderer(&fxm::obs_plugin::obs_title_preview_renderer());
            FxmEffectExtensionCatalog::instance().reload();
            QFontDatabase fonts;
            (void)fonts.families();
            (void)builtin_effect_descriptors();
            {
                FrameServer server;
                std::thread reader([&server] {
                    char buffer[8192];
                    std::string line;
                    while (std::fgets(buffer, sizeof(buffer), stdin)) {
                        line += buffer;
                        if (line.back() != '\n')
                            continue;
                        const QJsonObject request =
                            QJsonDocument::fromJson(QByteArray::fromStdString(line)).object();
                        line.clear();
                        QMetaObject::invokeMethod(
                            QCoreApplication::instance(), [&server, request] { send(server.handle(request)); },
                            Qt::QueuedConnection);
                    }
                    /* Flux Vision closed. */
                    QMetaObject::invokeMethod(QCoreApplication::instance(), [] { QCoreApplication::quit(); },
                                              Qt::QueuedConnection);
                });
                reader.detach();
                send({{"event", "ready"}, {"protocol", kVisionProtocol}});
                QCoreApplication::exec();
            }
            release_title_gpu_render_resources();
            CacheManager::instance().shutdownWorker();
            FxmEffectExtensionCatalog::instance().shutdown();
            fxm::rendering::set_title_preview_renderer(nullptr);
        }
    }
    TitleDataStore::instance().shutdownSaveWorker();
    fxm::editor_host::set_editor_host(nullptr);
    fxm::set_asset_path_provider(nullptr);
    fxm::set_host_context_provider(nullptr);
    fxm::set_logger(nullptr);
    std::fflush(stdout);
    own.remove();
    /* The reader may still wait on stdin. */
    _exit(result);
}

#else

int run_vision_frame_server(const QString &, const QString &, const QString &, const QString &, const QString &, bool)
{
    return 40;
}

#endif
