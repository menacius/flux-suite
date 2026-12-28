#include "speed-test.h"

#include "app-settings.h"
#include "output-controller.h"

#include <QDateTime>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {

constexpr int kPings = 7;              /* the first opens the connection */
constexpr int kConnections = 4;        /* Qt keeps at most 6 to a host */
constexpr qint64 kWarmUpMs = 2000;     /* TCP still speeding up: not counted */
constexpr qint64 kPhaseMs = 10000;
/* Large requests: the server turns away many small ones (429). One that is
 * not done when the phase ends counts as far as it got. */
constexpr qint64 kDownloadBytes = 90'000'000;
constexpr qint64 kUploadBytes = 16'000'000;

double median(std::vector<double> values)
{
    std::sort(values.begin(), values.end());
    const std::size_t n = values.size();
    return n == 0 ? -1 : n % 2 ? values[n / 2] : (values[n / 2 - 1] + values[n / 2]) / 2;
}

} // namespace

SpeedTest::SpeedTest(QObject *parent) : QObject(parent)
{
    m_server = qEnvironmentVariable("FLUX_BROADCASTER_SPEEDTEST_URL", QStringLiteral("https://speed.cloudflare.com"));
    m_tick.setInterval(100);
    connect(&m_tick, &QTimer::timeout, this, &SpeedTest::tick);
    /* A stream that starts takes precedence: the test stops at once. */
    m_watch.setInterval(100);
    connect(&m_watch, &QTimer::timeout, this, [this] {
        if (!running())
            m_watch.stop();
        else if (OutputController *outputs = OutputController::instance(); outputs && outputs->streaming())
            fail(tr("A stream started: the test stopped, to leave it the connection."));
    });
    if (qEnvironmentVariableIntValue("FLUX_BROADCASTER_TEST_SPEEDTEST") == 1) {
        m_print = true;
        QTimer::singleShot(2000, this, &SpeedTest::start);
    }
}

bool SpeedTest::running() const
{
    return m_phase == QLatin1String("latency") || m_phase == QLatin1String("download") ||
           m_phase == QLatin1String("upload");
}

double SpeedTest::progress() const
{
    const double phase = m_clock.isValid() ? std::min(1.0, double(m_clock.elapsed()) / kPhaseMs) : 0.0;
    if (m_phase == QLatin1String("latency"))
        return 0.08 * double(m_pings.size()) / kPings;
    if (m_phase == QLatin1String("download"))
        return 0.08 + 0.46 * phase;
    if (m_phase == QLatin1String("upload"))
        return 0.54 + 0.46 * phase;
    return m_phase == QLatin1String("done") ? 1.0 : 0.0;
}

QVariantMap SpeedTest::last() const
{
    return AppSettings::instance()->value(QStringLiteral("speedTest")).toMap();
}

void SpeedTest::start()
{
    if (running())
        return;
    abortAll();
    m_latency = m_jitter = m_download = m_upload = -1;
    m_current = 0;
    m_error.clear();
    m_pings.clear();
    m_clock.invalidate();
    if (OutputController *outputs = OutputController::instance(); outputs && outputs->streaming()) {
        fail(tr("Stop the streams first: the test would take their bandwidth."));
        return;
    }
    m_phase = QStringLiteral("latency");
    m_watch.start();
    emit changed();
    ping();
}

void SpeedTest::cancel()
{
    if (!running())
        return;
    abortAll();
    m_phase = QStringLiteral("idle");
    m_current = 0;
    emit changed();
}

void SpeedTest::fail(const QString &error)
{
    abortAll();
    m_phase = QStringLiteral("failed");
    m_error = error;
    m_current = 0;
    if (m_print)
        std::fprintf(stderr, "[speedtest] failed: %s\n", qPrintable(error));
    emit changed();
}

void SpeedTest::abortAll()
{
    ++m_run;
    m_tick.stop();
    const auto replies = m_replies.keys();
    m_replies.clear();
    for (QNetworkReply *reply : replies) {
        reply->abort();
        reply->deleteLater();
    }
}

QNetworkReply *SpeedTest::request(const QString &path, const QByteArray *body)
{
    QNetworkRequest request{QUrl(m_server + path)};
    /* HTTP/2 would put every request on one TCP connection, which alone does
     * not fill a fast or distant link. */
    request.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("FluxBroadcaster-SpeedTest"));
    request.setTransferTimeout(10000);
    if (!body)
        return m_network.get(request);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/octet-stream"));
    return m_network.post(request, *body);
}

void SpeedTest::ping()
{
    QNetworkReply *reply = request(QStringLiteral("/__down?bytes=0"), nullptr);
    m_replies.insert(reply, 0);
    QElapsedTimer sent;
    sent.start();
    connect(reply, &QNetworkReply::finished, this, [this, reply, sent, run = m_run] {
        if (run != m_run)
            return;
        m_replies.remove(reply);
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            fail(tr("The test server cannot be reached: %1").arg(reply->errorString()));
            return;
        }
        m_pings.push_back(double(sent.nsecsElapsed()) / 1e6);
        if (int(m_pings.size()) < kPings) {
            emit changed();
            ping();
            return;
        }
        const std::vector<double> times(m_pings.begin() + 1, m_pings.end());
        m_latency = median(times);
        double differences = 0;
        for (std::size_t i = 1; i < times.size(); ++i)
            differences += std::fabs(times[i] - times[i - 1]);
        m_jitter = differences / double(times.size() - 1);
        transfer(QStringLiteral("download"));
    });
}

void SpeedTest::transfer(const QString &phase)
{
    abortAll();
    m_phase = phase;
    m_bytes = m_warmBytes = m_lastBytes = 0;
    m_warmAt = -1;
    m_lastAt = 0;
    m_current = 0;
    m_error.clear();
    m_requests = 0;
    if (phase == QLatin1String("upload") && m_payload.isEmpty())
        m_payload = QByteArray(kUploadBytes, '\0');
    m_clock.start();
    m_tick.start();
    for (int i = 0; i < kConnections; ++i)
        launch();
    emit changed();
}

void SpeedTest::launch()
{
    const bool up = m_phase == QLatin1String("upload");
    ++m_requests;
    QNetworkReply *reply = up ? request(QStringLiteral("/__up"), &m_payload)
                              : request(QStringLiteral("/__down?bytes=%1").arg(kDownloadBytes), nullptr);
    m_replies.insert(reply, 0);
    const int run = m_run;
    if (up) {
        connect(reply, &QNetworkReply::uploadProgress, this, [this, reply, run](qint64 sent, qint64) {
            if (run != m_run || !m_replies.contains(reply))
                return;
            qint64 &counted = m_replies[reply];
            if (sent > counted) {
                m_bytes += sent - counted;
                counted = sent;
            }
        });
    } else {
        connect(reply, &QNetworkReply::readyRead, this, [this, reply, run] {
            /* Read and thrown away: the reply must not pile it up. */
            if (run == m_run)
                m_bytes += reply->readAll().size();
        });
    }
    connect(reply, &QNetworkReply::finished, this, [this, reply, run] {
        if (run != m_run || !m_replies.contains(reply))
            return;
        m_replies.remove(reply);
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() == QNetworkReply::NoError)
            launch();
        else
            m_error = status == 429 ? tr("The test server asks to wait a while before another test.")
                                    : reply->errorString();
    });
}

void SpeedTest::tick()
{
    const qint64 now = m_clock.elapsed();
    if (m_warmAt < 0 && now >= kWarmUpMs) {
        m_warmAt = now;
        m_warmBytes = m_bytes;
    }
    if (now - m_lastAt >= 500) {
        m_current = double(m_bytes - m_lastBytes) * 8.0 / double(now - m_lastAt); /* bits/ms = kbps */
        m_lastBytes = m_bytes;
        m_lastAt = now;
    }
    /* Every connection gone: nothing more comes. */
    if (now >= kPhaseMs || m_replies.isEmpty())
        finishPhase();
    else
        emit changed();
}

void SpeedTest::finishPhase()
{
    const qint64 now = m_clock.elapsed();
    const qint64 from = m_warmAt >= 0 && now - m_warmAt >= 1000 ? m_warmAt : 0;
    const qint64 bytes = m_bytes - (from > 0 ? m_warmBytes : 0);
    /* Cut short (by the server or the network): what was measured after the
     * warm-up still counts. */
    const bool lost = m_replies.isEmpty() && !m_error.isEmpty() && from == 0 && now < kPhaseMs - 1000;
    if (m_print)
        std::fprintf(stderr, "[speedtest] %s: %lld bytes in %lld ms, %d requests%s%s\n", qPrintable(m_phase),
                     static_cast<long long>(m_bytes), static_cast<long long>(now), m_requests,
                     m_error.isEmpty() ? "" : ", ", qPrintable(m_error));
    if (bytes <= 0 || lost) {
        fail(m_error.isEmpty() ? tr("No data went through.") : tr("The test did not finish: %1").arg(m_error));
        return;
    }
    const double kbps = double(bytes) * 8.0 / double(std::max<qint64>(1, now - from));
    if (m_phase == QLatin1String("download")) {
        m_download = kbps;
        transfer(QStringLiteral("upload"));
        return;
    }
    m_upload = kbps;
    abortAll();
    m_phase = QStringLiteral("done");
    m_current = 0;
    m_error.clear();
    m_payload.clear();
    AppSettings::instance()->setValue(
        QStringLiteral("speedTest"),
        QVariantMap{{QStringLiteral("downloadKbps"), m_download},
                    {QStringLiteral("uploadKbps"), m_upload},
                    {QStringLiteral("latencyMs"), m_latency},
                    {QStringLiteral("jitterMs"), m_jitter},
                    {QStringLiteral("at"), QDateTime::currentDateTime().toString(Qt::ISODate)}});
    if (m_print)
        std::fprintf(stderr, "[speedtest] latency %.1f ms, jitter %.1f ms, download %.0f kbps, upload %.0f kbps\n",
                     m_latency, m_jitter, m_download, m_upload);
    emit changed();
}
