#include "obs-importer.h"

#include "../engine/sources/camera-source.h"
#include "../engine/sources/graphics-capture-source.h"
#include "engine-controller.h"
#include "obs-convert.h"
#include "output-controller.h"
#include "title-store.h"
#include "workspace.h"

#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>

using namespace flux::broadcaster::engine;

namespace {

/* A name no other scene collection or profile has. */
QString freeName(const QString &kind, const QString &wanted)
{
    const QString base = obsimport::fileName(wanted);
    QString name = base;
    for (int n = 2; !Workspace::instance()->checkName(kind, name).isEmpty() && n < 1000; ++n)
        name = QStringLiteral("%1 %2").arg(base).arg(n);
    return name;
}

} // namespace

ObsImporter::ObsImporter(QObject *parent) : QObject(parent), m_folder(obsimport::defaultFolder()) {}

void ObsImporter::scan()
{
    m_collections.clear();
    m_profiles.clear();
    for (const obsimport::CollectionInfo &info : obsimport::collections(m_folder))
        m_collections.append(QVariantMap{{QStringLiteral("file"), info.file},
                                         {QStringLiteral("name"), info.name},
                                         {QStringLiteral("scenes"), info.scenes}});
    for (const obsimport::ProfileInfo &info : obsimport::profiles(m_folder))
        m_profiles.append(QVariantMap{{QStringLiteral("folder"), info.folder},
                                      {QStringLiteral("name"), info.name},
                                      {QStringLiteral("width"), info.canvas.width()},
                                      {QStringLiteral("height"), info.canvas.height()},
                                      {QStringLiteral("fps"), info.fps}});
    emit changed();
}

void ObsImporter::chooseFolder(const QUrl &folder)
{
    QString path = folder.toLocalFile();
    /* "basic" or one of its folders was chosen: up to OBS's own. */
    while (!QDir(path).exists(QStringLiteral("basic")) && !QDir(path).isRoot() &&
           (QDir(path).dirName() == QLatin1String("basic") || QDir(path).dirName() == QLatin1String("scenes") ||
            QDir(path).dirName() == QLatin1String("profiles")))
        path = QDir::cleanPath(path + QStringLiteral("/.."));
    if (path.isEmpty())
        return;
    m_folder = path;
    scan();
}

QVariantMap ObsImporter::run(const QStringList &collectionFiles, const QStringList &profileFolders)
{
    Workspace *workspace = Workspace::instance();
    const QString root = workspace->dataRoot();
    QVariantList imported, notes;
    const auto report = [&notes](const QString &name, const QStringList &lines) {
        if (!lines.isEmpty())
            notes.append(QVariantMap{{QStringLiteral("name"), name}, {QStringLiteral("lines"), lines}});
    };

    obsimport::Context context;
    const QJsonObject video = workspace->profileSection(QStringLiteral("video"));
    const QJsonObject canvas = video.value(QStringLiteral("canvas")).toObject();
    context.canvas = QSize(canvas.value(QStringLiteral("width")).toInt(1920),
                           canvas.value(QStringLiteral("height")).toInt(1080));
    context.fps = canvas.value(QStringLiteral("fps")).toInt(30);

    /* Profiles first: the collections' graphics take their frame rate. */
    for (const QString &folder : profileFolders) {
        obsimport::Result result = obsimport::convertProfile(folder, &OutputController::protectSecret);
        if (result.ok) {
            const QString name = freeName(QStringLiteral("profile"), result.name);
            const QString path = root + QStringLiteral("/profiles/") + name + QStringLiteral(".json");
            if (obsimport::writeJson(path, QJsonDocument(result.json))) {
                imported.append(QVariantMap{{QStringLiteral("kind"), QStringLiteral("profile")},
                                            {QStringLiteral("name"), name}});
                context.fps = result.json.value(QStringLiteral("video"))
                                  .toObject()
                                  .value(QStringLiteral("canvas"))
                                  .toObject()
                                  .value(QStringLiteral("fps"))
                                  .toInt(context.fps);
            } else {
                result.notes << tr("%1 could not be written.").arg(path);
            }
        }
        report(result.name, result.notes);
    }

    if (!collectionFiles.isEmpty()) {
        for (const CameraDevice &camera : list_cameras())
            context.cameras.append({QString::fromStdString(camera.id), QString::fromStdString(camera.name),
                                    QString::fromStdString(camera.deviceName)});
        for (const CaptureTarget &display : list_capture_displays())
            context.displays << QString::fromStdString(display.id);
    }
    for (const QString &file : collectionFiles) {
        obsimport::Result result = obsimport::convertCollection(file, context);
        if (result.ok) {
            const QString name = freeName(QStringLiteral("collection"), result.name);
            const QString path = root + QStringLiteral("/collections/") + name + QStringLiteral(".json");
            if (obsimport::writeCollection(result, m_folder, path, titlestore::root()))
                imported.append(QVariantMap{{QStringLiteral("kind"), QStringLiteral("collection")},
                                            {QStringLiteral("name"), name},
                                            {QStringLiteral("graphics"), result.graphics}});
            else
                result.notes << tr("%1 could not be written.").arg(path);
        }
        report(result.name, result.notes);
    }

    emit workspace->changed();
    return {{QStringLiteral("imported"), imported}, {QStringLiteral("notes"), notes}};
}
