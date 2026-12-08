#pragma once

#include <QRegularExpression>
#include <QString>

/* A regular expression compiled once per call site instead of on every call.
 * Use it for constant patterns only:
 *     text.split(FXM_STATIC_REGEX(QStringLiteral("[\\r\\n]+")), Qt::SkipEmptyParts);
 */
#define FXM_STATIC_REGEX(...)                                              \
    ([]() -> const QRegularExpression & {                                  \
        static const QRegularExpression fxm_static_regex_(__VA_ARGS__);    \
        return fxm_static_regex_;                                          \
    }())

/* Replaces the characters Windows, macOS and Linux do not allow in file
 * names (and control characters) with `replacement`. */
inline QString fxm_safe_file_name(QString name, const QString &replacement = QStringLiteral("_"))
{
    name.replace(FXM_STATIC_REGEX(QStringLiteral("[\\\\/:*?\"<>|\\x00-\\x1F]")), replacement);
    return name;
}
