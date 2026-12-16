#include "layout-store.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

#include <cstdio>

LayoutStore::LayoutStore(QObject *parent) : QObject(parent)
{
    m_path = qEnvironmentVariable("FLUX_BROADCASTER_LAYOUTS");
    if (m_path.isEmpty())
        m_path = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/layouts.json");
}

QString LayoutStore::load() const
{
    QFile file(m_path);
    if (!file.open(QIODevice::ReadOnly))
        return QStringLiteral("{}");
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    return doc.isObject() ? QString::fromUtf8(doc.toJson(QJsonDocument::Compact)) : QStringLiteral("{}");
}

bool LayoutStore::save(const QString &json) const
{
    const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8());
    if (!doc.isObject()) {
        std::fprintf(stderr, "[layouts] not a JSON object\n");
        return false;
    }
    QDir().mkpath(QFileInfo(m_path).absolutePath());
    QSaveFile file(m_path);
    if (!file.open(QIODevice::WriteOnly)) {
        std::fprintf(stderr, "[layouts] cannot write %s\n", qPrintable(m_path));
        return false;
    }
    file.write(doc.toJson(QJsonDocument::Indented));
    if (!file.commit()) {
        std::fprintf(stderr, "[layouts] cannot write %s\n", qPrintable(m_path));
        return false;
    }
    return true;
}
