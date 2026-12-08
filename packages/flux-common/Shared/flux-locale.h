#pragma once

#include <QHash>
#include <QSettings>
#include <QString>

/* User-interface text of Flux Encoder and Flux Suite Setup.
 *
 * Each application embeds its language file as the Qt resource
 * :/locale/en-US.ini (keys such as FluxEncoder.Start="Start"). A key that is
 * missing from the file is returned unchanged, so a missing entry is visible
 * instead of silently blank. Flux Motion uses fxm_tr() and its own
 * data/locale/en-US.ini, which OBS also reads. */
inline QString flux_text(const char *key)
{
    static const QHash<QString, QString> table = [] {
        QHash<QString, QString> values;
        QSettings ini(QStringLiteral(":/locale/en-US.ini"), QSettings::IniFormat);
        const QStringList keys = ini.allKeys();
        for (const QString &name : keys)
            values.insert(name, ini.value(name).toString());
        return values;
    }();
    const QString name = QString::fromLatin1(key);
    return table.value(name, name);
}
