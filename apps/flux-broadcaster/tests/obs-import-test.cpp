/* obs-import-test <obs folder> <data folder> <motion folder>
 * Imports every scene collection and profile of an OBS folder into a data
 * folder (FLUX_BROADCASTER_DATA) and a Flux Motion store
 * (FLUX_BROADCASTER_MOTION_CONFIG), and prints what was noted. */

#include "obs-convert.h"
#include "title-store.h"

#include <QGuiApplication>
#include <QJsonArray>

#include <cstdio>

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    const QStringList args = app.arguments();
    if (args.size() != 4) {
        std::fprintf(stderr, "usage: obs-import-test <obs folder> <data folder> <motion folder>\n");
        return 2;
    }
    int failed = 0;
    const auto print = [](const obsimport::Result &result) {
        for (const QString &line : result.notes)
            std::printf("    %s\n", line.toUtf8().constData());
    };
    for (const obsimport::ProfileInfo &info : obsimport::profiles(args[1])) {
        obsimport::Result result =
            obsimport::convertProfile(info.folder, [](const QString &) { return QStringLiteral("test"); });
        const QString name = obsimport::fileName(info.name);
        failed += !result.ok || !obsimport::writeJson(args[2] + "/profiles/" + name + ".json",
                                                      QJsonDocument(result.json));
        std::printf("profile %s\n", name.toUtf8().constData());
        print(result);
    }
    for (const obsimport::CollectionInfo &info : obsimport::collections(args[1])) {
        obsimport::Context context;
        obsimport::Result result = obsimport::convertCollection(info.file, context);
        const QString name = obsimport::fileName(info.name);
        failed += !result.ok || !obsimport::writeCollection(result, args[1], args[2] + "/collections/" + name + ".json",
                                                            args[3]);
        std::printf("collection %s: %d scenes, %d sources, %d graphics (%d from text)\n", name.toUtf8().constData(),
                    int(result.json.value("scenes").toArray().size()),
                    int(result.json.value("sources").toArray().size()), result.graphics, int(result.titles.size()));
        print(result);
    }
    return failed ? 1 : 0;
}
