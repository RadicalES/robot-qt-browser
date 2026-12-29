
#include "websockserver.h"
#include "QtWebSockets/qwebsocketserver.h"
#include "QtWebSockets/qwebsocket.h"
#include "QtWebSockets/qwebsocketcorsauthenticator.h"
#include <QHostAddress>
#include <QtCore/QDebug>

QT_USE_NAMESPACE

WebsockServer::WebsockServer(quint16 port, bool debug, bool foreign, QObject *parent) :
    QObject(parent),
    m_pWebSocketServer(new QWebSocketServer(QStringLiteral("RobotBrowser DebugServer"),
                                            QWebSocketServer::NonSecureMode, this))
{
    if (!debug)
        return;

    connect(m_pWebSocketServer, &QWebSocketServer::newConnection,
            this, &WebsockServer::onNewConnection);
    connect(m_pWebSocketServer, &QWebSocketServer::closed, this, &WebsockServer::closed);

    // A browser always names the page's origin; wscat and the like do not.
    // Loopback alone would still let any page this terminal shows read the
    // console of the other one.
    connect(m_pWebSocketServer, &QWebSocketServer::originAuthenticationRequired,
            this, [](QWebSocketCorsAuthenticator *authenticator) {
        authenticator->setAllowed(authenticator->origin().isEmpty());
    });

    // Loopback unless the deployment allows foreign connections: there is no
    // authentication here, and the console carries whatever the pages log (#25).
    const QHostAddress address(foreign ? QHostAddress::Any : QHostAddress::LocalHost);
    if (!m_pWebSocketServer->listen(address, port))
        qWarning("debug server: cannot listen on port %u: %s",
                 unsigned(port), qPrintable(m_pWebSocketServer->errorString()));
    else if (foreign)
        qWarning("debug server: listening on port %u, open to the network", unsigned(port));
    else
        qInfo("debug server: listening on port %u, this machine only", unsigned(port));
}

WebsockServer::~WebsockServer()
{
    m_pWebSocketServer->close();
    qDeleteAll(m_clients.begin(), m_clients.end());
}

void WebsockServer::onNewConnection()
{
    QWebSocket *pSocket = m_pWebSocketServer->nextPendingConnection();

    connect(pSocket, &QWebSocket::textMessageReceived, this, &WebsockServer::processTextMessage);
    connect(pSocket, &QWebSocket::binaryMessageReceived, this, &WebsockServer::processBinaryMessage);
    connect(pSocket, &QWebSocket::disconnected, this, &WebsockServer::socketDisconnected);

    pSocket->sendTextMessage("Connected to RobotBrowser Debugger!");

    m_clients << pSocket;
}

void WebsockServer::processTextMessage(QString message)
{
    QWebSocket *pClient = qobject_cast<QWebSocket *>(sender());
    if (pClient) {
        pClient->sendTextMessage(message);
    }
}

void WebsockServer::processBinaryMessage(QByteArray message)
{
    QWebSocket *pClient = qobject_cast<QWebSocket *>(sender());

    if (pClient) {
        pClient->sendBinaryMessage(message);
    }
}

void WebsockServer::socketDisconnected()
{
    QWebSocket *pClient = qobject_cast<QWebSocket *>(sender());

    if (pClient) {
        m_clients.removeAll(pClient);
        pClient->deleteLater();
    }
}

void WebsockServer::sendWSMessage(QString message)
{
    foreach( QWebSocket *s, m_clients ) {
        // will items always be processed in numerical order by index?
        // do something with "item";
        s->sendTextMessage(message);
    }
}



