#include "appconfig.h"

#include "securitypolicy.h"

#include <QFile>
#include <QTextStream>
#include <QDebug>

AppConfig::AppConfig()
    : m_wifi(Auto)
    , m_lan(Auto)
    , m_remoteUrl("http://127.0.0.1")
    , m_localUrl("http://127.0.0.1")
{
    // Auto by default: a terminal offers what it physically has. A deployment
    // only needs to say otherwise when it wants a link type hidden despite the
    // hardware being present, or shown despite it being absent.
}

bool AppConfig::parseAvailability(const QString& text, Availability* out)
{
    const QString value = text.trimmed().toLower();
    if (value == "auto")                              { *out = Auto; return true; }
    if (value == "on"  || value == "yes" || value == "1")  { *out = On;  return true; }
    if (value == "off" || value == "no"  || value == "0")  { *out = Off; return true; }
    return false;
}

void AppConfig::setDebug(const QString& value)
{
    Availability parsed;
    if (parseAvailability(value, &parsed) && parsed != Auto)
        m_debug = parsed == On;
    else
        qWarning() << "AppConfig: debug wants on or off:" << value;
}

void AppConfig::setDebugPort(const QString& value)
{
    bool ok = false;
    const int port = value.toInt(&ok);
    if (ok && port >= kMinDebugPort && port <= kMaxDebugPort)
        m_debugPort = quint16(port);
    else
        qWarning("AppConfig: ignoring debug port %s; wanted a number between %d and %d",
                 qPrintable(value), kMinDebugPort, kMaxDebugPort);
}

void AppConfig::setDebugHost(const QString& value)
{
    const QString host = value.trimmed().toLower();
    if (host == "foreign" || host == "local")
        m_debugForeign = host == "foreign";
    else
        qWarning() << "AppConfig: debug host wants local or foreign:" << value;
}

QString AppConfig::describe(Availability value)
{
    switch (value) {
    case On:  return "on";
    case Off: return "off";
    default:  return "auto";
    }
}

void AppConfig::loadFile(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        // Absent is normal: the defaults describe a general terminal, and a
        // desktop install has no such file at all.
        qDebug() << "AppConfig: no config at" << path << "— using defaults";
        return;
    }

    QTextStream in(&file);
    while (!in.atEnd()) {
        QString line = in.readLine().trimmed();
        if (line.isEmpty() || line.startsWith('#'))
            continue;

        const int eq = line.indexOf('=');
        if (eq < 0)
            continue;

        const QString key = line.left(eq).trimmed().toUpper();
        QString value = line.mid(eq + 1).trimmed();
        // The file is shell-sourced by the launchers too, so values may be
        // quoted.
        if (value.length() >= 2
            && ((value.startsWith('"') && value.endsWith('"'))
                || (value.startsWith('\'') && value.endsWith('\'')))) {
            value = value.mid(1, value.length() - 2);
        }

        // WB_* names match what the launcher scripts already source from this
        // same file, so one file serves both.
        if (key == "WB_PROFILE") {
            m_profileName = value;
            continue;
        }
        if (key == "WB_REMOTE_URL") {
            if (!value.isEmpty()) {
                m_remoteUrl = value;
                m_remoteUrlSet = true;
            }
            continue;
        }
        if (key == "WB_LOCAL_URL") {
            if (isOff(value)) {
                m_localDisabled = true;
            } else if (!value.isEmpty()) {
                m_localUrl = value;
                m_localUrlSet = true;
            }
            continue;
        }

        if (key == "WB_KEYBOARD_POPUP") {
            if (isOff(value))
                m_keyboardPopupOff = true;
            else if (value.compare("on", Qt::CaseInsensitive) != 0 && !value.isEmpty())
                qWarning() << "AppConfig: WB_KEYBOARD_POPUP wants on or off:" << value;
            continue;
        }

        if (key == "WB_DEBUG") {
            setDebug(value);
            continue;
        }
        if (key == "WB_DEBUG_PORT") {
            setDebugPort(value);
            continue;
        }
        if (key == "WB_DEBUG_HOST") {
            setDebugHost(value);
            continue;
        }

        // --- security ---------------------------------------------------
        //
        // Whether a terminal locks is normally the server's decision, carried
        // in /run/robot/setup.json; these exist for the cases it cannot cover
        // — a terminal that is not onboarded yet, and a developer's PC.
        if (key == "WB_SECURITY") {
            SecurityPolicy::Mode mode;
            if (SecurityPolicy::parseMode(value, &mode))
                m_security = mode;
            continue;
        }
        if (key == "WB_LOCK_MINUTES") {
            bool ok = false;
            const int minutes = value.toInt(&ok);
            // Zero would mean "lock the moment nobody is touching it", which
            // is a terminal nobody can use. Refuse it rather than obey it.
            if (ok && minutes > 0)
                m_lockMinutes = minutes;
            continue;
        }

        if (key == "WB_PAGE_ZOOM") {
            bool ok = false;
            const qreal zoom = value.toDouble(&ok);
            if (ok && zoom >= kMinZoom && zoom <= kMaxZoom)
                m_pageZoom = zoom;
            else
                qWarning("browser.config: ignoring WB_PAGE_ZOOM=%s; "
                         "wanted a number between %.1f and %.1f",
                         qPrintable(value), kMinZoom, kMaxZoom);
            continue;
        }

        Availability parsed;
        if (key == "NETWORK_WIFI") {
            if (parseAvailability(value, &parsed))
                m_wifi = parsed;
            else
                qWarning() << "AppConfig: NETWORK_WIFI value not understood:" << value;
        } else if (key == "NETWORK_LAN") {
            if (parseAvailability(value, &parsed))
                m_lan = parsed;
            else
                qWarning() << "AppConfig: NETWORK_LAN value not understood:" << value;
        }
    }

    qInfo().noquote() << QString("AppConfig: %1 — wifi=%2 lan=%3 remote=%4 local=%5")
                             .arg(path, describe(m_wifi), describe(m_lan),
                                  m_remoteUrl, m_localDisabled ? QString("off") : m_localUrl);
}

void AppConfig::applyArgument(const QString& argument)
{
    const QStringList parts = argument.split('=');
    if (parts.size() != 2)
        return;

    // Only the settings this class owns. Other flags — --profile, --config,
    // --windowed — are handled where they belong, and complaining about them
    // here produced a warning about a value that is perfectly valid for the
    // argument it actually belongs to.
    const QString name = parts.at(0);
    if (name == "--zoom") {
        bool ok = false;
        const qreal zoom = parts.at(1).toDouble(&ok);
        if (ok && zoom >= kMinZoom && zoom <= kMaxZoom)
            m_pageZoom = zoom;
        else
            qWarning("--zoom=%s ignored; wanted a number between %.1f and %.1f",
                     qPrintable(parts.at(1)), kMinZoom, kMaxZoom);
        return;
    }

    if (name == "--keyboard-popup") {
        if (isOff(parts.at(1)))
            m_keyboardPopupOff = true;
        else
            qWarning() << "AppConfig: --keyboard-popup only takes off:" << argument;
        return;
    }

    if (name == "--debug") {
        setDebug(parts.at(1));
        return;
    }

    if (name == "--debug-port") {
        setDebugPort(parts.at(1));
        return;
    }

    if (name == "--debug-host") {
        setDebugHost(parts.at(1));
        return;
    }

    if (name == "--local") {
        if (isOff(parts.at(1)))
            m_localDisabled = true;
        else
            qWarning() << "AppConfig: --local only takes off:" << argument;
        return;
    }

    if (name != "--wifi" && name != "--lan")
        return;

    Availability parsed;
    if (!parseAvailability(parts.at(1), &parsed)) {
        qWarning() << "AppConfig: value not understood:" << argument;
        return;
    }

    if (name == "--wifi")
        m_wifi = parsed;
    else
        m_lan = parsed;
}
