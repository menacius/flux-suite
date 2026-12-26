#pragma once

/* The teleprompter's remote control on the network, in O-Prompter's
 * protocol (apps/flux-teleprompter-remote is its Android remote): one JSON object a line over TCP 4457, each
 * with the token; UDP 4458 answers who is there. Off unless turned on. */

#include <QObject>
#include <QTcpServer>
#include <QUdpSocket>

class Teleprompter;
class QTcpSocket;

class TeleprompterRemote : public QObject {
    Q_OBJECT
public:
    static constexpr quint16 kPort = 4457;
    static constexpr quint16 kDiscoveryPort = 4458;

    TeleprompterRemote(Teleprompter *prompter, QObject *parent);

    void start();
    void stop();
    /* Where it listens, "Off", or why it does not. */
    QString status() const;

signals:
    void statusChanged();

private:
    void accept();
    void read(QTcpSocket *socket);
    void discover();
    QByteArray reply(const QString &error = QString()) const;

    Teleprompter *m_prompter;
    QTcpServer m_server;
    QUdpSocket m_discovery;
    bool m_failed = false;
};
