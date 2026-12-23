#include "engine-controller.h"
#include "language.h"

#include "engine/media/asio-input.h"
#include "engine/sources/audio-source.h"
#include "engine/sources/browser-source.h"
#include "engine/sources/camera-source.h"
#include "engine/sources/media-source.h"
#include "engine/sources/slideshow-source.h"
#include "engine/sources/ndi-source.h"
#include "engine/plugins/plugin-manager.h"
#include "engine/sources/graphics-capture-source.h"
#include "engine/sources/title-source.h"
#include "title-store.h"
#include "engine/sources/whip-source.h"
#include "app-settings.h"
#include "output-controller.h"
#include "workspace.h"

#include <QQmlEngine>
#include <QQuickGraphicsDevice>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QClipboard>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QDateTime>
#include <QPointer>
#include <QProcess>
#include <QTextStream>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <QUuid>
#include <QtQml/qqmlengine.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <thread>
#include <utility>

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
    case SourceKind::Title: return QObject::tr("Graphic");
    case SourceKind::AudioInput: return QObject::tr("Audio input");
    case SourceKind::AudioOutput: return QObject::tr("Audio output capture");
    case SourceKind::AudioApplication: return QObject::tr("Application audio");
    case SourceKind::Media: return QObject::tr("Media");
    case SourceKind::Ndi: return QObject::tr("NDI");
    case SourceKind::Browser: return QObject::tr("Browser");
    case SourceKind::WhipInput: return QObject::tr("WHIP input");
    case SourceKind::Plugin: return QObject::tr("Plugin source");
    case SourceKind::Scene: return QObject::tr("Scene");
    case SourceKind::Slideshow: return QObject::tr("Image slideshow");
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
    case SourceKind::AudioInput: return QStringLiteral("audio-input");
    case SourceKind::AudioOutput: return QStringLiteral("audio-desktop");
    case SourceKind::AudioApplication: return QStringLiteral("audio-app");
    case SourceKind::Media: return QStringLiteral("source-media");
    case SourceKind::Ndi: return QStringLiteral("source-ndi");
    case SourceKind::Browser: return QStringLiteral("source-browser");
    case SourceKind::WhipInput: return QStringLiteral("source-whip");
    case SourceKind::Plugin: return QStringLiteral("plugin");
    case SourceKind::Scene: return QStringLiteral("scene");
    case SourceKind::Slideshow: return QStringLiteral("source-slideshow");
    }
    return QStringLiteral("scene");
}

QJsonArray video_filters_to_json(const std::vector<VideoFilter> &filters)
{
    QJsonArray array;
    for (const VideoFilter &f : filters) {
        QJsonObject values;
        for (const auto &[key, value] : f.values)
            values.insert(QString::fromStdString(key), value);
        QJsonObject object{{QStringLiteral("kind"), QString::fromStdString(f.kind)},
                           {QStringLiteral("name"), QString::fromStdString(f.name)},
                           {QStringLiteral("enabled"), f.enabled},
                           {QStringLiteral("values"), values}};
        if (!f.file.empty())
            object.insert(QStringLiteral("file"), QString::fromStdString(f.file));
        array.append(object);
    }
    return array;
}

std::vector<VideoFilter> video_filters_from_json(const QJsonArray &array)
{
    std::vector<VideoFilter> filters;
    for (const QJsonValue &value : array) {
        const QJsonObject object = value.toObject();
        VideoFilter f;
        f.kind = object.value(QStringLiteral("kind")).toString().toStdString();
        if (f.kind.empty())
            continue;
        f.name = object.value(QStringLiteral("name")).toString().toStdString();
        f.enabled = object.value(QStringLiteral("enabled")).toBool(true);
        f.file = object.value(QStringLiteral("file")).toString().toStdString();
        const QJsonObject values = object.value(QStringLiteral("values")).toObject();
        for (auto it = values.begin(); it != values.end(); ++it)
            f.values[it.key().toStdString()] = it.value().toDouble();
        filters.push_back(std::move(f));
    }
    return filters;
}

QJsonArray audio_filters_to_json(const std::vector<flux::broadcaster::media::AudioFilterSpec> &filters)
{
    QJsonArray array;
    for (const auto &f : filters) {
        QJsonObject values;
        for (const auto &[key, value] : f.values)
            values.insert(QString::fromStdString(key), value);
        array.append(QJsonObject{{QStringLiteral("kind"), QString::fromStdString(f.kind)},
                                 {QStringLiteral("name"), QString::fromStdString(f.name)},
                                 {QStringLiteral("enabled"), f.enabled},
                                 {QStringLiteral("values"), values}});
    }
    return array;
}

std::vector<flux::broadcaster::media::AudioFilterSpec> audio_filters_from_json(const QJsonArray &array)
{
    std::vector<flux::broadcaster::media::AudioFilterSpec> filters;
    for (const QJsonValue &value : array) {
        const QJsonObject object = value.toObject();
        flux::broadcaster::media::AudioFilterSpec f;
        f.kind = object.value(QStringLiteral("kind")).toString().toStdString();
        if (!flux::broadcaster::media::audio_filter_kind_known(f.kind))
            continue;
        f.name = object.value(QStringLiteral("name")).toString().toStdString();
        f.enabled = object.value(QStringLiteral("enabled")).toBool(true);
        const QJsonObject values = object.value(QStringLiteral("values")).toObject();
        for (auto it = values.begin(); it != values.end(); ++it)
            f.values[it.key().toStdString()] = it.value().toDouble();
        filters.push_back(std::move(f));
    }
    return filters;
}

std::string setting_or(const SourceSettings &settings, const char *key, const char *fallback)
{
    const auto found = settings.find(key);
    return found == settings.end() ? std::string(fallback) : found->second;
}

} // namespace

QVariantMap itemTransitionMap(const ItemTransition &item)
{
    const char *kind = item.kind == ItemTransition::Kind::Fade    ? "fade"
                       : item.kind == ItemTransition::Kind::Slide ? "slide"
                       : item.kind == ItemTransition::Kind::Swipe ? "swipe"
                                                                  : "none";
    const char *direction = item.direction == Direction::Right  ? "right"
                            : item.direction == Direction::Up   ? "up"
                            : item.direction == Direction::Down ? "down"
                                                                : "left";
    return {{QStringLiteral("kind"), QLatin1String(kind)},
            {QStringLiteral("direction"), QLatin1String(direction)},
            {QStringLiteral("ms"), item.ms}};
}

ItemTransition item_transition_from_json(const QJsonObject &object)
{
    ItemTransition item;
    const QString kind = object.value(QStringLiteral("kind")).toString();
    item.kind = kind == QLatin1String("fade")    ? ItemTransition::Kind::Fade
                : kind == QLatin1String("slide") ? ItemTransition::Kind::Slide
                : kind == QLatin1String("swipe") ? ItemTransition::Kind::Swipe
                                                 : ItemTransition::Kind::None;
    const QString direction = object.value(QStringLiteral("direction")).toString();
    item.direction = direction == QLatin1String("right")  ? Direction::Right
                     : direction == QLatin1String("up")   ? Direction::Up
                     : direction == QLatin1String("down") ? Direction::Down
                                                          : Direction::Left;
    item.ms = std::clamp(object.value(QStringLiteral("ms")).toInt(300), 50, 20000);
    return item;
}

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
        finishTransition();
        commit();
    });

    connect(AppSettings::instance(), &AppSettings::changed, this, &EngineController::applyThumbnailInterval);
    /* Names given to cameras before audio devices had them too. */
    if (AppSettings *app = AppSettings::instance(); app->values().contains(QStringLiteral("cameraNames"))) {
        QVariantMap names = app->value(QStringLiteral("deviceNames")).toMap();
        const QVariantMap cameras = app->value(QStringLiteral("cameraNames")).toMap();
        for (auto it = cameras.begin(); it != cameras.end(); ++it)
            if (!names.contains(it.key()))
                names.insert(it.key(), it.value());
        app->setValue(QStringLiteral("deviceNames"), names);
        app->resetValue(QStringLiteral("cameraNames"));
    }
    applyDeviceNames();
    connect(AppSettings::instance(), &AppSettings::changed, this, &EngineController::applyDeviceNames);
    m_unloadTimer.setSingleShot(true);
    connect(&m_unloadTimer, &QTimer::timeout, this, &EngineController::pushState);
    connect(AppSettings::instance(), &AppSettings::changed, this, [this] {
        const bool on = AppSettings::instance()->value(QStringLiteral("unloadHiddenSources")).toBool();
        if (on || !m_unloaded.empty())
            pushState();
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

    resetTransitions();
    load();
    commit();
    applyGroupScenes(0, m_program);
    commit(false);
    /* Development aid: FLUX_BROADCASTER_TEST_FADE_AT=<seconds> starts a fade
     * then (and selects the top source), for checks without input. */
    bool ok = false;
    const double fadeAt = qEnvironmentVariable("FLUX_BROADCASTER_TEST_FADE_AT").toDouble(&ok);
    if (ok && fadeAt >= 0) {
        QTimer::singleShot(int(fadeAt * 1000), this, [this] {
            transition();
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
    if (std::any_of(m_keys.begin(), m_keys.end(),
                    [source](const KeyRecord &record) { return record.key.source == source; }))
        return true;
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
            {QStringLiteral("hidden"), scene.hidden},
            {QStringLiteral("color"), QString::fromStdString(scene.color)},
        });
    }
    return list;
}

void EngineController::setSceneThumbnails(bool on)
{
    if (on == m_sceneThumbnails)
        return;
    m_sceneThumbnails = on;
    applyThumbnailInterval();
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

static bool is_device(SourceKind kind)
{
    return kind == SourceKind::Display || kind == SourceKind::Window || kind == SourceKind::Camera ||
           kind == SourceKind::Ndi || is_audio_only(kind);
}

static bool is_global(const SourceSettings &settings)
{
    const auto found = settings.find("global");
    return found != settings.end() && found->second == "1";
}

static bool is_stopped(const SourceSettings &settings)
{
    const auto found = settings.find("stopped");
    return found != settings.end() && found->second == "1";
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
            {QStringLiteral("status"), statusOf(layer.source)},
            {QStringLiteral("health"), healthOf(layer.source)},
            {QStringLiteral("source"), int(layer.source)},
            {QStringLiteral("visible"), layer.eye},
            {QStringLiteral("locked"), layer.locked},
            {QStringLiteral("group"), layer.group},
            {QStringLiteral("color"), QString::fromStdString(layer.color)},
            {QStringLiteral("show"), itemTransitionMap(layer.show)},
            {QStringLiteral("hide"), itemTransitionMap(layer.hide)},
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
        {QStringLiteral("status"), statusOf(layer.source)},
        {QStringLiteral("health"), healthOf(layer.source)},
        {QStringLiteral("locked"), isLocked(layer)},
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
        {QStringLiteral("scaling"), t.scaling == LayerScaling::Fsr ? QStringLiteral("fsr") : QStringLiteral("bilinear")},
        {QStringLiteral("sharpness"), qRound(t.fsrSharpness * 100.0f)},
        {QStringLiteral("blend"), QString::fromLatin1(layer_blend_id(layer.blend))},
        {QStringLiteral("live"), source && source->kind == SourceKind::Camera},
        {QStringLiteral("device"), source && is_device(source->kind)},
        {QStringLiteral("running"), !source || !is_stopped(source->settings)},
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

QVariantMap EngineController::video() const
{
    return {{QStringLiteral("width"), int(m_canvas.width)},
            {QStringLiteral("height"), int(m_canvas.height)},
            {QStringLiteral("fps"), int(m_canvas.fps)}};
}

QString EngineController::setVideo(int width, int height, int fps)
{
    if (width < 16 || height < 16 || width > 7680 || height > 4320 || fps < 1 || fps > 240)
        return tr("The size must be 16 to 7680 × 16 to 4320 and the frame rate 1 to 240.");
    if (OutputController *outputs = OutputController::instance(); outputs && outputs->anyActive())
        return tr("Stop the outputs before changing the canvas.");
    if (int(m_canvas.width) == width && int(m_canvas.height) == height && int(m_canvas.fps) == fps)
        return {};
    m_canvas.width = std::uint32_t(width);
    m_canvas.height = std::uint32_t(height);
    m_canvas.fps = std::uint32_t(fps);
    commit();
    emit canvasesChanged();
    emit layersChanged();
    emit selectionChanged();
    return {};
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
    finishTransition();
    m_studioMode = on;
    m_selectedLayer = -1;
    emit studioModeChanged();
    emit scenesChanged();
    emit selectionChanged();
    commit();
}

void EngineController::setTransitionMs(int ms)
{
    ms = std::clamp(ms, 50, 20000); /* as OBS's Duration (50 to 20000 ms) */
    if (m_transitionMs == ms)
        return;
    m_transitionMs = ms;
    emit transitionChanged();
    touched();
}

void EngineController::setSwapScenes(bool on)
{
    if (m_swapScenes == on)
        return;
    m_swapScenes = on;
    emit transitionChanged();
    touched();
}

void EngineController::setError(const QString &error)
{
    m_lastError = flux::broadcaster::ui::engineText(error);
    emit lastErrorChanged();
}

/* ---- hotkeys ---- */

void EngineController::activateSceneById(int scene)
{
    activateScene(indexOf(SceneId(scene)));
}

void EngineController::setCollectionHotkey(const QString &id, const QStringList &keys)
{
    /* An empty list is kept: it clears a standard combination. */
    m_hotkeys.insert(id, keys);
    emit collectionHotkeysChanged();
    touched();
}

void EngineController::resetCollectionHotkey(const QString &id)
{
    if (!m_hotkeys.remove(id))
        return;
    emit collectionHotkeysChanged();
    touched();
}

QVariantMap EngineController::hotkeyTargets() const
{
    QVariantList scenes, media;
    for (const Scene &scene : m_scenes) {
        QVariantList items;
        std::set<SourceId> seen;
        const auto add = [&](const std::vector<Layer> &layers) {
            /* Top first, as the Sources dock lists them. */
            for (const Layer &layer : layers) {
                const SourceRecord *source = findSource(layer.source);
                if (source && seen.insert(layer.source).second)
                    items.append(QVariantMap{{QStringLiteral("source"), int(source->id)},
                                             {QStringLiteral("name"), source->name}});
            }
        };
        add(scene.layers);
        for (const auto &[canvas, layers] : scene.canvasLayers)
            add(layers);
        scenes.append(QVariantMap{{QStringLiteral("id"), int(scene.id)},
                                  {QStringLiteral("name"), QString::fromStdString(scene.name)},
                                  {QStringLiteral("items"), items}});
    }
    for (const SourceRecord &record : m_sources)
        if (record.kind == SourceKind::Media || record.kind == SourceKind::Slideshow)
            media.append(QVariantMap{{QStringLiteral("source"), int(record.id)},
                                     {QStringLiteral("name"), record.name}});
    return {{QStringLiteral("scenes"), scenes}, {QStringLiteral("media"), media}};
}

void EngineController::setSceneItemVisible(int scene, int source, bool visible)
{
    setSceneItem(scene, source, visible, nullptr);
}

void EngineController::setSceneItem(int scene, int source, bool visible, const ItemTransition *once)
{
    Scene *found = findScene(SceneId(scene));
    if (!found)
        return;
    bool changed = false;
    const auto apply = [&](std::vector<Layer> &layers) {
        for (Layer &layer : layers)
            if (layer.source == SourceId(source) && layer.eye != visible) {
                layer.eye = visible;
                if (once)
                    layer.next = *once;
                changed = true;
            }
    };
    apply(found->layers);
    for (auto &[canvas, layers] : found->canvasLayers)
        apply(layers);
    if (changed) {
        applyVisibility(*found);
        commit();
    }
}

void EngineController::loadHotkeys(const QJsonObject &saved, const std::map<SourceId, SourceId> &remap)
{
    for (auto it = saved.begin(); it != saved.end(); ++it) {
        QStringList parts = it.key().split(QLatin1Char('.'));
        /* Which part of the id is a source. */
        const QString type = parts.value(0);
        const int at = type == QLatin1String("audio") || type == QLatin1String("media") ? 1
                       : type == QLatin1String("item") || (type == QLatin1String("key") &&
                                                           parts.value(1) == QLatin1String("source")) ? 2
                                                                                                        : -1;
        if (at >= 0 && at < parts.size()) {
            const auto mapped = remap.find(SourceId(parts[at].toULongLong()));
            if (mapped == remap.end())
                continue;
            parts[at] = QString::number(mapped->second);
        }
        QStringList keys;
        for (const QJsonValue &key : it.value().toArray())
            keys << key.toString();
        m_hotkeys.insert(parts.join(QLatin1Char('.')), keys);
    }
    emit collectionHotkeysChanged();
}

QJsonObject EngineController::saveHotkeys() const
{
    QJsonObject saved;
    for (auto it = m_hotkeys.begin(); it != m_hotkeys.end(); ++it) {
        const QStringList parts = it.key().split(QLatin1Char('.'));
        const QString type = parts.value(0);
        /* A scene id is used again after the last scene is removed: nothing
         * of a scene or source that is gone is kept. */
        if ((type == QLatin1String("scene") || type == QLatin1String("item")) &&
            !findScene(SceneId(parts.value(1).toULongLong())))
            continue;
        if (((type == QLatin1String("audio") || type == QLatin1String("media")) &&
             !findSource(SourceId(parts.value(1).toULongLong()))) ||
            (type == QLatin1String("item") && !findSource(SourceId(parts.value(2).toULongLong()))))
            continue;
        saved.insert(it.key(), QJsonArray::fromStringList(it.value().toStringList()));
    }
    return saved;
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
    const QString from = QString::fromStdString(m_scenes[std::size_t(index)].name);
    m_scenes[std::size_t(index)].name = name.trimmed().toStdString();
    emit sceneRenamed(from, name.trimmed());
    commit(false);
}

void EngineController::setSceneHidden(int index, bool hidden)
{
    if (index < 0 || index >= int(m_scenes.size()) || m_scenes[std::size_t(index)].hidden == hidden)
        return;
    m_scenes[std::size_t(index)].hidden = hidden;
    commit(false);
}

void EngineController::setSceneColor(int index, const QString &color)
{
    if (index < 0 || index >= int(m_scenes.size()) || m_scenes[std::size_t(index)].color == color.toStdString())
        return;
    m_scenes[std::size_t(index)].color = color.toStdString();
    commit(false);
}

void EngineController::removeScene(int index)
{
    if (index < 0 || index >= int(m_scenes.size()) || m_scenes.size() <= 1)
        return;
    const SceneId id = m_scenes[std::size_t(index)].id;
    if (m_transitionActive && (id == m_program || id == m_transition.from || id == m_previewAfter))
        finishTransition();
    m_scenes.erase(m_scenes.begin() + index);
    m_sceneTransitions.remove(id);
    dropKeys(id, 0);
    for (const QString &hotkey : m_hotkeys.keys())
        if (hotkey.startsWith(QStringLiteral("scene.%1.").arg(id)) ||
            hotkey.startsWith(QStringLiteral("item.%1.").arg(id)) ||
            hotkey.startsWith(QStringLiteral("key.scene.%1.").arg(id)))
            m_hotkeys.remove(hotkey);
    emit collectionHotkeysChanged();
    if (m_program == id) {
        m_program = m_scenes.front().id;
        applyGroupScenes(0, m_program);
    }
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
    if (m_studioMode) {
        /* Chosen by hand while a transition runs: the swap does not undo it. */
        m_preview = id;
        m_previewAfter = 0;
    } else {
        if (deferForUncue(id, [this, index] { activateScene(index); }))
            return;
        transitionTo(id, true);
    }
    emit selectionChanged();
    commit();
}

void EngineController::finishTransition(bool sync)
{
    if (!m_transitionActive)
        return;
    m_transitionTimer.stop();
    m_transitionActive = false;
    if (const SceneId next = std::exchange(m_previewAfter, 0); next && next != m_preview && findScene(next)) {
        m_preview = next;
        m_selectedLayer = -1;
        emit selectionChanged();
    }
    /* The titles that came in with it are cued now. */
    if (sync)
        syncTitleSources();
    emit transitionChanged();
}

void EngineController::cut()
{
    if (!m_studioMode)
        return;
    /* A running transition ends here; a cut during one only does that. */
    if (m_transitionActive) {
        finishTransition();
        commit();
        return;
    }
    if (deferForUncue(m_preview, [this] { cut(); }))
        return;
    const SceneId old = m_program;
    transitionTo(m_preview, false);
    if (m_swapScenes && old != m_preview) {
        m_preview = old;
        m_selectedLayer = -1;
        emit selectionChanged();
    }
    commit();
}

void EngineController::transition()
{
    transitionWith(0, -1);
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
    } else if (kind == QLatin1String("audio_input") || kind == QLatin1String("audio_output")) {
        const bool outputs = kind == QLatin1String("audio_output");
        add({}, tr("Default").toStdString());
        for (const flux::broadcaster::media::AudioDevice &device : flux::broadcaster::media::list_audio_devices(outputs))
            add(device.id, device.name);
        if (!outputs)
            for (const flux::broadcaster::media::AudioDevice &device : flux::broadcaster::media::list_asio_devices())
                add(device.id, device.name);
    } else if (kind == QLatin1String("audio_app")) {
        for (const AudioApplication &app : list_audio_applications())
            add(app.executable, app.label);
    } else if (kind == QLatin1String("ndi")) {
        std::string error;
        for (const NdiSourceInfo &source : list_ndi_sources(&error))
            add(source.name, source.name);
        if (!error.empty())
            const_cast<EngineController *>(this)->setError(QString::fromStdString(error));
    } else if (kind == QLatin1String("plugin")) {
        for (const PluginSourceKind &source : PluginManager::instance().sourceKinds())
            add(source.id, source.label + " (" + source.plugin + ")");
    } else if (kind == QLatin1String("scene")) {
        /* Every scene but the one being edited (it cannot hold itself). */
        for (const Scene &scene : m_scenes)
            if (scene.id != editSceneId())
                add(std::to_string(scene.id), scene.name);
    }
    return list;
}

SourceId EngineController::createSource(SourceKind kind, const SourceSettings &settings, const QString &name,
                                        SourceId id)
{
    if (!g_engine)
        return 0;
    /* A stopped source keeps its id and settings, without an engine source. */
    if (settings.count("stopped") && settings.at("stopped") == "1") {
        const SourceId reserved = g_engine->reserveSourceId(id);
        m_sources.push_back({reserved, kind, settings, name});
        return reserved;
    }
    std::string error;
    const SourceId created = g_engine->createSource(kind, settings, error, id);
    if (!created) {
        setError(tr("%1 could not be added: %2").arg(name, QString::fromStdString(error)));
        return 0;
    }
    m_sources.push_back({created, kind, settings, name});
    if (kind == SourceKind::Title) {
        applyTitleOptions(created);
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

void EngineController::addLayer(SourceId source, bool visible)
{
    Scene *scene = findScene(editSceneId());
    if (!scene || !source)
        return;
    Layer layer;
    layer.id = m_nextLayerId++;
    layer.source = source;
    layer.eye = layer.visible = visible;
    /* A canvas that follows the main layout gets it through the main one. */
    std::vector<Layer> *layers = editLayers();
    if (!layers)
        layers = &scene->layers;
    layers->insert(layers->begin(), layer);
    /* The new layer, chosen alone (the selection and the primary agree). */
    m_selection = {layer.id};
    m_selectedLayer = 0;
    emit selectionChanged();
    commit();
}

void EngineController::addSource(const QString &kind, const QString &target, const QString &label,
                                 const QString &wanted, bool visible)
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
    case SourceKind::AudioInput:
    case SourceKind::AudioOutput:
    case SourceKind::AudioApplication:
    case SourceKind::Ndi:
        settings["device"] = target.toStdString();
        break;
    case SourceKind::Media:
        settings["path"] = target.toStdString();
        settings["loop"] = "1";
        settings["hardware"] = "1";
        settings["preload"] = "1";
        settings["start"] = "always";
        settings["restartOnActive"] = "1";
        settings["closeWhenInactive"] = "0";
        if (label.isEmpty())
            name = MediaSource::isNetwork(target.toStdString()) ? target : QFileInfo(target).fileName();
        break;
    case SourceKind::Browser: {
        settings["url"] = target.toStdString();
        settings["width"] = std::to_string(m_canvas.width);
        settings["height"] = std::to_string(m_canvas.height);
        settings["css"] = "body { background-color: rgba(0, 0, 0, 0); margin: 0px auto; overflow: hidden; }";
        settings["audio"] = "mixer";
        settings["refreshOnAir"] = "0";
        settings["profile"] = QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
        if (const QString host = QUrl(target).host(); label.isEmpty() && !host.isEmpty())
            name = host;
        else if (label.isEmpty() && !target.isEmpty())
            name = QFileInfo(target).fileName();
        break;
    }
    case SourceKind::WhipInput: {
        /* A name of its own in the URL, and a secret to publish with. */
        const auto taken = [this](const std::string &wanted) {
            return std::any_of(m_sources.begin(), m_sources.end(), [&](const SourceRecord &record) {
                return record.kind == SourceKind::WhipInput && setting_or(record.settings, "name", "") == wanted;
            });
        };
        std::string path = "live";
        for (int n = 2; taken(path); ++n)
            path = "live" + std::to_string(n);
        settings["name"] = path;
        settings["token"] = QUuid::createUuid().toString(QUuid::Id128).left(16).toStdString();
        settings["port"] = "8190";
        settings["bufferMs"] = "150";
        break;
    }
    case SourceKind::Plugin: {
        settings["plugin"] = target.toStdString();
        for (const PluginSourceKind &source : PluginManager::instance().sourceKinds())
            if (source.id == target.toStdString())
                name = QString::fromStdString(source.label);
        break;
    }
    case SourceKind::Scene: {
        /* target: the scene's id. */
        settings["scene"] = target.toStdString();
        if (label.isEmpty())
            if (const Scene *scene = findScene(SceneId(target.toULongLong())))
                name = QString::fromStdString(scene->name);
        break;
    }
    case SourceKind::Slideshow:
        /* target: the images, one path a line. */
        settings["files"] = target.toStdString();
        settings["interval"] = "5";
        settings["loop"] = "1";
        settings["shuffle"] = "0";
        break;
    case SourceKind::TestPattern:
        break;
    }
    name = uniqueSourceName(wanted.trimmed().isEmpty() ? name : wanted.trimmed(), 0);
    addLayer(createSource(sourceKind, settings, name), visible);
}

EngineController::SourceRecord *EngineController::findSourceRecord(SourceId id)
{
    for (SourceRecord &record : m_sources)
        if (record.id == id)
            return &record;
    return nullptr;
}

QString EngineController::healthOf(SourceId id) const
{
    if (!g_engine)
        return QStringLiteral("ok");
    const SourceRecord *record = findSource(id);
    if (record && is_stopped(record->settings))
        return QStringLiteral("ok");
    switch (g_engine->sourceHealth(id).level) {
    case HealthLevel::Warn:
        return QStringLiteral("warn");
    case HealthLevel::Bad:
        return QStringLiteral("bad");
    default:
        return QStringLiteral("ok");
    }
}

QString EngineController::statusOf(SourceId id) const
{
    if (const SourceRecord *record = findSource(id); record && is_stopped(record->settings))
        return tr("Stopped");
    if (m_unloaded.count(id))
        return tr("Unloaded while hidden");
    return g_engine ? flux::broadcaster::ui::engineText(QString::fromStdString(g_engine->sourceStatus(id))) : QString();
}

namespace {

QVariantMap param(const QString &key, const QString &label, const QString &type, double min, double max, double step,
                  double value, const QString &unit = {})
{
    return QVariantMap{{QStringLiteral("key"), key},   {QStringLiteral("label"), label},
                       {QStringLiteral("type"), type}, {QStringLiteral("min"), min},
                       {QStringLiteral("max"), max},   {QStringLiteral("step"), step},
                       {QStringLiteral("value"), value}, {QStringLiteral("unit"), unit}};
}

/* A range: two numbers kept under two keys (from, to) and shown as one slider
 * with two handles. `value` and `valueHigh` are the defaults. */
QVariantMap rangeParam(const QString &key, const QString &keyHigh, const QString &label, double min, double max,
                       double step, double value, double valueHigh)
{
    QVariantMap map = param(key, label, QStringLiteral("range"), min, max, step, value);
    map.insert(QStringLiteral("keyHigh"), keyHigh);
    map.insert(QStringLiteral("valueHigh"), valueHigh);
    return map;
}

/* A choice: the value is the index of the option. */
QVariantMap choiceParam(const QString &key, const QString &label, const QStringList &options, int value)
{
    QVariantMap map = param(key, label, QStringLiteral("choice"), 0, options.size() - 1, 1, value);
    map.insert(QStringLiteral("options"), options);
    return map;
}

QVariantMap filter_kind(const QString &id, const QString &label, const QVariantList &params)
{
    return QVariantMap{{QStringLiteral("kind"), id}, {QStringLiteral("label"), label}, {QStringLiteral("params"), params}};
}

} // namespace

QVariantMap EngineController::sourceInfo(int source) const
{
    const SourceRecord *record = findSource(SourceId(source));
    if (!record)
        return {};
    QVariantMap settings;
    for (const auto &[key, value] : record->settings)
        settings.insert(QString::fromStdString(key), QString::fromStdString(value));
    /* A plugin source: its parameters, as the filters' are listed. */
    QVariantList pluginParams;
    bool pluginAudio = false;
    if (record->kind == SourceKind::Plugin) {
        const std::string id = setting_or(record->settings, "plugin", "");
        for (const PluginSourceKind &source : PluginManager::instance().sourceKinds()) {
            if (source.id != id)
                continue;
            pluginAudio = source.hasAudio;
            for (const PluginParam &p : source.params) {
                const auto found = record->settings.find(p.key);
                const double value = found == record->settings.end() ? p.defaultValue : std::atof(found->second.c_str());
                pluginParams.append(param(QString::fromStdString(p.key), QString::fromStdString(p.label),
                                          QStringLiteral("number"), p.min, p.max, p.step, value,
                                          QString::fromStdString(p.unit)));
            }
        }
    }
    return QVariantMap{
        {QStringLiteral("pluginParams"), pluginParams},
        {QStringLiteral("source"), source},
        {QStringLiteral("name"), record->name},
        {QStringLiteral("kind"), kind_label(record->kind)},
        {QStringLiteral("kindId"), QString::fromLatin1(source_kind_id(record->kind))},
        {QStringLiteral("icon"), kind_icon(record->kind)},
        {QStringLiteral("device"), is_device(record->kind)},
        {QStringLiteral("running"), !is_stopped(record->settings)},
        {QStringLiteral("status"), statusOf(record->id)},
        {QStringLiteral("health"), healthOf(record->id)},
        {QStringLiteral("settings"), settings},
        {QStringLiteral("audioOnly"), is_audio_only(record->kind)},
        {QStringLiteral("global"), is_global(record->settings)},
        /* It can have sound: the filters tab shows audio filters. */
        {QStringLiteral("audio"), is_audio_only(record->kind) || record->kind == SourceKind::Camera ||
                                      record->kind == SourceKind::Window || record->kind == SourceKind::Title ||
                                      record->kind == SourceKind::Media || record->kind == SourceKind::Ndi ||
                                      record->kind == SourceKind::WhipInput ||
                                      (record->kind == SourceKind::Browser &&
                                       setting_or(record->settings, "audio", "mixer") == "mixer") ||
                                      pluginAudio},
        {QStringLiteral("video"), !is_audio_only(record->kind)},
    };
}

void EngineController::reopenSource(SourceId id, int delayMs)
{
    if (!g_engine)
        return;
    g_engine->destroySource(id);
    QTimer::singleShot(delayMs, this, [this, id] {
        SourceRecord *record = findSourceRecord(id);
        if (!record || is_stopped(record->settings) || !g_engine || g_engine->source(id))
            return;
        std::string error;
        if (!g_engine->createSource(record->kind, record->settings, error, id))
            setError(tr("%1 could not be opened: %2").arg(record->name, QString::fromStdString(error)));
        else if (record->kind == SourceKind::Title)
            applyTitleOptions(id);
        commit();
        emit selectionChanged();
    });
    emit layersChanged();
    emit selectionChanged();
}

void EngineController::setSourceSettings(int source, const QVariantMap &changes)
{
    SourceRecord *record = findSourceRecord(SourceId(source));
    if (!record || changes.isEmpty())
        return;
    bool changed = false, reopen = false, media = false;
    for (auto it = changes.begin(); it != changes.end(); ++it) {
        const std::string key = it.key().toStdString(), value = it.value().toString().toStdString();
        if (key == "stopped")
            continue;
        auto found = record->settings.find(key);
        if (found != record->settings.end() && found->second == value)
            continue;
        record->settings[key] = value;
        changed = true;
        /* The delay applies as it is, and the projector timer mark is not the
         * source's business; everything else opens the source again. */
        if (key == "projectorTimer" || key == "mediaControls") {
            continue;
        } else if (key == "syncOffsetMs") {
            if (g_engine)
                g_engine->setSourceSyncOffset(record->id, it.value().toDouble() / 1000.0);
        } else if (record->kind == SourceKind::Media &&
                   (key == "loop" || key == "playlistMode" || key == "restartOnActive" || key == "closeWhenInactive" || key == "preload" ||
                    key == "hardware" || key == "start")) {
            /* The file plays on where it is. */
            media = true;
        } else if (record->kind == SourceKind::Title && key != "title") {
            applyTitleOptions(record->id);
        } else {
            reopen = true;
        }
    }
    if (!changed)
        return;
    if (reopen && !is_stopped(record->settings))
        reopenSource(record->id, record->kind == SourceKind::Camera ? 400 : 0);
    else if (media && g_engine && !is_stopped(record->settings))
        g_engine->updateMediaSettings(record->id, record->settings);
    emit selectionChanged();
    touched();
}

void EngineController::renameSource(int source, const QString &name)
{
    SourceRecord *record = findSourceRecord(SourceId(source));
    const QString trimmed = name.trimmed();
    if (!record || trimmed.isEmpty() || trimmed == record->name)
        return;
    if (uniqueSourceName(trimmed, record->id) != trimmed) {
        setError(tr("Another source is called %1.").arg(trimmed));
        emit selectionChanged();
        return;
    }
    record->name = trimmed;
    emit layersChanged();
    emit selectionChanged();
    touched();
}

void EngineController::setSourceRunning(int source, bool running)
{
    SourceRecord *record = findSourceRecord(SourceId(source));
    if (!record || is_stopped(record->settings) == !running)
        return;
    if (running) {
        record->settings.erase("stopped");
        reopenSource(record->id, record->kind == SourceKind::Camera ? 400 : 0);
    } else {
        record->settings["stopped"] = "1";
        if (g_engine)
            g_engine->destroySource(record->id);
        emit layersChanged();
        emit selectionChanged();
        emit audioSourcesChanged();
    }
    touched();
}

void EngineController::restartSource(int source)
{
    SourceRecord *record = findSourceRecord(SourceId(source));
    if (!record || is_stopped(record->settings))
        return;
    reopenSource(record->id, record->kind == SourceKind::Camera ? 400 : 0);
}

void EngineController::refreshThumbnails()
{
    if (g_engine)
        g_engine->refreshThumbnails();
}

namespace {

/* A device the system lists now: its id and the system's name. */
struct ListedDevice {
    QString id;
    QString deviceName;
};

std::vector<ListedDevice> listed_devices(const QString &kind)
{
    namespace media = flux::broadcaster::media;
    std::vector<ListedDevice> list;
    if (kind == QLatin1String("camera")) {
        for (const CameraDevice &camera : list_cameras())
            list.push_back({QString::fromStdString(camera.id), QString::fromStdString(camera.deviceName)});
    } else if (kind == QLatin1String("audio_input") || kind == QLatin1String("audio_output")) {
        const bool outputs = kind == QLatin1String("audio_output");
        for (const media::AudioDevice &device : media::list_audio_devices(outputs))
            list.push_back({QString::fromStdString(device.id), QString::fromStdString(device.deviceName)});
        if (!outputs)
            for (const media::AudioDevice &device : media::list_asio_devices())
                list.push_back({QString::fromStdString(device.id), QString::fromStdString(device.deviceName)});
    }
    return list;
}

const QStringList &device_kinds()
{
    static const QStringList kinds{QStringLiteral("camera"), QStringLiteral("audio_input"),
                                   QStringLiteral("audio_output")};
    return kinds;
}

} // namespace

void EngineController::applyDeviceNames()
{
    const QVariantMap names = AppSettings::instance()->value(QStringLiteral("deviceNames")).toMap();
    std::map<std::string, std::string> map;
    for (auto it = names.begin(); it != names.end(); ++it)
        map[it.key().toStdString()] = it.value().toString().trimmed().toStdString();
    flux::broadcaster::media::set_device_names(std::move(map));
}

QVariantList EngineController::devices(const QString &kind) const
{
    const QVariantMap names = AppSettings::instance()->value(QStringLiteral("deviceNames")).toMap();
    QVariantList list;
    const auto entry = [&](const QString &id, const QString &deviceName, bool connected) {
        return QVariantMap{{QStringLiteral("id"), id},
                           {QStringLiteral("name"), names.value(id).toString()},
                           {QStringLiteral("deviceName"), deviceName},
                           {QStringLiteral("connected"), connected}};
    };
    if (kind == QLatin1String("missing")) {
        /* Named before, not connected now: the name waits for the device. */
        QStringList present;
        for (const QString &k : device_kinds())
            for (const ListedDevice &device : listed_devices(k))
                present.append(device.id);
        for (auto it = names.begin(); it != names.end(); ++it)
            if (!present.contains(it.key()))
                list.append(entry(it.key(), QString(), false));
        return list;
    }
    for (const ListedDevice &device : listed_devices(kind))
        list.append(entry(device.id, device.deviceName, true));
    return list;
}

void EngineController::setDeviceName(const QString &id, const QString &name)
{
    if (id.isEmpty())
        return;
    QVariantMap names = AppSettings::instance()->value(QStringLiteral("deviceNames")).toMap();
    const QString trimmed = name.trimmed();
    /* What the device was shown as until now, and will be from now on. */
    QString deviceName;
    for (const QString &kind : device_kinds())
        for (const ListedDevice &device : listed_devices(kind))
            if (device.id == id)
                deviceName = device.deviceName;
    const QString before = names.value(id).toString().isEmpty() ? deviceName : names.value(id).toString();
    const QString after = trimmed.isEmpty() ? deviceName : trimmed;
    if (trimmed.isEmpty())
        names.remove(id);
    else
        names.insert(id, trimmed);
    AppSettings::instance()->setValue(QStringLiteral("deviceNames"), names);

    /* Sources of this device that still carry the name it was shown as. */
    if (before.isEmpty() || after.isEmpty() || before == after)
        return;
    std::vector<SourceId> renamed;
    for (const SourceRecord &record : m_sources) {
        if (record.kind != SourceKind::Camera && record.kind != SourceKind::AudioInput &&
            record.kind != SourceKind::AudioOutput)
            continue;
        const auto device = record.settings.find("device");
        if (record.name == before && device != record.settings.end() &&
            QString::fromStdString(device->second) == id && uniqueSourceName(after, record.id) == after)
            renamed.push_back(record.id);
    }
    for (const SourceId source : renamed)
        renameSource(int(source), after);
}

void EngineController::applyThumbnailInterval()
{
    if (g_engine)
        g_engine->setThumbnailInterval(AppSettings::instance()->value(QStringLiteral("thumbnailInterval")).toDouble());
}

void EngineController::addImage(const QUrl &file)
{
    addSource(QStringLiteral("image"), file.toLocalFile(), {});
}

void EngineController::addMedia(const QUrl &file)
{
    addSource(QStringLiteral("media"), file.isLocalFile() ? file.toLocalFile() : file.toString(), {});
}

namespace {

enum class DroppedKind { None, Image, Media, Graphic };

/* What a dropped file is, by its extension. Stills Windows decodes go to the
 * image source; animated or less common stills, video and sound go to the
 * media source (FFmpeg reads them all). */
DroppedKind droppedKind(const QUrl &url)
{
    if (!url.isLocalFile())
        return DroppedKind::None;
    static const QSet<QString> images{
        QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("jpe"),
        QStringLiteral("jfif"), QStringLiteral("bmp"), QStringLiteral("dib"), QStringLiteral("tif"),
        QStringLiteral("tiff"), QStringLiteral("ico"), QStringLiteral("jxr"), QStringLiteral("heic"),
        QStringLiteral("heif"), QStringLiteral("avif"), QStringLiteral("exr")};
    static const QSet<QString> media{
        // animated and other stills
        QStringLiteral("gif"), QStringLiteral("webp"), QStringLiteral("apng"), QStringLiteral("tga"),
        // video
        QStringLiteral("mp4"), QStringLiteral("m4v"), QStringLiteral("mkv"), QStringLiteral("mov"),
        QStringLiteral("webm"), QStringLiteral("avi"), QStringLiteral("ts"), QStringLiteral("m2ts"),
        QStringLiteral("mts"), QStringLiteral("mxf"), QStringLiteral("flv"), QStringLiteral("f4v"),
        QStringLiteral("wmv"), QStringLiteral("asf"), QStringLiteral("mpg"), QStringLiteral("mpeg"),
        QStringLiteral("vob"), QStringLiteral("ogv"), QStringLiteral("3gp"), QStringLiteral("3g2"),
        // sound
        QStringLiteral("mp3"), QStringLiteral("wav"), QStringLiteral("flac"), QStringLiteral("ogg"),
        QStringLiteral("oga"), QStringLiteral("opus"), QStringLiteral("m4a"), QStringLiteral("aac"),
        QStringLiteral("wma"), QStringLiteral("aiff"), QStringLiteral("aif"), QStringLiteral("ac3"),
        QStringLiteral("eac3"), QStringLiteral("mka"), QStringLiteral("amr")};
    const QString suffix = QFileInfo(url.toLocalFile()).suffix().toLower();
    if (suffix == QLatin1String("fxm") || suffix == QLatin1String("fxmt") || suffix == QLatin1String("fxmp") ||
        suffix == QLatin1String("fxmproj"))
        return DroppedKind::Graphic;
    if (images.contains(suffix))
        return DroppedKind::Image;
    if (media.contains(suffix))
        return DroppedKind::Media;
    return DroppedKind::None;
}

} // namespace

bool EngineController::acceptsFiles(const QList<QUrl> &files, const QString &dock) const
{
    const bool graphics = dock == QLatin1String("graphics");
    for (const QUrl &url : files) {
        const DroppedKind kind = droppedKind(url);
        if (graphics ? kind == DroppedKind::Graphic : (kind == DroppedKind::Image || kind == DroppedKind::Media))
            return true;
    }
    return false;
}

void EngineController::dropFiles(const QList<QUrl> &files, const QString &dock)
{
    const bool graphics = dock == QLatin1String("graphics");
    for (const QUrl &url : files) {
        switch (droppedKind(url)) {
        case DroppedKind::Graphic:
            if (graphics)
                importGraphic(url);
            break;
        case DroppedKind::Image:
            if (!graphics)
                addImage(url);
            break;
        case DroppedKind::Media:
            if (!graphics)
                addMedia(url);
            break;
        case DroppedKind::None:
            break;
        }
    }
}

void EngineController::mediaControl(int source, const QString &action, double value)
{
    const auto live = g_engine ? g_engine->source(SourceId(source)) : nullptr;
    if (const auto slides = std::dynamic_pointer_cast<SlideshowSource>(live)) {
        if (action == QLatin1String("play"))
            slides->play();
        else if (action == QLatin1String("pause"))
            slides->pause();
        else if (action == QLatin1String("restart"))
            slides->restart();
        else if (action == QLatin1String("next"))
            slides->next();
        else if (action == QLatin1String("previous"))
            slides->previous();
        else if (action == QLatin1String("item"))
            slides->select(int(value));
        else
            return;
        logEvent(QStringLiteral("slideshow %1 %2").arg(action, findSource(SourceId(source)) ? findSource(SourceId(source))->name : QString()));
        return;
    }
    const auto media = std::dynamic_pointer_cast<MediaSource>(live);
    if (!media)
        return;
    /* A transition's editor scrubbing: not for the log. */
    if (action == QLatin1String("hold"))
        return media->hold(value);
    if (action == QLatin1String("rest"))
        return media->rest();
    if (action == QLatin1String("play"))
        media->play();
    else if (action == QLatin1String("pause"))
        media->pause();
    else if (action == QLatin1String("restart"))
        media->restart(true);
    else if (action == QLatin1String("seek"))
        media->seek(value, true);
    else if (action == QLatin1String("next"))
        media->next();
    else if (action == QLatin1String("previous"))
        media->previous();
    else if (action == QLatin1String("item"))
        media->select(int(value));
    logEvent(QStringLiteral("media %1 %2").arg(action, findSource(SourceId(source)) ? findSource(SourceId(source))->name : QString()));
}

void EngineController::browserControl(int source, const QString &action)
{
    const auto browser = g_engine ? std::dynamic_pointer_cast<BrowserSource>(g_engine->source(SourceId(source))) : nullptr;
    if (!browser)
        return;
    if (action == QLatin1String("refresh"))
        browser->refresh();
    else if (action == QLatin1String("window"))
        browser->openWindow();
}

QStringList EngineController::whipUrls(int source) const
{
    const SourceRecord *record = findSource(SourceId(source));
    if (!record || record->kind != SourceKind::WhipInput)
        return {};
    QStringList urls;
    for (const std::string &address : local_addresses())
        urls << QStringLiteral("http://%1:%2/whip/%3")
                    .arg(QString::fromStdString(address), QString::fromStdString(setting_or(record->settings, "port", "8190")),
                         QString::fromStdString(setting_or(record->settings, "name", "")));
    return urls;
}

void EngineController::copyText(const QString &text) const
{
    QGuiApplication::clipboard()->setText(text);
}

QVariantMap EngineController::mediaState(int source) const
{
    const auto live = g_engine ? g_engine->source(SourceId(source)) : nullptr;
    if (const auto slides = std::dynamic_pointer_cast<SlideshowSource>(live)) {
        const SlideshowSource::State state = slides->state();
        /* Live: there is no time to seek in. */
        return QVariantMap{{QStringLiteral("paused"), state.paused}, {QStringLiteral("ended"), state.ended},
                           {QStringLiteral("live"), true},           {QStringLiteral("index"), state.index},
                           {QStringLiteral("count"), state.count}};
    }
    const auto media = std::dynamic_pointer_cast<MediaSource>(live);
    if (!media)
        return {};
    const MediaSource::State state = media->state();
    return QVariantMap{{QStringLiteral("position"), state.position}, {QStringLiteral("duration"), state.duration},
                       {QStringLiteral("fps"), state.fps},
                       {QStringLiteral("paused"), state.paused},     {QStringLiteral("ended"), state.ended},
                       {QStringLiteral("live"), state.live},         {QStringLiteral("waiting"), state.waiting},
                       {QStringLiteral("preloaded"), state.preloaded},
                       {QStringLiteral("hasVideo"), state.hasVideo},
                       {QStringLiteral("hasAudio"), state.hasAudio},
                       {QStringLiteral("fileVideo"), state.fileVideo},
                       {QStringLiteral("fileAudio"), state.fileAudio},
                       {QStringLiteral("index"), state.index},
                       {QStringLiteral("count"), state.count}};
}

QVariantList EngineController::mediaSources() const
{
    QVariantList onAir, others;
    const std::set<SourceId> program = g_engine ? programSources() : std::set<SourceId>{};
    /* Visible: on the program, in the preview, or in the scene being edited. */
    std::set<SourceId> visible = sceneSources(editSceneId());
    if (m_studioMode)
        visible.merge(sceneSources(m_preview));
    for (const SourceRecord &record : m_sources) {
        if (record.kind != SourceKind::Media || is_global(record.settings))
            continue;
        /* "Show in Media Controls" off in the source's settings. */
        const auto listed = record.settings.find("mediaControls");
        if (listed != record.settings.end() && listed->second == "0")
            continue;
        const bool live = program.count(record.id) > 0;
        (live ? onAir : others).append(QVariantMap{{QStringLiteral("source"), int(record.id)},
                                                   {QStringLiteral("name"), record.name},
                                                   {QStringLiteral("icon"), kind_icon(record.kind)},
                                                   {QStringLiteral("onAir"), live},
                                                   {QStringLiteral("shown"), live || visible.count(record.id) > 0}});
    }
    return onAir + others;
}

std::vector<flux::broadcaster::timers::MediaSource> EngineController::timedSources() const
{
    std::vector<flux::broadcaster::timers::MediaSource> list;
    if (!g_engine)
        return list;
    const std::set<SourceId> program = programSources();
    const std::set<SourceId> preview = m_studioMode ? sceneSources(m_preview) : std::set<SourceId>{};
    for (const SourceRecord &record : m_sources) {
        const auto timed = record.settings.find("projectorTimer");
        if (record.kind != SourceKind::Media || timed == record.settings.end() || timed->second != "1")
            continue;
        const auto media = std::dynamic_pointer_cast<MediaSource>(g_engine->source(record.id));
        if (!media)
            continue;
        const MediaSource::State state = media->state();
        list.push_back({record.name.toStdString(), program.count(record.id) > 0, preview.count(record.id) > 0,
                        !state.paused && !state.ended && !state.waiting, state.position, state.duration});
    }
    return list;
}

/* ---- filters ---- */


/* Audio filters from plugins, after the built-in ones. */
static QVariantList pluginAudioFilterKinds()
{
    QVariantList list;
    for (const PluginAudioFilterKind &kind : PluginManager::instance().audioFilterKinds()) {
        QVariantList params;
        for (const PluginParam &p : kind.params)
            params.append(param(QString::fromStdString(p.key), QString::fromStdString(p.label), QStringLiteral("number"),
                                p.min, p.max, p.step, p.defaultValue, QString::fromStdString(p.unit)));
        list.append(filter_kind(QString::fromStdString(kind.id),
                                QStringLiteral("%1 (%2)").arg(QString::fromStdString(kind.label), QString::fromStdString(kind.plugin)),
                                params));
    }
    return list;
}

QVariantList EngineController::filterKinds(const QString &type) const
{
    const QString number = QStringLiteral("number"), color = QStringLiteral("color"), file = QStringLiteral("file");
    if (type == QLatin1String("audio"))
        return QVariantList{
            filter_kind(QStringLiteral("gain"), tr("Gain"), {param(QStringLiteral("db"), tr("Gain"), number, -30, 30, 0.1, 0, QStringLiteral("dB"))}),
            filter_kind(QStringLiteral("noise_gate"), tr("Noise gate"),
                 {param(QStringLiteral("close_db"), tr("Close threshold"), number, -96, 0, 0.5, -32, QStringLiteral("dB")),
                  param(QStringLiteral("open_db"), tr("Open threshold"), number, -96, 0, 0.5, -26, QStringLiteral("dB")),
                  param(QStringLiteral("attack_ms"), tr("Attack"), number, 1, 1000, 1, 25, QStringLiteral("ms")),
                  param(QStringLiteral("hold_ms"), tr("Hold"), number, 0, 5000, 10, 200, QStringLiteral("ms")),
                  param(QStringLiteral("release_ms"), tr("Release"), number, 1, 5000, 10, 150, QStringLiteral("ms"))}),
            filter_kind(QStringLiteral("compressor"), tr("Compressor"),
                 {param(QStringLiteral("ratio"), tr("Ratio"), number, 1, 32, 0.5, 10, QStringLiteral(":1")),
                  param(QStringLiteral("threshold_db"), tr("Threshold"), number, -60, 0, 0.5, -18, QStringLiteral("dB")),
                  param(QStringLiteral("attack_ms"), tr("Attack"), number, 1, 500, 1, 6, QStringLiteral("ms")),
                  param(QStringLiteral("release_ms"), tr("Release"), number, 1, 1000, 1, 60, QStringLiteral("ms")),
                  param(QStringLiteral("output_db"), tr("Output gain"), number, -32, 32, 0.5, 0, QStringLiteral("dB"))}),
            filter_kind(QStringLiteral("limiter"), tr("Limiter"),
                 {param(QStringLiteral("threshold_db"), tr("Threshold"), number, -60, 0, 0.5, -6, QStringLiteral("dB")),
                  param(QStringLiteral("release_ms"), tr("Release"), number, 1, 1000, 1, 60, QStringLiteral("ms"))}),
            filter_kind(QStringLiteral("expander"), tr("Expander"),
                 {param(QStringLiteral("ratio"), tr("Ratio"), number, 1, 20, 0.5, 2, QStringLiteral(":1")),
                  param(QStringLiteral("threshold_db"), tr("Threshold"), number, -60, 0, 0.5, -40, QStringLiteral("dB")),
                  param(QStringLiteral("attack_ms"), tr("Attack"), number, 1, 100, 1, 10, QStringLiteral("ms")),
                  param(QStringLiteral("release_ms"), tr("Release"), number, 1, 1000, 1, 50, QStringLiteral("ms")),
                  param(QStringLiteral("output_db"), tr("Output gain"), number, -32, 32, 0.5, 0, QStringLiteral("dB"))}),
            filter_kind(QStringLiteral("eq3"), tr("3-band equaliser"),
                 {param(QStringLiteral("low_db"), tr("Low"), number, -20, 20, 0.1, 0, QStringLiteral("dB")),
                  param(QStringLiteral("mid_db"), tr("Mid"), number, -20, 20, 0.1, 0, QStringLiteral("dB")),
                  param(QStringLiteral("high_db"), tr("High"), number, -20, 20, 0.1, 0, QStringLiteral("dB"))}),
            filter_kind(QStringLiteral("invert"), tr("Invert polarity"), {}),
            filter_kind(QStringLiteral("noise_suppress"), tr("Noise suppression (RNNoise)"),
                 {param(QStringLiteral("mix"), tr("Amount"), number, 0, 1, 0.01, 1)}),
            filter_kind(QStringLiteral("noise_suppress_speex"), tr("Noise suppression (Speex)"),
                 {param(QStringLiteral("suppress_db"), tr("Suppression"), number, -60, 0, 1, -30, QStringLiteral("dB"))}),
        } + pluginAudioFilterKinds();
    return {
        filter_kind(QStringLiteral("color_correction"), tr("Colour correction"),
             {param(QStringLiteral("gamma"), tr("Gamma"), number, -3, 3, 0.01, 0),
              param(QStringLiteral("contrast"), tr("Contrast"), number, -4, 4, 0.01, 0),
              param(QStringLiteral("brightness"), tr("Brightness"), number, -1, 1, 0.01, 0),
              param(QStringLiteral("saturation"), tr("Saturation"), number, -1, 5, 0.01, 0),
              param(QStringLiteral("hue"), tr("Hue shift"), number, -180, 180, 1, 0, QStringLiteral("°")),
              param(QStringLiteral("opacity"), tr("Opacity"), number, 0, 1, 0.01, 1),
              param(QStringLiteral("multiply"), tr("Colour multiply"), color, 0, 0xffffff, 1, 0xffffff)}),
        filter_kind(QStringLiteral("chroma_key"), tr("Chroma key"),
             {param(QStringLiteral("key_color"), tr("Color"), color, 0, 0xffffff, 1, 0x00ff00),
              param(QStringLiteral("threshold"), tr("Key threshold"), number, 0, 100, 1, 13),
              param(QStringLiteral("smoothness"), tr("Smoothness"), number, 0, 100, 1, 0),
              rangeParam(QStringLiteral("black_clip_low"), QStringLiteral("black_clip_high"), tr("Black clip"), 0, 255, 1, 0, 15),
              rangeParam(QStringLiteral("white_clip_low"), QStringLiteral("white_clip_high"), tr("White clip"), 0, 255, 1, 200, 255),
              param(QStringLiteral("spill"), tr("Spill Suppression"), number, 0, 1, 0.01, 0.8),
              param(QStringLiteral("solidify"), tr("Solidify"), number, 0, 1, 0.01, 0.19),
              param(QStringLiteral("edge_color"), tr("Edge Coloring"), number, 0, 5, 0.1, 1.7),
              choiceParam(QStringLiteral("display"), tr("Display"),
                          {tr("Result"), tr("Alpha Channel : White"), tr("Alpha Channel : Black")}, 0)}),
        filter_kind(QStringLiteral("color_key"), tr("Colour key"),
             {param(QStringLiteral("key_color"), tr("Key colour"), color, 0, 0xffffff, 1, 0x00ff00),
              param(QStringLiteral("similarity"), tr("Similarity"), number, 0, 1, 0.01, 0.1),
              param(QStringLiteral("smoothness"), tr("Smoothness"), number, 0, 1, 0.01, 0.05)}),
        filter_kind(QStringLiteral("sharpen"), tr("Sharpen"),
             {param(QStringLiteral("amount"), tr("Sharpness"), number, 0, 1, 0.01, 0.08)}),
        filter_kind(QStringLiteral("blur"), tr("Blur"),
             {param(QStringLiteral("radius"), tr("Radius"), number, 0, 64, 0.5, 4, QStringLiteral("px"))}),
        filter_kind(QStringLiteral("lut"), tr("Apply LUT"),
             {param(QStringLiteral("file"), tr("LUT file (.cube)"), file, 0, 0, 0, 0),
              param(QStringLiteral("amount"), tr("Amount"), number, 0, 1, 0.01, 1)}),
    };
}

const LayerGroup *EngineController::groupByTarget(const QString &target) const
{
    const QStringList parts = target.split(QLatin1Char(':'));
    if (parts.size() != 3)
        return nullptr;
    const qint64 scene = parts[1].toLongLong();
    if (scene < 0 || scene >= qint64(m_scenes.size()))
        return nullptr;
    const int id = parts[2].toInt();
    for (const LayerGroup &group : m_scenes[std::size_t(scene)].groups)
        if (group.id == id)
            return &group;
    return nullptr;
}

QVariantList EngineController::filters(const QString &target) const
{
    const QString type = target.section(QLatin1Char(':'), 0, 0);
    const qint64 id = target.section(QLatin1Char(':'), 1).toLongLong();
    QJsonArray array;
    if (type == QLatin1String("group")) {
        /* group:<scene index>:<group> */
        if (const LayerGroup *group = groupByTarget(target))
            array = video_filters_to_json(group->filters);
    } else if (type == QLatin1String("scene")) {
        if (id >= 0 && id < qint64(m_scenes.size()))
            array = video_filters_to_json(m_scenes[std::size_t(id)].filters);
    } else if (const SourceRecord *record = findSource(SourceId(id))) {
        array = type == QLatin1String("audio") ? audio_filters_to_json(record->audioFilters)
                                               : video_filters_to_json(record->filters);
    }
    return array.toVariantList();
}

void EngineController::setFilters(const QString &target, const QVariantList &list, bool live)
{
    const QString type = target.section(QLatin1Char(':'), 0, 0);
    const qint64 id = target.section(QLatin1Char(':'), 1).toLongLong();
    const QJsonArray array = QJsonArray::fromVariantList(list);
    if (type == QLatin1String("group")) {
        LayerGroup *group = const_cast<LayerGroup *>(groupByTarget(target));
        if (!group)
            return;
        group->filters = video_filters_from_json(array);
        live ? pushState() : commit(false);
    } else if (type == QLatin1String("scene")) {
        if (id < 0 || id >= qint64(m_scenes.size()))
            return;
        m_scenes[std::size_t(id)].filters = video_filters_from_json(array);
        live ? pushState() : commit(false);
    } else {
        SourceRecord *record = findSourceRecord(SourceId(id));
        if (!record)
            return;
        if (type == QLatin1String("audio")) {
            record->audioFilters = audio_filters_from_json(array);
            /* The mixer takes the filters from the channels. */
            emit audioSourcesChanged();
            if (!live)
                touched();
        } else {
            record->filters = video_filters_from_json(array);
            live ? pushState() : commit(false);
        }
    }
    if (!live)
        emit filtersChanged(target);
}

QVariantMap EngineController::sceneInfo(int index) const
{
    if (index < 0 || index >= int(m_scenes.size()))
        return {};
    const Scene &scene = m_scenes[std::size_t(index)];
    return QVariantMap{{QStringLiteral("id"), QString::number(scene.id)},
                       {QStringLiteral("name"), QString::fromStdString(scene.name)},
                       {QStringLiteral("filterCount"), int(scene.filters.size())}};
}

/* ---- audio ---- */

std::vector<EngineController::AudioSourceInfo> EngineController::audioSources() const
{
    std::vector<AudioSourceInfo> list;
    if (!g_engine)
        return list;
    std::set<SourceId> program, preview;
    /* Scene sources bring what their scenes hold. */
    const auto collect = [this](SceneId id, std::set<SourceId> &into) { into.merge(sceneSources(id)); };
    collect(m_program, program);
    program.merge(keyedSources());
    if (m_studioMode)
        collect(m_preview, preview);
    for (const SourceRecord &record : m_sources) {
        if (is_stopped(record.settings))
            continue;
        const std::shared_ptr<Source> source = g_engine->source(record.id);
        if (!source)
            continue;
        std::shared_ptr<flux::broadcaster::media::AudioInput> input = source->audio();
        if (!input)
            continue;
        AudioSourceInfo info;
        info.id = record.id;
        info.name = record.name;
        info.kind = QString::fromLatin1(source_kind_id(record.kind));
        info.icon = kind_icon(record.kind);
        info.device = QString::fromStdString(setting_or(record.settings, "device", ""));
        info.global = is_global(record.settings);
        info.inProgram = info.global || program.count(record.id) > 0;
        info.inPreview = preview.count(record.id) > 0;
        info.input = std::move(input);
        info.presence = info.global ? nullptr : source->presence();
        info.volumeDb = QString::fromStdString(setting_or(record.settings, "volumeDb", "0")).toDouble();
        info.muted = setting_or(record.settings, "muted", "0") == "1";
        info.monitor = QString::fromStdString(setting_or(record.settings, "monitor", "off"));
        info.monitorOn = QString::fromStdString(setting_or(record.settings, "monitorOn", ""));
        info.offsetMs = QString::fromStdString(setting_or(record.settings, "audioOffsetMs", "0")).toDouble();
        bool tracksOk = false;
        const uint tracks = QString::fromStdString(setting_or(record.settings, "tracks", "")).toUInt(&tracksOk);
        info.tracks = tracksOk ? (tracks & flux::broadcaster::media::kAllAudioTracks) : flux::broadcaster::media::kAllAudioTracks;
        info.mono = setting_or(record.settings, "mono", "0") == "1";
        info.pan = std::clamp(QString::fromStdString(setting_or(record.settings, "pan", "0")).toDouble(), -100.0, 100.0);
        info.filters = record.audioFilters;
        list.push_back(std::move(info));
    }
    addStingerAudio(list);
    return list;
}

static bool history_ignores(const std::string &key);

void EngineController::setSourceAudio(SourceId id, const QString &key, const QString &value)
{
    SourceRecord *record = findSourceRecord(id);
    if (!record)
        return;
    record->settings[key.toStdString()] = value.toStdString();
    /* Sound settings are no undo step (history_ignores): only saved. Taking
     * one would write out the whole collection on every move of a fader. */
    if (history_ignores(key.toStdString()))
        m_saveTimer.start();
    else
        touched();
}

QVariantList EngineController::globalAudio() const
{
    QVariantList list;
    for (const SourceRecord &record : m_sources)
        if (is_global(record.settings))
            list.append(QVariantMap{{QStringLiteral("source"), int(record.id)},
                                    {QStringLiteral("name"), record.name},
                                    {QStringLiteral("kind"), QString::fromLatin1(source_kind_id(record.kind))},
                                    {QStringLiteral("icon"), kind_icon(record.kind)},
                                    {QStringLiteral("device"), QString::fromStdString(setting_or(record.settings, "device", ""))},
                                    {QStringLiteral("status"), statusOf(record.id)}});
    return list;
}

void EngineController::addGlobalAudio(const QString &kind, const QString &device, const QString &name)
{
    SourceKind sourceKind;
    if (!source_kind_from_id(kind.toStdString(), sourceKind) || !is_audio_only(sourceKind))
        return;
    SourceSettings settings{{"device", device.toStdString()}, {"global", "1"}};
    QString label = name;
    if (label.isEmpty())
        label = sourceKind == SourceKind::AudioOutput ? tr("Desktop audio") : tr("Mic/Aux");
    createSource(sourceKind, settings, label);
    commit(false);
}

void EngineController::removeGlobalAudio(int source)
{
    const SourceRecord *record = findSource(SourceId(source));
    if (!record || !is_global(record->settings))
        return;
    /* Out of any scene too, then gone. */
    for (Scene &scene : m_scenes) {
        std::erase_if(scene.layers, [source](const Layer &layer) { return layer.source == SourceId(source); });
        for (auto &[canvas, layers] : scene.canvasLayers)
            std::erase_if(layers, [source](const Layer &layer) { return layer.source == SourceId(source); });
    }
    std::erase_if(m_sources, [source](const SourceRecord &r) { return r.id == SourceId(source); });
    if (g_engine)
        g_engine->destroySource(SourceId(source));
    commit();
}

void EngineController::adoptGlobalAudio(const QString &kind, const QString &device, const QString &name,
                                        double volumeDb, bool muted, const QString &monitor)
{
    /* Profile channel kinds: desktop, input, tone. */
    SourceKind sourceKind = kind == QLatin1String("desktop") ? SourceKind::AudioOutput : SourceKind::AudioInput;
    const std::string dev = kind == QLatin1String("tone") ? std::string("tone") : device.toStdString();
    for (const SourceRecord &record : m_sources)
        if (record.kind == sourceKind && is_global(record.settings) && setting_or(record.settings, "device", "") == dev)
            return;
    SourceSettings settings{{"device", dev},
                            {"global", "1"},
                            {"volumeDb", QString::number(volumeDb).toStdString()},
                            {"muted", muted ? "1" : "0"},
                            {"monitor", monitor.toStdString()}};
    createSource(sourceKind, settings, name);
    commit(false);
}

/* ---- layers ---- */

void EngineController::selectLayer(int index)
{
    /* Choosing one layer lets go of the others, also when it was one of them
     * (after a group was made or undone, both stayed chosen). */
    if (m_selectedLayer == index && selectedIndices().size() <= 1)
        return;
    setSelection(index < 0 ? std::vector<int>{} : std::vector<int>{index}, index);
}

/* ---- plugins ---- */

QVariantList EngineController::plugins() const
{
    QVariantList list;
    for (const PluginInfo &p : PluginManager::instance().plugins()) {
        QStringList offers;
        for (const std::string &offer : p.offers)
            offers << QString::fromStdString(offer);
        list.append(QVariantMap{{QStringLiteral("name"), QString::fromStdString(p.name)},
                                {QStringLiteral("path"), QDir::toNativeSeparators(QString::fromStdString(p.path))},
                                {QStringLiteral("loaded"), p.loaded},
                                {QStringLiteral("error"), flux::broadcaster::ui::engineText(QString::fromStdString(p.error))},
                                {QStringLiteral("offers"), offers.join(QStringLiteral(", "))}});
    }
    return list;
}

QVariantList EngineController::pluginDocks() const
{
    const auto pages = PluginManager::instance().settingsPages();
    QVariantList list;
    for (const PluginDock &d : PluginManager::instance().docks()) {
        QString settings;
        for (const PluginPage &p : pages)
            if (p.plugin == d.plugin && settings.isEmpty())
                settings = QString::fromStdString("plugin:" + p.plugin + "/" + p.id);
        list.append(QVariantMap{
            {QStringLiteral("plugin"), QString::fromStdString(d.plugin)},
            {QStringLiteral("id"), QString::fromStdString(d.id)},
            {QStringLiteral("title"), QString::fromStdString(d.title)},
            {QStringLiteral("icon"), QString::fromStdString(d.icon.empty() ? "plugin" : d.icon)},
            {QStringLiteral("url"), QString::fromStdString(d.qmlUrl)},
            {QStringLiteral("key"), QString::fromStdString("plugin:" + d.plugin + "/" + d.id)},
            {QStringLiteral("settingsKey"), settings}});
    }
    return list;
}

void EngineController::setPluginDockBadge(const QString &key, int badge, int alternate)
{
    const QVariantList value{badge, alternate};
    const bool none = badge == 0 && alternate == 0;
    if (none ? !m_pluginDockBadges.contains(key) : m_pluginDockBadges.value(key).toList() == value)
        return;
    if (none)
        m_pluginDockBadges.remove(key);
    else
        m_pluginDockBadges.insert(key, value);
    emit pluginDockBadgesChanged();
}

QObject *EngineController::pluginDockBackend(const QString &plugin, const QString &id) const
{
    auto *object = static_cast<QObject *>(
        PluginManager::instance().dockBackend(plugin.toStdString(), id.toStdString()));
    /* The plugin's: the script engine must not collect it. */
    if (object)
        QQmlEngine::setObjectOwnership(object, QQmlEngine::CppOwnership);
    return object;
}

QVariantList EngineController::pluginSettingsPages() const
{
    QVariantList list;
    for (const PluginPage &p : PluginManager::instance().settingsPages())
        list.append(QVariantMap{{QStringLiteral("plugin"), QString::fromStdString(p.plugin)},
                                {QStringLiteral("id"), QString::fromStdString(p.id)},
                                {QStringLiteral("title"), QString::fromStdString(p.title)}});
    return list;
}

QVariantList EngineController::pluginSettings(const QString &plugin, const QString &id) const
{
    static const char *const types[] = {"heading", "note", "text", "password", "choice", "toggle", "button"};
    QVariantList list;
    for (const PluginSettingsField &f :
         PluginManager::instance().describeSettings(plugin.toStdString(), id.toStdString())) {
        if (f.type >= std::size(types))
            continue;
        QVariantList choices;
        for (const auto &[value, label] : f.choices)
            choices.append(QVariantMap{{QStringLiteral("value"), QString::fromStdString(value)},
                                       {QStringLiteral("label"), QString::fromStdString(label)}});
        list.append(QVariantMap{{QStringLiteral("type"), QString::fromLatin1(types[f.type])},
                                {QStringLiteral("key"), QString::fromStdString(f.key)},
                                {QStringLiteral("label"), QString::fromStdString(f.label)},
                                {QStringLiteral("value"), QString::fromStdString(f.value)},
                                {QStringLiteral("placeholder"), QString::fromStdString(f.placeholder)},
                                {QStringLiteral("choices"), choices},
                                {QStringLiteral("enabled"), f.enabled}});
    }
    return list;
}

void EngineController::setPluginSetting(const QString &plugin, const QString &id, const QString &key,
                                        const QString &value)
{
    PluginManager::instance().changeSetting(plugin.toStdString(), id.toStdString(), key.toStdString(),
                                            value.toStdString());
}

QString EngineController::pluginLog() const
{
    QStringList lines;
    for (const std::string &line : PluginManager::instance().recentLog())
        lines << QString::fromStdString(line);
    return lines.join(QLatin1Char('\n'));
}

void EngineController::openPluginsFolder() const
{
    const QString folder = Workspace::instance()->dataRoot() + QStringLiteral("/plugins");
    QDir().mkpath(folder);
    QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
}

/* ---- remote API ---- */

QVariantList EngineController::sceneLayers(int sceneIndex) const
{
    QVariantList list;
    if (sceneIndex < 0 || sceneIndex >= int(m_scenes.size()))
        return list;
    for (const Layer &layer : m_scenes[std::size_t(sceneIndex)].layers) {
        const SourceRecord *source = findSource(layer.source);
        list.append(QVariantMap{
            {QStringLiteral("id"), qint64(layer.id)},
            {QStringLiteral("source"), int(layer.source)},
            {QStringLiteral("name"), source ? source->name : QString()},
            {QStringLiteral("kind"), source ? QString::fromLatin1(source_kind_id(source->kind)) : QString()},
            {QStringLiteral("visible"), layer.visible},
            {QStringLiteral("locked"), layer.locked},
        });
    }
    return list;
}

bool EngineController::setSceneLayer(int sceneIndex, qint64 layerId, const QString &key, bool value)
{
    if (sceneIndex < 0 || sceneIndex >= int(m_scenes.size()))
        return false;
    for (Layer &layer : m_scenes[std::size_t(sceneIndex)].layers) {
        if (qint64(layer.id) != layerId)
            continue;
        if (key == QLatin1String("visible"))
            layer.eye = value;
        else if (key == QLatin1String("locked"))
            layer.locked = value;
        else
            return false;
        applyVisibility(m_scenes[std::size_t(sceneIndex)]);
        emit selectionChanged();
        commit();
        return true;
    }
    return false;
}

int EngineController::sceneItemState(int scene, int source) const
{
    const Scene *found = findScene(SceneId(scene));
    int state = -1;
    if (found)
        for (const Layer &layer : found->layers)
            if (layer.source == SourceId(source))
                state = std::max(state, layer.eye ? 1 : 0);
    return state;
}

QVariantList EngineController::sourceList() const
{
    QVariantList list;
    for (const SourceRecord &record : m_sources)
        list.append(QVariantMap{{QStringLiteral("source"), int(record.id)},
                                {QStringLiteral("name"), record.name},
                                {QStringLiteral("kind"), QString::fromLatin1(source_kind_id(record.kind))}});
    return list;
}

bool EngineController::sourceShown(int source, bool preview) const
{
    const std::set<SourceId> in = preview ? sceneSources(m_preview) : programSources();
    return in.count(SourceId(source)) > 0;
}

void EngineController::programScene(int scene, int chosen, int ms)
{
    const SceneId id = SceneId(scene);
    if (!findScene(id) || id == m_program)
        return;
    if (!chosen && ms <= 0) {
        activateSceneById(scene);
        /* Studio mode: the scene is in the preview; take it to the program. */
        if (m_studioMode)
            transition();
        return;
    }
    /* Its own length for the usual transition: the scene's override, or the
     * one in use. */
    if (!chosen) {
        const auto own = m_sceneTransitions.find(id);
        chosen = own != m_sceneTransitions.end() ? own->first : m_currentTransition;
    }
    const int length = ms > 0 ? ms : -1;
    if (m_studioMode) {
        activateScene(indexOf(id));
        transitionWith(chosen, length);
        return;
    }
    if (deferForUncue(id, [this, scene, chosen, ms] { programScene(scene, chosen, ms); }))
        return;
    m_selectedLayer = -1;
    transitionTo(id, true, chosen, length);
    emit selectionChanged();
    commit();
}

void EngineController::setProgramScene(int index)
{
    if (index < 0 || index >= int(m_scenes.size()))
        return;
    const SceneId id = m_scenes[std::size_t(index)].id;
    if (id == m_program || deferForUncue(id, [this, index] { setProgramScene(index); }))
        return;
    transitionTo(id, true);
    m_selectedLayer = -1;
    emit selectionChanged();
    commit();
}

bool EngineController::setPreviewScene(int index)
{
    if (!m_studioMode || index < 0 || index >= int(m_scenes.size()))
        return false;
    activateScene(index);
    return true;
}

int EngineController::createScene(const QString &name)
{
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty())
        return -1;
    for (const Scene &scene : m_scenes)
        if (QString::fromStdString(scene.name) == trimmed)
            return -1;
    Scene scene;
    scene.id = m_nextSceneId++;
    scene.name = trimmed.toStdString();
    m_scenes.push_back(scene);
    commit(false);
    return int(m_scenes.size()) - 1;
}

QVariantList EngineController::allSources() const
{
    QVariantList list;
    for (const SourceRecord &record : m_sources) {
        const bool audio = is_audio_only(record.kind) || record.kind == SourceKind::Media ||
                           record.kind == SourceKind::Ndi || record.kind == SourceKind::WhipInput ||
                           record.kind == SourceKind::Browser;
        list.append(QVariantMap{
            {QStringLiteral("source"), int(record.id)},
            {QStringLiteral("name"), record.name},
            {QStringLiteral("kind"), QString::fromLatin1(source_kind_id(record.kind))},
            {QStringLiteral("kindLabel"), kind_label(record.kind)},
            {QStringLiteral("audio"), audio},
        });
    }
    return list;
}

void EngineController::setLayerVisible(int index, bool visible)
{
    std::vector<Layer> *layers = editLayers();
    Scene *scene = findScene(editSceneId());
    if (!layers || !scene || index < 0 || index >= int(layers->size()))
        return;
    (*layers)[std::size_t(index)].eye = visible;
    applyVisibility(*scene);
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
    if (!layer || isLocked(*layer) || !g_engine)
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
    else if (key == QLatin1String("scaling")) t.scaling = v >= 0.5f ? LayerScaling::Fsr : LayerScaling::Bilinear;
    else if (key == QLatin1String("sharpness")) t.fsrSharpness = std::clamp(v / 100.0f, 0.0f, 1.0f);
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
    if (!layer || isLocked(*layer))
        return;
    layer->transform.fit = true;
    layer->transform.rotation = 0;
    emit selectionChanged();
    commit(false);
}

/* ---- engine ---- */

void EngineController::applyUnloadHidden()
{
    if (!g_engine)
        return;
    const bool on = AppSettings::instance()->value(QStringLiteral("unloadHiddenSources")).toBool();
    const double now = g_engine->clock();
    /* What a visible layer shows, and what a layer still hiding shows (with
     * the time its hide transition has left). */
    std::set<SourceId> shown;
    double hidingLeft = 0;
    std::set<SourceId> hiding;
    const auto look = [&](const std::vector<Layer> &layers) {
        for (const Layer &layer : layers) {
            if (layer.visible) {
                shown.insert(layer.source);
            } else if (layer.drawn(now)) {
                hiding.insert(layer.source);
                hidingLeft = std::max(hidingLeft, (1.0 - layer.itemProgress(now)) * layer.hide.ms);
            }
        }
    };
    for (const Scene &scene : m_scenes) {
        look(scene.layers);
        for (const auto &[canvas, layers] : scene.canvasLayers)
            look(layers);
    }
    std::set<SourceId> kept;
    for (const KeyRecord &record : m_keys)
        kept.insert(record.key.source);
    for (const TransitionRecord &transition : m_transitions)
        kept.insert(transition.media);

    bool changed = false;
    for (const SourceRecord &record : m_sources) {
        const SourceId id = record.id;
        const SourceKind kind = record.kind;
        const bool exempt = kind == SourceKind::Title || kind == SourceKind::Scene ||
                            kind == SourceKind::AudioInput || kind == SourceKind::AudioOutput ||
                            kind == SourceKind::AudioApplication || record.settings.count("global") ||
                            is_stopped(record.settings) || kept.count(id) || !sourceUsed(id);
        const bool unload = on && !exempt && !shown.count(id) && !hiding.count(id);
        const bool loaded = g_engine->source(id) != nullptr;
        if (unload && loaded) {
            g_engine->destroySource(id);
            m_unloaded.insert(id);
            changed = true;
        } else if (!unload && m_unloaded.count(id)) {
            m_unloaded.erase(id);
            if (!loaded && !is_stopped(record.settings)) {
                std::string error;
                if (!g_engine->createSource(kind, record.settings, error, id))
                    setError(tr("%1 could not be opened: %2").arg(record.name, QString::fromStdString(error)));
            }
            changed = true;
        }
    }
    /* Sources removed meanwhile. */
    std::erase_if(m_unloaded, [this](SourceId id) { return !findSource(id); });
    /* Closed once the layers hiding it have finished their transition. */
    if (on && !hiding.empty())
        m_unloadTimer.start(int(hidingLeft) + 100);
    if (changed) {
        QTimer::singleShot(0, this, [this] {
            emit layersChanged();
            emit selectionChanged();
            emit audioSourcesChanged();
        });
    }
}

void EngineController::pushState()
{
    applyUnloadHidden();
    if (g_engine) {
        auto state = std::make_shared<RenderState>();
        state->canvas = m_canvas;
        state->canvases = m_canvases;
        state->viewCanvas = m_viewCanvas;
        state->scenes = m_scenes;
        state->keys = renderKeys();
        for (const SourceRecord &record : m_sources)
            if (has_enabled(record.filters))
                state->sourceFilters[record.id] = record.filters;
        state->program = m_program;
        state->preview = m_preview;
        state->previewEnabled = m_studioMode;
        state->transitionActive = m_transitionActive;
        state->transition = m_transition;
        state->previewAfter = m_previewAfter;
        state->stingers = stingerSources();
        state->blackFrom = m_blackFrom;
        state->blackTo = m_blackTo;
        state->blackStart = m_blackStart;
        state->blackSeconds = m_blackSeconds;
        g_engine->setState(std::move(state));
    }
}

/* What an undo leaves as it is: the sound settings, whether a device runs,
 * and the notes the interface keeps. */
static bool history_ignores(const std::string &key)
{
    static const std::set<std::string> ignored{"volumeDb", "muted", "pan", "mono", "monitor", "monitorOn",
                                               "audioOffsetMs", "tracks", "stopped", "projectorTimer",
                                               "mediaControls"};
    return ignored.count(key) > 0;
}

void EngineController::touched()
{
    captureUndo();
    m_saveTimer.start();
}

void EngineController::resetHistory()
{
    m_history.clear();
    m_redoHistory.clear();
    m_historyReady = false;
    emit historyChanged();
}

/* Called after every change: when the scenes or sources differ from the
 * last time, that time is kept as a step to go back to. Changes that follow
 * each other closely (dragging a source) are one step. */
void EngineController::captureUndo()
{
    if (m_restoring || m_scenes.empty())
        return;
    const QByteArray key = QJsonDocument(contentJson(true)).toJson(QJsonDocument::Compact);
    if (m_historyReady && key == m_historyNow.key)
        return;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (m_historyReady) {
        if (m_history.empty() || now - m_lastChange > 600) {
            m_history.push_back(std::move(m_historyNow));
            if (m_history.size() > 100)
                m_history.erase(m_history.begin());
        }
        m_redoHistory.clear();
        m_lastChange = now;
    }
    m_historyNow = HistoryState{m_scenes, m_sources, key};
    m_historyReady = true;
    emit historyChanged();
}

void EngineController::undo()
{
    if (m_history.empty())
        return;
    captureUndo();
    HistoryState target = std::move(m_history.back());
    m_history.pop_back();
    m_redoHistory.push_back(m_historyNow);
    restoreHistory(target);
}

void EngineController::redo()
{
    if (m_redoHistory.empty())
        return;
    captureUndo();
    HistoryState target = std::move(m_redoHistory.back());
    m_redoHistory.pop_back();
    m_history.push_back(m_historyNow);
    restoreHistory(target);
}

/* Puts the scenes and sources back as they were. The sources that came back
 * are opened again, those that went are closed, and those whose settings
 * differ are opened with the old ones; the rest play on. */
void EngineController::restoreHistory(const HistoryState &state)
{
    m_restoring = true;
    const std::vector<SourceRecord> before = m_sources;
    std::vector<SourceRecord> target = state.sources;
    for (SourceRecord &record : target) {
        const auto now = std::find_if(before.begin(), before.end(), [&](const SourceRecord &r) { return r.id == record.id; });
        if (now == before.end())
            continue;
        /* The sound settings and a stop stay as they are now. */
        for (auto it = record.settings.begin(); it != record.settings.end();)
            it = history_ignores(it->first) ? record.settings.erase(it) : std::next(it);
        for (const auto &[key, value] : now->settings)
            if (history_ignores(key))
                record.settings[key] = value;
    }
    for (const SourceRecord &record : before)
        if (g_engine && std::none_of(target.begin(), target.end(), [&](const SourceRecord &r) { return r.id == record.id; }))
            g_engine->destroySource(record.id);
    m_sources = std::move(target);
    m_scenes = state.scenes;
    if (!findScene(m_program) && !m_scenes.empty())
        m_program = m_scenes.front().id;
    if (!findScene(m_preview) && !m_scenes.empty())
        m_preview = m_scenes.size() > 1 ? m_scenes[1].id : m_program;
    for (const SourceRecord &record : m_sources) {
        if (!g_engine)
            break;
        const bool running = !is_stopped(record.settings);
        const bool exists = g_engine->source(record.id) != nullptr;
        const auto was = std::find_if(before.begin(), before.end(), [&](const SourceRecord &r) { return r.id == record.id; });
        bool differs = false;
        if (was != before.end()) {
            const auto relevant = [](const SourceSettings &settings) {
                SourceSettings kept;
                for (const auto &[key, value] : settings)
                    if (!history_ignores(key) && key != "syncOffsetMs")
                        kept[key] = value;
                return kept;
            };
            differs = was->kind != record.kind || relevant(was->settings) != relevant(record.settings);
        }
        if (!running) {
            if (exists)
                g_engine->destroySource(record.id);
        } else if (!exists) {
            std::string error;
            g_engine->createSource(record.kind, record.settings, error, record.id);
            if (record.kind == SourceKind::Title)
                applyTitleOptions(record.id);
        } else if (differs) {
            reopenSource(record.id, 0);
        }
    }
    m_selectedLayer = -1;
    m_selection.clear();
    m_historyNow = HistoryState{m_scenes, m_sources, QJsonDocument(contentJson(true)).toJson(QJsonDocument::Compact)};
    m_lastChange = 0;
    commit();
    m_restoring = false;
    emit selectionChanged();
    emit historyChanged();
}

void EngineController::commit(bool layersToo)
{
    /* touched() takes the undo step, once everything below has changed. */
    pushState();
    if (g_engine)
        syncTitleSources();
    emit scenesChanged();
    emit keysChanged();
    if (layersToo)
        emit layersChanged();
    emit audioSourcesChanged();
    touched();
}

void EngineController::adoptWindow(QQuickWindow *window)
{
    if (!window || !g_engine || QQuickWindow::graphicsApi() != QSGRendererInterface::Direct3D12)
        return;
    window->setGraphicsDevice(QQuickGraphicsDevice::fromDeviceAndContext(g_engine->context().device(),
                                                                         g_engine->context().interfaceQueue()));
}

void EngineController::setProjector(int id, const QString &kind, int sceneId, int canvas, int width, int height,
                                    int fps)
{
    if (!g_engine || id <= 0)
        return;
    ProjectorSpec spec;
    spec.kind = kind == QLatin1String("scene")     ? ProjectorSpec::Kind::Scene
                : kind == QLatin1String("preview") ? ProjectorSpec::Kind::Preview
                                                   : ProjectorSpec::Kind::Program;
    spec.scene = SceneId(sceneId);
    spec.canvas = CanvasId(canvas);
    spec.width = std::uint32_t(std::clamp(width, 0, 7680));
    spec.height = std::uint32_t(std::clamp(height, 0, 4320));
    spec.fps = fps;
    g_engine->setProjector(id, spec);
}

void EngineController::removeProjector(int id)
{
    if (g_engine)
        g_engine->removeProjector(id);
}

double EngineController::canvasAspectOf(int canvas) const
{
    for (const CanvasInfo &info : m_canvases)
        if (int(info.id) == canvas && info.height)
            return double(info.width) / double(info.height);
    const Canvas main = g_engine ? g_engine->canvas() : Canvas{};
    return main.height ? double(main.width) / double(main.height) : 16.0 / 9.0;
}

/* A Flux Motion title's rows as the graphics list has them: rows, columns,
 * cells (padded to the columns: the protocol drops trailing empty values),
 * column kinds and meta. */
static QVariantMap motion_rows_fields(const MotionTitle &title)
{
    QStringList rows;
    for (const std::string &row : title.rows)
        rows << QString::fromStdString(row);
    QStringList columns;
    for (const std::string &column : title.columns)
        columns << QString::fromStdString(column);
    QVariantList cells;
    for (const auto &row : title.cells) {
        QStringList values;
        for (const std::string &value : row)
            values << QString::fromStdString(value);
        while (values.size() < qsizetype(title.columns.size()))
            values << QString();
        cells.append(values);
    }
    return {{QStringLiteral("rows"), rows},
            {QStringLiteral("columns"), columns},
            {QStringLiteral("cells"), cells},
            {QStringLiteral("kinds"), QString::fromStdString(title.kinds)},
            {QStringLiteral("meta"),
             QJsonDocument::fromJson(QByteArray::fromBase64(QByteArray::fromStdString(title.meta))).object().toVariantMap()}};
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
        statuses << statusOf(layer.source) + QLatin1Char('|') + healthOf(layer.source);
    if (statuses != m_lastStatuses) {
        m_lastStatuses = statuses;
        emit layersChanged();
        emit selectionChanged();
    }
    /* Rows changed on air (data sources, variables): those titles' rows,
     * in place, without listing everything again. */
    if (const auto updates = g_engine->motionRowUpdates(); !updates.empty()) {
        for (const MotionTitle &title : updates)
            for (QVariant &entry : m_motionTitles) {
                QVariantMap map = entry.toMap();
                if (map.value(QStringLiteral("id")).toString() != QString::fromStdString(title.id))
                    continue;
                QVariantMap fields = motion_rows_fields(title);
                if (title.meta.empty())
                    fields.remove(QStringLiteral("meta"));
                map.insert(fields);
                entry = map;
            }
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
    /* Scene sources bring what their scenes hold. */
    std::set<SourceId> inProgram = sceneSources(m_program);
    inProgram.merge(keyedSources());
    /* In the preview scene: with the program, what the Graphics dock's
     * visible-titles filter calls shown. */
    std::set<SourceId> inPreview;
    if (m_studioMode)
        inPreview = sceneSources(m_preview);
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
            {QStringLiteral("status"), flux::broadcaster::ui::engineText(QString::fromStdString(g_engine->sourceStatus(record.id)))},
            {QStringLiteral("active"), cue.active},
            {QStringLiteral("ending"), cue.ending},
            {QStringLiteral("pending"), cue.pending},
            {QStringLiteral("remaining"), cue.remaining},
            {QStringLiteral("changes"), cue.changes},
            {QStringLiteral("inProgram"), inProgram.count(record.id) > 0},
            {QStringLiteral("shown"), inProgram.count(record.id) > 0 || inPreview.count(record.id) > 0},
            {QStringLiteral("rows"), rows},
            {QStringLiteral("columns"), info.value(QStringLiteral("columns"))},
            {QStringLiteral("cells"), info.value(QStringLiteral("cells"))},
            {QStringLiteral("thumbnail"), info.value(QStringLiteral("thumbnail"))},
            {QStringLiteral("row"), m_cuedRows.value(int(record.id), -1)},
        });
    }
    /* Every title of the store, with the cue state of its sources: the one
     * in the program first, else any on air. */
    QVariantList graphics;
    for (const QVariant &entry : std::as_const(m_motionTitles)) {
        const QVariantMap title = entry.toMap();
        const QString id = title.value(QStringLiteral("id")).toString();
        QVariantList sources;
        QVariantMap state;
        bool inProgram = false;
        bool shown = false;
        for (const QVariant &cueEntry : std::as_const(cues)) {
            const QVariantMap cue = cueEntry.toMap();
            const SourceRecord *record = findSource(SourceId(cue.value(QStringLiteral("source")).toInt()));
            if (!record)
                continue;
            const auto titleId = record->settings.find("title");
            if (titleId == record->settings.end() || QString::fromStdString(titleId->second) != id)
                continue;
            sources.append(int(record->id));
            const bool program = cue.value(QStringLiteral("inProgram")).toBool();
            const bool onAir = cue.value(QStringLiteral("active")).toBool() || cue.value(QStringLiteral("pending")).toBool();
            if (state.isEmpty() || (program && !inProgram) || (onAir && !state.value(QStringLiteral("active")).toBool()))
                state = cue;
            inProgram = inProgram || program;
            shown = shown || cue.value(QStringLiteral("shown")).toBool();
        }
        QVariantMap graphic{
            {QStringLiteral("id"), id},
            {QStringLiteral("name"), title.value(QStringLiteral("label"))},
            {QStringLiteral("width"), title.value(QStringLiteral("width"))},
            {QStringLiteral("height"), title.value(QStringLiteral("height"))},
            {QStringLiteral("thumbnail"), title.value(QStringLiteral("thumbnail"))},
            {QStringLiteral("rows"), title.value(QStringLiteral("rows"))},
            {QStringLiteral("columns"), title.value(QStringLiteral("columns"))},
            {QStringLiteral("cells"), title.value(QStringLiteral("cells"))},
            {QStringLiteral("kinds"), title.value(QStringLiteral("kinds"))},
            {QStringLiteral("meta"), title.value(QStringLiteral("meta"))},
            {QStringLiteral("sources"), sources},
            {QStringLiteral("inCollection"), !sources.isEmpty()},
            {QStringLiteral("inProgram"), inProgram},
            {QStringLiteral("shown"), shown},
            {QStringLiteral("source"), state.isEmpty() ? -1 : state.value(QStringLiteral("source")).toInt()},
            {QStringLiteral("status"), state.value(QStringLiteral("status"))},
            {QStringLiteral("active"), state.value(QStringLiteral("active")).toBool()},
            {QStringLiteral("ending"), state.value(QStringLiteral("ending")).toBool()},
            {QStringLiteral("pending"), state.value(QStringLiteral("pending")).toBool()},
            {QStringLiteral("remaining"), state.value(QStringLiteral("remaining")).toDouble()},
            {QStringLiteral("changes"), state.value(QStringLiteral("changes")).toBool()},
            {QStringLiteral("row"), state.isEmpty() ? -1 : state.value(QStringLiteral("row")).toInt()},
        };
        graphics.append(graphic);
    }
    const bool changed = cues != m_titleCues || graphics != m_graphics;
    m_titleCues = cues;
    m_graphics = graphics;
    if (changed)
        emit titleCuesChanged();
    updateTitleSetups();
}

void EngineController::refreshMotionTitles()
{
    if (!g_engine)
        return;
    /* The store changed while it was listed: list it again after. */
    if (m_motionState == QLatin1String("loading")) {
        m_motionRefreshAgain = true;
        return;
    }
    m_motionState = QStringLiteral("loading");
    emit motionTitlesChanged();
    /* The server may take seconds to start: ask on a thread. */
    QPointer<EngineController> self(this);
    std::thread([self, listing = m_motionListing] {
        std::string error;
        const auto titles = g_engine->motionTitles(&error);
        QVariantList list;
        for (const MotionTitle &title : titles)
        {
            QVariantMap entry{{QStringLiteral("id"), QString::fromStdString(title.id)},
                              {QStringLiteral("label"), QString::fromStdString(title.name)},
                              {QStringLiteral("width"), int(title.width)},
                              {QStringLiteral("height"), int(title.height)},
                              {QStringLiteral("thumbnail"),
                               title.thumbnail.empty()
                                   ? QString()
                                   : QStringLiteral("data:image/png;base64,") + QString::fromStdString(title.thumbnail)}};
            entry.insert(motion_rows_fields(title));
            list.append(entry);
        }
        const QString state = titles.empty() && !error.empty() ? QString::fromStdString(error) : QString();
        QMetaObject::invokeMethod(qApp, [self, list, state, listing] {
            /* Another scene collection since it was asked. */
            if (!self || listing != self->m_motionListing)
                return;
            self->m_motionTitles = list;
            self->m_motionState = state;
            emit self->motionTitlesChanged();
            self->updateTitleCues();
            if (std::exchange(self->m_motionRefreshAgain, false))
                self->refreshMotionTitles();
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

void EngineController::cueTitleRow(int source, int row, bool reload)
{
    if (!g_engine || row < 0 || !g_engine->cueTitle(SourceId(source), true, row, reload))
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
        setError(tr("The Graphics editor was not found."));
        return;
    }
    const auto found = record->settings.find("title");
    const QString titleId = found == record->settings.end() ? QString() : QString::fromStdString(found->second);
    if (!QProcess::startDetached(editor, editorArguments(titleId), QFileInfo(editor).absolutePath()))
        setError(tr("The Graphics editor could not be started."));
}

/* ---- Graphics dock ---- */

QVariantMap EngineController::motionTitle(const QString &id) const
{
    for (const QVariant &entry : m_motionTitles) {
        const QVariantMap title = entry.toMap();
        if (title.value(QStringLiteral("id")).toString() == id)
            return title;
    }
    return {};
}

int EngineController::graphicSource(const QString &id) const
{
    int found = -1;
    for (const QVariant &entry : m_titleCues) {
        const QVariantMap cue = entry.toMap();
        const SourceRecord *record = findSource(SourceId(cue.value(QStringLiteral("source")).toInt()));
        const auto title = record ? record->settings.find("title") : SourceSettings::const_iterator{};
        if (!record || title == record->settings.end() || QString::fromStdString(title->second) != id)
            continue;
        if (cue.value(QStringLiteral("inProgram")).toBool())
            return int(record->id);
        if (found < 0)
            found = int(record->id);
    }
    return found;
}

void EngineController::motionRequest(const QStringList &fields, std::function<void(bool, const QString &)> then)
{
    if (!g_engine)
        return;
    QPointer<EngineController> self(this);
    std::vector<std::string> request;
    for (const QString &field : fields)
        request.push_back(field.toStdString());
    const QString action = fields.value(0);
    /* Starting the server can take seconds: not on this thread. */
    std::thread([self, request, action, then] {
        const auto link = g_engine->motion();
        if (!link)
            return;
        link->request(request, [self, action, then](bool ok, const std::string &result) {
            const QString text = QString::fromStdString(result);
            QMetaObject::invokeMethod(qApp, [self, action, ok, text, then] {
                if (!self)
                    return;
                if (!ok)
                    self->setError(text);
                if (then)
                    then(ok, text);
                emit self->graphicsDone(action, ok, text);
            });
        });
    }).detach();
}

int EngineController::graphicsCall(const QString &command, const QVariantList &args)
{
    const int token = ++m_graphicsToken;
    std::vector<std::string> request{command.toStdString()};
    for (const QVariant &arg : args) {
        const auto type = arg.metaType().id();
        if (type == QMetaType::QVariantMap || type == QMetaType::QVariantList || type == QMetaType::QStringList) {
            const QByteArray json = QJsonDocument::fromVariant(arg).toJson(QJsonDocument::Compact);
            request.push_back(json.toBase64().toStdString());
        } else if (type == QMetaType::Bool) {
            request.push_back(arg.toBool() ? "1" : "0");
        } else {
            request.push_back(arg.toString().toStdString());
        }
    }
    QPointer<EngineController> self(this);
    const auto answer = [self, token](bool ok, const QString &text) {
        QMetaObject::invokeMethod(qApp, [self, token, ok, text] {
            if (!self)
                return;
            QVariant result = text;
            if (ok && text.startsWith(QLatin1String("json:")))
                result = QJsonDocument::fromJson(QByteArray::fromBase64(text.mid(5).toLatin1())).toVariant();
            else if (!ok && text.startsWith(QLatin1String("Unknown command")))
                result = tr("This needs a newer Graphics version: update Graphics.");
            emit self->graphicsReply(token, ok, result);
        });
    };
    if (!g_engine) {
        QTimer::singleShot(0, this, [answer] { answer(false, tr("The engine is not running.")); });
        return token;
    }
    /* Starting the server can take seconds: not on this thread. */
    std::thread([request, answer] {
        const auto link = g_engine->motion();
        if (!link)
            return answer(false, tr("Graphics is not available."));
        link->request(request, [answer](bool ok, const std::string &result) {
            answer(ok, QString::fromStdString(result));
        });
    }).detach();
    return token;
}

void EngineController::newGraphic(const QString &name)
{
    /* As in the Flux Motion dock: a blank title, opened in the editor. */
    motionRequest({QStringLiteral("new"), name.isEmpty() ? tr("New Title") : name}, [this](bool ok, const QString &id) {
        if (ok)
            editGraphic(id);
    });
}

void EngineController::duplicateGraphic(const QString &id)
{
    motionRequest({QStringLiteral("duplicate"), id});
}

void EngineController::renameGraphic(const QString &id, const QString &name)
{
    if (name.trimmed().isEmpty())
        return;
    motionRequest({QStringLiteral("rename"), id, name.trimmed()});
}

void EngineController::deleteGraphic(const QString &id, bool removeSources)
{
    motionRequest({QStringLiteral("delete"), id}, [this, id, removeSources](bool ok, const QString &) {
        if (!ok || !removeSources)
            return;
        std::set<SourceId> gone;
        for (const SourceRecord &record : m_sources) {
            const auto title = record.settings.find("title");
            if (record.kind == SourceKind::Title && title != record.settings.end() &&
                QString::fromStdString(title->second) == id)
                gone.insert(record.id);
        }
        if (gone.empty())
            return;
        const auto drop = [&](std::vector<Layer> &layers) {
            std::erase_if(layers, [&](const Layer &layer) { return gone.count(layer.source) > 0; });
        };
        for (Scene &scene : m_scenes) {
            drop(scene.layers);
            for (auto &[canvas, layers] : scene.canvasLayers)
                drop(layers);
        }
        for (SourceId source : gone)
            dropKeys(0, source);
        std::erase_if(m_sources, [&](const SourceRecord &record) { return gone.count(record.id) > 0; });
        for (SourceId source : gone)
            if (g_engine)
                g_engine->destroySource(source);
        m_selectedLayer = std::min(m_selectedLayer, int(shownLayers().size()) - 1);
        emit selectionChanged();
        commit();
    });
}

void EngineController::importGraphic(const QUrl &file)
{
    const QString path = QDir::toNativeSeparators(file.toLocalFile());
    if (!path.isEmpty())
        motionRequest({QStringLiteral("import"), path});
}

void EngineController::exportGraphic(const QString &id, const QUrl &file)
{
    QString path = QDir::toNativeSeparators(file.toLocalFile());
    if (path.isEmpty())
        return;
    if (!path.endsWith(QStringLiteral(".fxm"), Qt::CaseInsensitive) &&
        !path.endsWith(QStringLiteral(".fxmt"), Qt::CaseInsensitive))
        path += QStringLiteral(".fxm");
    motionRequest({QStringLiteral("export"), id, path});
}

void EngineController::editGraphic(const QString &id)
{
    const QString renderer = QString::fromStdWString(MotionLink::rendererPath());
    const QString editor = QFileInfo(renderer).absolutePath() + QStringLiteral("/Flux Motion.exe");
    if (renderer.isEmpty() || !QFileInfo::exists(editor)) {
        setError(tr("The Graphics editor was not found."));
        return;
    }
    if (!QProcess::startDetached(editor, editorArguments(id), QFileInfo(editor).absolutePath()))
        setError(tr("The Graphics editor could not be started."));
}

void EngineController::addGraphicToScene(const QString &id)
{
    const QVariantMap title = motionTitle(id);
    if (title.isEmpty())
        return;
    addSource(QStringLiteral("title"), id, title.value(QStringLiteral("label")).toString());
}

bool EngineController::cueGraphic(const QString &id, int row, bool reload)
{
    const int source = graphicSource(id);
    if (source < 0) {
        setError(tr("Add the title to a scene to cue it."));
        return false;
    }
    if (row >= 0)
        cueTitleRow(source, row, reload);
    else
        cueTitle(source);
    return true;
}

void EngineController::uncueGraphic(const QString &id)
{
    /* Every source of the title: a title without cue rows is cued per source. */
    for (const SourceRecord &record : m_sources) {
        const auto title = record.settings.find("title");
        if (record.kind == SourceKind::Title && title != record.settings.end() &&
            QString::fromStdString(title->second) == id)
            uncueTitle(int(record.id));
    }
}

void EngineController::addCueRow(const QString &id, int after)
{
    motionRequest({QStringLiteral("row-add"), id, QString::number(after)});
}

void EngineController::deleteCueRow(const QString &id, int row)
{
    motionRequest({QStringLiteral("row-delete"), id, QString::number(row)});
}

void EngineController::moveCueRow(const QString &id, int row, int delta)
{
    motionRequest({QStringLiteral("row-move"), id, QString::number(row), QString::number(delta < 0 ? -1 : 1)});
}

void EngineController::setCueCell(const QString &id, int row, int column, const QString &value)
{
    motionRequest({QStringLiteral("cell"), id, QString::number(row), QString::number(column), value});
}

void EngineController::importCueRows(const QString &id, const QUrl &file, bool append)
{
    QFile input(file.toLocalFile());
    if (!input.open(QIODevice::ReadOnly)) {
        setError(tr("%1 could not be read.").arg(QFileInfo(input).fileName()));
        return;
    }
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(input.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        setError(tr("%1: %2").arg(QFileInfo(input).fileName(), parseError.errorString()));
        return;
    }
    /* The Flux Motion dock's format: an array of rows, or an object with
     * "rows" (or "live_text_rows"). */
    QJsonArray rows;
    if (document.isArray())
        rows = document.array();
    else if (document.object().value(QStringLiteral("rows")).isArray())
        rows = document.object().value(QStringLiteral("rows")).toArray();
    else if (document.object().value(QStringLiteral("live_text_rows")).isArray())
        rows = document.object().value(QStringLiteral("live_text_rows")).toArray();
    else {
        setError(tr("%1 has no cue rows.").arg(QFileInfo(input).fileName()));
        return;
    }
    for (const QJsonValue &row : std::as_const(rows))
        if (!row.isArray()) {
            setError(tr("%1: every cue row must be a list of values.").arg(QFileInfo(input).fileName()));
            return;
        }
    const QByteArray data = QJsonDocument(rows).toJson(QJsonDocument::Compact).toBase64();
    motionRequest({QStringLiteral("rows-set"), id, append ? QStringLiteral("1") : QStringLiteral("0"),
                   QString::fromLatin1(data)});
}

void EngineController::exportCueRows(const QString &id, const QUrl &file)
{
    const QVariantMap title = motionTitle(id);
    if (title.isEmpty())
        return;
    QString path = file.toLocalFile();
    if (!path.endsWith(QStringLiteral(".json"), Qt::CaseInsensitive))
        path += QStringLiteral(".json");
    QJsonArray columns;
    for (const QString &column : title.value(QStringLiteral("columns")).toStringList())
        columns.append(QJsonObject{{QStringLiteral("name"), column}});
    QJsonArray rows;
    for (const QVariant &row : title.value(QStringLiteral("cells")).toList())
        rows.append(QJsonArray::fromStringList(row.toStringList()));
    const QJsonObject root{
        {QStringLiteral("format"), QStringLiteral("Flux Motion live text cues")},
        {QStringLiteral("version"), 1},
        {QStringLiteral("title"), title.value(QStringLiteral("label")).toString()},
        {QStringLiteral("columns"), columns},
        {QStringLiteral("rows"), rows},
    };
    QSaveFile output(path);
    if (!output.open(QIODevice::WriteOnly) || output.write(QJsonDocument(root).toJson()) < 0 || !output.commit())
        setError(tr("%1 could not be written.").arg(QFileInfo(path).fileName()));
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
    /* The scene collection in use (FLUX_BROADCASTER_COLLECTION pins one). */
    return Workspace::instance()->collectionPath();
}

void EngineController::saveNow()
{
    m_saveTimer.stop();
    save();
}

void EngineController::reloadCollection()
{
    m_saveTimer.stop();
    m_transitionTimer.stop();
    m_uncueTimer.stop();
    m_uncueThen = nullptr;
    m_programTitles.clear();
    m_transitionActive = false;
    m_previewAfter = 0;
    resetTransitions();
    m_transitionsAt = 0;
    m_selection.clear();
    m_swapScenes = true;
    /* Every source of the old collection closes (cameras are exclusive). */
    for (const SourceRecord &record : m_sources)
        if (g_engine)
            g_engine->destroySource(record.id);
    m_sources.clear();
    m_scenes.clear();
    m_keys.clear();
    m_keyGroups.clear();
    m_nextKeyGroupId = 1;
    m_keyFadeMs = 300;
    m_canvases.clear();
    m_canvas = Canvas{};
    m_viewCanvas = kMainCanvas;
    m_nextSceneId = 1;
    m_nextLayerId = 1;
    m_nextCanvasId = 1;
    m_program = m_preview = 0;
    m_selectedLayer = -1;
    m_cuedRows.clear();
    m_prompterText = {};
    m_switcher = {};
    m_hotkeys.clear();
    emit collectionHotkeysChanged();
    m_studioMode = true;
    m_transitionMs = 300;
    /* The other collection's titles go before this one's are listed. */
    const bool listed = !m_motionTitles.isEmpty() || !m_motionState.isEmpty();
    ++m_motionListing;
    m_motionTitles.clear();
    m_motionState.clear();
    m_motionRefreshAgain = false;
    m_motionStoreChanges = 0;
    emit motionTitlesChanged();
    load();
    resetHistory();
    emit prompterTextLoaded();
    emit switcherLoaded();
    commit();
    applyGroupScenes(0, m_program);
    commit(false);
    emit transitionsChanged();
    logEvent(QStringLiteral("collection\t%1").arg(Workspace::instance()->collection()));
    emit scenesChanged();
    emit layersChanged();
    emit selectionChanged();
    emit studioModeChanged();
    emit transitionChanged();
    emit canvasesChanged();
    updateTitleCues();
    if (listed || hasTitleSources())
        refreshMotionTitles();
}

void EngineController::saveProfileSettings() const
{
    Workspace::instance()->setProfileSection(
        QStringLiteral("video"),
        QJsonObject{{QStringLiteral("canvas"), QJsonObject{{QStringLiteral("width"), int(m_canvas.width)},
                                                           {QStringLiteral("height"), int(m_canvas.height)},
                                                           {QStringLiteral("fps"), int(m_canvas.fps)}}},
                    {QStringLiteral("studioMode"), m_studioMode},
                    {QStringLiteral("swapScenes"), m_swapScenes},
                    {QStringLiteral("uncueBeforeTransition"), m_uncueEnabled}});
}

/* Another profile is in use: its video and modes apply (the outputs are
 * stopped, Workspace checked). A profile that has none yet keeps what is set. */
void EngineController::reloadProfileSettings()
{
    const QJsonObject video = Workspace::instance()->profileSection(QStringLiteral("video"));
    if (video.isEmpty()) {
        saveProfileSettings();
        return;
    }
    const QJsonObject canvas = video.value(QStringLiteral("canvas")).toObject();
    setVideo(std::clamp(canvas.value(QStringLiteral("width")).toInt(int(m_canvas.width)), 16, 7680),
             std::clamp(canvas.value(QStringLiteral("height")).toInt(int(m_canvas.height)), 16, 4320),
             std::clamp(canvas.value(QStringLiteral("fps")).toInt(int(m_canvas.fps)), 1, 240));
    setStudioMode(video.value(QStringLiteral("studioMode")).toBool(m_studioMode));
    setSwapScenes(video.value(QStringLiteral("swapScenes")).toBool(m_swapScenes));
    setUncueEnabled(video.value(QStringLiteral("uncueBeforeTransition")).toBool(m_uncueEnabled));
}

void EngineController::setSwitcherData(const QJsonObject &data)
{
    m_switcher = data;
    touched();
}

void EngineController::setPrompterText(const QJsonObject &text, bool save)
{
    m_prompterText = text;
    if (save)
        touched();
}

void EngineController::useTitleScope(const QString &scope, bool adoptShared)
{
    m_titleScope = scope;
    if (adoptShared)
        titlestore::copy(titlestore::legacyScope(), scope);
    if (g_engine)
        g_engine->setTitleScope(scope.toStdString());
    /* A new scope is remembered before anything is added to it. */
    if (adoptShared)
        touched();
}

QStringList EngineController::editorArguments(const QString &titleId) const
{
    /* The plugin-hosted mode is the one OBS uses: the editor opens the title
     * itself (not as a project file) at the host canvas format. */
    QStringList arguments{QStringLiteral("--hosted-by-obs"),
                          QStringLiteral("--title-id"), titleId,
                          QStringLiteral("--project-scope"), m_titleScope,
                          QStringLiteral("--host-width"), QString::number(m_canvas.width),
                          QStringLiteral("--host-height"), QString::number(m_canvas.height),
                          QStringLiteral("--host-fps-num"), QString::number(m_canvas.fps),
                          QStringLiteral("--host-fps-den"), QStringLiteral("1")};
    const QString config = qEnvironmentVariable("FLUX_BROADCASTER_MOTION_CONFIG");
    if (!config.isEmpty())
        arguments << QStringLiteral("--config-root") << config;
    return arguments;
}

void EngineController::createDefaultCollection()
{
    /* As in OBS: one empty scene, and the user adds what is needed. */
    Scene first;
    first.id = m_nextSceneId++;
    first.name = tr("Scene").toStdString();
    m_scenes = {first};
    m_program = first.id;
    m_preview = first.id;
}

void EngineController::load()
{
    QFile file(collectionPath());
    if (!file.open(QIODevice::ReadOnly)) {
        /* A new collection starts with no titles; the very first one of an
         * install takes those already in Flux Motion. */
        const bool first = QFileInfo(collectionPath()).dir().entryList({QStringLiteral("*.json")}, QDir::Files).isEmpty();
        useTitleScope(titlestore::newScope(), first);
        createDefaultCollection();
        return;
    }
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    /* Before the sources: title sources open against this store. A collection
     * from before each had its own takes a copy of the shared one. */
    if (const QString scope = root.value(QStringLiteral("titleScope")).toString(); !scope.isEmpty())
        useTitleScope(scope, false);
    else
        useTitleScope(titlestore::newScope(), true);

    m_prompterText = root.value(QStringLiteral("teleprompter")).toObject();
    m_switcher = root.value(QStringLiteral("sceneSwitcher")).toObject();

    /* The profile's part of the setup; a collection from before profiles had it
     * has the canvas and the modes itself, and gives them to a profile that has none. */
    QJsonObject video = Workspace::instance()->profileSection(QStringLiteral("video"));
    if (video.isEmpty())
        video = root;
    const QJsonObject canvas = video.value(QStringLiteral("canvas")).toObject();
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
    m_studioMode = video.value(QStringLiteral("studioMode")).toBool(true);
    m_uncueEnabled = video.value(QStringLiteral("uncueBeforeTransition")).toBool(true);
    emit uncueEnabledChanged();
    m_transitionMs = root.value(QStringLiteral("transitionMs")).toInt(300);
    m_swapScenes = video.value(QStringLiteral("swapScenes")).toBool(true);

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
        if (const SourceId created = createSource(kind, settings, name, wanted)) {
            remap[wanted] = created;
            if (SourceRecord *record = findSourceRecord(created)) {
                record->filters = video_filters_from_json(object.value(QStringLiteral("filters")).toArray());
                record->audioFilters = audio_filters_from_json(object.value(QStringLiteral("audioFilters")).toArray());
            }
        }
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
                layer.eye = layer.visible = l.value(QStringLiteral("visible")).toBool(true);
                layer.group = l.value(QStringLiteral("group")).toInt();
                layer.color = l.value(QStringLiteral("color")).toString().toStdString();
                layer.blend = layer_blend_from_id(l.value(QStringLiteral("blend")).toString().toStdString());
                layer.show = item_transition_from_json(l.value(QStringLiteral("show")).toObject());
                layer.hide = item_transition_from_json(l.value(QStringLiteral("hide")).toObject());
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
                t.flipH = l.value(QStringLiteral("flipH")).toBool();
                t.flipV = l.value(QStringLiteral("flipV")).toBool();
                t.scaling = l.value(QStringLiteral("scaling")).toString() == QLatin1String("fsr") ? LayerScaling::Fsr
                                                                                                 : LayerScaling::Bilinear;
                t.fsrSharpness = float(std::clamp(l.value(QStringLiteral("fsrSharpness")).toDouble(0.9), 0.0, 1.0));
                layers.push_back(layer);
            }
            return layers;
        };
        scene.layers = readLayers(object.value(QStringLiteral("layers")).toArray());
        scene.filters = video_filters_from_json(object.value(QStringLiteral("filters")).toArray());
        scene.hidden = object.value(QStringLiteral("hidden")).toBool(false);
        scene.color = object.value(QStringLiteral("color")).toString().toStdString();
        const QJsonObject layouts = object.value(QStringLiteral("canvasLayouts")).toObject();
        for (auto it = layouts.begin(); it != layouts.end(); ++it) {
            const CanvasId canvas = it.key().toULongLong();
            if (std::any_of(m_canvases.begin(), m_canvases.end(), [canvas](const CanvasInfo &c) { return c.id == canvas; }))
                scene.canvasLayers[canvas] = readLayers(it.value().toArray());
        }
        for (const QJsonValue &groupValue : object.value(QStringLiteral("groups")).toArray()) {
            const QJsonObject g = groupValue.toObject();
            scene.groups.push_back({g.value(QStringLiteral("id")).toInt(),
                                    g.value(QStringLiteral("name")).toString().toStdString(),
                                    g.value(QStringLiteral("visible")).toBool(true),
                                    g.value(QStringLiteral("locked")).toBool(false),
                                    g.value(QStringLiteral("expanded")).toBool(true),
                                    video_filters_from_json(g.value(QStringLiteral("filters")).toArray())});
        }
        applyVisibility(scene);
        /* As saved: nothing to animate. */
        for (Layer &layer : scene.layers)
            layer.changed = 0;
        for (auto &[canvas, layers] : scene.canvasLayers)
            for (Layer &layer : layers)
                layer.changed = 0;
        m_nextSceneId = std::max(m_nextSceneId, scene.id + 1);
        m_scenes.push_back(std::move(scene));
    }

    if (m_scenes.empty()) {
        m_sources.clear();
        createDefaultCollection();
        return;
    }
    m_keyFadeMs = std::clamp(root.value(QStringLiteral("downstreamMs")).toInt(300), 0, 10000);
    loadKeys(root.value(QStringLiteral("downstream")).toArray(),
             root.value(QStringLiteral("downstreamGroups")).toArray(), remap);
    loadHotkeys(root.value(QStringLiteral("hotkeys")).toObject(), remap);
    m_transitionsAt = std::max(0, root.value(QStringLiteral("downstreamTransitionsAt")).toInt(0));
    loadTransitions(root);
    m_program = SceneId(root.value(QStringLiteral("program")).toInteger());
    m_preview = SceneId(root.value(QStringLiteral("preview")).toInteger());
    if (!findScene(m_program))
        m_program = m_scenes.front().id;
    if (!findScene(m_preview))
        m_preview = m_scenes.size() > 1 ? m_scenes[1].id : m_program;
}

/* The sources and scenes as saved. forHistory leaves out what an undo does
 * not bring back: the sound settings and whether a device is stopped. */
QJsonObject EngineController::contentJson(bool forHistory) const
{
    QJsonArray sources;
    for (const SourceRecord &record : m_sources) {
        QJsonObject settings;
        for (const auto &[key, value] : record.settings)
            if (!forHistory || !history_ignores(key))
                settings.insert(QString::fromStdString(key), QString::fromStdString(value));
        QJsonObject source{
            {QStringLiteral("id"), qint64(record.id)},
            {QStringLiteral("kind"), QString::fromLatin1(source_kind_id(record.kind))},
            {QStringLiteral("name"), record.name},
            {QStringLiteral("settings"), settings},
        };
        if (!record.filters.empty())
            source.insert(QStringLiteral("filters"), video_filters_to_json(record.filters));
        if (!record.audioFilters.empty())
            source.insert(QStringLiteral("audioFilters"), audio_filters_to_json(record.audioFilters));
        sources.append(source);
    }
    const auto writeLayers = [](const std::vector<Layer> &list) {
        QJsonArray layers;
        for (const Layer &layer : list) {
            const LayerTransform &t = layer.transform;
            layers.append(QJsonObject{
                {QStringLiteral("source"), qint64(layer.source)},
                {QStringLiteral("visible"), layer.eye},
                {QStringLiteral("locked"), layer.locked},
                {QStringLiteral("group"), layer.group},
                {QStringLiteral("color"), QString::fromStdString(layer.color)},
                {QStringLiteral("blend"), QString::fromLatin1(layer_blend_id(layer.blend))},
                {QStringLiteral("show"), QJsonObject::fromVariantMap(itemTransitionMap(layer.show))},
                {QStringLiteral("hide"), QJsonObject::fromVariantMap(itemTransitionMap(layer.hide))},
                {QStringLiteral("flipH"), t.flipH},
                {QStringLiteral("flipV"), t.flipV},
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
                {QStringLiteral("scaling"), t.scaling == LayerScaling::Fsr ? QStringLiteral("fsr") : QStringLiteral("bilinear")},
                {QStringLiteral("fsrSharpness"), t.fsrSharpness},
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
        if (!scene.filters.empty())
            object.insert(QStringLiteral("filters"), video_filters_to_json(scene.filters));
        if (!scene.color.empty())
            object.insert(QStringLiteral("color"), QString::fromStdString(scene.color));
        if (scene.hidden)
            object.insert(QStringLiteral("hidden"), true);
        QJsonObject layouts;
        for (const auto &[canvas, layers] : scene.canvasLayers)
            layouts.insert(QString::number(canvas), writeLayers(layers));
        if (!layouts.isEmpty())
            object.insert(QStringLiteral("canvasLayouts"), layouts);
        QJsonArray groups;
        for (const LayerGroup &group : scene.groups) {
            QJsonObject saved{{QStringLiteral("id"), group.id},
                              {QStringLiteral("name"), QString::fromStdString(group.name)},
                              {QStringLiteral("visible"), group.visible},
                              {QStringLiteral("locked"), group.locked},
                              {QStringLiteral("expanded"), group.expanded}};
            if (!group.filters.empty())
                saved.insert(QStringLiteral("filters"), video_filters_to_json(group.filters));
            groups.append(saved);
        }
        if (!groups.isEmpty())
            object.insert(QStringLiteral("groups"), groups);
        scenes.append(object);
    }
    return QJsonObject{{QStringLiteral("sources"), sources}, {QStringLiteral("scenes"), scenes}};
}

void EngineController::save() const
{
    const QJsonObject content = contentJson(false);
    const QJsonArray sources = content.value(QStringLiteral("sources")).toArray();
    const QJsonArray scenes = content.value(QStringLiteral("scenes")).toArray();
    QJsonArray canvases;
    for (const CanvasInfo &info : m_canvases)
        canvases.append(QJsonObject{{QStringLiteral("id"), qint64(info.id)},
                                    {QStringLiteral("name"), QString::fromStdString(info.name)},
                                    {QStringLiteral("width"), int(info.width)},
                                    {QStringLiteral("height"), int(info.height)}});
    QJsonObject root{
        {QStringLiteral("format"), 1},
        {QStringLiteral("titleScope"), m_titleScope},
        {QStringLiteral("teleprompter"), m_prompterText},
        {QStringLiteral("sceneSwitcher"), m_switcher},
        {QStringLiteral("canvases"), canvases},
        {QStringLiteral("viewCanvas"), qint64(m_viewCanvas)},
        {QStringLiteral("transitionMs"), m_transitionMs},
        {QStringLiteral("program"), qint64(m_program)},
        {QStringLiteral("preview"), qint64(m_preview)},
        {QStringLiteral("sources"), sources},
        {QStringLiteral("scenes"), scenes},
        {QStringLiteral("downstream"), saveKeys()},
        {QStringLiteral("downstreamGroups"), saveKeyGroups()},
        {QStringLiteral("downstreamMs"), m_keyFadeMs},
        {QStringLiteral("downstreamTransitionsAt"), m_transitionsAt},
        {QStringLiteral("hotkeys"), saveHotkeys()},
    };

    saveTransitions(root);
    saveProfileSettings();

    const QString path = collectionPath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(root).toJson());
        file.commit();
    }
}
