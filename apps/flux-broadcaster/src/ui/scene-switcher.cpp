#include "scene-switcher.h"

#include "engine-controller.h"
#include "output-controller.h"

#include <QDate>
#include <QDateTime>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTime>

#include <algorithm>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

QVariantMap option(const char *id, const QString &label)
{
    return {{QStringLiteral("id"), QLatin1String(id)}, {QStringLiteral("label"), label}};
}

int minutesOf(const QString &text, int fallback)
{
    const QTime time = QTime::fromString(text.trimmed(), QStringLiteral("H:mm"));
    return time.isValid() ? time.hour() * 60 + time.minute() : fallback;
}

QString textOf(const QVariantMap &map, const char *key, const QString &fallback = {})
{
    const QVariant value = map.value(QLatin1String(key));
    return value.isValid() ? value.toString() : fallback;
}

} // namespace

SceneSwitcher::SceneSwitcher(QObject *parent) : QObject(parent)
{
    load();
    m_timer.setInterval(250);
    connect(&m_timer, &QTimer::timeout, this, &SceneSwitcher::tick);
    if (EngineController *engine = EngineController::instance())
        connect(engine, &EngineController::switcherLoaded, this, [this] {
            m_runtime.clear();
            load();
        });
}

void SceneSwitcher::start()
{
    if (m_started)
        return;
    m_started = true;
    m_timer.start();
}

QVariantList SceneSwitcher::conditionTypes() const
{
    return {option("window", tr("Window in front")), option("time", tr("Time of day")),
            option("idle", tr("Computer idle")), option("scene", tr("Scene")),
            option("output", tr("Stream or recording")), option("media", tr("Media file"))};
}

QVariantList SceneSwitcher::actionTypes() const
{
    return {option("scene", tr("Switch scene")), option("output", tr("Stream or recording")),
            option("media", tr("Control a media file")), option("mute", tr("Mute or unmute a channel")),
            option("visible", tr("Show or hide a source")), option("wait", tr("Wait"))};
}

QVariantMap SceneSwitcher::newCondition(const QString &type) const
{
    QVariantMap c{{QStringLiteral("type"), type}, {QStringLiteral("not"), false}, {QStringLiteral("hold"), 0}};
    if (type == QLatin1String("window")) {
        c.insert(QStringLiteral("field"), QStringLiteral("title"));
        c.insert(QStringLiteral("text"), QString());
    } else if (type == QLatin1String("time")) {
        c.insert(QStringLiteral("from"), QStringLiteral("09:00"));
        c.insert(QStringLiteral("to"), QStringLiteral("17:00"));
        c.insert(QStringLiteral("days"), 127);
    } else if (type == QLatin1String("idle")) {
        c.insert(QStringLiteral("seconds"), 60);
    } else if (type == QLatin1String("scene")) {
        c.insert(QStringLiteral("where"), QStringLiteral("program"));
        c.insert(QStringLiteral("scene"), 0);
    } else if (type == QLatin1String("output")) {
        c.insert(QStringLiteral("output"), QStringLiteral("stream"));
        c.insert(QStringLiteral("on"), true);
    } else if (type == QLatin1String("media")) {
        c.insert(QStringLiteral("source"), 0);
        c.insert(QStringLiteral("state"), QStringLiteral("ended"));
    }
    return c;
}

QVariantMap SceneSwitcher::newAction(const QString &type) const
{
    QVariantMap a{{QStringLiteral("type"), type}};
    if (type == QLatin1String("scene")) {
        a.insert(QStringLiteral("scene"), 0);
        a.insert(QStringLiteral("target"), QStringLiteral("program"));
    } else if (type == QLatin1String("output")) {
        a.insert(QStringLiteral("output"), QStringLiteral("record"));
        a.insert(QStringLiteral("action"), QStringLiteral("start"));
    } else if (type == QLatin1String("media")) {
        a.insert(QStringLiteral("source"), 0);
        a.insert(QStringLiteral("action"), QStringLiteral("restart"));
    } else if (type == QLatin1String("mute")) {
        a.insert(QStringLiteral("channel"), QString());
        a.insert(QStringLiteral("state"), QStringLiteral("mute"));
    } else if (type == QLatin1String("visible")) {
        a.insert(QStringLiteral("scene"), 0);
        a.insert(QStringLiteral("source"), 0);
        a.insert(QStringLiteral("visible"), true);
    } else if (type == QLatin1String("wait")) {
        a.insert(QStringLiteral("seconds"), 5);
    }
    return a;
}

QVariantMap SceneSwitcher::foreground() const
{
#ifdef _WIN32
    HWND window = GetForegroundWindow();
    if (!window)
        return {};
    wchar_t title[512] = {};
    const int length = GetWindowTextW(window, title, 512);
    QString exe;
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    if (HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process)) {
        wchar_t path[1024] = {};
        DWORD size = 1024;
        if (QueryFullProcessImageNameW(handle, 0, path, &size))
            exe = QFileInfo(QString::fromWCharArray(path, int(size))).fileName();
        CloseHandle(handle);
    }
    return {{QStringLiteral("title"), QString::fromWCharArray(title, length)}, {QStringLiteral("exe"), exe}};
#else
    return {};
#endif
}

QVariantList SceneSwitcher::channelChoices() const
{
    QVariantList list;
    if (OutputController *outputs = OutputController::instance())
        for (const QVariant &channel : outputs->allChannels()) {
            const QVariantMap map = channel.toMap();
            list.append(QVariantMap{{QStringLiteral("id"), map.value(QStringLiteral("id"))},
                                    {QStringLiteral("name"), map.value(QStringLiteral("name"))}});
        }
    return list;
}

QVariantList SceneSwitcher::active() const
{
    QVariantList ids;
    for (const QVariant &macro : m_macros) {
        const int id = macro.toMap().value(QStringLiteral("id")).toInt();
        const auto found = m_runtime.constFind(id);
        if (found != m_runtime.constEnd() && found->state)
            ids.append(id);
    }
    return ids;
}

void SceneSwitcher::setEnabled(bool on)
{
    if (on == m_enabled)
        return;
    m_enabled = on;
    /* Switched on again, what is true then counts as new. */
    m_runtime.clear();
    emit enabledChanged();
    emit activeChanged();
    store();
}

int SceneSwitcher::indexOfMacro(int id) const
{
    for (int i = 0; i < m_macros.size(); ++i)
        if (m_macros[i].toMap().value(QStringLiteral("id")).toInt() == id)
            return i;
    return -1;
}

QVariantMap SceneSwitcher::macroById(int id) const
{
    const int at = indexOfMacro(id);
    return at < 0 ? QVariantMap{} : m_macros[at].toMap();
}

int SceneSwitcher::addMacro()
{
    const int id = m_nextId++;
    m_macros.append(QVariantMap{{QStringLiteral("id"), id},
                                {QStringLiteral("name"), tr("Macro %1").arg(id)},
                                {QStringLiteral("enabled"), true},
                                {QStringLiteral("logic"), QStringLiteral("all")},
                                {QStringLiteral("revert"), false},
                                {QStringLiteral("cooldown"), 0},
                                {QStringLiteral("conditions"), QVariantList{}},
                                {QStringLiteral("actions"), QVariantList{}}});
    emit macrosChanged();
    store();
    return id;
}

void SceneSwitcher::removeMacro(int id)
{
    const int at = indexOfMacro(id);
    if (at < 0)
        return;
    m_macros.removeAt(at);
    m_runtime.remove(id);
    emit macrosChanged();
    emit activeChanged();
    store();
}

int SceneSwitcher::duplicateMacro(int id)
{
    const int at = indexOfMacro(id);
    if (at < 0)
        return 0;
    QVariantMap copy = m_macros[at].toMap();
    const int fresh = m_nextId++;
    copy.insert(QStringLiteral("id"), fresh);
    copy.insert(QStringLiteral("name"), tr("%1 copy").arg(copy.value(QStringLiteral("name")).toString()));
    m_macros.insert(at + 1, copy);
    emit macrosChanged();
    store();
    return fresh;
}

void SceneSwitcher::moveMacro(int id, int by)
{
    const int at = indexOfMacro(id);
    const int to = at + by;
    if (at < 0 || to < 0 || to >= m_macros.size())
        return;
    m_macros.move(at, to);
    emit macrosChanged();
    store();
}

void SceneSwitcher::setMacro(int id, const QVariantMap &macro)
{
    const int at = indexOfMacro(id);
    if (at < 0)
        return;
    QVariantMap next = macro;
    next.insert(QStringLiteral("id"), id);
    m_macros[at] = next;
    /* Edited: it looks at its conditions anew, and a wait or a pending
     * return is dropped. */
    m_runtime.remove(id);
    emit macrosChanged();
    emit activeChanged();
    store();
}

void SceneSwitcher::runMacro(int id)
{
    const QVariantMap macro = macroById(id);
    if (macro.isEmpty())
        return;
    Runtime &runtime = m_runtime[id];
    fire(macro, runtime, QDateTime::currentMSecsSinceEpoch());
    m_lastRun = tr("%1 · run by hand").arg(macro.value(QStringLiteral("name")).toString());
    emit activeChanged();
}

void SceneSwitcher::load()
{
    EngineController *engine = EngineController::instance();
    const QJsonObject data = engine ? engine->switcherData() : QJsonObject{};
    m_enabled = data.value(QStringLiteral("enabled")).toBool(true);
    m_macros.clear();
    int highest = 0;
    for (const QJsonValue &value : data.value(QStringLiteral("macros")).toArray()) {
        QVariantMap macro = value.toObject().toVariantMap();
        const int id = macro.value(QStringLiteral("id")).toInt();
        if (id <= 0)
            continue;
        macro.insert(QStringLiteral("id"), id);
        highest = std::max(highest, id);
        m_macros.append(macro);
    }
    m_nextId = std::max(data.value(QStringLiteral("nextId")).toInt(1), highest + 1);
    emit enabledChanged();
    emit macrosChanged();
    emit activeChanged();
}

void SceneSwitcher::store()
{
    EngineController *engine = EngineController::instance();
    if (!engine)
        return;
    QJsonArray macros;
    for (const QVariant &macro : m_macros)
        macros.append(QJsonObject::fromVariantMap(macro.toMap()));
    engine->setSwitcherData(QJsonObject{{QStringLiteral("enabled"), m_enabled},
                                        {QStringLiteral("nextId"), m_nextId},
                                        {QStringLiteral("macros"), macros}});
}

bool SceneSwitcher::condition(const QVariantMap &c, int index, Runtime &runtime, qint64 now)
{
    const QString type = textOf(c, "type");
    EngineController *engine = EngineController::instance();
    OutputController *outputs = OutputController::instance();
    bool value = false;
    if (type == QLatin1String("window")) {
        const QString pattern = textOf(c, "text");
        if (!pattern.isEmpty()) {
            const QRegularExpression regex(pattern, QRegularExpression::CaseInsensitiveOption);
            const QString subject = m_front.value(textOf(c, "field", QStringLiteral("title")) == QLatin1String("exe")
                                                      ? QStringLiteral("exe")
                                                      : QStringLiteral("title")).toString();
            value = regex.isValid() && regex.match(subject).hasMatch();
        }
    } else if (type == QLatin1String("time")) {
        const QTime clock = QTime::currentTime();
        const int minute = clock.hour() * 60 + clock.minute();
        const int from = minutesOf(textOf(c, "from"), 0), to = minutesOf(textOf(c, "to"), 24 * 60);
        const int days = c.value(QStringLiteral("days"), 127).toInt();
        /* Monday is bit 0. A range past midnight belongs to the day it began. */
        int day = QDate::currentDate().dayOfWeek() - 1;
        bool inside;
        if (from <= to) {
            inside = minute >= from && minute < to;
        } else {
            inside = minute >= from || minute < to;
            if (inside && minute < to)
                day = (day + 6) % 7;
        }
        value = inside && (days & (1 << day));
    } else if (type == QLatin1String("idle")) {
#ifdef _WIN32
        LASTINPUTINFO input{sizeof input, 0};
        if (GetLastInputInfo(&input)) {
            const DWORD idle = GetTickCount() - input.dwTime;
            value = idle >= DWORD(std::max(0.0, c.value(QStringLiteral("seconds")).toDouble()) * 1000.0);
        }
#endif
    } else if (type == QLatin1String("scene")) {
        if (engine) {
            const int scene = c.value(QStringLiteral("scene")).toInt();
            const int shown = textOf(c, "where") == QLatin1String("preview") ? engine->previewSceneId()
                                                                              : engine->programSceneId();
            value = scene > 0 && shown == scene;
        }
    } else if (type == QLatin1String("output")) {
        if (outputs)
            value = (textOf(c, "output") == QLatin1String("record") ? outputs->recording() : outputs->streaming()) ==
                    c.value(QStringLiteral("on"), true).toBool();
    } else if (type == QLatin1String("media")) {
        if (engine) {
            const int source = c.value(QStringLiteral("source")).toInt();
            const QVariantMap state = engine->mediaState(source);
            if (!state.isEmpty()) {
                const QString wanted = textOf(c, "state", QStringLiteral("ended"));
                const bool ended = state.value(QStringLiteral("ended")).toBool();
                const bool paused = state.value(QStringLiteral("paused")).toBool();
                value = wanted == QLatin1String("ended")    ? ended
                        : wanted == QLatin1String("paused") ? paused && !ended
                                                            : !paused && !ended;
            }
        }
    }
    if (c.value(QStringLiteral("not")).toBool())
        value = !value;
    /* True for a while. */
    const double hold = c.value(QStringLiteral("hold")).toDouble();
    if (hold > 0 && type != QLatin1String("idle")) {
        if (!value) {
            runtime.since.remove(index);
        } else {
            const qint64 since = runtime.since.value(index, now);
            runtime.since.insert(index, since);
            value = now - since >= qint64(hold * 1000.0);
        }
    }
    return value;
}

bool SceneSwitcher::evaluate(const QVariantMap &macro, Runtime &runtime, qint64 now)
{
    const QVariantList conditions = macro.value(QStringLiteral("conditions")).toList();
    if (conditions.isEmpty())
        return false;
    const bool any = textOf(macro, "logic") == QLatin1String("any");
    bool result = !any;
    for (int i = 0; i < conditions.size(); ++i) {
        /* Every one is looked at, so that the holds count together. */
        const bool value = condition(conditions[i].toMap(), i, runtime, now);
        result = any ? (result || value) : (result && value);
    }
    return result;
}

void SceneSwitcher::goToScene(int scene, Runtime *runtime)
{
    EngineController *engine = EngineController::instance();
    if (!engine || scene <= 0 || engine->programSceneId() == scene)
        return;
    if (runtime)
        runtime->takenScene = scene;
    engine->activateSceneById(scene);
    /* Studio mode: the scene is in the preview; take it to the program. */
    if (engine->studioMode())
        engine->transition();
}

void SceneSwitcher::perform(const QVariantMap &a, Runtime &runtime)
{
    EngineController *engine = EngineController::instance();
    OutputController *outputs = OutputController::instance();
    const QString type = textOf(a, "type");
    if (type == QLatin1String("scene")) {
        const int scene = a.value(QStringLiteral("scene")).toInt();
        if (textOf(a, "target") == QLatin1String("preview")) {
            if (engine && engine->studioMode())
                engine->activateSceneById(scene);
        } else {
            goToScene(scene, &runtime);
        }
    } else if (type == QLatin1String("output") && outputs) {
        const QString kind = textOf(a, "output") == QLatin1String("record") ? QStringLiteral("record")
                                                                            : QStringLiteral("stream");
        const bool running = kind == QLatin1String("record") ? outputs->recording() : outputs->streaming();
        const QString action = textOf(a, "action", QStringLiteral("start"));
        if (action == QLatin1String("toggle") || (action == QLatin1String("start")) != running)
            outputs->toggleKind(kind);
    } else if (type == QLatin1String("media") && engine) {
        engine->mediaControl(a.value(QStringLiteral("source")).toInt(), textOf(a, "action", QStringLiteral("restart")));
    } else if (type == QLatin1String("mute") && outputs) {
        const QString id = textOf(a, "channel");
        const QString state = textOf(a, "state", QStringLiteral("mute"));
        bool muted = state == QLatin1String("mute");
        if (state == QLatin1String("toggle"))
            for (const QVariant &channel : outputs->allChannels())
                if (channel.toMap().value(QStringLiteral("id")).toString() == id)
                    muted = !channel.toMap().value(QStringLiteral("muted")).toBool();
        if (!id.isEmpty())
            outputs->setChannelMuted(id, muted);
    } else if (type == QLatin1String("visible") && engine) {
        engine->setSceneItemVisible(a.value(QStringLiteral("scene")).toInt(), a.value(QStringLiteral("source")).toInt(),
                                    a.value(QStringLiteral("visible"), true).toBool());
    }
}

void SceneSwitcher::runScript(Runtime &runtime, qint64 now)
{
    while (!runtime.script.isEmpty() && now >= runtime.resumeAt) {
        const QVariantMap action = runtime.script.takeFirst().toMap();
        if (textOf(action, "type") == QLatin1String("wait")) {
            runtime.resumeAt = now + qint64(std::max(0.0, action.value(QStringLiteral("seconds")).toDouble()) * 1000.0);
            return;
        }
        perform(action, runtime);
    }
}

void SceneSwitcher::fire(const QVariantMap &macro, Runtime &runtime, qint64 now)
{
    EngineController *engine = EngineController::instance();
    runtime.lastRun = now;
    runtime.returnTo = engine ? engine->programSceneId() : 0;
    runtime.takenScene = 0;
    runtime.script = macro.value(QStringLiteral("actions")).toList();
    runtime.resumeAt = 0;
    m_lastRun = tr("%1 · %2").arg(macro.value(QStringLiteral("name")).toString(),
                                  QTime::currentTime().toString(QStringLiteral("HH:mm:ss")));
    runScript(runtime, now);
}

void SceneSwitcher::tick()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (!m_enabled || m_macros.isEmpty())
        return;
    m_front = foreground();
    bool changed = false;
    for (const QVariant &entry : std::as_const(m_macros)) {
        const QVariantMap macro = entry.toMap();
        const int id = macro.value(QStringLiteral("id")).toInt();
        Runtime &runtime = m_runtime[id];
        if (!macro.value(QStringLiteral("enabled"), true).toBool()) {
            if (runtime.state)
                changed = true;
            runtime = Runtime{};
            continue;
        }
        runScript(runtime, now);
        const bool state = evaluate(macro, runtime, now);
        const bool first = !runtime.seen;
        runtime.seen = true;
        if (state == runtime.state && !first)
            continue;
        const bool before = runtime.state;
        runtime.state = state;
        if (state != before)
            changed = true;
        if (state && !before) {
            const qint64 cooldown = qint64(std::max(0.0, macro.value(QStringLiteral("cooldown")).toDouble()) * 1000.0);
            if (runtime.lastRun == 0 || now - runtime.lastRun >= cooldown) {
                fire(macro, runtime, now);
                changed = true;
            }
        } else if (!state && before) {
            /* Switch back, if the program is still where this macro put it. */
            EngineController *engine = EngineController::instance();
            if (macro.value(QStringLiteral("revert")).toBool() && engine && runtime.takenScene > 0 &&
                runtime.returnTo > 0 && engine->programSceneId() == runtime.takenScene) {
                goToScene(runtime.returnTo, nullptr);
                m_lastRun = tr("%1 · switched back").arg(macro.value(QStringLiteral("name")).toString());
                changed = true;
            }
            runtime.script.clear();
        }
    }
    if (changed)
        emit activeChanged();
}
