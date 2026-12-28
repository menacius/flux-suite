#pragma once

/* The internet speed test of the Performance stats: the answer time, then
 * the download and the upload over several connections, against Cloudflare's
 * speed test (speed.cloudflare.com). Only made-up bytes are sent. It runs
 * when asked for, and never beside a stream: it would take the broadcast's
 * bandwidth.
 *
 * For tests: FLUX_BROADCASTER_SPEEDTEST_URL names another server with the
 * same __down and __up, and FLUX_BROADCASTER_TEST_SPEEDTEST=1 runs a test
 * at start and prints its results. */

#include <QElapsedTimer>
#include <QHash>
#include <QNetworkAccessManager>
#include <QObject>
#include <QTimer>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <vector>

class QNetworkReply;

class SpeedTest : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    /* idle, latency, download, upload, done, failed. */
    Q_PROPERTY(QString phase READ phase NOTIFY changed)
    Q_PROPERTY(bool running READ running NOTIFY changed)
    /* 0 to 1 of the whole test. */
    Q_PROPERTY(double progress READ progress NOTIFY changed)
    /* The phase's speed as it goes. */
    Q_PROPERTY(double currentKbps READ currentKbps NOTIFY changed)
    /* This run's, -1 while not yet measured. */
    Q_PROPERTY(double latencyMs READ latencyMs NOTIFY changed)
    Q_PROPERTY(double jitterMs READ jitterMs NOTIFY changed)
    Q_PROPERTY(double downloadKbps READ downloadKbps NOTIFY changed)
    Q_PROPERTY(double uploadKbps READ uploadKbps NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    /* The last finished test, kept between runs: {downloadKbps, uploadKbps,
     * latencyMs, jitterMs, at (ISO date)}; empty before the first. */
    Q_PROPERTY(QVariantMap last READ last NOTIFY changed)

public:
    explicit SpeedTest(QObject *parent = nullptr);

    QString phase() const { return m_phase; }
    bool running() const;
    double progress() const;
    double currentKbps() const { return m_current; }
    double latencyMs() const { return m_latency; }
    double jitterMs() const { return m_jitter; }
    double downloadKbps() const { return m_download; }
    double uploadKbps() const { return m_upload; }
    QString error() const { return m_error; }
    QVariantMap last() const;

    Q_INVOKABLE void start();
    Q_INVOKABLE void cancel();

signals:
    void changed();

private:
    QNetworkReply *request(const QString &path, const QByteArray *body);
    void ping();
    void transfer(const QString &phase);
    void launch();
    void tick();
    void finishPhase();
    void fail(const QString &error);
    void abortAll();

    QNetworkAccessManager m_network;
    QString m_server;
    QString m_phase = QStringLiteral("idle");
    QString m_error;
    double m_latency = -1, m_jitter = -1, m_download = -1, m_upload = -1;
    double m_current = 0;

    QTimer m_tick, m_watch;
    QElapsedTimer m_clock;              /* of the phase */
    std::vector<double> m_pings;        /* ms */
    QHash<QNetworkReply *, qint64> m_replies; /* with the bytes counted of each */
    QByteArray m_payload;
    qint64 m_bytes = 0, m_warmBytes = 0, m_lastBytes = 0;
    qint64 m_warmAt = -1, m_lastAt = 0;
    int m_run = 0; /* replies of an earlier run are ignored */
    int m_requests = 0; /* of the phase */
    bool m_print = false;
};
