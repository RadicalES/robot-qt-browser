#include "trust.h"

#include <QByteArray>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDebug>
#include <QFile>
#include <QSet>
#include <QSsl>
#include <QStringList>

namespace {

const char* const kBundle = ":/trust/radsys-root-ca.pem";
const char* const kFingerprints = ":/trust/radsys-root-ca.sha256";

// "B9:0D:A7:…" or "b90da7…", either way: lower-case hex, no separators.
QByteArray normalised(QByteArray fingerprint)
{
    return fingerprint.replace(':', QByteArray()).trimmed().toLower();
}

QSet<QByteArray> pinnedFingerprints()
{
    QSet<QByteArray> pinned;
    QFile file(kFingerprints);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return pinned;

    while (!file.atEnd()) {
        const QByteArray line = file.readLine().trimmed();
        if (line.isEmpty() || line.startsWith('#'))
            continue;
        // The fingerprint is the first field; the rest is the subject, for
        // whoever reads the file.
        pinned.insert(normalised(line.split(' ').first()));
    }
    return pinned;
}

QList<QSslCertificate> loadRoots()
{
    const QList<QSslCertificate> bundle =
            QSslCertificate::fromPath(kBundle, QSsl::Pem);
    const QSet<QByteArray> pinned = pinnedFingerprints();

    if (bundle.isEmpty() || pinned.isEmpty()) {
        qCritical() << "trust: the built-in RadSys root could not be read -"
                    << "no TLS connection to the server is possible";
        return {};
    }

    // Both directions: every certificate must be pinned, and every pin must
    // have its certificate. A bundle that lost a root is as wrong as one that
    // gained one.
    QSet<QByteArray> found;
    for (const QSslCertificate& cert : bundle) {
        const QByteArray fingerprint = cert.digest(QCryptographicHash::Sha256).toHex();
        if (!pinned.contains(fingerprint)) {
            qCritical() << "trust: built-in root" << cert.subjectDisplayName()
                        << "is not in the fingerprint list - refusing the whole bundle";
            return {};
        }
        found.insert(fingerprint);
    }
    if (found != pinned) {
        qCritical() << "trust: the fingerprint list names a root the bundle does not"
                    << "carry - refusing the whole bundle";
        return {};
    }

    for (const QSslCertificate& cert : bundle) {
        qInfo() << "trust: built-in root" << cert.subjectDisplayName()
                << "valid until" << cert.expiryDate().toString(Qt::ISODate);
    }
    return bundle;
}

}  // namespace

namespace Trust {

QList<QSslCertificate> radsysRoots()
{
    static const QList<QSslCertificate> roots = loadRoots();
    return roots;
}

QSslConfiguration serverConfiguration()
{
    QSslConfiguration config = QSslConfiguration::defaultConfiguration();
    config.setCaCertificates(radsysRoots());
    config.setPeerVerifyMode(QSslSocket::VerifyPeer);
    config.setProtocol(QSsl::TlsV1_2OrLater);
    return config;
}

bool clockIsSet()
{
    const QList<QSslCertificate> roots = radsysRoots();
    if (roots.isEmpty())
        return true;   // nothing to judge by; the missing root is the error

    QDateTime earliest = roots.first().effectiveDate();
    for (const QSslCertificate& cert : roots)
        earliest = qMin(earliest, cert.effectiveDate());

    return QDateTime::currentDateTimeUtc() >= earliest;
}

Failure classify(const QList<QSslError>& errors)
{
    if (errors.isEmpty())
        return Failure::None;

    // The clock first: with a clock at 1970, every certificate is "not yet
    // valid" and every other error is a consequence, not the cause.
    if (!clockIsSet())
        return Failure::ClockNotSet;

    bool untrusted = false, expired = false, wrongHost = false;
    for (const QSslError& error : errors) {
        switch (error.error()) {
        case QSslError::UnableToGetIssuerCertificate:
        case QSslError::UnableToGetLocalIssuerCertificate:
        case QSslError::UnableToVerifyFirstCertificate:
        case QSslError::SelfSignedCertificate:
        case QSslError::SelfSignedCertificateInChain:
        case QSslError::CertificateUntrusted:
        case QSslError::CertificateRejected:
        case QSslError::InvalidCaCertificate:
        case QSslError::NoPeerCertificate:
            untrusted = true;
            break;
        case QSslError::CertificateExpired:
        case QSslError::CertificateNotYetValid:
            expired = true;
            break;
        case QSslError::HostNameMismatch:
            wrongHost = true;
            break;
        default:
            break;
        }
    }

    // Untrusted outranks the others: an expiry date or a host name on a
    // certificate nobody vouches for says nothing.
    if (untrusted)
        return Failure::Untrusted;
    if (expired)
        return Failure::Expired;
    if (wrongHost)
        return Failure::WrongHost;
    return Failure::Other;
}

QString describe(const QList<QSslError>& errors)
{
    QString kind;
    switch (classify(errors)) {
    case Failure::None:        kind = "no error"; break;
    case Failure::ClockNotSet: kind = "clock not set"; break;
    case Failure::Untrusted:   kind = "untrusted certificate"; break;
    case Failure::Expired:     kind = "certificate expired or not yet valid"; break;
    case Failure::WrongHost:   kind = "certificate is for a different host"; break;
    case Failure::Other:       kind = "TLS error"; break;
    }

    QStringList detail;
    for (const QSslError& error : errors)
        detail << error.errorString();

    return detail.isEmpty() ? kind : kind + ": " + detail.join("; ");
}

}  // namespace Trust
