#include "trustsync.h"
#include "trust.h"

#include <QCryptographicHash>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QTimer>

namespace {

// Not "robot-browser:", which #22 first proposed: NSS reads a colon in a
// nickname as "token:nickname", so certutil -n "robot-browser:x" looks for a
// token called robot-browser, and every delete and re-trust fails.
const char* const kPrefix = "robot-browser/";
const char* const kDefaultTrustDir = "/etc/robot/trust";

// The only trust the web view is given: a trust anchor for TLS servers.
// Nothing for e-mail or code signing.
const char* const kTrustFlags = "C,,";

const int kCertutilTimeoutMs = 15000;
const qint64 kMaxFileBytes = 1024 * 1024;

QByteArray fingerprintOf(const QSslCertificate& cert)
{
    return cert.digest(QCryptographicHash::Sha256).toHex();
}

QByteArray normalisedFingerprint(QString fingerprint)
{
    return fingerprint.remove(':').trimmed().toLower().toLatin1();
}

// A manifest entry's name and file become an NSS nickname and a path. Both
// are kept to plain names: no separators, nothing that leaves trust/.
bool isPlainName(const QString& name)
{
    static const QRegularExpression plain("^[A-Za-z0-9][A-Za-z0-9._-]{0,127}$");
    return plain.match(name).hasMatch();
}

// trust/ decides what every page on the terminal is trusted to be. A file in
// it that somebody other than root can change is not trust, it is a hole.
bool isRootOwnedAndLocked(const QFileInfo& info)
{
    if (!info.exists())
        return false;
    if (info.ownerId() != 0)
        return false;
    const QFile::Permissions p = info.permissions();
    return !(p & QFile::WriteGroup) && !(p & QFile::WriteOther);
}

struct Wanted {
    QString nickname;
    QSslCertificate cert;
};

struct Manifest {
    bool usable = false;
    QString version;
    QList<Wanted> entries;
};

Manifest readManifest(bool log)
{
    Manifest manifest;
    const QDir dir(TrustSync::trustDirectory());
    const QFileInfo dirInfo(dir.absolutePath());
    const QFileInfo fileInfo(dir.filePath("manifest.json"));

    if (!dirInfo.isDir() || !fileInfo.exists()) {
        if (log)
            qInfo() << "trust: no" << fileInfo.filePath() << "- built-in roots only";
        return manifest;
    }
    if (!isRootOwnedAndLocked(dirInfo) || !isRootOwnedAndLocked(fileInfo)) {
        if (log)
            qCritical() << "trust:" << dir.absolutePath()
                        << "or its manifest is not root-owned and locked -"
                        << "ignoring it, built-in roots only";
        return manifest;
    }

    QFile file(fileInfo.filePath());
    if (fileInfo.size() > kMaxFileBytes || !file.open(QIODevice::ReadOnly)) {
        if (log)
            qWarning() << "trust: cannot read" << fileInfo.filePath() << "- built-in roots only";
        return manifest;
    }
    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &error);
    if (!doc.isObject()) {
        if (log)
            qWarning() << "trust:" << fileInfo.filePath() << "is not valid JSON:"
                       << error.errorString() << "- built-in roots only";
        return manifest;
    }
    const QJsonObject root = doc.object();
    if (root.value("schema").toInt(-1) != 1) {
        if (log)
            qWarning() << "trust:" << fileInfo.filePath() << "has schema"
                       << root.value("schema").toVariant().toString()
                       << "- only schema 1 is understood, built-in roots only";
        return manifest;
    }

    manifest.usable = true;
    manifest.version = root.value("version").toString();
    if (!log)
        return manifest;

    // Judged only on a clock that could be right: at 1970 every certificate
    // is "not yet valid" and nothing would be trusted at all.
    const bool judgeDates = Trust::clockIsSet();
    const QDateTime now = QDateTime::currentDateTimeUtc();
    QSet<QString> names;

    for (const QJsonValue& value : root.value("certificates").toArray()) {
        const QJsonObject entry = value.toObject();
        const QString name = entry.value("name").toString();
        const QString fileName = entry.value("file").toString();
        const QString type = entry.value("type").toString();
        const QByteArray pinned = normalisedFingerprint(entry.value("fingerprint_sha256").toString());

        if (!isPlainName(name) || !isPlainName(fileName) || names.contains(name)) {
            qWarning() << "trust: manifest entry" << name << "/" << fileName
                       << "has an unusable or duplicate name - skipped";
            continue;
        }
        if (pinned.size() != 64) {
            qWarning() << "trust:" << name << "has no SHA-256 fingerprint - skipped";
            continue;
        }

        const QFileInfo pemInfo(dir.filePath(fileName));
        if (!isRootOwnedAndLocked(pemInfo) || pemInfo.size() > kMaxFileBytes) {
            qWarning() << "trust:" << name << ":" << pemInfo.filePath()
                       << "is missing, too large, or not root-owned and locked - skipped";
            continue;
        }
        QFile pem(pemInfo.filePath());
        if (!pem.open(QIODevice::ReadOnly)) {
            qWarning() << "trust:" << name << ": cannot read" << pemInfo.filePath() << "- skipped";
            continue;
        }

        // The entry is the one certificate its fingerprint names. A file
        // that carries a chain as well contributes nothing else.
        QSslCertificate match;
        for (const QSslCertificate& cert : QSslCertificate::fromData(pem.readAll(), QSsl::Pem)) {
            if (fingerprintOf(cert) == pinned) {
                match = cert;
                break;
            }
        }
        if (match.isNull()) {
            qWarning() << "trust:" << name << ": no certificate in" << fileName
                       << "matches its fingerprint - skipped";
            continue;
        }

        const QDateTime notAfter =
                QDateTime::fromString(entry.value("not_after").toString(), Qt::ISODate);
        if (judgeDates && (match.expiryDate() < now || (notAfter.isValid() && notAfter < now))) {
            qWarning() << "trust:" << name << "has expired - skipped";
            continue;
        }

        // Measured, not assumed: Chromium 102 accepts a server certificate
        // as an anchor only when it is self-signed. One issued by a CA it
        // does not know stays untrusted however it is imported, so the
        // honest thing is to say so rather than add it and have it fail.
        if (type.compare("SERVER", Qt::CaseInsensitive) == 0 && !match.isSelfSigned()) {
            qWarning() << "trust:" << name << "is a server certificate issued by"
                       << match.issuerDisplayName()
                       << "- the web view can only trust it through that CA,"
                       << "which has to be delivered as a ROOTCA entry - skipped";
            continue;
        }

        names.insert(name);
        manifest.entries.append({QString(kPrefix) + name, match});
    }
    return manifest;
}

// ---- certutil ----------------------------------------------------------------
//
// NSS is driven through certutil rather than linked in: Chromium initialises
// NSS on this same database inside this same process, and two owners of one
// NSS state is how a database gets corrupted.

class Certutil {
public:
    explicit Certutil(const QString& dbDir)
        : m_program(QStandardPaths::findExecutable("certutil")),
          m_db("sql:" + dbDir)
    {
    }

    bool available() const { return !m_program.isEmpty(); }

    bool run(QStringList args, QByteArray* out = nullptr, const QByteArray& in = QByteArray()) const
    {
        args.prepend(m_db);
        args.prepend("-d");
        QProcess process;
        process.start(m_program, args);
        if (!process.waitForStarted(kCertutilTimeoutMs))
            return false;
        if (!in.isEmpty())
            process.write(in);
        process.closeWriteChannel();
        if (!process.waitForFinished(kCertutilTimeoutMs)) {
            process.kill();
            process.waitForFinished(1000);
            qWarning() << "trust: certutil" << args << "timed out";
            return false;
        }
        if (out)
            *out = process.readAllStandardOutput();
        if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
            qWarning() << "trust: certutil" << args.mid(2) << "failed:"
                       << process.readAllStandardError().trimmed();
            return false;
        }
        return true;
    }

private:
    QString m_program;
    QString m_db;
};

struct Present {
    QString nickname;
    QString trust;   // "C,," etc., SSL field first
};

// fingerprint -> where it is. A certificate is in the database once,
// whatever nickname it was added under.
bool listDatabase(const Certutil& certutil, QHash<QByteArray, Present>* present,
                  QStringList* nicknames)
{
    QByteArray listing;
    if (!certutil.run({"-L"}, &listing))
        return false;

    // "<nickname, may contain spaces>      <ssl>,<smime>,<jar>"
    static const QRegularExpression line("^(.*\\S)\\s+([A-Za-z]*,[A-Za-z]*,[A-Za-z]*)\\s*$");
    for (const QByteArray& raw : listing.split('\n')) {
        const QRegularExpressionMatch m = line.match(QString::fromUtf8(raw));
        if (!m.hasMatch())
            continue;
        const QString nickname = m.captured(1);
        nicknames->append(nickname);

        QByteArray pem;
        if (!certutil.run({"-L", "-n", nickname, "-a"}, &pem))
            continue;
        for (const QSslCertificate& cert : QSslCertificate::fromData(pem, QSsl::Pem))
            present->insert(fingerprintOf(cert), {nickname, m.captured(2)});
    }
    return true;
}

QList<TrustSync::Anchor>& anchors()
{
    static QList<TrustSync::Anchor> value;
    return value;
}

}  // namespace

namespace TrustSync {

QList<Anchor> webViewAnchors()
{
    return anchors();
}

QString trustDirectory()
{
    // For tests and a developer's PC only; a terminal never sets it.
    const QString overridden = qEnvironmentVariable("ROBOT_BROWSER_TRUST_DIR");
    return overridden.isEmpty() ? QString(kDefaultTrustDir) : overridden;
}

QString manifestVersion()
{
    return readManifest(false).version;
}

Result syncWebView()
{
    Result result;

    // Everything the web view should trust beyond the public roots.
    QList<Wanted> wanted;
    for (const QSslCertificate& root : Trust::radsysRoots()) {
        const QStringList cn = root.subjectInfo(QSslCertificate::CommonName);
        wanted.append({QString(kPrefix) + (cn.isEmpty() ? fingerprintOf(root) : cn.first()), root});
    }
    if (wanted.isEmpty())
        qCritical() << "trust: no built-in root - the web view will not trust the server";

    const Manifest manifest = readManifest(true);
    result.manifestVersion = manifest.version;
    wanted += manifest.entries;

    QHash<QByteArray, const Wanted*> byFingerprint;
    for (const Wanted& w : wanted)
        byFingerprint.insert(fingerprintOf(w.cert), &w);

    const QString dbDir = QDir::homePath() + "/.pki/nssdb";
    Certutil certutil(dbDir);
    if (!certutil.available()) {
        qCritical() << "trust: certutil (libnss3-tools) is not installed -"
                    << "the web view trusts the public roots only, not the server";
        return result;
    }

    // A database that does not exist yet is created here, by the user the
    // browser runs as, with no password - which is also what Chromium would
    // create. Created by anybody else, the browser could not open it.
    if (!QFileInfo::exists(dbDir + "/cert9.db")) {
        if (!QDir().mkpath(dbDir)
                || !QFile::setPermissions(dbDir, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner)
                || !certutil.run({"-N", "--empty-password"})) {
            qCritical() << "trust: cannot create" << dbDir << "- the web view trusts the public roots only";
            return result;
        }
        qInfo() << "trust: created" << dbDir;
    }

    QHash<QByteArray, Present> present;
    QStringList nicknames;
    if (!listDatabase(certutil, &present, &nicknames)) {
        qCritical() << "trust: cannot read" << dbDir << "- the web view trusts the public roots only";
        return result;
    }

    // Out first, so an old certificate never holds a nickname a new one needs.
    for (auto it = present.cbegin(); it != present.cend(); ++it) {
        if (!it->nickname.startsWith(kPrefix) || byFingerprint.contains(it.key()))
            continue;
        if (certutil.run({"-D", "-n", it->nickname})) {
            qInfo() << "trust: web view: removed" << it->nickname;
            ++result.removed;
        }
    }
    if (result.removed > 0) {
        present.clear();
        nicknames.clear();
        if (!listDatabase(certutil, &present, &nicknames))
            return result;
    }

    bool allTrusted = true;
    for (const Wanted& w : wanted) {
        const auto it = present.constFind(fingerprintOf(w.cert));
        if (it == present.cend()) {
            if (certutil.run({"-A", "-n", w.nickname, "-t", kTrustFlags}, nullptr, w.cert.toPem())) {
                qInfo() << "trust: web view: added" << w.nickname;
                ++result.added;
                ++result.trusted;
                anchors().append({w.nickname, w.cert});
            } else {
                allTrusted = false;
            }
            continue;
        }

        const bool trustedForTls = it->trust.section(',', 0, 0).contains('C');
        if (trustedForTls) {
            ++result.trusted;
            anchors().append({it->nickname, w.cert});
        } else if (it->nickname.startsWith(kPrefix)) {
            // Ours, but its trust was changed by hand. Put it back.
            if (certutil.run({"-M", "-n", it->nickname, "-t", kTrustFlags})) {
                qInfo() << "trust: web view: re-trusted" << it->nickname;
                ++result.trusted;
                anchors().append({it->nickname, w.cert});
            } else {
                allTrusted = false;
            }
        } else {
            // The user's entry for the same certificate, deliberately not
            // trusted. Their decision, and the log says what it costs.
            qWarning() << "trust:" << w.nickname << "is already in" << dbDir << "as"
                       << it->nickname << "with trust" << it->trust
                       << "- not trusted for TLS, left as it is";
            allTrusted = false;
        }
    }

    result.ok = allTrusted;
    qInfo().noquote() << QString("trust: web view trusts %1 certificate(s) beyond the public roots"
                                 " (%2 added, %3 removed, manifest version \"%4\")")
                                 .arg(result.trusted).arg(result.added).arg(result.removed)
                                 .arg(result.manifestVersion);
    return result;
}

}  // namespace TrustSync

// ---- TrustWatcher -------------------------------------------------------------

namespace {
const int kPollMs = 30 * 1000;
}

TrustWatcher::TrustWatcher(const QString& appliedVersion, QObject* parent)
    : QObject(parent), m_timer(new QTimer(this)), m_applied(appliedVersion)
{
    m_timer->setInterval(kPollMs);
    connect(m_timer, &QTimer::timeout, this, &TrustWatcher::poll);
    m_timer->start();
}

void TrustWatcher::poll()
{
    // The manifest is read only when its file changed: it is rewritten by
    // rename, so the mtime or size moves with every new version.
    const QFileInfo info(QDir(TrustSync::trustDirectory()).filePath("manifest.json"));
    const QDateTime modified = info.exists() ? info.lastModified() : QDateTime();
    const qint64 size = info.exists() ? info.size() : -1;
    if (modified != m_lastModified || size != m_lastSize) {
        m_lastModified = modified;
        m_lastSize = size;

        const QString version = TrustSync::manifestVersion();
        if (version != m_applied && (!m_hasPending || version != m_pending)) {
            qInfo() << "trust: manifest version" << version << "is new (applied:"
                    << m_applied << ") - restarting when the terminal is not in use";
            m_pending = version;
            m_hasPending = true;
        } else if (version == m_applied) {
            m_hasPending = false;   // changed back before it was applied
        }
    }

    if (!m_hasPending || (m_canRestart && !m_canRestart()))
        return;

    m_timer->stop();
    emit restartWanted(m_pending);
}
