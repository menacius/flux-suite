#pragma once

/* The GPU the broadcaster runs on, for the status bar and settings. */

#include <QObject>
#include <QString>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

class GpuStatus : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(QString adapterName READ adapterName CONSTANT)
    Q_PROPERTY(QString vendor READ vendor CONSTANT)
    Q_PROPERTY(QString videoMemory READ videoMemory CONSTANT)
    Q_PROPERTY(QString featureLevel READ featureLevel CONSTANT)
    Q_PROPERTY(QString shaderModel READ shaderModel CONSTANT)
    Q_PROPERTY(QStringList capabilities READ capabilities CONSTANT)
    Q_PROPERTY(QStringList adapters READ adapters CONSTANT)
    /* DLSS Ray Reconstruction: an RTX card, and its module beside the app. */
    Q_PROPERTY(bool rtx READ rtx CONSTANT)
    Q_PROPERTY(bool reconstructionInstalled READ reconstructionInstalled CONSTANT)
    /* The upscalers of ray traced sets: their files beside the app. */
    Q_PROPERTY(bool dlssInstalled READ dlssInstalled CONSTANT)
    Q_PROPERTY(bool fsrInstalled READ fsrInstalled CONSTANT)

public:
    explicit GpuStatus(QObject *parent = nullptr);

    QString adapterName() const { return m_adapterName; }
    QString vendor() const { return m_vendor; }
    QString videoMemory() const { return m_videoMemory; }
    QString featureLevel() const { return m_featureLevel; }
    QString shaderModel() const { return m_shaderModel; }
    QStringList capabilities() const { return m_capabilities; }
    QStringList adapters() const { return m_adapters; }
    bool rtx() const { return m_rtx; }
    bool reconstructionInstalled() const;
    bool dlssInstalled() const;
    bool fsrInstalled() const;

private:
    QString m_adapterName;
    QString m_vendor;
    QString m_videoMemory;
    QString m_featureLevel;
    QString m_shaderModel;
    QStringList m_capabilities;
    QStringList m_adapters;
    bool m_rtx = false;
};
