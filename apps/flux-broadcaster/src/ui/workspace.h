#pragma once

/* Scene collections and profiles, as in OBS.
 *
 * A scene collection is the scenes and their sources, with the media, the
 * audio channels, the transitions and the hotkeys of them
 * (collections/<name>.json); a profile is everything else that sets up the
 * broadcast: the video (canvas size and frame rate), studio mode, the
 * outputs, the monitoring device and the accounts (profiles/<name>.json).
 * workspace.json remembers which of each is in use.
 * All of it is in the app's data folder, next to layouts.json, which stays
 * the same whatever the collection and profile.
 *
 * The first run after this existed moves scene-collection.json and
 * outputs.json in as "Untitled" (copies: the old files stay).
 *
 * FLUX_BROADCASTER_COLLECTION or FLUX_BROADCASTER_OUTPUTS pin one file
 * (tests): that side cannot be switched then. FLUX_BROADCASTER_DATA puts
 * the folders somewhere else (tests). */

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

class QQmlEngine;
class QJSEngine;

class Workspace : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(QStringList collections READ collections NOTIFY changed)
    Q_PROPERTY(QString collection READ collection NOTIFY changed)
    Q_PROPERTY(bool collectionFixed READ collectionFixed CONSTANT)
    Q_PROPERTY(QStringList profiles READ profiles NOTIFY changed)
    Q_PROPERTY(QString profile READ profile NOTIFY changed)
    Q_PROPERTY(bool profileFixed READ profileFixed CONSTANT)
    /* The profile's accounts (Accounts.qml): { id, connector, name, fields,
     * docks, output }. Their sign-ins are AccountLink's, by id, and in no
     * profile's file: a copied profile shares them. */
    Q_PROPERTY(QVariantList accounts READ accounts NOTIFY accountsChanged)

public:
    static Workspace *instance();
    static Workspace *create(QQmlEngine *, QJSEngine *);

    QStringList collections() const { return names(QStringLiteral("collections")); }
    QString collection() const { return m_collection; }
    bool collectionFixed() const { return !m_collectionOverride.isEmpty(); }
    QStringList profiles() const { return names(QStringLiteral("profiles")); }
    QString profile() const { return m_profile; }
    bool profileFixed() const { return !m_profileOverride.isEmpty(); }
    /* No collection, profile or workspace file was there when the app started: the first run. */
    bool freshInstall() const { return m_fresh; }

    /* The folder of collections, profiles and the app's own settings. */
    QString dataRoot() const { return root(); }
    /* The same, without making the workspace: before the app object exists. */
    static QString dataRootPath() { return root(); }
    /* The files in use. */
    QString collectionPath() const;
    QString profilePath() const;

    /* kind is "collection" or "profile". Switching saves the current one
     * first. A profile does not switch while an output runs; a collection
     * does not either (its canvas may differ). Failures go to error(). */
    Q_INVOKABLE void switchTo(const QString &kind, const QString &name);
    /* A new empty one (the default scenes, or the default outputs and audio). */
    Q_INVOKABLE void create(const QString &kind, const QString &name);
    /* A copy of the current one under a new name, then switches to it. */
    Q_INVOKABLE void duplicate(const QString &kind, const QString &name);
    Q_INVOKABLE void rename(const QString &kind, const QString &name);
    /* Moves it to the recycle bin; the current one switches to another first. */
    Q_INVOKABLE void remove(const QString &kind, const QString &name);
    Q_INVOKABLE void importFile(const QString &kind, const QUrl &file);
    Q_INVOKABLE void exportFile(const QString &kind, const QUrl &file);
    /* Whether a name can be used for a new one: "" if so, else why not. */
    Q_INVOKABLE QString checkName(const QString &kind, const QString &name) const;

    /* A part of the profile's file that is not the outputs' (the video):
     * read, and written without touching the rest. */
    QJsonObject profileSection(const QString &key) const;
    void setProfileSection(const QString &key, const QJsonObject &value);

    QVariantList accounts() const { return m_accounts; }
    Q_INVOKABLE void setAccounts(const QVariant &accounts);
    /* The other profiles that have the account too. */
    Q_INVOKABLE QStringList otherProfilesWith(const QString &accountId) const;

signals:
    void changed();
    void accountsChanged();
    void error(const QString &message);

private:
    Workspace();

    static QString root();
    QString folder(const QString &kind) const;
    QString pathFor(const QString &kind, const QString &name) const;
    QStringList names(const QString &folderName) const;
    QString uniqueName(const QString &kind, const QString &base) const;
    void migrate();
    void migrateAccounts() const;
    void loadAccounts();
    void storeState() const;
    bool canSwitch(const QString &kind);
    void saveCurrent(const QString &kind);
    void apply(const QString &kind, const QString &name);

    QString m_collectionOverride;
    QString m_profileOverride;
    QString m_collection;
    QString m_profile;
    QVariantList m_accounts;
    bool m_fresh = false;
};
