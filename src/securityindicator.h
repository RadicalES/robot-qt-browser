#ifndef SECURITYINDICATOR_H
#define SECURITYINDICATOR_H

#include <QHostAddress>
#include <QLabel>
#include <QIcon>
#include <QList>
#include <QMouseEvent>
#include <QSslCertificate>
#include <QUrl>
#include <QWebEnginePage>
#include <QWebEngineCertificateError>
#include <QWebEngineUrlRequestInterceptor>

// Passes on every request a page makes - the page itself, and every fetch,
// XHR and websocket after it - so SecurityIndicator can see where a page
// served by the terminal talks to. Only observes: never blocks or rewrites.
// Qt 6 calls it on the UI thread, so the signal is direct.
class RequestObserver : public QWebEngineUrlRequestInterceptor {
    Q_OBJECT
public:
    using QWebEngineUrlRequestInterceptor::QWebEngineUrlRequestInterceptor;
    void interceptRequest(QWebEngineUrlRequestInfo& info) override
    {
        if (info.resourceType() != QWebEngineUrlRequestInfo::ResourceTypeMainFrame)
            emit requested(info.requestUrl());
    }
signals:
    void requested(const QUrl& url);
};

// Whether the page on screen came over HTTPS: a padlock at the left end of
// the bar, before Home.
//
// The browser has no address bar, so without this nobody standing at a
// terminal can tell whether the transaction page is the https:// one the
// client service set up or a plain http:// one (#22).
//
// Tapping it explains the state, the way Chrome's padlock does: what is not
// secure about a plain page, whose certificate a secure page has, and why a
// rejected one was rejected (CertificateDialog). It is the size of a button,
// but coloured, because the toolbar already has a padlock that *locks*: Sign
// off and lock. This one only reports, and sits
// first, where a browser's address bar puts its padlock, beside the buttons
// that navigate the page it describes.
//
//   Secure  green, closed   https:// and the page loaded
//   Open    grey, open      anything else: http://, a load that failed, a blank
//                           page. Grey, not red - plain HTTP to a partner
//                           server is allowed and is not a fault.
//   Broken  red             Chromium rejected the page's certificate
//
// A page served by the terminal itself (localhost, 127.x - the device web app
// on a T430) is always plain http, and that says nothing: the page never
// crosses the network. What does is the server it calls. So for a local page
// the padlock follows the page's own requests off the terminal instead:
//
//   Secure  every call off the terminal is https/wss, and none was rejected
//   Open    a call off the terminal went over plain http/ws - or none yet
//   Broken  Chromium rejected the certificate of a server the page called
//
// "Loaded over https" means "verified": the browser never accepts a
// certificate error, so an https:// page that loads has a chain Chromium
// trusts, a valid date and a matching host. The padlock trusts that rather
// than second-guessing it.
class SecurityIndicator : public QLabel {
    Q_OBJECT

public:
    enum State { Open, Secure, Broken };

    explicit SecurityIndicator(QWidget* parent = nullptr)
        : QLabel(parent)
    {
        setAlignment(Qt::AlignCenter);
        setFocusPolicy(Qt::NoFocus);
        setCursor(Qt::PointingHandCursor);
        apply();
    }

    void setIconPixels(int pixels)
    {
        m_pixels = pixels;
        setFixedWidth(pixels + pixels / 8);   // a button: icon plus its padding
        apply();
    }

    // Follow one page. Called once: the controller keeps the same page for
    // the life of the browser.
    void watch(QWebEnginePage* page)
    {
        m_page = page;

        // Owned by the page, so it can never outlive it.
        auto* observer = new RequestObserver(page);
        page->setUrlRequestInterceptor(observer);
        connect(observer, &RequestObserver::requested, this, [this](const QUrl& url) {
            notePeer(url);
        });

        connect(page, &QWebEnginePage::loadStarted, this, [this]() {
            m_loaded = false;
            m_rejected = false;
            m_peers.clear();
            update(m_page->url());
        });
        connect(page, &QWebEnginePage::loadFinished, this, [this](bool ok) {
            m_loaded = ok;
            update(m_page->url());
        });
        // An in-page navigation (a single-page app's pushState) changes the URL
        // without a load. The scheme cannot change that way, but the URL is
        // read again anyway so the state never describes a page that has gone.
        connect(page, &QWebEnginePage::urlChanged, this, [this](const QUrl& url) {
            update(url);
        });

        // Only observed, never answered: an error that is not accepted is
        // rejected, which is the point. Qt 6.4 cannot say whether the error was
        // the page's own or a sub-resource's, so for a remote page it counts as
        // the page's when the host matches the page being loaded; a broken
        // image on some other host does not turn the whole page red. For a
        // local page every server it calls is what matters, so any counts.
        connect(page, &QWebEnginePage::certificateError, this,
                [this](const QWebEngineCertificateError& error) {
            const bool counts = servedLocally()
                    ? !isLocal(error.url())
                    : error.url().host() == m_page->requestedUrl().host();
            if (counts && !m_rejected) {
                m_rejected = true;
                m_rejection = {error.url(), int(error.type()), error.description(),
                               error.certificateChain()};
                update(m_page->url());
            }
        });

        update(page->url());
    }

    State state() const { return m_state; }

    // The terminal itself: localhost or a loopback address.
    static bool isLocal(const QUrl& url)
    {
        const QString host = url.host();
        return host == QLatin1String("localhost") || QHostAddress(host).isLoopback();
    }

    // Whether the page on screen comes from this terminal, so the state
    // describes the servers it calls (peers()) rather than the page.
    bool servedLocally() const { return isLocal(url()); }

    // Each server off the terminal the page has called since it loaded, once
    // per scheme, host and port, in the order first called.
    struct Peer {
        QUrl url;                // the first request to it
        bool secure = false;     // https or wss
    };
    const QList<Peer>& peers() const { return m_peers; }

    // The page the state describes.
    QUrl url() const { return m_page ? m_page->url() : QUrl(); }
    bool loaded() const { return m_loaded; }

    // Why the certificate was rejected, while the state is Broken.
    struct Rejection {
        QUrl url;
        int type = 0;            // QWebEngineCertificateError::Type: Chromium's net error
        QString description;     // Chromium's own wording
        QList<QSslCertificate> chain;
    };
    const Rejection& rejection() const { return m_rejection; }

signals:
    void stateChanged();
    void clicked();

protected:
    // On release, not press, and only inside: a finger that slides off the
    // padlock has changed its mind.
    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::LeftButton && rect().contains(event->position().toPoint()))
            emit clicked();
        QLabel::mouseReleaseEvent(event);
    }

private:
    void notePeer(const QUrl& url)
    {
        const QString scheme = url.scheme();
        const bool secure = scheme == QLatin1String("https") || scheme == QLatin1String("wss");
        if (!secure && scheme != QLatin1String("http") && scheme != QLatin1String("ws"))
            return;     // data:, blob:, qrc: - nothing that leaves the terminal
        if (isLocal(url))
            return;     // the device web app's own server, wsRobot, the debug socket
        for (const Peer& p : m_peers) {
            if (p.url.scheme() == scheme && p.url.host() == url.host()
                    && p.url.port() == url.port())
                return;
        }
        m_peers.append({url, secure});
        update(m_page->url());
    }

    void update(const QUrl& url)
    {
        State state = Open;
        QString host = url.host().isEmpty() ? url.toString() : url.host();
        if (m_rejected) {
            state = Broken;
            host = m_rejection.url.host();
        } else if (m_loaded && isLocal(url)) {
            // One plain call is enough to make it not secure, and is the one
            // the tooltip names.
            const Peer* plain = nullptr;
            for (const Peer& p : m_peers) {
                if (!p.secure && !plain)
                    plain = &p;
            }
            if (plain) {
                host = plain->url.host();
            } else if (!m_peers.isEmpty()) {
                state = Secure;
                host = m_peers.first().url.host();
            }
        } else if (m_loaded && url.scheme() == QLatin1String("https")) {
            state = Secure;
        }

        const QString tip = state == Secure ? tr("Secure connection (HTTPS) to %1").arg(host)
                          : state == Broken ? tr("Certificate rejected for %1").arg(host)
                                            : tr("Not encrypted: %1").arg(host);
        setToolTip(tip);

        if (state != m_state) {
            m_state = state;
            apply();
            emit stateChanged();
        }
    }

    void apply()
    {
        const char* file = m_state == Secure ? ":/images/https-secure.svg"
                         : m_state == Broken ? ":/images/https-broken.svg"
                                             : ":/images/https-open.svg";
        setPixmap(QIcon(file).pixmap(m_pixels, m_pixels));
    }

    QWebEnginePage* m_page = nullptr;
    State m_state = Open;
    bool m_loaded = false;
    bool m_rejected = false;
    Rejection m_rejection;
    QList<Peer> m_peers;
    int m_pixels = 28;
};

#endif
