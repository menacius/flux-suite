#include "app-settings.h"

#include "workspace.h"

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <QtQml/qqmlengine.h>

namespace {

AppSettings *g_settings = nullptr;

QVariantMap defaults()
{
    return {
        {QStringLiteral("confirmExit"), true},
        {QStringLiteral("recordFolder"), QStandardPaths::writableLocation(QStandardPaths::MoviesLocation)},
        {QStringLiteral("startMaximized"), true},
        {QStringLiteral("thumbnailInterval"), 0.0},
        {QStringLiteral("projectorResolution"), QString()}, /* "WxH"; empty: the canvas */
        {QStringLiteral("projectorFps"), 0},                /* 0: the canvas */
        {QStringLiteral("projectorOnTop"), false},
        {QStringLiteral("projectorHideCursor"), true},
        {QStringLiteral("projectorBorderless"), false},
        {QStringLiteral("projectorRestore"), false},
        {QStringLiteral("projectorsOpen"), QString()},
        {QStringLiteral("remoteEnabled"), false},
        {QStringLiteral("remotePort"), 4455},
        {QStringLiteral("remoteAuth"), true},
        {QStringLiteral("remotePassword"), QString()},
    };
}

} // namespace

AppSettings *AppSettings::instance()
{
    if (!g_settings)
        g_settings = new AppSettings;
    return g_settings;
}

AppSettings *AppSettings::create(QQmlEngine *, QJSEngine *)
{
    AppSettings *settings = instance();
    QJSEngine::setObjectOwnership(settings, QJSEngine::CppOwnership);
    return settings;
}

AppSettings::AppSettings()
{
    QFile file(path());
    if (file.open(QIODevice::ReadOnly))
        m_values = QJsonDocument::fromJson(file.readAll()).object().toVariantMap();
}

QString AppSettings::dataFolder() const
{
    return QDir::toNativeSeparators(QFileInfo(path()).absolutePath());
}

QString AppSettings::path() const
{
    return Workspace::instance()->dataRoot() + QStringLiteral("/settings.json");
}

QVariantMap AppSettings::values() const
{
    QVariantMap all = defaults();
    for (auto it = m_values.begin(); it != m_values.end(); ++it)
        all.insert(it.key(), it.value());
    return all;
}

void AppSettings::setValue(const QString &key, const QVariant &value)
{
    if (values().value(key) == value)
        return;
    if (defaults().value(key) == value)
        m_values.remove(key);
    else
        m_values.insert(key, value);
    save();
    emit changed();
}

void AppSettings::resetValue(const QString &key)
{
    if (m_values.remove(key) == 0)
        return;
    save();
    emit changed();
}

void AppSettings::openDataFolder() const
{
    QDesktopServices::openUrl(QUrl::fromLocalFile(dataFolder()));
}

void AppSettings::save() const
{
    QDir().mkpath(QFileInfo(path()).absolutePath());
    QSaveFile file(path());
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(QJsonObject::fromVariantMap(m_values)).toJson());
        file.commit();
    }
}
