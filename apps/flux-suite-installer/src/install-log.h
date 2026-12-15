#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QFile>
#include <QString>
#include <QStringList>

/* Line protocol between the elevated installer process and the dashboard.
 *
 * An elevated child cannot report through signals, so it appends one line per
 * event to a file named by --log and the dashboard reads the new lines while it
 * waits:
 *
 *   L|<text>            one log line
 *   S|<stage>|<text>    the current stage and its status text
 *   P|<permille>        overall progress, 0..1000, or -1 when unknown
 *   R|<0 or 1>|<text>   the final result (1 means success)
 */
namespace InstallLog {

inline QString stamp()
{
    return QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss.zzz"));
}

inline QString singleLine(QString text)
{
    text.replace(QLatin1Char('\r'), QLatin1Char(' '));
    text.replace(QLatin1Char('\n'), QStringLiteral(" / "));
    return text;
}

inline void append(const QString &path, const QString &line)
{
    if (path.isEmpty()) return;
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Append)) return;
    file.write((singleLine(line) + QLatin1Char('\n')).toUtf8());
}

/* Reads the lines that were appended since the previous call. A line that is
 * still being written is kept until its newline arrives. */
class Reader final {
public:
    explicit Reader(QString path) : m_path(std::move(path)) {}

    QStringList readNew()
    {
        QStringList lines;
        QFile file(m_path);
        if (!file.open(QIODevice::ReadOnly)) return lines;
        if (!file.seek(m_offset)) return lines;
        m_pending += file.readAll();
        m_offset = file.pos();
        int newline = 0;
        while ((newline = m_pending.indexOf('\n')) >= 0) {
            lines << QString::fromUtf8(m_pending.left(newline)).trimmed();
            m_pending.remove(0, newline + 1);
        }
        return lines;
    }

    const QString &path() const { return m_path; }

private:
    QString m_path;
    qint64 m_offset = 0;
    QByteArray m_pending;
};

}
