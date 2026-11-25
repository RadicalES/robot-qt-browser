#ifndef TRUST_H
#define TRUST_H

#include <QList>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QSslError>
#include <QString>

// Built-in trust for this terminal's own server (#22, #23).
//
// The RadSys root is compiled in as :/trust/radsys-root-ca.pem, a bundle of
// every root currently trusted: normally one, two while a root is rotated. It
// is part of the binary on purpose. The root changes only with a release of
// this package, it cannot go missing or be swapped on the device, and the
// browser never reads another package's copy, so it stays standalone.
//
// It is the only trust used for the server. Not the system store: putting the
// root in /etc/ssl/certs would make every program on the device trust it for
// every host, and loading the system store here would make the server
// connection trust every public CA. Third-party certificates in
// /etc/robot/trust/ are never used for it either.
namespace Trust {

// The roots in the bundle, checked against :/trust/radsys-root-ca.sha256.
//
// Empty when the two disagree in any way, or the bundle cannot be read: a
// terminal with no trustworthy root talks to nobody over TLS, rather than to
// anybody. Read once and kept.
QList<QSslCertificate> radsysRoots();

// For a request to this terminal's server: the RadSys roots as the only CAs,
// the peer verified including its host name or IP, TLS 1.2 or later.
//
// Setting the CA list also switches off Qt's on-demand loading of the system
// roots, so nothing else gets in through the back door.
QSslConfiguration serverConfiguration();

// Whether the clock could possibly be right: not earlier than the moment the
// oldest root in the bundle became valid. A terminal that has lost its time
// (no RTC battery, no NTP yet on a closed network) reads 1970, and every
// certificate then looks "not yet valid" - which is a clock problem, and must
// not be reported as a certificate problem.
bool clockIsSet();

// Why a TLS handshake failed, as an operator's supervisor needs to hear it.
enum class Failure {
    None,
    ClockNotSet,   // the clock is wrong, see clockIsSet()
    Untrusted,     // not issued under the RadSys root, or self-signed
    Expired,       // expired or not yet valid, with a clock that is set
    WrongHost,     // valid, but not for the address the terminal connected to
    Other,         // revoked, malformed, ... - see the log
};

Failure classify(const QList<QSslError>& errors);

// For the log: the failure and Qt's own wording of every error.
QString describe(const QList<QSslError>& errors);

}  // namespace Trust

#endif
