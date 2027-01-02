/* By hand: ui-snapshot FOLDER [MEDIA...] saves pictures of Flux Encoder's
 * windows, with a queue and settings of its own. */
#include "app/main-window.h"
#include "app/profile-editor-dialog.h"
#include "flux-ui-snapshot.h"
#include "ui/flux-branding.h"
#include "ui/flux/flux-theme.h"

#include <QTableWidget>
#include <QTimer>

int main(int argc, char **argv)
{
    if (argc < 2 || !flux::snapshot::isolate())
        return 1;
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("FluxEncoderTests"));
    QCoreApplication::setApplicationName(QStringLiteral("UiSnapshot"));
    QCoreApplication::setApplicationVersion(QStringLiteral(FLUX_ENCODER_VERSION));
    QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).removeRecursively();
    const QDir folder(QString::fromLocal8Bit(argv[1]));
    folder.mkpath(QStringLiteral("."));
    flux::ui::applyFluxBrandFont(app);
    flux::ui::applyFluxEncoderTheme(app);
    app.setWindowIcon(flux::ui::fluxEncoderIcon());

    flux::MainWindow window;
    window.setAttribute(Qt::WA_ShowWithoutActivating);
    window.move(-20000, 60);
    window.show();
    flux::snapshot::wait(6000);
    QStringList media;
    for (int i = 2; i < argc; ++i)
        media << QString::fromLocal8Bit(argv[i]);
    window.openSourceFiles(media);
    flux::snapshot::wait(1500);
    flux::snapshot::save(&window, folder, QStringLiteral("main"));
    if (auto *queue = window.findChild<QTableWidget *>(QStringLiteral("EncodingQueue")); queue && queue->rowCount()) {
        queue->selectRow(0);
        flux::snapshot::wait(1500);
        flux::snapshot::save(&window, folder, QStringLiteral("selected"));
        /* The settings are modal: they are looked at from a timer. */
        QTimer::singleShot(1500, &window, [&] {
            auto *dialog = window.findChild<flux::ProfileEditorDialog *>();
            flux::snapshot::save(dialog, folder, QStringLiteral("export"));
            if (dialog)
                dialog->reject();
        });
        QMetaObject::invokeMethod(&window, "editSelectedProfile");
    }
    flux::snapshot::save_menus(window.findChild<QMenuBar *>(), folder);
    QMetaObject::invokeMethod(&window, "showSettings");
    flux::snapshot::wait(300);
    flux::snapshot::save_pages(window.findChild<QDialog *>(QStringLiteral("FluxSettingsWindow")), folder, QStringLiteral("settings"));
    return 0;
}
