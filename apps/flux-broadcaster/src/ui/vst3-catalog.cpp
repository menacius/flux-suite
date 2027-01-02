#include "vst3-catalog.h"

#include "../engine/media/vst3-host.h"
#include "workspace.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSaveFile>

#include <cstdio>

using namespace flux::broadcaster;

namespace {

const char kMarker[] = "FLUX-VST3:";

void find(const QString &folder, QStringList &files, int depth)
{
    const QDir dir(folder);
    for (const QFileInfo &info : dir.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (info.fileName().endsWith(QLatin1String(".vst3"), Qt::CaseInsensitive))
            files << info.absoluteFilePath();
        else if (info.isDir() && depth < 4)
            find(info.absoluteFilePath(), files, depth + 1);
    }
}

QJsonArray scan(const QString &path)
{
    QProcess process;
    process.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--vst3-scan"), path});
    if (!process.waitForFinished(20000)) {
        process.kill();
        process.waitForFinished();
        return {};
    }
    const QByteArray out = process.readAllStandardOutput();
    const qsizetype at = out.lastIndexOf(kMarker);
    return at < 0 ? QJsonArray() : QJsonDocument::fromJson(out.mid(at + qsizetype(sizeof kMarker) - 1)).array();
}

} // namespace

int vst3ScanMain(const QString &path)
{
    QJsonArray classes;
    for (const media::Vst3Class &found : media::vst3_probe(path.toStdString()))
        classes.append(QJsonObject{{QStringLiteral("id"), QString::fromStdString(found.id)},
                                   {QStringLiteral("name"), QString::fromStdString(found.name)},
                                   {QStringLiteral("vendor"), QString::fromStdString(found.vendor)}});
    const QByteArray json = QJsonDocument(classes).toJson(QJsonDocument::Compact);
    std::printf("\n%s%s\n", kMarker, json.constData());
    std::fflush(stdout);
    /* Not the plugin's own tidying up: some crash there. */
    std::_Exit(0);
}

const QList<Vst3Entry> &vst3Catalog()
{
    static const QList<Vst3Entry> list = [] {
        QList<Vst3Entry> entries;
        if (!media::vst3_available())
            return entries;
        QStringList files;
        const QString own = qEnvironmentVariable("FLUX_BROADCASTER_VST3");
        if (!own.isEmpty()) {
            find(own, files, 0); /* tests: only theirs */
        } else {
            find(qEnvironmentVariable("COMMONPROGRAMFILES") + QStringLiteral("/VST3"), files, 0);
            find(qEnvironmentVariable("LOCALAPPDATA") + QStringLiteral("/Programs/Common/VST3"), files, 0);
        }
        const QString cachePath = Workspace::dataRootPath() + QStringLiteral("/vst3.json");
        QJsonObject cache;
        if (QFile file(cachePath); file.open(QIODevice::ReadOnly))
            cache = QJsonDocument::fromJson(file.readAll()).object();
        QJsonObject kept;
        for (const QString &path : files) {
            const QString stamp = QFileInfo(path).lastModified().toString(Qt::ISODate);
            QJsonObject entry = cache.value(path).toObject();
            if (entry.value(QStringLiteral("modified")).toString() != stamp)
                entry = {{QStringLiteral("modified"), stamp}, {QStringLiteral("classes"), scan(path)}};
            kept.insert(path, entry);
            for (const QJsonValue &value : entry.value(QStringLiteral("classes")).toArray()) {
                const QJsonObject found = value.toObject();
                entries.append({path, found.value(QStringLiteral("id")).toString(),
                                found.value(QStringLiteral("name")).toString(),
                                found.value(QStringLiteral("vendor")).toString()});
            }
        }
        QDir().mkpath(Workspace::dataRootPath());
        if (QSaveFile file(cachePath); file.open(QIODevice::WriteOnly)) {
            file.write(QJsonDocument(kept).toJson());
            file.commit();
        }
        std::sort(entries.begin(), entries.end(), [](const Vst3Entry &a, const Vst3Entry &b) {
            return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
        });
        return entries;
    }();
    return list;
}
