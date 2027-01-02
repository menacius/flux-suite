#pragma once

/* Themes and plugins that can be downloaded from within the app.
 *
 * The catalog is a JSON file beside the Flux Suite update feed, signed with
 * the same key (infrastructure/content-catalog/README.md): a plugin is
 * executable code, so nothing is taken that the key did not sign, and each
 * package is checked against the SHA-256 the catalog gives for it. The URLs
 * must be HTTPS under the update host.
 *
 * A theme or a connector is in use as soon as it is downloaded. A plugin's DLL may be
 * loaded, so it is kept aside and put in place (or removed) at the next
 * start, before the plugins load: applyPending().
 *
 * What was downloaded is listed in <data>/content/installed.json, with the
 * files of each, so that it can be updated and removed.
 *
 * For trying a catalog before it is published: FLUX_CONTENT_CATALOG names a
 * local catalog.json, whose packages are local files beside it; it needs no
 * signature. Nothing else than a local file is accepted there. */

#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QUrl>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <memory>

class QCryptographicHash;
class QNetworkReply;
class QQmlEngine;
class QJSEngine;
class QTemporaryFile;

class ContentStore : public QObject {
    Q_OBJECT
    QML_NAMED_ELEMENT(ContentStore)
    QML_SINGLETON
    /* "" (not asked yet), "loading", "ready", "error". */
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    /* "theme", "plugin" or "connector" when the error is of one download or removal, empty
     * when it is of the list. */
    Q_PROPERTY(QString errorType READ errorType NOTIFY changed)
    /* [{ key, type ("theme", "plugin", "connector"), name, version, author, description,
     * size, installed, installedVersion, update, removing, waiting (for a
     * restart), busy }]: what the catalog offers, and what was downloaded
     * before and is no longer offered. */
    Q_PROPERTY(QVariantList items READ items NOTIFY changed)
    /* The one being downloaded: how far, 0 to 1. */
    Q_PROPERTY(double progress READ progress NOTIFY progressChanged)
    /* The connectors downloaded (Settings → Accounts), each as its file
     * describes it (infrastructure/content-catalog/README.md). They are data,
     * not code: web pages to dock and a streaming server. */
    Q_PROPERTY(QVariantList connectors READ connectors NOTIFY connectorsChanged)

public:
    static ContentStore *instance();
    static ContentStore *create(QQmlEngine *, QJSEngine *);
    /* The plugins downloaded or removed since the last start, put in place. */
    static void applyPending();

    QString state() const { return m_state; }
    QString error() const { return m_error; }
    QString errorType() const { return m_actionError.isEmpty() ? QString() : m_actionType; }
    QVariantList items() const { return m_items; }
    double progress() const { return m_progress; }
    QVariantList connectors() const;

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void install(const QString &key);
    Q_INVOKABLE void remove(const QString &key);

signals:
    void changed();
    void progressChanged();
    void connectorsChanged();

private:
    struct Entry {
        QString type, id, name, version, author, description;
        QUrl url;
        QByteArray sha256;
        qint64 size = 0;
        QString key() const { return type + QLatin1Char(':') + id; }
    };

    ContentStore() = default;
    void readCatalog(const QByteArray &payload, const QUrl &base);
    void fail(const QString &error);
    void rebuild();
    const Entry *entry(const QString &key) const;
    void finishInstall(const Entry &entry, const QString &package);
    bool installTheme(const Entry &entry, const QString &package, QString *error);
    bool installConnector(const Entry &entry, const QString &package, QString *error);
    bool stagePlugin(const Entry &entry, const QString &package, QString *error);

    QNetworkAccessManager m_network;
    QList<Entry> m_catalog;
    QVariantList m_items;
    QString m_state;
    QString m_error;
    /* What went wrong with the last download or removal. */
    QString m_actionError;
    QString m_actionType;
    QString m_busy;
    double m_progress = 0;
};
