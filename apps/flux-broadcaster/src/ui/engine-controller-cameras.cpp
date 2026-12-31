/* The cameras of virtual sets: Virtual Set sources and graphics placed in 3D.
 *
 * Every camera of a source has its own move, played on its own clock whichever
 * scene shows it, and its own adjustment. A layer may show another camera than
 * the source's: that is a view of the same source (m_views), which shares the
 * set on the graphics card and adds only its own picture. */

#include "engine-controller.h"

#include "engine/media/media-clock.h"
#include "engine/sources/camera-play.h"
#include "engine/sources/title-source.h"

#include <flux-render/sets.h>

#include <QFile>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>

#include <algorithm>
#include <cmath>

using namespace flux::broadcaster::engine;
using flux::render::CameraClock;

namespace {

std::string setting(const SourceSettings &settings, const std::string &key)
{
    const auto found = settings.find(key);
    return found == settings.end() ? std::string() : found->second;
}

bool stopped(const SourceSettings &settings) { return setting(settings, "stopped") == "1"; }

/* A layer's own camera, where it is the graphic's timeline that chooses. */
constexpr const char *kTimeline = "@timeline";

QString viewKey(SourceId source, const std::string &camera)
{
    return QStringLiteral("view:%1:%2").arg(source).arg(QString::fromStdString(camera));
}

/* The move starts at its beginning; reversed, at its end. */
CameraClock at_rest(const CameraPlay &play, double length)
{
    CameraClock clock;
    clock.set = !play.mode.empty() && length > 0;
    clock.mode = camera_mode(play.mode);
    clock.from = play.reverse ? length : 0;
    clock.length = length;
    return clock;
}

} // namespace

SourceId EngineController::baseSource(SourceId id) const
{
    for (const auto &[key, view] : m_views)
        if (view.record.id == id)
            return SourceId(key.section(QLatin1Char(':'), 1, 1).toULongLong());
    return id;
}

std::vector<EngineController::CameraInfo> EngineController::sourceCameras(const SourceRecord &record) const
{
    std::vector<CameraInfo> cameras;
    if (record.kind == SourceKind::VirtualSet) {
        const std::string chosen = setting(record.settings, "set");
        for (const flux::render::SetInfo &set : flux::render::builtin_sets())
            if (set.id == (chosen.empty() ? "newsroom" : chosen))
                for (const flux::render::CameraPreset &camera : set.cameras)
                    cameras.push_back({camera.id, QString::fromStdString(camera.name), 0, camera.moveSeconds()});
    } else if (record.kind == SourceKind::Title) {
        const QVariantMap title = motionTitle(QString::fromStdString(setting(record.settings, "title")));
        for (const QVariant &entry :
             title.value(QStringLiteral("meta")).toMap().value(QStringLiteral("cameras")).toList()) {
            const QVariantMap camera = entry.toMap();
            const double begin = camera.value(QStringLiteral("begin")).toDouble();
            cameras.push_back({camera.value(QStringLiteral("id")).toString().toStdString(),
                               camera.value(QStringLiteral("name")).toString(), begin,
                               std::max(0.0, camera.value(QStringLiteral("end")).toDouble() - begin)});
        }
    }
    return cameras;
}

std::string EngineController::sourceCamera(const SourceRecord &record) const
{
    return resolveCamera(record, setting(record.settings, "camera"));
}

std::string EngineController::resolveCamera(const SourceRecord &record, const std::string &chosen) const
{
    const std::vector<CameraInfo> cameras = sourceCameras(record);
    const auto known = [&](const std::string &id) {
        return std::any_of(cameras.begin(), cameras.end(), [&](const CameraInfo &camera) { return camera.id == id; });
    };
    if (known(chosen) || (cameras.empty() && !chosen.empty()))
        return chosen;
    if (record.kind == SourceKind::VirtualSet)
        return cameras.empty() ? std::string() : cameras.front().id;
    /* The one the graphic itself is on, unless its timeline switches. */
    const std::string own = motionTitle(QString::fromStdString(setting(record.settings, "title")))
                                .value(QStringLiteral("meta"))
                                .toMap()
                                .value(QStringLiteral("camera"))
                                .toString()
                                .toStdString();
    return known(own) ? own : std::string();
}

std::string EngineController::drawnCamera(const SourceRecord &record) const
{
    const auto drawn = m_drawnCameras.find(record.id);
    return drawn == m_drawnCameras.end() ? sourceCamera(record) : resolveCamera(record, drawn->second);
}

EngineController::SourceRecord EngineController::drawnRecord(const SourceRecord &record) const
{
    SourceRecord drawn = record;
    if (const auto found = m_drawnCameras.find(record.id); found != m_drawnCameras.end())
        drawn.settings["camera"] = found->second;
    return drawn;
}

SourceId EngineController::cameraSource(const SourceRecord &record, const std::string &camera) const
{
    if (camera == drawnCamera(record))
        return record.id;
    const auto found = m_views.find(viewKey(record.id, camera));
    return found == m_views.end() ? 0 : found->second.record.id;
}

std::string EngineController::layerCamera(const SourceRecord &record, const Layer &layer) const
{
    return layer.camera.empty() ? sourceCamera(record)
                                : resolveCamera(record, layer.camera == kTimeline ? std::string() : layer.camera);
}

SourceId EngineController::layerView(const Layer &layer) const
{
    if (layer.camera.empty() && !m_drawnCameras.count(layer.source))
        return 0;
    const SourceRecord *record = findSource(layer.source);
    if (!record)
        return 0;
    const SourceId shown = cameraSource(*record, layerCamera(*record, layer));
    return shown == record->id ? 0 : shown;
}

/* The views that layers ask for, by key, and those of the preview and of the
 * scene that leaves. */
std::map<QString, SourceId> EngineController::layerViews() const
{
    std::map<QString, SourceId> wanted = m_comingViews;
    const auto add = [&](const std::vector<Layer> &layers) {
        for (const Layer &layer : layers) {
            const bool own = layer.camera.empty() && !m_drawnCameras.count(layer.source);
            const SourceRecord *record = own ? nullptr : findSource(layer.source);
            if (!record || (record->kind != SourceKind::Title && record->kind != SourceKind::VirtualSet))
                continue;
            const std::string camera = layerCamera(*record, layer);
            if (camera != drawnCamera(*record))
                wanted.emplace(viewKey(record->id, camera), record->id);
        }
    };
    for (const CameraChoice *choice : {&m_previewCameras, &m_previewCamerasAfter, &m_leavingCameras})
        for (const auto &[id, chosen] : *choice)
            if (const SourceRecord *record = findSource(id))
                if (const std::string camera = resolveCamera(*record, chosen.camera); camera != drawnCamera(*record))
                    wanted.emplace(viewKey(id, camera), id);
    for (const Scene &scene : m_scenes) {
        add(scene.layers);
        for (const auto &[canvas, layers] : scene.canvasLayers)
            add(layers);
    }
    std::erase_if(wanted, [this](const auto &entry) {
        const SourceRecord *record = findSource(entry.second);
        return !record || stopped(record->settings) || m_unloaded.count(entry.second);
    });
    return wanted;
}

bool EngineController::anyLayer(SceneId id, const std::function<bool(const Layer &)> &is) const
{
    std::set<SceneId> visited;
    std::vector<SceneId> pending{id};
    while (!pending.empty()) {
        const SceneId current = pending.back();
        pending.pop_back();
        const Scene *scene = visited.insert(current).second ? findScene(current) : nullptr;
        if (!scene)
            continue;
        const auto look = [&](const std::vector<Layer> &layers) {
            for (const Layer &layer : layers) {
                if (!layer.visible)
                    continue;
                if (is(layer))
                    return true;
                if (const SceneId nested = shownScene(layer.source))
                    pending.push_back(nested);
            }
            return false;
        };
        if (look(scene->layers) || std::any_of(scene->canvasLayers.begin(), scene->canvasLayers.end(),
                                               [&](const auto &canvas) { return look(canvas.second); }))
            return true;
    }
    return false;
}

std::optional<std::uint64_t> EngineController::cameraPlace(SceneId scene, SourceId source) const
{
    if (anyLayer(scene, [source](const Layer &layer) { return layer.source == source && layer.camera.empty(); }))
        return 0;
    /* Several of its cameras side by side: the layer picked in the editor,
     * else the first. */
    std::uint64_t edited = 0;
    if (scene == editSceneId())
        if (const std::vector<Layer> &layers = shownLayers(); m_selectedLayer >= 0 && m_selectedLayer < int(layers.size()))
            edited = std::uint64_t(layers[std::size_t(m_selectedLayer)].id);
    std::optional<std::uint64_t> place;
    anyLayer(scene, [&](const Layer &layer) {
        if (layer.source != source)
            return false;
        if (!place || std::uint64_t(layer.id) == edited)
            place = std::uint64_t(layer.id);
        return std::uint64_t(layer.id) == edited;
    });
    return place;
}

const Layer *EngineController::layerById(std::uint64_t id) const
{
    for (const Scene &scene : m_scenes) {
        for (const Layer &layer : scene.layers)
            if (std::uint64_t(layer.id) == id)
                return &layer;
        for (const auto &[canvas, layers] : scene.canvasLayers)
            for (const Layer &layer : layers)
                if (std::uint64_t(layer.id) == id)
                    return &layer;
    }
    return nullptr;
}

std::string EngineController::placeCamera(const SourceRecord &record, std::uint64_t place) const
{
    if (const Layer *layer = place ? layerById(place) : nullptr; layer && !layer->camera.empty())
        return layer->camera == kTimeline ? std::string() : layer->camera;
    return setting(record.settings, "camera");
}

/* On air as a scene is: an undo leaves it, so its steps have it too. */
void EngineController::setPlaceCamera(SourceRecord &record, std::uint64_t place, const std::string &camera)
{
    if (!place) {
        setShownCamera(record, camera);
        return;
    }
    const auto apply = [&](std::vector<Scene> &scenes) {
        const auto set = [&](std::vector<Layer> &layers) {
            for (Layer &layer : layers)
                if (std::uint64_t(layer.id) == place)
                    layer.camera = camera.empty() ? kTimeline : camera;
        };
        for (Scene &scene : scenes) {
            set(scene.layers);
            for (auto &[canvas, layers] : scene.canvasLayers)
                set(layers);
        }
    };
    apply(m_scenes);
    for (HistoryState &state : m_history)
        apply(state.scenes);
    for (HistoryState &state : m_redoHistory)
        apply(state.scenes);
    if (m_historyReady) {
        apply(m_historyNow.scenes);
        m_historyNow.key = QJsonDocument(contentJson(true)).toJson(QJsonDocument::Compact);
    }
}

std::string EngineController::airCamera(const SourceRecord &record) const
{
    return placeCamera(record, cameraPlace(m_program, record.id).value_or(0));
}

std::string EngineController::nextCamera(const SourceRecord &record) const
{
    if (const auto pick = m_previewCameras.find(record.id); pick != m_previewCameras.end())
        return pick->second.camera;
    const auto place = m_studioMode ? cameraPlace(m_preview, record.id) : std::nullopt;
    return place ? placeCamera(record, *place) : airCamera(record);
}

const EngineController::CameraPick *EngineController::pickFor(const CameraChoice &choice, const Layer &layer)
{
    const auto found = choice.find(layer.source);
    return found != choice.end() && found->second.layer == (layer.camera.empty() ? 0 : std::uint64_t(layer.id))
               ? &found->second
               : nullptr;
}

/* `choice`: with these cameras instead of the ones the sources are on. */
std::set<EngineController::CameraRef> EngineController::sceneCameras(SceneId id, const CameraChoice &choice) const
{
    std::set<CameraRef> cameras;
    std::set<SceneId> visited;
    std::vector<SceneId> pending{id};
    while (!pending.empty()) {
        const SceneId current = pending.back();
        pending.pop_back();
        const Scene *scene = visited.insert(current).second ? findScene(current) : nullptr;
        if (!scene)
            continue;
        const auto add = [&](const std::vector<Layer> &layers) {
            for (const Layer &layer : layers) {
                const SourceRecord *record = layer.visible ? findSource(layer.source) : nullptr;
                if (!record)
                    continue;
                if (record->kind == SourceKind::Title || record->kind == SourceKind::VirtualSet) {
                    const CameraPick *chosen = pickFor(choice, layer);
                    cameras.insert({baseSource(record->id), chosen ? resolveCamera(*record, chosen->camera)
                                                                   : layerCamera(*record, layer)});
                }
                if (const SceneId nested = shownScene(layer.source))
                    pending.push_back(nested);
                for (const SceneId input : inputScenes(*record))
                    pending.push_back(input);
            }
        };
        add(scene->layers);
        for (const auto &[canvas, layers] : scene->canvasLayers)
            add(layers);
    }
    return cameras;
}

std::set<EngineController::CameraRef> EngineController::programCameras() const
{
    std::set<CameraRef> cameras = sceneCameras(m_program);
    const double now = engine() ? engine()->clock() : 0.0;
    for (const KeyRecord &record : m_keys) {
        if (!record.on && record.key.to <= 0.0f && record.key.level(now) <= 0.0f)
            continue;
        if (record.key.scene)
            cameras.merge(sceneCameras(record.key.scene));
        else if (const SourceRecord *source = findSource(record.key.source)) {
            if (source->kind == SourceKind::Title || source->kind == SourceKind::VirtualSet)
                cameras.insert({source->id, sourceCamera(*source)});
            if (const SceneId nested = shownScene(source->id))
                cameras.merge(sceneCameras(nested));
        }
    }
    return cameras;
}

CameraClock EngineController::cameraClock(const SourceRecord &record, const CameraInfo &camera) const
{
    const auto run = m_cameraRuns.find({baseSource(record.id), camera.id});
    return run != m_cameraRuns.end() ? run->second : at_rest(camera_play(record.settings, camera.id), camera.length);
}

/* The cameras of a graphic that do not just follow its timeline, as its
 * source takes them (PROP_CAMERA_PLAYS). */
QJsonArray EngineController::cameraPlays(const SourceRecord &record) const
{
    QJsonArray plays;
    const std::string chosen = setting(record.settings, "camera");
    for (const CameraInfo &camera : sourceCameras(record)) {
        if (!chosen.empty() && chosen != camera.id)
            continue;
        const CameraClock clock = cameraClock(record, camera);
        const flux::render::CameraAdjust adjust = camera_play(record.settings, camera.id).adjust;
        if (!clock.set && adjust == flux::render::CameraAdjust{})
            continue;
        /* The renderer compares the start with its own video clock (QPC). */
        plays.append(QJsonObject{{QStringLiteral("id"), QString::fromStdString(camera.id)},
                                 {QStringLiteral("timed"), clock.set},
                                 {QStringLiteral("mode"), int(clock.mode)},
                                 {QStringLiteral("start"), flux::broadcaster::media::shared_seconds(clock.start)},
                                 {QStringLiteral("from"), clock.from},
                                 {QStringLiteral("rate"), clock.rate},
                                 {QStringLiteral("length"), clock.length},
                                 {QStringLiteral("begin"), camera.begin},
                                 {QStringLiteral("right"), adjust.right},
                                 {QStringLiteral("up"), adjust.up},
                                 {QStringLiteral("forward"), adjust.forward},
                                 {QStringLiteral("pan"), adjust.pan},
                                 {QStringLiteral("tilt"), adjust.tilt},
                                 {QStringLiteral("zoom"), adjust.zoom},
                                 {QStringLiteral("blur"), adjust.blur},
                                 {QStringLiteral("focus"), adjust.focus}});
    }
    return plays;
}

/* A Virtual Set source's settings and where its camera is. */
void EngineController::configureSet(const SourceRecord &source)
{
    if (!engine() || source.kind != SourceKind::VirtualSet)
        return;
    const SourceRecord record = drawnRecord(source);
    const std::string shown = sourceCamera(record);
    CameraClock clock;
    for (const CameraInfo &camera : sourceCameras(record))
        if (camera.id == shown)
            clock = cameraClock(record, camera);
    engine()->configureVirtualSet(record.id, record.settings, clock);
}

void EngineController::applyCameras(SourceId id)
{
    const auto apply = [this](const SourceRecord &record) {
        if (record.kind == SourceKind::Title)
            applyTitleOptions(record);
        else
            configureSet(record);
    };
    if (const SourceRecord *record = findSource(id))
        apply(*record);
    const QString prefix = QStringLiteral("view:%1:").arg(id);
    for (const auto &[key, view] : m_views)
        if (key.startsWith(prefix) || key == tallViewKey(id))
            apply(view.record);
}

/* The views of a source follow its cue: they are the same graphic. */
void EngineController::cueViews(SourceId id, bool on, int row, bool reload)
{
    const std::map<QString, SourceId> layered = layerViews();
    const QString prefix = QStringLiteral("view:%1:").arg(id);
    for (const auto &[key, view] : m_views)
        if (view.record.kind == SourceKind::Title &&
            (key == tallViewKey(id) || (key.startsWith(prefix) && layered.count(key) && (on || !view.window))))
            engine()->cueTitle(view.record.id, on, row, reload);
}

bool EngineController::cameraControl(int source, const QString &camera, const QString &action, double value)
{
    const SourceRecord *record = findSource(SourceId(source));
    if (!record || !engine())
        return false;
    const std::string id = camera.isEmpty() ? resolveCamera(*record, airCamera(*record)) : camera.toStdString();
    const std::vector<CameraInfo> cameras = sourceCameras(*record);
    const auto info = std::find_if(cameras.begin(), cameras.end(), [&](const CameraInfo &c) { return c.id == id; });
    if (info == cameras.end() || info->length <= 0)
        return false;
    const CameraPlay play = camera_play(record->settings, id);
    const CameraRef ref{record->id, id};
    const double now = engine()->clock();
    const auto running = m_cameraRuns.find(ref);
    const bool known = running != m_cameraRuns.end();
    CameraClock clock = known ? running->second : at_rest(play, info->length);
    /* A camera without a move of its own chosen plays it once. */
    clock.set = true;
    clock.length = info->length;
    clock.mode = camera_mode(play.mode);
    bool backwards = known ? m_cameraBackwards.count(ref) > 0 : play.reverse;
    const double at = clock.position(now, clock.rate != 0 ? &backwards : nullptr);
    const bool playing = clock.playing(now);

    const auto run = [&](double from, bool back) {
        if (clock.mode == CameraClock::Mode::Once) { /* at the end it runs to: over again */
            if (!back && from >= clock.length - 1e-6)
                from = 0;
            else if (back && from <= 1e-6)
                from = clock.length;
        }
        clock.start = now;
        clock.from = from;
        clock.rate = back ? -play.speed : play.speed;
        backwards = back;
    };
    const auto hold = [&](double from) {
        clock.start = now;
        clock.from = std::clamp(from, 0.0, clock.length);
        clock.rate = 0;
    };
    if (action == QLatin1String("play")) {
        if (!playing) /* on from where it was held, or in its own direction */
            run(at, known && !clock.ended(now) ? backwards : play.reverse);
    } else if (action == QLatin1String("forward")) {
        run(at, false);
    } else if (action == QLatin1String("reverse")) {
        run(at, true);
    } else if (action == QLatin1String("turn")) {
        run(at, !backwards);
    } else if (action == QLatin1String("restart")) {
        run(play.reverse ? clock.length : 0.0, play.reverse);
    } else if (action == QLatin1String("pause")) {
        if (playing)
            hold(at);
        else if (!known)
            return true;
    } else if (action == QLatin1String("toggle")) {
        return cameraControl(source, camera, playing ? QStringLiteral("pause") : QStringLiteral("play"));
    } else if (action == QLatin1String("end")) {
        hold(play.reverse ? 0.0 : clock.length);
        backwards = play.reverse;
    } else if (action == QLatin1String("seek")) {
        if (playing)
            run(std::clamp(value, 0.0, clock.length), backwards);
        else
            hold(value);
    } else if (action == QLatin1String("reset")) {
        m_cameraRuns.erase(ref);
        m_cameraBackwards.erase(ref);
        applyCameras(record->id);
        updateCameras();
        return true;
    } else {
        return false;
    }
    m_cameraRuns[ref] = clock;
    if (backwards)
        m_cameraBackwards.insert(ref);
    else
        m_cameraBackwards.erase(ref);
    if (action != QLatin1String("seek"))
        logEvent(QStringLiteral("camera\t%1 · %2\t%3").arg(record->name, info->name, action));
    applyCameras(record->id);
    updateCameras();
    return true;
}

/* The mode, direction or speed of a camera that is on its move changes from
 * where it is. */
void EngineController::reanchorCamera(const SourceRecord &record, const std::string &camera, const std::string &field)
{
    const auto run = m_cameraRuns.find({record.id, camera});
    if (run == m_cameraRuns.end() || !engine())
        return;
    const CameraPlay play = camera_play(record.settings, camera);
    CameraClock &clock = run->second;
    const double now = engine()->clock();
    bool backwards = m_cameraBackwards.count(run->first) > 0;
    const double at = clock.position(now, clock.rate != 0 ? &backwards : nullptr);
    const bool playing = clock.playing(now);
    if (field == "reverse")
        backwards = play.reverse;
    clock.mode = camera_mode(play.mode);
    clock.start = now;
    clock.from = at;
    clock.rate = !playing ? 0 : backwards ? -play.speed : play.speed;
    if (backwards)
        m_cameraBackwards.insert(run->first);
    else
        m_cameraBackwards.erase(run->first);
}

bool EngineController::setCameraSetting(int source, const QString &camera, const QString &field, const QVariant &value)
{
    const SourceRecord *record = findSource(SourceId(source));
    if (!record || (record->kind != SourceKind::Title && record->kind != SourceKind::VirtualSet))
        return false;
    const std::string id = camera.isEmpty() ? resolveCamera(*record, airCamera(*record)) : camera.toStdString();
    if (id.empty())
        return false;
    const std::string name = field.toStdString();
    QString text;
    if (const CameraField *known = camera_field(name)) {
        bool ok = false;
        const double number = value.toDouble(&ok);
        if (!ok || !std::isfinite(number))
            return false;
        text = QString::number(std::clamp(number, known->from, known->to), 'g', 6);
    } else if (name == "mode") {
        text = value.toString();
        if (text == QLatin1String("still"))
            text.clear();
        if (!text.isEmpty() && text != QLatin1String("once") && text != QLatin1String("loop") &&
            text != QLatin1String("bounce"))
            return false;
    } else if (name == "reverse" || name == "auto") {
        text = value.toBool() ? QStringLiteral("1") : QStringLiteral("0");
    } else if (name == "speed") {
        text = QString::number(std::clamp(value.toDouble(), 10.0, 400.0), 'g', 6);
    } else {
        return false;
    }
    const SourceId base = record->id;
    setSourceSettings(source, {{QString::fromStdString(camera_key(id, name)), text}});
    record = findSource(base);
    if (name == "mode" && text.isEmpty()) { /* back to its place, or to the graphic's timeline */
        m_cameraRuns.erase({base, id});
        m_cameraBackwards.erase({base, id});
    } else if (name == "mode" || name == "reverse" || name == "speed") {
        reanchorCamera(*record, id, name);
        /* On the program, a move starts as soon as it is chosen. */
        const CameraPlay play = camera_play(record->settings, id);
        if (name == "mode" && play.automatic && !m_cameraRuns.count({base, id}) && m_programCameras.count({base, id}))
            cameraControl(source, QString::fromStdString(id), QStringLiteral("restart"));
    }
    syncCameraViews(); /* the views have the same settings */
    applyCameras(base);
    updateCameras();
    return true;
}

bool EngineController::adjustCamera(int source, const QString &camera, const QString &field, double by)
{
    const SourceRecord *record = findSource(SourceId(source));
    const CameraField *known = camera_field(field.toStdString());
    if (!record || !known)
        return false;
    const std::string id = camera.isEmpty() ? resolveCamera(*record, airCamera(*record)) : camera.toStdString();
    return setCameraSetting(source, camera, field, camera_value(record->settings, id, *known) + by);
}

void EngineController::resetCameraAdjust(int source, const QString &camera)
{
    const SourceRecord *record = findSource(SourceId(source));
    if (!record)
        return;
    const std::string id = camera.isEmpty() ? resolveCamera(*record, airCamera(*record)) : camera.toStdString();
    QVariantMap changes;
    for (const CameraField &field : kCameraFields)
        if (record->settings.count(camera_key(id, field.id)))
            changes.insert(QString::fromStdString(camera_key(id, field.id)), QString::number(field.base));
    setSourceSettings(source, changes);
    syncCameraViews();
    applyCameras(SourceId(source));
    updateCameras();
}

bool EngineController::selectCamera(int source, const QString &camera, const QString &target)
{
    const SourceRecord *record = findSource(SourceId(source));
    if (!record || (record->kind != SourceKind::Title && record->kind != SourceKind::VirtualSet))
        return false;
    const std::vector<CameraInfo> cameras = sourceCameras(*record);
    /* "" follows a graphic's own timeline; a Virtual Set has none. */
    if (!(camera.isEmpty() && record->kind == SourceKind::Title) &&
        std::none_of(cameras.begin(), cameras.end(),
                     [&](const CameraInfo &c) { return c.id == camera.toStdString(); }))
        return false;
    /* Studio mode: into the preview first, as a scene; with the scene on air
     * when the one there does not show the set. Where the scene has a camera
     * of its own for the source, that is the one that changes. */
    if (m_studioMode && target != QLatin1String("program")) {
        SceneId scene = m_preview;
        std::optional<std::uint64_t> place = cameraPlace(scene, record->id);
        if (!place)
            place = cameraPlace(scene = m_program, record->id);
        if (place) {
            if (scene != m_preview) {
                m_preview = scene;
                m_previewCameras.clear();
                m_selectedLayer = -1;
                emit selectionChanged();
            }
            /* Chosen by hand while a transition runs: the swap does not undo it. */
            m_previewAfter = 0;
            m_previewCamerasAfter.clear();
            m_previewCameras[record->id] = {camera.toStdString(), *place};
            commit();
            updateTitleSetups();
            return true;
        }
    }
    if (target == QLatin1String("preview"))
        return false;
    showCamera(record->id, cameraPlace(m_program, record->id).value_or(0), camera.toStdString());
    return true;
}

bool EngineController::showSceneCamera(int index, int source, const QString &camera, const QString &target)
{
    const SourceRecord *record = findSource(SourceId(source));
    if (index < 0 || index >= int(m_scenes.size()) || !record)
        return false;
    const SceneId scene = m_scenes[std::size_t(index)].id;
    const std::string id = camera.toStdString();
    const std::vector<CameraInfo> cameras = sourceCameras(*record);
    if (std::none_of(cameras.begin(), cameras.end(), [&](const CameraInfo &c) { return c.id == id; }) ||
        !cameraPlace(scene, record->id))
        return false;
    if (m_studioMode && target != QLatin1String("program")) {
        activateScene(index);
        return selectCamera(source, camera, QStringLiteral("preview"));
    }
    if (target == QLatin1String("preview"))
        return false;
    if (scene == m_program)
        return selectCamera(source, camera, QStringLiteral("program"));
    takeSceneCamera(scene, record->id, id);
    return true;
}

/* As a take of the preview: the camera changes with the scene, and what
 * leaves keeps the one it had until it is gone. */
void EngineController::takeSceneCamera(SceneId scene, SourceId source, const std::string &camera)
{
    if (deferChange(scene, [this, scene, source, camera] { takeSceneCamera(scene, source, camera); }))
        return;
    whenViewReady(QStringLiteral("program"), source, camera, [this, scene, source, camera] {
        SourceRecord *record = findSourceRecord(source);
        const auto place = findScene(scene) ? cameraPlace(scene, source) : std::nullopt;
        if (!record || !place || scene == m_program)
            return;
        finishTransition(false); /* before the cameras that leave are noted: it forgets them */
        m_leavingCameras[source] = {placeCamera(*record, *place), *place};
        setPlaceCamera(*record, *place, camera);
        for (const CameraInfo &info : sourceCameras(*record))
            if (info.id == camera)
                logEvent(QStringLiteral("camera\t%1 · %2\tprogram").arg(record->name, info.name));
        transitionTo(scene, true);
        if (!m_transitionActive) /* a cut */
            settleCameras();
        m_selectedLayer = -1;
        emit selectionChanged();
        commit();
        updateTitleSetups();
    });
}

/* On the program at once: the camera moves there, or, when the source's own
 * picture is not the one on air, it is a cut. */
void EngineController::showCamera(SourceId source, std::uint64_t place, const std::string &camera)
{
    m_previewCameras.erase(source);
    m_previewCamerasAfter.erase(source);
    const auto show = [this, source, place, camera] {
        if (SourceRecord *record = findSourceRecord(source))
            setPlaceCamera(*record, place, camera);
        commit();
        updateTitleSetups();
    };
    const SourceRecord *record = findSource(source);
    if (!record)
        return;
    if (!place && !m_drawnCameras.count(source)) {
        setSourceSettings(int(source), {{QStringLiteral("camera"), QString::fromStdString(camera)}});
        commit();
        updateTitleSetups();
        return;
    }
    const std::string from = resolveCamera(*record, placeCamera(*record, place)), to = resolveCamera(*record, camera);
    if (record->kind == SourceKind::VirtualSet && from != to && to != drawnCamera(*record)) {
        /* The view on air becomes that of the other camera, and moves there,
         * unless something else shows either of the two. */
        const auto shown = m_views.find(viewKey(source, from));
        const auto own = [&](const std::vector<Layer> &layers) {
            return std::any_of(layers.begin(), layers.end(), [&](const Layer &layer) {
                return layer.source == source && std::uint64_t(layer.id) != place &&
                       (layer.camera == from || (place && layer.camera.empty() && sourceCamera(*record) == from));
            });
        };
        const bool shared = m_leavingCameras.count(source) || m_views.count(viewKey(source, to)) ||
                            std::any_of(m_scenes.begin(), m_scenes.end(), [&](const Scene &scene) {
                                return own(scene.layers) ||
                                       std::any_of(scene.canvasLayers.begin(), scene.canvasLayers.end(),
                                                   [&](const auto &canvas) { return own(canvas.second); });
                            });
        if (shown != m_views.end() && !shown->second.window && !shared) {
            auto view = m_views.extract(shown);
            view.key() = viewKey(source, to);
            view.mapped().record.settings["camera"] = to;
            const auto moved = m_views.insert(std::move(view)).position;
            show();
            configureSet(moved->second.record);
            return;
        }
    }
    whenViewReady(place ? QStringLiteral("layer:%1").arg(place) : QStringLiteral("source:%1").arg(source), source, to,
                  show);
}

/* The camera a source is on changes without its own picture changing: that
 * stays on the camera it draws, and the new one is a view (or the reverse). */
void EngineController::setShownCamera(SourceRecord &record, const std::string &camera)
{
    const auto known = m_drawnCameras.find(record.id);
    const std::string drawn = known != m_drawnCameras.end() ? known->second : setting(record.settings, "camera");
    record.settings["camera"] = camera;
    if (resolveCamera(record, drawn) == sourceCamera(record))
        m_drawnCameras.erase(record.id);
    else
        m_drawnCameras[record.id] = drawn;
}

/* The preview goes to the program: its cameras become the ones the sources
 * are on, and the scene that leaves keeps the old ones until it is gone. */
void EngineController::takePreviewCameras()
{
    m_leavingCameras.clear();
    for (const auto &[id, pick] : std::exchange(m_previewCameras, {})) {
        SourceRecord *record = findSourceRecord(id);
        if (!record)
            continue;
        m_leavingCameras[id] = {placeCamera(*record, pick.layer), pick.layer};
        setPlaceCamera(*record, pick.layer, pick.camera);
        QString name;
        for (const CameraInfo &info : sourceCameras(*record))
            if (info.id == resolveCamera(*record, pick.camera))
                name = info.name;
        logEvent(QStringLiteral("camera\t%1 · %2\tprogram").arg(record->name, name));
    }
    m_previewCamerasAfter = m_swapScenes ? m_leavingCameras : CameraChoice{};
}

/* The change to the program is over: the cameras that left it are in the
 * preview if the scenes swap. */
void EngineController::settleCameras()
{
    m_leavingCameras.clear();
    if (!m_previewCamerasAfter.empty())
        m_previewCameras = std::exchange(m_previewCamerasAfter, {});
}

/* The T-bar went back: as before the take. */
void EngineController::returnCameras()
{
    m_previewCamerasAfter.clear();
    for (const auto &[id, pick] : std::exchange(m_leavingCameras, {}))
        if (SourceRecord *record = findSourceRecord(id)) {
            m_previewCameras[id] = {placeCamera(*record, pick.layer), pick.layer};
            setPlaceCamera(*record, pick.layer, pick.camera);
        }
}

/* Choices for sources that went, or that the preview no longer shows. */
void EngineController::pruneCameras()
{
    std::erase_if(m_drawnCameras, [this](const auto &drawn) { return !findSource(drawn.first); });
    std::erase_if(m_previewCameras, [this](const auto &choice) {
        const SourceRecord *record = findSource(choice.first);
        const std::uint64_t place = choice.second.layer;
        return !m_studioMode || !record ||
               resolveCamera(*record, choice.second.camera) == resolveCamera(*record, placeCamera(*record, place)) ||
               !anyLayer(m_preview, [&](const Layer &layer) {
                   return layer.source == choice.first &&
                          (place ? std::uint64_t(layer.id) == place && !layer.camera.empty() : layer.camera.empty());
               });
    });
}

/* A camera just chosen for the preview opens its picture first. */
bool EngineController::cameraWaits(const SourceRecord &record, const std::string &chosen) const
{
    const auto source = engine() ? engine()->source(cameraSource(record, resolveCamera(record, chosen))) : nullptr;
    if (source)
        source->prepare();
    return source && source->loading();
}

bool EngineController::previewCamerasLoading() const
{
    return std::any_of(m_previewCameras.begin(), m_previewCameras.end(), [this](const auto &choice) {
        const SourceRecord *record = findSource(choice.first);
        return record && cameraWaits(*record, choice.second.camera);
    });
}

/* A scene as the engine draws it with other cameras than the sources are on:
 * the scene itself, or a copy in the state (one of the scenes it holds may be
 * a copy too). slot: 1 the preview, 2 what leaves the program. */
SceneId EngineController::cameraScene(RenderState &state, SceneId id, const CameraChoice &choice, int slot,
                                      std::set<SceneId> &open) const
{
    const Scene *found = choice.empty() || !open.insert(id).second ? nullptr : state.find(id);
    if (!found)
        return id;
    Scene scene = *found;
    bool differs = false;
    const auto apply = [&](std::vector<Layer> &layers) {
        for (Layer &layer : layers) {
            if (const CameraPick *chosen = pickFor(choice, layer)) {
                const SourceRecord *record = findSource(layer.source);
                const SourceId shown =
                    record ? cameraSource(*record, resolveCamera(*record, chosen->camera)) : SourceId(0);
                /* Until it has a picture, the one there was. */
                if (!shown || (slot == 1 && cameraWaits(*record, chosen->camera)))
                    continue;
                layer.view = shown == record->id ? 0 : shown;
                differs = true;
                const auto filters = state.sourceFilters.find(layer.source);
                if (layer.view && filters != state.sourceFilters.end()) {
                    const std::vector<VideoFilter> copy = filters->second;
                    state.sourceFilters[layer.view] = copy;
                }
            } else if (const SceneId nested = shownScene(layer.source)) {
                const SceneId drawn = cameraScene(state, nested, choice, slot, open);
                if (drawn != nested) {
                    layer.shownScene = drawn;
                    differs = true;
                }
            }
        }
    };
    apply(scene.layers);
    for (auto &[canvas, layers] : scene.canvasLayers)
        apply(layers);
    open.erase(id);
    if (!differs)
        return id;
    /* The same id every time: the filters keep their state by it. */
    scene.id = (SceneId(slot) << 40) | id;
    if (state.held.count(id))
        state.held.insert(scene.id);
    if (!state.find(scene.id))
        state.scenes.push_back(std::move(scene));
    return (SceneId(slot) << 40) | id;
}

/* Once the view is ready, so the picture never blinks: until then the layer
 * shows what it showed. */
void EngineController::whenViewReady(const QString &target, SourceId source, const std::string &camera,
                                     std::function<void()> change)
{
    /* A newer choice for the same place replaces one that still waits. */
    const int ticket = ++m_viewTickets[target];
    const auto then = [this, target, ticket, change = std::move(change)] {
        if (m_viewTickets[target] == ticket)
            change();
    };
    const SourceRecord *record = findSource(source);
    if (!engine() || !record || stopped(record->settings)) {
        then();
        return;
    }
    const bool own = camera == drawnCamera(*record); /* the source's own picture */
    const QString key = viewKey(source, camera);
    if (!own) {
        m_comingViews.insert_or_assign(key, source);
        syncCameraViews();
    }
    const double deadline = engine()->clock() + 8.0;
    const auto poll = std::make_shared<std::function<void()>>();
    /* The timer holds the function; the function holds itself weakly. */
    *poll = [this, key, own, source, deadline, then, weak = std::weak_ptr(poll)] {
        const auto view = m_views.find(key);
        const auto opened = own                      ? engine()->source(source)
                            : view == m_views.end() ? nullptr
                                                    : engine()->source(view->second.record.id);
        if (opened)
            opened->prepare();
        if (opened && opened->loading() && engine()->clock() < deadline) {
            if (const auto again = weak.lock())
                QTimer::singleShot(15, this, [again] { (*again)(); });
            return;
        }
        then();
        if (own)
            return;
        m_comingViews.erase(key);
        syncCameraViews();
    };
    (*poll)();
}

void EngineController::setLayerCamera(int index, const QString &camera)
{
    std::vector<Layer> *layers = editLayers();
    if (!layers || index < 0 || index >= int(layers->size()))
        return;
    const std::uint64_t layer = std::uint64_t((*layers)[std::size_t(index)].id);
    const std::string id = camera.toStdString();
    const SourceId source = (*layers)[std::size_t(index)].source;
    const SourceRecord *record = findSource(source);
    const std::string shown = id.empty() && record ? sourceCamera(*record) : id;
    whenViewReady(QStringLiteral("layer:%1").arg(layer), source, shown, [this, layer, id] {
        const auto apply = [&](std::vector<Layer> &list) {
            for (Layer &candidate : list)
                if (std::uint64_t(candidate.id) == layer)
                    candidate.camera = id;
        };
        for (Scene &scene : m_scenes) {
            apply(scene.layers);
            for (auto &[canvas, list] : scene.canvasLayers)
                apply(list);
        }
        commit();
        emit selectionChanged();
    });
}

bool EngineController::setSceneCamera(int scene, int source, const QString &camera)
{
    const SourceRecord *record = findSource(SourceId(source));
    if (sceneItemState(scene, source) < 0 || !record)
        return false;
    const std::vector<CameraInfo> cameras = sourceCameras(*record);
    const std::string id = camera.toStdString();
    if (!id.empty() &&
        std::none_of(cameras.begin(), cameras.end(), [&](const CameraInfo &c) { return c.id == id; }))
        return false;
    const std::string shown = id.empty() ? sourceCamera(*record) : id;
    whenViewReady(QStringLiteral("scene:%1:%2").arg(scene).arg(source), record->id, shown, [this, scene, source, id] {
        Scene *found = findScene(SceneId(scene));
        if (!found)
            return;
        const auto apply = [&](std::vector<Layer> &list) {
            for (Layer &layer : list)
                if (layer.source == SourceId(source))
                    layer.camera = id;
        };
        apply(found->layers);
        for (auto &[canvas, list] : found->canvasLayers)
            apply(list);
        commit();
        emit selectionChanged();
    });
    return true;
}

/* Cameras that came into the program start their move, unless they are told
 * not to; those that left it wait at its start again. */
void EngineController::syncCameras()
{
    if (!engine() || m_syncingCameras)
        return;
    m_syncingCameras = true;
    std::set<CameraRef> now;
    for (const CameraRef &ref : programCameras()) {
        /* A graphic that is not listed yet has no known cameras: later. */
        const SourceRecord *record = findSource(ref.first);
        if (!record || stopped(record->settings))
            continue;
        const std::vector<CameraInfo> cameras = sourceCameras(*record);
        if (std::any_of(cameras.begin(), cameras.end(), [&](const CameraInfo &c) { return c.id == ref.second; }))
            now.insert(ref);
    }
    for (const CameraRef &ref : now) {
        const CameraPlay play = camera_play(findSource(ref.first)->settings, ref.second);
        if (!m_programCameras.count(ref) && play.automatic && !play.mode.empty())
            cameraControl(int(ref.first), QString::fromStdString(ref.second), QStringLiteral("restart"));
    }
    for (const CameraRef &ref : m_programCameras) {
        if (now.count(ref))
            continue;
        const SourceRecord *record = findSource(ref.first);
        if (record && m_transitionActive) { /* still on screen */
            now.insert(ref);
            continue;
        }
        const CameraPlay play = record ? camera_play(record->settings, ref.second) : CameraPlay{};
        if (record && play.automatic && !play.mode.empty() && m_cameraRuns.erase(ref)) {
            m_cameraBackwards.erase(ref);
            applyCameras(ref.first);
        }
    }
    m_programCameras = std::move(now);
    std::erase_if(m_cameraRuns, [this](const auto &run) { return !findSource(run.first.first); });
    updateCameras();
    m_syncingCameras = false;
}

/* The picture of a set's camera, made with flux-render-preview. */
static QString set_camera_picture(const SourceSettings &settings, const std::string &camera)
{
    const auto set = settings.find("set");
    const QString path = QStringLiteral(":/virtual-sets/%1-%2.jpg")
                             .arg(QString::fromStdString(set == settings.end() ? "newsroom" : set->second),
                                  QString::fromStdString(camera));
    return QFile::exists(path) ? QStringLiteral("qrc") + path : QString();
}

QVariantMap EngineController::cameraMap(const SourceRecord &record, const CameraInfo &camera) const
{
    const CameraPlay play = camera_play(record.settings, camera.id);
    const CameraClock clock = cameraClock(record, camera);
    const double now = engine() ? engine()->clock() : 0.0;
    const CameraRef ref{record.id, camera.id};
    bool backwards = m_cameraRuns.count(ref) ? m_cameraBackwards.count(ref) > 0 : play.reverse;
    if (clock.rate != 0)
        clock.position(now, &backwards);
    QVariantMap fields;
    for (const CameraField &field : kCameraFields)
        fields.insert(QString::fromLatin1(field.id), camera_value(record.settings, camera.id, field));
    return {{QStringLiteral("source"), int(record.id)},
            {QStringLiteral("sourceName"), record.name},
            {QStringLiteral("camera"), QString::fromStdString(camera.id)},
            {QStringLiteral("name"), camera.name},
            /* A graphic's come from its renderer (TitleOptions.qml). */
            {QStringLiteral("preview"),
             record.kind == SourceKind::VirtualSet ? set_camera_picture(record.settings, camera.id) : QString()},
            {QStringLiteral("length"), camera.length},
            {QStringLiteral("selected"), resolveCamera(record, airCamera(record)) == camera.id},
            {QStringLiteral("mode"), QString::fromStdString(play.mode)},
            {QStringLiteral("reverse"), play.reverse},
            {QStringLiteral("speed"), std::round(play.speed * 100.0)},
            {QStringLiteral("auto"), play.automatic},
            {QStringLiteral("playing"), clock.playing(now)},
            /* Neither at rest nor on the graphic's own timeline. */
            {QStringLiteral("started"), m_cameraRuns.count(ref) > 0},
            {QStringLiteral("ended"), clock.ended(now)},
            {QStringLiteral("backwards"), backwards},
            {QStringLiteral("adjusted"), !(play.adjust == flux::render::CameraAdjust{})},
            {QStringLiteral("fields"), fields}};
}

void EngineController::updateCameras()
{
    const std::set<CameraRef> preview = m_studioMode ? sceneCameras(m_preview, m_previewCameras) : std::set<CameraRef>{};
    const std::set<CameraRef> program = programCameras();
    QVariantList list;
    double soonest = -1;
    const double now = engine() ? engine()->clock() : 0.0;
    for (const SourceRecord &record : m_sources) {
        if (record.kind != SourceKind::Title && record.kind != SourceKind::VirtualSet)
            continue;
        /* The one its scenes go to the program with at the next take. */
        const std::string next = resolveCamera(record, nextCamera(record));
        for (const CameraInfo &camera : sourceCameras(record)) {
            QVariantMap entry = cameraMap(record, camera);
            entry.insert(QStringLiteral("previewed"), next == camera.id);
            entry.insert(QStringLiteral("inProgram"), program.count({record.id, camera.id}) > 0);
            entry.insert(QStringLiteral("inPreview"), preview.count({record.id, camera.id}) > 0);
            list.append(entry);
            const CameraClock clock = cameraClock(record, camera);
            if (clock.playing(now) && clock.mode == CameraClock::Mode::Once) {
                const double at = clock.position(now);
                const double left = (clock.rate > 0 ? clock.length - at : at) / std::fabs(clock.rate);
                soonest = soonest < 0 ? left : std::min(soonest, left);
            }
        }
    }
    if (soonest >= 0) /* a move that plays once ends then */
        m_cameraTimer.start(int(soonest * 1000.0) + 20);
    else
        m_cameraTimer.stop();
    if (list == m_cameras)
        return;
    m_cameras = list;
    emit camerasChanged();
    /* A graphic's tiles have their choice from its setup. */
    QTimer::singleShot(0, this, &EngineController::updateTitleSetups);
}

QVariantMap EngineController::cameraState(int source, const QString &camera) const
{
    for (const QVariant &entry : m_cameras) {
        QVariantMap map = entry.toMap();
        if (map.value(QStringLiteral("source")).toInt() != source ||
            (camera.isEmpty() ? !map.value(QStringLiteral("selected")).toBool()
                              : map.value(QStringLiteral("camera")).toString() != camera))
            continue;
        map.insert(QStringLiteral("position"),
                   cameraPosition(source, map.value(QStringLiteral("camera")).toString()));
        return map;
    }
    return {};
}

double EngineController::cameraPosition(int source, const QString &camera) const
{
    const SourceRecord *record = findSource(SourceId(source));
    if (!record || !engine())
        return 0;
    const std::string id = camera.isEmpty() ? resolveCamera(*record, airCamera(*record)) : camera.toStdString();
    for (const CameraInfo &info : sourceCameras(*record))
        if (info.id == id)
            return cameraClock(*record, info).position(engine()->clock());
    return 0;
}

QVariantList EngineController::cameraFields() const
{
    struct Text {
        const char *id;
        QString label, unit;
        int decimals;
    };
    const Text texts[] = {
        {"right", tr("Left / right"), tr("m"), 2},  {"up", tr("Down / up"), tr("m"), 2},
        {"forward", tr("Back / forward"), tr("m"), 2}, {"pan", tr("Pan"), QStringLiteral("°"), 1},
        {"tilt", tr("Tilt"), QStringLiteral("°"), 1},  {"zoom", tr("Zoom"), QStringLiteral("%"), 0},
        {"blur", tr("Depth of field"), QStringLiteral("%"), 0}, {"focus", tr("Focus distance"), tr("m"), 1},
    };
    QVariantList list;
    for (const CameraField &field : kCameraFields)
        for (const Text &text : texts)
            if (qstrcmp(text.id, field.id) == 0)
                list.append(QVariantMap{{QStringLiteral("id"), QString::fromLatin1(field.id)},
                                        {QStringLiteral("label"), text.label},
                                        {QStringLiteral("unit"), text.unit},
                                        {QStringLiteral("decimals"), text.decimals},
                                        {QStringLiteral("from"), field.from},
                                        {QStringLiteral("to"), field.to},
                                        {QStringLiteral("base"), field.base},
                                        {QStringLiteral("step"), field.step}});
    return list;
}
