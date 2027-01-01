#pragma once

/* Where Flux Vision keeps its own things. The class has the name and the parts
 * of the Broadcaster's that the files shared with it use (theme-manager,
 * app-settings, vst3-catalog). FLUX_VISION_DATA puts it elsewhere (tests). */

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QString>
#include <QTemporaryFile>

class Workspace {
public:
    static Workspace *instance()
    {
        static Workspace workspace;
        return &workspace;
    }
    static QString dataRootPath()
    {
        const QString other = qEnvironmentVariable("FLUX_VISION_DATA");
        return other.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) : other;
    }
    QString dataRoot() const { return dataRootPath(); }
    bool freshInstall() const { return false; }
    /* Sounds and what else can be made again: in the folder of the settings
     * ("cacheFolder"), or the usual one while that cannot be written to. Read
     * from the file, so that the renderer Flux Encoder runs finds it too. */
    static QString cachePath()
    {
        if (QFile file(dataRootPath() + QStringLiteral("/settings.json")); file.open(QIODevice::ReadOnly)) {
            const QString chosen =
                QJsonDocument::fromJson(file.readAll()).object().value(QStringLiteral("cacheFolder")).toString();
            if (!chosen.isEmpty()) {
                /* One of its own in it, whatever else is there. */
                const QString path = QDir(chosen).filePath(QStringLiteral("Flux Vision media cache"));
                if (QDir().mkpath(path) && QTemporaryFile(path + QStringLiteral("/XXXXXX.tmp")).open())
                    return path;
            }
        }
        const QString other = qEnvironmentVariable("FLUX_VISION_DATA");
        const QString path = (other.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::CacheLocation) : other) +
                             QStringLiteral("/media-cache");
        QDir().mkpath(path);
        return path;
    }
};
