#pragma once

/* OBS Studio's scene collections and profiles, converted to Flux
 * Broadcaster's files. Pure conversion: it only reads OBS's files; the
 * interface (obs-importer.h) puts the results and the Flux Motion files in
 * place. Text sources become Flux Motion graphics (Result::titles). Needs a
 * QGuiApplication (text is measured with its font). */

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QSize>
#include <QString>
#include <QStringList>

#include <functional>

namespace obsimport {

struct Camera {
    QString id;         /* what Flux Broadcaster's camera source takes */
    QString name;       /* as listed */
    QString deviceName; /* as Windows names it */
};

/* What is on this computer, to match OBS's device ids with. */
struct Context {
    QSize canvas{1920, 1080};
    int fps = 30;
    QList<Camera> cameras;
    QStringList displays; /* ids, in the order OBS numbers its monitors */
};

/* The user's OBS folder (%APPDATA%/obs-studio). */
QString defaultFolder();

struct CollectionInfo {
    QString file, name;
    int scenes = 0;
};
QList<CollectionInfo> collections(const QString &obsFolder);

struct ProfileInfo {
    QString folder, name;
    QSize canvas;
    int fps = 0;
};
QList<ProfileInfo> profiles(const QString &obsFolder);

struct Result {
    QJsonObject json;
    QJsonArray titles; /* graphics to add to the collection's title store */
    QString name;
    QStringList notes; /* what could not be brought as it was */
    int graphics = 0;  /* written with the collection */
    bool ok = false;
};

/* titleScope is left to the caller. */
Result convertCollection(const QString &file, const Context &context);

/* protect: how a stream key is kept (DPAPI in the app). */
Result convertProfile(const QString &profileFolder, const std::function<QString(const QString &)> &protect);

/* The Flux Motion title store's folders: each has <scope stem>.json. */
inline constexpr const char *kMotionFolders[] = {"scene-collection-titles", "scene-collection-variables",
                                                 "scene-collection-data-sources"};

/* A file name for an OBS name. */
QString fileName(const QString &name);
bool writeJson(const QString &path, const QJsonDocument &document);
/* Writes a converted collection to `path`, with its graphics, variables and
 * data sources (OBS's Flux Motion ones and those made from text sources) under
 * a title scope of its own in motionRoot. */
bool writeCollection(Result &result, const QString &obsFolder, const QString &path, const QString &motionRoot);

} // namespace obsimport
