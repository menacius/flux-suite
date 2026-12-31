#include "file-name.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStringList>

namespace {

/* What Windows does not allow in a name, as spaces. */
QString clean(QString text)
{
    static const QRegularExpression bad(QStringLiteral("[<>:\"/\\\\|?*\\x00-\\x1f]+"));
    return text.replace(bad, QStringLiteral(" ")).simplified();
}

/* One part of the path: no dots or spaces at its ends, not too long, and not
 * a device's name. */
QString part_of(QString text)
{
    text = text.simplified().left(150);
    while (text.endsWith(QLatin1Char('.')) || text.endsWith(QLatin1Char(' ')))
        text.chop(1);
    while (text.startsWith(QLatin1Char(' ')) || text.startsWith(QLatin1Char('.')))
        text.remove(0, 1);
    static const QRegularExpression device(QStringLiteral("^(con|prn|aux|nul|com\\d|lpt\\d)(\\..*)?$"),
                                           QRegularExpression::CaseInsensitiveOption);
    if (device.match(text).hasMatch())
        text.prepend(QLatin1Char('_'));
    return text;
}

} // namespace

QString expand_file_name(const QString &pattern, const QHash<QString, QString> &values, const QDateTime &now)
{
    static const QRegularExpression token(QStringLiteral("\\{([^{}]*)\\}"));
    const QHash<QString, QString> moment{
        {QStringLiteral("date"), now.toString(QStringLiteral("yyyy-MM-dd"))},
        {QStringLiteral("time"), now.toString(QStringLiteral("HH-mm-ss"))},
        {QStringLiteral("year"), now.toString(QStringLiteral("yyyy"))},
        {QStringLiteral("month"), now.toString(QStringLiteral("MM"))},
        {QStringLiteral("day"), now.toString(QStringLiteral("dd"))},
        {QStringLiteral("hour"), now.toString(QStringLiteral("HH"))},
        {QStringLiteral("minute"), now.toString(QStringLiteral("mm"))},
        {QStringLiteral("second"), now.toString(QStringLiteral("ss"))},
    };
    QString expanded;
    qsizetype done = 0;
    for (auto it = token.globalMatch(pattern); it.hasNext();) {
        const QRegularExpressionMatch match = it.next();
        expanded += pattern.mid(done, match.capturedStart() - done);
        const QString key = match.captured(1).trimmed().toLower();
        expanded += clean(moment.contains(key) ? moment.value(key) : values.value(key));
        done = match.capturedEnd();
    }
    expanded += pattern.mid(done);
    expanded.replace(QLatin1Char('\\'), QLatin1Char('/'));

    QStringList parts;
    for (const QString &part : expanded.split(QLatin1Char('/'))) {
        static const QRegularExpression bad(QStringLiteral("[<>:\"|?*\\x00-\\x1f]+"));
        const QString kept = part_of(QString(part).replace(bad, QStringLiteral(" ")));
        if (!kept.isEmpty())
            parts << kept;
    }
    return parts.isEmpty() ? now.toString(QStringLiteral("yyyy-MM-dd HH-mm-ss")) : parts.join(QLatin1Char('/'));
}

FileNamer::FileNamer(QString folder, QString pattern, QString extension)
    : m_folder(std::move(folder)), m_pattern(std::move(pattern)), m_extension(std::move(extension))
{
}

void FileNamer::setValues(QHash<QString, QString> values)
{
    std::lock_guard lock(m_mutex);
    m_values = std::move(values);
}

QString FileNamer::next()
{
    std::lock_guard lock(m_mutex);
    QHash<QString, QString> values = m_values;
    values.insert(QStringLiteral("part"), QString::number(++m_part));
    const QString base = QDir(m_folder).filePath(expand_file_name(m_pattern, values, QDateTime::currentDateTime()));
    QString path = base + m_extension;
    for (int n = 2; QFile::exists(path); ++n)
        path = QStringLiteral("%1 (%2)%3").arg(base).arg(n).arg(m_extension);
    QDir().mkpath(QFileInfo(path).absolutePath());
    return path;
}
