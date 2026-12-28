#pragma once

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QString>

#include <vector>

/* Moves per-scene-collection files when OBS renames or duplicates a collection.
 *
 * Flux files are named after the collection. OBS copies a collection's own JSON
 * for both operations, so the plugin records in it which collection the files
 * belong to, with a stamp that is renewed on every save. A loaded collection
 * that names another one is a fresh copy and takes over that collection's
 * files. */
namespace fxm::collection_store {

struct FilePair {
    QString source;
    QString target;
};

inline QString backup_name(const QString &path, const char *reason)
{
    const QString base = path + QLatin1Char('.') + QString::fromLatin1(reason) +
                         QLatin1Char('-') + QString::number(QDateTime::currentMSecsSinceEpoch());
    /* Two backups can fall in the same millisecond. */
    QString name = base;
    for (int i = 2; QFile::exists(name); ++i)
        name = base + QLatin1Char('-') + QString::number(i);
    return name;
}

/* Copies every source over its target. Files a deleted collection left at a
 * target are set aside, never destroyed. adopted_marker remembers the stamp, so
 * the same copy is not repeated over later edits if OBS does not get to save
 * the new marker. Returns true when files were taken over. */
inline bool adopt(const std::vector<FilePair> &pairs, const QString &adopted_marker,
                  const QString &stamp, QString *error = nullptr)
{
    if (stamp.isEmpty())
        return false;
    QFile marker(adopted_marker);
    if (marker.open(QIODevice::ReadOnly) && QString::fromUtf8(marker.readAll()) == stamp)
        return false;
    marker.close();

    bool any_source = false;
    for (const FilePair &pair : pairs)
        any_source = any_source || QFile::exists(pair.source);
    if (!any_source)
        return false;

    for (const FilePair &pair : pairs) {
        QDir().mkpath(QFileInfo(pair.target).absolutePath());
        if (QFile::exists(pair.target) &&
            !QFile::rename(pair.target, backup_name(pair.target, "replaced"))) {
            if (error)
                *error = QStringLiteral("Could not set aside %1").arg(pair.target);
            return false;
        }
        if (QFile::exists(pair.source) && !QFile::copy(pair.source, pair.target)) {
            if (error)
                *error = QStringLiteral("Could not copy %1").arg(pair.source);
            return false;
        }
    }

    QDir().mkpath(QFileInfo(adopted_marker).absolutePath());
    QSaveFile written(adopted_marker);
    if (written.open(QIODevice::WriteOnly)) {
        written.write(stamp.toUtf8());
        written.commit();
    }
    return true;
}

/* After a rename the old name is free again; a new collection using it must not
 * inherit the renamed one's files. They are kept under a backup name. */
inline void retire(const QStringList &paths)
{
    for (const QString &path : paths) {
        if (QFile::exists(path))
            QFile::rename(path, backup_name(path, "renamed"));
    }
}

} // namespace fxm::collection_store
