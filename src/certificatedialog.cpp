#include "certificatedialog.h"
#include "dialogstyle.h"
#include "trust.h"
#include "trustsync.h"

#include <QDateTime>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPushButton>
#include <QSslConfiguration>
#include <QSslSocket>
#include <QTimer>
#include <QVBoxLayout>

namespace {

const char* const kGreen = "#2e7d32";
const char* const kGrey = "#616161";
const char* const kRed = "#c62828";

QString esc(const QString& s) { return s.toHtmlEscaped(); }

QString day(const QDateTime& t)
{
    return t.isValid() ? t.toLocalTime().toString("d MMM yyyy") : QStringLiteral("?");
}

QString name(const QSslCertificate& cert, bool issuer)
{
    const QStringList cn = issuer ? cert.issuerInfo(QSslCertificate::CommonName)
                                  : cert.subjectInfo(QSslCertificate::CommonName);
    if (!cn.isEmpty())
        return cn.first();
    return issuer ? cert.issuerDisplayName() : cert.subjectDisplayName();
}

QStringList addresses(const QSslCertificate& cert)
{
    QStringList out;
    const auto sans = cert.subjectAlternativeNames();
    for (auto it = sans.cbegin(); it != sans.cend(); ++it) {
        if (it.key() == QSsl::DnsEntry || it.key() == QSsl::IpAddressEntry)
            out << it.value();
    }
    return out;
}

// What on this terminal vouches for the chain: the built-in RadSys root, a
// certificate the server delivered, or (nothing found) the public roots. A
// chain usually stops short of its root, so the top issuer is matched by name.
QString vouchedBy(const QList<QSslCertificate>& chain)
{
    QList<TrustSync::Anchor> anchors = TrustSync::webViewAnchors();
    for (const QSslCertificate& root : Trust::radsysRoots())
        anchors.append({QString(), root});

    const auto describe = [](const TrustSync::Anchor& a) {
        if (Trust::radsysRoots().contains(a.cert))
            return QObject::tr("RadSys root");
        return QObject::tr("delivered certificate %1").arg(esc(a.nickname));
    };
    for (const QSslCertificate& cert : chain) {
        for (const TrustSync::Anchor& a : anchors) {
            if (a.cert == cert)
                return describe(a);
        }
    }
    if (!chain.isEmpty()) {
        for (const TrustSync::Anchor& a : anchors) {
            if (a.cert.subjectDisplayName() == chain.last().issuerDisplayName())
                return describe(a);
        }
    }
    return QObject::tr("public authority");
}

// The server's own certificate, three lines.
QString certificateTable(const QSslCertificate& c, const QString& trustedBy = {})
{
    if (c.isNull())
        return {};
    QString html = "<table cellspacing='0' cellpadding='1' style='margin-top: 6px; color: #444'>";
    const auto row = [&](const QString& k, const QString& v) {
        html += "<tr><td style='color:#888; padding-right: 10px'>" + k + "</td><td>" + v + "</td></tr>";
    };
    const QStringList a = addresses(c);
    row(QObject::tr("For"), esc(a.isEmpty() ? name(c, false) : a.join(", ")));
    row(QObject::tr("Issued by"), c.isSelfSigned() ? QObject::tr("itself (self-signed)") : esc(name(c, true)));
    row(QObject::tr("Expires"), esc(day(c.expiryDate())));
    if (!trustedBy.isEmpty())
        row(QObject::tr("Trusted via"), trustedBy);
    html += "</table>";
    return html;
}

}  // namespace

// Chromium's name for the error, as Chrome shows it.
QString CertificateDialog::netError(int type)
{
    switch (type) {
    case -200: return "NET::ERR_CERT_COMMON_NAME_INVALID";
    case -201: return "NET::ERR_CERT_DATE_INVALID";
    case -202: return "NET::ERR_CERT_AUTHORITY_INVALID";
    case -203: return "NET::ERR_CERT_CONTAINS_ERRORS";
    case -206: return "NET::ERR_CERT_REVOKED";
    case -207: return "NET::ERR_CERT_INVALID";
    case -208: return "NET::ERR_CERT_WEAK_SIGNATURE_ALGORITHM";
    case -211: return "NET::ERR_CERT_WEAK_KEY";
    case -212: return "NET::ERR_CERT_NAME_CONSTRAINT_VIOLATION";
    case -213: return "NET::ERR_CERT_VALIDITY_TOO_LONG";
    default:   return QString("NET::ERROR %1").arg(type);
    }
}

// Why it was rejected, in one sentence.
QString CertificateDialog::reason(const SecurityIndicator::Rejection& r)
{
    const QSslCertificate leaf = r.chain.isEmpty() ? QSslCertificate() : r.chain.first();
    const QDateTime now = QDateTime::currentDateTimeUtc();

    // At 1970 every certificate is "not yet valid": the clock is the fault.
    if (!Trust::clockIsSet())
        return QObject::tr("The terminal's clock is wrong (%1).").arg(esc(day(QDateTime::currentDateTime())));

    switch (r.type) {
    case -200:
        return QObject::tr("The certificate is for a different address.");
    case -201:
        if (!leaf.isNull() && leaf.expiryDate() < now)
            return QObject::tr("The certificate expired on %1.").arg(esc(day(leaf.expiryDate())));
        if (!leaf.isNull() && leaf.effectiveDate() > now)
            return QObject::tr("The certificate is not valid until %1.").arg(esc(day(leaf.effectiveDate())));
        return QObject::tr("The certificate has expired.");
    case -202: {
        // Chromium names only the gravest fault; an expiry behind it is next.
        const QString expired = !leaf.isNull() && leaf.expiryDate() < now
                ? " " + QObject::tr("It also expired on %1.").arg(esc(day(leaf.expiryDate())))
                : QString();
        if (r.chain.size() == 1 && leaf.isSelfSigned())
            return QObject::tr("Self-signed certificate, not trusted on this terminal.") + expired;
        return QObject::tr("Issuer not trusted on this terminal.") + expired;
    }
    case -206:
        return QObject::tr("The certificate has been revoked.");
    case -208:
    case -211:
        return QObject::tr("The certificate is too weak.");
    default:
        return esc(r.description);
    }
}

CertificateDialog::CertificateDialog(const SecurityIndicator* indicator, QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Connection"));
    setStyleSheet("QDialog { background-color: white; }" + DialogStyle::sheet());

    const QUrl url = indicator->url();
    const SecurityIndicator::State state = indicator->state();
    const bool local = indicator->servedLocally();

    // A page from the terminal itself is judged by the servers it calls (see
    // SecurityIndicator); name the one that decided the state.
    QUrl server = url;
    if (local) {
        server = QUrl();
        for (const SecurityIndicator::Peer& p : indicator->peers()) {
            const bool wanted = state == SecurityIndicator::Open ? !p.secure : p.secure;
            if (wanted) {
                server = p.url;
                break;
            }
        }
    }
    if (state == SecurityIndicator::Broken)
        server = indicator->rejection().url;
    const QString host = esc(server.host().isEmpty() ? url.host() : server.host());

    QString icon, colour, headline, body;
    switch (state) {
    case SecurityIndicator::Secure:
        icon = ":/images/https-secure.svg";
        colour = kGreen;
        headline = tr("Connection is secure");
        body = tr("Encrypted connection to <b>%1</b>.").arg(host);
        break;
    case SecurityIndicator::Broken:
        icon = ":/images/https-broken.svg";
        colour = kRed;
        headline = tr("Certificate rejected");
        body = reason(indicator->rejection())
               + "<br>" + tr("Connection to <b>%1</b> blocked.").arg(host)
               + "<br><span style='color:#888'>" + esc(netError(indicator->rejection().type)) + "</span>";
        break;
    case SecurityIndicator::Open:
        icon = ":/images/https-open.svg";
        colour = kGrey;
        headline = tr("Not secure");
        if (!indicator->loaded())
            body = tr("Page not loaded.");
        else if (local && server.isValid())
            body = tr("Plain HTTP to <b>%1</b>, not encrypted.").arg(host);
        else if (local)
            body = tr("Page from this terminal; nothing crosses the network.");
        else
            body = tr("Plain HTTP to <b>%1</b>, not encrypted.").arg(host);
        break;
    }

    auto* layout = new QVBoxLayout(this);

    auto* top = new QHBoxLayout;
    auto* iconLabel = new QLabel;
    iconLabel->setPixmap(QIcon(icon).pixmap(DialogStyle::px(36), DialogStyle::px(36)));
    top->addWidget(iconLabel);
    auto* title = new QLabel(headline);
    title->setStyleSheet(QString("font-size: %1px; font-weight: bold; color: %2;")
                                 .arg(DialogStyle::px(24)).arg(colour));
    top->addWidget(title, 1);
    layout->addLayout(top);

    auto* bodyLabel = new QLabel(body);
    bodyLabel->setWordWrap(true);
    bodyLabel->setTextFormat(Qt::RichText);
    layout->addWidget(bodyLabel);

    m_details = new QLabel;
    m_details->setTextFormat(Qt::RichText);
    m_details->setWordWrap(true);
    m_details->setStyleSheet(QString("font-size: %1px;").arg(DialogStyle::px(15)));
    layout->addWidget(m_details);

    auto* buttons = new QHBoxLayout;
    buttons->addStretch();
    auto* close = new QPushButton(tr("Close"));
    close->setStyleSheet(DialogStyle::Colour::primary());
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    buttons->addWidget(close);
    layout->addLayout(buttons);

    DialogStyle::widthToScreen(this, 0.7);

    if (state == SecurityIndicator::Broken) {
        const auto& chain = indicator->rejection().chain;
        showChain(chain, QString());
    } else if (state == SecurityIndicator::Secure && server.isValid()) {
        fetchChain(server);
    }

    DialogStyle::takeNoFocusExceptFields(this);
}

CertificateDialog::~CertificateDialog() = default;

// QtWebEngine 6.4 cannot hand over the certificate of a page that loaded, so
// it is read again with a second handshake, only to show it. Chromium already
// did the checking - that is why the padlock is green.
void CertificateDialog::fetchChain(const QUrl& url)
{
    m_url = url;
    m_socket = new QSslSocket(this);
    QSslConfiguration config = QSslConfiguration::defaultConfiguration();
    config.setPeerVerifyMode(QSslSocket::VerifyNone);
    m_socket->setSslConfiguration(config);
    m_socket->setPeerVerifyName(url.host());

    connect(m_socket, &QSslSocket::encrypted, this, [this]() {
        const QList<QSslCertificate> chain = m_socket->peerCertificateChain();
        m_socket->abort();
        showChain(chain, vouchedBy(chain));
    });
    QTimer::singleShot(6000, m_socket, [this]() {
        if (!m_socket->isEncrypted())
            m_socket->abort();
    });
    m_socket->connectToHostEncrypted(url.host(), quint16(url.port(443)));
}

void CertificateDialog::showChain(const QList<QSslCertificate>& chain, const QString& trustedBy)
{
    m_details->setText(certificateTable(chain.isEmpty() ? QSslCertificate() : chain.first(), trustedBy));
    if (isVisible()) {
        adjustSize();
        DialogStyle::centerOnScreen(this);
    }
}
