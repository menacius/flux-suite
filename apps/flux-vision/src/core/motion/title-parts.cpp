#include "title-parts.h"

#include <QDataStream>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

namespace flux::vision {

namespace {

/* An LZ4 block of `size` bytes once it is read; empty when it is not one. */
QByteArray unpacked(const QByteArray &from, qsizetype size)
{
    QByteArray to;
    to.reserve(size);
    qsizetype at = 0;
    const auto byte = [&]() -> int { return at < from.size() ? quint8(from[at++]) : -1; };
    const auto length = [&](int first) -> qsizetype {
        qsizetype n = first;
        for (int more = first == 15 ? 255 : 0; more == 255;) {
            if ((more = byte()) < 0)
                return -1;
            n += more;
        }
        return n;
    };
    while (at < from.size()) {
        const int token = byte();
        const qsizetype plain = length(token >> 4);
        if (plain < 0 || plain > from.size() - at || to.size() + plain > size)
            return {};
        to.append(from.constData() + at, plain);
        at += plain;
        if (at == from.size())
            break;
        const int low = byte(), high = byte();
        const qsizetype back = low | high << 8, same = length(token & 15) + 4;
        if (high < 0 || back < 1 || back > to.size() || same < 4 || to.size() + same > size)
            return {};
        for (qsizetype i = 0; i < same; ++i)
            to.append(to[to.size() - back]);
    }
    return to.size() == size ? to : QByteArray();
}

/* title.json of a packed graphic (apps/flux-motion/Core/packed-title-format.cpp). */
QByteArray packed_title(QFile &file)
{
    constexpr quint32 kBlock = 1024 * 1024, kPlain = 0x80000000u;
    QDataStream stream(&file);
    stream.setByteOrder(QDataStream::LittleEndian);
    file.seek(8);
    quint32 version = 0, header = 0;
    quint64 at = 0, size = 0;
    stream >> version >> header >> at >> size;
    if (size > 16 * kBlock || at > quint64(file.size()) || !file.seek(qint64(at)))
        return {};
    for (const QJsonValue &entry : QJsonDocument::fromJson(file.read(qint64(size))).object().value("entries").toArray()) {
        if (entry["path"].toString() != QLatin1String("title.json"))
            continue;
        const qint64 whole = entry["size"].toString().toLongLong();
        if (whole > 512ll * kBlock || !file.seek(entry["offset"].toString().toLongLong()))
            return {};
        QByteArray out;
        while (out.size() < whole) {
            quint32 raw = 0, kept = 0;
            stream >> raw >> kept;
            const quint32 stored = kept & ~kPlain;
            if (stream.status() != QDataStream::Ok || !raw || raw > kBlock || !stored || stored > kBlock * 2)
                return {};
            const QByteArray block = file.read(stored), part = kept & kPlain ? block : unpacked(block, raw);
            if (part.size() != qsizetype(raw))
                return {};
            out += part;
        }
        return out;
    }
    return {};
}

/* Whether anything in it changes with time. */
bool moves(const QJsonValue &value)
{
    if (value.isArray()) {
        const QJsonArray array = value.toArray();
        return std::any_of(array.begin(), array.end(), [](const QJsonValue &v) { return moves(v); });
    }
    const QJsonObject object = value.toObject();
    for (auto it = object.begin(); it != object.end(); ++it) {
        if ((it.key() == QLatin1String("keyframes") || it.key() == QLatin1String("animators") || it.key() == QLatin1String("transitions")) &&
            !it.value().toArray().isEmpty())
            return true;
        if ((it.value().isObject() || it.value().isArray()) && moves(it.value()))
            return true;
    }
    return false;
}

} // namespace

TitleParts title_parts(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QJsonObject root =
        QJsonDocument::fromJson(file.peek(8) == "FXMPACK1" ? packed_title(file) : file.readAll()).object();
    const QJsonObject title = root.contains("title") ? root.value("title").toObject() : root.value("titles").toArray().first().toObject();
    const int mode = title.value("playback_mode").toInt();
    const double length = title.value("duration").toDouble();
    if ((mode != 1 && mode != 2) || length <= 0)
        return {};
    TitleParts parts;
    parts.length = length;
    parts.begin = std::clamp(title.value(mode == 1 ? "loop_start" : "pause_time").toDouble(), 0.0, length);
    parts.end = std::clamp(title.value(mode == 1 ? "loop_end" : "pause_time").toDouble(), parts.begin, length);
    bool lives = false;
    for (const QJsonValue &layer : title.value("layers").toArray())
        lives = lives || layer["in_time"].toDouble() > 0.001 || layer["out_time"].toDouble(length) < length - 0.001;
    return lives || moves(title) ? parts : TitleParts{};
}

TitleSpan title_span(const TitleParts &parts, const Clip &clip, const Rate &rate)
{
    const double start = double(clip.start), end = double(clip.end()), until = title_until(clip, rate);
    if (!parts.any() || clip.reverse || clip.speed <= 0 || until <= 0)
        return {start, end};
    const auto frame = [&](double time) { return std::clamp(start + (time - clip.in) / (rate.seconds(1) * clip.speed), start, end); };
    const double leave = until - (parts.length - parts.end);
    const double out = frame(leave);
    return {std::min(frame(parts.begin), out), out};
}

} // namespace flux::vision
