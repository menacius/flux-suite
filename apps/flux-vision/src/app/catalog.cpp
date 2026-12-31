#include "catalog.h"

#include "filter-catalog.h"

#include "core/plugins.h"
#include "core/render/transitions.h"

#include <QCoreApplication>

namespace flux::vision::catalog {

namespace {

struct Names {
    Q_DECLARE_TR_FUNCTIONS(Catalog)
};

/* The Broadcaster's filters as effects: without what only it has. */
QVariantList effects(const QString &type)
{
    QVariantList list;
    for (const QVariant &entry : FilterCatalog::kinds(type)) {
        QVariantMap kind = entry.toMap();
        QVariantList params;
        for (const QVariant &p : kind.value(QStringLiteral("params")).toList()) {
            QVariantMap param = p.toMap();
            const QString t = param.value(QStringLiteral("type")).toString();
            if (t == QLatin1String("sidechain") || t == QLatin1String("vsteditor"))
                continue;
            if (kind.value(QStringLiteral("kind")) == QLatin1String("dynamic_mask") &&
                param.value(QStringLiteral("key")) == QLatin1String("source")) {
                param[QStringLiteral("type")] = QStringLiteral("track");
                param[QStringLiteral("label")] = Names::tr("Mask from track");
            }
            params.append(param);
        }
        if (kind.value(QStringLiteral("kind")) == QLatin1String("dynamic_mask"))
            kind[QStringLiteral("label")] = Names::tr("Track matte");
        kind[QStringLiteral("params")] = params;
        kind[QStringLiteral("id")] = kind.value(QStringLiteral("kind"));
        if (kind.value(QStringLiteral("group")).toString().isEmpty())
            kind[QStringLiteral("group")] = type == QLatin1String("audio") ? Names::tr("Sound") : Names::tr("Other");
        list.append(kind);
    }
    return list;
}

} // namespace

void load(QVariantList &video, QVariantList &audio, QVariantList &list)
{
    video = effects(QStringLiteral("video"));
    audio = effects(QStringLiteral("audio"));
    for (const plugins::ShaderEffect &effect : plugins::effects())
        video.append(QVariantMap{{QStringLiteral("id"), effect.id},
                                 {QStringLiteral("kind"), QStringLiteral("custom_shader")},
                                 {QStringLiteral("label"), effect.name},
                                 {QStringLiteral("group"), effect.group},
                                 {QStringLiteral("params"), effect.params},
                                 {QStringLiteral("plugin"), true},
                                 {QStringLiteral("text"), QVariantMap{{QStringLiteral("file"), effect.file},
                                                                      {QStringLiteral("plugin"), effect.id}}}});
    list.clear();
    for (const plugins::Info &info : plugins::list())
        list.append(QVariantMap{{QStringLiteral("name"), info.name},
                                {QStringLiteral("title"), info.title},
                                {QStringLiteral("version"), info.version},
                                {QStringLiteral("author"), info.author},
                                {QStringLiteral("description"), info.description},
                                {QStringLiteral("error"), info.error},
                                {QStringLiteral("enabled"), info.enabled},
                                {QStringLiteral("offers"), info.offers}});
}

QVariantList transition_params(const QString &id)
{
    QVariantList list;
    if (const TransitionKind *kind = transition_kind(id))
        for (const TransitionParam &p : kind->params)
            list.append(QVariantMap{{QStringLiteral("key"), p.key},
                                    {QStringLiteral("label"), p.label},
                                    {QStringLiteral("type"), p.type},
                                    {QStringLiteral("min"), p.min},
                                    {QStringLiteral("max"), p.max},
                                    {QStringLiteral("step"), p.step},
                                    {QStringLiteral("value"), p.value},
                                    {QStringLiteral("unit"), p.unit},
                                    {QStringLiteral("options"), p.options}});
    return list;
}

QVariantList transitions()
{
    QVariantList list;
    for (const TransitionKind &kind : transition_kinds())
        list.append(QVariantMap{{QStringLiteral("id"), kind.id},
                                {QStringLiteral("label"), kind.name},
                                {QStringLiteral("group"), kind.group},
                                {QStringLiteral("audio"), false},
                                {QStringLiteral("plugin"), !kind.shader.isEmpty()}});
    const auto sound = [&](const char *id, const QString &label) {
        list.append(QVariantMap{{QStringLiteral("id"), QLatin1String(id)},
                                {QStringLiteral("label"), label},
                                {QStringLiteral("group"), Names::tr("Crossfades (sound)")},
                                {QStringLiteral("audio"), true},
                                {QStringLiteral("plugin"), false}});
    };
    sound("constant_power", Names::tr("Constant power"));
    sound("constant_gain", Names::tr("Constant gain"));
    sound("exponential", Names::tr("Exponential fade"));
    return list;
}

QVariantList blend_modes()
{
    /* As the engine's ids (scene.h) and Flux Broadcaster's names. */
    const QList<QPair<const char *, QString>> modes = {
        {"normal", Names::tr("Normal")},          {"additive", Names::tr("Additive")},   {"subtract", Names::tr("Subtract")},
        {"screen", Names::tr("Screen")},     {"multiply", Names::tr("Multiply")},   {"lighten", Names::tr("Lighten")},
        {"darken", Names::tr("Darken")}};
    QVariantList list;
    for (const auto &[id, label] : modes)
        list.append(QVariantMap{{QStringLiteral("id"), QLatin1String(id)}, {QStringLiteral("label"), label}});
    return list;
}

} // namespace flux::vision::catalog
