#pragma once

/* A small WebSocket server (RFC 6455) over QTcpServer, for the remote API.
 * Qt WebSockets is not part of the Qt we ship, and the API needs little:
 * text messages, ping and close.
 *
 * Clients are numbered; messages arrive whole (fragments joined), at most
 * kMaxMessage bytes. The server offers one subprotocol (the API's JSON
 * encoding) and accepts clients that ask for none. */

#include <QByteArray>
#include <QHash>
#include <QHostAddress>
#include <QObject>
#include <QString>

class QTcpServer;
class QTcpSocket;

class WebSocketServer : public QObject {
    Q_OBJECT

public:
    static constexpr qint64 kMaxMessage = 16 * 1024 * 1024;

    explicit WebSocketServer(QObject *parent = nullptr);
    ~WebSocketServer() override;

    /* The subprotocol named in the handshake when the client offers it. */
    void setSubprotocol(const QByteArray &name) { m_subprotocol = name; }

    bool listen(const QHostAddress &address, quint16 port, QString *error);
    /* Closes every client (1001, going away) and stops listening. */
    void close();
    bool listening() const;
    quint16 port() const;
    int clientCount() const { return int(m_clients.size()); }

    void sendText(quint64 client, const QByteArray &utf8);
    /* A close frame with code and reason; the connection ends after it. */
    void closeClient(quint64 client, quint16 code, const QString &reason);
    QString peerAddress(quint64 client) const;

signals:
    void clientConnected(quint64 client);
    void textReceived(quint64 client, const QByteArray &utf8);
    void clientDisconnected(quint64 client);

private:
    struct Client {
        QTcpSocket *socket = nullptr;
        QByteArray buffer;
        bool upgraded = false;
        bool closing = false;
        QByteArray message; /* fragments so far */
        int messageOpcode = -1;
    };

    void onNewConnection();
    void onReadyRead(quint64 id);
    bool handshake(quint64 id, Client &client);
    /* False when the connection was closed. */
    bool readFrames(quint64 id, Client &client);
    void writeFrame(Client &client, int opcode, const QByteArray &payload);
    void fail(quint64 id, Client &client, quint16 code, const QString &reason);

    QTcpServer *m_server = nullptr;
    QHash<quint64, Client> m_clients;
    quint64 m_nextClient = 1;
    QByteArray m_subprotocol;
};
