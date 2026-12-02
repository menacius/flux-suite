#pragma once

#include "title-variables.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>

/* Reads the persisted variable table into the process-wide store. The OBS dock
 * owns editing and saving (TitleDock::save_title_variables); processes without
 * the dock, such as the standalone Editor, use this to see the same table.
 * Missing or corrupt settings leave the current store untouched. */
namespace fxm::variables {

inline void load_from_settings()
{
    QSettings settings(QStringLiteral("FluxMotion"), QStringLiteral("Dock"));
    const QByteArray json = settings.value(QStringLiteral("TitleDock/titleVariables"))
                                .toString().toUtf8();
    if (json.isEmpty())
        return;
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(json, &error);
    if (error.error != QJsonParseError::NoError || !document.isArray())
        return;
    std::vector<Variable> variables;
    for (const QJsonValue &entry : document.array()) {
        const QJsonObject object = entry.toObject();
        variables.push_back({object.value(QStringLiteral("name")).toString().toStdString(),
                             object.value(QStringLiteral("value")).toString().toStdString()});
    }
    Store::instance().set_all(variables);
}

} // namespace fxm::variables
