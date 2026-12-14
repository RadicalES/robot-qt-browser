#include "certificateerrorpage.h"
#include "certificatedialog.h"
#include "dialogstyle.h"
#include "securityindicator.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>
#include <QWebEnginePage>

using DialogStyle::px;

CertificateErrorPage::CertificateErrorPage(QWidget* view, const SecurityIndicator* indicator)
    : QWidget(view)
    , m_indicator(indicator)
{
    setAutoFillBackground(true);
    setAttribute(Qt::WA_StyledBackground);
    setStyleSheet("CertificateErrorPage { background: white; }" + DialogStyle::sheet());

    auto* outer = new QVBoxLayout(this);
    outer->addStretch(1);

    auto* column = new QVBoxLayout;
    column->setSpacing(px(10));

    auto* icon = new QLabel;
    icon->setPixmap(QIcon(":/images/https-broken.svg").pixmap(px(72), px(72)));
    icon->setAlignment(Qt::AlignCenter);
    column->addWidget(icon);

    auto* title = new QLabel(tr("Page blocked"));
    title->setAlignment(Qt::AlignCenter);
    title->setStyleSheet(QString("font-size: %1px; font-weight: bold; color: #c62828;").arg(px(30)));
    column->addWidget(title);

    const auto line = [&](int size, const char* colour) {
        auto* l = new QLabel;
        l->setAlignment(Qt::AlignCenter);
        l->setWordWrap(true);
        l->setTextFormat(Qt::RichText);
        l->setStyleSheet(QString("font-size: %1px; color: %2;").arg(px(size)).arg(colour));
        column->addWidget(l);
        return l;
    };
    m_reason = line(21, "#333");
    m_server = line(19, "#555");
    m_hint = line(19, "#555");
    m_code = line(15, "#999");

    auto* buttons = new QHBoxLayout;
    buttons->addStretch();
    auto* detailsButton = new QPushButton(tr("Details"));
    detailsButton->setStyleSheet(DialogStyle::Colour::neutral());
    connect(detailsButton, &QPushButton::clicked, this, &CertificateErrorPage::details);
    buttons->addWidget(detailsButton);
    auto* retryButton = new QPushButton(tr("Try again"));
    retryButton->setStyleSheet(DialogStyle::Colour::primary());
    connect(retryButton, &QPushButton::clicked, this, &CertificateErrorPage::retry);
    buttons->addWidget(retryButton);
    buttons->addStretch();
    column->addSpacing(px(8));
    column->addLayout(buttons);

    // A readable measure on a wide panel, the full width on a narrow one.
    auto* centre = new QHBoxLayout;
    centre->addStretch(1);
    centre->addLayout(column, 6);
    centre->addStretch(1);
    outer->addLayout(centre);
    outer->addStretch(1);

    for (QPushButton* b : findChildren<QPushButton*>())
        b->setFocusPolicy(Qt::NoFocus);

    view->installEventFilter(this);
    hide();
}

void CertificateErrorPage::watch(QWebEnginePage* page)
{
    connect(page, &QWebEnginePage::loadStarted, this, &QWidget::hide);
    connect(page, &QWebEnginePage::loadFinished, this, [this](bool ok) {
        // The padlock has already seen the certificateError - it comes before
        // the load fails - so Broken here means this load was refused for it.
        if (!ok && m_indicator->state() == SecurityIndicator::Broken
                && !m_indicator->servedLocally())
            present();
    });
}

void CertificateErrorPage::present()
{
    const SecurityIndicator::Rejection& r = m_indicator->rejection();
    m_reason->setText(CertificateDialog::reason(r));
    m_server->setText(tr("The terminal refused the connection to <b>%1</b>.")
                          .arg(r.url.host().toHtmlEscaped()));
    m_hint->setText(tr("Tell your supervisor."));
    m_code->setText(CertificateDialog::netError(r.type).toHtmlEscaped());

    setGeometry(parentWidget()->rect());
    show();
    // Above Chromium's own widget, which the view creates on its first load
    // and so may sit above anything added before it.
    raise();
}

bool CertificateErrorPage::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == parentWidget() && event->type() == QEvent::Resize)
        setGeometry(parentWidget()->rect());
    return QWidget::eventFilter(watched, event);
}
