#include "workspace.h"

#include "engine-controller.h"
#include "output-controller.h"
#include "title-store.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJSValue>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <QtQml/qqmlengine.h>

namespace {

Workspace *g_workspace = nullptr;

bool isCollection(const QString &kind)
{
    return kind == QLatin1String("collection");
}

/* A file's JSON object; empty if it has none. */
QJsonObject read_object(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

bool write_object(const QString &path, const QJsonObject &object)
{
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(QJsonDocument(object).toJson()) >= 0 && file.commit();
}

QJsonArray accounts_in(const QJsonObject &profile)
{
    return profile.value(QStringLiteral("accounts")).toObject().value(QStringLiteral("list")).toArray();
}

} // namespace

Workspace *Workspace::instance()
{
    if (!g_workspace)
        g_workspace = new Workspace;
    return g_workspace;
}

Workspace *Workspace::create(QQmlEngine *, QJSEngine *)
{
    Workspace *workspace = instance();
    QJSEngine::setObjectOwnership(workspace, QJSEngine::CppOwnership);
    return workspace;
}

Workspace::Workspace()
{
    m_collectionOverride = qEnvironmentVariable("FLUX_BROADCASTER_COLLECTION");
    m_profileOverride = qEnvironmentVariable("FLUX_BROADCASTER_OUTPUTS");
    if (!m_collectionOverride.isEmpty())
        m_collection = QFileInfo(m_collectionOverride).completeBaseName();
    if (!m_profileOverride.isEmpty())
        m_profile = QFileInfo(m_profileOverride).completeBaseName();

    m_fresh = m_collectionOverride.isEmpty() && m_profileOverride.isEmpty() &&
              qEnvironmentVariable("FLUX_BROADCASTER_DATA").isEmpty() &&
              !QFileInfo::exists(root() + QStringLiteral("/workspace.json")) &&
              !QFileInfo::exists(root() + QStringLiteral("/scene-collection.json")) &&
              !QFileInfo::exists(root() + QStringLiteral("/settings.json")) &&
              QDir(root() + QStringLiteral("/collections")).entryList({QStringLiteral("*.json")}, QDir::Files).isEmpty();
    QFile file(root() + QStringLiteral("/workspace.json"));
    if (file.open(QIODevice::ReadOnly)) {
        const QJsonObject state = QJsonDocument::fromJson(file.readAll()).object();
        if (m_collectionOverride.isEmpty())
            m_collection = state.value(QStringLiteral("collection")).toString();
        if (m_profileOverride.isEmpty())
            m_profile = state.value(QStringLiteral("profile")).toString();
    }
    migrate();
    /* A remembered one that is gone: the first there is, else a new one. */
    for (const QString kind : {QStringLiteral("collection"), QStringLiteral("profile")}) {
        if (isCollection(kind) ? collectionFixed() : profileFixed())
            continue;
        QString &current = isCollection(kind) ? m_collection : m_profile;
        const QStringList existing = names(folder(kind));
        if (current.isEmpty() || !existing.contains(current))
            current = existing.isEmpty() ? tr("Untitled") : existing.first();
    }
    storeState();
    migrateAccounts();
    loadAccounts();
}

QString Workspace::root()
{
    /* FLUX_BROADCASTER_DATA: another folder for collections and profiles (tests). */
    const QString override = qEnvironmentVariable("FLUX_BROADCASTER_DATA");
    return override.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) : override;
}

QString Workspace::folder(const QString &kind) const
{
    return isCollection(kind) || kind == QLatin1String("collections") ? QStringLiteral("collections")
                                                                       : QStringLiteral("profiles");
}

QString Workspace::pathFor(const QString &kind, const QString &name) const
{
    return root() + QLatin1Char('/') + folder(kind) + QLatin1Char('/') + name + QStringLiteral(".json");
}

QStringList Workspace::names(const QString &folderName) const
{
    QStringList list;
    const QDir dir(root() + QLatin1Char('/') + folder(folderName));
    for (const QFileInfo &info : dir.entryInfoList({QStringLiteral("*.json")}, QDir::Files, QDir::Name | QDir::IgnoreCase))
        list << info.completeBaseName();
    /* The one in use is listed even before its first save. */
    const QString current = folderName == QLatin1String("collections") ? m_collection : m_profile;
    if (!current.isEmpty() && !list.contains(current))
        list << current;
    list.sort(Qt::CaseInsensitive);
    return list;
}

QString Workspace::collectionPath() const
{
    return collectionFixed() ? m_collectionOverride : pathFor(QStringLiteral("collection"), m_collection);
}

QString Workspace::profilePath() const
{
    return profileFixed() ? m_profileOverride : pathFor(QStringLiteral("profile"), m_profile);
}

void Workspace::migrate()
{
    /* Before collections and profiles there was one of each. */
    const auto adopt = [this](const QString &kind, const QString &oldFile) {
        if (isCollection(kind) ? collectionFixed() : profileFixed())
            return;
        const QDir dir(root() + QLatin1Char('/') + folder(kind));
        if (!dir.entryList({QStringLiteral("*.json")}, QDir::Files).isEmpty())
            return;
        const QString old = root() + QLatin1Char('/') + oldFile;
        if (!QFileInfo::exists(old))
            return;
        const QString name = tr("Untitled");
        QDir().mkpath(root() + QLatin1Char('/') + folder(kind));
        if (QFile::copy(old, pathFor(kind, name)))
            (isCollection(kind) ? m_collection : m_profile) = name;
    };
    adopt(QStringLiteral("collection"), QStringLiteral("scene-collection.json"));
    adopt(QStringLiteral("profile"), QStringLiteral("outputs.json"));
}

/* The accounts were the app's (settings.json) before they were the profile's:
 * every profile there is gets them, as they applied to all. Runs before
 * AppSettings reads its file, which asks for this object first. */
void Workspace::migrateAccounts() const
{
    const QString settingsPath = root() + QStringLiteral("/settings.json");
    QJsonObject settings = read_object(settingsPath);
    const QJsonArray before = settings.value(QStringLiteral("accounts")).toArray();
    if (before.isEmpty())
        return;
    QStringList files;
    const QDir dir(root() + QStringLiteral("/profiles"));
    for (const QFileInfo &info : dir.entryInfoList({QStringLiteral("*.json")}, QDir::Files))
        files << info.absoluteFilePath();
    if (profileFixed() && QFileInfo::exists(m_profileOverride))
        files << m_profileOverride;
    bool all = !files.isEmpty();
    for (const QString &path : files) {
        QJsonObject profile = read_object(path);
        if (profile.isEmpty()) {
            all = false; /* not to be read now: at the next start */
            continue;
        }
        if (profile.contains(QStringLiteral("accounts")))
            continue;
        QJsonArray list;
        for (const QJsonValue &value : before) {
            QJsonObject account = value.toObject();
            /* Ids of outputs are a profile's own ("out3" is another one elsewhere). */
            if (QFileInfo(path) != QFileInfo(profilePath()))
                account.remove(QStringLiteral("output"));
            list.append(account);
        }
        profile.insert(QStringLiteral("accounts"), QJsonObject{{QStringLiteral("list"), list}});
        all = write_object(path, profile) && all;
    }
    if (!all)
        return;
    /* The old list stays in the file, under a name nothing reads. */
    settings.remove(QStringLiteral("accounts"));
    settings.insert(QStringLiteral("accountsBeforeProfiles"), before);
    write_object(settingsPath, settings);
}

void Workspace::loadAccounts()
{
    m_accounts = accounts_in(read_object(profilePath())).toVariantList();
}

void Workspace::setAccounts(const QVariant &given)
{
    /* A list from QML arrives as a script value. */
    const QVariantList accounts =
        (given.metaType() == QMetaType::fromType<QJSValue>() ? given.value<QJSValue>().toVariant() : given).toList();
    if (accounts == m_accounts)
        return;
    m_accounts = accounts;
    setProfileSection(QStringLiteral("accounts"),
                      QJsonObject{{QStringLiteral("list"), QJsonArray::fromVariantList(accounts)}});
    emit accountsChanged();
}

QStringList Workspace::otherProfilesWith(const QString &accountId) const
{
    QStringList found;
    for (const QString &name : profiles()) {
        if (name == m_profile)
            continue;
        for (const QJsonValue &value : accounts_in(read_object(pathFor(QStringLiteral("profile"), name))))
            if (value.toObject().value(QStringLiteral("id")).toString() == accountId) {
                found << name;
                break;
            }
    }
    return found;
}

void Workspace::storeState() const
{
    QDir().mkpath(root());
    QJsonObject state;
    if (!collectionFixed())
        state.insert(QStringLiteral("collection"), m_collection);
    if (!profileFixed())
        state.insert(QStringLiteral("profile"), m_profile);
    if (collectionFixed() && profileFixed())
        return;
    QSaveFile file(root() + QStringLiteral("/workspace.json"));
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(state).toJson());
        file.commit();
    }
}

QString Workspace::checkName(const QString &kind, const QString &name) const
{
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty())
        return tr("Give it a name.");
    static const QString forbidden = QStringLiteral("<>:\"/\\|?*");
    for (const QChar c : trimmed)
        if (forbidden.contains(c) || c.unicode() < 32)
            return tr("A name cannot contain %1").arg(forbidden);
    if (trimmed.endsWith(QLatin1Char('.')))
        return tr("A name cannot end with a dot.");
    for (const QString &existing : names(folder(kind)))
        if (existing.compare(trimmed, Qt::CaseInsensitive) == 0)
            return isCollection(kind) ? tr("There is a scene collection with that name.")
                                      : tr("There is a profile with that name.");
    return {};
}

QString Workspace::uniqueName(const QString &kind, const QString &base) const
{
    QString name = base;
    for (int n = 2; !checkName(kind, name).isEmpty(); ++n)
        name = QStringLiteral("%1 %2").arg(base).arg(n);
    return name;
}

bool Workspace::canSwitch(const QString &kind)
{
    if (isCollection(kind) ? collectionFixed() : profileFixed()) {
        emit error(tr("This one is set by an environment variable and cannot change."));
        return false;
    }
    if (OutputController *outputs = OutputController::instance(); outputs && outputs->anyActive()) {
        emit error(isCollection(kind) ? tr("Stop the outputs before switching the scene collection.")
                                      : tr("Stop the outputs before switching the profile."));
        return false;
    }
    return true;
}

QJsonObject Workspace::profileSection(const QString &key) const
{
    QFile file(profilePath());
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object().value(key).toObject();
}

void Workspace::setProfileSection(const QString &key, const QJsonObject &value)
{
    QJsonObject root;
    {
        QFile file(profilePath());
        if (file.open(QIODevice::ReadOnly))
            root = QJsonDocument::fromJson(file.readAll()).object();
    }
    if (root.value(key).toObject() == value)
        return;
    root.insert(key, value);
    QDir().mkpath(QFileInfo(profilePath()).absolutePath());
    QSaveFile out(profilePath());
    if (out.open(QIODevice::WriteOnly)) {
        out.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
        out.commit();
    }
}

void Workspace::saveCurrent(const QString &kind)
{
    if (isCollection(kind)) {
        if (EngineController *engine = EngineController::instance())
            engine->saveNow();
    } else {
        if (EngineController *engine = EngineController::instance())
            engine->saveProfileSettings();
        if (OutputController *outputs = OutputController::instance())
            outputs->saveNow();
    }
}

void Workspace::apply(const QString &kind, const QString &name)
{
    (isCollection(kind) ? m_collection : m_profile) = name;
    storeState();
    if (isCollection(kind)) {
        if (EngineController *engine = EngineController::instance())
            engine->reloadCollection();
    } else {
        loadAccounts();
        if (OutputController *outputs = OutputController::instance())
            outputs->reloadProfile();
        if (EngineController *engine = EngineController::instance())
            engine->reloadProfileSettings();
        emit accountsChanged();
    }
    emit changed();
}

void Workspace::switchTo(const QString &kind, const QString &name)
{
    if (name == (isCollection(kind) ? m_collection : m_profile) || !canSwitch(kind))
        return;
    if (!names(folder(kind)).contains(name))
        return;
    saveCurrent(kind);
    apply(kind, name);
}

void Workspace::create(const QString &kind, const QString &name)
{
    if (!canSwitch(kind))
        return;
    if (const QString problem = checkName(kind, name); !problem.isEmpty()) {
        emit error(problem);
        return;
    }
    saveCurrent(kind);
    /* No file yet: loading it makes the defaults, the first save writes it. */
    apply(kind, name.trimmed());
    saveCurrent(kind);
}

void Workspace::duplicate(const QString &kind, const QString &name)
{
    if (!canSwitch(kind))
        return;
    if (const QString problem = checkName(kind, name); !problem.isEmpty()) {
        emit error(problem);
        return;
    }
    saveCurrent(kind);
    const QString from = isCollection(kind) ? collectionPath() : profilePath();
    QDir().mkpath(root() + QLatin1Char('/') + folder(kind));
    if (!QFile::copy(from, pathFor(kind, name.trimmed()))) {
        emit error(tr("The copy could not be written."));
        return;
    }
    /* A collection's copy has titles of its own. */
    if (isCollection(kind))
        titlestore::separate(pathFor(kind, name.trimmed()));
    apply(kind, name.trimmed());
}

void Workspace::rename(const QString &kind, const QString &name)
{
    if (isCollection(kind) ? collectionFixed() : profileFixed())
        return;
    const QString current = isCollection(kind) ? m_collection : m_profile;
    if (name.trimmed() == current)
        return;
    /* Another case of the same name is a rename too. */
    const QString problem = name.trimmed().compare(current, Qt::CaseInsensitive) == 0 ? QString() : checkName(kind, name);
    if (!problem.isEmpty()) {
        emit error(problem);
        return;
    }
    saveCurrent(kind);
    const QString from = pathFor(kind, current);
    const QString to = pathFor(kind, name.trimmed());
    if (QFileInfo::exists(from) && !QFile::rename(from, to)) {
        emit error(tr("It could not be renamed."));
        return;
    }
    (isCollection(kind) ? m_collection : m_profile) = name.trimmed();
    storeState();
    emit changed();
}

void Workspace::remove(const QString &kind, const QString &name)
{
    if (isCollection(kind) ? collectionFixed() : profileFixed())
        return;
    const QStringList all = names(folder(kind));
    if (all.size() <= 1) {
        emit error(isCollection(kind) ? tr("The last scene collection cannot be removed.")
                                      : tr("The last profile cannot be removed."));
        return;
    }
    if (name == (isCollection(kind) ? m_collection : m_profile)) {
        if (!canSwitch(kind))
            return;
        const QString next = all.first() == name ? all.at(1) : all.first();
        saveCurrent(kind);
        apply(kind, next);
    }
    const QString path = pathFor(kind, name);
    if (QFileInfo::exists(path) && !QFile::moveToTrash(path) && !QFile::remove(path))
        emit error(tr("It could not be removed."));
    emit changed();
}

void Workspace::importFile(const QString &kind, const QUrl &file)
{
    const QString source = file.toLocalFile();
    QFile input(source);
    if (!input.open(QIODevice::ReadOnly) || !QJsonDocument::fromJson(input.readAll()).isObject()) {
        emit error(tr("%1 is not a Flux Broadcaster file.").arg(QFileInfo(source).fileName()));
        return;
    }
    const QString name = uniqueName(kind, QFileInfo(source).completeBaseName());
    QDir().mkpath(root() + QLatin1Char('/') + folder(kind));
    if (!QFile::copy(source, pathFor(kind, name))) {
        emit error(tr("It could not be imported."));
        return;
    }
    if (isCollection(kind))
        titlestore::separate(pathFor(kind, name));
    emit changed();
}

void Workspace::exportFile(const QString &kind, const QUrl &file)
{
    saveCurrent(kind);
    QString target = file.toLocalFile();
    if (!target.endsWith(QStringLiteral(".json"), Qt::CaseInsensitive))
        target += QStringLiteral(".json");
    const QString from = isCollection(kind) ? collectionPath() : profilePath();
    if (QFileInfo::exists(target))
        QFile::remove(target);
    if (!QFile::copy(from, target))
        emit error(tr("%1 could not be written.").arg(QFileInfo(target).fileName()));
}
