#include "websocket-server.h"

#include <QCryptographicHash>
#include <QTcpServer>
#include <QTcpSocket>

namespace {

constexpr int kOpContinuation = 0x0;
constexpr int kOpText = 0x1;
constexpr int kOpBinary = 0x2;
constexpr int kOpClose = 0x8;
constexpr int kOpPing = 0x9;
constexpr int kOpPong = 0xA;
constexpr qsizetype kMaxHandshake = 16 * 1024;

QByteArray accept_key(const QByteArray &key)
{
    return QCryptographicHash::hash(key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11", QCryptographicHash::Sha1)
        .toBase64();
}

} // namespace

WebSocketServer::WebSocketServer(QObject *parent) : QObject(parent) {}

WebSocketServer::~WebSocketServer()
{
    close();
}

bool WebSocketServer::listen(const QHostAddress &address, quint16 port, QString *error)
{
    close();
    m_server = new QTcpServer(this);
    connect(m_server, &QTcpServer::newConnection, this, &WebSocketServer::onNewConnection);
    if (!m_server->listen(address, port)) {
        if (error)
            *error = m_server->errorString();
        delete m_server;
        m_server = nullptr;
        return false;
    }
    return true;
}

void WebSocketServer::close()
{
    /* Each client gets a close frame (1001, going away); its socket leaves
     * the server's ownership so the frame can still go out. */
    const QList<quint64> ids = m_clients.keys();
    for (quint64 id : ids) {
        Client client = m_clients.take(id);
        client.socket->disconnect(this);
        client.socket->setParent(nullptr);
        if (client.upgraded && !client.closing) {
            QByteArray payload;
            payload.append(char(1001 >> 8));
            payload.append(char(1001 & 0xFF));
            payload.append("Server stopping");
            writeFrame(client, kOpClose, payload);
        }
        client.socket->flush();
        client.socket->disconnectFromHost();
        client.socket->deleteLater();
        if (client.upgraded)
            emit clientDisconnected(id);
    }
    if (m_server) {
        m_server->close();
        delete m_server;
        m_server = nullptr;
    }
}

bool WebSocketServer::listening() const
{
    return m_server && m_server->isListening();
}

quint16 WebSocketServer::port() const
{
    return m_server ? m_server->serverPort() : 0;
}

QString WebSocketServer::peerAddress(quint64 client) const
{
    const auto found = m_clients.constFind(client);
    if (found == m_clients.constEnd() || !found->socket)
        return {};
    return found->socket->peerAddress().toString() + QLatin1Char(':') + QString::number(found->socket->peerPort());
}

void WebSocketServer::onNewConnection()
{
    while (QTcpSocket *socket = m_server->nextPendingConnection()) {
        const quint64 id = m_nextClient++;
        Client client;
        client.socket = socket;
        m_clients.insert(id, client);
        connect(socket, &QTcpSocket::readyRead, this, [this, id] { onReadyRead(id); });
        connect(socket, &QTcpSocket::disconnected, this, [this, id] {
            const auto found = m_clients.find(id);
            if (found == m_clients.end())
                return;
            const bool wasOpen = found->upgraded;
            found->socket->deleteLater();
            m_clients.erase(found);
            if (wasOpen)
                emit clientDisconnected(id);
        });
    }
}

void WebSocketServer::onReadyRead(quint64 id)
{
    auto found = m_clients.find(id);
    if (found == m_clients.end())
        return;
    found->buffer += found->socket->readAll();
    if (!found->upgraded) {
        if (!handshake(id, *found))
            return;
        found = m_clients.find(id); /* the signal's slots may have changed the table */
        if (found == m_clients.end())
            return;
    }
    readFrames(id, *found);
}

bool WebSocketServer::handshake(quint64 id, Client &client)
{
    const qsizetype end = client.buffer.indexOf("\r\n\r\n");
    if (end < 0) {
        if (client.buffer.size() > kMaxHandshake)
            client.socket->abort();
        return false;
    }
    const QList<QByteArray> lines = client.buffer.left(end).split('\n');
    client.buffer.remove(0, end + 4);

    QHash<QByteArray, QByteArray> headers;
    for (qsizetype i = 1; i < lines.size(); ++i) {
        const QByteArray line = lines[i].trimmed();
        const qsizetype colon = line.indexOf(':');
        if (colon > 0)
            headers.insert(line.left(colon).trimmed().toLower(), line.mid(colon + 1).trimmed());
    }
    const QByteArray key = headers.value("sec-websocket-key");
    const bool ok = !lines.isEmpty() && lines.first().startsWith("GET ") &&
                    headers.value("upgrade").toLower() == "websocket" &&
                    headers.value("connection").toLower().contains("upgrade") && !key.isEmpty() &&
                    headers.value("sec-websocket-version").trimmed() == "13";
    if (!ok) {
        client.socket->write("HTTP/1.1 400 Bad Request\r\nContent-Type: text/plain\r\nConnection: close\r\n\r\n"
                             "Flux Broadcaster: this port takes WebSocket connections.\r\n");
        client.socket->disconnectFromHost();
        return false;
    }

    QByteArray reply = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                       "Sec-WebSocket-Accept: " +
                       accept_key(key) + "\r\n";
    if (!m_subprotocol.isEmpty()) {
        for (const QByteArray &offered : headers.value("sec-websocket-protocol").split(','))
            if (offered.trimmed() == m_subprotocol) {
                reply += "Sec-WebSocket-Protocol: " + m_subprotocol + "\r\n";
                break;
            }
    }
    reply += "\r\n";
    client.socket->write(reply);
    client.upgraded = true;
    emit clientConnected(id);
    return true;
}

bool WebSocketServer::readFrames(quint64 id, Client &client)
{
    for (;;) {
        const QByteArray &b = client.buffer;
        if (b.size() < 2)
            return true;
        const auto byte = [&b](qsizetype i) { return quint8(b[i]); };
        const bool fin = byte(0) & 0x80;
        const int rsv = byte(0) & 0x70;
        const int opcode = byte(0) & 0x0F;
        const bool masked = byte(1) & 0x80;
        quint64 length = byte(1) & 0x7F;
        qsizetype header = 2;
        if (length == 126) {
            if (b.size() < 4)
                return true;
            length = (quint64(byte(2)) << 8) | byte(3);
            header = 4;
        } else if (length == 127) {
            if (b.size() < 10)
                return true;
            length = 0;
            for (int i = 0; i < 8; ++i)
                length = (length << 8) | byte(2 + i);
            header = 10;
        }
        if (rsv != 0 || !masked) {
            fail(id, client, 1002, QStringLiteral("Protocol error"));
            return false;
        }
        if (length > quint64(kMaxMessage)) {
            fail(id, client, 1009, QStringLiteral("Message too big"));
            return false;
        }
        header += 4; /* mask key */
        if (quint64(b.size()) < quint64(header) + length)
            return true;

        const char *maskKey = b.constData() + header - 4;
        QByteArray payload = b.mid(header, qsizetype(length));
        for (qsizetype i = 0; i < payload.size(); ++i)
            payload[i] = char(payload[i] ^ maskKey[i % 4]);
        client.buffer.remove(0, header + qsizetype(length));

        if (opcode >= 0x8) {
            if (!fin || length > 125) {
                fail(id, client, 1002, QStringLiteral("Protocol error"));
                return false;
            }
            if (opcode == kOpClose) {
                /* Echo the code, then end. */
                if (!client.closing) {
                    client.closing = true;
                    writeFrame(client, kOpClose, payload.left(2));
                }
                client.socket->disconnectFromHost();
                return false;
            }
            if (opcode == kOpPing)
                writeFrame(client, kOpPong, payload);
            else if (opcode != kOpPong) {
                fail(id, client, 1002, QStringLiteral("Unknown opcode"));
                return false;
            }
            continue;
        }

        if (opcode == kOpContinuation) {
            if (client.messageOpcode < 0) {
                fail(id, client, 1002, QStringLiteral("Continuation without a message"));
                return false;
            }
            client.message += payload;
        } else if (opcode == kOpText || opcode == kOpBinary) {
            if (client.messageOpcode >= 0) {
                fail(id, client, 1002, QStringLiteral("New message inside a fragmented one"));
                return false;
            }
            client.messageOpcode = opcode;
            client.message = payload;
        } else {
            fail(id, client, 1002, QStringLiteral("Unknown opcode"));
            return false;
        }
        if (client.message.size() > kMaxMessage) {
            fail(id, client, 1009, QStringLiteral("Message too big"));
            return false;
        }
        if (fin) {
            const QByteArray message = std::move(client.message);
            client.message.clear();
            client.messageOpcode = -1;
            emit textReceived(id, message);
            /* A slot may have closed this client, or moved it in the table. */
            const auto found = m_clients.find(id);
            if (found == m_clients.end() || found->closing)
                return false;
            return readFrames(id, *found);
        }
    }
}

void WebSocketServer::writeFrame(Client &client, int opcode, const QByteArray &payload)
{
    QByteArray frame;
    frame.reserve(payload.size() + 10);
    frame.append(char(0x80 | opcode));
    const quint64 n = quint64(payload.size());
    if (n < 126) {
        frame.append(char(n));
    } else if (n <= 0xFFFF) {
        frame.append(char(126));
        frame.append(char((n >> 8) & 0xFF));
        frame.append(char(n & 0xFF));
    } else {
        frame.append(char(127));
        for (int i = 7; i >= 0; --i)
            frame.append(char((n >> (8 * i)) & 0xFF));
    }
    frame.append(payload);
    client.socket->write(frame);
}

void WebSocketServer::sendText(quint64 id, const QByteArray &utf8)
{
    const auto found = m_clients.find(id);
    if (found == m_clients.end() || !found->upgraded || found->closing)
        return;
    writeFrame(*found, kOpText, utf8);
}

void WebSocketServer::closeClient(quint64 id, quint16 code, const QString &reason)
{
    const auto found = m_clients.find(id);
    if (found == m_clients.end())
        return;
    fail(id, *found, code, reason);
}

void WebSocketServer::fail(quint64, Client &client, quint16 code, const QString &reason)
{
    if (client.closing)
        return;
    client.closing = true;
    if (client.upgraded) {
        QByteArray payload;
        payload.append(char(code >> 8));
        payload.append(char(code & 0xFF));
        payload.append(reason.toUtf8().left(120));
        writeFrame(client, kOpClose, payload);
    }
    client.socket->disconnectFromHost();
}
