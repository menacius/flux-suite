#pragma once

/* Streaming, recording and the audio mixer, for QML.
 *
 * Owns the output manager (encoders, muxers, mixer) and its settings,
 * stored as JSON next to the scene collection. The stream key is encrypted
 * for the Windows user (DPAPI); it never appears in the file as text. */

#include "engine/media/output-manager.h"

#include <QObject>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <memory>

class QQmlEngine;
class QJSEngine;

class OutputController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(bool streaming READ streaming NOTIFY statusChanged)
    Q_PROPERTY(bool recording READ recording NOTIFY statusChanged)
    /* off, connecting, live, reconnecting, failed */
    Q_PROPERTY(QString streamState READ streamState NOTIFY statusChanged)
    Q_PROPERTY(QString recordState READ recordState NOTIFY statusChanged)
    Q_PROPERTY(QVariantMap stream READ stream NOTIFY statusChanged)
    Q_PROPERTY(QVariantMap record READ record NOTIFY statusChanged)
    Q_PROPERTY(QVariantMap encoder READ encoder NOTIFY statusChanged)
    Q_PROPERTY(bool encoderAvailable READ encoderAvailable CONSTANT)
    Q_PROPERTY(QString encoderProblem READ encoderProblem CONSTANT)
    Q_PROPERTY(QVariantMap settings READ settings NOTIFY settingsChanged)
    Q_PROPERTY(bool hasStreamKey READ hasStreamKey NOTIFY settingsChanged)
    Q_PROPERTY(QVariantList channels READ channels NOTIFY channelsChanged)
    /* Channel id -> "Capturing", "Device not found"... */
    Q_PROPERTY(QVariantMap channelStatus READ channelStatus NOTIFY statusChanged)
    /* Channel id (and "master") -> [left, right] peak in dBFS since the last update. */
    Q_PROPERTY(QVariantMap levels READ levels NOTIFY levelsChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)

public:
    explicit OutputController(QObject *parent = nullptr);
    ~OutputController() override;
    static OutputController *create(QQmlEngine *, QJSEngine *);

    bool streaming() const;
    bool recording() const;
    QString streamState() const;
    QString recordState() const;
    QVariantMap stream() const;
    QVariantMap record() const;
    QVariantMap encoder() const;
    bool encoderAvailable() const { return m_encoderAvailable; }
    QString encoderProblem() const { return m_encoderProblem; }
    QVariantMap settings() const;
    bool hasStreamKey() const { return !m_streamKey.isEmpty(); }
    QVariantList channels() const;
    QVariantMap channelStatus() const;
    QVariantMap levels() const { return m_levels; }
    QString lastError() const { return m_lastError; }

    Q_INVOKABLE void toggleStream();
    Q_INVOKABLE void toggleRecording();
    Q_INVOKABLE void stopAll();

    /* Keys: streamServer, recordFolder, recordFormat, codec, rateControl,
     * bitrate, cq, preset, keyframeSeconds, audioBitrate. */
    Q_INVOKABLE void setSetting(const QString &key, const QVariant &value);
    Q_INVOKABLE void setStreamKey(const QString &key);
    Q_INVOKABLE void openRecordingsFolder() const;

    /* Audio: kind is desktop, input or tone; device "" is the default. */
    Q_INVOKABLE QVariantList audioDevices(const QString &kind) const;
    Q_INVOKABLE void addAudioChannel(const QString &kind, const QString &device, const QString &name);
    Q_INVOKABLE void removeAudioChannel(const QString &id);
    Q_INVOKABLE void setChannelVolume(const QString &id, double db);
    Q_INVOKABLE void setChannelMuted(const QString &id, bool muted);

signals:
    void statusChanged();
    void settingsChanged();
    void channelsChanged();
    void levelsChanged();
    void lastErrorChanged();

private:
    struct Channel {
        QString id;
        QString kind;
        QString device;
        QString name;
        double volumeDb = 0;
        bool muted = false;
        std::shared_ptr<flux::broadcaster::media::AudioInput> input;
    };

    QString settingsPath() const;
    void load();
    void save();
    void scheduleSave();
    void applyChannels();
    void openInput(Channel &channel);
    void setError(const QString &error);
    void updateLevels();
    flux::broadcaster::media::EncoderSettings encoderSettings() const;
    QString streamUrl() const;
    QVariantMap outputMap(flux::broadcaster::media::OutputKind kind) const;
    QString stateName(flux::broadcaster::media::OutputKind kind) const;

    std::unique_ptr<flux::broadcaster::media::OutputManager> m_manager;
    bool m_encoderAvailable = false;
    QString m_encoderProblem;

    /* Settings */
    QString m_streamServer;
    QString m_streamKey;
    QString m_recordFolder;
    QString m_recordFormat = QStringLiteral("mkv");
    QString m_codec = QStringLiteral("h264");
    QString m_rateControl = QStringLiteral("cbr");
    int m_bitrate = 6000;
    int m_cq = 20;
    int m_preset = 5;
    double m_keyframeSeconds = 2.0;
    int m_audioBitrate = 160;
    QString m_recordPath; /* the file being recorded */

    std::vector<Channel> m_channels;
    int m_nextChannel = 1;
    QVariantMap m_levels;
    QString m_lastError;

    QTimer m_statusTimer;
    QTimer m_levelTimer;
    QTimer m_saveTimer;
    QString m_lastStreamError;
    QString m_lastRecordError;
};
