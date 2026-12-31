/* Transitions, as OBS's: a list of named transitions (Cut and Fade are always
 * there), the one in use and its duration, quick transitions, the T-bar, fade
 * to black, a scene's override, and the videos of stinger transitions. */

#include "engine-controller.h"

#include "engine/media/media-clock.h"
#include "engine/sources/media-source.h"
#include "engine/sources/title-source.h"

#include <QColor>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace flux::broadcaster::engine;

namespace {

constexpr int kCut = 1;
constexpr int kFade = 2;

QString text_of(const QVariantMap &settings, const char *key, const char *fallback)
{
    return settings.value(QLatin1String(key), QLatin1String(fallback)).toString();
}

double number_of(const QVariantMap &settings, const char *key, double fallback)
{
    return settings.value(QLatin1String(key), fallback).toDouble();
}

Direction direction_of(const QVariantMap &settings)
{
    const QString d = text_of(settings, "direction", "left");
    return d == QLatin1String("right") ? Direction::Right
           : d == QLatin1String("up")   ? Direction::Up
           : d == QLatin1String("down") ? Direction::Down
                                        : Direction::Left;
}

} // namespace

QString EngineController::transitionKindLabel(TransitionKind kind)
{
    switch (kind) {
    case TransitionKind::Cut: return tr("Cut");
    case TransitionKind::Fade: return tr("Fade");
    case TransitionKind::FadeColor: return tr("Fade to Color");
    case TransitionKind::Swipe: return tr("Swipe");
    case TransitionKind::Slide: return tr("Slide");
    case TransitionKind::LumaWipe: return tr("Luma Wipe");
    case TransitionKind::Stinger: return tr("Stinger");
    }
    return {};
}

QVariantList EngineController::transitionKinds() const
{
    QVariantList list;
    for (const TransitionKind kind : {TransitionKind::Fade, TransitionKind::FadeColor, TransitionKind::Swipe,
                                      TransitionKind::Slide, TransitionKind::LumaWipe, TransitionKind::Stinger,
                                      TransitionKind::Cut})
        list.append(QVariantMap{{QStringLiteral("id"), QString::fromLatin1(transition_kind_id(kind))},
                                {QStringLiteral("label"), transitionKindLabel(kind)}});
    return list;
}

QVariantList EngineController::wipePatterns() const
{
    /* OBS's luma wipes, by OBS's names and in its order (wipes.json), then
     * the older patterns this app began with (shown only while a transition
     * still uses one). */
    struct Entry { const char *id; QString label; bool legacy; };
    const Entry entries[] = {
        {"barndoor_botleft", tr("Barndoor Bottom Left"), false}, {"barndoor_h", tr("Barndoor Horizontal"), false},
        {"barndoor_topleft", tr("Barndoor Top Left"), false},    {"barndoor_v", tr("Barndoor Vertical"), false},
        {"blinds_h", tr("Blinds Horizontal"), false},            {"box_botleft", tr("Box Bottom Left"), false},
        {"box_botright", tr("Box Bottom Right"), false},         {"box_topleft", tr("Box Top Left"), false},
        {"box_topright", tr("Box Top Right"), false},            {"burst", tr("Burst"), false},
        {"checkerboard_small", tr("Checkerboard Small"), false}, {"circles", tr("Circles"), false},
        {"clock", tr("Clock"), false},                           {"cloud", tr("Cloud"), false},
        {"curtain", tr("Curtain"), false},                       {"fan", tr("Fan"), false},
        {"fractal", tr("Fractal"), false},                       {"iris", tr("Iris"), false},
        {"linear_h", tr("Linear Horizontal"), false},            {"linear_topleft", tr("Linear Top Left"), false},
        {"linear_topright", tr("Linear Top Right"), false},      {"linear_v", tr("Linear Vertical"), false},
        {"parallel_zigzag_h", tr("Parallel Zigzag Horizontal"), false},
        {"parallel_zigzag_v", tr("Parallel Zigzag Vertical"), false},
        {"sinus9", tr("Sinus 9"), false},                        {"spiral", tr("Spiral"), false},
        {"square", tr("Square"), false},                         {"squares", tr("Squares"), false},
        {"stripes", tr("Stripes"), false},                       {"stripes_h", tr("Strips Horizontal"), false},
        {"stripes_v", tr("Strips Vertical"), false},             {"watercolor", tr("Watercolor"), false},
        {"zigzag_h", tr("Zigzag Horizontal"), false},            {"zigzag_v", tr("Zigzag Vertical"), false},
        {"left_to_right", tr("Left to right"), true}, {"right_to_left", tr("Right to left"), true},
        {"top_to_bottom", tr("Top to bottom"), true}, {"bottom_to_top", tr("Bottom to top"), true},
        {"diagonal", tr("Diagonal"), true},           {"box", tr("Box"), true},
        {"barn_doors", tr("Barn doors"), true},       {"blinds", tr("Blinds"), true},
        {"checkers", tr("Checkers"), true},           {"dissolve", tr("Dissolve"), true}};
    QVariantList list;
    for (const Entry &e : entries)
        list.append(QVariantMap{{QStringLiteral("id"), QString::fromLatin1(e.id)},
                                {QStringLiteral("label"), e.label},
                                {QStringLiteral("legacy"), e.legacy}});
    return list;
}

const EngineController::TransitionRecord *EngineController::findTransition(int id) const
{
    const auto found = std::find_if(m_transitions.begin(), m_transitions.end(),
                                    [id](const TransitionRecord &r) { return r.id == id; });
    return found == m_transitions.end() ? nullptr : &*found;
}

int EngineController::transitionByName(const QString &name) const
{
    for (const TransitionRecord &record : m_transitions)
        if (record.name == name)
            return record.id;
    return 0;
}

QVariantList EngineController::transitions() const
{
    QVariantList list;
    for (const TransitionRecord &record : m_transitions)
        list.append(QVariantMap{
            {QStringLiteral("id"), record.id},
            {QStringLiteral("name"), record.name},
            {QStringLiteral("kind"), QString::fromLatin1(transition_kind_id(record.kind))},
            {QStringLiteral("kindLabel"), transitionKindLabel(record.kind)},
            {QStringLiteral("fixed"), record.id == kCut || record.id == kFade},
            /* A cut has no time; a stinger lasts as long as its video. */
            {QStringLiteral("hasDuration"),
             record.kind != TransitionKind::Cut && record.kind != TransitionKind::Stinger},
            {QStringLiteral("settings"), record.settings},
            /* A stinger's video, as a source id, for its editor's preview. */
            {QStringLiteral("media"), int(record.media)},
        });
    return list;
}

QString EngineController::uniqueTransitionName(const QString &wanted, int except) const
{
    const auto taken = [this, except](const QString &name) {
        return std::any_of(m_transitions.begin(), m_transitions.end(), [&](const TransitionRecord &r) {
            return r.id != except && r.name == name;
        });
    };
    QString name = wanted;
    for (int n = 2; taken(name); ++n)
        name = QStringLiteral("%1 %2").arg(wanted).arg(n);
    return name;
}

void EngineController::resetTransitions()
{
    /* The stingers' videos close with the list. */
    for (const TransitionRecord &record : m_transitions)
        if (record.media && engine())
            engine()->destroySource(record.media);
    m_transitions = {{kCut, TransitionKind::Cut, transitionKindLabel(TransitionKind::Cut), {}},
                     {kFade, TransitionKind::Fade, transitionKindLabel(TransitionKind::Fade), {}}};
    m_nextTransitionId = 3;
    m_currentTransition = kFade;
    m_quick = {{1, kCut, 0, false}, {2, kFade, 300, false}, {3, kFade, 300, true}};
    m_nextQuickId = 4;
    m_transitionTable = {};
    m_black = false;
    m_blackFrom = m_blackTo = 0.0f;
    m_blackStart = m_blackSeconds = 0.0;
}

int EngineController::addTransition(const QString &kind, const QString &name)
{
    TransitionKind found;
    if (!transition_kind_from_id(kind.toStdString(), found))
        return 0;
    TransitionRecord record;
    record.id = m_nextTransitionId++;
    record.kind = found;
    record.name = uniqueTransitionName(name.trimmed().isEmpty() ? transitionKindLabel(found) : name.trimmed(), 0);
    m_transitions.push_back(record);
    m_currentTransition = record.id;
    emit transitionsChanged();
    emit transitionChanged();
    touched();
    return record.id;
}

void EngineController::removeTransition(int id)
{
    const TransitionRecord *record = findTransition(id);
    if (!record || id == kCut || id == kFade)
        return;
    finishTransition();
    const SourceId media = record->media;
    std::erase_if(m_transitions, [id](const TransitionRecord &r) { return r.id == id; });
    std::erase_if(m_quick, [id](const QuickTransition &q) { return q.transition == id; });
    std::erase_if(m_transitionTable.rules, [id](const auto &rule) { return rule.second.transition == id; });
    for (const QString &hotkey : m_hotkeys.keys())
        if (hotkey == QStringLiteral("transition.%1").arg(id))
            m_hotkeys.remove(hotkey);
    if (m_currentTransition == id)
        m_currentTransition = kFade;
    emit transitionsChanged();
    emit transitionTableChanged();
    emit transitionChanged();
    emit collectionHotkeysChanged();
    commit(false);
    /* After the state no longer names it. */
    if (media && engine())
        engine()->destroySource(media);
}

void EngineController::renameTransition(int id, const QString &name)
{
    const QString trimmed = name.trimmed();
    if (id == kCut || id == kFade || trimmed.isEmpty())
        return;
    for (TransitionRecord &record : m_transitions)
        if (record.id == id) {
            record.name = uniqueTransitionName(trimmed, id);
            emit transitionsChanged();
            emit transitionChanged();
            emit audioSourcesChanged();
            touched();
            return;
        }
}

void EngineController::hideStingerAudio(SourceId id, bool hidden)
{
    for (TransitionRecord &record : m_transitions) {
        if (record.media != id)
            continue;
        record.settings.insert(QStringLiteral("mixerHidden"), hidden);
        m_saveTimer.start();
    }
}

int EngineController::wipePatternIndex(const QString &id) const
{
    const int index = wipe_pattern_index(id.toLatin1().constData());
    return index >= 0 ? index : wipe_pattern_index(kDefaultWipePattern);
}

void EngineController::resetTransitionSettings(int id)
{
    for (TransitionRecord &record : m_transitions) {
        if (record.id != id)
            continue;
        if (record.kind == TransitionKind::Stinger) {
            const bool preloaded = record.settings.value(QStringLiteral("preload")).toBool();
            for (const char *key : {"pointType", "point", "audioFade", "audioInMs", "audioOutMs", "monitor", "monitorOn", "volumeDb", "preload", "trackMatte",
                                    "matteLayout", "invertMatte"})
                record.settings.remove(QLatin1String(key));
            if (preloaded) {
                finishTransition();
                openStinger(record);
            }
        } else {
            record.settings.clear();
        }
        emit transitionsChanged();
        commit(false);
        return;
    }
}

void EngineController::setTransitionSetting(int id, const QString &key, const QVariant &value)
{
    for (TransitionRecord &record : m_transitions) {
        if (record.id != id)
            continue;
        QVariant stored = value;
        if (key == QLatin1String("path") && value.toString().startsWith(QLatin1String("file:")))
            stored = QUrl(value.toString()).toLocalFile();
        if (record.settings.value(key) == stored)
            return;
        record.settings.insert(key, stored);
        if (record.kind == TransitionKind::Stinger &&
            (key == QLatin1String("path") || key == QLatin1String("hardware") || key == QLatin1String("preload"))) {
            finishTransition();
            openStinger(record);
        }
        emit transitionsChanged();
        emit audioSourcesChanged();
        commit(false);
        return;
    }
}

/* The video of a stinger is kept open, standing on its first picture. */
void EngineController::openStinger(TransitionRecord &record)
{
    Engine *host = engine();
    if (!host || record.kind != TransitionKind::Stinger)
        return;
    const SourceId old = record.media;
    record.media = 0;
    const QString path = text_of(record.settings, "path", "");
    if (!path.isEmpty()) {
        const SourceSettings settings{{"path", path.toStdString()},
                                      {"loop", "0"},
                                      {"hardware", record.settings.value(QStringLiteral("hardware"), true).toBool() ? "1" : "0"},
                                      {"preload", "1"},
                                      /* OBS's Preload Video to RAM: decoded into memory */
                                      {"decodeToMemory", record.settings.value(QStringLiteral("preload")).toBool() ? "1" : "0"},
                                      {"start", "program"},
                                      {"restartOnActive", "1"},
                                      {"closeWhenInactive", "0"}};
        std::string error;
        record.media = host->createSource(SourceKind::Media, settings, error);
        if (!record.media)
            setError(tr("%1: %2").arg(record.name, QString::fromStdString(error)));
    }
    if (old) {
        commit(false); /* the engine lets go of it first */
        host->destroySource(old);
    }
}

void EngineController::setCurrentTransition(int id)
{
    if (!findTransition(id) || id == m_currentTransition)
        return;
    m_currentTransition = id;
    emit transitionChanged();
    touched();
}

/* ---- quick transitions ---- */

QVariantList EngineController::quickTransitions() const
{
    QVariantList list;
    for (const QuickTransition &quick : m_quick) {
        const TransitionRecord *record = findTransition(quick.transition);
        if (!record)
            continue;
        const bool timed = record->kind != TransitionKind::Cut && record->kind != TransitionKind::Stinger;
        QString label = quick.black ? tr("Fade to black") : record->name;
        if (timed)
            label = tr("%1 (%2 ms)").arg(label).arg(quick.ms);
        list.append(QVariantMap{{QStringLiteral("id"), quick.id},
                                {QStringLiteral("transition"), quick.transition},
                                {QStringLiteral("ms"), quick.ms},
                                {QStringLiteral("black"), quick.black},
                                {QStringLiteral("label"), label}});
    }
    return list;
}

void EngineController::addQuickTransition(int transition, int ms)
{
    if (!findTransition(transition))
        return;
    m_quick.push_back({m_nextQuickId++, transition, std::clamp(ms, 50, 20000), false});
    emit transitionsChanged();
    touched();
}

void EngineController::setQuickTransition(int id, int transition, int ms, bool black)
{
    if (!findTransition(transition))
        return;
    for (QuickTransition &quick : m_quick) {
        if (quick.id != id)
            continue;
        quick.transition = transition;
        quick.ms = std::clamp(ms, 50, 20000);
        quick.black = black;
        emit transitionsChanged();
        touched();
        return;
    }
}

void EngineController::removeQuickTransition(int id)
{
    std::erase_if(m_quick, [id](const QuickTransition &q) { return q.id == id; });
    for (const QString &hotkey : m_hotkeys.keys())
        if (hotkey == QStringLiteral("quick.%1").arg(id))
            m_hotkeys.remove(hotkey);
    emit collectionHotkeysChanged();
    emit transitionsChanged();
    touched();
}

void EngineController::quickTransition(int id)
{
    for (const QuickTransition &quick : m_quick) {
        if (quick.id != id)
            continue;
        if (quick.black)
            fadeToBlack(quick.ms);
        else
            transitionWith(quick.transition, quick.ms);
        return;
    }
}

void EngineController::fadeToBlack(int ms)
{
    Engine *host = engine();
    const double now = host ? host->clock() : 0.0;
    RenderState current;
    current.blackFrom = m_blackFrom;
    current.blackTo = m_blackTo;
    current.blackStart = m_blackStart;
    current.blackSeconds = m_blackSeconds;
    m_black = !m_black;
    m_blackFrom = current.black(now);
    m_blackTo = m_black ? 1.0f : 0.0f;
    m_blackStart = now;
    m_blackSeconds = std::clamp(ms < 0 ? m_transitionMs : ms, 0, 10000) / 1000.0;
    logEvent(m_black ? QStringLiteral("fade to black\ton") : QStringLiteral("fade to black\toff"));
    emit transitionChanged();
    commit(false);
}

/* ---- a scene's override ---- */

QVariantMap EngineController::sceneTransition(int index) const
{
    if (index < 0 || index >= int(m_scenes.size()))
        return {};
    const TransitionRule *own = m_transitionTable.find(
        TransitionTable::kScenes, {}, TransitionTable::scene_name(m_scenes[std::size_t(index)].id));
    return {{QStringLiteral("transition"), own ? own->transition : 0},
            {QStringLiteral("ms"), own ? own->ms : m_transitionMs}};
}

void EngineController::setSceneTransition(int index, int transition, int ms)
{
    if (index < 0 || index >= int(m_scenes.size()))
        return;
    setTransitionRules(0, {QVariantMap{{QStringLiteral("to"), QString::number(m_scenes[std::size_t(index)].id)}}},
                       transition, ms);
}

/* ---- the transition table ---- */

bool EngineController::transitionRuleHolds(const TransitionTable::Key &key) const
{
    const auto &[source, from, to] = key;
    if (source)
        return findSource(source) != nullptr;
    const auto known = [this](const std::string &scene) {
        return scene.empty() || findScene(QString::fromStdString(scene).toULongLong());
    };
    return known(from) && known(to);
}

QVariantList EngineController::transitionTable() const
{
    QVariantList list;
    for (const auto &[key, rule] : m_transitionTable.rules)
        if (transitionRuleHolds(key))
            list.append(QVariantMap{{QStringLiteral("source"), int(std::get<0>(key))},
                                    {QStringLiteral("from"), QString::fromStdString(std::get<1>(key))},
                                    {QStringLiteral("to"), QString::fromStdString(std::get<2>(key))},
                                    {QStringLiteral("transition"), rule.transition},
                                    {QStringLiteral("ms"), rule.ms}});
    return list;
}

void EngineController::setTransitionTableEnabled(bool on)
{
    if (on == m_transitionTable.enabled)
        return;
    m_transitionTable.enabled = on;
    emit transitionTableChanged();
    touched();
}

void EngineController::setTransitionRules(int source, const QVariantList &cells, int transition, int ms)
{
    const bool set = findTransition(transition) != nullptr;
    for (const QVariant &entry : cells) {
        const QVariantMap cell = entry.toMap();
        const TransitionTable::Key key{SourceId(source), cell.value(QStringLiteral("from")).toString().toStdString(),
                                       cell.value(QStringLiteral("to")).toString().toStdString()};
        const auto &[of, from, to] = key;
        if (from == to || !transitionRuleHolds(key)) /* any to any is the one in use */
            continue;
        if (set)
            m_transitionTable.rules[key] = {transition, std::clamp(ms, 50, 20000)};
        else
            m_transitionTable.rules.erase(key);
    }
    emit transitionTableChanged();
    touched();
}

QVariantMap EngineController::transitionMap(const TransitionRule *rule) const
{
    const TransitionRecord *record = findTransition(rule ? rule->transition : m_currentTransition);
    if (!record)
        return {};
    return {{QStringLiteral("transition"), record->id},
            {QStringLiteral("name"), record->name},
            {QStringLiteral("ms"), rule ? rule->ms : m_transitionMs},
            {QStringLiteral("hasDuration"),
             record->kind != TransitionKind::Cut && record->kind != TransitionKind::Stinger},
            {QStringLiteral("rule"), rule != nullptr}};
}

QVariantMap EngineController::transitionBetween(int source, const QString &from, const QString &to) const
{
    return transitionMap(m_transitionTable.resolve(SourceId(source), from.toStdString(), to.toStdString()));
}

QVariantMap EngineController::nextTransition() const
{
    return transitionMap(m_transitionTable.resolve(m_program, m_preview, sceneCameras(m_program),
                                                   sceneCameras(m_preview, m_previewCameras)));
}

/* ---- running one ---- */

/* What a transition to `scene` runs: the forced one, else the transition
 * table's, else the one in use. The program is still the scene that leaves;
 * its cameras are already the ones to come. False: it is a cut. */
bool EngineController::buildTransition(SceneId scene, int forced, int forcedMs, ActiveTransition &out,
                                       int &ms) const
{
    int id = forced ? forced : m_currentTransition;
    ms = forcedMs >= 0 ? forcedMs : m_transitionMs;
    if (!forced) {
        if (const TransitionRule *rule = m_transitionTable.resolve(
                m_program, scene, sceneCameras(m_program, m_leavingCameras), sceneCameras(scene))) {
            id = rule->transition;
            ms = rule->ms;
        }
    }
    const TransitionRecord *record = findTransition(id);
    if (!record || record->kind == TransitionKind::Cut)
        return false;
    const QVariantMap &s = record->settings;
    out = ActiveTransition{};
    out.kind = record->kind;
    out.direction = direction_of(s);
    out.swipeIn = s.value(QStringLiteral("swipeIn")).toBool();
    out.color = std::uint32_t(QColor(text_of(s, "color", "#000000")).rgb() & 0xffffff);
    out.colorPoint = float(std::clamp(number_of(s, "colorPoint", 50) / 100.0, 0.0, 1.0));
    out.pattern = wipePatternIndex(text_of(s, "pattern", kDefaultWipePattern));
    out.softness = float(std::clamp(number_of(s, "softness", 3) / 100.0, 0.0, 1.0)); /* OBS: 0.03 */
    out.invert = s.value(QStringLiteral("invert")).toBool();
    using Fade = ActiveTransition::AudioFade;
    const QString fade = text_of(s, "audioFade", "");
    out.audioFade = fade == QLatin1String("fade_out_in") ? Fade::OutThenIn
                    : fade == QLatin1String("crossfade") ? Fade::Crossfade
                    : fade == QLatin1String("fade_cut")  ? Fade::OutThenCut
                    : fade == QLatin1String("cut_fade")  ? Fade::CutThenIn
                                                         : Fade::Own;
    if (record->kind != TransitionKind::Stinger)
        return ms > 0;

    /* The video says how long it is. */
    const auto media = engine() && record->media
                           ? std::dynamic_pointer_cast<MediaSource>(engine()->source(record->media))
                           : nullptr;
    const MediaSource::State state = media ? media->state() : MediaSource::State{};
    if (state.duration <= 0.0 || !state.hasVideo) {
        const_cast<EngineController *>(this)->setError(
            tr("%1: its video is not ready, so this was a cut.").arg(record->name));
        return false;
    }
    if (state.decoded >= 0.0 && state.decoded < 1.0) {
        const_cast<EngineController *>(this)->setError(
            tr("%1: its video is still loading into RAM (%2%), so this was a cut.")
                .arg(record->name)
                .arg(int(state.decoded * 100.0)));
        return false;
    }
    /* As OBS: the transition lasts the video and a quarter of a second
     * more; the point is a share of that, kept within 0.001 and 0.999. */
    const double point = number_of(s, "point", 500);
    const double duration = state.duration + 0.25;
    double share;
    if (text_of(s, "pointType", "ms") == QLatin1String("frame")) {
        const double fps = state.fps > 0.0 ? state.fps : double(m_canvas.fps);
        const double frames = std::max(1.0, std::round(state.duration * fps));
        share = point / frames;
    } else {
        share = point / 1000.0 / duration;
    }
    ms = int(std::lround(duration * 1000.0));
    out.media = record->media;
    out.point = float(std::clamp(share, 0.001, 0.999));
    out.videoEnd = float(state.duration / duration);
    out.audioIn = float(std::max(0.0, number_of(s, "audioInMs", 0)) / 1000.0 / duration);
    out.audioOut = float(std::max(0.0, number_of(s, "audioOutMs", 0)) / 1000.0 / duration);
    if (s.value(QStringLiteral("trackMatte")).toBool()) {
        const QString layout = text_of(s, "matteLayout", "horizontal");
        out.matte = layout == QLatin1String("vertical") ? ActiveTransition::Matte::Vertical
                    : layout == QLatin1String("mask")   ? ActiveTransition::Matte::Mask
                                                        : ActiveTransition::Matte::Horizontal;
        out.invertMatte = s.value(QStringLiteral("invertMatte")).toBool();
    }
    return ms > 0;
}

void EngineController::transitionTo(SceneId scene, bool animate, int forced, int forcedMs, bool manual)
{
    /* A scene that still waits for its camera's picture is not wanted now. */
    ++m_viewTickets[QStringLiteral("program")];
    /* A stinger cut off by another starts its video again. */
    const SourceId playing = m_transitionActive ? m_transition.media : 0;
    finishTransition(false);
    /* The same scene comes in when it does with other cameras. */
    if (scene == m_program && m_leavingCameras.empty())
        return;
    const SceneId from = m_program;
    ActiveTransition next;
    int ms = 0;
    const bool runs = animate && engine() && buildTransition(scene, forced, forcedMs, next, ms) &&
                      !(manual && next.kind == TransitionKind::Stinger);
    m_program = scene;
    if (const Scene *to = scene == from ? nullptr : findScene(scene))
        std::fprintf(stderr, "[scene] %.3f s: program is %s\n", flux::broadcaster::media::now_seconds(), to->name.c_str());
    if (const Scene *to = scene == from ? nullptr : findScene(scene))
        logEvent(QStringLiteral("scene\t%1\t%2")
                     .arg(QString::fromStdString(to->name),
                          QString::fromLatin1(transition_kind_id(runs ? next.kind : TransitionKind::Cut))));
    if (runs) {
        /* A title that is cued when it arrives, and is still on air from
         * earlier, plays out under the transition. */
        const std::set<SourceId> before = sceneSources(from);
        for (const SourceId id : sceneSources(scene)) {
            const SourceRecord *record = findSource(id);
            if (before.count(id) || !record || record->kind != SourceKind::Title)
                continue;
            const auto cued = record->settings.find("cueOnActive");
            if (cued == record->settings.end() || cued->second != "1")
                continue;
            const auto title = std::dynamic_pointer_cast<TitleSource>(engine()->source(id));
            if (title && title->cueStatus().active)
                title->uncue();
        }
        m_transition = next;
        m_transition.from = from;
        m_transition.startSeconds = engine()->clock();
        m_transition.durationSeconds = ms / 1000.0;
        m_transition.manual = manual ? 0.0 : -1.0;
        m_transitionActive = true;
        if (!manual)
            m_transitionTimer.start(ms + 50);
        if (playing && playing == next.media)
            if (const auto media = std::dynamic_pointer_cast<MediaSource>(engine()->source(playing)))
                media->restart();
        emit transitionChanged();
    }
    /* After the transition is set up: the keys fade in over it. */
    if (scene != from)
        applyGroupScenes(from, scene);
}

void EngineController::transitionWith(int transition, int ms)
{
    if (!m_studioMode || m_transitionActive ||
        deferChange(m_preview, [this, transition, ms] { transitionWith(transition, ms); }))
        return;
    const SceneId old = m_program;
    takePreviewCameras();
    transitionTo(m_preview, true, transition, ms);
    if (!m_transitionActive) { /* a cut */
        settleCameras();
        if (m_swapScenes && old != m_preview) {
            m_preview = old;
            m_selectedLayer = -1;
            emit selectionChanged();
        }
    } else if (m_swapScenes) {
        m_previewAfter = old;
    }
    commit();
}

/* ---- T-bar ---- */

double EngineController::tbar() const
{
    return m_transitionActive && m_transition.manual >= 0.0 ? m_transition.manual : 0.0;
}

void EngineController::setTbar(double value)
{
    value = std::clamp(value, 0.0, 1.0);
    if (!m_studioMode)
        return;
    if (!m_transitionActive) {
        if (value <= 0.0 || deferChange(m_preview, [] {}))
            return;
        const SceneId old = m_program;
        const bool cameras = !m_previewCameras.empty();
        takePreviewCameras();
        transitionTo(m_preview, true, 0, -1, true);
        if (!m_transitionActive) { /* a cut or a stinger: the bar does not drive them */
            settleCameras();
            if (cameras)
                commit();
            return;
        }
        if (m_swapScenes)
            m_previewAfter = old;
        m_transition.manual = value;
        commit();
        return;
    }
    if (m_transition.manual < 0.0)
        return;
    m_transition.manual = value;
    pushState();
    emit transitionChanged();
}

void EngineController::releaseTbar()
{
    if (!m_transitionActive || m_transition.manual < 0.0)
        return;
    if (m_transition.manual >= 0.98) {
        finishTransition();
        commit();
    } else if (m_transition.manual <= 0.02) {
        /* Back where it was. */
        const SceneId to = m_program;
        m_program = m_transition.from;
        m_transitionActive = false;
        m_previewAfter = 0;
        returnCameras();
        if (to != m_program)
            applyGroupScenes(to, m_program);
        emit transitionChanged();
        commit();
    }
}

/* ---- saved with the collection ---- */

void EngineController::saveTransitions(QJsonObject &root) const
{
    QJsonArray list;
    for (const TransitionRecord &record : m_transitions)
        list.append(QJsonObject{{QStringLiteral("id"), record.id},
                                {QStringLiteral("kind"), QString::fromLatin1(transition_kind_id(record.kind))},
                                {QStringLiteral("name"), record.name},
                                {QStringLiteral("settings"), QJsonObject::fromVariantMap(record.settings)}});
    QJsonArray quick;
    for (const QuickTransition &q : m_quick)
        quick.append(QJsonObject{{QStringLiteral("id"), q.id},
                                 {QStringLiteral("transition"), q.transition},
                                 {QStringLiteral("ms"), q.ms},
                                 {QStringLiteral("black"), q.black}});
    /* The scenes' own overrides stay where they were before the table. */
    QJsonObject scenes;
    QJsonArray rules;
    for (const auto &[key, rule] : m_transitionTable.rules) {
        if (!transitionRuleHolds(key))
            continue;
        const auto &[source, from, to] = key;
        QJsonObject saved{{QStringLiteral("transition"), rule.transition}, {QStringLiteral("ms"), rule.ms}};
        if (source == TransitionTable::kScenes && from.empty()) {
            scenes.insert(QString::fromStdString(to), saved);
            continue;
        }
        saved.insert(QStringLiteral("source"), qint64(source));
        saved.insert(QStringLiteral("from"), QString::fromStdString(from));
        saved.insert(QStringLiteral("to"), QString::fromStdString(to));
        rules.append(saved);
    }
    root.insert(QStringLiteral("transitions"), list);
    root.insert(QStringLiteral("transition"), m_currentTransition);
    root.insert(QStringLiteral("quickTransitions"), quick);
    root.insert(QStringLiteral("sceneTransitions"), scenes);
    root.insert(QStringLiteral("transitionTable"),
                QJsonObject{{QStringLiteral("enabled"), m_transitionTable.enabled}, {QStringLiteral("rules"), rules}});
}

/* After the sources, so that the stingers' videos take none of their ids. */
void EngineController::loadTransitions(const QJsonObject &root, const std::map<SourceId, SourceId> &remap)
{
    resetTransitions();
    for (const QJsonValue &value : root.value(QStringLiteral("transitions")).toArray()) {
        const QJsonObject object = value.toObject();
        TransitionRecord record;
        record.id = object.value(QStringLiteral("id")).toInt();
        if (record.id == kFade) /* always there: only its settings are read */
            for (TransitionRecord &own : m_transitions)
                if (own.id == kFade)
                    own.settings = object.value(QStringLiteral("settings")).toObject().toVariantMap();
        if (record.id <= kFade || findTransition(record.id) ||
            !transition_kind_from_id(object.value(QStringLiteral("kind")).toString().toStdString(), record.kind))
            continue;
        record.name = object.value(QStringLiteral("name")).toString();
        record.settings = object.value(QStringLiteral("settings")).toObject().toVariantMap();
        /* Up to 0.8.93 one duration, around the point: now one for each side. */
        if (const QVariant old = record.settings.take(QStringLiteral("audioMs")); old.toDouble() > 0)
            for (const QString &key : {QStringLiteral("audioInMs"), QStringLiteral("audioOutMs")})
                if (!record.settings.contains(key))
                    record.settings.insert(key, old);
        m_nextTransitionId = std::max(m_nextTransitionId, record.id + 1);
        m_transitions.push_back(record);
    }
    if (root.contains(QStringLiteral("transitions"))) {
        m_currentTransition = root.value(QStringLiteral("transition")).toInt(kFade);
    } else if (TransitionKind old; transition_kind_from_id(
                   root.value(QStringLiteral("transitionKind")).toString().toStdString(), old) &&
               old != TransitionKind::Cut && old != TransitionKind::Fade) {
        /* A collection from before the list: what it used becomes one of it. */
        m_currentTransition = m_nextTransitionId++;
        m_transitions.push_back({m_currentTransition, old, transitionKindLabel(old), {}});
    }
    if (!findTransition(m_currentTransition))
        m_currentTransition = kFade;
    if (root.contains(QStringLiteral("quickTransitions"))) {
        m_quick.clear();
        for (const QJsonValue &value : root.value(QStringLiteral("quickTransitions")).toArray()) {
            const QJsonObject object = value.toObject();
            const QuickTransition q{object.value(QStringLiteral("id")).toInt(),
                                    object.value(QStringLiteral("transition")).toInt(),
                                    object.value(QStringLiteral("ms")).toInt(300),
                                    object.value(QStringLiteral("black")).toBool()};
            if (q.id <= 0 || !findTransition(q.transition))
                continue;
            m_nextQuickId = std::max(m_nextQuickId, q.id + 1);
            m_quick.push_back(q);
        }
    }
    const QJsonObject scenes = root.value(QStringLiteral("sceneTransitions")).toObject();
    for (auto it = scenes.begin(); it != scenes.end(); ++it) {
        const SceneId scene = it.key().toULongLong();
        const QJsonObject object = it.value().toObject();
        const int transition = object.value(QStringLiteral("transition")).toInt();
        if (findScene(scene) && findTransition(transition))
            m_transitionTable.rules[{TransitionTable::kScenes, {}, TransitionTable::scene_name(scene)}] = {
                transition, object.value(QStringLiteral("ms")).toInt(300)};
    }
    const QJsonObject table = root.value(QStringLiteral("transitionTable")).toObject();
    m_transitionTable.enabled = table.value(QStringLiteral("enabled")).toBool(true);
    for (const QJsonValue &value : table.value(QStringLiteral("rules")).toArray()) {
        const QJsonObject object = value.toObject();
        SourceId source = SourceId(object.value(QStringLiteral("source")).toInteger());
        if (source) {
            const auto mapped = remap.find(source);
            if (mapped == remap.end())
                continue;
            source = mapped->second;
        }
        const TransitionTable::Key key{source,
                                       object.value(QStringLiteral("from")).toString().toStdString(),
                                       object.value(QStringLiteral("to")).toString().toStdString()};
        const int transition = object.value(QStringLiteral("transition")).toInt();
        if (std::get<1>(key) != std::get<2>(key) && transitionRuleHolds(key) && findTransition(transition))
            m_transitionTable.rules[key] = {transition,
                                            std::clamp(object.value(QStringLiteral("ms")).toInt(300), 50, 20000)};
    }
    for (TransitionRecord &record : m_transitions)
        openStinger(record);
    emit transitionsChanged();
    emit transitionTableChanged();
}

std::vector<SourceId> EngineController::stingerSources() const
{
    std::vector<SourceId> list;
    for (const TransitionRecord &record : m_transitions)
        if (record.media)
            list.push_back(record.media);
    return list;
}

/* For the mixer: heard while its transition runs, not listed there. */
void EngineController::addStingerAudio(std::vector<AudioSourceInfo> &list) const
{
    for (const TransitionRecord &record : m_transitions) {
        const std::shared_ptr<Source> source =
            record.media && engine() ? engine()->source(record.media) : nullptr;
        if (!source || !source->audio())
            continue;
        AudioSourceInfo info;
        info.id = record.media;
        info.name = tr("Stinger: %1").arg(record.name);
        info.kind = QString::fromLatin1(source_kind_id(SourceKind::Media));
        info.icon = QStringLiteral("transition");
        info.input = source->audio();
        info.presence = source->presence();
        info.volumeDb = std::clamp(number_of(record.settings, "volumeDb", 0), -96.0, 26.0);
        info.monitor = text_of(record.settings, "monitor", "off");
        info.monitorOn = text_of(record.settings, "monitorOn", "");
        info.mixerHidden = record.settings.value(QStringLiteral("mixerHidden")).toBool();
        list.push_back(std::move(info));
    }
}
