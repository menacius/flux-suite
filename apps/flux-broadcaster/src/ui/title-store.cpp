#include "title-store.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>

#include <cctype>
#include <cstdint>

namespace titlestore {

QString root()
{
    const QString config = qEnvironmentVariable("FLUX_BROADCASTER_MOTION_CONFIG");
    if (!config.isEmpty())
        return config;
    /* AppConfigLocation of the application "FluxMotion" / "Flux Motion". */
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) +
           QStringLiteral("/FluxMotion/Flux Motion");
}

QString legacyScope()
{
    /* What the title server used: the editor's default, or the scope tests pin. */
    return qEnvironmentVariableIsEmpty("FLUX_BROADCASTER_MOTION_CONFIG") ? QStringLiteral("Standalone Editor")
                                                                         : QStringLiteral("Flux Broadcaster");
}

QString newScope()
{
    return QStringLiteral("Flux Broadcaster ") + QUuid::createUuid().toString(QUuid::Id128).left(12);
}

QString fileStem(const QString &scope)
{
    const QByteArray bytes = scope.toUtf8();
    QString safe;
    std::uint64_t hash = 14695981039346656037ull; /* FNV-1a */
    for (const char c : bytes) {
        const auto ch = static_cast<unsigned char>(c);
        hash ^= ch;
        hash *= 1099511628211ull;
        if (safe.size() < 80) {
            const bool keep = (ch < 128 && std::isalnum(ch)) || ch == '-' || ch == '_' || ch == '.';
            safe += keep ? QLatin1Char(char(ch)) : QLatin1Char('_');
        }
    }
    if (safe.isEmpty())
        safe = QStringLiteral("scene-collection");
    return safe + QLatin1Char('-') + QStringLiteral("%1").arg(hash, 16, 16, QLatin1Char('0'));
}

void copy(const QString &from, const QString &to)
{
    if (from.isEmpty() || to.isEmpty() || from == to)
        return;
    for (const char *folder : {"scene-collection-titles", "scene-collection-variables",
                               "scene-collection-data-sources"}) {
        const QString directory = root() + QLatin1Char('/') + QLatin1String(folder);
        const QString source = directory + QLatin1Char('/') + fileStem(from) + QStringLiteral(".json");
        const QString target = directory + QLatin1Char('/') + fileStem(to) + QStringLiteral(".json");
        if (QFileInfo::exists(source) && !QFileInfo::exists(target))
            QFile::copy(source, target);
    }
}

namespace {

QJsonObject readObject(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

} // namespace

void separate(const QString &collectionFile)
{
    QJsonObject collection = readObject(collectionFile);
    const QString scope = collection.value(QStringLiteral("titleScope")).toString();
    if (scope.isEmpty())
        return; /* given one when it is first loaded */
    const QFileInfo info(collectionFile);
    bool shared = false;
    for (const QFileInfo &other : info.dir().entryInfoList({QStringLiteral("*.json")}, QDir::Files))
        shared = shared || (other.fileName().compare(info.fileName(), Qt::CaseInsensitive) != 0 &&
                            readObject(other.filePath()).value(QStringLiteral("titleScope")).toString() == scope);
    if (!shared)
        return;
    const QString own = newScope();
    copy(scope, own);
    collection.insert(QStringLiteral("titleScope"), own);
    QSaveFile file(collectionFile);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(collection).toJson());
        file.commit();
    }
}

} // namespace titlestore
