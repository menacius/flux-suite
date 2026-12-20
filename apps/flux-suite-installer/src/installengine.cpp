#include "installengine.h"
#include "flux-locale.h"

#include "fileassociations.h"
#include "network-utils.h"
#include "update-security.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSaveFile>
#include <QSettings>
#include <QSet>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThread>
#include <QUrl>
#include <QUuid>

namespace {
QString shellQuote(QString value)
{
    value.replace(QLatin1Char('\''), QStringLiteral("''"));
    return QStringLiteral("'") + value + QStringLiteral("'");
}

/* Stream Deck keeps its plugins' files open while it runs, and reads them
 * again only when it starts. */
bool streamDeckRunning()
{
#if defined(Q_OS_WIN)
    QProcess tasks;
    tasks.start(QStringLiteral("tasklist.exe"),
                {QStringLiteral("/NH"), QStringLiteral("/FI"), QStringLiteral("IMAGENAME eq StreamDeck.exe")});
    return tasks.waitForFinished(10000) &&
           tasks.readAllStandardOutput().toLower().contains("streamdeck.exe");
#else
    return false;
#endif
}

bool removeTree(const QString &path)
{
    if (!QFileInfo::exists(path)) {
        return true;
    }
    return QDir(path).removeRecursively();
}

bool receiptMatches(const QString &root, const Product &product)
{
    QFile receipt(QDir(root).filePath(QStringLiteral(".flux-install.json")));
    if (receipt.open(QIODevice::ReadOnly)) {
        return QJsonDocument::fromJson(receipt.readAll()).object()
                   .value(QStringLiteral("product")).toString() == product.id;
    }
    return QFileInfo(QDir(root).filePath(product.executable)).isFile();
}

bool legacyPluginMatches(const QString &root, const Product &product)
{
    return product.kind == QStringLiteral("obs-plugin") &&
        (QFileInfo(QDir(root).filePath(
            QStringLiteral("bin/64bit/broadcast-graphics-live.dll"))).isFile() ||
         QFileInfo(QDir(root).filePath(
            QStringLiteral("bin/64bit/flux-motion.dll"))).isFile());
}

QStringList installationCandidates(const Product &product, const QString &target)
{
    QStringList raw{target};
    if (product.kind == QStringLiteral("streamdeck-plugin")) {
        /* One place only: the user's Stream Deck plugins. */
    } else if (product.kind == QStringLiteral("obs-plugin")) {
        const QStringList dataRoots{
            qEnvironmentVariable("ProgramData"),
            qEnvironmentVariable("APPDATA")};
        for (const QString &dataRoot : dataRoots) {
            if (dataRoot.isEmpty()) continue;
            const QDir plugins(QDir(dataRoot).filePath(
                QStringLiteral("obs-studio/plugins")));
            raw << plugins.filePath(product.installFolder)
                << plugins.filePath(QStringLiteral("broadcast-graphics-live"));
        }
    } else {
        const QString programFiles = qEnvironmentVariable("ProgramFiles");
        const QString localAppData = qEnvironmentVariable("LOCALAPPDATA");
        if (!programFiles.isEmpty())
            raw << QDir(programFiles).filePath(
                QStringLiteral("Flux Suite/") + product.installFolder);
        if (!localAppData.isEmpty())
            raw << QDir(localAppData).filePath(
                QStringLiteral("Flux Suite/") + product.installFolder);
        const QString savedRoot = QSettings().value(
            QStringLiteral("installation/root")).toString();
        if (!savedRoot.isEmpty())
            raw << QDir(savedRoot).filePath(product.installFolder);
    }

    QStringList result;
    QSet<QString> seen;
    for (const QString &candidate : raw) {
        if (candidate.isEmpty()) continue;
        const QString clean = QDir::cleanPath(QFileInfo(candidate).absoluteFilePath());
        const QString key = clean.toCaseFolded();
        if (!seen.contains(key)) {
            seen.insert(key);
            result.append(clean);
        }
    }
    return result;
}

bool safelyIdentifiesInstallation(const QString &root, const Product &product)
{
    const QFileInfo target(root);
    return target.absoluteFilePath().length() >= 12 &&
        target.absoluteFilePath() != target.absolutePath() &&
        (receiptMatches(root, product) || legacyPluginMatches(root, product));
}
}

InstallEngine::InstallEngine(QObject *parent)
    : QObject(parent)
{
}

InstallEngine::~InstallEngine()
{
    cancel();
    if (m_thread) {
        m_thread->quit();
        m_thread->wait(5000);
    }
}

bool InstallEngine::isBusy() const
{
    return m_thread && m_thread->isRunning();
}

void InstallEngine::start(const Product &product, const QString &applicationDir,
                          const QString &installPath)
{
    if (isBusy()) {
        return;
    }

    m_cancelled = false;
    QThread *thread = QThread::create([this, product, applicationDir, installPath] {
        const Result result = performInstall(product, applicationDir, installPath);
        Q_EMIT finished(product.id, result.success, result.message);
    });
    m_thread = thread;
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    connect(thread, &QThread::finished, this, [this] { m_thread = nullptr; });
    thread->start();
}

void InstallEngine::startUninstall(const Product &product, const QString &installPath)
{
    if (isBusy()) return;
    m_cancelled = false;
    QThread *thread = QThread::create([this, product, installPath] {
        const Result result = performUninstall(product, installPath);
        Q_EMIT finished(product.id, result.success, result.message);
    });
    m_thread = thread;
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    connect(thread, &QThread::finished, this, [this] { m_thread = nullptr; });
    thread->start();
}

void InstallEngine::cancel()
{
    m_cancelled = true;
}

InstallEngine::Result InstallEngine::performInstall(Product product, QString applicationDir,
                                                     QString installPath)
{
    QTemporaryDir temporary(QDir::tempPath() + QStringLiteral("/FluxSuite-XXXXXX"));
    temporary.setAutoRemove(true);
    if (!temporary.isValid()) {
        return {false, flux_text("FluxSetup.CouldNotCreateTheTemporaryWorkspace")};
    }

    Q_EMIT stageChanged(product.id, QStringLiteral("download"),
                        flux_text("FluxSetup.Preparing").arg(product.name));
    QString error;
    const QString packagePath = acquirePackage(product, applicationDir, temporary.path(), &error);
    if (packagePath.isEmpty()) {
        return {false, error};
    }
    if (m_cancelled) {
        return {false, flux_text("FluxSetup.InstallationCancelled")};
    }

    Q_EMIT stageChanged(product.id, QStringLiteral("verify"),
                        flux_text("FluxSetup.VerifyingSecurePackage"));
    if (!UpdateSecurity::verifyFileSha256(packagePath, product.sha256, &error)) {
        return {false, error};
    }

    if (product.kind == QStringLiteral("streamdeck-plugin") && streamDeckRunning()) {
        return {false, flux_text("FluxSetup.QuitStreamDeckAndTryAgain")};
    }

    const QFileInfo targetInfo(installPath);
    if (!QDir().mkpath(targetInfo.absolutePath())) {
        return {false, flux_text("FluxSetup.CannotCreateInstallDirectory").arg(targetInfo.absolutePath())};
    }

    const QString suffix = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString stagingPath = installPath + QStringLiteral(".flux-staging-") + suffix;
    if (!removeTree(stagingPath) || !QDir().mkpath(stagingPath)) {
        return {false, flux_text("FluxSetup.CannotCreateStagingDirectory").arg(stagingPath)};
    }

    Q_EMIT stageChanged(product.id, QStringLiteral("extract"),
                        flux_text("FluxSetup.InstallingApplicationFiles"));
    if (!extractPackage(packagePath, stagingPath, &error)) {
        removeTree(stagingPath);
        return {false, error};
    }
    if (m_cancelled) {
        removeTree(stagingPath);
        return {false, flux_text("FluxSetup.InstallationCancelled")};
    }

    const QString stagedExecutable = QDir(product.packageRoot.isEmpty()
                                               ? stagingPath
                                               : QDir(stagingPath).filePath(product.packageRoot))
                                         .filePath(product.executable);
    if (!QFileInfo(stagedExecutable).isFile()) {
        removeTree(stagingPath);
        return {false, flux_text("FluxSetup.PackageIsIncompleteMissing").arg(product.executable)};
    }
#if !defined(Q_OS_WIN)
    const QFileDevice::Permissions executablePermissions = QFile::permissions(stagedExecutable)
        | QFileDevice::ExeOwner | QFileDevice::ExeUser | QFileDevice::ExeGroup
        | QFileDevice::ExeOther;
    if (!QFile::setPermissions(stagedExecutable, executablePermissions)) {
        removeTree(stagingPath);
        return {false, flux_text("FluxSetup.CouldNotMarkAsExecutable").arg(product.executable)};
    }
#endif

    /* Once the replacement has been completely verified and staged, remove
     * every installation of this product outside the selected target.  This
     * covers scope changes, downgrades, custom roots and the retired BGL OBS
     * plugin; activateStaging retains rollback protection for the target. */
    const QString cleanTarget = QDir::cleanPath(QFileInfo(installPath).absoluteFilePath());
    for (const QString &oldRoot : installationCandidates(product, installPath)) {
        if (oldRoot.compare(cleanTarget, Qt::CaseInsensitive) == 0 ||
            !QFileInfo::exists(oldRoot))
            continue;
        if (!safelyIdentifiesInstallation(oldRoot, product))
            continue;
        if (product.kind == QStringLiteral("application"))
            FileAssociations::unregisterForProduct(product, oldRoot);
        if (!removeTree(oldRoot)) {
            removeTree(stagingPath);
            return {false, QStringLiteral(
                "Could not remove the previous installation at %1. Close Flux applications and OBS Studio, then try again.")
                .arg(oldRoot)};
        }
    }

    Q_EMIT stageChanged(product.id, QStringLiteral("activate"),
                        flux_text("FluxSetup.Finalizing").arg(product.name));
    if (!activateStaging(stagingPath, product, installPath, &error)) {
        removeTree(stagingPath);
        return {false, error};
    }

    QJsonObject receipt;
    receipt.insert(QStringLiteral("product"), product.id);
    receipt.insert(QStringLiteral("name"), product.name);
    receipt.insert(QStringLiteral("version"), product.version);
    receipt.insert(QStringLiteral("sha256"), product.sha256);
    receipt.insert(QStringLiteral("installedAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    QSaveFile receiptFile(QDir(installPath).filePath(QStringLiteral(".flux-install.json")));
    if (receiptFile.open(QIODevice::WriteOnly)) {
        receiptFile.write(QJsonDocument(receipt).toJson(QJsonDocument::Indented));
        receiptFile.commit();
    }

    if (product.kind == QStringLiteral("application")) {
        createStartMenuShortcut(product, installPath);
        if (!FileAssociations::registerForProduct(product, installPath, &error)) {
            return {false, QStringLiteral("%1 was installed, but its file types could not be registered: %2")
                               .arg(product.name, error)};
        }
    }
    Q_EMIT progressChanged(product.id, 1, 1);
    return {true, QStringLiteral("%1 %2 is ready.").arg(product.name, product.version)};
}

InstallEngine::Result InstallEngine::performUninstall(Product product, QString installPath)
{
    Q_EMIT stageChanged(product.id, QStringLiteral("uninstall"),
                        flux_text("FluxSetup.Removing").arg(product.name));
    if (product.kind == QStringLiteral("streamdeck-plugin") && streamDeckRunning()) {
        return {false, flux_text("FluxSetup.QuitStreamDeckAndTryAgain")};
    }
    QStringList installedRoots;
    for (const QString &root : installationCandidates(product, installPath)) {
        if (QFileInfo::exists(root) && safelyIdentifiesInstallation(root, product))
            installedRoots.append(root);
    }
    if (installedRoots.isEmpty()) {
        return {false, flux_text("FluxSetup.UninstallRefusedBecauseTheInstallationCouldNot")};
    }
    for (const QString &root : installedRoots) {
        if (product.kind == QStringLiteral("application"))
            FileAssociations::unregisterForProduct(product, root);
        if (!removeTree(root)) {
            return {false, flux_text("FluxSetup.CouldNotRemoveFromCloseTheApplication")
                               .arg(product.name, root)};
        }
        removeTree(QDir(QFileInfo(root).absolutePath()).filePath(
            QStringLiteral(".flux-archives/") + product.id));
    }
    if (product.kind == QStringLiteral("application")) {
        removeStartMenuShortcut(product);
    }
    Q_EMIT progressChanged(product.id, 1, 1);
    return {true, QStringLiteral("%1 was uninstalled.").arg(product.name)};
}

QString InstallEngine::acquirePackage(const Product &product, const QString &applicationDir,
                                      const QString &temporaryDir, QString *error)
{
    QString localPath = product.package;
    if (!localPath.isEmpty() && !QDir::isAbsolutePath(localPath)) {
        localPath = QDir(applicationDir).absoluteFilePath(localPath);
    }
    localPath = QDir::cleanPath(localPath);
    if (!localPath.isEmpty() && QFileInfo(localPath).isFile()) {
        Q_EMIT progressChanged(product.id, product.size, product.size);
        return localPath;
    }

    QUrl source(product.url);
    if ((!source.isValid() || source.scheme().isEmpty()) && !product.package.isEmpty()) {
        source = QUrl(product.package);
    }
    if (!source.isValid() || (source.scheme() != QStringLiteral("https")
                              && source.scheme() != QStringLiteral("http"))) {
        if (error) {
            *error = QStringLiteral("Package not found locally and no download URL is configured. Looked for: %1")
                         .arg(localPath);
        }
        return {};
    }

    const QString destination = QDir(temporaryDir).filePath(product.id + QStringLiteral(".zip"));
    QFile output(destination);
    if (!output.open(QIODevice::WriteOnly)) {
        if (error) {
            *error = QStringLiteral("Could not create downloaded package: %1").arg(destination);
        }
        return {};
    }

    output.close();
    QFile::remove(destination);
    const qint64 maximum = product.size > 0 ? product.size + 1 : 2LL * 1024 * 1024 * 1024;
    if (!NetworkUtils::downloadFile(source, destination, maximum,
                                    [this, &product](qint64 received, qint64 total) {
                                        Q_EMIT progressChanged(product.id, received, total);
                                    }, &m_cancelled, error)) return {};
    if (product.size > 0 && QFileInfo(destination).size() != product.size) {
        QFile::remove(destination);
        if (error) *error = flux_text("FluxSetup.DownloadedPackageSizeDoesNotMatchThe");
        return {};
    }
    return destination;
}

bool InstallEngine::extractPackage(const QString &archive, const QString &destination,
                                   QString *error)
{
#if defined(Q_OS_WIN)
    const QString command = QStringLiteral("$ErrorActionPreference='Stop'; Expand-Archive -LiteralPath %1 -DestinationPath %2 -Force")
                                .arg(shellQuote(QDir::toNativeSeparators(archive)),
                                     shellQuote(QDir::toNativeSeparators(destination)));
    QProcess process;
    process.setProgram(QStringLiteral("powershell.exe"));
    process.setArguments({QStringLiteral("-NoLogo"), QStringLiteral("-NoProfile"),
                          QStringLiteral("-NonInteractive"), QStringLiteral("-ExecutionPolicy"),
                          QStringLiteral("Bypass"), QStringLiteral("-Command"), command});
#else
    // Info-ZIP is available on every supported distribution and, unlike a
    // shell command, passing arguments directly preserves spaces and prevents
    // package paths from being interpreted as code.
    QProcess process;
    process.setProgram(QStringLiteral("unzip"));
    process.setArguments({QStringLiteral("-q"), QStringLiteral("-o"), archive,
                          QStringLiteral("-d"), destination});
#endif
    process.start();
    while (!process.waitForFinished(200)) {
        if (m_cancelled) {
            process.kill();
            process.waitForFinished();
            if (error) {
                *error = QStringLiteral("Installation cancelled.");
            }
            return false;
        }
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        if (error) {
            *error = QStringLiteral("Could not extract package: %1")
                         .arg(QString::fromLocal8Bit(process.readAllStandardError()).trimmed());
        }
        return false;
    }
    return true;
}

bool InstallEngine::activateStaging(const QString &staging, const Product &product,
                                    const QString &target, QString *error)
{
    QString source = product.packageRoot.isEmpty() ? staging : QDir(staging).filePath(product.packageRoot);
    source = QDir::cleanPath(source);
    const QString backup = target + QStringLiteral(".flux-backup-")
        + QUuid::createUuid().toString(QUuid::WithoutBraces);
    const bool hadExisting = QFileInfo::exists(target);

    if (hadExisting && !QDir().rename(target, backup)) {
        if (error) {
            *error = QStringLiteral("Could not replace the existing installation. Close %1 and OBS Studio, then try again.")
                         .arg(QFileInfo(target).fileName());
        }
        return false;
    }

    if (!QDir().rename(source, target)) {
        if (hadExisting) {
            QDir().rename(backup, target);
        }
        if (error) {
            *error = QStringLiteral("Could not activate the new installation. The previous version was restored.");
        }
        return false;
    }

    if (!product.packageRoot.isEmpty()) {
        removeTree(staging);
    }
    if (hadExisting) {
        removeTree(backup);
    }
    removeTree(QDir(QFileInfo(target).absolutePath())
                   .filePath(QStringLiteral(".flux-archives/") + product.id));
    return true;
}

void InstallEngine::createStartMenuShortcut(const Product &product, const QString &installPath)
{
    QString programs = QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation);
#if defined(Q_OS_WIN)
    const QString programFiles = QDir::cleanPath(qEnvironmentVariable("ProgramFiles"));
    if (!programFiles.isEmpty()
        && QDir::cleanPath(installPath).startsWith(programFiles + QDir::separator(),
                                                    Qt::CaseInsensitive)) {
        const QString programData = qEnvironmentVariable("ProgramData");
        if (!programData.isEmpty())
            programs = QDir(programData).filePath(flux_text("FluxSetup.MicrosoftWindowsStartMenuPrograms"));
    }
#endif
    if (programs.isEmpty()) {
        return;
    }
    const QString suiteFolder =
#if defined(Q_OS_WIN)
        QDir(programs).filePath(flux_text("FluxSetup.FluxSuite"));
#else
        programs;
#endif
    QDir().mkpath(suiteFolder);
#if defined(Q_OS_WIN)
    const QString shortcut = QDir(suiteFolder).filePath(product.name + QStringLiteral(".lnk"));
    const QString executable = QDir(installPath).filePath(product.executable);
    const QString script = QStringLiteral("$s=(New-Object -ComObject WScript.Shell).CreateShortcut(%1);$s.TargetPath=%2;$s.WorkingDirectory=%3;$s.Description=%4;$s.Save()")
                               .arg(shellQuote(QDir::toNativeSeparators(shortcut)),
                                    shellQuote(QDir::toNativeSeparators(executable)),
                                    shellQuote(QDir::toNativeSeparators(installPath)),
                                    shellQuote(product.tagline));
    QProcess::execute(QStringLiteral("powershell.exe"),
                      {QStringLiteral("-NoLogo"), QStringLiteral("-NoProfile"),
                       QStringLiteral("-NonInteractive"), QStringLiteral("-Command"), script});
#else
    const QString desktopFile = QDir(suiteFolder).filePath(product.id + QStringLiteral(".desktop"));
    QString escapedExecutable = QDir(installPath).filePath(product.executable);
    escapedExecutable.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
    escapedExecutable.replace(QLatin1Char('"'), QStringLiteral("\\\""));
    escapedExecutable.replace(QLatin1Char('`'), QStringLiteral("\\`"));
    escapedExecutable.replace(QLatin1Char('$'), QStringLiteral("\\$"));
    QStringList mimeTypes;
    if (product.id == QStringLiteral("motion-editor"))
        mimeTypes = {QStringLiteral("application/vnd.omniatv.flux-motion.title+json"),
                     QStringLiteral("application/vnd.omniatv.flux-motion.title-package"),
                     QStringLiteral("application/vnd.omniatv.flux-motion.project+json")};
    else if (product.id == QStringLiteral("encoder"))
        mimeTypes = {QStringLiteral("application/vnd.omniatv.flux-encoder.queue+json")};
    const QByteArray entry = QStringLiteral(
        "[Desktop Entry]\nType=Application\nName=%1\nComment=%2\nExec=\"%3\" %F\n"
        "Terminal=false\nCategories=AudioVideo;Graphics;\nMimeType=%4;\n")
        .arg(product.name, product.tagline, escapedExecutable, mimeTypes.join(QLatin1Char(';'))).toUtf8();
    QSaveFile output(desktopFile);
    if (output.open(QIODevice::WriteOnly) && output.write(entry) == entry.size())
        output.commit();
#endif
}

void InstallEngine::removeStartMenuShortcut(const Product &product)
{
    const QString programs = QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation);
    if (programs.isEmpty()) return;
#if defined(Q_OS_WIN)
    QFile::remove(QDir(programs).filePath(QStringLiteral("Flux Suite/")
                                         + product.name + QStringLiteral(".lnk")));
#else
    QFile::remove(QDir(programs).filePath(product.id + QStringLiteral(".desktop")));
#endif
#if defined(Q_OS_WIN)
    const QString programData = qEnvironmentVariable("ProgramData");
    if (!programData.isEmpty()) {
        QFile::remove(QDir(programData).filePath(
            QStringLiteral("Microsoft/Windows/Start Menu/Programs/Flux Suite/")
            + product.name + QStringLiteral(".lnk")));
    }
#endif
}
