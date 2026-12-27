#include "teleprompter-remote.h"

#include "ui/teleprompter-controller.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkInterface>
#include <QTcpSocket>

TeleprompterRemote::TeleprompterRemote(Teleprompter *prompter, QObject *parent)
    : QObject(parent), m_prompter(prompter)
{
    connect(&m_server, &QTcpServer::newConnection, this, &TeleprompterRemote::accept);
    connect(&m_discovery, &QUdpSocket::readyRead, this, &TeleprompterRemote::discover);
}

void TeleprompterRemote::start()
{
    if (m_server.isListening())
        return;
    m_failed = !m_server.listen(QHostAddress::AnyIPv4, kPort);
    if (!m_failed)
        m_discovery.bind(QHostAddress::AnyIPv4, kDiscoveryPort,
                         QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint);
    emit statusChanged();
}

void TeleprompterRemote::stop()
{
    const bool listening = m_server.isListening();
    m_server.close();
    m_discovery.close();
    for (QTcpSocket *socket : m_server.findChildren<QTcpSocket *>())
        socket->abort();
    m_failed = false;
    if (listening)
        emit statusChanged();
}

QString TeleprompterRemote::status() const
{
    if (m_failed)
        return tr("Port %1 is in use (O-Prompter in OBS?)").arg(kPort);
    if (!m_server.isListening())
        return tr("Off");
    QStringList addresses;
    for (const QHostAddress &address : QNetworkInterface::allAddresses())
        if (address.protocol() == QAbstractSocket::IPv4Protocol && !address.isLoopback() && !address.isLinkLocal())
            addresses.append(address.toString());
    return tr("Listening on %1, port %2").arg(addresses.join(QStringLiteral(", "))).arg(kPort);
}

void TeleprompterRemote::accept()
{
    while (QTcpSocket *socket = m_server.nextPendingConnection()) {
        socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
        socket->setSocketOption(QAbstractSocket::KeepAliveOption, 1);
        /* O-Prompter's remote reads one line before it sends anything, so
         * say hello. Nothing of the teleprompter is told before the token. */
        socket->write(QByteArrayLiteral("{\"hello\":\"flux-broadcaster\",\"ok\":true}\n"));
        connect(socket, &QTcpSocket::readyRead, this, [this, socket] { read(socket); });
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
    }
}

void TeleprompterRemote::read(QTcpSocket *socket)
{
    while (socket->canReadLine()) {
        const QByteArray line = socket->readLine(65536).trimmed();
        const QJsonDocument document = QJsonDocument::fromJson(line);
        if (!document.isObject()) {
            socket->write(reply(QStringLiteral("bad-json")));
            continue;
        }
        const QJsonObject message = document.object();
        if (message.value(QStringLiteral("token")).toString() != m_prompter->token()) {
            socket->write(reply(QStringLiteral("unauthorized")));
            /* One guess a connection. */
            socket->disconnectFromHost();
            return;
        }
        const QString command = message.value(QStringLiteral("command")).toString();
        const QJsonValue value = message.value(QStringLiteral("value"));
        if (command == QLatin1String("playPause"))
            m_prompter->playPause();
        else if (command == QLatin1String("play"))
            m_prompter->play();
        else if (command == QLatin1String("pause"))
            m_prompter->pause();
        else if (command == QLatin1String("stop"))
            m_prompter->stop();
        else if (command == QLatin1String("restart"))
            m_prompter->restart();
        else if (command == QLatin1String("top"))
            m_prompter->top();
        else if (command == QLatin1String("speedDelta"))
            m_prompter->changeSpeed(value.toDouble());
        else if (command == QLatin1String("fontSizeDelta"))
            m_prompter->changeFontSize(value.toInt());
        else if (command == QLatin1String("jog"))
            m_prompter->setJog(value.toDouble());
        else if (command == QLatin1String("nextMarker"))
            m_prompter->nextMarker();
        else if (command == QLatin1String("previousMarker"))
            m_prompter->previousMarker();
        else if (command == QLatin1String("loadUrl"))
            m_prompter->loadUrl(message.value(QStringLiteral("url")).toString(value.toString()));
        else if (command != QLatin1String("status")) {
            socket->write(reply(QStringLiteral("unknown-command")));
            continue;
        }
        socket->write(reply());
    }
    /* A line without an end is not a command. */
    if (socket->bytesAvailable() > 65536)
        socket->abort();
}

QByteArray TeleprompterRemote::reply(const QString &error) const
{
    QJsonObject object{{QStringLiteral("ok"), error.isEmpty()}};
    if (!error.isEmpty()) {
        object.insert(QStringLiteral("error"), error);
    } else {
        object.insert(QStringLiteral("title"), m_prompter->title());
        object.insert(QStringLiteral("playing"), m_prompter->playing());
        object.insert(QStringLiteral("speed"), m_prompter->speed());
        object.insert(QStringLiteral("fontSize"), m_prompter->values().value(QStringLiteral("fontSize")).toInt());
        object.insert(QStringLiteral("progress"), m_prompter->progress());
        object.insert(QStringLiteral("positionPx"), m_prompter->position());
        object.insert(QStringLiteral("port"), int(kPort));
        object.insert(QStringLiteral("listening"), m_server.isListening());
    }
    return QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n';
}

void TeleprompterRemote::discover()
{
    while (m_discovery.hasPendingDatagrams()) {
        QByteArray datagram(int(std::min<qint64>(m_discovery.pendingDatagramSize(), 4096)), Qt::Uninitialized);
        QHostAddress sender;
        quint16 port = 0;
        m_discovery.readDatagram(datagram.data(), datagram.size(), &sender, &port);
        const QString type =
            QJsonDocument::fromJson(datagram.trimmed()).object().value(QStringLiteral("type")).toString();
        if (type != QLatin1String("o-prompter-discover") && type != QLatin1String("obs-telep-discover"))
            continue;
        const QJsonObject answer{{QStringLiteral("type"), QStringLiteral("o-prompter")},
                                 {QStringLiteral("name"), QStringLiteral("Flux Broadcaster Teleprompter")},
                                 {QStringLiteral("title"), m_prompter->title()},
                                 {QStringLiteral("port"), int(kPort)},
                                 {QStringLiteral("discoveryPort"), int(kDiscoveryPort)},
                                 {QStringLiteral("version"), 1}};
        m_discovery.writeDatagram(QJsonDocument(answer).toJson(QJsonDocument::Compact), sender, port);
    }
}
