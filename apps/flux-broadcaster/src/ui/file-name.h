#pragma once

/* The names of recordings and replays, from a template as
 * "{date} {time} {Lower third.Name}".
 *
 * A {name} is replaced by its value: the date and time of the moment, or one
 * of `values` (keys in lower case). One that is not known gives nothing. A
 * "/" written in the template makes a folder; a value never does. */

#include <QDateTime>
#include <QHash>
#include <QString>

#include <mutex>

/* The path under its folder, without extension; never empty. */
QString expand_file_name(const QString &pattern, const QHash<QString, QString> &values, const QDateTime &now);

/* The files of one run of an output. next() is safe from any thread: the
 * muxer asks for the next file of a split recording from its own. */
class FileNamer {
public:
    FileNamer(QString folder, QString pattern, QString extension);
    /* The values the {names} take from now on. */
    void setValues(QHash<QString, QString> values);
    /* The path of a new file, its folder made; never one that exists. */
    QString next();

private:
    std::mutex m_mutex;
    const QString m_folder, m_pattern, m_extension;
    QHash<QString, QString> m_values;
    int m_part = 0;
};
