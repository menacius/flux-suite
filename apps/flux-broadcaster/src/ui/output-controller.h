#pragma once

/* Outputs (streams, recordings, replay buffers) and the audio mixer, for
 * QML.
 *
 * Owns the output manager (encoders, muxers, mixer) and the list of
 * outputs, stored as JSON next to the scene collection. Each output has its
 * own feed (a canvas, or one source for an ISO recording), size, target and
 * encoder settings; outputs that end up with the same feed, size and
 * encoder settings share one encode. Secrets (stream keys, WHIP tokens) are
 * encrypted for the Windows user (DPAPI) and never reach the interface. */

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

    /* Each output's settings (no secrets): id, name, kind, goLive, protocol,
     * server, hasKey, folder, format, feed, feedLabel, width, height, codec, color,
     * rateControl, bitrate, cq, preset, keyframeSeconds, audioBitrate,
     * replaySeconds. */
    Q_PROPERTY(QVariantList outputs READ outputs NOTIFY outputsChanged)
    /* Output id -> state (off, connecting, live, reconnecting, failed), time,
     * kbps, dropped, droppedPercent, megabytes, error, target, encode
     * ("A", "B"...), encodeLabel, shared (outputs in the same encode),
     * lastSaved. */
    Q_PROPERTY(QVariantMap status READ status NOTIFY statusChanged)
    /* Running encodes: letter, label, feedLabel, outputs (names), encodeMs, skipped. */
    Q_PROPERTY(QVariantList encodes READ encodes NOTIFY statusChanged)
    Q_PROPERTY(bool streaming READ streaming NOTIFY statusChanged)
    Q_PROPERTY(bool recording READ recording NOTIFY statusChanged)
    /* Some output that Go Live starts is running. */
    Q_PROPERTY(bool live READ live NOTIFY statusChanged)
    Q_PROPERTY(QString liveTime READ liveTime NOTIFY statusChanged)
    Q_PROPERTY(bool encoderAvailable READ encoderAvailable CONSTANT)
    Q_PROPERTY(QString encoderProblem READ encoderProblem CONSTANT)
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

    QVariantList outputs() const;
    QVariantMap status() const;
    QVariantList encodes() const;
    bool streaming() const;
    bool recording() const;
    bool live() const;
    QString liveTime() const;
    bool encoderAvailable() const { return m_encoderAvailable; }
    QString encoderProblem() const { return m_encoderProblem; }
    QVariantList channels() const;
    QVariantMap channelStatus() const;
    QVariantMap levels() const { return m_levels; }
    QString lastError() const { return m_lastError; }

    /* kind: stream, record, replay. Returns the new output's id. */
    Q_INVOKABLE QString addOutput(const QString &kind);
    Q_INVOKABLE void removeOutput(const QString &id);
    Q_INVOKABLE void toggleOutput(const QString &id);
    /* Starts every output marked for Go Live, or stops them when some run. */
    Q_INVOKABLE void toggleLive();
    /* Starts every output of a kind (record, replay), or stops them when some run. */
    Q_INVOKABLE void toggleKind(const QString &kind);
    Q_INVOKABLE void stopAll();
    Q_INVOKABLE void saveReplay(const QString &id);

    /* Keys as in `outputs`. Encoder settings apply the next time the output starts. */
    Q_INVOKABLE void setOutputSetting(const QString &id, const QString &key, const QVariant &value);
    /* Stream key, SRT stream id or WHIP bearer token. */
    Q_INVOKABLE void setOutputSecret(const QString &id, const QString &secret);
    Q_INVOKABLE void openOutputFolder(const QString &id) const;

    /* Audio: kind is desktop, input or tone; device "" is the default. */
    Q_INVOKABLE QVariantList audioDevices(const QString &kind) const;
    Q_INVOKABLE void addAudioChannel(const QString &kind, const QString &device, const QString &name);
    Q_INVOKABLE void removeAudioChannel(const QString &id);
    /* Adds the "Flux Motion titles" channel when there is none: called when
     * the scene collection has a title source. */
    Q_INVOKABLE void ensureTitlesChannel();
    Q_INVOKABLE void setChannelVolume(const QString &id, double db);
    Q_INVOKABLE void setChannelMuted(const QString &id, bool muted);

signals:
    void outputsChanged();
    void statusChanged();
    void channelsChanged();
    void levelsChanged();
    void lastErrorChanged();

private:
    struct Output {
        QString id;
        QString name;
        QString kind = QStringLiteral("stream"); /* stream, record, replay */
        bool goLive = true;
        /* Stream */
        QString protocol = QStringLiteral("rtmp"); /* rtmp, srt, whip */
        QString server;
        QString secret;
        /* Record and replay */
        QString folder;
        QString format = QStringLiteral("mkv"); /* mkv, mp4, hls */
        double replaySeconds = 30;
        /* Feed and encoder */
        QString feed = QStringLiteral("canvas:0");
        int width = 0, height = 0; /* 0: the feed's own size */
        QString codec = QStringLiteral("h264");
        QString color = QStringLiteral("sdr"); /* sdr, sdr10, pq, hlg */
        QString rateControl = QStringLiteral("cbr");
        int bitrate = 6000;
        int cq = 20;
        int preset = 5;
        double keyframeSeconds = 2.0;
        int audioBitrate = 160;

        QString path;      /* the file being recorded */
        QString lastError; /* surfaced once */
    };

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
    void loadVersion1(const QJsonObject &root);
    void save();
    void scheduleSave();
    void applyChannels();
    void openInput(Channel &channel);
    void setError(const QString &error);
    void updateLevels();
    void pollStatus();
    Output *find(const QString &id);
    const Output *find(const QString &id) const;
    Output makeOutput(const QString &kind);
    bool startOutput(Output &output);
    QString stateName(const flux::broadcaster::media::OutputStatus &status) const;
    QString targetText(const Output &output) const;

    std::unique_ptr<flux::broadcaster::media::OutputManager> m_manager;
    bool m_encoderAvailable = false;
    QString m_encoderProblem;
    QString m_defaultFolder;

    std::vector<Output> m_outputs;
    int m_nextOutput = 1;

    std::vector<Channel> m_channels;
    int m_nextChannel = 1;
    QVariantMap m_levels;
    QString m_lastError;

    QTimer m_statusTimer;
    QTimer m_levelTimer;
    QTimer m_saveTimer;
};
