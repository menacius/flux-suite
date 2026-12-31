#include "content-store.h"

#include "theme-manager.h"
#include "workspace.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJSEngine>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTemporaryFile>

#include <private/qzipreader_p.h>

#include <algorithm>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>

namespace {

constexpr auto kHost = "software.omniatv.com";
constexpr auto kPath = "/flux-suite/";
constexpr auto kCatalog = "https://software.omniatv.com/flux-suite/content/catalog.json";
constexpr qint64 kMaxCatalog = 4 * 1024 * 1024;
constexpr qint64 kMaxPackage = 512 * 1024 * 1024;

bool trusted(const QUrl &url)
{
    return url.isValid() && url.scheme() == QLatin1String("https") &&
           url.host().compare(QLatin1String(kHost), Qt::CaseInsensitive) == 0 && (url.port() == -1 || url.port() == 443) &&
           url.userInfo().isEmpty() && url.path().startsWith(QLatin1String(kPath)) &&
           !url.path().contains(QLatin1String(".."));
}

QString localCatalog()
{
    const QString value = qEnvironmentVariable("FLUX_CONTENT_CATALOG");
    const QString path = value.startsWith(QLatin1String("file:")) ? QUrl(value).toLocalFile() : value;
    /* Not a share of another computer. */
    return path.startsWith(QLatin1String("//")) || path.startsWith(QLatin1String("\\\\")) ? QString() : path;
}

/* ECDSA P-256 over SHA-256, as the update feed is signed
 * (tools/sign-update-feed.ps1 of the installer). */
bool signed_by_us(const QByteArray &payload, const QByteArray &base64)
{
    QFile file(QStringLiteral(":/content/update-public-key.json"));
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QJsonObject key = QJsonDocument::fromJson(file.readAll()).object();
    const QByteArray x = QByteArray::fromBase64(key.value(QStringLiteral("x")).toString().toLatin1());
    const QByteArray y = QByteArray::fromBase64(key.value(QStringLiteral("y")).toString().toLatin1());
    QByteArray signature = QByteArray::fromBase64(base64.trimmed());
    if (key.value(QStringLiteral("algorithm")).toString() != QLatin1String("ECDSA-P256-SHA256") || x.size() != 32 ||
        y.size() != 32 || signature.size() != 64)
        return false;

    const BCRYPT_ECCKEY_BLOB header{BCRYPT_ECDSA_PUBLIC_P256_MAGIC, 32};
    QByteArray blob(reinterpret_cast<const char *>(&header), sizeof header);
    blob += x + y;
    QByteArray digest = QCryptographicHash::hash(payload, QCryptographicHash::Sha256);
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_KEY_HANDLE publicKey = nullptr;
    const bool valid =
        BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) >= 0 &&
        BCryptImportKeyPair(algorithm, nullptr, BCRYPT_ECCPUBLIC_BLOB, &publicKey,
                            reinterpret_cast<PUCHAR>(blob.data()), ULONG(blob.size()), 0) >= 0 &&
        BCryptVerifySignature(publicKey, nullptr, reinterpret_cast<PUCHAR>(digest.data()), ULONG(digest.size()),
                              reinterpret_cast<PUCHAR>(signature.data()), ULONG(signature.size()), 0) >= 0;
    if (publicKey)
        BCryptDestroyKey(publicKey);
    if (algorithm)
        BCryptCloseAlgorithmProvider(algorithm, 0);
    return valid;
}

/* ---- what is installed ---- */

QString data_root() { return Workspace::dataRootPath(); }
QString content_folder() { return data_root() + QStringLiteral("/content"); }
QString pending_folder(const QString &id) { return content_folder() + QStringLiteral("/pending/") + id; }
QString connector_file(const QString &id) { return data_root() + QStringLiteral("/connectors/") + id + QStringLiteral(".json"); }

QJsonObject read_installed()
{
    QFile file(content_folder() + QStringLiteral("/installed.json"));
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

bool write_installed(const QJsonObject &installed)
{
    QDir().mkpath(content_folder());
    QSaveFile file(content_folder() + QStringLiteral("/installed.json"));
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(QJsonDocument(installed).toJson(QJsonDocument::Indented));
    return file.commit();
}

/* A path inside a folder, as a package or installed.json may name one: no
 * drive, no way up or out. */
bool safe_path(const QString &path)
{
    if (path.isEmpty() || path.startsWith(QLatin1Char('/')) || path.contains(QLatin1Char('\\')) ||
        path.contains(QLatin1Char(':')))
        return false;
    for (const QString &part : path.split(QLatin1Char('/'), Qt::SkipEmptyParts))
        if (part == QLatin1String(".") || part == QLatin1String("..") || part.endsWith(QLatin1Char('.')) ||
            part.endsWith(QLatin1Char(' ')))
            return false;
    return true;
}

/* The files listed, and the folders left empty by them. */
bool delete_files(const QString &root, const QJsonArray &files)
{
    bool all = true;
    for (const QJsonValue &value : files) {
        const QString name = value.toString();
        if (!safe_path(name))
            continue;
        const QString path = root + QLatin1Char('/') + name;
        if (QFileInfo::exists(path) && !QFile::remove(path)) {
            all = false;
            continue;
        }
        for (int cut = name.lastIndexOf(QLatin1Char('/')); cut > 0; cut = name.lastIndexOf(QLatin1Char('/'), cut - 1))
            if (!QDir(root).rmdir(name.left(cut)))
                break;
    }
    return all;
}

QStringList files_under(const QString &folder)
{
    QStringList files;
    QDirIterator it(folder, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext())
        files << QDir(folder).relativeFilePath(it.next());
    return files;
}

/* The package (a zip, or the one file it is) into an empty folder. */
bool unpack(const QString &package, const QString &single, const QString &folder, QString *error)
{
    QDir(folder).removeRecursively();
    if (!QDir().mkpath(folder)) {
        *error = ContentStore::tr("The download could not be saved.");
        return false;
    }
    QFile file(package);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = ContentStore::tr("The download could not be saved.");
        return false;
    }
    if (file.peek(4) != QByteArray("PK\x03\x04", 4)) {
        file.close();
        if (!single.isEmpty() && QFile::copy(package, folder + QLatin1Char('/') + single))
            return true;
        *error = ContentStore::tr("The package is not one that can be opened.");
        return false;
    }
    QZipReader zip(&file);
    qint64 total = 0;
    const auto entries = zip.fileInfoList();
    for (const QZipReader::FileInfo &info : entries) {
        total += info.size;
        if (info.isSymLink || !safe_path(info.filePath) || total > kMaxPackage) {
            *error = ContentStore::tr("The package is not one that can be opened.");
            return false;
        }
    }
    for (const QZipReader::FileInfo &info : entries) {
        if (!info.isFile)
            continue;
        const QString path = folder + QLatin1Char('/') + info.filePath;
        const QByteArray data = zip.fileData(info.filePath);
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile out(path);
        if (data.size() != info.size || !out.open(QIODevice::WriteOnly) || out.write(data) != data.size()) {
            *error = ContentStore::tr("The package is not one that can be opened.");
            return false;
        }
    }
    return true;
}

/* A connector as the app can use it: a name, and pages over HTTPS only. A
 * server, if it names one, takes a stream. */
bool usable_connector(const QJsonObject &connector)
{
    if (connector.value(QStringLiteral("schema")).toInt() != 1 ||
        connector.value(QStringLiteral("name")).toString().trimmed().isEmpty())
        return false;
    const auto https = [](const QString &url) { return url.isEmpty() || url.startsWith(QLatin1String("https://")); };
    for (const QJsonValue &dock : connector.value(QStringLiteral("docks")).toArray()) {
        const QString url = dock.toObject().value(QStringLiteral("url")).toString();
        if (url.isEmpty() || !https(url))
            return false;
    }
    const QJsonObject stream = connector.value(QStringLiteral("stream")).toObject();
    const QString server = stream.value(QStringLiteral("server")).toString();
    return https(stream.value(QStringLiteral("keyUrl")).toString()) &&
           (server.isEmpty() || server.startsWith(QLatin1String("rtmp://")) || server.startsWith(QLatin1String("rtmps://")));
}

} // namespace

ContentStore *ContentStore::instance()
{
    static ContentStore store;
    return &store;
}

ContentStore *ContentStore::create(QQmlEngine *, QJSEngine *)
{
    ContentStore *store = instance();
    QJSEngine::setObjectOwnership(store, QJSEngine::CppOwnership);
    return store;
}

void ContentStore::applyPending()
{
    QJsonObject installed = read_installed();
    const QString plugins = data_root() + QStringLiteral("/plugins");
    bool changed = false;
    for (const QString &key : installed.keys()) {
        QJsonObject item = installed.value(key).toObject();
        const QString id = key.section(QLatin1Char(':'), 1);
        if (!key.startsWith(QLatin1String("plugin:")) || !safe_path(id) || id.contains(QLatin1Char('/')))
            continue;
        if (item.value(QStringLiteral("remove")).toBool()) {
            /* A file in use stays listed, for the next start. */
            if (!delete_files(plugins, item.value(QStringLiteral("files")).toArray()))
                continue;
            QDir(pending_folder(id)).removeRecursively();
            installed.remove(key);
            changed = true;
            continue;
        }
        const QJsonObject next = item.value(QStringLiteral("pending")).toObject();
        if (next.isEmpty())
            continue;
        const QString staged = pending_folder(id);
        const QStringList files = files_under(staged);
        if (files.isEmpty())
            continue;
        if (!delete_files(plugins, item.value(QStringLiteral("files")).toArray()))
            continue;
        bool moved = true;
        for (const QString &name : files) {
            const QString to = plugins + QLatin1Char('/') + name;
            QDir().mkpath(QFileInfo(to).absolutePath());
            QFile::remove(to);
            moved = QFile::copy(staged + QLatin1Char('/') + name, to) && moved;
        }
        item.insert(QStringLiteral("files"), QJsonArray::fromStringList(files));
        if (moved) {
            item.insert(QStringLiteral("version"), next.value(QStringLiteral("version")));
            item.remove(QStringLiteral("pending"));
            QDir(staged).removeRecursively();
        }
        installed.insert(key, item);
        changed = true;
    }
    if (changed)
        write_installed(installed);
}

QVariantList ContentStore::connectors() const
{
    QVariantList list;
    const QJsonObject installed = read_installed();
    for (const QString &key : installed.keys()) {
        const QString id = key.section(QLatin1Char(':'), 1);
        if (!key.startsWith(QLatin1String("connector:")) || !safe_path(id) || id.contains(QLatin1Char('/')))
            continue;
        QFile file(connector_file(id));
        if (!file.open(QIODevice::ReadOnly))
            continue;
        QJsonObject connector = QJsonDocument::fromJson(file.readAll()).object();
        if (!usable_connector(connector))
            continue;
        connector.insert(QStringLiteral("id"), id);
        list.append(connector.toVariantMap());
    }
    return list;
}

void ContentStore::refresh()
{
    if (m_state == QLatin1String("loading"))
        return;
    m_state = QStringLiteral("loading");
    m_error.clear();
    m_actionError.clear();
    rebuild();

    const QString local = localCatalog();
    if (!local.isEmpty()) {
        QFile file(local);
        if (!file.open(QIODevice::ReadOnly))
            fail(tr("%1 cannot be read.").arg(QDir::toNativeSeparators(local)));
        else
            readCatalog(file.read(kMaxCatalog), QUrl::fromLocalFile(QFileInfo(local).absoluteFilePath()));
        return;
    }

    const auto get = [this](const QUrl &url) {
        QNetworkRequest request(url);
        request.setTransferTimeout(20000);
        QNetworkReply *reply = m_network.get(request);
        connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 got) {
            if (got > kMaxCatalog)
                reply->abort();
        });
        return reply;
    };
    QNetworkReply *catalog = get(QUrl(QLatin1String(kCatalog)));
    connect(catalog, &QNetworkReply::finished, this, [this, catalog, get] {
        catalog->deleteLater();
        /* Nothing published yet. */
        if (catalog->error() == QNetworkReply::ContentNotFoundError) {
            m_catalog.clear();
            m_state = QStringLiteral("ready");
            rebuild();
            return;
        }
        if (catalog->error() != QNetworkReply::NoError) {
            fail(tr("The list could not be downloaded: %1").arg(catalog->errorString()));
            return;
        }
        const QByteArray payload = catalog->readAll();
        QNetworkReply *signature = get(QUrl(QLatin1String(kCatalog) + QStringLiteral(".sig")));
        connect(signature, &QNetworkReply::finished, this, [this, signature, payload] {
            signature->deleteLater();
            if (signature->error() != QNetworkReply::NoError || !signed_by_us(payload, signature->readAll()))
                fail(tr("The signature of the list is not valid, so it was not used."));
            else
                readCatalog(payload, QUrl(QLatin1String(kCatalog)));
        });
    });
}

void ContentStore::readCatalog(const QByteArray &payload, const QUrl &base)
{
    const QJsonObject catalog = QJsonDocument::fromJson(payload).object();
    if (catalog.value(QStringLiteral("schema")).toInt() != 1) {
        fail(tr("This version of Flux Broadcaster cannot read the list."));
        return;
    }
    static const QRegularExpression ids(QStringLiteral("^[a-z0-9]([a-z0-9._-]{0,62}[a-z0-9_-])?$"));
    static const QRegularExpression hashes(QStringLiteral("^[0-9a-f]{64}$"));
    m_catalog.clear();
    for (const QJsonValue &value : catalog.value(QStringLiteral("items")).toArray()) {
        const QJsonObject object = value.toObject();
        const auto text = [&object](const char *key) { return object.value(QLatin1String(key)).toString().trimmed(); };
        Entry item;
        item.type = text("type");
        item.id = text("id");
        item.name = text("name");
        item.version = text("version");
        item.author = text("author");
        item.description = text("description");
        item.url = base.resolved(QUrl(text("url")));
        item.sha256 = text("sha256").toLower().toLatin1();
        item.size = qint64(object.value(QStringLiteral("size")).toDouble());
        const bool from = base.isLocalFile() ? item.url.isLocalFile() : trusted(item.url);
        /* One that is not as it should be is left out, not the whole list. */
        if ((item.type != QLatin1String("theme") && item.type != QLatin1String("plugin") &&
             item.type != QLatin1String("connector")) ||
            !ids.match(item.id).hasMatch() || item.name.isEmpty() || item.version.isEmpty() || !from ||
            !hashes.match(QString::fromLatin1(item.sha256)).hasMatch() || item.size <= 0 || item.size > kMaxPackage ||
            entry(item.key()))
            continue;
        m_catalog.append(item);
    }
    m_state = QStringLiteral("ready");
    rebuild();
}

void ContentStore::fail(const QString &error)
{
    m_catalog.clear();
    m_state = QStringLiteral("error");
    m_error = error;
    rebuild();
}

const ContentStore::Entry *ContentStore::entry(const QString &key) const
{
    for (const Entry &item : m_catalog)
        if (item.key() == key)
            return &item;
    return nullptr;
}

void ContentStore::rebuild()
{
    const QJsonObject installed = read_installed();
    const auto row = [&](const QString &key, const Entry *offered) {
        const bool here = installed.contains(key);
        const QJsonObject item = installed.value(key).toObject();
        const QJsonObject next = item.value(QStringLiteral("pending")).toObject();
        const bool removing = item.value(QStringLiteral("remove")).toBool();
        const QString have = next.isEmpty() ? item.value(QStringLiteral("version")).toString()
                                            : next.value(QStringLiteral("version")).toString();
        return QVariantMap{
            {QStringLiteral("key"), key},
            {QStringLiteral("type"), key.section(QLatin1Char(':'), 0, 0)},
            {QStringLiteral("name"), offered ? offered->name : item.value(QStringLiteral("name")).toString()},
            {QStringLiteral("version"), offered ? offered->version : have},
            {QStringLiteral("author"), offered ? offered->author : QString()},
            {QStringLiteral("description"), offered ? offered->description : QString()},
            {QStringLiteral("size"), offered ? double(offered->size) : 0.0},
            {QStringLiteral("installed"), here && !removing},
            {QStringLiteral("installedVersion"), have},
            {QStringLiteral("update"), here && !removing && offered && offered->version != have},
            {QStringLiteral("removing"), removing},
            {QStringLiteral("waiting"), removing || !next.isEmpty()},
            {QStringLiteral("busy"), key == m_busy},
        };
    };
    QVariantList list;
    for (const Entry &item : m_catalog)
        list.append(row(item.key(), &item));
    for (const QString &key : installed.keys())
        if (!entry(key))
            list.append(row(key, nullptr));
    std::stable_sort(list.begin(), list.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value(QStringLiteral("name")).toString().localeAwareCompare(
                   b.toMap().value(QStringLiteral("name")).toString()) < 0;
    });
    m_items = list;
    if (!m_actionError.isEmpty())
        m_error = m_actionError;
    emit changed();
}

void ContentStore::install(const QString &key)
{
    const Entry *found = entry(key);
    if (!found || !m_busy.isEmpty())
        return;
    const Entry item = *found;
    m_actionType = item.type;
    m_busy = key;
    m_progress = 0;
    m_error.clear();
    m_actionError.clear();
    emit progressChanged();
    rebuild();

    auto package = std::make_shared<QTemporaryFile>();
    const auto finish = [this, item, package](const QString &problem) {
        m_busy.clear();
        if (!problem.isEmpty())
            m_actionError = tr("%1: %2").arg(item.name, problem);
        else
            finishInstall(item, package->fileName());
        rebuild();
    };
    const auto check = [item](QFile &file) {
        QCryptographicHash hash(QCryptographicHash::Sha256);
        return file.size() == item.size && file.seek(0) && hash.addData(&file) && hash.result().toHex() == item.sha256;
    };
    if (!package->open()) {
        finish(tr("The download could not be saved."));
        return;
    }
    if (item.url.isLocalFile()) {
        QFile source(item.url.toLocalFile());
        const bool copied = source.open(QIODevice::ReadOnly) && source.size() == item.size &&
                            package->write(source.readAll()) == item.size && package->flush();
        finish(copied && check(*package) ? QString() : tr("The download is not what the list describes."));
        return;
    }

    QNetworkRequest request(item.url);
    request.setTransferTimeout(30000);
    QNetworkReply *reply = m_network.get(request);
    const auto take = [reply, package, item] {
        package->write(reply->readAll());
        if (package->size() > item.size)
            reply->abort();
    };
    connect(reply, &QNetworkReply::readyRead, this, take);
    connect(reply, &QNetworkReply::downloadProgress, this, [this, item](qint64 got) {
        m_progress = std::min(1.0, double(got) / double(item.size));
        emit progressChanged();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, package, take, finish, check] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            finish(reply->errorString());
            return;
        }
        take();
        finish(package->flush() && check(*package) ? QString() : tr("The download is not what the list describes."));
    });
}

void ContentStore::finishInstall(const Entry &item, const QString &package)
{
    QString error;
    const bool done = item.type == QLatin1String("theme")       ? installTheme(item, package, &error)
                      : item.type == QLatin1String("connector") ? installConnector(item, package, &error)
                                                                : stagePlugin(item, package, &error);
    if (!done)
        m_actionError = tr("%1: %2").arg(item.name, error);
}

bool ContentStore::installConnector(const Entry &item, const QString &package, QString *error)
{
    QFile source(package);
    const QByteArray data = source.open(QIODevice::ReadOnly) ? source.read(kMaxCatalog) : QByteArray();
    if (!usable_connector(QJsonDocument::fromJson(data).object())) {
        *error = tr("The package has no connector.");
        return false;
    }
    const QString path = connector_file(item.id);
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
        *error = tr("The download could not be saved.");
        return false;
    }
    QJsonObject installed = read_installed();
    installed.insert(item.key(), QJsonObject{{QStringLiteral("name"), item.name}, {QStringLiteral("version"), item.version}});
    if (!write_installed(installed)) {
        *error = tr("The download could not be saved.");
        return false;
    }
    emit connectorsChanged();
    return true;
}

bool ContentStore::installTheme(const Entry &item, const QString &package, QString *error)
{
    const QString themes = ThemeManager::instance()->folder();
    QJsonObject installed = read_installed();
    if (!installed.contains(item.key()) && (QFileInfo::exists(themes + QLatin1Char('/') + item.id) ||
                                            QFileInfo::exists(themes + QLatin1Char('/') + item.id + QStringLiteral(".json")))) {
        *error = tr("The themes folder already has one of your own with this name.");
        return false;
    }
    const QString staged = pending_folder(item.id) + QStringLiteral("-theme");
    bool done = unpack(package, QStringLiteral("theme.json"), staged, error);
    if (done && !QFileInfo::exists(staged + QStringLiteral("/theme.json"))) {
        *error = tr("The package has no theme.");
        done = false;
    }
    QStringList files;
    if (done) {
        delete_files(themes, installed.value(item.key()).toObject().value(QStringLiteral("files")).toArray());
        for (const QString &name : files_under(staged)) {
            const QString path = item.id + QLatin1Char('/') + name;
            const QString to = themes + QLatin1Char('/') + path;
            QDir().mkpath(QFileInfo(to).absolutePath());
            QFile::remove(to);
            done = QFile::copy(staged + QLatin1Char('/') + name, to) && done;
            files << path;
        }
        installed.insert(item.key(), QJsonObject{{QStringLiteral("name"), item.name},
                                                 {QStringLiteral("version"), item.version},
                                                 {QStringLiteral("files"), QJsonArray::fromStringList(files)}});
        done = write_installed(installed) && done;
        if (!done)
            *error = tr("The download could not be saved.");
        ThemeManager::instance()->reload();
    }
    QDir(staged).removeRecursively();
    return done;
}

bool ContentStore::stagePlugin(const Entry &item, const QString &package, QString *error)
{
    const QString staged = pending_folder(item.id);
    if (!unpack(package, item.id + QStringLiteral(".dll"), staged, error)) {
        QDir(staged).removeRecursively();
        return false;
    }
    /* The plugins folder loads the DLLs at its top level. */
    if (QDir(staged).entryList({QStringLiteral("*.dll")}, QDir::Files).isEmpty()) {
        *error = tr("The package has no plugin.");
        QDir(staged).removeRecursively();
        return false;
    }
    QJsonObject installed = read_installed();
    /* Not over the files of another one that was downloaded. */
    const QStringList files = files_under(staged);
    for (auto it = installed.begin(); it != installed.end(); ++it) {
        if (it.key() == item.key() || !it.key().startsWith(QLatin1String("plugin:")))
            continue;
        for (const QJsonValue &file : it.value().toObject().value(QStringLiteral("files")).toArray())
            if (files.contains(file.toString(), Qt::CaseInsensitive)) {
                *error = tr("It would replace files of %1.").arg(it.value().toObject().value(QStringLiteral("name")).toString());
                QDir(staged).removeRecursively();
                return false;
            }
    }
    QJsonObject row = installed.value(item.key()).toObject();
    row.insert(QStringLiteral("name"), item.name);
    row.remove(QStringLiteral("remove"));
    row.insert(QStringLiteral("pending"), QJsonObject{{QStringLiteral("version"), item.version}});
    installed.insert(item.key(), row);
    if (write_installed(installed))
        return true;
    *error = tr("The download could not be saved.");
    return false;
}

void ContentStore::remove(const QString &key)
{
    QJsonObject installed = read_installed();
    if (!installed.contains(key) || !m_busy.isEmpty())
        return;
    m_error.clear();
    m_actionError.clear();
    m_actionType = key.section(QLatin1Char(':'), 0, 0);
    const QString id = key.section(QLatin1Char(':'), 1);
    QJsonObject item = installed.value(key).toObject();
    if (key.startsWith(QLatin1String("theme:"))) {
        if (ThemeManager::instance()->selected() == QStringLiteral("user:") + id)
            ThemeManager::instance()->select(QStringLiteral("dark"));
        delete_files(ThemeManager::instance()->folder(), item.value(QStringLiteral("files")).toArray());
        installed.remove(key);
        ThemeManager::instance()->reload();
    } else if (key.startsWith(QLatin1String("connector:"))) {
        /* The accounts made with it stay, for when it is downloaded again. */
        if (safe_path(id) && !id.contains(QLatin1Char('/')))
            QFile::remove(connector_file(id));
        installed.remove(key);
    } else if (item.value(QStringLiteral("files")).toArray().isEmpty()) {
        /* Downloaded and not yet put in place. */
        if (safe_path(id))
            QDir(pending_folder(id)).removeRecursively();
        installed.remove(key);
    } else {
        item.remove(QStringLiteral("pending"));
        item.insert(QStringLiteral("remove"), true);
        installed.insert(key, item);
    }
    if (!write_installed(installed))
        m_actionError = tr("The download could not be saved.");
    if (m_actionType == QLatin1String("connector"))
        emit connectorsChanged();
    rebuild();
}
