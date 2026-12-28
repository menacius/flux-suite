#include "broadcaster-title-server.h"
#include "broadcaster-title-audio.h"
#include "broadcaster-title-data.h"

#include "standalone-editor-host.h"
#include "standalone-obs-graphics-runtime.h"

#include "cache-manager.h"
#include "live-text-cue-utils.h"
#include "editor-host-interfaces.h"
#include "external-data.h"
#include "external-data-library.h"
#include "external-data-provider.h"
#include "effect-extension-catalog.h"
#include "effect-runtime.h"
#include "obs-title-preview-renderer.h"
#include "title-assets.h"
#include "title-data.h"
#include "title-format.h"
#include "title-localization.h"
#include "title-preview-renderer.h"
#include "title-snapshot.h"
#include "title-source.h"
#include "flux-render/shader-progress.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QDateTime>
#include <QFileInfo>
#include <QFontDatabase>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDir>
#include <QThread>
#include <QTimer>

#include <obs.h>
#include <util/platform.h>
#include <graphics/graphics.h>
#include <graphics/vec4.h>

#if defined(_WIN32)
#include <d3d11_4.h>
#include <dxgi1_2.h>
#include <fcntl.h>
#include <io.h>
#include <wrl/client.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <set>
#include <unordered_map>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)

using Microsoft::WRL::ComPtr;

namespace {

/* 2: store commands (req/done), escaped cue cells, column kinds.
 * 3: data sources, table mappings, variables, templates, persistence and cue
 *    previews (BroadcasterTitleData); "meta" lines in the title list.
 * 4: title source options, broadcaster scenes for Scene Masks, camera
 *    previews; cameras and masks in "meta".
 * 5: "use" (whether a title is shown anywhere in the broadcaster; one that
 *    is not is not drawn).
 * 6: "incremental": rows changed on air come as "rows <id>" ... "rows-end
 *    <id>" for those titles alone, not as "titles-changed" (a whole new
 *    list); thumbnails are made once per screenshot.
 * 7: "camera_plays" in the options (cameras the broadcaster plays and
 *    adjusts); the cameras in "meta" carry their keyframes' range.
 * 8: "attach" takes the key of another source of the title: the new one
 *    joins it where it is in its cue (another camera of a set on air).
 * 9: "gpu" (what the titles cost the GPU, twice a second).
 * 10: "shaders" (how far a first compilation is).
 * 11: a sixth field of "attach", "portrait", draws the title's portrait
 *    design (it follows the cues of the landscape one's source); "portrait"
 *    in "meta"; a fourth field of "preview-image" likewise. */
constexpr int kProtocolVersion = 11;
constexpr int kTextures = 3;

std::vector<std::string> split_tabs(const std::string &line)
{
    std::vector<std::string> fields;
    std::string field;
    std::istringstream stream(line);
    while (std::getline(stream, field, '\t'))
        fields.push_back(field);
    return fields;
}

std::string clean(std::string text)
{
    for (char &c : text)
        if (c == '\t' || c == '\n' || c == '\r')
            c = ' ';
    return text;
}

/* Cue cells keep tabs, line breaks and backslashes as \t, \n, \r and \\. */
std::string escape(const std::string &text)
{
    std::string out;
    out.reserve(text.size());
    for (char c : text) {
        switch (c) {
        case '\\': out += "\\\\"; break;
        case '\t': out += "\\t"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        default: out += c;
        }
    }
    return out;
}

std::string unescape(const std::string &text)
{
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '\\' || i + 1 == text.size()) {
            out += text[i];
            continue;
        }
        const char next = text[++i];
        out += next == 't' ? '\t' : next == 'n' ? '\n' : next == 'r' ? '\r' : next;
    }
    return out;
}

void send_line(const std::string &line)
{
    /* The main thread and the graphics thread both write. */
    static std::mutex mutex;
    std::lock_guard lock(mutex);
    std::fwrite(line.data(), 1, line.size(), stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);
}

/* DXGI index of the adapter with this LUID ("high:low" in hex), the order
 * libobs enumerates in; 0 when it is not found. */
std::uint32_t adapter_index_for_luid(const QString &text)
{
    const QStringList parts = text.split(QLatin1Char(':'));
    if (parts.size() != 2)
        return 0;
    bool okHigh = false, okLow = false;
    const LONG high = LONG(parts[0].toLongLong(&okHigh, 16));
    const DWORD low = DWORD(parts[1].toULongLong(&okLow, 16));
    if (!okHigh || !okLow)
        return 0;
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))
        return 0;
    for (UINT index = 0;; ++index) {
        ComPtr<IDXGIAdapter1> adapter;
        if (factory->EnumAdapters1(index, &adapter) == DXGI_ERROR_NOT_FOUND)
            break;
        DXGI_ADAPTER_DESC1 desc{};
        adapter->GetDesc1(&desc);
        if (desc.AdapterLuid.HighPart == high && desc.AdapterLuid.LowPart == low)
            return index;
    }
    return 0;
}

/* A title's audio, in shared memory for the broadcaster (see
 * broadcaster-title-audio.h). */
struct AudioWriter {
    HANDLE mapping = nullptr;
    fxm::broadcaster::TitleAudioRing *ring = nullptr;
    std::uint64_t framesWritten = 0;

    bool create()
    {
        using namespace fxm::broadcaster;
        const std::uint64_t size = sizeof(TitleAudioRing);
        mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, DWORD(size >> 32),
                                     DWORD(size & 0xffffffffu), nullptr);
        if (!mapping)
            return false;
        void *view = MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, std::size_t(size));
        if (!view) {
            close();
            return false;
        }
        /* The pages start zeroed. */
        ring = static_cast<TitleAudioRing *>(view);
        ring->rate = kTitleAudioRate;
        ring->channels = kTitleAudioChannels;
        ring->capacity = kTitleAudioCapacity;
        ring->chunkCapacity = kTitleAudioChunks;
        ring->version = kTitleAudioVersion;
        ring->magic = kTitleAudioMagic;
        return true;
    }

    void close()
    {
        if (ring)
            UnmapViewOfFile(ring);
        ring = nullptr;
        if (mapping)
            CloseHandle(mapping);
        mapping = nullptr;
    }

    /* The source's audio thread: libobs' output format, planar float. */
    static void capture(void *param, obs_source_t *, const struct audio_data *audio, bool muted)
    {
        using namespace fxm::broadcaster;
        auto *self = static_cast<AudioWriter *>(param);
        TitleAudioRing *ring = self->ring;
        if (!ring || !audio || audio->frames == 0 || !audio->data[0])
            return;
        const auto *left = reinterpret_cast<const float *>(audio->data[0]);
        const auto *right = audio->data[1] ? reinterpret_cast<const float *>(audio->data[1]) : left;
        const std::uint32_t frames = std::min<std::uint32_t>(audio->frames, kTitleAudioCapacity / 2);
        for (std::uint32_t i = 0; i < frames; ++i) {
            const std::size_t at = std::size_t((self->framesWritten + i) % kTitleAudioCapacity) * 2;
            ring->samples[at] = muted ? 0.0f : left[i];
            ring->samples[at + 1] = muted ? 0.0f : right[i];
        }
        const std::uint64_t count = ring->chunkCount.load(std::memory_order_relaxed);
        TitleAudioChunk &chunk = ring->chunks[count % kTitleAudioChunks];
        chunk.firstFrame = self->framesWritten;
        chunk.timeNs = std::int64_t(audio->timestamp);
        chunk.frames = frames;
        self->framesWritten += frames;
        ring->chunkCount.store(count + 1, std::memory_order_release);
    }
};

/* A scene of the broadcaster, for Scene Masks: a libobs source (found by its
 * name) that draws the newest picture of the textures the broadcaster shares. */
struct SceneFeed {
    obs_source_t *source = nullptr;
    std::uint32_t width = 0, height = 0;
    ComPtr<ID3D11Texture2D> shared[kTextures];
    ComPtr<ID3D11Fence> ready;
    gs_texture_t *copy = nullptr;
    std::uint64_t seen = 0;     /* the newest picture when the copy was made */
    std::uint64_t seenTick = 0; /* the tick it was made in */
    int copied = -1;            /* the texture it was made of */
};

/* The broadcaster tick being drawn, in microseconds (graphics thread). */
std::uint64_t drawingTickUs = 0;

/* The texture to show of a feed whose newest finished picture is value: the
 * picture of the tick before the one being drawn. That of this very tick is
 * finished some milliseconds into it, before or after this drawing gets to it,
 * and taking it when it happens to be there repeats and skips pictures. A
 * picture carries its tick (value / 3, microseconds); a broadcaster that only
 * counts them (small values) gets its newest. */
int feed_texture(std::uint64_t value, std::uint64_t tickUs, bool hasPrevious)
{
    constexpr std::uint64_t kSlackUs = 500; /* both sides round the tick */
    const bool ofThisTick = tickUs && value / kTextures + kSlackUs >= tickUs;
    return int((value + (ofThisTick && hasPrevious ? kTextures - 1 : 0)) % kTextures);
}

/* The feed being created, for its source's create callback (main thread). */
SceneFeed *creatingFeed = nullptr;

void register_scene_feed_source()
{
    static obs_source_info info{};
    info.id = "flux_broadcaster_scene";
    info.type = OBS_SOURCE_TYPE_INPUT;
    info.output_flags = OBS_SOURCE_VIDEO;
    info.get_name = [](void *) { return "Flux Broadcaster scene"; };
    info.create = [](obs_data_t *, obs_source_t *) -> void * { return creatingFeed; };
    info.destroy = [](void *) {};
    info.get_width = [](void *data) { return static_cast<SceneFeed *>(data)->width; };
    info.get_height = [](void *data) { return static_cast<SceneFeed *>(data)->height; };
    info.video_render = [](void *data, gs_effect_t *) {
        auto *feed = static_cast<SceneFeed *>(data);
        if (!feed->copy || !feed->ready)
            return;
        const std::uint64_t value = feed->ready->GetCompletedValue();
        if (value == 0 || value == UINT64_MAX)
            return;
        /* Once a tick: every mask and title of a tick shows one picture. */
        const int texture = feed_texture(value, drawingTickUs, feed->seen != 0);
        if ((value != feed->seen || texture != feed->copied) &&
            (!drawingTickUs || drawingTickUs != feed->seenTick)) {
            auto *target = static_cast<ID3D11Texture2D *>(gs_texture_get_obj(feed->copy));
            ComPtr<ID3D11Device> device;
            ComPtr<ID3D11DeviceContext> context;
            if (!target)
                return;
            target->GetDevice(&device);
            device->GetImmediateContext(&context);
            context->CopyResource(target, feed->shared[texture].Get());
            feed->seen = value;
            feed->seenTick = drawingTickUs;
            feed->copied = texture;
        }
        obs_source_draw(feed->copy, 0, 0, 0, 0, false);
    };
    obs_register_source(&info);
}

/* What the titles' frames cost the GPU, from timestamps around each drawing
 * (its ray tracing included: this device waits for that). Graphics thread,
 * but for take(). */
class GpuTimer {
public:
    void start(ID3D11Device *device, ID3D11DeviceContext *context)
    {
        device_ = device;
        context_ = context;
    }

    void stop()
    {
        for (Frame &frame : frames_)
            frame = {};
        context_.Reset();
        device_.Reset();
    }

    void begin_frame()
    {
        current_ = nullptr;
        for (Frame &frame : frames_) {
            if (frame.pending)
                collect(frame);
            if (!frame.pending)
                current_ = &frame;
        }
        if (current_)
            current_->used = 0;
    }

    void begin() { stamp(); }
    void end() { stamp(); }

    void end_frame()
    {
        if (!current_)
            return; /* the GPU is that far behind: this frame is not counted */
        if (current_->used) {
            context_->End(current_->disjoint.Get());
            current_->pending = true;
        } else {
            add(0.0);
        }
        current_ = nullptr;
    }

    /* The average of the frames since the last call, in ms. */
    double take()
    {
        std::lock_guard lock(mutex_);
        const double average = count_ ? total_ / double(count_) : 0.0;
        total_ = 0.0;
        count_ = 0;
        return average;
    }

private:
    struct Frame {
        ComPtr<ID3D11Query> disjoint;
        std::vector<ComPtr<ID3D11Query>> stamps; /* pairs */
        std::size_t used = 0;
        bool pending = false;
    };

    ComPtr<ID3D11Query> query(D3D11_QUERY kind)
    {
        const D3D11_QUERY_DESC desc{kind, 0};
        ComPtr<ID3D11Query> made;
        if (device_)
            device_->CreateQuery(&desc, &made);
        return made;
    }

    void stamp()
    {
        if (!current_)
            return;
        if (!current_->disjoint && !(current_->disjoint = query(D3D11_QUERY_TIMESTAMP_DISJOINT))) {
            current_ = nullptr;
            return;
        }
        if (current_->stamps.size() <= current_->used)
            current_->stamps.push_back(query(D3D11_QUERY_TIMESTAMP));
        ID3D11Query *const at = current_->stamps[current_->used].Get();
        if (!at)
            return;
        if (current_->used == 0)
            context_->Begin(current_->disjoint.Get());
        context_->End(at);
        ++current_->used;
    }

    void collect(Frame &frame)
    {
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT clock{};
        if (context_->GetData(frame.disjoint.Get(), &clock, sizeof(clock), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK)
            return;
        frame.pending = false;
        if (clock.Disjoint || !clock.Frequency)
            return;
        std::uint64_t ticks = 0;
        for (std::size_t i = 0; i + 1 < frame.used; i += 2) {
            std::uint64_t from = 0, to = 0;
            if (context_->GetData(frame.stamps[i].Get(), &from, sizeof(from), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK ||
                context_->GetData(frame.stamps[i + 1].Get(), &to, sizeof(to), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK)
                return;
            ticks += to > from ? to - from : 0;
        }
        add(double(ticks) * 1000.0 / double(clock.Frequency));
    }

    void add(double ms)
    {
        std::lock_guard lock(mutex_);
        total_ += ms;
        ++count_;
    }

    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> context_;
    Frame frames_[6];
    Frame *current_ = nullptr;
    std::mutex mutex_;
    double total_ = 0.0;
    std::uint64_t count_ = 0;
};

struct Attached {
    std::string key;
    std::string options; /* settings JSON, kept for a renewed source */
    AudioWriter audio;
    std::string titleId;
    obs_source_t *source = nullptr;
    gs_texrender_t *texrender = nullptr;
    std::uint32_t width = 0, height = 0;
    ComPtr<ID3D11Texture2D> textures[kTextures];
    HANDLE textureHandles[kTextures] = {};
    ComPtr<ID3D11Fence> ready;
    HANDLE readyHandle = nullptr;
    ComPtr<ID3D11Fence> release;
    std::uint64_t writes = 0;   /* frames written */
    int preparing = 0;          /* first frames held back */
    int loading = 0;            /* frames held back while its set loads */
    std::string join;           /* joins this source before its first frame */
    int joinTicks = 0;
    std::uint64_t values[2] = {}; /* the last two frames' values, newest first */
    std::uint64_t lastTickUs = 0;
    std::string lastStatus;
    /* What keeps its set off the ray tracer, once it has for a second: a fade
     * of a moment is not worth a word. Under mutex_. */
    RayTracingObstacle obstacle;
    std::uint64_t obstacleSince = 0; /* ns; 0 without one */
    std::string lastObstacle;
    int lastState = 0; /* 0 off, 1 on air, 2 outro */
    /* Shown somewhere in the broadcaster (program, preview, a projector, a
     * source preview). One that is not keeps its last frame and is not
     * drawn; it still plays, takes cues and sounds. Under mutex_. */
    bool inUse = true;
    /* The store was reloaded: renew the source once the title is off air. */
    bool stale = false;
    std::string camera; /* of its options; empty: the title's */
    bool portrait = false; /* it draws the title's portrait design */
    /* What it draws with is made: it opens without a wait. */
    bool warm = false;
};

/* The views of a title with a virtual set or several cameras, drawn ahead of
 * time: a camera that is opened, or a set that is cued for the first time,
 * takes one that is ready, whichever camera that stood at. Two for each title,
 * and where the card has room one for each camera that no source shows; the
 * set itself is on the GPU once for them all. Under mutex_. */
struct ViewPool {
    struct View {
        TitleGpuRenderSession *session = nullptr;
        std::string camera;
        bool posed = false;    /* the session has the title and the camera */
        int draws = 0;
        bool ready = false;    /* can be taken */
        bool finished = false; /* its picture gains nothing from more frames */
    };
    std::shared_ptr<const Title> title; /* as it is drawn, at rest */
    double time = 0.0;
    std::vector<std::string> cameras;
    std::string authored; /* the camera of a source without one of its own */
    std::vector<View> views;
    std::uint64_t since = 0; /* when the views were last begun, ns; 0: all are ready */
    std::uint32_t added = 0; /* the tick the last view was */
};

class TitleServer {
public:
    TitleServer(std::uint32_t fps, std::int64_t tick_origin_ns, QString graphics_module)
        : fps_(fps), origin_(tick_origin_ns), module_(std::move(graphics_module)),
          data_(BroadcasterTitleData::Hooks{[this] { store_saved(); },
                                            [this](const std::vector<std::string> &ids) { rows_changed(ids); },
                                            [this](const std::string &id, int row) { cue_title(id, row); },
                                            [this](const std::string &id) { uncue_title(id); }})
    {
        changed_.setSingleShot(true);
        changed_.setInterval(250);
        QObject::connect(&changed_, &QTimer::timeout, [this] { send_changed_rows(); });
    }

    /* Something the broadcaster lists changed on air (mapped rows, variables):
     * at most four times a second, the rows of those titles (or, to a
     * broadcaster before protocol 6, a reload of the whole list). */
    void rows_changed(const std::vector<std::string> &ids)
    {
        dirty_.insert(ids.begin(), ids.end());
        if (!changed_.isActive())
            changed_.start();
    }

    /* Puts libobs' video clock (which ticks the title sources and calls
     * render()) 0.5 ms after the broadcaster's ticks. Its video thread starts
     * its cadence when it starts; a reset first waits for the old thread's
     * next frame, so run that at 1000 fps for a moment (it then stops within
     * a millisecond), reset at the right moment, measure, and correct. No
     * frames are published meanwhile. Main thread. */
    bool align()
    {
        if (!origin_ || !fps_)
            return false;
        const double period = 1e9 / double(fps_);
        /* libobs keeps the pointer, and the shader compiler asks for it later. */
        static QByteArray module;
        module = QDir::toNativeSeparators(module_).toUtf8();
        const QString previous = QDir::currentPath();
        QDir::setCurrent(QFileInfo(module_).absolutePath());
        aligning_ = true;
        const auto reset = [&](std::uint32_t fps) {
            obs_video_info video{};
            obs_get_video_info(&video);
            video.graphics_module = module.constData();
            video.fps_num = fps;
            video.fps_den = 1;
            const int result = obs_reset_video(&video);
            if (result != OBS_VIDEO_SUCCESS)
                std::fprintf(stderr, "[title server] video reset failed (%d)\n", result);
            return result == OBS_VIDEO_SUCCESS;
        };
        double correction = 0.0;
        double error = 0.0;
        bool aligned = false;
        int attempts = 0;
        for (; attempts < 8 && !aligned; ++attempts) {
            if (!reset(1000))
                break;
            QThread::msleep(20);
            const double from = double(os_gettime_ns()) + 20e6 - double(origin_) - kPhaseOffsetNs;
            const double target = double(origin_) + kPhaseOffsetNs + std::ceil(from / period) * period - correction;
            os_sleepto_ns(std::uint64_t(target));
            if (!reset(fps_))
                break;
            QThread::msleep(50);
            error = phase_error_ns();
            aligned = std::abs(error) < 250000.0; /* the frame stays after the tick */
            correction += error;
        }
        aligning_ = false;
        QDir::setCurrent(previous);
        std::fprintf(stderr, "[title server] tick phase %s: %+.3f ms from the target (%d fps, %d attempt(s))\n",
                     aligned ? "aligned" : "NOT aligned", error / 1e6, int(fps_), attempts);
        return aligned;
    }

    /* Every 10 s: libobs' integer-nanosecond frame interval runs a little
     * fast (about 0.15 ms an hour at 60 fps); realign when it has drifted,
     * while no title is on air. */
    void check_phase()
    {
        if (!origin_)
            return;
        const double error = phase_error_ns();
        if (std::abs(error) < 400000.0)
            return;
        {
            std::lock_guard lock(mutex_);
            for (const auto &[key, entry] : attached_)
                if (entry->lastState != 0)
                    return;
        }
        std::fprintf(stderr, "[title server] tick phase drifted %+.3f ms: realigning\n", error / 1e6);
        align();
    }

    void set_grid(std::int64_t origin_ns, std::uint32_t fps)
    {
        {
            std::lock_guard lock(mutex_); /* render() reads them */
            origin_ = origin_ns;
            fps_ = std::max<std::uint32_t>(1, fps);
        }
        align();
    }

    bool start(std::string *error)
    {
        obs_enter_graphics();
        auto *device = static_cast<ID3D11Device *>(gs_get_device_obj());
        if (device) {
            device->QueryInterface(IID_PPV_ARGS(&device_));
            device->GetImmediateContext(&context_);
            if (context_)
                context_.As(&context4_);
        }
        obs_leave_graphics();
        if (!device_ || !context4_) {
            *error = "The graphics device has no shared-fence support (D3D11.4).";
            return false;
        }
        gpu_.start(device_.Get(), context_.Get());
        obs_add_main_render_callback(&TitleServer::render_callback, this);
        return true;
    }

    void stop()
    {
        obs_remove_main_render_callback(&TitleServer::render_callback, this);
        obs_enter_graphics();
        gpu_.stop();
        obs_leave_graphics();
        std::vector<std::string> keys;
        {
            std::lock_guard lock(mutex_);
            for (const auto &[key, value] : attached_)
                keys.push_back(key);
        }
        for (const auto &key : keys)
            detach(key);
        release_dropped();
        obs_enter_graphics();
        gs_texrender_destroy(warm_target_);
        warm_target_ = nullptr;
        obs_leave_graphics();
        for (auto &[name, feed] : feeds_) {
            obs_enter_graphics();
            release_feed(*feed);
            obs_leave_graphics();
            if (feed->source)
                obs_source_release(feed->source);
            feed->source = nullptr;
        }
    }

    void handle(const std::string &line)
    {
        const auto fields = split_tabs(line);
        if (fields.empty())
            return;
        std::fprintf(stderr, "[title server] %.3f command: %s\n", os_gettime_ns() / 1e9, line.c_str());
        const std::string &command = fields[0];
        if (command == "list")
            list();
        else if (command == "attach" && fields.size() >= 4)
            attach(fields[1], fields[2], std::strtoull(fields[3].c_str(), nullptr, 10),
                   fields.size() >= 5 ? fields[4] : std::string(),
                   fields.size() >= 6 && fields[5] == "portrait");
        else if (command == "detach" && fields.size() >= 2)
            detach(fields[1]);
        else if (command == "options" && fields.size() >= 3)
            set_options(fields[1], QByteArray::fromBase64(QByteArray::fromStdString(fields[2])).toStdString());
        else if (command == "scene" && fields.size() >= 8)
            add_scene(fields);
        else if (command == "scene-gone" && fields.size() >= 2)
            remove_scene(fields[1]);
        else if (command == "cue" && fields.size() >= 3) {
            /* Titles with cue rows are cued in the store: on the main thread. */
            const std::string key = fields[1];
            const int row = std::atoi(fields[2].c_str());
            const bool reload = fields.size() >= 4 && fields[3] == "reload";
            QMetaObject::invokeMethod(QCoreApplication::instance(), [this, key, row, reload] { cue_row(key, row, reload); },
                                      Qt::QueuedConnection);
        }
        else if (command == "uncue" && fields.size() >= 2) {
            const std::string key = fields[1];
            QMetaObject::invokeMethod(QCoreApplication::instance(), [this, key] { uncue_row(key); },
                                      Qt::QueuedConnection);
        }
        else if (command == "req" && fields.size() >= 3) {
            /* Store edits from the Graphics dock: on the main thread, like the
             * Flux Motion dock's. */
            QMetaObject::invokeMethod(QCoreApplication::instance(), [this, fields] { store_request(fields); },
                                      Qt::QueuedConnection);
        }
        else if (command == "use" && fields.size() >= 3)
            set_in_use(fields[1], fields[2] == "1");
        else if (command == "raytrace" && fields.size() >= 2)
            title_source_set_ray_tracing(fields[1] == "1");
        else if (command == "reconstruct" && fields.size() >= 2)
            title_source_set_ray_reconstruction(fields[1] == "1");
        else if (command == "upscale" && fields.size() >= 3)
            title_source_set_upscaling(std::atoi(fields[1].c_str()), std::atoi(fields[2].c_str()));
        else if (command == "passes" && fields.size() >= 2)
            title_source_set_ray_passes(std::atoi(fields[1].c_str()));
        else if (command == "incremental" && fields.size() >= 2)
            incremental_ = fields[1] == "1";
        else if (command == "grid" && fields.size() >= 3)
            set_grid(std::strtoll(fields[1].c_str(), nullptr, 10), std::uint32_t(std::strtoul(fields[2].c_str(), nullptr, 10)));
        else if (command == "quit")
            QCoreApplication::quit();
    }

    void set_in_use(const std::string &key, bool inUse)
    {
        std::lock_guard lock(mutex_);
        if (const auto found = attached_.find(key); found != attached_.end())
        {
            found->second->inUse = inUse;
            if (inUse) /* render() says when it is not: after a first frame */
                title_source_set_drawn(found->second->source, true);
        }
    }

    /* Main thread, twice a second: the titles' GPU time per frame. */
    void publish_gpu()
    {
        char line[48];
        std::snprintf(line, sizeof(line), "gpu\t%.3f", gpu_.take());
        if (line != last_gpu_)
            send_line(last_gpu_ = line);
    }

    void publish_shaders()
    {
        const auto shaders = flux::render::ShaderProgress::instance().state();
        const std::string progress = shaders.worth_showing()
            ? "shaders\t" + std::to_string(shaders.done) + "\t" + std::to_string(shaders.total)
            : std::string("shaders\t0\t0");
        if (progress != last_shaders_) {
            send_line(last_shaders_ = progress);
            std::fprintf(stderr, "[title server] %.3f %s\n", os_gettime_ns() / 1e9, progress.c_str());
        }
    }

    /* Main thread, every 50 ms: cue state of every title, when it changed. */
    void publish_status()
    {
        std::vector<std::string> lines;
        std::vector<std::string> renew;
        {
            std::lock_guard lock(mutex_);
            for (auto &[key, title] : attached_) {
                const TitleSourceCueStatus status = title_source_cue_status(title->source);
                if (title->stale && !status.active && !status.pending && title->lastState == 0)
                    renew.push_back(key);
                char remaining[32];
                std::snprintf(remaining, sizeof(remaining), "%.1f", status.remaining_seconds);
                const std::string line = "status\t" + key + "\t" + (status.active ? "1" : "0") + "\t" +
                                         (status.ending ? "1" : "0") + "\t" + (status.pending ? "1" : "0") +
                                         "\t" + remaining + "\t" + (status.changes ? "1" : "0");
                if (line != title->lastStatus) {
                    title->lastStatus = line;
                    lines.push_back(line);
                    std::fprintf(stderr, "[title server] %.3f %s\n", os_gettime_ns() / 1e9, line.c_str());
                }
                const bool blocked = title->obstacle &&
                                     os_gettime_ns() - title->obstacleSince > 1000000000ull;
                const std::string raytracing =
                    "raytracing\t" + key + "\t" + std::to_string(blocked ? int(title->obstacle.reason) : 0) + "\t" +
                    (blocked ? clean(title->obstacle.layer_name) : std::string());
                if (raytracing != title->lastObstacle && (blocked || !title->lastObstacle.empty())) {
                    title->lastObstacle = raytracing;
                    lines.push_back(raytracing);
                    std::fprintf(stderr, "[title server] %.3f %s\n", os_gettime_ns() / 1e9, raytracing.c_str());
                }
            }
        }
        for (const auto &line : lines)
            send_line(line);
        release_dropped();
        for (const std::string &key : renew)
            renew_source(key);
    }

    /* A source created after the store was reloaded renders the reloaded
     * title; one that existed keeps what it had cached. Swap in a new source
     * for the same title, keeping the shared textures and fences. Main
     * thread, with the title off air. */
    void renew_source(const std::string &key)
    {
        std::string titleId;
        std::string options;
        bool portrait = false;
        {
            std::lock_guard lock(mutex_);
            const auto found = attached_.find(key);
            if (found == attached_.end())
                return;
            portrait = found->second->portrait;
            titleId = found->second->titleId;
            options = found->second->options;
        }
        obs_data_t *settings = options.empty() ? nullptr : obs_data_create_from_json(options.c_str());
        if (!settings)
            settings = obs_data_create();
        obs_data_set_string(settings, PROP_TITLE_ID, titleId.c_str());
        if (portrait)
            obs_data_set_string(settings, PROP_TITLE_FORMAT, "portrait");
        const std::string name = "Flux Broadcaster " + key;
        obs_source_t *fresh = obs_source_create("flux_motion_source", name.c_str(), settings, nullptr);
        obs_data_release(settings);
        if (!fresh)
            return;
        obs_source_inc_active(fresh);
        obs_source_inc_showing(fresh);
        obs_source_t *const installed = fresh;
        obs_source_t *old = nullptr;
        AudioWriter *audio = nullptr;
        obs_enter_graphics();
        {
            std::lock_guard lock(mutex_);
            const auto found = attached_.find(key);
            if (found != attached_.end()) {
                old = found->second->source;
                audio = &found->second->audio;
                found->second->source = fresh;
                found->second->stale = false;
                found->second->lastStatus.clear();
                found->second->warm = false;
                fresh = nullptr;
            }
        }
        obs_leave_graphics();
        /* The writer has one source at a time: the old one stops first. */
        if (audio && audio->ring) {
            if (old)
                obs_source_remove_audio_capture_callback(old, &AudioWriter::capture, audio);
            obs_source_add_audio_capture_callback(installed, &AudioWriter::capture, audio);
        }
        for (obs_source_t *source : {old, fresh}) {
            if (!source)
                continue;
            obs_source_dec_showing(source);
            obs_source_dec_active(source);
            obs_source_release(source);
        }
        std::fprintf(stderr, "[title server] %.3f %s: renewed for the reloaded store\n", os_gettime_ns() / 1e9,
                     key.c_str());
    }

    /* The Flux Motion editor saves the store in its own process: notice when
     * the file changes, reload it, and tell the broadcaster. Titles whose
     * size changed are dropped with "detached", so the broadcaster attaches
     * them again at the new size. Main thread.
     *
     * The check reads only the file's attributes, twice a second: a
     * QFileSystemWatcher on the file opens it on every change in the folder
     * without sharing it for delete, and the editor's atomic save (replace
     * by rename) then fails with access denied. */
    void watch_store()
    {
        store_path_ = QString::fromStdString(TitleDataStore::data_path());
        store_stamp_ = store_stamp();
        QObject::connect(&store_poll_, &QTimer::timeout, [this] { poll_store(); });
        store_poll_.start(500);
        data_.start();
    }

private:
    QString store_stamp() const
    {
        WIN32_FILE_ATTRIBUTE_DATA data{};
        if (!GetFileAttributesExW(reinterpret_cast<const wchar_t *>(store_path_.utf16()), GetFileExInfoStandard,
                                  &data))
            return {};
        return QStringLiteral("%1:%2/%3:%4")
            .arg(data.ftLastWriteTime.dwHighDateTime)
            .arg(data.ftLastWriteTime.dwLowDateTime)
            .arg(data.nFileSizeHigh)
            .arg(data.nFileSizeLow);
    }

    /* Reload once the file has stopped changing for one check. */
    void poll_store()
    {
        const QString stamp = store_stamp();
        if (stamp.isEmpty() || stamp == store_stamp_) {
            pending_stamp_.clear();
            return;
        }
        if (stamp != pending_stamp_) {
            pending_stamp_ = stamp;
            return;
        }
        pending_stamp_.clear();
        store_stamp_ = stamp;
        reload_store();
    }

    void reload_store()
    {
        TitleDataStore::instance().load();
        std::vector<std::string> resized;
        {
            std::lock_guard lock(mutex_);
            for (const auto &[key, entry] : attached_) {
                const std::shared_ptr<Title> title = TitleDataStore::instance().get_title_snapshot(entry->titleId);
                if (title && (drawn_size(*title, entry->portrait) != std::pair(entry->width, entry->height) ||
                              (entry->portrait && !fxm::title_format::has_portrait(*title))))
                    resized.push_back(key);
                else
                    entry->stale = true;
            }
        }
        std::fprintf(stderr, "[title server] %.3f store changed: reloaded, %d title(s) resized\n",
                     os_gettime_ns() / 1e9, int(resized.size()));
        renew_pools();
        for (const std::string &key : resized) {
            detach(key);
            send_line("detached\t" + key + "\tThe title's size changed");
        }
        send_line("titles-changed");
    }

    void set_options(const std::string &key, const std::string &json)
    {
        obs_source_t *source = nullptr;
        {
            std::lock_guard lock(mutex_);
            const auto found = attached_.find(key);
            if (found == attached_.end())
                return;
            found->second->options = json;
            found->second->camera = QJsonDocument::fromJson(QByteArray::fromStdString(json))
                                        .object().value(QLatin1String(PROP_CAMERA_OVERRIDE)).toString().toStdString();
            source = obs_source_get_ref(found->second->source);
        }
        if (!source)
            return;
        if (obs_data_t *settings = obs_data_create_from_json(json.c_str())) {
            obs_source_update(source, settings);
            obs_data_release(settings);
        }
        obs_source_release(source);
    }

    /* scene <name> <width> <height> <tex0> <tex1> <tex2> <ready fence>: the
     * handles are ours (the broadcaster duplicated them into this process).
     * The libobs source of a name is made once and stays: sources with a mask
     * on it keep their reference while its textures change. Main thread. */
    void add_scene(const std::vector<std::string> &fields)
    {
        const std::string &name = fields[1];
        HANDLE handles[kTextures + 1] = {};
        for (int i = 0; i <= kTextures; ++i)
            handles[i] = HANDLE(std::uintptr_t(std::strtoull(fields[std::size_t(4 + i)].c_str(), nullptr, 10)));
        const std::uint32_t width = std::uint32_t(std::strtoul(fields[2].c_str(), nullptr, 10));
        const std::uint32_t height = std::uint32_t(std::strtoul(fields[3].c_str(), nullptr, 10));
        auto &feed = feeds_[name];
        if (!feed)
            feed = std::make_unique<SceneFeed>();
        obs_enter_graphics(); /* the graphics thread draws the feeds */
        release_feed(*feed);
        bool ok = width && height && device_->OpenSharedFence(handles[kTextures], IID_PPV_ARGS(&feed->ready)) == S_OK;
        for (int i = 0; ok && i < kTextures; ++i)
            ok = device_->OpenSharedResource1(handles[i], IID_PPV_ARGS(&feed->shared[i])) == S_OK;
        if (ok)
            feed->copy = gs_texture_create(width, height, GS_RGBA, 1, nullptr, 0);
        feed->width = width;
        feed->height = height;
        obs_leave_graphics();
        for (HANDLE handle : handles)
            if (handle)
                CloseHandle(handle);
        if (!ok || !feed->copy)
            std::fprintf(stderr, "[title server] could not open the scene %s\n", name.c_str());
        if (!feed->source) {
            creatingFeed = feed.get();
            feed->source = obs_source_create("flux_broadcaster_scene", name.c_str(), nullptr, nullptr);
            creatingFeed = nullptr;
        }
    }

    /* The masks on it show nothing until the scene comes back. */
    void remove_scene(const std::string &name)
    {
        const auto found = feeds_.find(name);
        if (found == feeds_.end())
            return;
        obs_enter_graphics();
        release_feed(*found->second);
        obs_leave_graphics();
    }

    /* With the graphics context held. */
    static void release_feed(SceneFeed &feed)
    {
        if (feed.copy)
            gs_texture_destroy(feed.copy);
        feed.copy = nullptr;
        for (auto &texture : feed.shared)
            texture.Reset();
        feed.ready.Reset();
        feed.seen = 0;
        feed.seenTick = 0;
        feed.copied = -1;
    }

    template <typename F> void with_source(const std::string &key, F &&action)
    {
        std::lock_guard lock(mutex_);
        const auto found = attached_.find(key);
        if (found != attached_.end())
            action(found->second->source);
    }

    /* Plays the title shown by `key` out. Titles with cue rows are uncued in
     * the store, as the Flux Motion dock does, so their cue state stays one;
     * others through their source. Main thread. */
    void uncue_row(const std::string &key)
    {
        std::string titleId;
        {
            std::lock_guard lock(mutex_);
            const auto found = attached_.find(key);
            if (found == attached_.end())
                return;
            titleId = found->second->titleId;
        }
        const auto title = TitleDataStore::instance().get_title(titleId);
        if (!title || fxm::live_text::exposed_text_layers(title).empty()) {
            with_source(key, [](obs_source_t *source) { title_source_uncue(source); });
            return;
        }
        uncue_title(titleId);
    }

    void uncue_title(const std::string &titleId)
    {
        const auto title = TitleDataStore::instance().get_title(titleId);
        if (!title || fxm::live_text::exposed_text_layers(title).empty())
            return;
        if (title->current_cue_row < 0 && title->pending_cue_row < 0)
            return;
        title->pending_cue_row = -1;
        title->cue_uncue_requested = true;
        title->cue_persistence_transition = false;
        title->cue_persistent_text_columns.clear();
        ++title->cue_revision;
        TitleDataStore::instance().touch_runtime_change();
    }

    /* Takes cue row `row` (-1: the last one cued) of the title shown by `key` to air, the way the
     * Flux Motion dock and its cue hotkeys do: the row goes into the title
     * itself and its cue revision moves on, which every source of the title
     * follows. In Loop and Pause titles a different row on air plays its out
     * first. Main thread. */
    void cue_row(const std::string &key, int row, bool reload = false)
    {
        std::string titleId;
        {
            std::lock_guard lock(mutex_);
            const auto found = attached_.find(key);
            if (found == attached_.end())
                return;
            titleId = found->second->titleId;
        }
        const auto title = TitleDataStore::instance().get_title(titleId);
        if (!title)
            return;
        if (fxm::live_text::exposed_text_layers(title).empty()) {
            with_source(key, [](obs_source_t *source) { title_source_cue(source, -1); });
            return;
        }
        cue_title(titleId, row, 0, reload);
    }

    /* Sources the title reads that refresh when it is cued, and those that
     * only the variables of the row read, as in the Flux Motion dock. */
    static void refresh_on_cue(const Title &title, int row)
    {
        auto &providers = ExternalDataProviderService::instance();
        const auto refresh = [&providers](const ExternalDataSourceDefinition &source) {
            if (!source.provider.enabled || source.provider.refresh_mode != ExternalDataRefreshMode::RefreshOnCue)
                return;
            providers.configure_source(source);
            providers.connect_source(source.id);
            providers.refresh_source(source.id);
        };
        for (const auto &source : fxm::data_library::referenced_sources(title))
            refresh(source);
        if (row < 0 || row >= int(title.live_text_rows.size()))
            return;
        std::string text;
        for (const std::string &cell : title.live_text_rows[std::size_t(row)])
            text += cell;
        const auto ids = variable_source_ids(text);
        if (ids.empty())
            return;
        for (const auto &source : fxm::data_library::Library::instance().sources())
            if (std::find(ids.begin(), ids.end(), source.id) != ids.end())
                refresh(source);
    }

    void cue_title(const std::string &titleId, int row, int attempt = 0, bool reload = false)
    {
        const auto title = TitleDataStore::instance().get_title(titleId);
        if (!title)
            return;
        const auto exposed = fxm::live_text::exposed_text_layers(title);
        if (exposed.empty())
            return;
        fxm::live_text::normalize_live_text_rows(title, exposed);
        if (row < 0)
            row = std::max(0, title->last_cue_row);
        if (row >= int(title->live_text_rows.size()))
            return;
        CacheManager &cache = CacheManager::instance();
        if (cache.cacheEnabled() && cache.titleCacheability(title) != TitleCacheability::NonCacheable &&
            !cache.prepareLiveCueForPlayback(title, row)) {
            if (attempt < 200) /* 5 s */
                QTimer::singleShot(25, QCoreApplication::instance(),
                                   [this, titleId, row, attempt, reload] { cue_title(titleId, row, attempt + 1, reload); });
            return;
        }
        if (attempt == 0)
            refresh_on_cue(*title, row);
        const bool holds = title->playback_mode == 1 || title->playback_mode == 2;
        /* Background and text persistence, as set in the Graphics dock (and
         * the Flux Motion dock: they share the setting). */
        bool background = false;
        bool text = false;
        BroadcasterTitleData::persistence(&background, &text);
        title->cue_background_persistence = background;
        title->cue_text_persistence = text;
        title->cue_persistence_transition = false;
        title->cue_persistent_text_columns.assign(exposed.size(), false);
        title->cue_uncue_requested = false;
        const int previous = title->current_cue_row >= 0 ? title->current_cue_row : title->pending_cue_row;
        if (reload && holds && title->current_cue_row == row) {
            /* The row hands over to itself, as in the Flux Motion dock: every
             * column goes out and comes back in with the changes, the
             * background staying with Background Persistence. */
            /* With text persistence, the columns whose text did not change
             * stay too. */
            const auto &rows = title->live_text_rows;
            const auto &onAir = cued_values_[titleId];
            for (std::size_t col = 0; text && background && col < exposed.size(); ++col) {
                const auto &target = exposed[col];
                const int at = target && target->exposed_single_value ? 0 : row;
                if (!target || col >= onAir.size() || at >= int(rows.size()) || col >= rows[std::size_t(at)].size())
                    continue;
                title->cue_persistent_text_columns[col] =
                    render_live_text_cue_value(*title, at, *target, rows[std::size_t(at)][col]) == onAir[col];
            }
            title->pending_cue_row = row;
            title->cue_persistence_transition = background;
        } else if (reload && !holds && title->current_cue_row == row) {
            /* Other playback modes start the row again. */
            title_source_apply_cue_row(title, row);
            title->pending_cue_row = -1;
        } else if (background && holds && previous >= 0 && previous != row) {
            /* The background stays; with text persistence, so do the columns
             * that show the same text in both rows. */
            const auto &rows = title->live_text_rows;
            for (std::size_t col = 0; text && col < exposed.size(); ++col) {
                const auto &target = exposed[col];
                if (!target)
                    continue;
                const int from = target->exposed_single_value ? 0 : previous;
                const int to = target->exposed_single_value ? 0 : row;
                if (from >= int(rows.size()) || to >= int(rows.size()) || col >= rows[std::size_t(from)].size() ||
                    col >= rows[std::size_t(to)].size())
                    continue;
                title->cue_persistent_text_columns[col] =
                    render_live_text_cue_value(*title, from, *target, rows[std::size_t(from)][col]) ==
                    render_live_text_cue_value(*title, to, *target, rows[std::size_t(to)][col]);
            }
            title->pending_cue_row = row;
            title->cue_persistence_transition = true;
        } else if (holds && title->current_cue_row >= 0 && title->current_cue_row != row) {
            title->pending_cue_row = row;
        } else {
            title_source_apply_cue_row(title, row);
            title->current_cue_row = row;
            title->pending_cue_row = -1;
        }
        /* What the row shows now, for a later reload to compare with. */
        {
            auto &shown = cued_values_[titleId];
            shown.assign(exposed.size(), std::string());
            for (std::size_t col = 0; col < exposed.size(); ++col) {
                const auto &target = exposed[col];
                const auto &rows = title->live_text_rows;
                const int at = target && target->exposed_single_value ? 0 : row;
                if (target && at < int(rows.size()) && col < rows[std::size_t(at)].size())
                    shown[col] = render_live_text_cue_value(*title, at, *target, rows[std::size_t(at)][col]);
            }
        }
        ++title->cue_revision;
        title->last_cue_row = row;
        TitleDataStore::instance().touch_runtime_change();
    }

    /* Saves an edit made here, without reloading it as if the editor had
     * saved, and tells the broadcaster to list the titles again. */
    void store_saved()
    {
        TitleDataStore::instance().save();
        TitleDataStore::instance().notify_change();
        store_stamp_ = store_stamp();
        pending_stamp_.clear();
        send_line("titles-changed");
    }

    /* Keeps a title's cue state on the same rows after rows moved or went. */
    static void remap_cue_rows(const std::shared_ptr<Title> &title, const std::vector<int> &newIndex)
    {
        const auto map = [&](int &row) {
            if (row >= 0)
                row = row < int(newIndex.size()) ? newIndex[row] : -1;
        };
        map(title->current_cue_row);
        map(title->pending_cue_row);
        map(title->last_cue_row);
        if (title->last_cue_row < 0)
            title->last_cue_row = 0;
    }

    /* req <n> <command> <args>: an edit of the title store from the
     * broadcaster's Graphics dock, the operations of the Flux Motion dock.
     * Answers done <n> <1|0> <result (a new title's id) or message>. Main
     * thread. */
    void store_request(const std::vector<std::string> &fields)
    {
        const std::string &serial = fields[1];
        const std::string &command = fields[2];
        const auto arg = [&](std::size_t index) -> std::string {
            return index + 3 < fields.size() ? fields[index + 3] : std::string();
        };
        const auto argInt = [&](std::size_t index) { return std::atoi(arg(index).c_str()); };
        const auto reply = [&](bool ok, const std::string &text) {
            send_line("done\t" + serial + "\t" + (ok ? "1" : "0") + "\t" + clean(text));
        };
        TitleDataStore &store = TitleDataStore::instance();

        if (const auto handled = data_.handle(command, std::vector<std::string>(fields.begin() + 3, fields.end())))
            return reply(handled->first, handled->second);

        if (command == "new") {
            const auto title = store.create_title(arg(0).empty() ? std::string("New Title") : arg(0));
            if (!title)
                return reply(false, "The title could not be created.");
            store_saved();
            return reply(true, title->id);
        }
        if (command == "import") {
            /* A project holds several titles: each becomes a graphic. */
            std::string error;
            const std::size_t count = store.import_title_count(arg(0));
            std::string first;
            for (std::size_t i = 0; i < count; ++i) {
                std::string failure;
                const auto title = store.import_title(arg(0), &failure, nullptr, count > 1 ? i : static_cast<std::size_t>(-1));
                if (!title) {
                    if (error.empty())
                        error = failure.empty() ? "The file could not be imported." : failure;
                    continue;
                }
                if (first.empty())
                    first = title->id;
            }
            if (first.empty())
                return reply(false, error.empty() ? "The file could not be imported." : error);
            store_saved();
            return reply(true, first);
        }

        const auto title = store.get_title(arg(0));
        if (!title)
            return reply(false, "The title is no longer in Flux Motion.");

        if (command == "camera-previews")
            return reply(true, camera_previews(*title));

        if (command == "duplicate") {
            const auto copy = store.duplicate_title(title->id);
            if (!copy)
                return reply(false, "The title could not be duplicated.");
            store_saved();
            return reply(true, copy->id);
        }
        if (command == "rename") {
            if (arg(1).empty())
                return reply(false, "A title needs a name.");
            store.rename_title(title->id, arg(1));
            store_saved();
            return reply(true, title->id);
        }
        if (command == "details") {
            /* details <id> <base64 JSON {name, description, creator, creationDate}> */
            const QJsonObject d =
                QJsonDocument::fromJson(QByteArray::fromBase64(QByteArray::fromStdString(arg(1)))).object();
            const auto text = [&](const char *key) {
                return d.value(QLatin1String(key)).toString().trimmed().toStdString();
            };
            if (text("name").empty())
                return reply(false, "A title needs a name.");
            store.rename_title(title->id, text("name"));
            title->description = text("description");
            title->creator = text("creator");
            title->creation_date = text("creationDate");
            store_saved();
            return reply(true, title->id);
        }
        if (command == "delete") {
            store.delete_title(title->id);
            store_saved();
            return reply(true, {});
        }
        if (command == "export") {
            std::string error;
            if (!store.export_title(title->id, arg(1), &error))
                return reply(false, error.empty() ? "The title could not be exported." : error);
            return reply(true, arg(1));
        }

        /* Cue rows. */
        const auto exposed = fxm::live_text::exposed_text_layers(title);
        if (exposed.empty())
            return reply(false, "The title has no live text.");
        fxm::live_text::normalize_live_text_rows(title, exposed);
        auto &rows = title->live_text_rows;
        auto &ids = title->live_text_row_ids;
        const int count = int(rows.size());
        const auto identity = [&](int size) {
            std::vector<int> index(std::size_t(std::max(0, size)));
            for (int i = 0; i < size; ++i)
                index[std::size_t(i)] = i;
            return index;
        };

        if (command == "row-add") {
            /* After `row`, a copy of it; at the end, empty, without one. */
            const int from = argInt(1);
            std::vector<std::string> values(exposed.size());
            if (from >= 0 && from < count)
                values = rows[std::size_t(from)];
            values.resize(exposed.size());
            /* "end": the copy goes after the last row, as in the dock. */
            const int at = from >= 0 && from < count && arg(2) != "end" ? from + 1 : count;
            std::vector<int> index = identity(count);
            for (int &i : index)
                if (i >= at)
                    ++i;
            rows.insert(rows.begin() + at, std::move(values));
            if (int(ids.size()) >= at)
                ids.insert(ids.begin() + at, TitleDataStore::make_uuid());
            remap_cue_rows(title, index);
            fxm::live_text::normalize_live_text_rows(title, exposed);
            CacheManager::instance().refreshLiveCueStructure(title);
            store_saved();
            return reply(true, std::to_string(at));
        }
        if (command == "row-delete") {
            const int row = argInt(1);
            if (row < 0 || row >= count)
                return reply(false, "No such row.");
            std::vector<int> index = identity(count);
            for (int i = 0; i < count; ++i)
                index[std::size_t(i)] = i < row ? i : i == row ? -1 : i - 1;
            rows.erase(rows.begin() + row);
            if (row < int(ids.size()))
                ids.erase(ids.begin() + row);
            remap_cue_rows(title, index);
            fxm::live_text::normalize_live_text_rows(title, exposed);
            CacheManager::instance().refreshLiveCueStructure(title);
            store_saved();
            return reply(true, {});
        }
        if (command == "row-move") {
            const int row = argInt(1);
            const int to = row + (argInt(2) < 0 ? -1 : 1);
            if (row < 0 || row >= count || to < 0 || to >= count)
                return reply(false, "The row cannot move further.");
            std::swap(rows[std::size_t(row)], rows[std::size_t(to)]);
            if (std::max(row, to) < int(ids.size()))
                std::swap(ids[std::size_t(row)], ids[std::size_t(to)]);
            std::vector<int> index = identity(count);
            index[std::size_t(row)] = to;
            index[std::size_t(to)] = row;
            remap_cue_rows(title, index);
            CacheManager::instance().refreshLiveCueStructure(title);
            store_saved();
            return reply(true, std::to_string(to));
        }
        if (command == "cell") {
            const int row = argInt(1);
            const int col = argInt(2);
            if (row < 0 || row >= count || col < 0 || col >= int(exposed.size()))
                return reply(false, "No such cell.");
            const std::string value = unescape(arg(3));
            /* A single-value column holds one value for every row. */
            const bool everyRow = exposed[std::size_t(col)] && exposed[std::size_t(col)]->exposed_single_value;
            /* A value typed over one a table mapping wrote keeps the typed
             * value: the cell leaves the table, as in the Flux Motion dock. */
            if (exposed[std::size_t(col)]) {
                const std::string rowId = live_text_row_id(*title, everyRow ? 0 : row);
                const std::string &layerId = exposed[std::size_t(col)]->id;
                const auto state = live_text_cue_cell_state(*title, rowId, layerId);
                if (state == LiveTextCueCellState::ExternalTableManaged)
                    detach_live_text_table_cell(*title, rowId, layerId);
                else if (state == LiveTextCueCellState::ExternalBound)
                    remove_live_text_external_binding(*title, rowId, layerId);
            }
            for (int r = everyRow ? 0 : row; r <= (everyRow ? count - 1 : row); ++r) {
                auto &values = rows[std::size_t(r)];
                values.resize(exposed.size());
                values[std::size_t(col)] = value;
            }
            /* The row on air shows the edit at once, as in the dock. */
            if (title->current_cue_row >= 0 && (everyRow || title->current_cue_row == row)) {
                title_source_apply_cue_row(title, title->current_cue_row);
                /* Every source of the title follows the runtime revision. */
                TitleDataStore::instance().touch_runtime_change();
            }
            CacheManager::instance().refreshLiveCueStructureAsync(title);
            store_saved();
            return reply(true, {});
        }
        if (command == "cell-info" || command == "cell-bind" || command == "cell-detach" || command == "cell-restore") {
            /* A cell's external data, as in the Flux Motion dock's cell menu. */
            const int row = argInt(1);
            const int col = argInt(2);
            if (row < 0 || row >= count || col < 0 || col >= int(exposed.size()) || !exposed[std::size_t(col)])
                return reply(false, "No such cell.");
            const auto &layer = exposed[std::size_t(col)];
            const std::string rowId = live_text_row_id(*title, row);
            const auto state = live_text_cue_cell_state(*title, rowId, layer->id);
            const auto *current = live_text_external_binding_for_cell(*title, rowId, layer->id);
            if (command == "cell-info") {
                const QJsonObject info{
                    {QStringLiteral("state"), state == LiveTextCueCellState::ExternalTableManaged ? QStringLiteral("table")
                                              : state == LiveTextCueCellState::DetachedFromTable  ? QStringLiteral("detached")
                                              : current ? QStringLiteral("bound") : QStringLiteral("authored")},
                    {QStringLiteral("source"), current ? QString::fromStdString(current->binding.source_id) : QString()},
                    {QStringLiteral("field"), current ? QString::fromStdString(current->binding.field_path) : QString()}};
                return reply(true, "json:" + QJsonDocument(info).toJson(QJsonDocument::Compact).toBase64().toStdString());
            }
            if (command == "cell-detach") {
                auto &values = rows[std::size_t(row)];
                values.resize(exposed.size());
                values[std::size_t(col)] = effective_live_text_cue_value(*title, row, *layer, values[std::size_t(col)]);
                if (!detach_live_text_table_cell(*title, rowId, layer->id))
                    return reply(false, "The cell is not filled by a table.");
            } else if (command == "cell-restore") {
                if (!restore_live_text_table_cell(*title, rowId, layer->id))
                    return reply(false, "The cell has no table value to restore.");
                synchronize_live_text_table_bindings(*title);
            } else if (arg(3).empty()) {
                remove_live_text_external_binding(*title, rowId, layer->id);
                synchronize_live_text_table_bindings(*title);
            } else {
                LiveTextExternalBinding cell;
                if (current)
                    cell = *current;
                cell.row_id = rowId;
                cell.layer_id = layer->id;
                cell.binding.source_id = arg(3);
                cell.binding.field_path = arg(4);
                cell.binding.property_path = layer->type == LayerType::Image ? ExternalPropertyPaths::ImagePath
                                                                             : ExternalPropertyPaths::TextContent;
                pin_external_data_field(*title, cell.binding.source_id, cell.binding.field_path);
                set_live_text_external_binding(*title, std::move(cell));
            }
            if (title->current_cue_row >= 0 && title->current_cue_row == row) {
                title_source_apply_cue_row(title, row);
                TitleDataStore::instance().touch_runtime_change();
            }
            CacheManager::instance().refreshLiveCueStructureAsync(title);
            store_saved();
            return reply(true, {});
        }
        if (command == "rows-set") {
            /* rows-set <id> <append 0|1> <base64 JSON: [[cell, ...], ...]> */
            const QJsonDocument doc =
                QJsonDocument::fromJson(QByteArray::fromBase64(QByteArray::fromStdString(arg(2))));
            if (!doc.isArray())
                return reply(false, "The cue rows could not be read.");
            std::vector<std::vector<std::string>> imported;
            for (const QJsonValue &rowValue : doc.array()) {
                std::vector<std::string> values;
                for (const QJsonValue &cell : rowValue.toArray())
                    values.push_back(cell.toVariant().toString().toStdString());
                values.resize(exposed.size());
                imported.push_back(std::move(values));
            }
            if (arg(1) == "1") {
                for (auto &values : imported)
                    rows.push_back(std::move(values));
            } else {
                rows = std::move(imported);
                ids.clear();
                const int last = int(rows.size()) - 1;
                if (title->current_cue_row > last)
                    title->current_cue_row = last;
                if (title->pending_cue_row > last)
                    title->pending_cue_row = last;
                title->last_cue_row = std::clamp(title->last_cue_row, 0, std::max(0, last));
            }
            fxm::live_text::normalize_live_text_rows(title, exposed);
            if (title->current_cue_row >= 0) {
                title_source_apply_cue_row(title, title->current_cue_row);
                TitleDataStore::instance().touch_runtime_change();
            }
            CacheManager::instance().refreshLiveCueStructure(title);
            store_saved();
            return reply(true, std::to_string(rows.size()));
        }
        reply(false, "Unknown command: " + command);
    }

    /* One frame of the title through each of its cameras: the hold frame, or
     * the middle of the timeline, as in the OBS plugin's Cameras dock. */
    static std::string camera_previews(const Title &title)
    {
        QJsonObject result;
        const double time = std::clamp(title.playback_mode == 2 ? title.pause_time : title.duration * 0.5, 0.0,
                                       std::max(0.0, title.duration));
        const double scale = std::clamp(192.0 / std::max(1, title.width), 0.05, 1.0);
        for (const auto &camera : title.cameras) {
            if (!camera.asset_space_owner_id.empty())
                continue;
            Title copy = clone_title_snapshot(title);
            copy.render_camera_override_id = camera.id;
            const QImage image = render_title_to_image_scaled(copy, time, scale);
            QByteArray png;
            QBuffer buffer(&png);
            buffer.open(QIODevice::WriteOnly);
            if (!image.isNull() && image.save(&buffer, "PNG"))
                result.insert(QString::fromStdString(camera.id), QString::fromLatin1(png.toBase64()));
        }
        return "json:" + QJsonDocument(result).toJson(QJsonDocument::Compact).toBase64().toStdString();
    }

    /* Header of an exposed column, as the Flux Motion dock labels it. */
    static std::string column_header(const std::vector<std::shared_ptr<Layer>> &exposed, std::size_t col)
    {
        const auto &layer = exposed[col];
        std::string name = layer ? layer->name : std::string();
        if (name.empty() && layer)
            name = layer->type == LayerType::Image
                ? QFileInfo(QString::fromStdString(layer->image_path)).fileName().toStdString()
                : layer->text_content.substr(0, layer->text_content.find('\n'));
        if (name.empty())
            name = layer && layer->type == LayerType::Image ? "Image" : "Text";
        const fxm::live_text::CueSlot slot = fxm::live_text::cue_slot_at(exposed, col);
        if (slot.valid())
            name = "[" + std::to_string(slot.value + 1) + "] " + fxm::live_text::chart_slot_part_name(slot.part);
        return name;
    }

    /* The cue rows of a title, as the Flux Motion dock lists them: a
     * "columns" line with the exposed layers' headers, then one "row" line
     * per row with its values joined (field 3) and each cell after it.
     * Image cells carry the file name. Worked on a copy: normalizing the
     * row order must not touch the store's title. */
    void send_rows(const std::shared_ptr<Title> &title)
    {
        const auto exposed = fxm::live_text::exposed_text_layers(title);
        if (exposed.empty())
            return;
        std::string columns = "columns\t" + clean(title->id);
        for (std::size_t col = 0; col < exposed.size(); ++col)
            columns += "\t" + clean(column_header(exposed, col));
        send_line(columns);
        std::string kinds = "kinds\t" + clean(title->id);
        for (const auto &layer : exposed)
            kinds += !layer ? "\tt" : layer->type == LayerType::Image ? "\ti" : layer->exposed_single_value ? "\ts" : "\tt";
        send_line(kinds);
        auto copy = std::make_shared<Title>(*title);
        fxm::live_text::normalize_live_text_rows(copy, exposed);
        constexpr std::size_t kMaxRows = 1000;
        const std::size_t count = std::min(copy->live_text_rows.size(), kMaxRows);
        for (std::size_t row = 0; row < count; ++row) {
            std::string label;
            std::string cells;
            const auto &values = copy->live_text_rows[row];
            for (std::size_t col = 0; col < values.size(); ++col) {
                /* What the cell shows: a value a data source gives it, or
                 * the typed one. */
                std::string cell = values[col];
                if (col < exposed.size() && exposed[col])
                    cell = effective_live_text_cue_value(*copy, int(row), *exposed[col], values[col]);
                cells += "\t" + escape(cell);
                if (col < exposed.size() && exposed[col] && exposed[col]->type == LayerType::Image && !cell.empty())
                    cell = QFileInfo(QString::fromStdString(cell)).fileName().toStdString();
                if (cell.empty())
                    continue;
                if (!label.empty())
                    label += "  \xC2\xB7  ";
                label += cell;
            }
            send_line("row\t" + clean(title->id) + "\t" + std::to_string(row) + "\t" + clean(label) + cells);
        }
    }

    /* The title's stored screenshot, as the dock's thumbnail: a small PNG
     * in base64 on a "thumb" line. Nothing when the title has none. Made
     * once per screenshot (decoding a full-size PNG and encoding the small
     * one is the slow part of listing). */
    void send_thumbnail(const std::shared_ptr<Title> &title)
    {
        const std::string &screenshot = title->preview_screenshot_png_base64;
        if (screenshot.empty())
            return;
        const std::size_t hash = std::hash<std::string>{}(screenshot);
        Thumbnail &cached = thumbnails_[title->id];
        if (cached.hash != hash || cached.png.empty()) {
            cached.hash = hash;
            cached.png.clear();
            QImage image;
            if (image.loadFromData(QByteArray::fromBase64(QByteArray::fromStdString(screenshot)), "PNG")) {
                image = image.scaled(QSize(192, 108), Qt::KeepAspectRatio, Qt::SmoothTransformation);
                QByteArray png;
                QBuffer buffer(&png);
                buffer.open(QIODevice::WriteOnly);
                if (image.save(&buffer, "PNG"))
                    cached.png = png.toBase64().toStdString();
            }
        }
        if (!cached.png.empty())
            send_line("thumb\t" + clean(title->id) + "\t" + cached.png);
    }

    /* The changed titles' rows, alone (protocol 6), or a reload. */
    void send_changed_rows()
    {
        std::set<std::string> ids;
        ids.swap(dirty_);
        if (!incremental_) {
            send_line("titles-changed");
            return;
        }
        for (const auto &title : TitleDataStore::instance().titles()) {
            if (!title || !ids.count(title->id))
                continue;
            send_line("rows\t" + clean(title->id));
            send_rows(title);
            send_line("meta\t" + clean(title->id) + "\t" + BroadcasterTitleData::title_meta(*title));
            send_line("rows-end\t" + clean(title->id));
        }
    }

    void list()
    {
        for (const auto &title : TitleDataStore::instance().titles()) {
            if (!title)
                continue;
            char duration[32];
            std::snprintf(duration, sizeof(duration), "%.3f", title->duration);
            send_line("title\t" + clean(title->id) + "\t" + clean(title->name) + "\t" +
                      std::to_string(title->width) + "\t" + std::to_string(title->height) + "\t" + duration);
            send_rows(title);
            send_thumbnail(title);
            send_line("meta\t" + clean(title->id) + "\t" + BroadcasterTitleData::title_meta(*title));
        }
        send_line("titles-end");
    }

    /* The size a source of the title draws at. */
    static std::pair<std::uint32_t, std::uint32_t> drawn_size(const Title &title, bool portrait)
    {
        const bool other = portrait && fxm::title_format::has_portrait(title);
        return {std::uint32_t(std::max(1, other ? title.portrait_width : title.width)),
                std::uint32_t(std::max(1, other ? title.portrait_height : title.height))};
    }

    void attach(const std::string &key, const std::string &titleId, std::uint64_t releaseHandle, const std::string &join,
                bool portrait)
    {
        detach(key);
        const auto fail = [&](const std::string &message) {
            if (releaseHandle)
                CloseHandle(HANDLE(releaseHandle));
            send_line("failed\t" + key + "\t" + clean(message));
        };
        /* A title id from the store, or a title file (.fxm, .fxmt), which
         * is imported into the store first. */
        std::shared_ptr<Title> title = TitleDataStore::instance().get_title(titleId);
        if (!title && QFileInfo::exists(QString::fromStdString(titleId))) {
            std::string import_error;
            title = TitleDataStore::instance().import_title(titleId, &import_error, nullptr);
            if (!title) {
                fail("Could not import the title: " + import_error);
                return;
            }
        }
        if (!title) {
            fail("Title not found");
            return;
        }
        auto entry = std::make_unique<Attached>();
        entry->key = key;
        entry->titleId = title->id;
        entry->join = join;
        entry->portrait = portrait && fxm::title_format::has_portrait(*title);
        std::tie(entry->width, entry->height) = drawn_size(*title, entry->portrait);

        /* The device takes calls from any thread: the graphics context, which
         * the titles on air are drawn in, is not needed for this. */
        bool ok = device_->OpenSharedFence(HANDLE(releaseHandle), IID_PPV_ARGS(&entry->release)) == S_OK &&
                  device_->CreateFence(0, D3D11_FENCE_FLAG_SHARED, IID_PPV_ARGS(&entry->ready)) == S_OK &&
                  entry->ready->CreateSharedHandle(nullptr, GENERIC_ALL, nullptr, &entry->readyHandle) == S_OK;
        for (int index = 0; ok && index < kTextures; ++index) {
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = entry->width;
            desc.Height = entry->height;
            desc.MipLevels = 1;
            desc.ArraySize = 1;
            desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            desc.SampleDesc.Count = 1;
            desc.Usage = D3D11_USAGE_DEFAULT;
            desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
            desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
            ComPtr<IDXGIResource1> resource;
            ok = device_->CreateTexture2D(&desc, nullptr, &entry->textures[index]) == S_OK &&
                 entry->textures[index].As(&resource) == S_OK &&
                 resource->CreateSharedHandle(nullptr, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE,
                                              nullptr, &entry->textureHandles[index]) == S_OK;
        }
        if (ok) {
            obs_enter_graphics();
            entry->texrender = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
            obs_leave_graphics();
        }
        CloseHandle(HANDLE(releaseHandle)); /* the fence keeps its own reference */
        if (!ok || !entry->texrender) {
            release_resources(*entry);
            send_line("failed\t" + key + "\t" + "Could not create the shared textures");
            return;
        }

        obs_data_t *settings = obs_data_create();
        obs_data_set_string(settings, PROP_TITLE_ID, title->id.c_str());
        if (entry->portrait)
            obs_data_set_string(settings, PROP_TITLE_FORMAT, "portrait");
        const std::string name = "Flux Broadcaster " + key;
        entry->source = obs_source_create("flux_motion_source", name.c_str(), settings, nullptr);
        obs_data_release(settings);
        if (!entry->source) {
            release_resources(*entry);
            fail("Could not create the title source");
            return;
        }
        /* On air from the title source's point of view: it plays, takes
         * cues and renders like a source in OBS's program. */
        obs_source_inc_active(entry->source);
        obs_source_inc_showing(entry->source);
        /* Its audio; the title shows without it if this fails. */
        if (entry->audio.create())
            obs_source_add_audio_capture_callback(entry->source, &AudioWriter::capture, &entry->audio);

        const std::string reply = "attached\t" + key + "\t" + std::to_string(entry->width) + "\t" +
                                  std::to_string(entry->height) + "\t" +
                                  std::to_string(std::uintptr_t(entry->textureHandles[0])) + "\t" +
                                  std::to_string(std::uintptr_t(entry->textureHandles[1])) + "\t" +
                                  std::to_string(std::uintptr_t(entry->textureHandles[2])) + "\t" +
                                  std::to_string(std::uintptr_t(entry->readyHandle)) + "\t" +
                                  std::to_string(std::uintptr_t(entry->audio.mapping));
        auto pool = make_pool(*title);
        {
            std::lock_guard lock(mutex_);
            if (pool && !pools_.count(entry->titleId))
                pools_[entry->titleId] = std::move(*pool);
            attached_[key] = std::move(entry);
        }
        send_line(reply);
    }

    void detach(const std::string &key)
    {
        std::unique_ptr<Attached> entry;
        ViewPool left; /* the title's, with its last source */
        {
            /* The render callback holds the graphics context while it walks
             * the list; taking it here waits for a frame in progress. */
            obs_enter_graphics();
            std::lock_guard lock(mutex_);
            const auto found = attached_.find(key);
            if (found != attached_.end()) {
                entry = std::move(found->second);
                attached_.erase(found);
                const bool last = std::none_of(attached_.begin(), attached_.end(), [&](const auto &other) {
                    return other.second->titleId == entry->titleId;
                });
                if (const auto pool = pools_.find(entry->titleId); pool != pools_.end()) {
                    if (last) {
                        left = std::move(pool->second);
                        pools_.erase(pool);
                    } else if (entry->warm && entry->source) {
                        /* Its view stays, for the next time the camera is opened. */
                        ViewPool::View view;
                        view.session = title_gpu_render_session_create();
                        title_gpu_render_session_set_realtime_output(view.session, true);
                        view.camera = camera_of(pool->second, *entry);
                        view.posed = view.ready = view.finished = true;
                        if (title_source_exchange_session(entry->source, view.session, true))
                            pool->second.views.push_back(view);
                        else
                            dropped_.push_back(view.session);
                    }
                }
            }
            obs_leave_graphics();
        }
        for (const ViewPool::View &view : left.views)
            title_gpu_render_session_destroy(view.session);
        if (!entry)
            return;
        if (entry->source) {
            obs_source_remove_audio_capture_callback(entry->source, &AudioWriter::capture, &entry->audio);
            obs_source_dec_showing(entry->source);
            obs_source_dec_active(entry->source);
            obs_source_release(entry->source);
            entry->source = nullptr;
        }
        release_resources(*entry);
    }

    void release_resources(Attached &entry)
    {
        obs_enter_graphics();
        if (entry.texrender)
            gs_texrender_destroy(entry.texrender);
        entry.texrender = nullptr;
        for (auto &texture : entry.textures)
            texture.Reset();
        entry.ready.Reset();
        entry.release.Reset();
        obs_leave_graphics();
        for (HANDLE &handle : entry.textureHandles) {
            if (handle)
                CloseHandle(handle);
            handle = nullptr;
        }
        if (entry.readyHandle)
            CloseHandle(entry.readyHandle);
        entry.readyHandle = nullptr;
        entry.audio.close();
    }

    /* The title at rest, for its views; nothing for one that opens at once. */
    static std::optional<ViewPool> make_pool(const Title &title)
    {
        const bool set = std::any_of(title.layers.begin(), title.layers.end(), [](const auto &layer) {
            return layer && (is_virtual_set_model(layer->object3d_model_path) || layer_has_scene_surface(*layer));
        });
        if (!set && title_source_selectable_camera_count(title) < 2)
            return std::nullopt;
        ViewPool pool;
        pool.title = std::make_shared<const Title>(clone_title_snapshot(title));
        pool.time = std::clamp(title.playback_mode == 2 ? title.pause_time : title.duration * 0.5, 0.0,
                               std::max(0.0, title.duration));
        for (const auto &camera : title.cameras)
            if (camera.asset_space_owner_id.empty())
                pool.cameras.push_back(camera.id);
        if (pool.cameras.empty())
            pool.cameras.push_back({});
        const auto authored = std::find(pool.cameras.begin(), pool.cameras.end(), title.active_camera_id);
        pool.authored = authored != pool.cameras.end() ? *authored : pool.cameras.front();
        return pool;
    }

    static std::string camera_of(const ViewPool &pool, const Attached &entry)
    {
        return std::find(pool.cameras.begin(), pool.cameras.end(), entry.camera) != pool.cameras.end()
                   ? entry.camera : pool.authored;
    }

    /* The store was reloaded: the views show the titles as they are now. */
    void renew_pools()
    {
        std::map<std::string, std::optional<ViewPool>> fresh;
        {
            std::lock_guard lock(mutex_);
            for (const auto &[key, entry] : attached_)
                fresh.emplace(entry->titleId, std::nullopt);
        }
        for (auto &[id, pool] : fresh)
            if (const std::shared_ptr<Title> title = TitleDataStore::instance().get_title_snapshot(id))
                pool = make_pool(*title);
        std::lock_guard lock(mutex_);
        for (auto &[id, pool] : fresh) {
            std::vector<ViewPool::View> views;
            if (const auto known = pools_.find(id); known != pools_.end()) {
                views = std::move(known->second.views);
                pools_.erase(known);
            }
            if (!pool) {
                for (const ViewPool::View &view : views)
                    dropped_.push_back(view.session);
                continue;
            }
            for (ViewPool::View &view : views)
                view = {view.session, view.camera};
            pool->views = std::move(views);
            pools_[id] = std::move(*pool);
        }
    }

    /* Main thread: views nobody needs any more. */
    void release_dropped()
    {
        std::vector<TitleGpuRenderSession *> dropped;
        {
            std::lock_guard lock(mutex_);
            dropped.swap(dropped_);
        }
        for (TitleGpuRenderSession *session : dropped)
            title_gpu_render_session_destroy(session);
    }

    /* Has a source that showed nothing yet draw in a view that is ready, its
     * camera's when there is that one. */
    void take_view(Attached &entry)
    {
        /* The views made ahead are of the landscape design. */
        const auto found = entry.warm || entry.portrait ? pools_.end() : pools_.find(entry.titleId);
        if (found == pools_.end())
            return;
        ViewPool &pool = found->second;
        const std::string camera = camera_of(pool, entry);
        ViewPool::View *best = nullptr;
        for (ViewPool::View &view : pool.views)
            if (view.ready && (!best || (view.camera == camera && best->camera != camera)))
                best = &view;
        if (!best || !title_source_exchange_session(entry.source, best->session))
            return;
        entry.warm = true;
        /* The one it had is empty: a view to be made, if there is need of one. */
        *best = {best->session, best->camera};
    }

    /* Draws one of the views that are not ready, after the titles. */
    void warm_views(bool live)
    {
        ++warm_ticks_;
        if (live && warm_ticks_ % 2)
            return; /* the titles on air need the GPU first */
        const TitleVideoMemory memory = title_source_video_memory();
        std::size_t fewest = SIZE_MAX; /* views of a title: every one gets its first before another its second */
        for (const auto &[id, candidate] : pools_)
            fewest = std::min(fewest, candidate.views.size() < candidate.cameras.size() ? candidate.views.size() : SIZE_MAX);
        ViewPool *pool = nullptr;
        ViewPool::View *next = nullptr;
        for (auto &[id, candidate] : pools_) {
            std::set<std::string> free(candidate.cameras.begin(), candidate.cameras.end());
            for (auto &[key, entry] : attached_) {
                if (entry->titleId != id)
                    continue;
                if (!entry->warm)
                    take_view(*entry);
                if (entry->warm)
                    free.erase(camera_of(candidate, *entry));
            }
            auto &views = candidate.views;
            /* Too many, or memory is short: the least useful goes. */
            const bool tight = memory.budget - memory.used < (std::int64_t(1) << 29) && warm_ticks_ % std::max(1u, fps_) == 0;
            if (views.size() > free.size() || (tight && !views.empty())) {
                const auto worst = std::min_element(views.begin(), views.end(), [&](const auto &a, const auto &b) {
                    return std::pair(a.ready, free.count(a.camera)) < std::pair(b.ready, free.count(b.camera));
                });
                dropped_.push_back(worst->session);
                views.erase(worst);
            }
            /* Each of the rest stands at a camera of its own. */
            for (const ViewPool::View &view : views)
                free.erase(view.camera);
            std::set<std::string> seen;
            for (ViewPool::View &view : views) {
                const bool twice = !seen.insert(view.camera).second;
                const bool shown = std::any_of(attached_.begin(), attached_.end(), [&](const auto &other) {
                    return other.second->titleId == id && other.second->warm &&
                           camera_of(candidate, *other.second) == view.camera;
                });
                if ((twice || shown) && !free.empty()) {
                    view.camera = *free.begin();
                    view.posed = view.finished = false;
                    view.draws = 0;
                    free.erase(free.begin());
                }
            }
            const bool waiting = std::any_of(views.begin(), views.end(), [](const auto &view) { return !view.ready; });
            /* One at a time, as what each takes shows in the memory a moment later. */
            if (!waiting && !free.empty() && views.size() <= fewest && int(views.size()) < most_views_ &&
                memory.used < memory.budget / 3 * (views.size() < 2 ? 2 : 1) &&
                warm_ticks_ - candidate.added > fps_) {
                candidate.added = warm_ticks_;
                views.push_back({title_gpu_render_session_create(), *free.begin()});
                continue;
            }
            if (waiting && !candidate.since) {
                candidate.since = os_gettime_ns();
            } else if (!waiting && candidate.since) {
                std::fprintf(stderr, "[title server] %.3f %d view(s) of \"%s\" ready, the last in %.1f s (%lld MB used)\n",
                             os_gettime_ns() / 1e9, int(views.size()), candidate.title->name.c_str(),
                             double(os_gettime_ns() - candidate.since) / 1e9,
                             static_cast<long long>(memory.used >> 20));
                candidate.since = 0;
            }
            /* The least drawn first; pictures are finished once all are ready. */
            for (ViewPool::View &view : views)
                if (!view.finished && !(live && view.ready) &&
                    (!next || std::pair(view.ready, view.draws) < std::pair(next->ready, next->draws))) {
                    next = &view;
                    pool = &candidate;
                }
        }
        if (!next)
            return;
        const auto width = std::uint32_t(std::max(1, pool->title->width));
        const auto height = std::uint32_t(std::max(1, pool->title->height));
        if (!next->posed) {
            title_gpu_render_session_set_realtime_output(next->session, true);
            title_gpu_render_session_set_render_request(next->session, {width, height, 1.0 / double(fps_)});
            title_gpu_render_session_set_camera_override(
                next->session, title_source_effective_camera_override(*pool->title, next->camera));
            title_gpu_render_session_update(next->session, *pool->title, pool->time, ++warm_revision_);
            next->posed = true;
        }
        if (!warm_target_)
            warm_target_ = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
        const std::uint64_t from = os_gettime_ns();
        gs_texrender_reset(warm_target_);
        if (!gs_texrender_begin(warm_target_, width, height))
            return;
        gpu_.begin();
        gs_ortho(0.0f, float(width), 0.0f, float(height), -100.0f, 100.0f);
        gs_blend_state_push();
        gs_reset_blend_state();
        title_gpu_render_session_draw(next->session, width, height);
        gs_blend_state_pop();
        gs_texrender_end(warm_target_);
        gpu_.end();
        const double ms = double(os_gettime_ns() - from) / 1e6;
        if (ms > 6.0)
            std::fprintf(stderr, "[title server] %.6f timing: a view of \"%s\" drawn ahead in %.1f ms\n",
                         os_gettime_ns() / 1e9, pool->title->name.c_str(), ms);
        const TitleSessionProgress progress = title_gpu_render_session_progress(next->session);
        if (!progress.loading)
            ++next->draws;
        next->ready = next->ready || (progress.ready && next->draws >= 3) || next->draws > 300;
        next->finished = next->ready && (progress.finished || next->draws > 600);
    }

    static void render_callback(void *param, uint32_t, uint32_t)
    {
        static_cast<TitleServer *>(param)->render();
    }

    /* libobs graphics thread, once per video frame, with the graphics
     * context held. */
    void render()
    {
        if (aligning_)
            return;
        std::lock_guard lock(mutex_);
        /* The broadcaster tick this frame belongs to: the nearest grid point
         * 0.5 ms before libobs' frame time (or the frame time itself without
         * a grid). */
        const std::int64_t frameTime = std::int64_t(obs_get_video_frame_time());
        std::int64_t tick = frameTime;
        if (origin_ && fps_) {
            const double period = 1e9 / double(fps_);
            const double k = std::round((double(frameTime - origin_) - kPhaseOffsetNs) / period);
            tick = origin_ + std::int64_t(std::llround(k * period));
        }
        const std::uint64_t tick_us = std::uint64_t(std::max<std::int64_t>(tick / 1000, 1));
        drawingTickUs = origin_ && fps_ ? tick_us : 0;
        /* Timing diagnostics: libobs skipped ticks (its video thread ran
         * late), on the clock of this log (QPC seconds). */
        if (origin_ && fps_ && last_frame_time_) {
            const double period = 1e9 / double(fps_);
            const double gap = double(frameTime - last_frame_time_);
            if (gap > 1.5 * period)
                std::fprintf(stderr, "[title server] %.6f timing: video thread skipped %d tick(s) (%.1f ms gap)\n",
                             os_gettime_ns() / 1e9, int(std::lround(gap / period)) - 1, gap / 1e6);
        }
        last_frame_time_ = frameTime;
        /* The broadcaster waits for the titles it shows: those on air (or
         * cued, or ending) first, each submitted on its own, so one is not
         * held back by the titles drawn after it. A title the broadcaster
         * shows nowhere is not drawn once it has a first frame. */
        struct Due {
            const std::string *key;
            Attached *entry;
            int state; /* 0 off, 1 on air, 2 outro */
            bool live; /* on air, cued or ending */
        };
        std::vector<Due> due;
        due.reserve(attached_.size());
        for (auto &[key, entry] : attached_) {
            /* After its own first tick, and drawn from the next one. */
            if (!entry->join.empty()) {
                if (++entry->joinTicks < 2)
                    continue;
                take_view(*entry);
                const auto other = attached_.find(entry->join);
                if (other != attached_.end() && other->second->titleId == entry->titleId)
                    title_source_join(entry->source, other->second->source);
                entry->join.clear();
                continue;
            }
            const TitleSourceCueStatus cue = title_source_cue_status(entry->source);
            const int state = !cue.active ? 0 : cue.ending ? 2 : 1;
            if (!entry->inUse && entry->writes > 0) {
                /* No frame shows the change: nothing to report. */
                title_source_set_drawn(entry->source, false);
                entry->lastState = state;
                continue;
            }
            due.push_back({&key, entry.get(), state, cue.active || cue.pending || cue.ending});
        }
        std::stable_partition(due.begin(), due.end(), [](const Due &d) { return d.live; });
        gpu_.begin_frame();
        for (const Due &d : due) {
            const std::string &key = *d.key;
            Attached *entry = d.entry;
            /* Frame n goes in texture n % 3, which held frame n - 3: only once
             * the broadcaster has finished with frame n - 2 can none of its
             * frames still read it. */
            const std::uint64_t slot = entry->writes % kTextures;
            if (entry->writes >= 2 && entry->release->GetCompletedValue() < entry->values[1]) {
                /* The broadcaster still reads the texture: this tick gets
                 * no picture of ours (it repeats the last one). */
                if (d.live)
                    std::fprintf(stderr, "[title server] %.6f timing: %s not drawn, texture still in use by the broadcaster\n",
                                 os_gettime_ns() / 1e9, key.c_str());
                continue;
            }
            const std::uint64_t draw_start = os_gettime_ns();
            gs_texrender_reset(entry->texrender);
            if (!gs_texrender_begin(entry->texrender, entry->width, entry->height))
                continue;
            gpu_.begin();
            vec4 transparent;
            vec4_zero(&transparent);
            gs_clear(GS_CLEAR_COLOR, &transparent, 0.0f, 0);
            gs_ortho(0.0f, float(entry->width), 0.0f, float(entry->height), -100.0f, 100.0f);
            gs_blend_state_push();
            gs_reset_blend_state();
            obs_source_video_render(entry->source);
            gs_blend_state_pop();
            gs_texrender_end(entry->texrender);
            gpu_.end();
            /* The broadcaster takes the first frame as "loaded": hold it
             * back while the source has nothing to show yet, up to 5 s. */
            if (entry->writes == 0 && title_source_is_preparing(entry->source) && ++entry->preparing < 300)
                continue;
            /* A set that is still loaded (one cued as soon as it was there):
             * the broadcaster keeps what it shows until it is. */
            if (title_source_is_loading(entry->source) && ++entry->loading < 600)
                continue;
            entry->loading = 0;
            title_source_ray_tracing_obstacle(entry->source, entry->obstacle); /* busy: as it was */
            if (!entry->obstacle)
                entry->obstacleSince = 0;
            else if (!entry->obstacleSince)
                entry->obstacleSince = os_gettime_ns();
            entry->warm = entry->warm || d.live;

            gs_texture_t *texture = gs_texrender_get_texture(entry->texrender);
            auto *source = texture ? static_cast<ID3D11Texture2D *>(gs_texture_get_obj(texture)) : nullptr;
            if (!source)
                continue;
            std::uint64_t tickUs = std::max(tick_us, entry->lastTickUs + 1);
            const std::uint64_t next = tickUs * 4 + slot;
            context_->CopyResource(entry->textures[slot].Get(), source);
            context4_->Signal(entry->ready.Get(), next);
            context_->Flush();
            /* Submitted later than the broadcaster waits (about half the
             * tick): it shows the previous picture. CPU time only; the GPU
             * finishes later still. */
            if (d.live && origin_ && fps_) {
                const std::uint64_t now = os_gettime_ns();
                const double after_tick_ms = double(std::int64_t(now) - tick) / 1e6;
                if (after_tick_ms > std::min(360.0 / double(fps_), 13.0))
                    std::fprintf(stderr,
                                 "[title server] %.6f timing: %s submitted %.1f ms after the tick (drawing %.1f ms)\n",
                                 now / 1e9, key.c_str(), after_tick_ms, double(now - draw_start) / 1e6);
            }
            entry->lastTickUs = tickUs;
            entry->values[1] = entry->values[0];
            entry->values[0] = next;
            ++entry->writes;
            /* The first frame drawn in a new cue state (on air, outro, off):
             * the broadcaster measures when it reaches the program. */
            if (d.state != entry->lastState) {
                entry->lastState = d.state;
                send_line("cue-frame\t" + key + "\t" + std::to_string(next) + "\t" + std::to_string(d.state));
            }
        }
        warm_views(std::any_of(due.begin(), due.end(), [](const Due &d) { return d.live; }));
        gpu_.end_frame();
    }

    /* How far the current libobs frame is from 0.5 ms after the nearest
     * broadcaster tick, in nanoseconds (negative: earlier). */
    double phase_error_ns() const
    {
        const double period = 1e9 / double(fps_);
        const double x = double(std::int64_t(obs_get_video_frame_time()) - origin_) - kPhaseOffsetNs;
        double error = std::fmod(x, period);
        if (error < 0)
            error += period;
        if (error > period / 2)
            error -= period;
        return error;
    }

    std::int64_t last_frame_time_ = 0; /* render(): libobs' previous frame time */
    static constexpr double kPhaseOffsetNs = 500000.0;
    std::atomic<bool> aligning_{false};
    std::uint32_t fps_;
    std::int64_t origin_ = 0;
    QString module_;
    ComPtr<ID3D11Device5> device_;
    ComPtr<ID3D11DeviceContext> context_;
    ComPtr<ID3D11DeviceContext4> context4_;
    std::map<std::string, ViewPool> pools_; /* by title */
    std::vector<TitleGpuRenderSession *> dropped_; /* released on the main thread */
    gs_texrender_t *warm_target_ = nullptr;
    std::uint32_t warm_ticks_ = 0;
    /* FLUX_MOTION_READY_VIEWS: at most so many views of a title, for tests. */
    int most_views_ = qEnvironmentVariableIsSet("FLUX_MOTION_READY_VIEWS")
                          ? qEnvironmentVariableIntValue("FLUX_MOTION_READY_VIEWS") : 64;
    std::uint64_t warm_revision_ = 0;
    GpuTimer gpu_;
    std::string last_gpu_; /* main thread */
    /* publish_shaders() alone */
    std::string last_shaders_ = "shaders\t0\t0";
    std::mutex mutex_;
    /* Per title, the text of each column as it was cued (main thread). */
    std::map<std::string, std::vector<std::string>> cued_values_;
    std::map<std::string, std::unique_ptr<Attached>> attached_;
    std::map<std::string, std::unique_ptr<SceneFeed>> feeds_; /* main thread */
    QTimer store_poll_;
    QTimer changed_;
    /* Titles whose rows changed since they were last sent. */
    std::set<std::string> dirty_;
    /* The broadcaster takes rows alone (protocol 6). */
    bool incremental_ = false;
    struct Thumbnail {
        std::size_t hash = 0;
        std::string png; /* base64 */
    };
    std::unordered_map<std::string, Thumbnail> thumbnails_;
    BroadcasterTitleData data_;
    QString store_path_;
    QString store_stamp_;
    QString pending_stamp_;
};

} // namespace

int run_broadcaster_title_server(const QString &obs_bin_root, const QString &config_root,
                                 const QString &project_scope, const QString &data_root,
                                 const QString &adapter_luid, double fps, std::int64_t tick_origin_ns)
{
    if (_setmode(_fileno(stdout), _O_BINARY) == -1 || _setmode(_fileno(stdin), _O_BINARY) == -1)
        return 40;

    /* Without a store of its own, use the Flux Motion editor's: titles made
     * there show up here. */
    if (config_root.isEmpty())
        QCoreApplication::setApplicationName(QStringLiteral("Flux Motion"));
    const QString standalone_data_root = fxm::editor::resolve_standalone_data_root(data_root);
    fxm::editor::StandaloneEditorHost editor_host(nullptr);
    fxm::editor::StandaloneAssetPathProvider asset_paths(standalone_data_root.toStdString());
    fxm::editor::StandaloneHostContextProvider host_context(config_root.toStdString(),
                                                            project_scope.toStdString());
    fxm::editor::StandaloneFrameRateProvider frame_rate;
    fxm::editor::StandaloneLogger logger;
    fxm::editor::StandaloneTranslationProvider translations(standalone_data_root.toStdString());
    fxm::set_logger(&logger);
    fxm::set_host_context_provider(&host_context);
    fxm::set_asset_path_provider(&asset_paths);
    fxm_set_asset_path_provider(&asset_paths);
    fxm_set_translation_provider(&translations);
    fxm::editor_host::set_editor_host(&editor_host);
    fxm::set_frame_rate_provider(&frame_rate);
    TitleDataStore::instance().load();

    const std::uint32_t rate = std::uint32_t(std::clamp(std::lround(fps > 0 ? fps : 60.0), 1L, 240L));
    int result = 0;
    {
        auto graphics = std::make_unique<fxm::editor::StandaloneObsGraphicsRuntime>(
            obs_bin_root, 1920, 1080, rate, 1, adapter_index_for_luid(adapter_luid));
        if (!graphics->ready()) {
            std::fprintf(stderr, "%s\n", graphics->error().toUtf8().constData());
            result = 41;
        } else {
            /* Title sources output audio; libobs needs an audio pipeline for
             * them even though this process does not play it. */
            obs_audio_info audio{};
            audio.samples_per_sec = 48000;
            audio.speakers = SPEAKERS_STEREO;
            obs_reset_audio(&audio);

            fxm::rendering::set_title_preview_renderer(&fxm::obs_plugin::obs_title_preview_renderer());
            FxmEffectExtensionCatalog::instance().reload();
            QFontDatabase fonts;
            (void)fonts.families();
            (void)builtin_effect_descriptors();
            title_source_register();
            title_source_set_live_host();
            register_scene_feed_source();

            TitleServer server(rate, tick_origin_ns, graphics->graphics_module_path());
            std::string error;
            if (!server.start(&error)) {
                std::fprintf(stderr, "%s\n", error.c_str());
                result = 42;
            } else {
                server.align();
                server.watch_store();
                /* Commands arrive on stdin; a reader thread hands each line
                 * to the main thread. End of input means the broadcaster
                 * closed: quit. */
                std::thread reader([&server] {
                    /* Lines can be long (cue rows sent whole): read to the line end. */
                    char buffer[4096];
                    std::string line;
                    while (std::fgets(buffer, sizeof(buffer), stdin)) {
                        line += buffer;
                        if (line.empty() || line.back() != '\n')
                            continue;
                        while (!line.empty() && (line.back() == '\n' || line.back() == '\r'))
                            line.pop_back();
                        QMetaObject::invokeMethod(
                            QCoreApplication::instance(), [&server, line] { server.handle(line); },
                            Qt::QueuedConnection);
                        line.clear();
                    }
                    QMetaObject::invokeMethod(QCoreApplication::instance(), [] { QCoreApplication::quit(); },
                                              Qt::QueuedConnection);
                });
                reader.detach();

                /* On its own: the main thread waits for shaders too, for the
                 * pictures of the cameras. */
                std::atomic<bool> publishing{true};
                std::thread shaders([&server, &publishing] {
                    while (publishing) {
                        server.publish_shaders();
                        std::this_thread::sleep_for(std::chrono::milliseconds(100));
                    }
                });
                QTimer status;
                QObject::connect(&status, &QTimer::timeout, [&server] { server.publish_status(); });
                status.start(50);
                QTimer gpu;
                QObject::connect(&gpu, &QTimer::timeout, [&server] { server.publish_gpu(); });
                gpu.start(500);
                QTimer phase;
                QObject::connect(&phase, &QTimer::timeout, [&server] { server.check_phase(); });
                phase.start(10000);
                send_line("ready\t" + std::to_string(kProtocolVersion));
                QCoreApplication::exec();
                publishing = false;
                shaders.join();
                status.stop();
                gpu.stop();
                server.stop();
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
    /* The reader thread may still block on stdin; leave without joining. */
    std::fflush(stdout);
    _exit(result);
}

#else

int run_broadcaster_title_server(const QString &, const QString &, const QString &, const QString &,
                                 const QString &, double, std::int64_t)
{
    return 40;
}

#endif
