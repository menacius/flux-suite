/* The title sources' own options: camera, Scene Masks, cue when they come
 * into the program and uncue before they leave it. */

#include "engine-controller.h"

#include "engine/sources/title-source.h"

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
            }
        };
        add(scene->layers);
        for (const auto &[canvas, layers] : scene->canvasLayers)
            add(layers);
    }
    return sources;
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
    const SourceRecord *record = findSource(id);
    if (!engine() || !record || record->kind != SourceKind::Title)
        return;
    QJsonObject options{
        {QStringLiteral("camera_override"), QString::fromStdString(value(record->settings, "camera"))},
        {QStringLiteral("scene_masks_clip_to_bounds"), flag(record->settings, "clipMasks", true)},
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
        const SceneId scene = SceneId(maskValue(record->settings, layer, "scene", "0").toULongLong());
        options.insert(prefix + "scene",
                       findScene(scene) ? QString::fromStdString(Engine::sceneFeedName(scene)) : QString());
        options.insert(prefix + "zoom_percent", maskValue(record->settings, layer, "zoom", "100").toDouble());
        options.insert(prefix + "x", maskValue(record->settings, layer, "x", "0").toDouble());
        options.insert(prefix + "y", maskValue(record->settings, layer, "y", "0").toDouble());
        options.insert(prefix + "move_with_mask", maskValue(record->settings, layer, "move", "1") == "1");
        options.insert(prefix + "box_mode", maskValue(record->settings, layer, "box", "0").toInt());
        options.insert(prefix + "box_anchor", maskValue(record->settings, layer, "anchor", "4").toInt());
    }
    engine()->setTitleOptions(id, QJsonDocument(options).toJson(QJsonDocument::Compact).toStdString());
}

void EngineController::setTitleOption(int source, const QString &key, const QString &text)
{
    const SourceRecord *record = findSource(SourceId(source));
    if (!record || record->kind != SourceKind::Title)
        return;
    setSourceSettings(source, {{key, text}});
    syncTitleSources();
    updateTitleSetups();
}

void EngineController::syncTitleSources()
{
    if (!engine())
        return;
    std::map<SceneId, std::vector<SourceId>> feeds;
    const std::set<SourceId> program = programSources();
    std::set<SourceId> inProgram;
    for (SourceRecord &record : m_sources) {
        if (record.kind != SourceKind::Title)
            continue;
        for (auto &[key, text] : record.settings) {
            if (!key.starts_with("mask.") || !key.ends_with(".scene"))
                continue;
            const SceneId scene = SceneId(QString::fromStdString(text).toULongLong());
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
                engine()->cueTitle(record.id, false, 0);
            continue;
        }
        if (!m_programTitles.count(record.id) && flag(record.settings, "cueOnActive")) {
            /* Cued when the transition to the program has ended. */
            if (m_transitionActive)
                continue;
            engine()->cueTitle(record.id, true, 0);
        }
        inProgram.insert(record.id);
    }
    m_programTitles = std::move(inProgram);
    engine()->setSceneFeeds(std::move(feeds));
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
        QVariantList masks;
        for (const QVariant &entry : meta.value(QStringLiteral("masks")).toList()) {
            const QVariantMap mask = entry.toMap();
            const QString layer = mask.value(QStringLiteral("id")).toString();
            masks.append(QVariantMap{
                {QStringLiteral("id"), layer},
                {QStringLiteral("name"), mask.value(QStringLiteral("name"))},
                {QStringLiteral("scene"), maskValue(record.settings, layer, "scene", "0").toInt()},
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
        const int protocol = engine()->motion()->protocol();
        setups.append(QVariantMap{
            {QStringLiteral("source"), int(record.id)},
            {QStringLiteral("name"), record.name},
            {QStringLiteral("title"), titleId},
            {QStringLiteral("inProgram"), program.count(record.id) > 0},
            {QStringLiteral("inPreview"), preview.count(record.id) > 0},
            {QStringLiteral("running"), value(record.settings, "stopped") != "1"},
            {QStringLiteral("supported"), protocol == 0 || protocol >= 4},
            {QStringLiteral("camera"), QString::fromStdString(value(record.settings, "camera"))},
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
}

void EngineController::setUncueEnabled(bool enabled)
{
    if (m_uncueEnabled == enabled)
        return;
    m_uncueEnabled = enabled;
    emit uncueEnabledChanged();
    commit();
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
