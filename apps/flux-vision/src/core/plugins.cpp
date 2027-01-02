#include "plugins.h"

#include "render/transitions.h"

#include "engine/plugins/plugin-manager.h"

#include <QCoreApplication>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>

namespace flux::vision::plugins {

namespace {

struct Names {
    Q_DECLARE_TR_FUNCTIONS(Plugins)
};

QList<Info> g_list;
QList<ShaderEffect> g_effects;

QString text(const std::string &s) { return QString::fromStdString(s); }

TransitionParam param_of(const QJsonObject &json, int index)
{
    TransitionParam param;
    param.key = json.value("key").toString(QStringLiteral("p%1").arg(index + 1));
    param.label = json.value("label").toString(param.key);
    param.type = json.value("type").toString(QStringLiteral("number"));
    param.min = json.value("min").toDouble(0);
    param.max = json.value("max").toDouble(param.type == QLatin1String("color") ? 0xffffff : 100);
    param.step = json.value("step").toDouble(1);
    param.unit = json.value("unit").toString();
    const QJsonValue value = json.value("value");
    param.value = value.isString() ? double(value.toString().remove(QLatin1Char('#')).toUInt(nullptr, 16)) : value.toDouble();
    for (const QJsonValue &option : json.value("options").toArray())
        param.options << option.toString();
    return param;
}

void load_folder(const QDir &folder, const QStringList &disabled)
{
    Info info;
    info.name = folder.dirName();
    info.title = info.name;
    info.path = folder.absolutePath();
    if (std::any_of(g_list.cbegin(), g_list.cend(), [&](const Info &i) { return i.name == info.name; }))
        return;
    QFile file(folder.filePath(QStringLiteral("plugin.json")));
    QJsonParseError wrong{};
    QJsonObject json;
    if (file.open(QIODevice::ReadOnly))
        json = QJsonDocument::fromJson(file.readAll(), &wrong).object();
    info.title = json.value("name").toString(info.name);
    info.version = json.value("version").toString();
    info.author = json.value("author").toString();
    info.description = json.value("description").toString();
    if (disabled.contains(info.name, Qt::CaseInsensitive)) {
        info.enabled = false;
        g_list.append(info);
        return;
    }
    if (wrong.error != QJsonParseError::NoError) {
        info.error = QStringLiteral("plugin.json: ") + wrong.errorString();
        g_list.append(info);
        return;
    }
    QStringList problems;
    for (const QJsonValue &entry : json.value("transitions").toArray()) {
        const QJsonObject t = entry.toObject();
        TransitionKind kind;
        kind.id = info.name + QLatin1Char('.') + t.value("id").toString();
        kind.name = t.value("name").toString(t.value("id").toString());
        kind.group = t.value("group").toString(info.title);
        kind.shader = folder.absoluteFilePath(t.value("shader").toString());
        for (const QJsonValue &p : t.value("params").toArray())
            kind.params.append(param_of(p.toObject(), int(kind.params.size())));
        QString error;
        if (add_transition_kind(kind, &error))
            info.offers << Names::tr("transition %1").arg(kind.name);
        else
            problems << kind.name + QStringLiteral(": ") + error;
    }
    for (const QJsonValue &entry : json.value("effects").toArray()) {
        const QJsonObject e = entry.toObject();
        ShaderEffect effect;
        effect.id = info.name + QLatin1Char('/') + e.value("id").toString();
        effect.name = e.value("name").toString(e.value("id").toString());
        effect.group = e.value("group").toString(info.title);
        effect.file = folder.absoluteFilePath(e.value("shader").toString());
        if (!QFileInfo::exists(effect.file)) {
            problems << effect.name + QStringLiteral(": ") + Names::tr("its shader is missing");
            continue;
        }
        for (const QJsonValue &p : e.value("params").toArray()) {
            if (effect.params.size() == 4)
                break;
            const TransitionParam param = param_of(p.toObject(), int(effect.params.size()));
            effect.params.append(QVariantMap{{QStringLiteral("key"), QStringLiteral("p%1").arg(effect.params.size() + 1)},
                                             {QStringLiteral("label"), param.label},
                                             {QStringLiteral("type"), param.type},
                                             {QStringLiteral("min"), param.min},
                                             {QStringLiteral("max"), param.max},
                                             {QStringLiteral("step"), param.step},
                                             {QStringLiteral("value"), param.value},
                                             {QStringLiteral("unit"), param.unit},
                                             {QStringLiteral("options"), param.options}});
        }
        g_effects.append(effect);
        info.offers << Names::tr("effect %1").arg(effect.name);
    }
    info.error = problems.join(QLatin1Char('\n'));
    g_list.append(info);
}

} // namespace

QStringList folders()
{
    QStringList list{QCoreApplication::applicationDirPath() + QStringLiteral("/plugins")};
    /* The renderer that Flux Encoder runs has the program's name, and finds
     * the same ones. */
    const QString data = qEnvironmentVariable("FLUX_VISION_DATA");
    list << (data.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) : data) +
                QStringLiteral("/plugins");
    if (const QString more = qEnvironmentVariable("FLUX_VISION_PLUGINS"); !more.isEmpty())
        list += more.split(QLatin1Char(';'), Qt::SkipEmptyParts);
    return list;
}

void load(const QStringList &where, const QStringList &disabled)
{
    auto &manager = broadcaster::engine::PluginManager::instance();
    std::vector<std::string> off;
    for (const QString &name : disabled)
        off.push_back(name.toStdString());
    manager.setDisabled(off);
    for (const QString &path : where) {
        const QDir folder(path);
        if (!folder.exists())
            continue;
        manager.loadFolder(QDir::toNativeSeparators(folder.absolutePath()).toStdString());
        for (const QString &name : folder.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name))
            if (QFileInfo::exists(folder.filePath(name + QStringLiteral("/plugin.json"))))
                load_folder(QDir(folder.filePath(name)), disabled);
    }
    for (const auto &plugin : manager.plugins()) {
        Info info;
        info.name = text(plugin.name);
        info.title = plugin.title.empty() ? info.name : text(plugin.title);
        info.version = text(plugin.version);
        info.author = text(plugin.author);
        info.description = text(plugin.description);
        info.error = text(plugin.error);
        info.path = text(plugin.path);
        info.enabled = !plugin.disabled;
        for (const std::string &offer : plugin.offers)
            info.offers << text(offer);
        g_list.append(info);
    }
}

const QList<Info> &list() { return g_list; }
const QList<ShaderEffect> &effects() { return g_effects; }

void resolve(Project &project)
{
    const auto each = [](QList<Effect> &list) {
        for (Effect &effect : list) {
            const QString id = effect.text.value(QStringLiteral("plugin"));
            if (id.isEmpty())
                continue;
            for (const ShaderEffect &known : std::as_const(g_effects))
                if (known.id == id)
                    effect.text[QStringLiteral("file")] = known.file;
        }
    };
    for (Sequence &sequence : project.sequences)
        for (Track &track : sequence.tracks)
            for (Clip &clip : track.clips)
                if (!std::as_const(clip).effects.isEmpty())
                    each(clip.effects);
}

} // namespace flux::vision::plugins
