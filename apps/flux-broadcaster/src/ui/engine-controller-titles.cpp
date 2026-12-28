/* The title sources' own options: camera, Scene Masks, cue when they come
 * into the program and uncue before they leave it. */

#include "engine-controller.h"

#include "engine/sources/title-source.h"

#include <flux-render/sets.h>

#include <QByteArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

using namespace flux::broadcaster::engine;

namespace {

/* A mask value of the source's settings, "mask.<layer>.<field>". */
QString maskValue(const SourceSettings &settings, const QString &layer, const char *field, const QString &fallback)
{
    const auto found = settings.find(("mask." + layer + "." + QLatin1String(field)).toStdString());
    return found == settings.end() ? fallback : QString::fromStdString(found->second);
}

bool flag(const SourceSettings &settings, const char *key, bool fallback = false)
{
    const auto found = settings.find(key);
    return found == settings.end() ? fallback : found->second == "1";
}

std::string value(const SourceSettings &settings, const char *key)
{
    const auto found = settings.find(key);
    return found == settings.end() ? std::string() : found->second;
}

} // namespace

/* The visible sources of a scene; a scene source also brings those of the
 * scene it shows (and so on). */
std::set<SourceId> EngineController::sceneSources(SceneId id) const
{
    std::set<SourceId> sources;
    std::set<SceneId> visited;
    std::vector<SceneId> pending{id};
    while (!pending.empty()) {
        const SceneId current = pending.back();
        pending.pop_back();
        if (!visited.insert(current).second)
            continue;
        const Scene *scene = findScene(current);
        if (!scene)
            continue;
        const auto add = [&](const std::vector<Layer> &layers) {
            for (const Layer &layer : layers) {
                if (!layer.visible)
                    continue;
                sources.insert(layer.source);
                if (const SceneId nested = shownScene(layer.source))
                    pending.push_back(nested);
                if (const SourceRecord *record = findSource(layer.source))
                    for (const SceneId input : inputScenes(*record))
                        pending.push_back(input);
            }
        };
        add(scene->layers);
        for (const auto &[canvas, layers] : scene->canvasLayers)
            add(layers);
    }
    return sources;
}

SceneId EngineController::maskScene(const QString &value) const
{
    if (!value.startsWith(QLatin1String("view:")))
        return SceneId(value.toULongLong());
    const auto found = m_views.find(value);
    return found == m_views.end() ? 0 : found->second.scene.id;
}

std::vector<SceneId> EngineController::inputScenes(const SourceRecord &record) const
{
    std::vector<SceneId> scenes;
    if (record.kind == SourceKind::Title) {
        for (const auto &[key, text] : record.settings)
            if (key.starts_with("mask.") && key.ends_with(".scene"))
                if (const SceneId scene = maskScene(QString::fromStdString(text)))
                    scenes.push_back(scene);
    } else if (record.kind == SourceKind::VirtualSet) {
        for (const flux::render::SetInfo &set : flux::render::builtin_sets())
            if (set.id == value(record.settings, "set"))
                for (const flux::render::PictureSlot &slot : set.places)
                    if (const SceneId scene = SceneId(std::strtoull(value(record.settings, slot.id.c_str()).c_str(),
                                                                    nullptr, 10)))
                        scenes.push_back(scene);
    }
    return scenes;
}

bool EngineController::isVirtualSet(const SourceRecord &record) const
{
    if (record.kind == SourceKind::VirtualSet)
        return true;
    if (record.kind != SourceKind::Title)
        return false;
    const QVariantMap title = motionTitle(QString::fromStdString(value(record.settings, "title")));
    return title.value(QStringLiteral("meta")).toMap().value(QStringLiteral("typeIcon")).toString() ==
           QLatin1String("title-type-virtual-set");
}

/* The views the graphics' windows ask for are opened, kept in step with the
 * set they copy, and closed when nothing asks for them. */
void EngineController::syncCameraViews()
{
    if (!engine())
        return;
    std::map<QString, SourceRecord> wanted;
    const auto want = [&wanted](const QString &view, const SourceRecord &set) {
        SourceRecord copy = set;
        copy.settings["camera"] = view.section(QLatin1Char(':'), 2).toStdString();
        copy.settings.erase("cueOnActive");
        wanted.emplace(view, std::move(copy));
    };
    const std::map<QString, SourceId> layered = layerViews();
    for (const auto &[view, id] : layered)
        if (const SourceRecord *set = findSource(id))
            want(view, *set);
    std::set<QString> windows;
    for (const SourceRecord &record : m_sources) {
        if (record.kind != SourceKind::Title)
            continue;
        for (const auto &[key, text] : record.settings) {
            const QString view = QString::fromStdString(text);
            if (!key.starts_with("mask.") || !key.ends_with(".scene") || !view.startsWith(QLatin1String("view:")))
                continue;
            const SourceRecord *set = findSource(SourceId(view.section(QLatin1Char(':'), 1, 1).toULongLong()));
            /* Its title may not be listed yet: what a saved view names is a set. */
            if (!set || set == &record || (set->kind != SourceKind::Title && set->kind != SourceKind::VirtualSet) ||
                flag(set->settings, "stopped"))
                continue;
            windows.insert(view);
            want(view, *set);
        }
    }
    /* A graphic with a 9:16 design has a second source drawing that one, as
     * long as there is a canvas taller than wide. */
    const auto isTall = [](const auto &canvas) { return canvas.height > canvas.width; };
    if (isTall(m_canvas) || std::any_of(m_canvases.begin(), m_canvases.end(), [&](const CanvasInfo &info) {
            return isTall(info);
        }))
        for (const SourceRecord &record : m_sources) {
            if (record.kind != SourceKind::Title)
                continue;
            const QVariantMap title = motionTitle(QString::fromStdString(value(record.settings, "title")));
            if (!title.value(QStringLiteral("meta")).toMap().value(QStringLiteral("portrait")).toBool())
                continue;
            SourceRecord copy = record;
            copy.settings["format"] = "portrait";
            copy.settings.erase("cueOnActive");
            wanted.emplace(tallViewKey(record.id), std::move(copy));
        }
    bool changed = false;
    for (auto it = m_views.begin(); it != m_views.end();) {
        const auto entry = wanted.find(it->first);
        /* Another set or title: opened anew. */
        const bool keep = entry != wanted.end() && entry->second.kind == it->second.record.kind &&
                          value(entry->second.settings, "title") == value(it->second.record.settings, "title") &&
                          value(entry->second.settings, "set") == value(it->second.record.settings, "set");
        if (keep) {
            ++it;
            continue;
        }
        engine()->destroySource(it->second.record.id);
        it = m_views.erase(it);
        changed = true;
    }
    for (auto &[key, copy] : wanted) {
        const auto found = m_views.find(key);
        if (found != m_views.end()) {
            copy.id = found->second.record.id;
            if (windows.count(key) && !std::exchange(found->second.window, true) && copy.kind == SourceKind::Title) {
                const auto title = std::dynamic_pointer_cast<TitleSource>(engine()->source(copy.id));
                if (!title || !title->cueStatus().active)
                    engine()->cueTitle(copy.id, true, 0);
            }
            found->second.window = windows.count(key) > 0;
            if (copy.settings == found->second.record.settings)
                continue;
            found->second.record.settings = copy.settings;
            if (copy.kind == SourceKind::VirtualSet)
                configureSet(found->second.record);
            else
                applyTitleOptions(found->second.record);
            changed = true;
            continue;
        }
        std::string error;
        copy.id = engine()->createSource(copy.kind, copy.settings, error, 0);
        if (!copy.id)
            continue;
        CameraView view;
        view.record = copy;
        view.window = windows.count(key) > 0;
        view.scene.id = m_nextSceneId++;
        view.scene.name = "camera view";
        Layer layer;
        layer.id = m_nextLayerId++;
        layer.source = copy.id;
        layer.eye = layer.visible = true;
        layer.transform.width = float(m_canvas.width);
        layer.transform.height = float(m_canvas.height);
        view.scene.layers.push_back(layer);
        m_views.emplace(key, std::move(view));
        if (copy.kind == SourceKind::Title) {
            applyTitleOptions(m_views.at(key).record);
            /* A window shows its set whatever happens to it elsewhere; a layer
             * the graphic as it is. One on air is joined where it is: a
             * cue would start it again on the program as well. */
            const auto base = std::dynamic_pointer_cast<TitleSource>(engine()->source(baseSource(copy.id)));
            const auto title = std::dynamic_pointer_cast<TitleSource>(engine()->source(copy.id));
            if (base && title && base->cueStatus().active)
                title->join(*base, m_cuedRows.value(int(baseSource(copy.id)), -1));
            else if (m_views.at(key).window)
                engine()->cueTitle(copy.id, true, 0);
        } else {
            configureSet(m_views.at(key).record);
        }
        changed = true;
    }
    if (changed)
        pushState();
}

void EngineController::closeCameraViews()
{
    for (const auto &[key, view] : m_views)
        if (engine())
            engine()->destroySource(view.record.id);
    m_views.clear();
}

/* The scene a scene source shows, 0 for any other source. */
SceneId EngineController::shownScene(SourceId source) const
{
    const SourceRecord *record = findSource(source);
    if (!record || record->kind != SourceKind::Scene)
        return 0;
    const auto found = record->settings.find("scene");
    return found == record->settings.end() ? 0 : SceneId(QString::fromStdString(found->second).toULongLong());
}

/* The keys are the OBS title source's (PROP_CAMERA_OVERRIDE, scene_mask_*),
 * with a mask's scene named as the engine shares it. */
void EngineController::applyTitleOptions(SourceId id)
{
    if (const SourceRecord *record = findSource(id))
        applyTitleOptions(*record);
}

void EngineController::applyTitleOptions(const SourceRecord &source)
{
    const SourceRecord drawn = drawnRecord(source);
    const SourceRecord *record = &drawn;
    if (!engine() || record->kind != SourceKind::Title)
        return;
    QJsonObject options{
        {QStringLiteral("camera_override"), QString::fromStdString(value(record->settings, "camera"))},
        {QStringLiteral("scene_masks_clip_to_bounds"), flag(record->settings, "clipMasks", true)},
        {QStringLiteral("camera_plays"), cameraPlays(*record)},
    };
    std::set<QString> masks;
    for (const auto &[key, text] : record->settings)
        if (key.starts_with("mask."))
            masks.insert(QString::fromStdString(key.substr(5, key.rfind('.') - 5)));
    for (const QString &layer : masks) {
        const QString prefix = "scene_mask_" +
                               QString::fromLatin1(layer.toUtf8().toBase64(QByteArray::Base64UrlEncoding |
                                                                           QByteArray::OmitTrailingEquals)) +
                               "_";
        const SceneId scene = maskScene(maskValue(record->settings, layer, "scene", "0"));
        options.insert(prefix + "scene",
                       findScene(scene) ? QString::fromStdString(Engine::sceneFeedName(scene)) : QString());
        options.insert(prefix + "zoom_percent", maskValue(record->settings, layer, "zoom", "100").toDouble());
        options.insert(prefix + "x", maskValue(record->settings, layer, "x", "0").toDouble());
        options.insert(prefix + "y", maskValue(record->settings, layer, "y", "0").toDouble());
        options.insert(prefix + "move_with_mask", maskValue(record->settings, layer, "move", "1") == "1");
        options.insert(prefix + "box_mode", maskValue(record->settings, layer, "box", "0").toInt());
        options.insert(prefix + "box_anchor", maskValue(record->settings, layer, "anchor", "4").toInt());
    }
    engine()->setTitleOptions(record->id, QJsonDocument(options).toJson(QJsonDocument::Compact).toStdString());
}

void EngineController::setTitleOption(int source, const QString &key, const QString &text)
{
    const SourceRecord *record = findSource(SourceId(source));
    if (!record || record->kind != SourceKind::Title)
        return;
    if (key == QLatin1String("camera")) {
        selectCamera(source, text);
        return;
    }
    setSourceSettings(source, {{key, text}});
    syncTitleSources();
    updateTitleSetups();
}

void EngineController::syncTitleSources()
{
    if (!engine())
        return;
    syncCameraViews();
    std::map<SceneId, std::vector<SourceId>> feeds;
    for (const auto &[key, view] : m_views)
        if (view.record.kind == SourceKind::Title)
            for (const SceneId scene : inputScenes(view.record))
                feeds[scene].push_back(view.record.id);
    const std::set<SourceId> program = programSources();
    std::set<SourceId> inProgram;
    for (SourceRecord &record : m_sources) {
        if (record.kind != SourceKind::Title)
            continue;
        for (auto &[key, text] : record.settings) {
            if (!key.starts_with("mask.") || !key.ends_with(".scene"))
                continue;
            const SceneId scene = maskScene(QString::fromStdString(text));
            if (!scene)
                continue;
            if (findScene(scene))
                feeds[scene].push_back(record.id);
            else {
                /* The scene is gone; its id may be given to a new one. */
                text = "0";
            }
        }
        /* Unchanged options are not sent again. */
        applyTitleOptions(record.id);
        if (!program.count(record.id)) {
            if (!m_programTitles.count(record.id) || !flag(record.settings, "cueOnActive"))
                continue;
            /* Still on screen while it transitions out; then it is taken
             * off, so it starts from nothing the next time. Unless another
             * source on the program shows the same title. */
            if (m_transitionActive)
                inProgram.insert(record.id);
            else if (std::none_of(m_sources.begin(), m_sources.end(), [&](const SourceRecord &other) {
                         return program.count(other.id) && other.kind == SourceKind::Title &&
                                value(other.settings, "title") == value(record.settings, "title");
                     }))
            {
                engine()->cueTitle(record.id, false, 0);
                cueViews(record.id, false, 0);
            }
            continue;
        }
        if (!m_programTitles.count(record.id) && flag(record.settings, "cueOnActive")) {
            /* Cued when the transition to the program has ended. */
            if (m_transitionActive)
                continue;
            engine()->cueTitle(record.id, true, 0);
            cueViews(record.id, true, 0);
        }
        inProgram.insert(record.id);
    }
    m_programTitles = std::move(inProgram);
    engine()->setSceneFeeds(std::move(feeds));
    syncCameras();
}

void EngineController::updateTitleSetups()
{
    if (!engine())
        return;
    const std::set<SourceId> program = programSources();
    const std::set<SourceId> preview = m_studioMode ? sceneSources(m_preview) : std::set<SourceId>{};
    QVariantList setups;
    for (const SourceRecord &record : m_sources) {
        if (record.kind != SourceKind::Title)
            continue;
        const QString titleId = QString::fromStdString(value(record.settings, "title"));
        const QVariantMap title = motionTitle(titleId);
        const QVariantMap meta = title.value(QStringLiteral("meta")).toMap();
        /* A scene's id as a number, a camera view as its name. */
        const auto sceneValue = [](const QString &text) {
            return text.startsWith(QLatin1String("view:")) ? QVariant(text) : QVariant(text.toInt());
        };
        QVariantList masks;
        for (const QVariant &entry : meta.value(QStringLiteral("masks")).toList()) {
            const QVariantMap mask = entry.toMap();
            const QString layer = mask.value(QStringLiteral("id")).toString();
            masks.append(QVariantMap{
                {QStringLiteral("id"), layer},
                {QStringLiteral("name"), mask.value(QStringLiteral("name"))},
                {QStringLiteral("surface"), mask.value(QStringLiteral("surface")).toBool()},
                {QStringLiteral("scene"), sceneValue(maskValue(record.settings, layer, "scene", "0"))},
                {QStringLiteral("x"), maskValue(record.settings, layer, "x", "0").toDouble()},
                {QStringLiteral("y"), maskValue(record.settings, layer, "y", "0").toDouble()},
                {QStringLiteral("zoom"), maskValue(record.settings, layer, "zoom", "100").toDouble()},
                {QStringLiteral("move"), maskValue(record.settings, layer, "move", "1") == "1"},
                {QStringLiteral("box"), maskValue(record.settings, layer, "box", "0").toInt()},
                {QStringLiteral("anchor"), maskValue(record.settings, layer, "anchor", "4").toInt()},
            });
        }
        /* A scene that holds the source cannot be inside it. */
        QVariantList scenes;
        for (const Scene &scene : m_scenes) {
            const bool holds = std::any_of(scene.layers.begin(), scene.layers.end(),
                                           [&](const Layer &layer) { return layer.source == record.id; }) ||
                               std::any_of(scene.canvasLayers.begin(), scene.canvasLayers.end(), [&](const auto &c) {
                                   return std::any_of(c.second.begin(), c.second.end(), [&](const Layer &layer) {
                                       return layer.source == record.id;
                                   });
                               });
            if (!holds)
                scenes.append(QVariantMap{{QStringLiteral("id"), int(scene.id)},
                                          {QStringLiteral("name"), QString::fromStdString(scene.name)}});
        }
        /* The cameras of the collection's virtual sets, for panel graphics
         * (a set's own windows do not take them: a view of itself). */
        if (!isVirtualSet(record))
            for (const SourceRecord &set : m_sources) {
                if (!isVirtualSet(set))
                    continue;
                const auto offer = [&](const QString &camera, const QString &name) {
                    scenes.append(QVariantMap{
                        {QStringLiteral("id"), QStringLiteral("view:%1:%2").arg(set.id).arg(camera)},
                        {QStringLiteral("name"), QStringLiteral("%1 · %2").arg(set.name, name)}});
                };
                if (set.kind == SourceKind::VirtualSet) {
                    for (const flux::render::SetInfo &info : flux::render::builtin_sets())
                        if (info.id == value(set.settings, "set"))
                            for (const flux::render::CameraPreset &camera : info.cameras)
                                offer(QString::fromStdString(camera.id), QString::fromStdString(camera.name));
                } else {
                    const QVariantMap shown = motionTitle(QString::fromStdString(value(set.settings, "title")));
                    for (const QVariant &camera :
                         shown.value(QStringLiteral("meta")).toMap().value(QStringLiteral("cameras")).toList()) {
                        const QVariantMap entry = camera.toMap();
                        offer(entry.value(QStringLiteral("id")).toString(),
                              entry.value(QStringLiteral("name")).toString());
                    }
                }
            }
        const int protocol = engine()->motion()->protocol();
        setups.append(QVariantMap{
            {QStringLiteral("source"), int(record.id)},
            {QStringLiteral("name"), record.name},
            {QStringLiteral("title"), titleId},
            {QStringLiteral("inProgram"), program.count(record.id) > 0},
            {QStringLiteral("inPreview"), preview.count(record.id) > 0},
            {QStringLiteral("running"), value(record.settings, "stopped") != "1"},
            {QStringLiteral("supported"), protocol == 0 || protocol >= 4},
            {QStringLiteral("camera"), QString::fromStdString(airCamera(record))},
            {QStringLiteral("previewCamera"), QString::fromStdString(nextCamera(record))},
            {QStringLiteral("cameras"), meta.value(QStringLiteral("cameras")).toList()},
            {QStringLiteral("cueOnActive"), flag(record.settings, "cueOnActive")},
            {QStringLiteral("uncueBeforeTransition"), flag(record.settings, "uncueBeforeTransition")},
            {QStringLiteral("clipMasks"), flag(record.settings, "clipMasks", true)},
            {QStringLiteral("masks"), masks},
            {QStringLiteral("scenes"), scenes},
        });
    }
    if (setups != m_titleSetups) {
        m_titleSetups = setups;
        emit titleSetupsChanged();
    }
    syncCameras();
}

void EngineController::setUncueEnabled(bool enabled)
{
    if (m_uncueEnabled == enabled)
        return;
    m_uncueEnabled = enabled;
    emit uncueEnabledChanged();
    commit();
}

bool EngineController::sceneLoading(SceneId id) const
{
    if (!engine())
        return false;
    for (const SourceId source : sceneSources(id)) {
        const auto found = engine()->source(source);
        if (found) {
            found->prepare();
            if (found->loading())
                return true;
        }
    }
    /* The other cameras its layers show. */
    const Scene *scene = findScene(id);
    const auto waits = [this](const std::vector<Layer> &layers) {
        return std::any_of(layers.begin(), layers.end(), [this](const Layer &layer) {
            const auto view = layer.visible ? engine()->source(layerView(layer)) : nullptr;
            if (view)
                view->prepare();
            return view && view->loading();
        });
    };
    return scene && (waits(scene->layers) ||
                     std::any_of(scene->canvasLayers.begin(), scene->canvasLayers.end(),
                                 [&](const auto &canvas) { return waits(canvas.second); }));
}

bool EngineController::deferForLoading(SceneId next, std::function<void()> again)
{
    /* The wait is over: this is the change it asked for. */
    if (m_loadingRetry)
        return false;
    /* A newer change replaces the one that waits. */
    m_loadingTimer.stop();
    m_loadingTimer.disconnect(this);
    /* With the cameras it is previewed with. */
    const auto loading = [this, next] {
        return sceneLoading(next) || (next == m_preview && previewCamerasLoading());
    };
    if ((next == m_program && m_previewCameras.empty()) || !loading())
        return false;
    const double deadline = engine()->clock() + 8.0;
    m_loadingTimer.setInterval(50);
    connect(&m_loadingTimer, &QTimer::timeout, this, [this, loading, deadline, again] {
        if (loading() && engine()->clock() < deadline)
            return;
        m_loadingTimer.stop();
        m_loadingRetry = true;
        again();
        m_loadingRetry = false;
    });
    m_loadingTimer.start();
    return true;
}

void EngineController::holdLoadingScenes()
{
    m_held.clear();
    m_holdTimer.stop();
    m_holdTimer.disconnect(this);
    for (const SceneId id : {m_program, m_preview})
        if (id && sceneLoading(id))
            m_held.insert(id);
    if (m_held.empty())
        return;
    const double deadline = engine()->clock() + 10.0;
    m_holdTimer.setInterval(50);
    connect(&m_holdTimer, &QTimer::timeout, this, [this, deadline] {
        const bool late = engine()->clock() >= deadline;
        if (std::erase_if(m_held, [&](SceneId id) { return late || !sceneLoading(id); }))
            pushState();
        if (m_held.empty())
            m_holdTimer.stop();
    });
    m_holdTimer.start();
    pushState();
}

bool EngineController::deferForUncue(SceneId next, std::function<void()> again)
{
    /* The wait is over: this is the change it asked for. */
    if (m_uncuePolls < 0)
        return false;
    m_uncueTimer.stop();
    m_uncueThen = nullptr;
    m_uncueWaiting.clear();
    if (!m_uncueEnabled || !engine() || next == m_program)
        return false;
    std::set<SourceId> staying = sceneSources(next);
    staying.merge(keyedSources());
    for (const SourceId id : sceneSources(m_program)) {
        const SourceRecord *record = findSource(id);
        if (!record || record->kind != SourceKind::Title || staying.count(id) ||
            !flag(record->settings, "uncueBeforeTransition"))
            continue;
        const auto title = std::dynamic_pointer_cast<TitleSource>(engine()->source(id));
        if (!title)
            continue;
        const MotionCueStatus cue = title->cueStatus();
        if (!cue.active && !cue.pending)
            continue;
        title->uncue();
        m_uncueWaiting.push_back(id);
    }
    if (m_uncueWaiting.empty())
        return false;
    m_uncueThen = std::move(again);
    m_uncuePolls = 0;
    m_uncueTimer.setInterval(50);
    m_uncueTimer.disconnect(this);
    connect(&m_uncueTimer, &QTimer::timeout, this, [this] {
        const bool busy = std::any_of(m_uncueWaiting.begin(), m_uncueWaiting.end(), [this](SourceId id) {
            const auto title = std::dynamic_pointer_cast<TitleSource>(engine()->source(id));
            return title && (title->cueStatus().active || title->cueStatus().pending);
        });
        /* A stalled outro (a lost renderer): go on after 20 s. */
        if (busy && ++m_uncuePolls < 400)
            return;
        m_uncueTimer.stop();
        m_uncueWaiting.clear();
        const auto then = std::exchange(m_uncueThen, nullptr);
        m_uncuePolls = -1;
        if (then)
            then();
        m_uncuePolls = 0;
    });
    m_uncueTimer.start();
    return true;
}
