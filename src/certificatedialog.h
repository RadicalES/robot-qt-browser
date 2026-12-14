#ifndef CERTIFICATEDIALOG_H
#define CERTIFICATEDIALOG_H

#include <QDialog>
#include <QList>
#include <QSslCertificate>
#include <QUrl>

#include "securityindicator.h"

class QLabel;
class QSslSocket;

// What the padlock means, when somebody taps it (#22). Short, like Chrome's:
//
//   Open    "Not secure" and which server is plain HTTP.
//   Secure  The server, and its certificate: for, issued by, expires, and
//           what on this terminal trusts it.
//   Broken  Why it was rejected in one line, Chromium's NET::ERR_CERT_ name,
//           and the rejected certificate.
//
// Built for one tap and thrown away: what it shows is a snapshot.
class CertificateDialog : public QDialog {
    Q_OBJECT
public:
    explicit CertificateDialog(const SecurityIndicator* indicator, QWidget* parent = nullptr);
    ~CertificateDialog() override;

    // Why a certificate was rejected, in one sentence of rich text - shared
    // with CertificateErrorPage so the page and the popup say the same thing.
    static QString reason(const SecurityIndicator::Rejection& rejection);
    // Chromium's NET::ERR_CERT_ name for the error type.
    static QString netError(int type);

private:
    void fetchChain(const QUrl& url);
    void showChain(const QList<QSslCertificate>& chain, const QString& trustedBy);

    QLabel* m_details = nullptr;
    QSslSocket* m_socket = nullptr;
    QUrl m_url;
};

#endif
