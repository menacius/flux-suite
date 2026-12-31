#pragma once

/* Where Flux Vision keeps its own things. The class has the name and the parts
 * of the Broadcaster's that the files shared with it use (theme-manager,
 * app-settings, vst3-catalog). FLUX_VISION_DATA puts it elsewhere (tests). */

#include <QDir>
#include <QStandardPaths>
#include <QString>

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
    /* Sounds, pictures and what else can be made again. */
    static QString cachePath()
    {
        const QString other = qEnvironmentVariable("FLUX_VISION_DATA");
        const QString path = (other.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::CacheLocation) : other) +
                             QStringLiteral("/media-cache");
        QDir().mkpath(path);
        return path;
    }
};
