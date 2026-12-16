#include "engine-controller.h"

#include "engine/sources/camera-source.h"
#include "engine/sources/graphics-capture-source.h"
#include "engine/sources/title-source.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QPointer>
#include <QProcess>
#include <QTextStream>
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
#include <set>
#include <thread>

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
    case SourceKind::Title: return QObject::tr("Flux Motion title");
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
    case SourceKind::Title: return QStringLiteral("source-title");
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

EngineController *EngineController::instance()
{
    return create(nullptr, nullptr);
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

    /* New thumbnails arrive every few frames while they are on. */
    m_thumbnailTimer.setInterval(100);
    connect(&m_thumbnailTimer, &QTimer::timeout, this, [this] {
        if (!g_engine || g_engine->thumbnailSerial() == m_thumbnailSerial)
            return;
        m_thumbnailSerial = g_engine->thumbnailSerial();
        QVariantMap serials;
        for (const auto &[id, serial] : g_engine->thumbnailSerials())
            serials.insert(QString::number(id), QString::number(serial));
        if (serials != m_thumbnails) {
            m_thumbnails = serials;
            emit thumbnailsChanged();
        }
    });

    m_statsTimer.setInterval(250);
    connect(&m_statsTimer, &QTimer::timeout, this, &EngineController::pollStats);
    m_statsTimer.start();

    /* Development hook: FLUX_BROADCASTER_TEST_CUE="cue@5,cue:2@8,uncue@10,..."
     * cues (cue row 2, counted from 1) or uncues every title source at those
     * seconds after start. */
    for (const QString &step : qEnvironmentVariable("FLUX_BROADCASTER_TEST_CUE").split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QStringList parts = step.split(QLatin1Char('@'));
        if (parts.size() != 2)
            continue;
        const QStringList command = parts[0].split(QLatin1Char(':'));
        const bool on = command[0] == QLatin1String("cue");
        const int row = command.size() > 1 ? command[1].toInt() - 1 : -1;
        QTimer::singleShot(int(parts[1].toDouble() * 1000), Qt::PreciseTimer, this, [this, on, row] {
            for (const SourceRecord &record : m_sources)
                if (record.kind == SourceKind::Title)
                    !on ? uncueTitle(int(record.id)) : row >= 0 ? cueTitleRow(int(record.id), row) : cueTitle(int(record.id));
        });
    }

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

std::vector<Layer> *EngineController::editLayers()
{
    Scene *scene = findScene(editSceneId());
    if (!scene)
        return nullptr;
    if (m_viewCanvas == kMainCanvas)
        return &scene->layers;
    const auto found = scene->canvasLayers.find(m_viewCanvas);
    return found == scene->canvasLayers.end() ? nullptr : &found->second;
}

const std::vector<Layer> &EngineController::shownLayers() const
{
    static const std::vector<Layer> none;
    const Scene *scene = findScene(editSceneId());
    return scene ? scene->layersFor(m_viewCanvas) : none;
}

Canvas EngineController::viewSize() const
{
    for (const CanvasInfo &info : m_canvases)
        if (info.id == m_viewCanvas)
            return Canvas{info.width, info.height, m_canvas.fps};
    return m_canvas;
}

bool EngineController::sourceUsed(SourceId source) const
{
    const auto uses = [source](const std::vector<Layer> &layers) {
        return std::any_of(layers.begin(), layers.end(), [source](const Layer &l) { return l.source == source; });
    };
    return std::any_of(m_scenes.begin(), m_scenes.end(), [&](const Scene &s) {
        if (uses(s.layers))
            return true;
        return std::any_of(s.canvasLayers.begin(), s.canvasLayers.end(),
                           [&](const auto &entry) { return uses(entry.second); });
    });
}

Layer *EngineController::selected()
{
    std::vector<Layer> *layers = editLayers();
    if (!layers || m_selectedLayer < 0 || m_selectedLayer >= int(layers->size()))
        return nullptr;
    return &(*layers)[std::size_t(m_selectedLayer)];
}

/* ---- properties ---- */

QVariantList EngineController::scenes() const
{
    QVariantList list;
    for (const Scene &scene : m_scenes) {
        list.append(QVariantMap{
            {QStringLiteral("id"), QString::number(scene.id)},
            {QStringLiteral("name"), QString::fromStdString(scene.name)},
            {QStringLiteral("layerCount"), int(scene.layers.size())},
        });
    }
    return list;
}

void EngineController::setSceneThumbnails(bool on)
{
    if (on == m_sceneThumbnails)
        return;
    m_sceneThumbnails = on;
    if (g_engine)
        g_engine->setSceneThumbnails(on);
    if (on)
        m_thumbnailTimer.start();
    else
        m_thumbnailTimer.stop();
    emit thumbnailsChanged();
}

QImage SceneThumbnailProvider::requestImage(const QString &id, QSize *size, const QSize &requestedSize)
{
    Engine *engine = EngineController::engine();
    Engine::SceneThumbnail thumb;
    const SceneId scene = id.section(QLatin1Char('?'), 0, 0).toULongLong();
    if (!engine || !engine->sceneThumbnail(scene, thumb) || thumb.rgba.empty()) {
        if (size)
            *size = QSize();
        return {};
    }
    QImage image = QImage(thumb.rgba.data(), int(thumb.width), int(thumb.height), int(thumb.width) * 4,
                          QImage::Format_RGBX8888)
                       .copy();
    if (size)
        *size = image.size();
    if (requestedSize.width() > 0 && requestedSize.height() > 0 && requestedSize != image.size())
        image = image.scaled(requestedSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return image;
}

QVariantList EngineController::layers() const
{
    QVariantList list;
    if (!g_engine)
        return list;
    for (const Layer &layer : shownLayers()) {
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
    const Layer *found = const_cast<EngineController *>(this)->selected();
    if (!found || !g_engine)
        return {};
    const Layer &layer = *found;
    const SourceRecord *source = findSource(layer.source);
    LayerTransform t = layer.transform;
    if (t.fit) {
        const auto [w, h] = g_engine->sourceSize(layer.source);
        t = fit_to_canvas(viewSize(), w, h, t);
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
        {QStringLiteral("live"), source && source->kind == SourceKind::Camera},
        {QStringLiteral("title"), source && source->kind == SourceKind::Title},
        {QStringLiteral("source"), int(layer.source)},
        {QStringLiteral("syncOffsetMs"),
         source ? QString::fromStdString(source->settings.count("syncOffsetMs") ? source->settings.at("syncOffsetMs")
                                                                                 : std::string("0"))
                      .toDouble()
                : 0.0},
    };
}

QString EngineController::canvasLabel() const
{
    const Canvas canvas = viewSize();
    return QStringLiteral("%1×%2 · %3 fps").arg(canvas.width).arg(canvas.height).arg(canvas.fps);
}

double EngineController::canvasAspect() const
{
    const Canvas canvas = viewSize();
    return double(canvas.width) / double(std::max(1u, canvas.height));
}

QVariantList EngineController::canvases() const
{
    QVariantList list;
    const auto add = [&list](qint64 id, const QString &name, std::uint32_t w, std::uint32_t h) {
        list.append(QVariantMap{{QStringLiteral("id"), id},
                                {QStringLiteral("name"), name},
                                {QStringLiteral("label"), QStringLiteral("%1×%2").arg(w).arg(h)},
                                {QStringLiteral("width"), int(w)},
                                {QStringLiteral("height"), int(h)}});
    };
    add(0, tr("Main"), m_canvas.width, m_canvas.height);
    for (const CanvasInfo &info : m_canvases)
        add(qint64(info.id), QString::fromStdString(info.name), info.width, info.height);
    return list;
}

int EngineController::viewCanvasIndex() const
{
    for (std::size_t i = 0; i < m_canvases.size(); ++i)
        if (m_canvases[i].id == m_viewCanvas)
            return int(i) + 1;
    return 0;
}

QString EngineController::layout() const
{
    if (m_viewCanvas == kMainCanvas)
        return QStringLiteral("main");
    const Scene *scene = findScene(editSceneId());
    return scene && scene->canvasLayers.count(m_viewCanvas) ? QStringLiteral("own") : QStringLiteral("follows");
}

void EngineController::addCanvas(const QString &preset)
{
    Q_UNUSED(preset); /* the vertical one is the only preset so far */
    CanvasInfo info;
    info.id = m_nextCanvasId++;
    info.name = tr("Vertical").toStdString();
    info.width = 1080;
    info.height = 1920;
    m_canvases.push_back(info);
    m_viewCanvas = info.id;
    m_selectedLayer = -1;
    emit canvasesChanged();
    emit selectionChanged();
    commit();
}

void EngineController::removeCanvas(int index)
{
    if (index < 1 || index > int(m_canvases.size()))
        return;
    const CanvasId id = m_canvases[std::size_t(index - 1)].id;
    m_canvases.erase(m_canvases.begin() + (index - 1));
    std::vector<SourceId> dropped;
    for (Scene &scene : m_scenes) {
        const auto found = scene.canvasLayers.find(id);
        if (found == scene.canvasLayers.end())
            continue;
        for (const Layer &layer : found->second)
            dropped.push_back(layer.source);
        scene.canvasLayers.erase(found);
    }
    /* Sources only that canvas showed are closed. */
    for (const SourceId source : dropped) {
        if (sourceUsed(source) || !findSource(source))
            continue;
        std::erase_if(m_sources, [source](const SourceRecord &record) { return record.id == source; });
        if (g_engine)
            g_engine->destroySource(source);
    }
    if (m_viewCanvas == id)
        m_viewCanvas = kMainCanvas;
    m_selectedLayer = -1;
    emit canvasesChanged();
    emit selectionChanged();
    commit();
}

void EngineController::viewCanvas(int index)
{
    const CanvasId id = index >= 1 && index <= int(m_canvases.size()) ? m_canvases[std::size_t(index - 1)].id
                                                                       : kMainCanvas;
    if (id == m_viewCanvas)
        return;
    m_viewCanvas = id;
    m_selectedLayer = -1;
    emit canvasesChanged();
    emit selectionChanged();
    commit();
}

void EngineController::customizeLayout()
{
    Scene *scene = findScene(editSceneId());
    if (!scene || m_viewCanvas == kMainCanvas || scene->canvasLayers.count(m_viewCanvas) || !g_engine)
        return;
    /* The main layout as it shows on this canvas: fitted layers resolved,
     * then scaled to cover the canvas, centred. */
    const Canvas canvas = viewSize();
    const float scale = std::max(float(canvas.width) / float(m_canvas.width),
                                 float(canvas.height) / float(m_canvas.height));
    const float dx = (float(canvas.width) - float(m_canvas.width) * scale) * 0.5f;
    const float dy = (float(canvas.height) - float(m_canvas.height) * scale) * 0.5f;
    std::vector<Layer> layers;
    for (const Layer &main : scene->layers) {
        Layer layer = main;
        layer.id = m_nextLayerId++;
        LayerTransform &t = layer.transform;
        if (t.fit) {
            const auto [w, h] = g_engine->sourceSize(layer.source);
            t = fit_to_canvas(m_canvas, w, h, t);
            t.fit = false;
        }
        t.x = t.x * scale + dx;
        t.y = t.y * scale + dy;
        t.width *= scale;
        t.height *= scale;
        layers.push_back(layer);
    }
    scene->canvasLayers[m_viewCanvas] = std::move(layers);
    m_selectedLayer = -1;
    emit selectionChanged();
    commit();
}

void EngineController::followMainLayout()
{
    Scene *scene = findScene(editSceneId());
    if (!scene || !scene->canvasLayers.count(m_viewCanvas))
        return;
    std::vector<SourceId> dropped;
    for (const Layer &layer : scene->canvasLayers[m_viewCanvas])
        dropped.push_back(layer.source);
    scene->canvasLayers.erase(m_viewCanvas);
    for (const SourceId source : dropped) {
        if (sourceUsed(source) || !findSource(source))
            continue;
        std::erase_if(m_sources, [source](const SourceRecord &record) { return record.id == source; });
        if (g_engine)
            g_engine->destroySource(source);
    }
    m_selectedLayer = -1;
    emit selectionChanged();
    commit();
}

QVariantList EngineController::feedChoices() const
{
    QVariantList list;
    list.append(QVariantMap{{QStringLiteral("id"), QStringLiteral("canvas:0")}, {QStringLiteral("label"), feedLabel(QStringLiteral("canvas:0"))}});
    for (const CanvasInfo &info : m_canvases) {
        const QString id = QStringLiteral("canvas:%1").arg(info.id);
        list.append(QVariantMap{{QStringLiteral("id"), id}, {QStringLiteral("label"), feedLabel(id)}});
    }
    for (const SourceRecord &record : m_sources) {
        const QString id = QStringLiteral("source:%1").arg(record.id);
        list.append(QVariantMap{{QStringLiteral("id"), id}, {QStringLiteral("label"), feedLabel(id)}});
    }
    return list;
}

QString EngineController::feedLabel(const QString &feed) const
{
    const QStringList parts = feed.split(QLatin1Char(':'));
    const std::uint64_t id = parts.size() == 2 ? parts[1].toULongLong() : 0;
    if (parts.value(0) == QLatin1String("source")) {
        const SourceRecord *record = findSource(SourceId(id));
        return tr("ISO: %1").arg(record ? record->name : tr("missing source"));
    }
    if (id == kMainCanvas)
        return tr("Main canvas · %1×%2").arg(m_canvas.width).arg(m_canvas.height);
    for (const CanvasInfo &info : m_canvases)
        if (info.id == id)
            return tr("%1 canvas · %2×%3").arg(QString::fromStdString(info.name)).arg(info.width).arg(info.height);
    return tr("Missing canvas");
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
    if (const Scene *to = findScene(scene))
        logEvent(QStringLiteral("scene\t%1\t%2").arg(QString::fromStdString(to->name),
                                                        animate && m_transitionMs > 0 ? QStringLiteral("fade")
                                                                                     : QStringLiteral("cut")));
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
    if (kind == SourceKind::Title) {
        emit titleSourceAdded();
        QTimer::singleShot(0, this, &EngineController::refreshMotionTitles); // the dock's cue rows
    }
    return created;
}

bool EngineController::hasTitleSources() const
{
    return std::any_of(m_sources.begin(), m_sources.end(),
                       [](const auto &source) { return source.kind == SourceKind::Title; });
}

void EngineController::addLayer(SourceId source)
{
    Scene *scene = findScene(editSceneId());
    if (!scene || !source)
        return;
    Layer layer;
    layer.id = m_nextLayerId++;
    layer.source = source;
    /* A canvas that follows the main layout gets it through the main one. */
    std::vector<Layer> *layers = editLayers();
    if (!layers)
        layers = &scene->layers;
    layers->insert(layers->begin(), layer);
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
    case SourceKind::Title:
        settings["title"] = target.toStdString();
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
    std::vector<Layer> *layers = editLayers();
    if (!layers || index < 0 || index >= int(layers->size()))
        return;
    const SourceId source = (*layers)[std::size_t(index)].source;
    layers->erase(layers->begin() + index);

    /* A source no scene uses any more is closed (cameras are exclusive). */
    if (!sourceUsed(source)) {
        std::erase_if(m_sources, [source](const SourceRecord &record) { return record.id == source; });
        if (g_engine)
            g_engine->destroySource(source);
    }
    m_selectedLayer = std::min(m_selectedLayer, int(layers->size()) - 1);
    emit selectionChanged();
    commit();
}

void EngineController::moveLayer(int index, int delta)
{
    std::vector<Layer> *layers = editLayers();
    if (!layers)
        return;
    const int target = index + delta;
    if (index < 0 || target < 0 || index >= int(layers->size()) || target >= int(layers->size()))
        return;
    std::swap((*layers)[std::size_t(index)], (*layers)[std::size_t(target)]);
    m_selectedLayer = target;
    emit selectionChanged();
    commit();
}

void EngineController::setLayerVisible(int index, bool visible)
{
    std::vector<Layer> *layers = editLayers();
    if (!layers || index < 0 || index >= int(layers->size()))
        return;
    (*layers)[std::size_t(index)].visible = visible;
    commit();
}

void EngineController::setLayerLocked(int index, bool locked)
{
    std::vector<Layer> *layers = editLayers();
    if (!layers || index < 0 || index >= int(layers->size()))
        return;
    (*layers)[std::size_t(index)].locked = locked;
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
        t = fit_to_canvas(viewSize(), w, h, t);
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

void EngineController::setSyncOffset(double milliseconds)
{
    Layer *layer = selected();
    if (!layer || !g_engine)
        return;
    const SourceId id = layer->source;
    const auto record = std::find_if(m_sources.begin(), m_sources.end(),
                                     [id](const SourceRecord &r) { return r.id == id; });
    if (record == m_sources.end())
        return;
    milliseconds = std::clamp(std::round(milliseconds), -500.0, 2000.0);
    record->settings["syncOffsetMs"] = std::to_string(int(milliseconds));
    g_engine->setSourceSyncOffset(id, milliseconds / 1000.0);
    emit selectionChanged();
    save();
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
        state->canvases = m_canvases;
        state->viewCanvas = m_viewCanvas;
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
    for (const Layer &layer : shownLayers())
        statuses << QString::fromStdString(g_engine->sourceStatus(layer.source));
    if (statuses != m_lastStatuses) {
        m_lastStatuses = statuses;
        emit layersChanged();
        emit selectionChanged();
    }
    updateTitleCues();
    /* The Flux Motion editor saved its titles: list them again. */
    if (const std::uint64_t changes = g_engine->motionStoreChanges(); changes != m_motionStoreChanges) {
        m_motionStoreChanges = changes;
        refreshMotionTitles();
    }
}

/* ---- Flux Motion ---- */

void EngineController::updateTitleCues()
{
    if (!g_engine)
        return;
    std::set<SourceId> inProgram;
    if (const Scene *program = findScene(m_program)) {
        for (const Layer &layer : program->layers)
            if (layer.visible)
                inProgram.insert(layer.source);
        for (const auto &[canvas, layers] : program->canvasLayers)
            for (const Layer &layer : layers)
                if (layer.visible)
                    inProgram.insert(layer.source);
    }
    QVariantList cues;
    for (const SourceRecord &record : m_sources) {
        if (record.kind != SourceKind::Title)
            continue;
        const auto source = g_engine->source(record.id);
        const auto *title = dynamic_cast<const TitleSource *>(source.get());
        const MotionCueStatus cue = title ? title->cueStatus() : MotionCueStatus{};
        const auto titleId = record.settings.find("title");
        QVariantMap info;
        if (titleId != record.settings.end())
            for (const QVariant &entry : std::as_const(m_motionTitles)) {
                const QVariantMap candidate = entry.toMap();
                if (candidate.value(QStringLiteral("id")).toString() == QString::fromStdString(titleId->second)) {
                    info = candidate;
                    break;
                }
            }
        const QStringList rows = info.value(QStringLiteral("rows")).toStringList();
        cues.append(QVariantMap{
            {QStringLiteral("source"), int(record.id)},
            {QStringLiteral("name"), record.name},
            {QStringLiteral("status"), QString::fromStdString(g_engine->sourceStatus(record.id))},
            {QStringLiteral("active"), cue.active},
            {QStringLiteral("ending"), cue.ending},
            {QStringLiteral("pending"), cue.pending},
            {QStringLiteral("remaining"), cue.remaining},
            {QStringLiteral("inProgram"), inProgram.count(record.id) > 0},
            {QStringLiteral("rows"), rows},
            {QStringLiteral("columns"), info.value(QStringLiteral("columns"))},
            {QStringLiteral("cells"), info.value(QStringLiteral("cells"))},
            {QStringLiteral("thumbnail"), info.value(QStringLiteral("thumbnail"))},
            {QStringLiteral("row"), m_cuedRows.value(int(record.id), -1)},
        });
    }
    if (cues != m_titleCues) {
        m_titleCues = cues;
        emit titleCuesChanged();
    }
}

void EngineController::refreshMotionTitles()
{
    if (!g_engine || m_motionState == QLatin1String("loading"))
        return;
    m_motionState = QStringLiteral("loading");
    emit motionTitlesChanged();
    /* The server may take seconds to start: ask on a thread. */
    QPointer<EngineController> self(this);
    std::thread([self] {
        std::string error;
        const auto titles = g_engine->motionTitles(&error);
        QVariantList list;
        for (const MotionTitle &title : titles)
            list.append(QVariantMap{{QStringLiteral("id"), QString::fromStdString(title.id)},
                                    {QStringLiteral("label"), QString::fromStdString(title.name)},
                                    {QStringLiteral("width"), int(title.width)},
                                    {QStringLiteral("height"), int(title.height)},
                                    {QStringLiteral("rows"), [&title] {
                                         QStringList rows;
                                         for (const std::string &row : title.rows)
                                             rows << QString::fromStdString(row);
                                         return rows;
                                     }()},
                                    {QStringLiteral("columns"), [&title] {
                                         QStringList columns;
                                         for (const std::string &column : title.columns)
                                             columns << QString::fromStdString(column);
                                         return columns;
                                     }()},
                                    /* Each row's cells, padded to the columns: the
                                     * protocol drops trailing empty values. */
                                    {QStringLiteral("cells"), [&title] {
                                         QVariantList cells;
                                         for (const auto &row : title.cells) {
                                             QStringList values;
                                             for (const std::string &value : row)
                                                 values << QString::fromStdString(value);
                                             while (values.size() < qsizetype(title.columns.size()))
                                                 values << QString();
                                             cells.append(values);
                                         }
                                         return cells;
                                     }()},
                                    {QStringLiteral("thumbnail"),
                                     title.thumbnail.empty()
                                         ? QString()
                                         : QStringLiteral("data:image/png;base64,") +
                                               QString::fromStdString(title.thumbnail)}});
        const QString state = titles.empty() && !error.empty() ? QString::fromStdString(error) : QString();
        QMetaObject::invokeMethod(qApp, [self, list, state] {
            if (!self)
                return;
            self->m_motionTitles = list;
            self->m_motionState = state;
            emit self->motionTitlesChanged();
        });
    }).detach();
}

void EngineController::cueTitle(int source)
{
    if (!g_engine || !g_engine->cueTitle(SourceId(source), true))
        return;
    const SourceRecord *record = findSource(SourceId(source));
    logEvent(QStringLiteral("cue\t%1").arg(record ? record->name : QString::number(source)));
}

void EngineController::cueTitleRow(int source, int row)
{
    if (!g_engine || row < 0 || !g_engine->cueTitle(SourceId(source), true, row))
        return;
    m_cuedRows.insert(source, row);
    updateTitleCues();
    const SourceRecord *record = findSource(SourceId(source));
    logEvent(QStringLiteral("cue\t%1 row %2").arg(record ? record->name : QString::number(source)).arg(row + 1));
}

void EngineController::uncueTitle(int source)
{
    if (!g_engine || !g_engine->cueTitle(SourceId(source), false))
        return;
    const SourceRecord *record = findSource(SourceId(source));
    logEvent(QStringLiteral("uncue\t%1").arg(record ? record->name : QString::number(source)));
}

void EngineController::editTitle(int source)
{
    const SourceRecord *record = findSource(SourceId(source));
    if (!record || record->kind != SourceKind::Title)
        return;
    /* The editor sits next to the renderer the title server runs. */
    const QString renderer = QString::fromStdWString(MotionLink::rendererPath());
    const QString editor = QFileInfo(renderer).absolutePath() + QStringLiteral("/Flux Motion.exe");
    if (renderer.isEmpty() || !QFileInfo::exists(editor)) {
        setError(tr("The Flux Motion editor was not found."));
        return;
    }
    const auto found = record->settings.find("title");
    const QString titleId = found == record->settings.end() ? QString() : QString::fromStdString(found->second);
    if (!QProcess::startDetached(editor, {QStringLiteral("--title-id"), titleId}, QFileInfo(editor).absolutePath()))
        setError(tr("The Flux Motion editor could not be started."));
}

void EngineController::logEvent(const QString &event) const
{
    const QString folder = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/logs");
    QDir().mkpath(folder);
    const QDateTime now = QDateTime::currentDateTime();
    QFile file(folder + QStringLiteral("/live-%1.log").arg(now.toString(QStringLiteral("yyyy-MM-dd"))));
    if (!file.open(QIODevice::Append | QIODevice::Text))
        return;
    QTextStream out(&file);
    out << now.toString(Qt::ISODateWithMs) << '\t' << QString::number(g_engine ? g_engine->clock() : 0.0, 'f', 3)
        << '\t' << event << '\n';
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
    for (const QJsonValue &value : root.value(QStringLiteral("canvases")).toArray()) {
        const QJsonObject object = value.toObject();
        CanvasInfo info;
        info.id = CanvasId(object.value(QStringLiteral("id")).toInteger());
        if (info.id == kMainCanvas)
            continue;
        info.name = object.value(QStringLiteral("name")).toString(tr("Vertical")).toStdString();
        info.width = std::uint32_t(std::clamp(object.value(QStringLiteral("width")).toInt(1080), 16, 7680));
        info.height = std::uint32_t(std::clamp(object.value(QStringLiteral("height")).toInt(1920), 16, 7680));
        m_nextCanvasId = std::max(m_nextCanvasId, info.id + 1);
        m_canvases.push_back(info);
    }
    m_viewCanvas = CanvasId(root.value(QStringLiteral("viewCanvas")).toInteger());
    if (!std::any_of(m_canvases.begin(), m_canvases.end(), [this](const CanvasInfo &c) { return c.id == m_viewCanvas; }))
        m_viewCanvas = kMainCanvas;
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
        const auto readLayers = [&](const QJsonArray &array) {
            std::vector<Layer> layers;
            for (const QJsonValue &layerValue : array) {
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
                layers.push_back(layer);
            }
            return layers;
        };
        scene.layers = readLayers(object.value(QStringLiteral("layers")).toArray());
        const QJsonObject layouts = object.value(QStringLiteral("canvasLayouts")).toObject();
        for (auto it = layouts.begin(); it != layouts.end(); ++it) {
            const CanvasId canvas = it.key().toULongLong();
            if (std::any_of(m_canvases.begin(), m_canvases.end(), [canvas](const CanvasInfo &c) { return c.id == canvas; }))
                scene.canvasLayers[canvas] = readLayers(it.value().toArray());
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
    const auto writeLayers = [](const std::vector<Layer> &list) {
        QJsonArray layers;
        for (const Layer &layer : list) {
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
        return layers;
    };
    QJsonArray scenes;
    for (const Scene &scene : m_scenes) {
        QJsonObject object{
            {QStringLiteral("id"), qint64(scene.id)},
            {QStringLiteral("name"), QString::fromStdString(scene.name)},
            {QStringLiteral("layers"), writeLayers(scene.layers)},
        };
        QJsonObject layouts;
        for (const auto &[canvas, layers] : scene.canvasLayers)
            layouts.insert(QString::number(canvas), writeLayers(layers));
        if (!layouts.isEmpty())
            object.insert(QStringLiteral("canvasLayouts"), layouts);
        scenes.append(object);
    }
    QJsonArray canvases;
    for (const CanvasInfo &info : m_canvases)
        canvases.append(QJsonObject{{QStringLiteral("id"), qint64(info.id)},
                                    {QStringLiteral("name"), QString::fromStdString(info.name)},
                                    {QStringLiteral("width"), int(info.width)},
                                    {QStringLiteral("height"), int(info.height)}});
    const QJsonObject root{
        {QStringLiteral("format"), 1},
        {QStringLiteral("canvas"), QJsonObject{{QStringLiteral("width"), int(m_canvas.width)},
                                               {QStringLiteral("height"), int(m_canvas.height)},
                                               {QStringLiteral("fps"), int(m_canvas.fps)}}},
        {QStringLiteral("canvases"), canvases},
        {QStringLiteral("viewCanvas"), qint64(m_viewCanvas)},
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
