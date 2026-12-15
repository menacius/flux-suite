#include "engine-controller.h"

#include "engine/sources/camera-source.h"
#include "engine/sources/graphics-capture-source.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <QtQml/qqmlengine.h>

#include <algorithm>
#include <cmath>
#include <map>

using namespace flux::broadcaster::engine;

namespace {

Engine *g_engine = nullptr;
EngineController *g_controller = nullptr;

QString kind_label(SourceKind kind)
{
    switch (kind) {
    case SourceKind::TestPattern: return QObject::tr("Test pattern");
    case SourceKind::Color: return QObject::tr("Colour");
    case SourceKind::Display: return QObject::tr("Display capture");
    case SourceKind::Window: return QObject::tr("Window capture");
    case SourceKind::Camera: return QObject::tr("Camera");
    case SourceKind::Image: return QObject::tr("Image");
    }
    return {};
}

QString kind_icon(SourceKind kind)
{
    switch (kind) {
    case SourceKind::Display: return QStringLiteral("source-display");
    case SourceKind::Window: return QStringLiteral("source-window");
    case SourceKind::Camera: return QStringLiteral("source-camera");
    case SourceKind::Image: return QStringLiteral("source-image");
    case SourceKind::Color: return QStringLiteral("source-color");
    case SourceKind::TestPattern: return QStringLiteral("source-test-pattern");
    }
    return QStringLiteral("scene");
}

} // namespace

void EngineController::setEngine(Engine *engine)
{
    g_engine = engine;
}

Engine *EngineController::engine()
{
    return g_engine;
}

EngineController *EngineController::create(QQmlEngine *, QJSEngine *)
{
    if (!g_controller) {
        g_controller = new EngineController;
        QJSEngine::setObjectOwnership(g_controller, QJSEngine::CppOwnership);
    }
    return g_controller;
}

EngineController::EngineController(QObject *parent) : QObject(parent)
{
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(500);
    connect(&m_saveTimer, &QTimer::timeout, this, [this] { save(); });

    m_transitionTimer.setSingleShot(true);
    connect(&m_transitionTimer, &QTimer::timeout, this, [this] {
        m_transitionActive = false;
        emit transitionChanged();
        commit(false);
    });

    m_statsTimer.setInterval(250);
    connect(&m_statsTimer, &QTimer::timeout, this, &EngineController::pollStats);
    m_statsTimer.start();

    load();
    commit();
    /* Development aid: FLUX_BROADCASTER_TEST_FADE_AT=<seconds> starts a fade
     * then (and selects the top source), for checks without input. */
    bool ok = false;
    const double fadeAt = qEnvironmentVariable("FLUX_BROADCASTER_TEST_FADE_AT").toDouble(&ok);
    if (ok && fadeAt >= 0) {
        QTimer::singleShot(int(fadeAt * 1000), this, [this] {
            fade();
            selectLayer(0);
        });
    }

    /* A pending save must not be lost on exit. */
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this] { save(); });
}

/* ---- lookups ---- */

Scene *EngineController::findScene(SceneId id)
{
    for (Scene &scene : m_scenes)
        if (scene.id == id)
            return &scene;
    return nullptr;
}

const Scene *EngineController::findScene(SceneId id) const
{
    for (const Scene &scene : m_scenes)
        if (scene.id == id)
            return &scene;
    return nullptr;
}

int EngineController::indexOf(SceneId id) const
{
    for (std::size_t i = 0; i < m_scenes.size(); ++i)
        if (m_scenes[i].id == id)
            return int(i);
    return -1;
}

const EngineController::SourceRecord *EngineController::findSource(SourceId id) const
{
    for (const SourceRecord &record : m_sources)
        if (record.id == id)
            return &record;
    return nullptr;
}

Layer *EngineController::selected()
{
    Scene *scene = findScene(editSceneId());
    if (!scene || m_selectedLayer < 0 || m_selectedLayer >= int(scene->layers.size()))
        return nullptr;
    return &scene->layers[std::size_t(m_selectedLayer)];
}

/* ---- properties ---- */

QVariantList EngineController::scenes() const
{
    QVariantList list;
    for (const Scene &scene : m_scenes) {
        list.append(QVariantMap{
            {QStringLiteral("name"), QString::fromStdString(scene.name)},
            {QStringLiteral("layerCount"), int(scene.layers.size())},
        });
    }
    return list;
}

QVariantList EngineController::layers() const
{
    QVariantList list;
    const Scene *scene = findScene(editSceneId());
    if (!scene || !g_engine)
        return list;
    for (const Layer &layer : scene->layers) {
        const SourceRecord *source = findSource(layer.source);
        list.append(QVariantMap{
            {QStringLiteral("name"), source ? source->name : tr("Missing source")},
            {QStringLiteral("kind"), source ? kind_label(source->kind) : QString()},
            {QStringLiteral("icon"), source ? kind_icon(source->kind) : QStringLiteral("scene")},
            {QStringLiteral("status"), QString::fromStdString(g_engine->sourceStatus(layer.source))},
            {QStringLiteral("visible"), layer.visible},
            {QStringLiteral("locked"), layer.locked},
        });
    }
    return list;
}

QVariantMap EngineController::layer() const
{
    const Scene *scene = findScene(editSceneId());
    if (!scene || m_selectedLayer < 0 || m_selectedLayer >= int(scene->layers.size()) || !g_engine)
        return {};
    const Layer &layer = scene->layers[std::size_t(m_selectedLayer)];
    const SourceRecord *source = findSource(layer.source);
    LayerTransform t = layer.transform;
    if (t.fit) {
        const auto [w, h] = g_engine->sourceSize(layer.source);
        t = fit_to_canvas(m_canvas, w, h, t);
    }
    return QVariantMap{
        {QStringLiteral("name"), source ? source->name : tr("Missing source")},
        {QStringLiteral("kind"), source ? kind_label(source->kind) : QString()},
        {QStringLiteral("status"), QString::fromStdString(g_engine->sourceStatus(layer.source))},
        {QStringLiteral("locked"), layer.locked},
        {QStringLiteral("fit"), t.fit},
        {QStringLiteral("x"), qRound(t.x)},
        {QStringLiteral("y"), qRound(t.y)},
        {QStringLiteral("width"), qRound(t.width)},
        {QStringLiteral("height"), qRound(t.height)},
        {QStringLiteral("rotation"), double(t.rotation)},
        {QStringLiteral("opacity"), qRound(t.opacity * 100.0f)},
        {QStringLiteral("cropLeft"), qRound(t.cropLeft)},
        {QStringLiteral("cropTop"), qRound(t.cropTop)},
        {QStringLiteral("cropRight"), qRound(t.cropRight)},
        {QStringLiteral("cropBottom"), qRound(t.cropBottom)},
    };
}

QString EngineController::canvasLabel() const
{
    return QStringLiteral("%1×%2 · %3 fps").arg(m_canvas.width).arg(m_canvas.height).arg(m_canvas.fps);
}

void EngineController::setStudioMode(bool on)
{
    if (m_studioMode == on)
        return;
    m_studioMode = on;
    m_selectedLayer = -1;
    emit studioModeChanged();
    emit scenesChanged();
    emit selectionChanged();
    commit();
}

void EngineController::setTransitionMs(int ms)
{
    ms = std::clamp(ms, 0, 10000);
    if (m_transitionMs == ms)
        return;
    m_transitionMs = ms;
    emit transitionChanged();
    m_saveTimer.start();
}

void EngineController::setError(const QString &error)
{
    m_lastError = error;
    emit lastErrorChanged();
}

/* ---- scenes ---- */

void EngineController::addScene()
{
    Scene scene;
    scene.id = m_nextSceneId++;
    scene.name = tr("Scene %1").arg(m_scenes.size() + 1).toStdString();
    m_scenes.push_back(scene);
    activateScene(int(m_scenes.size()) - 1);
    commit();
}

void EngineController::renameScene(int index, const QString &name)
{
    if (index < 0 || index >= int(m_scenes.size()) || name.trimmed().isEmpty())
        return;
    m_scenes[std::size_t(index)].name = name.trimmed().toStdString();
    commit(false);
}

void EngineController::removeScene(int index)
{
    if (index < 0 || index >= int(m_scenes.size()) || m_scenes.size() <= 1)
        return;
    const SceneId id = m_scenes[std::size_t(index)].id;
    m_scenes.erase(m_scenes.begin() + index);
    if (m_program == id)
        m_program = m_scenes.front().id;
    if (m_preview == id)
        m_preview = m_scenes.front().id;
    m_selectedLayer = -1;
    emit selectionChanged();
    commit();
}

void EngineController::activateScene(int index)
{
    if (index < 0 || index >= int(m_scenes.size()))
        return;
    const SceneId id = m_scenes[std::size_t(index)].id;
    m_selectedLayer = -1;
    if (m_studioMode)
        m_preview = id;
    else
        transitionTo(id, false);
    emit selectionChanged();
    commit();
}

void EngineController::transitionTo(SceneId scene, bool animate)
{
    if (scene == m_program)
        return;
    const SceneId from = m_program;
    m_program = scene;
    if (animate && m_transitionMs > 0 && g_engine) {
        m_transition.from = from;
        m_transition.startSeconds = g_engine->clock();
        m_transition.durationSeconds = m_transitionMs / 1000.0;
        m_transitionActive = true;
        m_transitionTimer.start(m_transitionMs + 50);
        emit transitionChanged();
    }
}

void EngineController::cut()
{
    if (!m_studioMode)
        return;
    const SceneId old = m_program;
    transitionTo(m_preview, false);
    m_preview = old;
    m_selectedLayer = -1;
    emit selectionChanged();
    commit();
}

void EngineController::fade()
{
    if (!m_studioMode)
        return;
    const SceneId old = m_program;
    transitionTo(m_preview, true);
    m_preview = old;
    m_selectedLayer = -1;
    emit selectionChanged();
    commit();
}

/* ---- sources ---- */

QVariantList EngineController::targets(const QString &kind) const
{
    QVariantList list;
    auto add = [&list](const std::string &id, const std::string &label) {
        list.append(QVariantMap{{QStringLiteral("id"), QString::fromStdString(id)},
                                {QStringLiteral("label"), QString::fromStdString(label)}});
    };
    if (kind == QLatin1String("display")) {
        for (const CaptureTarget &target : list_capture_displays())
            add(target.id, target.label);
    } else if (kind == QLatin1String("window")) {
        for (const CaptureTarget &target : list_capture_windows())
            add(target.id, target.label);
    } else if (kind == QLatin1String("camera")) {
        for (const CameraDevice &camera : list_cameras())
            add(camera.id, camera.name);
    }
    return list;
}

SourceId EngineController::createSource(SourceKind kind, const SourceSettings &settings, const QString &name,
                                        SourceId id)
{
    if (!g_engine)
        return 0;
    std::string error;
    const SourceId created = g_engine->createSource(kind, settings, error, id);
    if (!created) {
        setError(tr("%1 could not be added: %2").arg(name, QString::fromStdString(error)));
        return 0;
    }
    m_sources.push_back({created, kind, settings, name});
    return created;
}

void EngineController::addLayer(SourceId source)
{
    Scene *scene = findScene(editSceneId());
    if (!scene || !source)
        return;
    Layer layer;
    layer.id = m_nextLayerId++;
    layer.source = source;
    scene->layers.insert(scene->layers.begin(), layer);
    m_selectedLayer = 0;
    emit selectionChanged();
    commit();
}

void EngineController::addSource(const QString &kind, const QString &target, const QString &label)
{
    SourceKind sourceKind;
    if (!source_kind_from_id(kind.toStdString(), sourceKind))
        return;
    SourceSettings settings;
    QString name = label.isEmpty() ? kind_label(sourceKind) : label;
    switch (sourceKind) {
    case SourceKind::Display:
    case SourceKind::Window:
        settings["target"] = target.toStdString();
        settings["cursor"] = "1";
        break;
    case SourceKind::Camera:
        settings["device"] = target.toStdString();
        break;
    case SourceKind::Color:
        settings["color"] = target.isEmpty() ? "#202a44" : target.toStdString();
        name = tr("Colour %1").arg(target);
        break;
    case SourceKind::Image:
        settings["path"] = target.toStdString();
        name = QFileInfo(target).fileName();
        break;
    case SourceKind::TestPattern:
        break;
    }
    addLayer(createSource(sourceKind, settings, name));
}

void EngineController::addImage(const QUrl &file)
{
    addSource(QStringLiteral("image"), file.toLocalFile(), {});
}

/* ---- layers ---- */

void EngineController::selectLayer(int index)
{
    if (m_selectedLayer == index)
        return;
    m_selectedLayer = index;
    emit selectionChanged();
}

void EngineController::removeLayer(int index)
{
    Scene *scene = findScene(editSceneId());
    if (!scene || index < 0 || index >= int(scene->layers.size()))
        return;
    const SourceId source = scene->layers[std::size_t(index)].source;
    scene->layers.erase(scene->layers.begin() + index);

    /* A source no scene uses any more is closed (cameras are exclusive). */
    const bool used = std::any_of(m_scenes.begin(), m_scenes.end(), [source](const Scene &s) {
        return std::any_of(s.layers.begin(), s.layers.end(), [source](const Layer &l) { return l.source == source; });
    });
    if (!used) {
        std::erase_if(m_sources, [source](const SourceRecord &record) { return record.id == source; });
        if (g_engine)
            g_engine->destroySource(source);
    }
    m_selectedLayer = std::min(m_selectedLayer, int(scene->layers.size()) - 1);
    emit selectionChanged();
    commit();
}

void EngineController::moveLayer(int index, int delta)
{
    Scene *scene = findScene(editSceneId());
    if (!scene)
        return;
    const int target = index + delta;
    if (index < 0 || target < 0 || index >= int(scene->layers.size()) || target >= int(scene->layers.size()))
        return;
    std::swap(scene->layers[std::size_t(index)], scene->layers[std::size_t(target)]);
    m_selectedLayer = target;
    emit selectionChanged();
    commit();
}

void EngineController::setLayerVisible(int index, bool visible)
{
    Scene *scene = findScene(editSceneId());
    if (!scene || index < 0 || index >= int(scene->layers.size()))
        return;
    scene->layers[std::size_t(index)].visible = visible;
    commit();
}

void EngineController::setLayerLocked(int index, bool locked)
{
    Scene *scene = findScene(editSceneId());
    if (!scene || index < 0 || index >= int(scene->layers.size()))
        return;
    scene->layers[std::size_t(index)].locked = locked;
    emit selectionChanged();
    commit();
}

void EngineController::setLayerProperty(const QString &key, double value)
{
    Layer *layer = selected();
    if (!layer || layer->locked || !g_engine)
        return;
    LayerTransform &t = layer->transform;
    const bool geometry = key == QLatin1String("x") || key == QLatin1String("y") ||
                          key == QLatin1String("width") || key == QLatin1String("height");
    if (geometry && t.fit) {
        /* Start from where the fitted layer is now, then stop fitting. */
        const auto [w, h] = g_engine->sourceSize(layer->source);
        t = fit_to_canvas(m_canvas, w, h, t);
        t.fit = false;
    }
    const float v = float(value);
    if (key == QLatin1String("x")) t.x = v;
    else if (key == QLatin1String("y")) t.y = v;
    else if (key == QLatin1String("width")) t.width = std::max(1.0f, v);
    else if (key == QLatin1String("height")) t.height = std::max(1.0f, v);
    else if (key == QLatin1String("rotation")) t.rotation = std::fmod(v, 360.0f);
    else if (key == QLatin1String("opacity")) t.opacity = std::clamp(v / 100.0f, 0.0f, 1.0f);
    else if (key == QLatin1String("cropLeft")) t.cropLeft = std::max(0.0f, v);
    else if (key == QLatin1String("cropTop")) t.cropTop = std::max(0.0f, v);
    else if (key == QLatin1String("cropRight")) t.cropRight = std::max(0.0f, v);
    else if (key == QLatin1String("cropBottom")) t.cropBottom = std::max(0.0f, v);
    else return;
    emit selectionChanged();
    commit(false);
}

void EngineController::fitLayer()
{
    Layer *layer = selected();
    if (!layer || layer->locked)
        return;
    layer->transform.fit = true;
    layer->transform.rotation = 0;
    emit selectionChanged();
    commit(false);
}

/* ---- engine ---- */

void EngineController::commit(bool layersToo)
{
    if (g_engine) {
        auto state = std::make_shared<RenderState>();
        state->canvas = m_canvas;
        state->scenes = m_scenes;
        state->program = m_program;
        state->preview = m_preview;
        state->previewEnabled = m_studioMode;
        state->transitionActive = m_transitionActive;
        state->transition = m_transition;
        g_engine->setState(std::move(state));
    }
    emit scenesChanged();
    if (layersToo)
        emit layersChanged();
    m_saveTimer.start();
}

void EngineController::pollStats()
{
    if (!g_engine)
        return;
    const EngineStats s = g_engine->stats();
    m_stats = QVariantMap{
        {QStringLiteral("fps"), s.fps},
        {QStringLiteral("cpuMs"), s.cpuFrameMs},
        {QStringLiteral("gpuMs"), s.gpuFrameMs},
        {QStringLiteral("passes"), int(s.passes)},
        {QStringLiteral("executedPasses"), int(s.executedPasses)},
        {QStringLiteral("frames"), double(s.frames)},
        {QStringLiteral("lateFrames"), double(s.lateFrames)},
        {QStringLiteral("pooledTextures"), int(s.pooledTextures)},
        {QStringLiteral("adapter"), QString::fromStdString(g_engine->context().adapterName())},
        {QStringLiteral("debugLayer"), g_engine->context().debugLayer()},
    };
    emit statsChanged();

    /* Source states change on their own (a camera opens, a window closes). */
    QStringList statuses;
    if (const Scene *scene = findScene(editSceneId()))
        for (const Layer &layer : scene->layers)
            statuses << QString::fromStdString(g_engine->sourceStatus(layer.source));
    if (statuses != m_lastStatuses) {
        m_lastStatuses = statuses;
        emit layersChanged();
        emit selectionChanged();
    }
}

/* ---- persistence ---- */

QString EngineController::collectionPath() const
{
    /* FLUX_BROADCASTER_COLLECTION points at another file (tests, demos). */
    const QString override = qEnvironmentVariable("FLUX_BROADCASTER_COLLECTION");
    if (!override.isEmpty())
        return override;
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
           QStringLiteral("/scene-collection.json");
}

void EngineController::createDefaultCollection()
{
    Scene first;
    first.id = m_nextSceneId++;
    first.name = tr("Bars").toStdString();
    Scene second;
    second.id = m_nextSceneId++;
    second.name = tr("Desktop").toStdString();
    m_scenes = {first, second};
    m_program = first.id;
    m_preview = second.id;

    if (const SourceId bars = createSource(SourceKind::TestPattern, {}, tr("Test pattern"))) {
        Layer layer;
        layer.id = m_nextLayerId++;
        layer.source = bars;
        m_scenes[0].layers.push_back(layer);
    }
    const auto displays = list_capture_displays();
    if (!displays.empty()) {
        SourceSettings settings{{"target", displays.front().id}, {"cursor", "1"}};
        if (const SourceId display =
                createSource(SourceKind::Display, settings, QString::fromStdString(displays.front().label))) {
            Layer layer;
            layer.id = m_nextLayerId++;
            layer.source = display;
            m_scenes[1].layers.push_back(layer);
        }
    }
}

void EngineController::load()
{
    QFile file(collectionPath());
    if (!file.open(QIODevice::ReadOnly)) {
        createDefaultCollection();
        return;
    }
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();

    const QJsonObject canvas = root.value(QStringLiteral("canvas")).toObject();
    m_canvas.width = std::uint32_t(std::clamp(canvas.value(QStringLiteral("width")).toInt(1920), 16, 7680));
    m_canvas.height = std::uint32_t(std::clamp(canvas.value(QStringLiteral("height")).toInt(1080), 16, 4320));
    m_canvas.fps = std::uint32_t(std::clamp(canvas.value(QStringLiteral("fps")).toInt(60), 1, 240));
    m_studioMode = root.value(QStringLiteral("studioMode")).toBool(true);
    m_transitionMs = root.value(QStringLiteral("transitionMs")).toInt(300);

    /* Saved source id -> id in this session. */
    std::map<SourceId, SourceId> remap;

    for (const QJsonValue &value : root.value(QStringLiteral("sources")).toArray()) {
        const QJsonObject object = value.toObject();
        SourceKind kind;
        if (!source_kind_from_id(object.value(QStringLiteral("kind")).toString().toStdString(), kind))
            continue;
        SourceSettings settings;
        const QJsonObject saved = object.value(QStringLiteral("settings")).toObject();
        for (auto it = saved.begin(); it != saved.end(); ++it)
            settings[it.key().toStdString()] = it.value().toString().toStdString();
        const QString name = object.value(QStringLiteral("name")).toString();
        const SourceId wanted = SourceId(object.value(QStringLiteral("id")).toInteger());
        if (const SourceId created = createSource(kind, settings, name, wanted))
            remap[wanted] = created;
    }

    for (const QJsonValue &value : root.value(QStringLiteral("scenes")).toArray()) {
        const QJsonObject object = value.toObject();
        Scene scene;
        scene.id = SceneId(object.value(QStringLiteral("id")).toInteger());
        scene.name = object.value(QStringLiteral("name")).toString().toStdString();
        for (const QJsonValue &layerValue : object.value(QStringLiteral("layers")).toArray()) {
            const QJsonObject l = layerValue.toObject();
            Layer layer;
            layer.id = m_nextLayerId++;
            const auto mapped = remap.find(SourceId(l.value(QStringLiteral("source")).toInteger()));
            if (mapped == remap.end())
                continue; /* the source could not be recreated */
            layer.source = mapped->second;
            layer.visible = l.value(QStringLiteral("visible")).toBool(true);
            layer.locked = l.value(QStringLiteral("locked")).toBool(false);
            LayerTransform &t = layer.transform;
            t.fit = l.value(QStringLiteral("fit")).toBool(true);
            t.x = float(l.value(QStringLiteral("x")).toDouble());
            t.y = float(l.value(QStringLiteral("y")).toDouble());
            t.width = float(l.value(QStringLiteral("width")).toDouble(1920));
            t.height = float(l.value(QStringLiteral("height")).toDouble(1080));
            t.rotation = float(l.value(QStringLiteral("rotation")).toDouble());
            t.opacity = float(l.value(QStringLiteral("opacity")).toDouble(1.0));
            t.cropLeft = float(l.value(QStringLiteral("cropLeft")).toDouble());
            t.cropTop = float(l.value(QStringLiteral("cropTop")).toDouble());
            t.cropRight = float(l.value(QStringLiteral("cropRight")).toDouble());
            t.cropBottom = float(l.value(QStringLiteral("cropBottom")).toDouble());
            scene.layers.push_back(layer);
        }
        m_nextSceneId = std::max(m_nextSceneId, scene.id + 1);
        m_scenes.push_back(std::move(scene));
    }

    if (m_scenes.empty()) {
        m_sources.clear();
        createDefaultCollection();
        return;
    }
    m_program = SceneId(root.value(QStringLiteral("program")).toInteger());
    m_preview = SceneId(root.value(QStringLiteral("preview")).toInteger());
    if (!findScene(m_program))
        m_program = m_scenes.front().id;
    if (!findScene(m_preview))
        m_preview = m_scenes.size() > 1 ? m_scenes[1].id : m_program;
}

void EngineController::save() const
{
    QJsonArray sources;
    for (const SourceRecord &record : m_sources) {
        QJsonObject settings;
        for (const auto &[key, value] : record.settings)
            settings.insert(QString::fromStdString(key), QString::fromStdString(value));
        sources.append(QJsonObject{
            {QStringLiteral("id"), qint64(record.id)},
            {QStringLiteral("kind"), QString::fromLatin1(source_kind_id(record.kind))},
            {QStringLiteral("name"), record.name},
            {QStringLiteral("settings"), settings},
        });
    }
    QJsonArray scenes;
    for (const Scene &scene : m_scenes) {
        QJsonArray layers;
        for (const Layer &layer : scene.layers) {
            const LayerTransform &t = layer.transform;
            layers.append(QJsonObject{
                {QStringLiteral("source"), qint64(layer.source)},
                {QStringLiteral("visible"), layer.visible},
                {QStringLiteral("locked"), layer.locked},
                {QStringLiteral("fit"), t.fit},
                {QStringLiteral("x"), t.x},
                {QStringLiteral("y"), t.y},
                {QStringLiteral("width"), t.width},
                {QStringLiteral("height"), t.height},
                {QStringLiteral("rotation"), t.rotation},
                {QStringLiteral("opacity"), t.opacity},
                {QStringLiteral("cropLeft"), t.cropLeft},
                {QStringLiteral("cropTop"), t.cropTop},
                {QStringLiteral("cropRight"), t.cropRight},
                {QStringLiteral("cropBottom"), t.cropBottom},
            });
        }
        scenes.append(QJsonObject{
            {QStringLiteral("id"), qint64(scene.id)},
            {QStringLiteral("name"), QString::fromStdString(scene.name)},
            {QStringLiteral("layers"), layers},
        });
    }
    const QJsonObject root{
        {QStringLiteral("format"), 1},
        {QStringLiteral("canvas"), QJsonObject{{QStringLiteral("width"), int(m_canvas.width)},
                                               {QStringLiteral("height"), int(m_canvas.height)},
                                               {QStringLiteral("fps"), int(m_canvas.fps)}}},
        {QStringLiteral("studioMode"), m_studioMode},
        {QStringLiteral("transitionMs"), m_transitionMs},
        {QStringLiteral("program"), qint64(m_program)},
        {QStringLiteral("preview"), qint64(m_preview)},
        {QStringLiteral("sources"), sources},
        {QStringLiteral("scenes"), scenes},
    };

    const QString path = collectionPath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(root).toJson());
        file.commit();
    }
}
