#ifndef SECURITYINDICATOR_H
#define SECURITYINDICATOR_H

#include <QLabel>
#include <QIcon>
#include <QUrl>
#include <QWebEnginePage>
#include <QWebEngineCertificateError>

// Whether the page on screen came over HTTPS: a padlock beside Back.
//
// The browser has no address bar, so without this nobody standing at a
// terminal can tell whether the transaction page is the https:// one the
// client service set up or a plain http:// one (#22).
//
// It is deliberately not a button, and smaller and coloured, because the
// toolbar already has a padlock that *is* a button: Sign off and lock. This
// one reports, it does not do anything, and it sits with the navigation
// buttons because it describes the page they navigate.
//
//   Secure  green, closed   https:// and the page loaded
//   Open    grey, open      anything else: http://, a load that failed, a blank
//                           page. Grey, not red - plain HTTP to a partner
//                           server is allowed and is not a fault.
//   Broken  red             Chromium rejected the page's certificate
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
        setAttribute(Qt::WA_TransparentForMouseEvents);   // taps go to the bar
        apply();
    }

    void setIconPixels(int pixels)
    {
        m_pixels = pixels;
        setFixedWidth(pixels + pixels / 3);
        apply();
    }

    // Follow one page. Called once: the controller keeps the same page for
    // the life of the browser.
    void watch(QWebEnginePage* page)
    {
        m_page = page;

        connect(page, &QWebEnginePage::loadStarted, this, [this]() {
            m_loaded = false;
            m_rejected = false;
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
        // the page's own or a sub-resource's, so it counts as the page's when
        // the host matches the page being loaded; a broken image on some other
        // host does not turn the whole page red.
        connect(page, &QWebEnginePage::certificateError, this,
                [this](const QWebEngineCertificateError& error) {
            if (error.url().host() == m_page->requestedUrl().host()) {
                m_rejected = true;
                update(m_page->url());
            }
        });

        update(page->url());
    }

    State state() const { return m_state; }

signals:
    void stateChanged();

private:
    void update(const QUrl& url)
    {
        State state = Open;
        if (m_rejected)
            state = Broken;
        else if (m_loaded && url.scheme() == QLatin1String("https"))
            state = Secure;

        const QString host = url.host().isEmpty() ? url.toString() : url.host();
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
    int m_pixels = 28;
};

#endif
