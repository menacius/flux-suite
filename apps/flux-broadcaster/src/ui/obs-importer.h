#pragma once

/* "Import from OBS": lists what an OBS Studio installation has and brings the
 * chosen scene collections and profiles in as new ones of this app's, next to
 * the existing ones (obs-convert.h does the conversion). */

#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

class ObsImporter : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(QString folder READ folder NOTIFY changed)
    /* {file, name, scenes} */
    Q_PROPERTY(QVariantList collections READ collections NOTIFY changed)
    /* {folder, name, width, height, fps} */
    Q_PROPERTY(QVariantList profiles READ profiles NOTIFY changed)

public:
    explicit ObsImporter(QObject *parent = nullptr);

    QString folder() const { return m_folder; }
    QVariantList collections() const { return m_collections; }
    QVariantList profiles() const { return m_profiles; }

    /* Reads OBS's folder again (%APPDATA%/obs-studio unless another was chosen). */
    Q_INVOKABLE void scan();
    Q_INVOKABLE void chooseFolder(const QUrl &folder);
    /* {imported: [{kind, name, graphics}], notes: [{name, lines}]} */
    Q_INVOKABLE QVariantMap run(const QStringList &collectionFiles, const QStringList &profileFolders);

signals:
    void changed();

private:
    QString m_folder;
    QVariantList m_collections;
    QVariantList m_profiles;
};
