#ifndef TRUSTSYNC_H
#define TRUSTSYNC_H

#include <functional>

#include <QDateTime>
#include <QList>
#include <QObject>
#include <QSslCertificate>
#include <QString>

class QTimer;

// Trust for the web view (#22).
//
// QtWebEngine checks certificates with NSS: the public roots built into
// libnssckbi.so, plus whatever is in the running user's ~/.pki/nssdb. It does
// not read /etc/ssl/certs. So anything the web view should trust beyond the
// public roots - the built-in RadSys root, and the third-party certificates
// the server delivers to /etc/robot/trust/ - has to be put into that user's
// database, and that is what this does, every time the browser starts.
//
// The database is a cache, never the store: the certificates are kept in the
// binary and in /etc/robot/trust/, and copied in at startup. Entries this
// writes are nicknamed "robot-browser/..."; they are added, re-trusted and
// removed to match. Everything else in the database belongs to the user and
// is left alone.
//
// Measured against Chromium 102 (QtWebEngine 6.4): a CA imported with trust
// "C,," is a trust anchor, and so is a self-signed server certificate. A
// server certificate issued by some other CA cannot be trusted on its own -
// neither "C,," nor "P,," makes it valid - so its CA must be delivered.
namespace TrustSync {

// Where the client service keeps third-party trust: manifest.json plus one
// PEM per entry, root-owned. See robot-scada-client-service#9.
QString trustDirectory();

// The manifest's "version", or an empty string when there is no usable
// manifest. Changes whenever any entry changes.
QString manifestVersion();

struct Result {
    bool ok = false;          // the database was read and brought up to date
    QString manifestVersion;  // the version that was applied
    int trusted = 0;          // certificates the web view now trusts beyond the public roots
    int added = 0;
    int removed = 0;
};

// Brings ~/.pki/nssdb in line with the built-in roots and the manifest.
//
// Must run before the first QWebEngineProfile: Chromium opens the database
// once, at startup, and never looks again. Never fails the browser - a
// failure is logged loudly and the web view then trusts the public roots
// only.
Result syncWebView();

// What the last sync left the web view trusting beyond the public roots, for
// explaining a page's certificate to whoever taps the padlock.
struct Anchor {
    QString nickname;        // as it is in ~/.pki/nssdb
    QSslCertificate cert;
};
QList<Anchor> webViewAnchors();

}  // namespace TrustSync

// Notices a new manifest version while the browser runs.
//
// Chromium will not see new trust until it starts again, so the browser
// restarts itself - but only when that costs nobody anything. canRestart is
// asked every poll once a change is pending; restartWanted() is emitted the
// first time it says yes.
class TrustWatcher : public QObject {
    Q_OBJECT
public:
    TrustWatcher(const QString& appliedVersion, QObject* parent = nullptr);

    void setRestartCheck(std::function<bool()> canRestart) { m_canRestart = std::move(canRestart); }

signals:
    void restartWanted(const QString& newVersion);

private:
    void poll();

    QTimer* m_timer;
    QString m_applied;
    QString m_pending;
    bool m_hasPending = false;   // the new version may be "" - no manifest at all
    QDateTime m_lastModified;
    qint64 m_lastSize = -1;
    std::function<bool()> m_canRestart;
};

#endif
