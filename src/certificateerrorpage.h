#ifndef CERTIFICATEERRORPAGE_H
#define CERTIFICATEERRORPAGE_H

#include <QWidget>

class QLabel;
class QWebEnginePage;
class SecurityIndicator;

// What the page area shows when the page's own certificate was rejected (#22),
// in place of Chromium's error page.
//
// Chromium's page is written for somebody at a desk who can read a net error
// code and decide whether to proceed; at a terminal there is no proceeding,
// and "ERR_CERT_AUTHORITY_INVALID" in grey sends nobody anywhere. This says
// the page was blocked, why in one line (the same line the padlock's popup
// gives), and who to tell - and offers Try again and Details.
//
// It covers the view as a child of it rather than taking its place in the
// layout, so whatever hides the view - the lock screen - hides this with it,
// and the page under it is left exactly as Chromium left it.
//
// Only for the page itself: a page served by the terminal (the device web
// app) loaded fine, and a server it calls being rejected is the padlock's to
// show, not a reason to cover a working page.
class CertificateErrorPage : public QWidget {
    Q_OBJECT
public:
    CertificateErrorPage(QWidget* view, const SecurityIndicator* indicator);

    // Show and hide with this page's loads.
    void watch(QWebEnginePage* page);

signals:
    void retry();
    void details();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void present();

    const SecurityIndicator* m_indicator;
    QLabel* m_reason = nullptr;
    QLabel* m_server = nullptr;
    QLabel* m_hint = nullptr;
    QLabel* m_code = nullptr;
};

#endif
