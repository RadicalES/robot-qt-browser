#include "workersession.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSslError>
#include <QStringList>
#include <QTimer>
#include <QUrl>

#include "trust.h"

namespace {

// Long enough for a server having a slow moment, short enough that an operator
// holding a card to a reader is not left watching "Signing on…" indefinitely.
// A worker who cannot get an answer needs to be told that quickly, because
// their next move is to call somebody.
constexpr int kTimeoutMs = 8000;

// Shorter, because this one is between a person pressing the power button and
// the terminal going off. A sign-off worth waiting for, but not for long.
constexpr int kShutdownTimeoutMs = 3000;

// Reads the wording the server sent back. A responseStation carries up to four
// LCD lines, meant for a terminal with a four-line display; here they are one
// message, which is the same information for a screen that has room for it.
QString lcdText(const QJsonObject& response)
{
    QStringList lines;
    for (const char* key : {"LCD1", "LCD2", "LCD3", "LCD4"}) {
        const QString line = response.value(QLatin1String(key)).toString().trimmed();
        if (!line.isEmpty())
            lines << line;
    }
    return lines.join(' ');
}

bool isHttps(const QString& url)
{
    return QUrl(url).scheme() == QLatin1String("https");
}

QString tr(const char* text)
{
    return QCoreApplication::translate("WorkerSession", text);
}

// What a worker is told when the terminal cannot talk to its server securely.
// Short, and always ending in who to go to: the worker cannot fix any of
// these, and the real reason is in the log for whoever they fetch.
QString notSecureMessage()
{
    return tr("This terminal is not set up securely. Please contact your supervisor.");
}

QString tlsMessage(Trust::Failure failure)
{
    switch (failure) {
    case Trust::Failure::ClockNotSet:
        return tr("The terminal's clock is wrong. Please contact your supervisor.");
    case Trust::Failure::Untrusted:
        return tr("The server's certificate is not trusted. Please contact your supervisor.");
    case Trust::Failure::Expired:
        return tr("The server's certificate has expired. Please contact your supervisor.");
    case Trust::Failure::WrongHost:
        return tr("The server's certificate is for a different address. "
                  "Please contact your supervisor.");
    case Trust::Failure::None:
    case Trust::Failure::Other:
        break;
    }
    return tr("A secure connection to the server failed. Please contact your supervisor.");
}

}  // namespace

WorkerSession::WorkerSession(QObject* parent)
    : QObject(parent)
{
    connect(&m_network, &QNetworkAccessManager::finished,
            this, &WorkerSession::onLogonReply);
    connect(&m_network, &QNetworkAccessManager::sslErrors,
            this, &WorkerSession::onSslErrors);
}

QNetworkRequest WorkerSession::serverRequest(const QString& url, int timeoutMs) const
{
    QNetworkRequest request{QUrl(url)};
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setTransferTimeout(timeoutMs);
    request.setSslConfiguration(Trust::serverConfiguration());
    // Qt 6's default redirect policy already refuses https -> http. Stated, so
    // nobody relaxes it thinking it is unset: a redirect is not a way back to
    // plain HTTP.
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    return request;
}

void WorkerSession::onSslErrors(QNetworkReply* reply, const QList<QSslError>& errors)
{
    reply->setProperty("tlsFailure", static_cast<int>(Trust::classify(errors)));
    reply->setProperty("tlsDetail", Trust::describe(errors));
}

QJsonObject WorkerSession::setup() const
{
    QFile file("/run/robot/setup.json");
    if (!file.open(QIODevice::ReadOnly))
        return QJsonObject();

    return QJsonDocument::fromJson(file.readAll()).object();
}

bool WorkerSession::isConfigured() const
{
    const QJsonObject config = setup();
    return !config.value("serverURL").toString().isEmpty()
            && !config.value("MAC").toString().isEmpty();
}

bool WorkerSession::isSecure() const
{
    return isHttps(setup().value("serverURL").toString());
}

void WorkerSession::signOn(const QString& key)
{
    if (key.isEmpty())
        return;

    const QJsonObject config = setup();
    const QString url = config.value("serverURL").toString();
    if (url.isEmpty()) {
        // Not onboarded: there is nobody to ask. Saying so is the whole
        // message — an operator staring at a terminal that will not take their
        // card needs to know it is the terminal's fault, not their card's.
        emit unreachable(tr("This terminal is not registered with a server"));
        return;
    }

    // HTTPS or nothing. Not "try HTTPS, then fall back": a terminal that
    // would sign on over plain HTTP when TLS fails can be made to, by anyone
    // who can break TLS.
    if (!isHttps(url)) {
        qWarning() << "sign-on refused locally: serverURL is not https:" << url;
        emit unreachable(notSecureMessage());
        return;
    }
    if (Trust::radsysRoots().isEmpty()) {
        qCritical() << "sign-on refused locally: no built-in root to verify the server with";
        emit unreachable(notSecureMessage());
        return;
    }
    // Asked before connecting, so a lost clock is reported as one rather than
    // as a certificate that is "not yet valid".
    if (!Trust::clockIsSet()) {
        qWarning() << "sign-on refused locally: clock not set -"
                   << QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
        emit unreachable(tlsMessage(Trust::Failure::ClockNotSet));
        return;
    }

    m_pendingKey = key;

    QJsonObject logon;
    logon["MAC"] = config.value("MAC").toString();
    logon["id"] = key;
    logon["session"] = config.value("session").toString();

    QJsonObject payload;
    payload["publishLogon"] = logon;

    post(payload, true);
}

void WorkerSession::signOff()
{
    if (m_currentKey.isEmpty())
        return;

    const QJsonObject config = setup();
    const QString key = m_currentKey;
    m_currentKey.clear();

    const QString url = config.value("serverURL").toString();
    if (!url.isEmpty() && !isHttps(url)) {
        // The terminal locks regardless: a sign-off that cannot be sent must
        // not keep anybody signed on here.
        qWarning() << "sign-off not sent: serverURL is not https:" << url;
    } else if (!url.isEmpty()) {
        QJsonObject logoff;
        logoff["MAC"] = config.value("MAC").toString();
        logoff["session"] = config.value("session").toString();

        QJsonObject payload;
        payload["publishLogoff"] = logoff;

        post(payload, false);
    }

    qInfo() << "signed off:" << key;
    emit signedOff();
}

void WorkerSession::signOffBlocking()
{
    if (m_currentKey.isEmpty())
        return;

    const QJsonObject config = setup();
    const QString key = m_currentKey;
    m_currentKey.clear();

    const QString url = config.value("serverURL").toString();
    if (url.isEmpty()) {
        emit signedOff();
        return;
    }
    if (!isHttps(url)) {
        qWarning() << "sign-off at shutdown not sent: serverURL is not https:" << url;
        emit signedOff();
        return;
    }

    QJsonObject logoff;
    logoff["MAC"] = config.value("MAC").toString();
    logoff["session"] = config.value("session").toString();

    QJsonObject payload;
    payload["publishLogoff"] = logoff;

    const QNetworkRequest request = serverRequest(url, kShutdownTimeoutMs);

    QNetworkReply* reply =
            m_network.post(request, QJsonDocument(payload).toJson(QJsonDocument::Compact));
    reply->setProperty("expectReply", false);

    // A local event loop, because the application's is about to stop. Bounded
    // by the transfer timeout above, so a dead server delays a shutdown by
    // seconds rather than hanging it.
    QEventLoop wait;
    connect(reply, &QNetworkReply::finished, &wait, &QEventLoop::quit);
    QTimer::singleShot(kShutdownTimeoutMs, &wait, &QEventLoop::quit);
    wait.exec();

    qInfo() << "signed off at shutdown:" << key
            << (reply->error() == QNetworkReply::NoError ? "(sent)" : "(not sent)");
    emit signedOff();
}

void WorkerSession::post(const QJsonObject& payload, bool expectReply)
{
    const QJsonObject config = setup();
    const QNetworkRequest request =
            serverRequest(config.value("serverURL").toString(), kTimeoutMs);

    // The reply is matched by this property rather than by keeping a pointer:
    // a sign-off is fire-and-forget and may well outlive the lock that caused
    // it, and its reply must not be read as a sign-on's answer.
    QNetworkReply* reply =
            m_network.post(request, QJsonDocument(payload).toJson(QJsonDocument::Compact));
    reply->setProperty("expectReply", expectReply);
}

void WorkerSession::onLogonReply(QNetworkReply* reply)
{
    reply->deleteLater();

    if (!reply->property("expectReply").toBool())
        return;   // a sign-off; nothing to decide

    const QString key = m_pendingKey;
    m_pendingKey.clear();

    if (reply->error() != QNetworkReply::NoError) {
        // Could not ask, which is not the same as being refused.
        //
        // A terminal that cannot reach its server does not let anybody on. It
        // was considered whether to sign a worker on anyway and queue the
        // event for later, so a switch reboot does not stop the line - and
        // rejected: a terminal that cannot check is a terminal that cannot
        // know, and letting a revoked worker through is a worse outcome than
        // making somebody wait for the network. Offline means offline.
        //
        // But a reply can fail two different ways, and Qt reports both here:
        // nothing answered, or the server answered with an HTTP error. Those
        // send an operator to two different people, so they must not read the
        // same. A terminal with a working connection that said "Terminal
        // offline" sent somebody to check switches and cables for an
        // afternoon while the server was throwing a 500 on every sign-on.
        // A TLS failure is a third thing again: something answered, and it
        // could not prove it was this terminal's server. Never retried, over
        // HTTPS or anything else.
        const QVariant tlsFailure = reply->property("tlsFailure");
        if (tlsFailure.isValid()
                || reply->error() == QNetworkReply::SslHandshakeFailedError) {
            const auto failure = tlsFailure.isValid()
                    ? static_cast<Trust::Failure>(tlsFailure.toInt())
                    : Trust::Failure::Other;
            qWarning() << "sign-on: TLS to" << reply->url().toString(QUrl::RemoveQuery)
                       << "failed -"
                       << (tlsFailure.isValid() ? reply->property("tlsDetail").toString()
                                                : reply->errorString());
            emit unreachable(tlsMessage(failure));
            return;
        }

        const QVariant httpStatus =
                reply->attribute(QNetworkRequest::HttpStatusCodeAttribute);
        const QByteArray body = reply->readAll();

        if (httpStatus.isValid()) {
            // The server is there and answering; this terminal's network is
            // not the thing to go and look at.
            const int code = httpStatus.toInt();
            qWarning() << "sign-on: the server returned HTTP" << code
                       << reply->errorString() << body.left(200);
            emit unreachable(tr("The server could not sign you on (error %1). "
                                "The terminal is connected — report this.")
                                     .arg(code));
            return;
        }

        qWarning() << "sign-on could not reach the server:" << reply->errorString();
        emit unreachable(tr("Terminal offline — cannot sign on"));
        return;
    }

    const QJsonObject body =
            QJsonDocument::fromJson(reply->readAll()).object();
    const QJsonObject station = body.value("responseStation").toObject();
    const QString status = station.value("status").toString().trimmed().toUpper();
    const QString message = lcdText(station);

    if (status == "OK") {
        m_currentKey = key;
        qInfo() << "signed on:" << key;
        emit signedOn(key);
        return;
    }

    // DENIED, FAIL, LOGOFF — and anything the server invents later. All of
    // them mean the worker does not get in, and all of them come with the
    // server's own explanation, which is the one to show.
    if (status.isEmpty()) {
        qWarning() << "sign-on: no responseStation in the reply";
        emit unreachable(tr("The server did not answer properly"));
        return;
    }

    qInfo() << "sign-on refused:" << status << message;
    emit refused(message.isEmpty() ? tr("Not allowed at this terminal") : message);
}
