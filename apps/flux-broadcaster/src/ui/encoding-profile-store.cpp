#include "encoding-profile-store.h"

#include "workspace.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QUuid>
#include <QtQml/qqmlengine.h>

#include <algorithm>

using flux::broadcaster::media::EncodingProfile;

namespace {

EncodingProfiles *g_profiles = nullptr;

QString text(const std::string &value)
{
    return QString::fromStdString(value);
}

QVariantMap to_map(const EncodingProfile &p)
{
    return {{QStringLiteral("id"), text(p.id)},
            {QStringLiteral("name"), text(p.name)},
            {QStringLiteral("platform"), text(p.platform)},
            {QStringLiteral("recording"), p.recording},
            {QStringLiteral("width"), p.width},
            {QStringLiteral("height"), p.height},
            {QStringLiteral("codec"), text(p.codec)},
            {QStringLiteral("color"), text(p.color)},
            {QStringLiteral("rateControl"), text(p.rateControl)},
            {QStringLiteral("bitrate"), p.bitrate},
            {QStringLiteral("highBitrate"), p.highBitrate},
            {QStringLiteral("cq"), p.cq},
            {QStringLiteral("preset"), p.preset},
            {QStringLiteral("keyframeSeconds"), p.keyframeSeconds},
            {QStringLiteral("audioBitrate"), p.audioBitrate}};
}

/* One setting of a profile, kept within what the encoder takes. */
void apply(EncodingProfile &p, const QString &key, const QVariant &value)
{
    const auto one_of = [&value](std::initializer_list<const char *> allowed, std::string &into) {
        const std::string wanted = value.toString().toStdString();
        for (const char *option : allowed)
            if (wanted == option)
                into = wanted;
    };
    if (key == QLatin1String("recording"))
        p.recording = value.toBool();
    else if (key == QLatin1String("platform")) {
        one_of({"", "youtube", "twitch", "facebook", "kick"}, p.platform);
    } else if (key == QLatin1String("size")) {
        const QStringList parts = value.toString().split(QLatin1Char('x'));
        const int width = parts.size() == 2 ? parts[0].toInt() : 0;
        const int height = parts.size() == 2 ? parts[1].toInt() : 0;
        const bool valid = width >= 16 && width <= 7680 && height >= 16 && height <= 7680;
        p.width = valid ? width : 0;
        p.height = valid ? height : 0;
    } else if (key == QLatin1String("codec")) {
        one_of({"h264", "hevc", "av1"}, p.codec);
        if (p.codec == "h264")
            p.color = "sdr";
    } else if (key == QLatin1String("color")) {
        one_of({"sdr", "sdr10", "pq", "hlg"}, p.color);
        if (p.color != "sdr" && p.codec == "h264")
            p.codec = "hevc";
    } else if (key == QLatin1String("rateControl"))
        one_of({"cbr", "vbr", "cqp"}, p.rateControl);
    else if (key == QLatin1String("bitrate"))
        p.bitrate = std::clamp(value.toInt(), 500, 200000);
    else if (key == QLatin1String("highBitrate"))
        p.highBitrate = value.toInt() <= 0 ? 0 : std::clamp(value.toInt(), 500, 200000);
    else if (key == QLatin1String("cq"))
        p.cq = std::clamp(value.toInt(), 1, 51);
    else if (key == QLatin1String("preset"))
        p.preset = std::clamp(value.toInt(), 1, 7);
    else if (key == QLatin1String("keyframeSeconds"))
        p.keyframeSeconds = std::clamp(value.toDouble(), 0.5, 10.0);
    else if (key == QLatin1String("audioBitrate"))
        p.audioBitrate = std::clamp(value.toInt(), 64, 320);
}

} // namespace

EncodingProfiles *EncodingProfiles::instance()
{
    if (!g_profiles)
        g_profiles = new EncodingProfiles;
    return g_profiles;
}

EncodingProfiles *EncodingProfiles::create(QQmlEngine *, QJSEngine *)
{
    EncodingProfiles *profiles = instance();
    QJSEngine::setObjectOwnership(profiles, QJSEngine::CppOwnership);
    return profiles;
}

EncodingProfiles::EncodingProfiles()
{
    load();
}

QString EncodingProfiles::path() const
{
    return Workspace::instance()->dataRoot() + QStringLiteral("/encoding-profiles.json");
}

void EncodingProfiles::load()
{
    QFile file(path());
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonArray array = QJsonDocument::fromJson(file.readAll()).object().value(QStringLiteral("profiles")).toArray();
    for (const QJsonValue &value : array) {
        const QJsonObject o = value.toObject();
        EncodingProfile p;
        p.id = o.value(QStringLiteral("id")).toString().toStdString();
        const QString name = o.value(QStringLiteral("name")).toString().trimmed();
        if (p.id.empty() || name.isEmpty())
            continue;
        p.name = name.toStdString();
        /* The codec before the colour, which may need another one. */
        for (const char *key : {"recording", "platform", "codec", "color", "rateControl", "bitrate", "highBitrate", "cq",
                                "preset", "keyframeSeconds", "audioBitrate"})
            if (o.contains(QLatin1String(key)))
                apply(p, QLatin1String(key), o.value(QLatin1String(key)).toVariant());
        apply(p, QStringLiteral("size"),
              QStringLiteral("%1x%2").arg(o.value(QStringLiteral("width")).toInt()).arg(o.value(QStringLiteral("height")).toInt()));
        m_own.push_back(std::move(p));
    }
}

void EncodingProfiles::save() const
{
    QJsonArray array;
    for (const EncodingProfile &p : m_own)
        array.append(QJsonObject::fromVariantMap(to_map(p)));
    QDir().mkpath(QFileInfo(path()).absolutePath());
    QSaveFile file(path());
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(QJsonObject{{QStringLiteral("profiles"), array}}).toJson());
        file.commit();
    }
}

std::vector<EncodingProfile> EncodingProfiles::all() const
{
    std::vector<EncodingProfile> list = flux::broadcaster::media::builtin_encoding_profiles();
    list.insert(list.end(), m_own.begin(), m_own.end());
    return list;
}

bool EncodingProfiles::find(const QString &id, EncodingProfile &profile) const
{
    const std::string wanted = id.toStdString();
    for (const EncodingProfile &p : all())
        if (p.id == wanted) {
            profile = p;
            return true;
        }
    return false;
}

QString EncodingProfiles::displayName(const EncodingProfile &p) const
{
    /* The other built-in names are the same in every language. */
    if (p.id == "record-high")
        return tr("Recording: high quality");
    if (p.id == "record-small")
        return tr("Recording: smaller files (HEVC)");
    if (p.id == "record-master")
        return tr("Recording: near lossless");
    if (p.id == "record-av1")
        return tr("Recording: smallest files (AV1)");
    if (p.id == "vertical-1080p30")
        return tr("Vertical 1080×1920");
    return text(p.name);
}

QString EncodingProfiles::summary(const EncodingProfile &p, int fps)
{
    QStringList parts;
    parts << (p.width > 0 ? QStringLiteral("%1×%2").arg(p.width).arg(p.height) : tr("Source size"));
    parts << (p.codec == "h264" ? QStringLiteral("H.264") : p.codec == "hevc" ? QStringLiteral("HEVC") : QStringLiteral("AV1"));
    if (p.color != "sdr")
        parts << (p.color == "pq" ? QStringLiteral("HDR10") : p.color == "hlg" ? QStringLiteral("HLG") : tr("10-bit"));
    if (p.rateControl == "cqp") {
        parts << tr("CQ %1").arg(p.cq);
    } else {
        const int bitrate = fps > 0 ? flux::broadcaster::media::profile_bitrate(p, fps) : p.bitrate;
        QString rate = tr("%1 %2 kbps").arg(text(p.rateControl).toUpper()).arg(bitrate);
        if (fps <= 0 && p.highBitrate > 0 && p.highBitrate != p.bitrate)
            rate += QLatin1Char(' ') + tr("(%1 at 60 fps)").arg(p.highBitrate);
        parts << rate;
    }
    parts << tr("audio %1 kbps").arg(p.audioBitrate);
    return parts.join(QStringLiteral(" · "));
}

QVariantList EncodingProfiles::profiles() const
{
    const std::size_t builtin = flux::broadcaster::media::builtin_encoding_profiles().size();
    QVariantList list;
    const std::vector<EncodingProfile> every = all();
    for (std::size_t i = 0; i < every.size(); ++i) {
        QVariantMap map = to_map(every[i]);
        map[QStringLiteral("name")] = displayName(every[i]);
        map[QStringLiteral("builtin")] = i < builtin;
        map[QStringLiteral("summary")] = summary(every[i]);
        list.append(map);
    }
    return list;
}

QString EncodingProfiles::freeName(const QString &wanted) const
{
    const QString base = wanted.trimmed().isEmpty() ? tr("My profile") : wanted.trimmed();
    QStringList used;
    for (const EncodingProfile &p : all())
        used << displayName(p);
    QString name = base;
    for (int n = 2; used.contains(name, Qt::CaseInsensitive); ++n)
        name = QStringLiteral("%1 (%2)").arg(base).arg(n);
    return name;
}

QString EncodingProfiles::addProfile(EncodingProfile profile)
{
    profile.id = ("own-" + QUuid::createUuid().toString(QUuid::WithoutBraces).left(12)).toStdString();
    profile.name = freeName(text(profile.name)).toStdString();
    const QString id = text(profile.id);
    m_own.push_back(std::move(profile));
    save();
    emit changed();
    return id;
}

QString EncodingProfiles::add(const QString &name, const QString &from, bool recording)
{
    EncodingProfile profile;
    if (!find(from, profile)) {
        profile.recording = recording;
        if (recording) {
            profile.rateControl = "cqp";
        } else {
            profile.width = 1920;
            profile.height = 1080;
        }
    }
    profile.name = name.toStdString();
    return addProfile(std::move(profile));
}

void EncodingProfiles::set(const QString &id, const QString &key, const QVariant &value)
{
    for (EncodingProfile &p : m_own) {
        if (text(p.id) != id)
            continue;
        if (key == QLatin1String("name")) {
            const QString wanted = value.toString().trimmed();
            if (wanted.isEmpty() || wanted == text(p.name))
                return;
            p.name = freeName(wanted).toStdString();
        } else {
            apply(p, key, value);
        }
        save();
        emit changed();
        return;
    }
}

void EncodingProfiles::remove(const QString &id)
{
    if (std::erase_if(m_own, [&id](const EncodingProfile &p) { return text(p.id) == id; }) == 0)
        return;
    save();
    emit changed();
}
