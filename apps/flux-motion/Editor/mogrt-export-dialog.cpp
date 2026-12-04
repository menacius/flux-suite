#include "mogrt-export-dialog.h"

#include "mogrt-exporter.h"
#include "title-assets.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProcess>
#include <QProgressDialog>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QVersionNumber>

#if defined(Q_OS_WIN)
#include <qt_windows.h>
#endif

namespace fxm::mogrt {
namespace {

const QString kTitle = QStringLiteral("Export Motion Graphics Template");

/* The newest installed After Effects, if any. */
QString find_after_effects()
{
#if defined(Q_OS_WIN)
    QString best;
    QVersionNumber best_version;
    for (const char *variable : {"ProgramW6432", "ProgramFiles"}) {
        const QDir adobe(QDir(qEnvironmentVariable(variable)).filePath(QStringLiteral("Adobe")));
        const QStringList folders = adobe.entryList(
            {QStringLiteral("Adobe After Effects *")}, QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString &folder : folders) {
            const QString candidate = adobe.filePath(folder + QStringLiteral("/Support Files/AfterFX.exe"));
            const QVersionNumber version = QVersionNumber::fromString(folder.section(QLatin1Char(' '), -1));
            if (QFileInfo::exists(candidate) && (best.isEmpty() || version > best_version)) {
                best = candidate;
                best_version = version;
            }
        }
    }
    return best;
#else
    return QString();
#endif
}

/* Premiere Pro lists the templates of this folder in Graphics Templates. */
QString premiere_templates_folder()
{
#if defined(Q_OS_WIN)
    return QDir(qEnvironmentVariable("APPDATA", QDir::homePath()))
        .filePath(QStringLiteral("Adobe/Common/Motion Graphics Templates"));
#else
    return QDir::home().filePath(
        QStringLiteral("Library/Application Support/Adobe/Common/Motion Graphics Templates"));
#endif
}

/* AfterFX silently ignores a script path in quotes, which Qt adds around any
 * argument with spaces. Returns an empty string if no space-free path exists. */
QString script_argument(const QString &path)
{
    QString native = QDir::toNativeSeparators(path);
#if defined(Q_OS_WIN)
    if (native.contains(QLatin1Char(' '))) {
        wchar_t buffer[1024];
        const DWORD length = GetShortPathNameW(
            reinterpret_cast<const wchar_t *>(native.utf16()), buffer, 1024);
        if (length > 0 && length < 1024)
            native = QString::fromWCharArray(buffer, static_cast<int>(length));
        if (native.contains(QLatin1Char(' ')))
            return QString();
    }
#endif
    return native;
}

QHBoxLayout *path_row(QDialog &dialog, QLineEdit *edit, bool folder)
{
    auto *row = new QHBoxLayout;
    row->addWidget(edit, 1);
    auto *browse = new QToolButton(&dialog);
    browse->setText(QStringLiteral("…"));
    row->addWidget(browse);
    QObject::connect(browse, &QToolButton::clicked, &dialog, [&dialog, edit, folder]() {
        const QString chosen = folder
            ? QFileDialog::getExistingDirectory(&dialog, kTitle, edit->text())
            : QFileDialog::getOpenFileName(&dialog, kTitle, edit->text(),
                                           QStringLiteral("After Effects (AfterFX.exe);;All Files (*)"));
        if (!chosen.isEmpty())
            edit->setText(QDir::toNativeSeparators(chosen));
    });
    return row;
}

QString warning_text(const QStringList &warnings)
{
    if (warnings.isEmpty())
        return QString();
    return QStringLiteral("\n\nNot everything carries over:\n• ") +
           warnings.mid(0, 12).join(QStringLiteral("\n• ")) +
           (warnings.size() > 12 ? QStringLiteral("\n• …") : QString());
}

void wait_for_result(QWidget *parent, const Script &script)
{
    auto *progress = new QProgressDialog(
        QStringLiteral("After Effects is building the template…\n"
                       "This can take a minute while After Effects starts."),
        QStringLiteral("Stop waiting"), 0, 0, parent);
    progress->setWindowTitle(kTitle);
    progress->setAttribute(Qt::WA_DeleteOnClose);
    progress->setMinimumDuration(0);
    auto *timer = new QTimer(progress);
    QObject::connect(timer, &QTimer::timeout, progress, [parent, progress, timer, script]() {
        QFile file(script.result_path);
        if (!file.open(QIODevice::ReadOnly))
            return;
        const QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
        if (lines.size() < 2)
            return;
        timer->stop();
        const bool ok = lines.first().trimmed() == QStringLiteral("OK");
        const QStringList notes = script.warnings + lines.mid(2);
        progress->close();
        if (ok) {
            QMessageBox box(QMessageBox::Information, kTitle,
                            QStringLiteral("Template exported:\n%1")
                                .arg(QDir::toNativeSeparators(script.mogrt_path)) +
                                warning_text(notes),
                            QMessageBox::Ok, parent);
            QPushButton *open = box.addButton(QStringLiteral("Open Folder"), QMessageBox::ActionRole);
            box.exec();
            if (box.clickedButton() == open)
                QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(script.mogrt_path).absolutePath()));
        } else {
            QMessageBox::warning(parent, kTitle,
                                 lines.mid(1).join(QLatin1Char('\n')) +
                                     QStringLiteral("\n\nScript: %1").arg(QDir::toNativeSeparators(script.script_path)));
        }
    });
    timer->start(1000);
    progress->show();
}

} // namespace

void run_export_dialog(QWidget *parent, const Title &title)
{
    const Timing defaults = default_timing(title);
    QSettings settings(QStringLiteral("FluxMotion"), QStringLiteral("MogrtExport"));

    QDialog dialog(parent);
    fxm_apply_brand_icon(&dialog);
    dialog.setWindowTitle(kTitle);
    dialog.setMinimumWidth(560);
    auto *layout = new QVBoxLayout(&dialog);
    auto *intro_label = new QLabel(
        QStringLiteral("Creates a .mogrt with editable text and colours for Premiere Pro. "
                       "The intro and outro keep their timing when the clip is lengthened or shortened."),
        &dialog);
    intro_label->setWordWrap(true);
    layout->addWidget(intro_label);

    auto *form = new QFormLayout;
    auto *name = new QLineEdit(QString::fromStdString(title.name), &dialog);
    form->addRow(QStringLiteral("Template name"), name);
    auto spin = [&dialog, &title](double value) {
        auto *box = new QDoubleSpinBox(&dialog);
        box->setDecimals(2);
        box->setSingleStep(0.1);
        box->setSuffix(QStringLiteral(" s"));
        box->setRange(0.0, title.duration);
        box->setValue(value);
        return box;
    };
    auto *intro = spin(defaults.intro);
    auto *outro = spin(defaults.outro);
    form->addRow(QStringLiteral("Intro (protected)"), intro);
    form->addRow(QStringLiteral("Outro (protected)"), outro);
    auto *folder = new QLineEdit(QDir::toNativeSeparators(settings.value(
        QStringLiteral("outputFolder"), premiere_templates_folder()).toString()), &dialog);
    form->addRow(QStringLiteral("Save to"), path_row(dialog, folder, true));
    QString saved_host = settings.value(QStringLiteral("afterEffects")).toString();
    if (!QFileInfo::exists(saved_host))
        saved_host = find_after_effects();
    auto *host = new QLineEdit(QDir::toNativeSeparators(saved_host), &dialog);
    host->setPlaceholderText(QStringLiteral("After Effects is required to build the .mogrt"));
    form->addRow(QStringLiteral("After Effects"), path_row(dialog, host, false));
    layout->addLayout(form);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    auto *export_button = buttons->addButton(QStringLiteral("Export .mogrt"), QDialogButtonBox::AcceptRole);
    auto *script_button = buttons->addButton(QStringLiteral("Save Script Only"), QDialogButtonBox::ActionRole);
    export_button->setDefault(true);
    layout->addWidget(buttons);

    bool run_host = true;
    QObject::connect(export_button, &QPushButton::clicked, &dialog, [&]() {
        if (!QFileInfo::exists(host->text())) {
            QMessageBox::warning(&dialog, kTitle,
                QStringLiteral("Select the After Effects application, or use \"Save Script Only\" "
                               "and run the script on a computer that has After Effects."));
            return;
        }
        run_host = true;
        dialog.accept();
    });
    QObject::connect(script_button, &QPushButton::clicked, &dialog, [&]() {
        run_host = false;
        dialog.accept();
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted)
        return;

    Options options;
    options.template_name = safe_template_name(name->text());
    options.output_folder = QDir::fromNativeSeparators(folder->text().trimmed());
    options.timing = {intro->value(), outro->value()};
    QString work_name = options.template_name;
    work_name.replace(QRegularExpression(QStringLiteral("\\s")), QStringLiteral("_"));
    options.work_folder = QDir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation))
        .filePath(QStringLiteral("FluxMotion/mogrt-export/") + work_name);
    if (options.output_folder.isEmpty()) {
        QMessageBox::warning(parent, kTitle, QStringLiteral("Choose a destination folder."));
        return;
    }
    settings.setValue(QStringLiteral("outputFolder"), options.output_folder);
    if (!host->text().isEmpty())
        settings.setValue(QStringLiteral("afterEffects"), QDir::fromNativeSeparators(host->text()));

    Script script;
    QString error;
    if (!write_script(title, options, fxm_asset_path("mogrt/mogrt-builder.jsx"), script, &error)) {
        QMessageBox::warning(parent, kTitle, error);
        return;
    }
    if (!run_host) {
        QMessageBox::information(parent, kTitle,
            QStringLiteral("Script saved:\n%1\n\nIn After Effects choose File > Scripts > Run Script File. "
                           "The template is written to:\n%2")
                .arg(QDir::toNativeSeparators(script.script_path),
                     QDir::toNativeSeparators(script.mogrt_path)) +
                warning_text(script.warnings));
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(script.script_path).absolutePath()));
        return;
    }
    const QString argument = script_argument(script.script_path);
    if (argument.isEmpty() ||
        !QProcess::startDetached(host->text(), {QStringLiteral("-r"), argument})) {
        QMessageBox::warning(parent, kTitle, QStringLiteral("After Effects could not be started. Run this script from "
                                            "File > Scripts > Run Script File:\n%1")
                                 .arg(QDir::toNativeSeparators(script.script_path)));
        return;
    }
    wait_for_result(parent, script);
}

} // namespace fxm::mogrt
