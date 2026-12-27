#include "installengine.h"
#include "flux-locale.h"
#include "install-log.h"

#include "fileassociations.h"
#include "network-utils.h"
#include "update-security.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSaveFile>
#include <QSettings>
#include <QSet>
#include <QSysInfo>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThread>
#include <QUrl>
#include <QUuid>

#include <filesystem>
#include <system_error>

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

namespace {
QString sizeText(qint64 bytes)
{
    return QStringLiteral("%1 MB").arg(QString::number(bytes / 1024.0 / 1024.0, 'f', 1));
}

int countFiles(const QString &directory)
{
    int count = 0;
    QDirIterator iterator(directory, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
    while (iterator.hasNext()) {
        iterator.next();
        ++count;
    }
    return count;
}

/* Number of files (not folders) in a ZIP, read from its central directory, so
 * that extraction can show real progress. Returns 0 when it cannot be read. */
int zipFileCount(const QString &archive)
{
    QFile file(archive);
    if (!file.open(QIODevice::ReadOnly)) return 0;
    const qint64 tail = qMin<qint64>(file.size(), 66000);
    if (!file.seek(file.size() - tail)) return 0;
    const QByteArray end = file.readAll();
    const auto u16 = [](const QByteArray &b, int at) {
        return static_cast<quint16>(static_cast<quint8>(b[at]) | (static_cast<quint8>(b[at + 1]) << 8));
    };
    const auto u32 = [](const QByteArray &b, int at) {
        return static_cast<quint32>(static_cast<quint8>(b[at])
            | (static_cast<quint8>(b[at + 1]) << 8) | (static_cast<quint8>(b[at + 2]) << 16)
            | (static_cast<quint32>(static_cast<quint8>(b[at + 3])) << 24));
    };
    int eocd = -1;
    for (int at = static_cast<int>(end.size()) - 22; at >= 0; --at) {
        if (u32(end, at) == 0x06054b50u) { eocd = at; break; }
    }
    if (eocd < 0) return 0;
    const quint16 entries = u16(end, eocd + 10);
    const quint32 size = u32(end, eocd + 12);
    const quint32 offset = u32(end, eocd + 16);
    if (entries == 0xFFFF || size == 0xFFFFFFFFu || offset == 0xFFFFFFFFu) return 0;
    if (!file.seek(offset)) return 0;
    const QByteArray directory = file.read(size);
    int files = 0;
    int at = 0;
    for (quint16 index = 0; index < entries && at + 46 <= directory.size(); ++index) {
        if (u32(directory, at) != 0x02014b50u) break;
        const int nameLength = u16(directory, at + 28);
        const int extraLength = u16(directory, at + 30);
        const int commentLength = u16(directory, at + 32);
        if (at + 46 + nameLength > directory.size()) break;
        if (nameLength == 0 || directory[at + 46 + nameLength - 1] != '/') ++files;
        at += 46 + nameLength + extraLength + commentLength;
    }
    return files;
}

QString fileSystemError(const std::error_code &code)
{
    QString text = QString::fromLocal8Bit(code.message().c_str()).trimmed();
    if (text.isEmpty()) text = QStringLiteral("unknown error");
    return QStringLiteral("%1 (code %2)").arg(text).arg(code.value());
}

/* Directory renames fail for a moment while an antivirus scanner, the search
 * indexer or Explorer still holds a handle inside the folder, so retry. */
bool renameWithRetry(InstallEngine &engine, const QString &productId, const QString &from,
                     const QString &to, QString *detail)
{
    constexpr int attempts = 8;
    for (int attempt = 1; attempt <= attempts; ++attempt) {
        std::error_code code;
        std::filesystem::rename(std::filesystem::path(from.toStdWString()),
                                std::filesystem::path(to.toStdWString()), code);
        if (!code) {
            if (attempt > 1)
                engine.logLine(productId, InstallLog::stamp() + QStringLiteral("  Succeeded on attempt %1").arg(attempt));
            return true;
        }
        *detail = fileSystemError(code);
        engine.logLine(productId, InstallLog::stamp() + QStringLiteral("  Renaming %1 failed: %2 (attempt %3 of %4)")
                           .arg(QDir::toNativeSeparators(from), *detail).arg(attempt).arg(attempts));
        if (attempt < attempts) QThread::msleep(500);
    }
    return false;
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

void InstallEngine::log(const QString &productId, const QString &text)
{
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        const QString trimmed = line.trimmed();
        if (!trimmed.isEmpty())
            Q_EMIT logLine(productId, InstallLog::stamp() + QStringLiteral("  ") + trimmed);
    }
}

void InstallEngine::report(const QString &productId, int permille, const QString &stage,
                           const QString &detail)
{
    Q_EMIT stageChanged(productId, stage, detail);
    Q_EMIT overallProgress(productId, permille);
}

InstallEngine::Result InstallEngine::performInstall(Product product, QString applicationDir,
                                                     QString installPath)
{
    QElapsedTimer total;
    total.start();
    const QString id = product.id;
    const auto fail = [this, &id](const QString &message) {
        log(id, QStringLiteral("FAILED: %1").arg(message));
        return Result{false, message};
    };

    log(id, QStringLiteral("%1 — %2").arg(product.name, product.version));
    log(id, QStringLiteral("Target: %1").arg(QDir::toNativeSeparators(installPath)));
    log(id, QStringLiteral("Installer %1 on %2 (%3)")
                .arg(QCoreApplication::applicationVersion(), QSysInfo::prettyProductName(),
                     QSysInfo::currentCpuArchitecture()));

    QTemporaryDir temporary(QDir::tempPath() + QStringLiteral("/FluxSuite-XXXXXX"));
    temporary.setAutoRemove(true);
    if (!temporary.isValid()) {
        return fail(flux_text("FluxSetup.CouldNotCreateTheTemporaryWorkspace"));
    }

    report(id, 0, QStringLiteral("download"), flux_text("FluxSetup.Preparing").arg(product.name));
    QString error;
    const QString packagePath = acquirePackage(product, applicationDir, temporary.path(), &error);
    if (packagePath.isEmpty()) {
        return fail(error);
    }
    if (m_cancelled) {
        return fail(flux_text("FluxSetup.InstallationCancelled"));
    }

    report(id, 700, QStringLiteral("verify"), flux_text("FluxSetup.VerifyingSecurePackage"));
    log(id, QStringLiteral("Verifying the SHA-256 of the package"));
    if (!UpdateSecurity::verifyFileSha256(packagePath, product.sha256, &error)) {
        return fail(error);
    }
    log(id, QStringLiteral("Package verified"));

    if (product.kind == QStringLiteral("streamdeck-plugin") && streamDeckRunning()) {
        return {false, flux_text("FluxSetup.QuitStreamDeckAndTryAgain")};
    }

    const QFileInfo targetInfo(installPath);
    if (!QDir().mkpath(targetInfo.absolutePath())) {
        return fail(flux_text("FluxSetup.CannotCreateInstallDirectory").arg(targetInfo.absolutePath()));
    }

    const QString suffix = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString stagingPath = installPath + QStringLiteral(".flux-staging-") + suffix;
    if (!removeTree(stagingPath) || !QDir().mkpath(stagingPath)) {
        return fail(flux_text("FluxSetup.CannotCreateStagingDirectory").arg(stagingPath));
    }
    log(id, QStringLiteral("Staging folder: %1").arg(QDir::toNativeSeparators(stagingPath)));

    report(id, 740, QStringLiteral("extract"), flux_text("FluxSetup.InstallingApplicationFiles"));
    if (!extractPackage(id, packagePath, stagingPath, &error)) {
        removeTree(stagingPath);
        return fail(error);
    }
    if (m_cancelled) {
        removeTree(stagingPath);
        return fail(flux_text("FluxSetup.InstallationCancelled"));
    }

    const QString stagedExecutable = QDir(product.packageRoot.isEmpty()
                                               ? stagingPath
                                               : QDir(stagingPath).filePath(product.packageRoot))
                                         .filePath(product.executable);
    if (!QFileInfo(stagedExecutable).isFile()) {
        removeTree(stagingPath);
        return fail(flux_text("FluxSetup.PackageIsIncompleteMissing").arg(product.executable));
    }
    log(id, QStringLiteral("Found %1 in the package").arg(product.executable));
#if !defined(Q_OS_WIN)
    const QFileDevice::Permissions executablePermissions = QFile::permissions(stagedExecutable)
        | QFileDevice::ExeOwner | QFileDevice::ExeUser | QFileDevice::ExeGroup
        | QFileDevice::ExeOther;
    if (!QFile::setPermissions(stagedExecutable, executablePermissions)) {
        removeTree(stagingPath);
        return fail(flux_text("FluxSetup.CouldNotMarkAsExecutable").arg(product.executable));
    }
#endif

    /* Once the replacement has been completely verified and staged, remove
     * every installation of this product outside the selected target.  This
     * covers scope changes, downgrades, custom roots and the retired BGL OBS
     * plugin; activateStaging retains rollback protection for the target. */
    report(id, 920, QStringLiteral("activate"), flux_text("FluxSetup.Finalizing").arg(product.name));
    const QString cleanTarget = QDir::cleanPath(QFileInfo(installPath).absoluteFilePath());
    for (const QString &oldRoot : installationCandidates(product, installPath)) {
        if (oldRoot.compare(cleanTarget, Qt::CaseInsensitive) == 0 ||
            !QFileInfo::exists(oldRoot))
            continue;
        if (!safelyIdentifiesInstallation(oldRoot, product))
            continue;
        log(id, QStringLiteral("Removing another installation at %1")
                    .arg(QDir::toNativeSeparators(oldRoot)));
        if (product.kind == QStringLiteral("application"))
            FileAssociations::unregisterForProduct(product, oldRoot);
        if (!removeTree(oldRoot)) {
            removeTree(stagingPath);
            return fail(QStringLiteral(
                "Could not remove the previous installation at %1. Close Flux applications and OBS Studio, then try again.")
                .arg(QDir::toNativeSeparators(oldRoot)));
        }
    }

    if (!activateStaging(stagingPath, product, installPath, &error)) {
        removeTree(stagingPath);
        return fail(error);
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
            return fail(QStringLiteral("%1 was installed, but its file types could not be registered: %2")
                            .arg(product.name, error));
        }
    }
    Q_EMIT progressChanged(product.id, 1, 1);
    Q_EMIT overallProgress(id, 1000);
    log(id, QStringLiteral("Done in %1 s").arg(QString::number(total.elapsed() / 1000.0, 'f', 1)));
    return {true, QStringLiteral("%1 %2 is ready.").arg(product.name, product.version)};
}

InstallEngine::Result InstallEngine::performUninstall(Product product, QString installPath)
{
    const QString id = product.id;
    log(id, QStringLiteral("Uninstalling %1").arg(product.name));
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
        log(id, QStringLiteral("FAILED: no installation could be identified safely"));
        return {false, flux_text("FluxSetup.UninstallRefusedBecauseTheInstallationCouldNot")};
    }
    for (const QString &root : installedRoots) {
        log(id, QStringLiteral("Removing %1").arg(QDir::toNativeSeparators(root)));
        if (product.kind == QStringLiteral("application"))
            FileAssociations::unregisterForProduct(product, root);
        if (!removeTree(root)) {
            log(id, QStringLiteral("FAILED: could not remove %1").arg(QDir::toNativeSeparators(root)));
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
    Q_EMIT overallProgress(id, 1000);
    log(id, QStringLiteral("Done"));
    return {true, QStringLiteral("%1 was uninstalled.").arg(product.name)};
}

QString InstallEngine::acquirePackage(const Product &product, const QString &applicationDir,
                                      const QString &temporaryDir, QString *error)
{
    const QString id = product.id;
    QString localPath = product.package;
    if (!localPath.isEmpty() && !QDir::isAbsolutePath(localPath)) {
        localPath = QDir(applicationDir).absoluteFilePath(localPath);
    }
    localPath = QDir::cleanPath(localPath);
    if (!localPath.isEmpty() && QFileInfo(localPath).isFile()) {
        log(id, QStringLiteral("Using the local package %1").arg(QDir::toNativeSeparators(localPath)));
        Q_EMIT progressChanged(product.id, product.size, product.size);
        Q_EMIT overallProgress(id, 700);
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
    log(id, QStringLiteral("Downloading %1").arg(source.toString(QUrl::RemoveQuery)));
    const qint64 maximum = product.size > 0 ? product.size + 1 : 2LL * 1024 * 1024 * 1024;
    QElapsedTimer elapsed;
    elapsed.start();
    QElapsedTimer throttle;
    throttle.start();
    if (!NetworkUtils::downloadFile(source, destination, maximum,
                                    [this, &product, &throttle](qint64 received, qint64 total) {
                                        Q_EMIT progressChanged(product.id, received, total);
                                        if (throttle.elapsed() < 120 && received != total) return;
                                        throttle.restart();
                                        const qint64 expected = total > 0 ? total : product.size;
                                        const int permille = expected > 0
                                            ? static_cast<int>(700 * qMin(received, expected) / expected) : -1;
                                        report(product.id, permille, QStringLiteral("download"),
                                               flux_text("FluxSetup.ProgressDownloading")
                                                   .arg(sizeText(received),
                                                        expected > 0 ? sizeText(expected) : QStringLiteral("?")));
                                    }, &m_cancelled, error)) return {};
    const qint64 received = QFileInfo(destination).size();
    log(id, QStringLiteral("Downloaded %1 in %2 s").arg(sizeText(received),
                                                         QString::number(elapsed.elapsed() / 1000.0, 'f', 1)));
    if (product.size > 0 && received != product.size) {
        QFile::remove(destination);
        log(id, QStringLiteral("Expected %1 bytes but received %2").arg(product.size).arg(received));
        if (error) *error = flux_text("FluxSetup.DownloadedPackageSizeDoesNotMatchThe");
        return {};
    }
    return destination;
}

bool InstallEngine::extractPackage(const QString &productId, const QString &archive,
                                   const QString &destination, QString *error)
{
    const int expected = zipFileCount(archive);
    QElapsedTimer elapsed;
    elapsed.start();
#if defined(Q_OS_WIN)
    log(productId, QStringLiteral("Extracting %1 files with Windows PowerShell")
                       .arg(expected > 0 ? QString::number(expected) : QStringLiteral("the")));
    const QString command = QStringLiteral("$ErrorActionPreference='Stop'; Expand-Archive -LiteralPath %1 -DestinationPath %2 -Force")
                                .arg(shellQuote(QDir::toNativeSeparators(archive)),
                                     shellQuote(QDir::toNativeSeparators(destination)));
    QProcess process;
    // Windows PowerShell 5.1 loads the Expand-Archive of a PowerShell 7
    // module path it inherits and then fails with "Cannot find an overload for
    // ExtractToDirectory". Let it build its own default module path.
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.remove(QStringLiteral("PSModulePath"));
    process.setProcessEnvironment(environment);
    process.setProgram(QStringLiteral("powershell.exe"));
    process.setArguments({QStringLiteral("-NoLogo"), QStringLiteral("-NoProfile"),
                          QStringLiteral("-NonInteractive"), QStringLiteral("-ExecutionPolicy"),
                          QStringLiteral("Bypass"), QStringLiteral("-Command"), command});
#else
    // Info-ZIP is available on every supported distribution and, unlike a
    // shell command, passing arguments directly preserves spaces and prevents
    // package paths from being interpreted as code.
    log(productId, QStringLiteral("Extracting the package with unzip"));
    QProcess process;
    process.setProgram(QStringLiteral("unzip"));
    process.setArguments({QStringLiteral("-q"), QStringLiteral("-o"), archive,
                          QStringLiteral("-d"), destination});
#endif
    process.start();
    if (!process.waitForStarted(15000)) {
        if (error) *error = QStringLiteral("Could not start the extraction tool: %1").arg(process.errorString());
        return false;
    }
    while (!process.waitForFinished(200)) {
        if (m_cancelled) {
            process.kill();
            process.waitForFinished();
            if (error) {
                *error = QStringLiteral("Installation cancelled.");
            }
            return false;
        }
        const int done = countFiles(destination);
        report(productId,
               expected > 0 ? 740 + static_cast<int>(180.0 * qMin(done, expected) / expected) : -1,
               QStringLiteral("extract"),
               expected > 0 ? flux_text("FluxSetup.ProgressExtracting").arg(done).arg(expected)
                            : flux_text("FluxSetup.InstallingApplicationFiles"));
    }
    const QString standardError = QString::fromLocal8Bit(process.readAllStandardError()).trimmed();
    const QString standardOutput = QString::fromLocal8Bit(process.readAllStandardOutput()).trimmed();
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        log(productId, QStringLiteral("Extraction failed, exit code %1").arg(process.exitCode()));
        if (!standardError.isEmpty()) log(productId, standardError);
        if (!standardOutput.isEmpty()) log(productId, standardOutput);
        if (error) {
            *error = QStringLiteral("Could not extract package: %1").arg(standardError);
        }
        return false;
    }
    log(productId, QStringLiteral("Extracted %1 files in %2 s").arg(countFiles(destination))
                       .arg(QString::number(elapsed.elapsed() / 1000.0, 'f', 1)));
    return true;
}

bool InstallEngine::activateStaging(const QString &staging, const Product &product,
                                    const QString &target, QString *error)
{
    const QString id = product.id;
    QString source = product.packageRoot.isEmpty() ? staging : QDir(staging).filePath(product.packageRoot);
    source = QDir::cleanPath(source);
    const QString backup = target + QStringLiteral(".flux-backup-")
        + QUuid::createUuid().toString(QUuid::WithoutBraces);
    const bool hadExisting = QFileInfo::exists(target);
    QString detail;

    if (hadExisting) {
        log(id, QStringLiteral("Moving the existing installation aside"));
        if (!renameWithRetry(*this, id, target, backup, &detail)) {
            if (error) {
                *error = QStringLiteral(
                    "Could not replace the existing installation at %1. Windows reported: %2. "
                    "A file in that folder is probably open in another program: close OBS Studio, "
                    "Flux applications, File Explorer windows showing the folder and any antivirus scan, then retry.")
                             .arg(QDir::toNativeSeparators(target), detail);
            }
            return false;
        }
    }

    log(id, QStringLiteral("Activating the new installation"));
    if (!renameWithRetry(*this, id, source, target, &detail)) {
        if (hadExisting) {
            log(id, QStringLiteral("Restoring the previous installation"));
            renameWithRetry(*this, id, backup, target, &detail);
        }
        if (error) {
            *error = QStringLiteral("Could not activate the new installation (%1). The previous version was restored.")
                         .arg(detail);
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
