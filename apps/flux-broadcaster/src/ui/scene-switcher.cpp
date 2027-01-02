#include "scene-switcher.h"

#include "engine-controller.h"
#include "output-controller.h"

#include "engine/plugins/plugin-manager.h"

#include <QClipboard>
#include <QCursor>
#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <QLocale>
#include <QMimeData>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QScreen>
#include <QTime>
#include <QUrl>

#include <algorithm>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>
#endif

namespace {

QVariantMap option(const char *id, const QString &label, const QString &icon = {})
{
    return {{QStringLiteral("id"), QLatin1String(id)}, {QStringLiteral("label"), label}, {QStringLiteral("icon"), icon}};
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

double numberOf(const QVariantMap &map, const char *key, double fallback = 0)
{
    const QVariant value = map.value(QLatin1String(key));
    return value.isValid() ? value.toDouble() : fallback;
}

int idOf(const QVariantMap &map, const char *key)
{
    return map.value(QLatin1String(key)).toInt();
}

/* ---- the controls of a condition or an action ---- */

QVariantMap pick(const QVariant &value, const QString &label)
{
    return {{QStringLiteral("id"), value.toString()}, {QStringLiteral("value"), value},
            {QStringLiteral("label"), label}};
}

QVariantMap field(const char *key, const char *kind, const QVariant &def, int width = 130,
                  const QString &label = {})
{
    return {{QStringLiteral("key"), QLatin1String(key)}, {QStringLiteral("kind"), QLatin1String(kind)},
            {QStringLiteral("def"), def},                {QStringLiteral("width"), width},
            {QStringLiteral("label"), label}};
}

QVariantMap choice(const char *key, const QVariantList &options, const QVariant &def, int width = 130,
                   const QString &missing = {}, const QString &label = {})
{
    QVariantMap f = field(key, "choice", def, width, label);
    f.insert(QStringLiteral("options"), options);
    f.insert(QStringLiteral("missing"), missing);
    static const QHash<QString, QString> icons{{QStringLiteral("scene"), QStringLiteral("scene")},
                                               {QStringLiteral("camera"), QStringLiteral("source-camera")},
                                               {QStringLiteral("transition"), QStringLiteral("transition")},
                                               {QStringLiteral("set"), QStringLiteral("source-virtual-set")},
                                               {QStringLiteral("graphic"), QStringLiteral("source-title")}};
    f.insert(QStringLiteral("icon"), icons.value(f.value(QStringLiteral("key")).toString()));
    return f;
}

QVariantMap number(const char *key, double def, const QString &suffix = {}, const QString &label = {},
                   double from = 0, double to = 1e9)
{
    QVariantMap f = field(key, "number", def, 90, label);
    f.insert(QStringLiteral("suffix"), suffix);
    f.insert(QStringLiteral("from"), from);
    f.insert(QStringLiteral("to"), to);
    return f;
}

QVariantMap words(const char *key, const QString &placeholder, int width = 220, const QString &def = {},
                  const QString &label = {})
{
    QVariantMap f = field(key, "text", def, width, label);
    f.insert(QStringLiteral("placeholder"), placeholder);
    return f;
}

/* A line under the controls that says what the action does, or (warning)
 * why it would do nothing. */
QVariantMap note(const QString &text, bool warning = false)
{
    QVariantMap f = field("", "note", {}, 0, text);
    f.insert(QStringLiteral("warning"), warning);
    return f;
}

/* Each field of a camera's framing keeps its own number, so that another one
 * chosen does not take over a value of other units. */
QByteArray framingKey(bool by, const QString &field)
{
    return (by ? "by_" : "to_") + field.toLatin1();
}

/* How a picture stands in a Virtual Set: the source's "<place><id>". */
struct PlaceField {
    const char *id;
    double from, to, base;
    const char *unit;
};
const PlaceField &placeField(const QString &id)
{
    static constexpr PlaceField fields[] = {{"Size", 40, 200, 100, "%"},
                                            {"X", -2, 2, 0, "m"},
                                            {"Y", -1, 1, 0, "m"},
                                            {"Brightness", 50, 150, 100, "%"},
                                            {"Warmth", -100, 100, 0, ""}};
    for (const PlaceField &field : fields)
        if (id == QLatin1String(field.id))
            return field;
    return fields[0];
}

/* Up to 2027 - v0.8.80 one action, "camera", did all that the "set..." ones
 * do: a macro from then has the same effect, in their words. */
QVariantList modernActions(QVariantMap a)
{
    if (a.value(QStringLiteral("type")).toString() != QLatin1String("camera"))
        return {a};
    QVariantList before;
    const QString action = a.value(QStringLiteral("action"), QStringLiteral("restart")).toString();
    const auto become = [&a](const char *type) { a.insert(QStringLiteral("type"), QLatin1String(type)); };
    if (action == QLatin1String("select") || action == QLatin1String("scene")) {
        become("setcamera");
        a.insert(QStringLiteral("where"), action == QLatin1String("scene")
                                              ? action
                                              : a.value(QStringLiteral("target"), QStringLiteral("program")).toString());
        a.remove(QStringLiteral("target"));
        if (!a.contains(QStringLiteral("camera")))
            a.insert(QStringLiteral("camera"), QString());
    } else if (action == QLatin1String("mode") || action == QLatin1String("speed")) {
        become("setmotion");
        a.insert(QStringLiteral("what"), action);
        if (action == QLatin1String("speed"))
            a.insert(QStringLiteral("speed"), a.value(QStringLiteral("value"), 100));
        else /* it set the direction too: an action of its own now */
            before.append(QVariantMap{{QStringLiteral("type"), QStringLiteral("setmotion")},
                                      {QStringLiteral("source"), a.value(QStringLiteral("source"))},
                                      {QStringLiteral("camera"), a.value(QStringLiteral("camera"), QString())},
                                      {QStringLiteral("what"), QStringLiteral("reverse")},
                                      {QStringLiteral("reverse"), a.value(QStringLiteral("reverse")).toBool()
                                                                      ? QStringLiteral("backwards")
                                                                      : QStringLiteral("forwards")}});
        a.remove(QStringLiteral("reverse"));
    } else if (action == QLatin1String("set") || action == QLatin1String("add") || action == QLatin1String("unadjust")) {
        const QString field = a.value(QStringLiteral("field"), QStringLiteral("blur")).toString();
        become("setframing");
        a.insert(QStringLiteral("how"), action == QLatin1String("unadjust") ? QStringLiteral("reset") : action);
        a.insert(QStringLiteral("field"), field);
        a.insert(QString::fromLatin1(framingKey(action == QLatin1String("add"), field)), a.value(QStringLiteral("value"), 0));
    } else {
        become("setmove");
        return {a};
    }
    a.remove(QStringLiteral("action"));
    a.remove(QStringLiteral("value"));
    before.append(a);
    return before;
}

/* [{id, name}] (or with another key for the id) as a choice's options. */
QVariantList named(const QVariantList &list, const char *idKey, const char *nameKey = "name")
{
    QVariantList options;
    for (const QVariant &entry : list) {
        const QVariantMap map = entry.toMap();
        const QVariant id = map.value(QLatin1String(idKey));
        options.append(pick(id.typeId() == QMetaType::QString && id.toString().toInt() > 0
                                ? QVariant(id.toString().toInt())
                                : id,
                            map.value(QLatin1String(nameKey)).toString()));
    }
    return options;
}

/* ---- the types of plugins ---- */

using flux::broadcaster::engine::PluginManager;

bool ofPlugin(const QString &type)
{
    return type.startsWith(QLatin1String("plugin:"));
}
std::string pluginOf(const QString &type)
{
    return type.mid(7).section(QLatin1Char('/'), 0, 0).toStdString();
}
std::string idInPlugin(const QString &type)
{
    return type.mid(7).section(QLatin1Char('/'), 1).toStdString();
}

/* What the user chose, as the plugin gets it: without the macro's own keys. */
flux::broadcaster::engine::SourceSettings pluginSettings(const QVariantMap &entry)
{
    flux::broadcaster::engine::SourceSettings settings;
    for (auto it = entry.begin(); it != entry.end(); ++it)
        if (it.key() != QLatin1String("type") && it.key() != QLatin1String("not") && it.key() != QLatin1String("hold"))
            settings[it.key().toStdString()] =
                it.value().typeId() == QMetaType::Bool ? (it.value().toBool() ? "1" : "0") : it.value().toString().toStdString();
    return settings;
}

QVariantList pluginTypes(bool action)
{
    QVariantList list;
    const EngineController *engine = EngineController::instance();
    for (const auto &automation : PluginManager::instance().automations())
        if (automation.action == action)
            list.append(option(("plugin:" + automation.plugin + "/" + automation.id).c_str(),
                               QString::fromStdString(automation.label),
                               engine ? engine->pluginIcon(QString::fromStdString(automation.plugin)) : QString()));
    return list;
}

} // namespace

SceneSwitcher *SceneSwitcher::s_instance = nullptr;

SceneSwitcher::~SceneSwitcher()
{
    if (s_instance == this)
        s_instance = nullptr;
}

SceneSwitcher::SceneSwitcher(QObject *parent) : QObject(parent)
{
    s_instance = this;
    load();
    m_timer.setInterval(250);
    connect(&m_timer, &QTimer::timeout, this, &SceneSwitcher::tick);
    m_fadeTimer.setInterval(40);
    connect(&m_fadeTimer, &QTimer::timeout, this, &SceneSwitcher::fadeStep);
    if (EngineController *engine = EngineController::instance())
        connect(engine, &EngineController::switcherLoaded, this, [this] {
            m_runtime.clear();
            m_fades.clear();
            m_variables.clear();
            m_scene = m_sceneBefore = 0;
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
    return QVariantList{option("window", tr("Window in front")), option("process", tr("Program running")),
            option("time", tr("Time of day")),       option("date", tr("Date")),
            option("timer", tr("Timer")),            option("idle", tr("Computer idle")),
            option("cursor", tr("Mouse")),           option("display", tr("Displays")),
            option("clipboard", tr("Clipboard")),    option("file", tr("File")),
            option("folder", tr("Folder")),          option("scene", tr("Scene")),
            option("transition", tr("Transition")),  option("studio", tr("Studio mode")),
            option("source", tr("Source on screen")), option("item", tr("Source visibility")),
            option("filter", tr("Filter")),          option("media", tr("Media, slideshow or playlist")),
            option("audio", tr("Audio channel")),    option("output", tr("Stream, recording or replay")),
            option("key", tr("Downstream keyer")),   option("graphic", tr("Graphic on air")),
            option("camera", tr("Virtual set: camera"), QStringLiteral("source-virtual-set")),
            option("stats", tr("Performance")),      option("macro", tr("Another macro")),
            option("variable", tr("Variable"))} + pluginTypes(false);
}

QVariantList SceneSwitcher::actionTypes() const
{
    return QVariantList{option("scene", tr("Switch scene")),         option("transition", tr("Transition in use")),
            option("studio", tr("Studio mode")),         option("visible", tr("Show or hide a source")),
            option("lock", tr("Lock a source")),         option("filter", tr("Filter")),
            option("source", tr("Source")),              option("media", tr("Media, slideshow or playlist")),
            option("mute", tr("Mute or unmute a channel")), option("volume", tr("Channel volume")),
            option("offset", tr("Channel sync offset")),  option("output", tr("Stream, recording or replay")),
            option("replaysave", tr("Save the replay")),  option("key", tr("Downstream keyer")),
            option("graphic", tr("Graphic")),            option("setcamera", tr("Virtual set: change camera"), QStringLiteral("source-virtual-set")),
            option("setmove", tr("Virtual set: move the camera"), QStringLiteral("source-virtual-set")),
            option("setmotion", tr("Virtual set: movement settings"), QStringLiteral("source-virtual-set")),
            option("setframing", tr("Virtual set: framing and lens"), QStringLiteral("source-virtual-set")),
            option("setcontent", tr("Virtual set: pictures and set"), QStringLiteral("source-virtual-set")),
            option("run", tr("Run a program")),
            option("http", tr("Web request")),           option("file", tr("Write a file")),
            option("clipboard", tr("Copy to clipboard")), option("log", tr("Write to the live log")),
            option("variable", tr("Set a variable")),    option("macro", tr("Another macro")),
            option("wait", tr("Wait"))} + pluginTypes(true);
}

QVariantList SceneSwitcher::fields(const QString &list, const QVariantMap &e) const
{
    EngineController *engine = EngineController::instance();
    OutputController *outputs = OutputController::instance();
    const bool acting = list == QLatin1String("actions");
    const QString type = textOf(e, "type");

    if (ofPlugin(type)) {
        PluginManager &plugins = PluginManager::instance();
        const std::string plugin = pluginOf(type), id = idInPlugin(type);
        if (!plugins.hasAutomation(plugin, id, acting))
            return {note(tr("The plugin %1 is not installed or is turned off: this does nothing.")
                             .arg(QString::fromStdString(plugin)), true)};
        QVariantList list;
        for (const auto &given : plugins.describeAutomation(plugin, id, acting, pluginSettings(e))) {
            const QByteArray key = QByteArray::fromStdString(given.key);
            const QString label = QString::fromStdString(given.label), value = QString::fromStdString(given.value);
            if (given.type == FLUX_FIELD_NOTE) {
                list << note(label);
            } else if (key.isEmpty() || key == "type" || key == "not" || key == "hold") {
                continue; /* the macro's own */
            } else if (given.type == FLUX_FIELD_CHOICE) {
                QVariantList options;
                for (const auto &[id, name] : given.choices)
                    options << pick(QString::fromStdString(id), QString::fromStdString(name));
                list << choice(key.constData(), options, value, 190, QString::fromStdString(given.placeholder), label);
            } else if (given.type == FLUX_FIELD_TOGGLE) {
                list << choice(key.constData(), {pick(QStringLiteral("1"), tr("Yes")), pick(QStringLiteral("0"), tr("No"))},
                               value, 90, {}, label);
            } else if (given.type == FLUX_FIELD_NUMBER) {
                list << number(key.constData(), value.toDouble(), QString::fromStdString(given.placeholder), label);
            } else if (given.type == FLUX_FIELD_COLOR) {
                list << field(key.constData(), "color", value, 60, label);
            } else if (given.type == FLUX_FIELD_TEXT) {
                list << words(key.constData(), QString::fromStdString(given.placeholder), 220, value, label);
            }
        }
        return list;
    }

    const QVariantMap targets = engine ? engine->hotkeyTargets() : QVariantMap{};
    const QVariantList sceneList = targets.value(QStringLiteral("scenes")).toList();
    const auto scenes = [&] { return named(sceneList, "id"); };
    const auto items = [&](int scene) {
        for (const QVariant &entry : sceneList)
            if (entry.toMap().value(QStringLiteral("id")).toInt() == scene)
                return named(entry.toMap().value(QStringLiteral("items")).toList(), "source");
        return QVariantList{};
    };
    const auto sources = [&] { return engine ? named(engine->sourceList(), "source") : QVariantList{}; };
    const auto media = [&] { return named(targets.value(QStringLiteral("media")).toList(), "source"); };
    const auto channels = [&] {
        QVariantList options;
        if (outputs)
            for (const QVariant &channel : outputs->allChannels())
                options.append(pick(channel.toMap().value(QStringLiteral("id")).toString(),
                                    channel.toMap().value(QStringLiteral("name")).toString()));
        return options;
    };
    const auto filtersOf = [&](int source) {
        QVariantList options;
        if (engine && source > 0)
            for (const char *kind : {"video", "audio"})
                for (const QVariant &filter :
                     engine->filters(QStringLiteral("%1:%2").arg(QLatin1String(kind)).arg(source))) {
                    const QString name = filter.toMap().value(QStringLiteral("name")).toString();
                    options.append(pick(name, name));
                }
        return options;
    };
    const auto macros = [&] { return named(m_macros, "id"); };
    /* The sources with cameras, and the cameras of the chosen one. */
    const auto sets = [&] {
        QVariantList options;
        int last = 0;
        if (engine)
            for (const QVariant &entry : engine->cameras()) {
                const QVariantMap camera = entry.toMap();
                const int source = camera.value(QStringLiteral("source")).toInt();
                if (source != std::exchange(last, source))
                    options.append(pick(source, camera.value(QStringLiteral("sourceName")).toString()));
            }
        return options;
    };
    const auto camerasOf = [&](int source, const QString &own) {
        QVariantList options;
        if (!own.isEmpty())
            options.append(pick(QString(), own));
        if (engine)
            for (const QVariant &entry : engine->cameras()) {
                const QVariantMap camera = entry.toMap();
                if (camera.value(QStringLiteral("source")).toInt() == source)
                    options.append(pick(camera.value(QStringLiteral("camera")).toString(),
                                        camera.value(QStringLiteral("name")).toString()));
            }
        return options;
    };
    const auto transitions = [&](const QString &usual) {
        QVariantList options{pick(0, usual)};
        if (engine)
            options += named(engine->transitions(), "id");
        return options;
    };
    const QVariantList onOff{pick(true, tr("is on")), pick(false, tr("is off"))};
    const QVariantList compare{pick(QStringLiteral("above"), tr("above")), pick(QStringLiteral("below"), tr("below"))};
    const QVariantList outputKinds{pick(QStringLiteral("stream"), tr("Streaming")),
                                   pick(QStringLiteral("record"), tr("Recording")),
                                   pick(QStringLiteral("replay"), tr("Replay buffer"))};
    const auto switching = [&](const QString &first, const char *a, const QString &second, const char *b) {
        return QVariantList{pick(QLatin1String(a), first), pick(QLatin1String(b), second),
                            pick(QStringLiteral("toggle"), tr("Toggle"))};
    };

    QVariantList f;
    if (!acting) {
        if (type == QLatin1String("window")) {
            f << choice("field", {pick(QStringLiteral("title"), tr("Title matches")),
                                  pick(QStringLiteral("exe"), tr("Program matches"))}, QStringLiteral("title"))
              << words("text", textOf(e, "field") == QLatin1String("exe")
                                   ? tr("game.exe") : tr("Part of the title (a regular expression)"), 240)
              << field("text", "front", QString());
        } else if (type == QLatin1String("process")) {
            f << words("name", tr("game.exe (a regular expression)"))
              << choice("state", {pick(QStringLiteral("running"), tr("is running")),
                                  pick(QStringLiteral("focused"), tr("is in front"))}, QStringLiteral("running"));
        } else if (type == QLatin1String("time")) {
            f << words("from", {}, 70, QStringLiteral("09:00"))
              << words("to", {}, 70, QStringLiteral("17:00"), tr("to"))
              << field("days", "days", 127);
        } else if (type == QLatin1String("date")) {
            const QString mode = textOf(e, "mode", QStringLiteral("on"));
            const QString today = QDate::currentDate().toString(Qt::ISODate);
            f << choice("mode", {pick(QStringLiteral("on"), tr("is")), pick(QStringLiteral("before"), tr("is before")),
                                 pick(QStringLiteral("after"), tr("is after")),
                                 pick(QStringLiteral("between"), tr("is between"))}, QStringLiteral("on"))
              << words("date", tr("YYYY-MM-DD"), 110, today);
            if (mode == QLatin1String("between"))
                f << words("until", tr("YYYY-MM-DD"), 110, today, tr("and"));
            f << choice("yearly", {pick(false, tr("that year")), pick(true, tr("every year"))}, false);
        } else if (type == QLatin1String("timer")) {
            f << number("seconds", 60, QStringLiteral("s"), tr("every"), 1)
              << number("upTo", 0, QStringLiteral("s"), tr("or at random up to"));
        } else if (type == QLatin1String("idle")) {
            f << number("seconds", 60, QStringLiteral("s"), tr("no keyboard or mouse for"), 1);
        } else if (type == QLatin1String("cursor")) {
            const QString mode = textOf(e, "mode", QStringLiteral("region"));
            f << choice("mode", {pick(QStringLiteral("region"), tr("is in the area")),
                                 pick(QStringLiteral("button"), tr("button is held"))}, QStringLiteral("region"));
            if (mode == QLatin1String("button"))
                f << choice("button", {pick(QStringLiteral("left"), tr("Left")),
                                       pick(QStringLiteral("middle"), tr("Middle")),
                                       pick(QStringLiteral("right"), tr("Right"))}, QStringLiteral("left"));
            else
                f << number("x", 0, {}, tr("x"), -1e5) << number("y", 0, {}, tr("y"), -1e5)
                  << number("width", 200, {}, tr("width"), 1) << number("height", 200, {}, tr("height"), 1);
        } else if (type == QLatin1String("display")) {
            const QString what = textOf(e, "what", QStringLiteral("count"));
            f << choice("what", {pick(QStringLiteral("count"), tr("number of displays is")),
                                 pick(QStringLiteral("name"), tr("a display is named")),
                                 pick(QStringLiteral("width"), tr("main display's width is")),
                                 pick(QStringLiteral("height"), tr("main display's height is"))},
                        QStringLiteral("count"), 200);
            if (what == QLatin1String("name"))
                f << words("name", tr("Part of the name (a regular expression)"));
            else
                f << number("value", what == QLatin1String("count") ? 1 : what == QLatin1String("width") ? 1920 : 1080);
        } else if (type == QLatin1String("clipboard")) {
            const QString what = textOf(e, "what", QStringLiteral("text"));
            f << choice("what", {pick(QStringLiteral("text"), tr("text matches")),
                                 pick(QStringLiteral("image"), tr("holds a picture")),
                                 pick(QStringLiteral("url"), tr("holds a link")),
                                 pick(QStringLiteral("changed"), tr("changed"))}, QStringLiteral("text"), 160);
            if (what == QLatin1String("text"))
                f << words("text", tr("A regular expression"));
        } else if (type == QLatin1String("file")) {
            const QString what = textOf(e, "what", QStringLiteral("exists"));
            f << words("path", tr("File path"), 280)
              << choice("what", {pick(QStringLiteral("exists"), tr("exists")),
                                 pick(QStringLiteral("contains"), tr("contains")),
                                 pick(QStringLiteral("changed"), tr("changed"))}, QStringLiteral("exists"));
            if (what == QLatin1String("contains"))
                f << words("text", tr("A regular expression"));
        } else if (type == QLatin1String("folder")) {
            f << words("path", tr("Folder path"), 280)
              << choice("what", {pick(QStringLiteral("added"), tr("gets a new file")),
                                 pick(QStringLiteral("removed"), tr("loses a file")),
                                 pick(QStringLiteral("modified"), tr("has a file modified"))},
                        QStringLiteral("added"), 170);
        } else if (type == QLatin1String("scene")) {
            const QString where = textOf(e, "where", QStringLiteral("program"));
            f << choice("where", {pick(QStringLiteral("program"), tr("Program is")),
                                  pick(QStringLiteral("preview"), tr("Preview is")),
                                  pick(QStringLiteral("previous"), tr("Program before was")),
                                  pick(QStringLiteral("changed"), tr("Program changed"))},
                        QStringLiteral("program"), 160);
            if (where != QLatin1String("changed"))
                f << choice("scene", scenes(), 0, 190, tr("Choose a scene"));
        } else if (type == QLatin1String("transition")) {
            f << choice("on", {pick(true, tr("is running")), pick(false, tr("is not running"))}, true);
        } else if (type == QLatin1String("studio")) {
            f << choice("on", onOff, true);
        } else if (type == QLatin1String("source")) {
            f << choice("source", sources(), 0, 190, tr("Choose a source"))
              << choice("state", {pick(QStringLiteral("active"), tr("is on the program")),
                                  pick(QStringLiteral("preview"), tr("is in the preview"))}, QStringLiteral("active"), 160);
        } else if (type == QLatin1String("item")) {
            f << choice("scene", scenes(), 0, 170, tr("in the scene…"))
              << choice("source", items(idOf(e, "scene")), 0, 190, tr("the source…"))
              << choice("visible", {pick(true, tr("is shown")), pick(false, tr("is hidden"))}, true);
        } else if (type == QLatin1String("filter")) {
            f << choice("source", sources(), 0, 190, tr("Choose a source"))
              << choice("filter", filtersOf(idOf(e, "source")), QString(), 170, tr("the filter…"))
              << choice("on", onOff, true);
        } else if (type == QLatin1String("media")) {
            const QString state = textOf(e, "state", QStringLiteral("ended"));
            QVariantList watched{pick(-1, tr("Any media in a scene…"))};
            watched += media();
            f << choice("source", watched, 0, 270, tr("Choose a source"));
            if (idOf(e, "source") == -1) {
                QVariantList where{pick(0, tr("on program")), pick(-1, tr("in preview"))};
                where += scenes();
                f << choice("scene", where, 0, 170);
            }
            f << choice("state", {pick(QStringLiteral("ended"), tr("has ended")),
                                  pick(QStringLiteral("playing"), tr("is playing")),
                                  pick(QStringLiteral("paused"), tr("is paused")),
                                  pick(QStringLiteral("remaining"), tr("has less left than")),
                                  pick(QStringLiteral("position"), tr("is past")),
                                  pick(QStringLiteral("item"), tr("shows item number"))},
                        QStringLiteral("ended"), 170);
            if (state == QLatin1String("remaining") || state == QLatin1String("position"))
                f << number("seconds", 10, QStringLiteral("s"));
            else if (state == QLatin1String("item"))
                f << number("number", 1, {}, {}, 1);
        } else if (type == QLatin1String("audio")) {
            const QString what = textOf(e, "what", QStringLiteral("muted"));
            f << choice("channel", channels(), QString(), 190, tr("Choose a channel"))
              << choice("what", {pick(QStringLiteral("muted"), tr("is muted")),
                                 pick(QStringLiteral("unmuted"), tr("is not muted")),
                                 pick(QStringLiteral("levelAbove"), tr("level is above")),
                                 pick(QStringLiteral("levelBelow"), tr("level is below")),
                                 pick(QStringLiteral("volumeAbove"), tr("fader is above")),
                                 pick(QStringLiteral("volumeBelow"), tr("fader is below"))},
                        QStringLiteral("muted"), 160);
            if (what != QLatin1String("muted") && what != QLatin1String("unmuted"))
                f << number("db", -30, QStringLiteral("dB"), {}, -100, 26);
        } else if (type == QLatin1String("output")) {
            f << choice("output", outputKinds, QStringLiteral("stream")) << choice("on", onOff, true, 110);
        } else if (type == QLatin1String("key")) {
            f << choice("key", engine ? named(engine->keys(), "key") : QVariantList{}, 0, 190, tr("Choose a layer"))
              << choice("on", onOff, true, 110);
        } else if (type == QLatin1String("graphic")) {
            f << choice("graphic", engine ? named(engine->graphics(), "id") : QVariantList{}, QString(), 200,
                        tr("Choose a graphic"))
              << choice("on", {pick(true, tr("is on air")), pick(false, tr("is off air"))}, true, 130);
        } else if (type == QLatin1String("camera")) {
            const QString state = textOf(e, "state", QStringLiteral("ended"));
            f << choice("source", sets(), 0, 190, tr("Choose a virtual set"), tr("in"))
              << choice("camera", camerasOf(idOf(e, "source"), tr("(the one on the program)")), QString(), 200,
                        tr("Choose a camera"), tr("camera"))
              << choice("state", {pick(QStringLiteral("program"), tr("is on the program")),
                                  pick(QStringLiteral("preview"), tr("is in the preview")),
                                  pick(QStringLiteral("selected"), tr("is the one the set is on")),
                                  pick(QStringLiteral("playing"), tr("is moving")),
                                  pick(QStringLiteral("backwards"), tr("is moving backwards")),
                                  pick(QStringLiteral("held"), tr("is not moving")),
                                  pick(QStringLiteral("ended"), tr("has finished its movement")),
                                  pick(QStringLiteral("position"), tr("has passed the second"))},
                        QStringLiteral("ended"), 210);
            if (state == QLatin1String("position"))
                f << number("seconds", 2, QStringLiteral("s"));
        } else if (type == QLatin1String("stats")) {
            f << choice("what", {pick(QStringLiteral("fps"), tr("Frame rate")),
                                 pick(QStringLiteral("cpuMs"), tr("CPU time per frame (ms)")),
                                 pick(QStringLiteral("gpuMs"), tr("GPU time per frame (ms)")),
                                 pick(QStringLiteral("late"), tr("Late frames, new"))}, QStringLiteral("fps"), 200)
              << choice("compare", compare, QStringLiteral("below"), 100) << number("value", 30);
        } else if (type == QLatin1String("macro")) {
            f << choice("macro", macros(), 0, 190, tr("Choose a macro"))
              << choice("on", {pick(true, tr("is true")), pick(false, tr("is not true"))}, true);
        } else if (type == QLatin1String("variable")) {
            const QString how = textOf(e, "compare", QStringLiteral("equals"));
            f << words("name", tr("Variable name"), 150)
              << choice("compare", {pick(QStringLiteral("equals"), tr("is")),
                                    pick(QStringLiteral("contains"), tr("contains")),
                                    pick(QStringLiteral("matches"), tr("matches")),
                                    pick(QStringLiteral("empty"), tr("is empty")),
                                    pick(QStringLiteral("less"), tr("is less than")),
                                    pick(QStringLiteral("greater"), tr("is greater than"))},
                        QStringLiteral("equals"), 150);
            if (how != QLatin1String("empty"))
                f << words("value", tr("Value"), 160);
        }
        return f;
    }

    if (type == QLatin1String("scene")) {
        QVariantList where{pick(-1, tr("(the one before)")), pick(-2, tr("(the next in the list)")),
                           pick(-3, tr("(the previous in the list)"))};
        where = scenes() + where;
        const bool preview = textOf(e, "target") == QLatin1String("preview");
        f << choice("scene", where, 0, 210, tr("Choose a scene"))
          << choice("target", {pick(QStringLiteral("program"), tr("to the program")),
                               pick(QStringLiteral("preview"), tr("to the preview"))}, QStringLiteral("program"));
        if (!preview)
            f << choice("transition", transitions(tr("Usual transition")), 0, 170, {}, tr("with"))
              << number("ms", 0, QStringLiteral("ms"), tr("over (0: usual)"), 0, 20000);
    } else if (type == QLatin1String("transition")) {
        f << choice("transition", transitions(tr("Keep the one in use")), 0, 190)
          << number("ms", 0, QStringLiteral("ms"), tr("duration (0: keep)"), 0, 20000);
    } else if (type == QLatin1String("studio")) {
        QVariantList actions = switching(tr("Turn on"), "on", tr("Turn off"), "off");
        actions << pick(QStringLiteral("take"), tr("Transition the preview to the program"));
        f << choice("action", actions, QStringLiteral("on"), 260);
    } else if (type == QLatin1String("visible")) {
        const QString how = textOf(e, "transition", QStringLiteral("own"));
        f << choice("visible", {pick(true, tr("Show")), pick(false, tr("Hide")),
                                pick(QStringLiteral("toggle"), tr("Toggle"))}, true, 110)
          << choice("scene", scenes(), 0, 170, tr("in the scene…"))
          << choice("source", items(idOf(e, "scene")), 0, 190, tr("the source…"))
          << choice("transition", {pick(QStringLiteral("own"), tr("The source's own")),
                                   pick(QStringLiteral("none"), tr("Cut")), pick(QStringLiteral("fade"), tr("Fade")),
                                   pick(QStringLiteral("slide"), tr("Slide")),
                                   pick(QStringLiteral("swipe"), tr("Swipe"))},
                    QStringLiteral("own"), 150, {}, tr("with"));
        if (how == QLatin1String("slide") || how == QLatin1String("swipe"))
            f << choice("direction", {pick(QStringLiteral("left"), tr("To the left")),
                                      pick(QStringLiteral("right"), tr("To the right")),
                                      pick(QStringLiteral("up"), tr("Upwards")),
                                      pick(QStringLiteral("down"), tr("Downwards"))}, QStringLiteral("left"));
        if (how != QLatin1String("own") && how != QLatin1String("none"))
            f << number("ms", 300, QStringLiteral("ms"), tr("over"), 50, 20000);
    } else if (type == QLatin1String("lock")) {
        f << choice("action", switching(tr("Lock"), "lock", tr("Unlock"), "unlock"), QStringLiteral("lock"), 110)
          << choice("scene", scenes(), 0, 170, tr("in the scene…"))
          << choice("source", items(idOf(e, "scene")), 0, 190, tr("the source…"));
    } else if (type == QLatin1String("filter")) {
        f << choice("action", switching(tr("Enable"), "enable", tr("Disable"), "disable"),
                    QStringLiteral("enable"), 110)
          << choice("source", sources(), 0, 190, tr("Choose a source"))
          << choice("filter", filtersOf(idOf(e, "source")), QString(), 170, tr("the filter…"));
    } else if (type == QLatin1String("source")) {
        f << choice("action", {pick(QStringLiteral("restart"), tr("Restart")), pick(QStringLiteral("stop"), tr("Stop")),
                               pick(QStringLiteral("start"), tr("Start")),
                               pick(QStringLiteral("refresh"), tr("Reload the page (browser)"))},
                    QStringLiteral("restart"), 200)
          << choice("source", sources(), 0, 190, tr("Choose a source"));
    } else if (type == QLatin1String("media")) {
        const QString action = textOf(e, "action", QStringLiteral("restart"));
        f << choice("source", media(), 0, 190, tr("Choose a source"))
          << choice("action", {pick(QStringLiteral("play"), tr("Play")), pick(QStringLiteral("pause"), tr("Pause")),
                               pick(QStringLiteral("toggle"), tr("Play or pause")),
                               pick(QStringLiteral("restart"), tr("Restart")),
                               pick(QStringLiteral("next"), tr("Next item or slide")),
                               pick(QStringLiteral("previous"), tr("Previous item or slide")),
                               pick(QStringLiteral("item"), tr("Go to item or slide")),
                               pick(QStringLiteral("seek"), tr("Go to the second"))},
                    QStringLiteral("restart"), 190);
        if (action == QLatin1String("item"))
            f << number("number", 1, {}, {}, 1);
        else if (action == QLatin1String("seek"))
            f << number("seconds", 0, QStringLiteral("s"));
    } else if (type == QLatin1String("mute")) {
        f << choice("state", switching(tr("Mute"), "mute", tr("Unmute"), "unmute"), QStringLiteral("mute"), 110)
          << choice("channel", channels(), QString(), 190, tr("Choose a channel"));
    } else if (type == QLatin1String("volume")) {
        f << choice("channel", channels(), QString(), 190, tr("Choose a channel"))
          << number("db", 0, QStringLiteral("dB"), tr("to"), -100, 26)
          << number("fade", 0, QStringLiteral("s"), tr("over"), 0, 3600);
    } else if (type == QLatin1String("offset")) {
        f << choice("channel", channels(), QString(), 190, tr("Choose a channel"))
          << number("ms", 0, QStringLiteral("ms"), tr("to"), -10000, 10000);
    } else if (type == QLatin1String("output")) {
        f << choice("action", switching(tr("Start"), "start", tr("Stop"), "stop"), QStringLiteral("start"), 110)
          << choice("output", outputKinds, QStringLiteral("record"), 140);
    } else if (type == QLatin1String("key")) {
        f << choice("action", switching(tr("Switch on"), "on", tr("Switch off"), "off"), QStringLiteral("on"), 120)
          << choice("key", engine ? named(engine->keys(), "key") : QVariantList{}, 0, 190, tr("Choose a layer"));
    } else if (type == QLatin1String("graphic")) {
        f << choice("action", {pick(QStringLiteral("cue"), tr("Cue")), pick(QStringLiteral("uncue"), tr("Uncue"))},
                    QStringLiteral("cue"), 100)
          << choice("graphic", engine ? named(engine->graphics(), "id") : QVariantList{}, QString(), 200,
                    tr("Choose a graphic"));
    } else if (type.startsWith(QLatin1String("set"))) {
        /* What an operator does with a virtual set, an action for each thing:
         * the camera shown, its movement, how it moves, its framing, and what
         * stands in the set. */
        const QVariantList all = sets();
        const int only = all.size() == 1 ? all.first().toMap().value(QStringLiteral("value")).toInt() : 0;
        f << choice("source", all, only, 190, tr("Choose a virtual set"), tr("in"));
        const int source = e.contains(QStringLiteral("source")) ? idOf(e, "source") : only;
        const QVariantMap info = engine && source > 0 ? engine->sourceInfo(source) : QVariantMap{};
        const bool graphic = info.value(QStringLiteral("kindId")).toString() == QLatin1String("title");
        if (all.isEmpty()) {
            f << note(tr("There is no virtual set here yet: add a Virtual Set source, or a graphic in 3D."), true);
        } else if (type == QLatin1String("setcamera")) {
            const QString where = textOf(e, "where", QStringLiteral("program"));
            const bool scene = where == QLatin1String("scene");
            QVariantList cameras = camerasOf(source, scene     ? tr("(the one the set is on)")
                                                     : graphic ? tr("(the graphic's own timeline)")
                                                               : QString());
            if (!scene)
                cameras << pick(QStringLiteral("@next"), tr("(the next in the list)"))
                        << pick(QStringLiteral("@previous"), tr("(the previous in the list)"));
            f << choice("camera", cameras, QStringLiteral("@next"), 200, tr("Choose a camera"), tr("go to camera"))
              << choice("where", {pick(QStringLiteral("program"), tr("on the program, at once")),
                                  pick(QStringLiteral("transition"), tr("on the program, with a transition")),
                                  pick(QStringLiteral("preview"), tr("in the preview")),
                                  pick(QStringLiteral("scene"), tr("only in the scene"))},
                        QStringLiteral("program"), 230);
            if (scene)
                f << choice("scene", scenes(), 0, 190, tr("Choose a scene"));
            if (where == QLatin1String("transition"))
                f << choice("transition", transitions(tr("Usual transition")), 0, 170)
                  << number("ms", 0, QStringLiteral("ms"), tr("over (0: usual)"), 0, 20000);
            f << note(scene ? tr("From then on that scene shows the set through this camera, whichever camera the set is on elsewhere.")
                      : where == QLatin1String("transition")
                          ? tr("Studio mode: takes the place of what is in the preview. Without studio mode the camera changes at once.")
                      : where == QLatin1String("preview")
                          ? tr("Studio mode only: the camera waits there and goes to the program with the next transition.")
                          : tr("The camera changes straight away, without a transition."));
        } else if (type == QLatin1String("setmove")) {
            const QString action = textOf(e, "action", QStringLiteral("restart"));
            f << choice("camera", camerasOf(source, tr("(the one on the program)")), QString(), 200,
                        tr("Choose a camera"), tr("camera"))
              << choice("action", {pick(QStringLiteral("restart"), tr("Start from the beginning")),
                                   pick(QStringLiteral("play"), tr("Start, or continue")),
                                   pick(QStringLiteral("pause"), tr("Pause")),
                                   pick(QStringLiteral("toggle"), tr("Pause, or continue if paused")),
                                   pick(QStringLiteral("forward"), tr("Go forwards from where it is")),
                                   pick(QStringLiteral("reverse"), tr("Go backwards from where it is")),
                                   pick(QStringLiteral("turn"), tr("Change direction")),
                                   pick(QStringLiteral("reset"), tr("Stop at the beginning")),
                                   pick(QStringLiteral("end"), tr("Stop at the end")),
                                   pick(QStringLiteral("seek"), tr("Jump to the second"))},
                        QStringLiteral("restart"), 230);
            const double length =
                engine ? engine->cameraState(source, textOf(e, "camera")).value(QStringLiteral("length")).toDouble() : 0;
            if (action == QLatin1String("seek"))
                f << number("seconds", 0, QStringLiteral("s"), {}, 0, length > 0 ? length : 1e9);
            if (source > 0 && length <= 0)
                f << note(tr("This camera stands still: it has no movement to play."), true);
            else if (source > 0)
                f << note(tr("The movement lasts %1 s. Whether it repeats, its direction and its speed are in “Virtual set: movement settings”.")
                              .arg(QLocale().toString(length, 'f', 1)));
        } else if (type == QLatin1String("setmotion")) {
            const QString what = textOf(e, "what", QStringLiteral("mode"));
            f << choice("camera", camerasOf(source, tr("(the one on the program)")), QString(), 200,
                        tr("Choose a camera"), tr("camera"))
              << choice("what", {pick(QStringLiteral("mode"), tr("Repeat")),
                                 pick(QStringLiteral("reverse"), tr("Direction")),
                                 pick(QStringLiteral("speed"), tr("Speed")),
                                 pick(QStringLiteral("auto"), tr("Automatic start"))}, QStringLiteral("mode"), 150);
            if (what == QLatin1String("mode"))
                f << choice("mode", {pick(QStringLiteral("once"), tr("Plays once")),
                                     pick(QStringLiteral("loop"), tr("Again and again")),
                                     pick(QStringLiteral("bounce"), tr("Back and forth")),
                                     pick(QStringLiteral("still"), graphic ? tr("Follows the graphic's timeline")
                                                                           : tr("Stands still"))},
                            QStringLiteral("loop"), 210);
            else if (what == QLatin1String("reverse"))
                f << choice("reverse", {pick(QStringLiteral("forwards"), tr("Forwards")),
                                        pick(QStringLiteral("backwards"), tr("Backwards, from its end")),
                                        pick(QStringLiteral("toggle"), tr("The other one"))},
                            QStringLiteral("forwards"), 210);
            else if (what == QLatin1String("speed"))
                f << number("speed", 100, QStringLiteral("%"), {}, 10, 400);
            else
                f << choice("auto", switching(tr("On"), "on", tr("Off"), "off"), QStringLiteral("on"), 120)
                  << note(tr("On: the movement starts by itself each time the camera comes on the program."));
        } else if (type == QLatin1String("setframing") && engine) {
            const QString how = textOf(e, "how", QStringLiteral("set"));
            f << choice("camera", camerasOf(source, tr("(the one on the program)")), QString(), 200,
                        tr("Choose a camera"), tr("camera"))
              << choice("how", {pick(QStringLiteral("set"), tr("Set")), pick(QStringLiteral("add"), tr("Change by")),
                                pick(QStringLiteral("reset"), tr("Reset all of it"))}, QStringLiteral("set"), 150);
            if (how != QLatin1String("reset")) {
                const bool by = how == QLatin1String("add");
                const QString id = textOf(e, "field", QStringLiteral("zoom"));
                QVariantList options;
                QVariantMap chosen;
                for (const QVariant &entry : engine->cameraFields()) {
                    const QVariantMap known = entry.toMap();
                    options.append(pick(known.value(QStringLiteral("id")), known.value(QStringLiteral("label")).toString()));
                    if (known.value(QStringLiteral("id")).toString() == id)
                        chosen = known;
                }
                const double from = chosen.value(QStringLiteral("from")).toDouble();
                const double to = chosen.value(QStringLiteral("to")).toDouble();
                f << choice("field", options, QStringLiteral("zoom"), 170)
                  << number(framingKey(by, id).constData(),
                            chosen.value(by ? QStringLiteral("step") : QStringLiteral("base")).toDouble(),
                            chosen.value(QStringLiteral("unit")).toString(), {},
                            by ? from - to : from, by ? to - from : to);
            }
            f << note(how == QLatin1String("reset")
                          ? tr("The camera goes back to its own position, direction and lens.")
                          : tr("On top of the camera's own movement, as the dials of the Cameras & Masks dock."));
        } else if (type == QLatin1String("setcontent") && engine) {
            const QString what = textOf(e, "what", QStringLiteral("scene"));
            const QVariantMap settings = info.value(QStringLiteral("settings")).toMap();
            QVariantList places, pictures;
            if (graphic) {
                for (const QVariant &entry : engine->titleSetups()) {
                    const QVariantMap setup = entry.toMap();
                    if (setup.value(QStringLiteral("source")).toInt() != source)
                        continue;
                    for (const QVariant &mask : setup.value(QStringLiteral("masks")).toList())
                        places.append(pick(mask.toMap().value(QStringLiteral("id")),
                                           mask.toMap().value(QStringLiteral("name")).toString()));
                    pictures = named(setup.value(QStringLiteral("scenes")).toList(), "id");
                }
            } else {
                for (const QVariant &slot : engine->targets(QStringLiteral("virtual_set_slot:") +
                                                            settings.value(QStringLiteral("set"), QStringLiteral("newsroom")).toString()))
                    places.append(pick(slot.toMap().value(QStringLiteral("id")),
                                       slot.toMap().value(QStringLiteral("label")).toString()));
                pictures = scenes();
            }
            if (!graphic)
                f << choice("what", {pick(QStringLiteral("scene"), tr("Show a scene")),
                                     pick(QStringLiteral("place"), tr("Position and look of a picture")),
                                     pick(QStringLiteral("blend"), tr("Blend with the set")),
                                     pick(QStringLiteral("set"), tr("Change to another set"))},
                            QStringLiteral("scene"), 220);
            const auto place = [&] {
                return choice("place", places, places.isEmpty() ? QVariant(QString())
                                                                : places.first().toMap().value(QStringLiteral("value")),
                              210, tr("Choose a place"), tr("at"));
            };
            if (graphic || what == QLatin1String("scene")) {
                pictures.prepend(pick(0, tr("(nothing)")));
                f << choice("scene", pictures, 0, 190, tr("Choose a scene"), graphic ? tr("show") : QString()) << place();
                f << (places.isEmpty() ? note(tr("This set has no places for pictures."), true)
                                       : note(tr("For example another presenter's camera on a chair, or other graphics on the wall.")));
            } else if (what == QLatin1String("place")) {
                const PlaceField &known = placeField(textOf(e, "look", QStringLiteral("Size")));
                f << place()
                  << choice("look", {pick(QStringLiteral("Size"), tr("Size")), pick(QStringLiteral("X"), tr("Left / right")),
                                     pick(QStringLiteral("Y"), tr("Down / up")),
                                     pick(QStringLiteral("Brightness"), tr("Brightness")),
                                     pick(QStringLiteral("Warmth"), tr("Warmth"))}, QStringLiteral("Size"), 150)
                  << number((QByteArray("look") + known.id).constData(), known.base, QString::fromLatin1(known.unit),
                            {}, known.from, known.to);
            } else if (what == QLatin1String("blend")) {
                f << choice("blend", {pick(QStringLiteral("lightWrap"), tr("Light wrap")),
                                      pick(QStringLiteral("contactShadow"), tr("Contact shadow")),
                                      pick(QStringLiteral("colorMatch"), tr("Colour match"))},
                            QStringLiteral("lightWrap"), 170)
                  << number("amount", 50, QStringLiteral("%"), {}, 0, 100);
            } else {
                QVariantList known;
                for (const QVariant &set : engine->targets(QStringLiteral("virtual_set")))
                    known.append(pick(set.toMap().value(QStringLiteral("id")), set.toMap().value(QStringLiteral("label")).toString()));
                f << choice("set", known, QStringLiteral("newsroom"), 210)
                  << note(tr("The scenes stay in their places. The camera becomes the new set's wide one."));
            }
        }
    } else if (type == QLatin1String("run")) {
        f << words("program", tr("Program path"), 280) << words("args", tr("Arguments"), 220);
    } else if (type == QLatin1String("http")) {
        const QString method = textOf(e, "method", QStringLiteral("GET"));
        f << choice("method", {pick(QStringLiteral("GET"), QStringLiteral("GET")),
                               pick(QStringLiteral("POST"), QStringLiteral("POST")),
                               pick(QStringLiteral("PUT"), QStringLiteral("PUT")),
                               pick(QStringLiteral("DELETE"), QStringLiteral("DELETE"))}, QStringLiteral("GET"), 100)
          << words("url", QStringLiteral("http://"), 300);
        if (method == QLatin1String("POST") || method == QLatin1String("PUT"))
            f << words("body", tr("Body (JSON or text)"), 300);
    } else if (type == QLatin1String("file")) {
        f << choice("mode", {pick(QStringLiteral("append"), tr("Add a line to")),
                             pick(QStringLiteral("write"), tr("Replace the text of"))}, QStringLiteral("append"), 180)
          << words("path", tr("File path"), 280) << words("text", tr("Text"), 240);
    } else if (type == QLatin1String("clipboard") || type == QLatin1String("log")) {
        f << words("text", tr("Text"), 320);
    } else if (type == QLatin1String("variable")) {
        f << words("name", tr("Variable name"), 150)
          << choice("action", {pick(QStringLiteral("set"), tr("set to")), pick(QStringLiteral("add"), tr("add number")),
                               pick(QStringLiteral("append"), tr("append text"))}, QStringLiteral("set"), 140)
          << words("value", tr("Value"), 200);
    } else if (type == QLatin1String("macro")) {
        f << choice("action", {pick(QStringLiteral("run"), tr("Run")), pick(QStringLiteral("enable"), tr("Turn on")),
                               pick(QStringLiteral("disable"), tr("Turn off")),
                               pick(QStringLiteral("toggle"), tr("Toggle"))}, QStringLiteral("run"), 110)
          << choice("macro", macros(), 0, 190, tr("Choose a macro"));
    } else if (type == QLatin1String("wait")) {
        f << number("seconds", 5, QStringLiteral("s"))
          << number("upTo", 0, QStringLiteral("s"), tr("or at random up to"));
    }
    return f;
}

/* The defaults of its fields, again while a default brings in more fields. */
static QVariantMap withDefaults(const SceneSwitcher &switcher, const QString &list, QVariantMap entry)
{
    for (int pass = 0; pass < 3; ++pass)
        for (const QVariant &value : switcher.fields(list, entry)) {
            const QVariantMap f = value.toMap();
            const QString key = f.value(QStringLiteral("key")).toString();
            if (!key.isEmpty() && !entry.contains(key))
                entry.insert(key, f.value(QStringLiteral("def")));
        }
    return entry;
}

QVariantMap SceneSwitcher::newCondition(const QString &type) const
{
    return withDefaults(*this, QStringLiteral("conditions"),
                        {{QStringLiteral("type"), type}, {QStringLiteral("not"), false}, {QStringLiteral("hold"), 0}});
}

QVariantMap SceneSwitcher::newAction(const QString &type) const
{
    return withDefaults(*this, QStringLiteral("actions"), {{QStringLiteral("type"), type}});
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

QStringList SceneSwitcher::processes()
{
    if (m_processesKnown)
        return m_processes;
    m_processesKnown = true;
    m_processes.clear();
#ifdef _WIN32
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
        return m_processes;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof entry;
    for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry))
        m_processes << QString::fromWCharArray(entry.szExeFile);
    CloseHandle(snapshot);
#endif
    return m_processes;
}

QString SceneSwitcher::expanded(QString text) const
{
    for (auto it = m_variables.begin(); it != m_variables.end(); ++it)
        text.replace(QStringLiteral("${%1}").arg(it.key()), it.value());
    return text;
}

QVariantList SceneSwitcher::active() const
{
    QVariantList ids;
    for (const QVariant &macro : m_macros) {
        const int id = macro.toMap().value(QStringLiteral("id")).toInt();
        const auto found = m_runtime.find(id);
        if (found != m_runtime.end() && found->second.state)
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
    m_runtime.erase(id);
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
    m_runtime.erase(id);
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
        QVariantList actions;
        for (const QVariant &action : macro.value(QStringLiteral("actions")).toList())
            actions += modernActions(action.toMap());
        macro.insert(QStringLiteral("actions"), actions);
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
    const auto matches = [](const QString &pattern, const QString &subject) {
        if (pattern.isEmpty())
            return false;
        const QRegularExpression regex(pattern, QRegularExpression::CaseInsensitiveOption);
        return regex.isValid() && regex.match(subject).hasMatch();
    };
    /* What it saw last time, replaced by what it sees now; invalid at first. */
    const auto last = [&](const QVariant &seen) {
        const QVariant before = runtime.memory.value(index);
        runtime.memory.insert(index, seen);
        return before;
    };
    const bool on = c.value(QStringLiteral("on"), true).toBool();
    bool value = false;
    if (ofPlugin(type)) {
        /* Without its plugin it is never true, "not" or no "not". */
        if (!PluginManager::instance().hasAutomation(pluginOf(type), idInPlugin(type), false))
            return false;
        value = PluginManager::instance().testAutomation(pluginOf(type), idInPlugin(type), pluginSettings(c));
    }
    if (type == QLatin1String("window")) {
        value = matches(textOf(c, "text"),
                        m_front.value(textOf(c, "field", QStringLiteral("title")) == QLatin1String("exe")
                                          ? QStringLiteral("exe")
                                          : QStringLiteral("title")).toString());
    } else if (type == QLatin1String("process")) {
        const QString pattern = textOf(c, "name");
        if (textOf(c, "state") == QLatin1String("focused")) {
            value = matches(pattern, m_front.value(QStringLiteral("exe")).toString());
        } else if (!pattern.isEmpty()) {
            const QRegularExpression regex(pattern, QRegularExpression::CaseInsensitiveOption);
            if (regex.isValid())
                for (const QString &name : processes())
                    value = value || regex.match(name).hasMatch();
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
    } else if (type == QLatin1String("date")) {
        const bool yearly = c.value(QStringLiteral("yearly")).toBool();
        /* Every year: the month and the day, as a number. */
        const auto when = [yearly](const QDate &date) {
            return yearly ? qint64(date.month() * 100 + date.day()) : date.toJulianDay();
        };
        const QDate date = QDate::fromString(textOf(c, "date").trimmed(), Qt::ISODate);
        const QDate until = QDate::fromString(textOf(c, "until").trimmed(), Qt::ISODate);
        const QString mode = textOf(c, "mode", QStringLiteral("on"));
        const qint64 today = when(QDate::currentDate());
        if (date.isValid()) {
            if (mode == QLatin1String("before"))
                value = today < when(date);
            else if (mode == QLatin1String("after"))
                value = today > when(date);
            else if (mode == QLatin1String("between") && until.isValid())
                value = when(date) <= when(until) ? today >= when(date) && today <= when(until)
                                                  : today >= when(date) || today <= when(until);
            else if (mode == QLatin1String("on"))
                value = today == when(date);
        }
    } else if (type == QLatin1String("timer")) {
        /* True for one look, each time its time is up. */
        const double every = std::max(1.0, numberOf(c, "seconds", 60));
        const double upTo = numberOf(c, "upTo");
        const double wait = upTo > every ? every + QRandomGenerator::global()->generateDouble() * (upTo - every) : every;
        const qint64 due = runtime.memory.value(index).toLongLong();
        value = due > 0 && now >= due;
        if (due == 0 || value)
            runtime.memory.insert(index, now + qint64(wait * 1000.0));
    } else if (type == QLatin1String("idle")) {
#ifdef _WIN32
        LASTINPUTINFO input{sizeof input, 0};
        if (GetLastInputInfo(&input)) {
            const DWORD idle = GetTickCount() - input.dwTime;
            value = idle >= DWORD(std::max(0.0, numberOf(c, "seconds")) * 1000.0);
        }
#endif
    } else if (type == QLatin1String("cursor")) {
        if (textOf(c, "mode") == QLatin1String("button")) {
#ifdef _WIN32
            const QString button = textOf(c, "button");
            const int key = button == QLatin1String("right")    ? VK_RBUTTON
                            : button == QLatin1String("middle") ? VK_MBUTTON
                                                                : VK_LBUTTON;
            value = (GetAsyncKeyState(key) & 0x8000) != 0;
#endif
        } else {
            value = QRectF(numberOf(c, "x"), numberOf(c, "y"), numberOf(c, "width", 200), numberOf(c, "height", 200))
                        .contains(QCursor::pos());
        }
    } else if (type == QLatin1String("display")) {
        const QString what = textOf(c, "what", QStringLiteral("count"));
        const QList<QScreen *> screens = QGuiApplication::screens();
        if (what == QLatin1String("name")) {
            for (const QScreen *screen : screens)
                value = value || matches(textOf(c, "name"),
                                         screen->name() + QLatin1Char(' ') + screen->model());
        } else if (what == QLatin1String("count")) {
            value = screens.size() == int(numberOf(c, "value", 1));
        } else if (const QScreen *screen = QGuiApplication::primaryScreen()) {
            const QSize size = screen->size() * screen->devicePixelRatio();
            value = (what == QLatin1String("width") ? size.width() : size.height()) == int(numberOf(c, "value"));
        }
    } else if (type == QLatin1String("clipboard")) {
        const QString what = textOf(c, "what", QStringLiteral("text"));
        const QClipboard *clipboard = QGuiApplication::clipboard();
        const QMimeData *data = clipboard ? clipboard->mimeData() : nullptr;
        if (data) {
            if (what == QLatin1String("image")) {
                value = data->hasImage();
            } else if (what == QLatin1String("url")) {
                value = data->hasUrls() || data->text().startsWith(QLatin1String("http"));
            } else if (what == QLatin1String("changed")) {
                const QString seen = data->formats().join(QLatin1Char(' ')) + data->text();
                const QVariant before = last(seen);
                value = before.isValid() && before.toString() != seen;
            } else {
                value = matches(textOf(c, "text"), data->text());
            }
        }
    } else if (type == QLatin1String("file")) {
        const QString what = textOf(c, "what", QStringLiteral("exists"));
        const QFileInfo info(textOf(c, "path"));
        if (what == QLatin1String("contains")) {
            QFile file(info.filePath());
            /* The first quarter of a megabyte: read four times a second. */
            if (info.isFile() && file.open(QIODevice::ReadOnly))
                value = matches(textOf(c, "text"), QString::fromUtf8(file.read(256 * 1024)));
        } else if (what == QLatin1String("changed")) {
            const QString seen = info.exists() ? QStringLiteral("%1 %2")
                                                     .arg(info.lastModified().toMSecsSinceEpoch())
                                                     .arg(info.size())
                                               : QString();
            const QVariant before = last(seen);
            value = before.isValid() && before.toString() != seen;
        } else {
            value = !info.filePath().isEmpty() && info.exists();
        }
    } else if (type == QLatin1String("folder")) {
        const QString path = textOf(c, "path");
        QVariantMap seen;
        if (!path.isEmpty())
            for (const QFileInfo &info : QDir(path).entryInfoList(QDir::Files))
                seen.insert(info.fileName(), info.lastModified().toMSecsSinceEpoch());
        const QVariant before = last(seen);
        if (before.isValid()) {
            const QString what = textOf(c, "what", QStringLiteral("added"));
            const QVariantMap old = before.toMap();
            const QVariantMap &from = what == QLatin1String("removed") ? old : seen;
            const QVariantMap &other = what == QLatin1String("removed") ? seen : old;
            for (auto it = from.begin(); it != from.end(); ++it)
                value = value || (what == QLatin1String("modified")
                                      ? other.contains(it.key()) && other.value(it.key()) != it.value()
                                      : !other.contains(it.key()));
        }
    } else if (type == QLatin1String("scene")) {
        if (engine) {
            const int scene = idOf(c, "scene");
            const QString where = textOf(c, "where", QStringLiteral("program"));
            if (where == QLatin1String("changed")) {
                value = m_sceneMoved;
            } else {
                const int shown = where == QLatin1String("preview")    ? engine->previewSceneId()
                                  : where == QLatin1String("previous") ? m_sceneBefore
                                                                       : engine->programSceneId();
                value = scene > 0 && shown == scene;
            }
        }
    } else if (type == QLatin1String("transition")) {
        value = engine && engine->transitioning() == on;
    } else if (type == QLatin1String("studio")) {
        value = engine && engine->studioMode() == on;
    } else if (type == QLatin1String("source")) {
        value = engine && idOf(c, "source") > 0 &&
                engine->sourceShown(idOf(c, "source"), textOf(c, "state") == QLatin1String("preview"));
    } else if (type == QLatin1String("item")) {
        const int state = engine ? engine->sceneItemState(idOf(c, "scene"), idOf(c, "source")) : -1;
        value = state >= 0 && (state == 1) == c.value(QStringLiteral("visible"), true).toBool();
    } else if (type == QLatin1String("filter")) {
        if (engine && idOf(c, "source") > 0)
            for (const char *kind : {"video", "audio"})
                for (const QVariant &entry : engine->filters(
                         QStringLiteral("%1:%2").arg(QLatin1String(kind)).arg(idOf(c, "source")))) {
                    const QVariantMap filter = entry.toMap();
                    if (filter.value(QStringLiteral("name")).toString() == textOf(c, "filter"))
                        value = filter.value(QStringLiteral("enabled")).toBool() == on;
                }
    } else if (type == QLatin1String("media")) {
        if (engine) {
            /* -1: any of the media a scene shows. */
            const int source = idOf(c, "source");
            const QVariantList watched =
                source == -1 ? engine->sceneMedia(idOf(c, "scene")) : QVariantList{source};
            const QString wanted = textOf(c, "state", QStringLiteral("ended"));
            for (const QVariant &one : watched) {
                const QVariantMap state = engine->mediaState(one.toInt());
                if (state.isEmpty())
                    continue;
                const bool ended = state.value(QStringLiteral("ended")).toBool();
                const bool paused = state.value(QStringLiteral("paused")).toBool();
                const double position = state.value(QStringLiteral("position")).toDouble();
                const double duration = state.value(QStringLiteral("duration")).toDouble();
                if (wanted == QLatin1String("ended"))
                    value = ended;
                else if (wanted == QLatin1String("paused"))
                    value = paused && !ended;
                else if (wanted == QLatin1String("remaining"))
                    value = !ended && duration > 0 && duration - position < numberOf(c, "seconds", 10);
                else if (wanted == QLatin1String("position"))
                    value = position > numberOf(c, "seconds", 10);
                else if (wanted == QLatin1String("item"))
                    value = state.value(QStringLiteral("index")).toInt() + 1 == int(numberOf(c, "number", 1));
                else
                    value = !paused && !ended;
                if (value)
                    break;
            }
        }
    } else if (type == QLatin1String("audio")) {
        const QString id = textOf(c, "channel"), what = textOf(c, "what", QStringLiteral("muted"));
        const double db = numberOf(c, "db", -30);
        if (outputs && !id.isEmpty())
            for (const QVariant &entry : outputs->allChannels()) {
                const QVariantMap channel = entry.toMap();
                if (channel.value(QStringLiteral("id")).toString() != id)
                    continue;
                if (what == QLatin1String("muted") || what == QLatin1String("unmuted")) {
                    value = channel.value(QStringLiteral("muted")).toBool() == (what == QLatin1String("muted"));
                } else if (what.startsWith(QLatin1String("volume"))) {
                    const double fader = channel.value(QStringLiteral("volumeDb")).toDouble();
                    value = what == QLatin1String("volumeAbove") ? fader > db : fader < db;
                } else {
                    const QVariantList peaks = outputs->levels().value(id).toList();
                    double peak = -100;
                    for (const QVariant &side : peaks)
                        peak = std::max(peak, side.toDouble());
                    value = what == QLatin1String("levelAbove") ? peak > db : peak < db;
                }
            }
    } else if (type == QLatin1String("output")) {
        if (outputs) {
            const QString kind = textOf(c, "output", QStringLiteral("stream"));
            bool running = false;
            for (const QVariant &entry : outputs->outputs()) {
                const QVariantMap output = entry.toMap();
                running = running || (output.value(QStringLiteral("kind")).toString() == kind &&
                                      outputs->outputActive(output.value(QStringLiteral("id")).toString()));
            }
            value = running == on;
        }
    } else if (type == QLatin1String("key")) {
        if (engine)
            for (const QVariant &entry : engine->keys())
                if (entry.toMap().value(QStringLiteral("key")).toInt() == idOf(c, "key"))
                    value = entry.toMap().value(QStringLiteral("on")).toBool() == on;
    } else if (type == QLatin1String("graphic")) {
        if (engine)
            for (const QVariant &entry : engine->graphics())
                if (entry.toMap().value(QStringLiteral("id")).toString() == textOf(c, "graphic"))
                    value = entry.toMap().value(QStringLiteral("active")).toBool() == on;
    } else if (type == QLatin1String("camera")) {
        const QVariantMap camera = engine ? engine->cameraState(idOf(c, "source"), textOf(c, "camera")) : QVariantMap{};
        if (!camera.isEmpty()) {
            const QString state = textOf(c, "state", QStringLiteral("ended"));
            const auto is = [&](const char *key) { return camera.value(QLatin1String(key)).toBool(); };
            value = state == QLatin1String("playing")     ? is("playing")
                    : state == QLatin1String("backwards") ? is("playing") && is("backwards")
                    : state == QLatin1String("held")      ? !is("playing")
                    : state == QLatin1String("position")
                        ? camera.value(QStringLiteral("position")).toDouble() > numberOf(c, "seconds", 2)
                    : state == QLatin1String("program")  ? is("inProgram")
                    : state == QLatin1String("preview")  ? is("inPreview")
                    : state == QLatin1String("selected") ? is("selected")
                                                         : is("ended");
        }
    } else if (type == QLatin1String("stats")) {
        if (engine) {
            const QString what = textOf(c, "what", QStringLiteral("fps"));
            const QVariantMap stats = engine->stats();
            double measured = 0;
            bool known = stats.contains(what);
            if (what == QLatin1String("late")) {
                /* Those since the last look. */
                const double total = stats.value(QStringLiteral("lateFrames")).toDouble();
                const QVariant before = last(total);
                known = before.isValid();
                measured = total - before.toDouble();
            } else {
                measured = stats.value(what).toDouble();
            }
            const double limit = numberOf(c, "value", 30);
            value = known && (textOf(c, "compare") == QLatin1String("above") ? measured > limit : measured < limit);
        }
    } else if (type == QLatin1String("macro")) {
        const auto other = m_runtime.find(idOf(c, "macro"));
        value = idOf(c, "macro") > 0 && (other != m_runtime.end() && other->second.state) == on;
    } else if (type == QLatin1String("variable")) {
        const QString how = textOf(c, "compare", QStringLiteral("equals"));
        const QString held = m_variables.value(textOf(c, "name")), wanted = textOf(c, "value");
        value = how == QLatin1String("contains")  ? !wanted.isEmpty() && held.contains(wanted)
                : how == QLatin1String("matches") ? matches(wanted, held)
                : how == QLatin1String("empty")   ? held.isEmpty()
                : how == QLatin1String("less")    ? held.toDouble() < wanted.toDouble()
                : how == QLatin1String("greater") ? held.toDouble() > wanted.toDouble()
                                                  : held == wanted;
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

void SceneSwitcher::goToScene(int scene, Runtime *runtime, int transition, int ms)
{
    EngineController *engine = EngineController::instance();
    if (!engine || scene <= 0 || engine->programSceneId() == scene)
        return;
    if (runtime)
        runtime->takenScene = scene;
    engine->programScene(scene, transition, ms);
}

void SceneSwitcher::fadeStep()
{
    OutputController *outputs = OutputController::instance();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (auto it = m_fades.begin(); it != m_fades.end();) {
        const Fade &fade = it->second;
        const double share = std::clamp(double(now - fade.start) / double(std::max<qint64>(1, fade.ms)), 0.0, 1.0);
        if (outputs)
            outputs->setChannelVolume(it->first, fade.from + (fade.to - fade.from) * share);
        it = share >= 1.0 ? m_fades.erase(it) : std::next(it);
    }
    if (m_fades.empty())
        m_fadeTimer.stop();
}

void SceneSwitcher::performSet(const QVariantMap &a)
{
    EngineController *engine = EngineController::instance();
    const QString type = textOf(a, "type");
    const int source = idOf(a, "source");
    QString camera = textOf(a, "camera");
    if (source <= 0)
        return;
    if (type == QLatin1String("setcamera")) {
        const QString where = textOf(a, "where");
        const bool preview = where == QLatin1String("preview");
        QVariantList own;
        int at = 0;
        bool onAir = false;
        for (const QVariant &entry : engine->cameras()) {
            const QVariantMap known = entry.toMap();
            if (known.value(QStringLiteral("source")).toInt() != source)
                continue;
            if (known.value(preview ? QStringLiteral("previewed") : QStringLiteral("selected")).toBool())
                at = int(own.size());
            onAir = onAir || known.value(QStringLiteral("inProgram")).toBool();
            own.append(known.value(QStringLiteral("camera")));
        }
        if (own.isEmpty())
            return;
        if (camera == QLatin1String("@next") || camera == QLatin1String("@previous"))
            camera = own[(at + (camera == QLatin1String("@next") ? 1 : own.size() - 1)) % own.size()].toString();
        if (where == QLatin1String("scene")) {
            engine->setSceneCamera(idOf(a, "scene"), source, camera);
        } else if (where == QLatin1String("transition") && engine->studioMode() && onAir) {
            if (!camera.isEmpty() && engine->cameraState(source, {}).value(QStringLiteral("camera")).toString() == camera)
                return; /* there already */
            /* The program's own scene with the other camera, taken. */
            engine->activateSceneById(engine->programSceneId());
            if (engine->selectCamera(source, camera, QStringLiteral("preview")))
                engine->transitionWith(idOf(a, "transition"), numberOf(a, "ms") > 0 ? int(numberOf(a, "ms")) : -1);
        } else {
            engine->selectCamera(source, camera, preview ? QStringLiteral("preview") : QStringLiteral("program"));
        }
    } else if (type == QLatin1String("setmove")) {
        engine->cameraControl(source, camera, textOf(a, "action"), numberOf(a, "seconds"));
    } else if (type == QLatin1String("setmotion")) {
        const QString what = textOf(a, "what");
        const QVariantMap now = engine->cameraState(source, camera);
        if (what == QLatin1String("mode")) {
            engine->setCameraSetting(source, camera, what, textOf(a, "mode"));
        } else if (what == QLatin1String("reverse")) {
            const QString to = textOf(a, "reverse");
            engine->setCameraSetting(source, camera, what,
                                     to == QLatin1String("toggle") ? !now.value(what).toBool()
                                                                   : to == QLatin1String("backwards"));
        } else if (what == QLatin1String("speed")) {
            engine->setCameraSetting(source, camera, what, numberOf(a, "speed", 100));
        } else {
            const QString to = textOf(a, "auto");
            engine->setCameraSetting(source, camera, QStringLiteral("auto"),
                                     to == QLatin1String("toggle") ? !now.value(QStringLiteral("auto")).toBool()
                                                                   : to == QLatin1String("on"));
        }
    } else if (type == QLatin1String("setframing")) {
        const QString how = textOf(a, "how"), id = textOf(a, "field");
        if (how == QLatin1String("reset"))
            engine->resetCameraAdjust(source, camera);
        else if (how == QLatin1String("add"))
            engine->adjustCamera(source, camera, id, numberOf(a, framingKey(true, id).constData()));
        else
            engine->setCameraSetting(source, camera, id, numberOf(a, framingKey(false, id).constData()));
    } else if (type == QLatin1String("setcontent")) {
        const QString what = textOf(a, "what", QStringLiteral("scene")), place = textOf(a, "place");
        if (engine->sourceInfo(source).value(QStringLiteral("kindId")).toString() == QLatin1String("title")) {
            if (!place.isEmpty())
                engine->setTitleOption(source, QStringLiteral("mask.%1.scene").arg(place), textOf(a, "scene"));
        } else if (what == QLatin1String("set")) {
            /* As its settings do it: each set has its own cameras. */
            engine->setSourceSettings(source, {{QStringLiteral("set"), textOf(a, "set")},
                                               {QStringLiteral("camera"), QStringLiteral("wide")}});
        } else if (what == QLatin1String("blend")) {
            engine->setSourceSettings(source, {{textOf(a, "blend"), QString::number(qRound(numberOf(a, "amount")))}});
        } else if (what == QLatin1String("place") && !place.isEmpty()) {
            const PlaceField &known = placeField(textOf(a, "look"));
            const double value = numberOf(a, (QByteArray("look") + known.id).constData(), known.base);
            engine->setSourceSettings(source, {{place + QLatin1String(known.id),
                                                QString::number(std::clamp(value, known.from, known.to), 'f', 2)}});
        } else if (!place.isEmpty()) {
            engine->setSourceSettings(source, {{place, textOf(a, "scene")}});
        }
    }
}

void SceneSwitcher::perform(const QVariantMap &a, Runtime &runtime)
{
    EngineController *engine = EngineController::instance();
    OutputController *outputs = OutputController::instance();
    const QString type = textOf(a, "type");
    const QString action = textOf(a, "action");
    const int source = idOf(a, "source");
    /* "toggle", else on for the word that means on. */
    const auto wanted = [&](const QString &word, const char *onWord, bool current) {
        return word == QLatin1String("toggle") ? !current : word == QLatin1String(onWord);
    };

    if (ofPlugin(type)) {
        /* As the window shows it, also what it was never asked to keep. */
        QVariantMap settings = withDefaults(*this, QStringLiteral("actions"), a);
        for (QVariant &value : settings)
            if (value.typeId() == QMetaType::QString)
                value = expanded(value.toString());
        PluginManager::instance().runAutomation(pluginOf(type), idInPlugin(type), pluginSettings(settings));
    } else if (type == QLatin1String("scene") && engine) {
        int scene = idOf(a, "scene");
        if (scene == -1) {
            scene = m_sceneBefore;
        } else if (scene == -2 || scene == -3) {
            const QVariantList list = engine->scenes();
            for (int i = 0; i < list.size(); ++i)
                if (list[i].toMap().value(QStringLiteral("id")).toInt() == engine->programSceneId()) {
                    const int next = (i + (scene == -2 ? 1 : list.size() - 1)) % list.size();
                    scene = list[next].toMap().value(QStringLiteral("id")).toInt();
                    break;
                }
        }
        if (scene <= 0)
            return;
        if (textOf(a, "target") == QLatin1String("preview")) {
            if (engine->studioMode())
                engine->activateSceneById(scene);
        } else {
            goToScene(scene, &runtime, idOf(a, "transition"), int(numberOf(a, "ms")));
        }
    } else if (type == QLatin1String("transition") && engine) {
        if (idOf(a, "transition") > 0)
            engine->setCurrentTransition(idOf(a, "transition"));
        if (numberOf(a, "ms") > 0)
            engine->setTransitionMs(int(numberOf(a, "ms")));
    } else if (type == QLatin1String("studio") && engine) {
        if (action == QLatin1String("take")) {
            if (engine->studioMode())
                engine->transition();
        } else {
            engine->setStudioMode(wanted(action, "on", engine->studioMode()));
        }
    } else if (type == QLatin1String("visible") && engine) {
        const int scene = idOf(a, "scene");
        const int state = engine->sceneItemState(scene, source);
        if (state < 0)
            return;
        const QVariant choice = a.value(QStringLiteral("visible"), true);
        const bool show = choice.toString() == QLatin1String("toggle") ? state == 0 : choice.toBool();
        const QString how = textOf(a, "transition", QStringLiteral("own"));
        if (how == QLatin1String("own")) {
            engine->setSceneItem(scene, source, show, nullptr);
        } else {
            const auto once = item_transition_from_json(
                {{QStringLiteral("kind"), how},
                 {QStringLiteral("direction"), textOf(a, "direction", QStringLiteral("left"))},
                 {QStringLiteral("ms"), int(numberOf(a, "ms", 300))}});
            engine->setSceneItem(scene, source, show, &once);
        }
    } else if (type == QLatin1String("lock") && engine) {
        const QVariantList list = engine->scenes();
        for (int i = 0; i < list.size(); ++i) {
            if (list[i].toMap().value(QStringLiteral("id")).toInt() != idOf(a, "scene"))
                continue;
            for (const QVariant &entry : engine->sceneLayers(i)) {
                const QVariantMap layer = entry.toMap();
                if (layer.value(QStringLiteral("source")).toInt() == source)
                    engine->setSceneLayer(i, layer.value(QStringLiteral("id")).toLongLong(), QStringLiteral("locked"),
                                          wanted(action, "lock", layer.value(QStringLiteral("locked")).toBool()));
            }
        }
    } else if (type == QLatin1String("filter") && engine && source > 0) {
        for (const char *kind : {"video", "audio"}) {
            const QString target = QStringLiteral("%1:%2").arg(QLatin1String(kind)).arg(source);
            QVariantList list = engine->filters(target);
            bool changed = false;
            for (QVariant &entry : list) {
                QVariantMap filter = entry.toMap();
                if (filter.value(QStringLiteral("name")).toString() != textOf(a, "filter"))
                    continue;
                const bool enabled = filter.value(QStringLiteral("enabled")).toBool();
                const bool next = wanted(action, "enable", enabled);
                changed = changed || next != enabled;
                filter.insert(QStringLiteral("enabled"), next);
                entry = filter;
            }
            if (changed)
                engine->setFilters(target, list);
        }
    } else if (type == QLatin1String("source") && engine && source > 0) {
        if (action == QLatin1String("stop") || action == QLatin1String("start"))
            engine->setSourceRunning(source, action == QLatin1String("start"));
        else if (action == QLatin1String("refresh"))
            engine->browserControl(source, action);
        else
            engine->restartSource(source);
    } else if (type == QLatin1String("media") && engine) {
        const QString what = action.isEmpty() ? QStringLiteral("restart") : action;
        if (what == QLatin1String("toggle"))
            engine->mediaControl(source, engine->mediaState(source).value(QStringLiteral("paused")).toBool()
                                             ? QStringLiteral("play")
                                             : QStringLiteral("pause"));
        else
            engine->mediaControl(source, what,
                                 what == QLatin1String("item") ? numberOf(a, "number", 1) - 1
                                                               : numberOf(a, "seconds"));
    } else if (type == QLatin1String("mute") && outputs) {
        const QString id = textOf(a, "channel");
        for (const QVariant &channel : outputs->allChannels())
            if (channel.toMap().value(QStringLiteral("id")).toString() == id)
                outputs->setChannelMuted(id, wanted(textOf(a, "state", QStringLiteral("mute")), "mute",
                                                    channel.toMap().value(QStringLiteral("muted")).toBool()));
    } else if (type == QLatin1String("volume") && outputs) {
        const QString id = textOf(a, "channel");
        for (const QVariant &channel : outputs->allChannels()) {
            if (channel.toMap().value(QStringLiteral("id")).toString() != id)
                continue;
            const qint64 ms = qint64(numberOf(a, "fade") * 1000.0);
            if (ms <= 0) {
                m_fades.erase(id);
                outputs->setChannelVolume(id, numberOf(a, "db"));
            } else {
                m_fades[id] = {channel.toMap().value(QStringLiteral("volumeDb")).toDouble(), numberOf(a, "db"),
                               QDateTime::currentMSecsSinceEpoch(), ms};
                m_fadeTimer.start();
            }
        }
    } else if (type == QLatin1String("offset") && outputs) {
        outputs->setChannelOffset(textOf(a, "channel"), numberOf(a, "ms"));
    } else if (type == QLatin1String("output") && outputs) {
        const QString kind = textOf(a, "output", QStringLiteral("record"));
        bool running = false;
        for (const QVariant &entry : outputs->outputs()) {
            const QVariantMap output = entry.toMap();
            running = running || (output.value(QStringLiteral("kind")).toString() == kind &&
                                  outputs->outputActive(output.value(QStringLiteral("id")).toString()));
        }
        if (wanted(action.isEmpty() ? QStringLiteral("start") : action, "start", running) != running)
            outputs->toggleKind(kind);
    } else if (type == QLatin1String("replaysave") && outputs) {
        for (const QVariant &entry : outputs->outputs()) {
            const QVariantMap output = entry.toMap();
            const QString id = output.value(QStringLiteral("id")).toString();
            if (output.value(QStringLiteral("kind")).toString() == QLatin1String("replay") && outputs->outputActive(id))
                outputs->saveReplay(id);
        }
    } else if (type == QLatin1String("key") && engine) {
        for (const QVariant &entry : engine->keys()) {
            const QVariantMap key = entry.toMap();
            if (key.value(QStringLiteral("key")).toInt() == idOf(a, "key"))
                engine->setKeyOn(idOf(a, "key"),
                                 wanted(action, "on", key.value(QStringLiteral("enabled")).toBool()));
        }
    } else if (type == QLatin1String("graphic") && engine) {
        const QString graphic = textOf(a, "graphic");
        if (action == QLatin1String("uncue"))
            engine->uncueGraphic(graphic);
        else
            engine->cueGraphic(graphic, -1);
    } else if (type.startsWith(QLatin1String("set")) && engine) {
        /* As the window shows it, also what it was never asked to keep. */
        performSet(withDefaults(*this, QStringLiteral("actions"), a));
    } else if (type == QLatin1String("run")) {
        const QString program = expanded(textOf(a, "program"));
        if (!program.isEmpty())
            QProcess::startDetached(program, QProcess::splitCommand(expanded(textOf(a, "args"))));
    } else if (type == QLatin1String("http")) {
        const QUrl url(expanded(textOf(a, "url")));
        if (!url.isValid() || !url.scheme().startsWith(QLatin1String("http")))
            return;
        if (!m_network)
            m_network = new QNetworkAccessManager(this);
        const QByteArray body = expanded(textOf(a, "body")).toUtf8();
        QNetworkRequest request(url);
        request.setTransferTimeout(10000);
        if (!body.isEmpty())
            request.setHeader(QNetworkRequest::ContentTypeHeader,
                              body.startsWith('{') || body.startsWith('[') ? QStringLiteral("application/json")
                                                                           : QStringLiteral("text/plain"));
        QNetworkReply *reply = m_network->sendCustomRequest(
            request, textOf(a, "method", QStringLiteral("GET")).toLatin1(), body);
        connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
    } else if (type == QLatin1String("file")) {
        QFile file(expanded(textOf(a, "path")));
        const bool append = textOf(a, "mode", QStringLiteral("append")) == QLatin1String("append");
        if (!file.fileName().isEmpty() &&
            file.open(QIODevice::WriteOnly | (append ? QIODevice::Append : QIODevice::Truncate)))
            file.write((expanded(textOf(a, "text")) + (append ? QStringLiteral("\n") : QString())).toUtf8());
    } else if (type == QLatin1String("clipboard")) {
        if (QClipboard *clipboard = QGuiApplication::clipboard())
            clipboard->setText(expanded(textOf(a, "text")));
    } else if (type == QLatin1String("log") && engine) {
        engine->logAutomation(expanded(textOf(a, "text")));
    } else if (type == QLatin1String("variable")) {
        const QString name = textOf(a, "name"), value = expanded(textOf(a, "value"));
        if (name.isEmpty())
            return;
        QString &held = m_variables[name];
        if (action == QLatin1String("add"))
            held = QString::number(held.toDouble() + value.toDouble());
        else if (action == QLatin1String("append"))
            held += value;
        else
            held = value;
    } else if (type == QLatin1String("macro")) {
        const int id = idOf(a, "macro");
        const int at = indexOfMacro(id);
        if (at < 0)
            return;
        QVariantMap macro = m_macros[at].toMap();
        const QString what = action.isEmpty() ? QStringLiteral("run") : action;
        if (what == QLatin1String("run")) {
            /* Its actions start at the next look, so macros that run each
             * other do not run away. */
            Runtime &other = m_runtime[id];
            other.script = macro.value(QStringLiteral("actions")).toList();
            other.resumeAt = QDateTime::currentMSecsSinceEpoch() + 1;
        } else {
            const bool enabled = macro.value(QStringLiteral("enabled"), true).toBool();
            const bool next = wanted(what, "enable", enabled);
            if (next == enabled)
                return;
            macro.insert(QStringLiteral("enabled"), next);
            m_macros[at] = macro;
            emit macrosChanged();
            store();
        }
    }
}

void SceneSwitcher::runScript(Runtime &runtime, qint64 now)
{
    while (!runtime.script.isEmpty() && now >= runtime.resumeAt) {
        const QVariantMap action = runtime.script.takeFirst().toMap();
        if (textOf(action, "type") == QLatin1String("wait")) {
            double seconds = std::max(0.0, numberOf(action, "seconds"));
            if (const double upTo = numberOf(action, "upTo"); upTo > seconds)
                seconds += QRandomGenerator::global()->generateDouble() * (upTo - seconds);
            runtime.resumeAt = now + qint64(seconds * 1000.0);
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

void SceneSwitcher::look()
{
    if (!m_started)
        return;
    /* From an action of a macro: after it. */
    if (m_looking)
        m_lookAgain = true;
    else
        tick();
}

void SceneSwitcher::tick()
{
    m_looking = true;
    lookAtMacros();
    m_looking = false;
    if (std::exchange(m_lookAgain, false))
        QTimer::singleShot(0, this, &SceneSwitcher::look);
}

void SceneSwitcher::lookAtMacros()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (!m_enabled || m_macros.isEmpty())
        return;
    m_front = foreground();
    m_processesKnown = false;
    const int program = EngineController::instance() ? EngineController::instance()->programSceneId() : 0;
    m_sceneMoved = m_scene != 0 && program != m_scene;
    if (program != m_scene) {
        m_sceneBefore = m_scene;
        m_scene = program;
    }
    bool changed = false;
    /* A copy: an action may turn a macro on or off. */
    const QVariantList macros = m_macros;
    for (const QVariant &entry : macros) {
        const QVariantMap macro = entry.toMap();
        const int id = macro.value(QStringLiteral("id")).toInt();
        Runtime &runtime = m_runtime[id];
        const bool enabled = macroById(id).value(QStringLiteral("enabled"), true).toBool();
        if (!enabled) {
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
            /* What still waits runs on: an action of its own (a scene switch)
             * may be what ended the conditions. */
        }
    }
    if (changed)
        emit activeChanged();
}
