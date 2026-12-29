#ifndef APPCONFIG_H
#define APPCONFIG_H

#include <QString>

#include "securitypolicy.h"

// Deployment settings for the browser itself.
//
// Read from /etc/robot-browser/browser.config, a shell-style KEY=VALUE file
// that is already a dpkg conffile, so site edits survive package upgrades. The
// launcher scripts source the same file, so one file describes the terminal.
//
// The package is installed on its own from the CDN and must work without any
// other layer present, so everything it needs to run is here — including the
// URLs. Command-line arguments still win, which is how a provisioning layer
// integrates: the T430/T440 launcher sources its own store and passes the URLs
// it holds, without this package knowing that store exists.
//
// The settings describe what the terminal IS, not what it is pointed at: a
// T430 is wired, a T440 roams on WiFi, a general terminal has both.
class AppConfig {
public:
    // Whether a network type is offered at all.
    enum Availability {
        Auto,       // offer it when NetworkManager reports the device
        On,         // always offer it, even with no device present
        Off         // never offer it, and do not talk to the device
    };

    AppConfig();

    // Later sources win: file over defaults, command line over file.
    void loadFile(const QString& path);
    void applyArgument(const QString& argument);   // --wifi=off, --lan=on, ...

    // Whether the config file named a URL. Not the same question as whether a
    // file exists: the package installs one on every machine, so "has a file"
    // is true even on a desktop that has never been configured. What matters
    // is whether somebody said where this terminal points.
    bool remoteUrlSet() const { return m_remoteUrlSet; }
    bool localUrlSet() const { return m_localUrlSet; }

    Availability wifi() const { return m_wifi; }
    Availability lan() const { return m_lan; }
    // The profile named in the config file, if any. Only the developer build
    // writes this — a terminal is told what it is by its launcher.
    QString profileName() const { return m_profileName; }

    // Security. The mode is what the file asks for; whether the terminal
    // actually locks is SecurityPolicy::locksEnabled(), which lets the server
    // decide when the file says "auto".
    SecurityPolicy::Mode security() const { return m_security; }
    int lockMinutes() const { return m_lockMinutes; }
    void setSecurity(SecurityPolicy::Mode mode) { m_security = mode; }
    void setLockMinutes(int minutes) { m_lockMinutes = minutes; }

    // How much bigger the page is drawn than the page asks for.
    //
    // The remote page belongs to somebody else. It is laid out for a desk, and
    // a terminal is a small panel an operator reads standing up, at arm's
    // length, in a packhouse - so the only lever this browser has over a page
    // it does not own is to draw it larger. Per deployment, because it depends
    // on the page and the panel: 1.0 changes nothing.
    qreal pageZoom() const { return m_pageZoom; }
    void setPageZoom(qreal zoom) { m_pageZoom = zoom; }

    // What a zoom may be. Below this a page is unreadable and above it a
    // toolbar-sized page fits nothing, and either is more likely a typo than
    // an intention.
    static constexpr qreal kMinZoom = 0.5;
    static constexpr qreal kMaxZoom = 3.0;

    QString remoteUrl() const { return m_remoteUrl; }
    QString localUrl() const { return m_localUrl; }

    // Whether this terminal has a local page at all. WB_LOCAL_URL=off,
    // --local=off or a local_url argument of "off" turns it off, and with it
    // the Home button. Off in the config file wins over a local_url argument:
    // the kiosk launchers pass one on every start, so otherwise the setting
    // could never take effect on a terminal.
    bool localEnabled() const { return !m_localDisabled; }

    // Whether tapping a field on the page raises the on-screen keyboard by
    // itself. WB_KEYBOARD_POPUP=off or --keyboard-popup=off: only the
    // Keyboard button does. Like the local page, off anywhere wins.
    bool keyboardPopup() const { return !m_keyboardPopupOff; }

    // The debug server: the pages' console output and alerts.
    // Off unless asked for: WB_DEBUG / --debug. WB_DEBUG_PORT / --debug-port
    // and WB_DEBUG_HOST / --debug-host say where; neither turns it on.
    bool debugEnabled() const { return m_debug; }
    quint16 debugPort() const { return m_debugPort; }
    // Foreign: other machines may connect. local|foreign, as wsRobot has it.
    bool debugForeign() const { return m_debugForeign; }
    static constexpr quint16 kDefaultDebugPort = 7070;
    static constexpr int kMinDebugPort = 1024;   // below this needs root
    static constexpr int kMaxDebugPort = 65535;

    void disableLocal() { m_localDisabled = true; }
    static bool isOff(const QString& value) { return value.trimmed().compare("off", Qt::CaseInsensitive) == 0; }

    void setRemoteUrl(const QString& url) { m_remoteUrl = url; m_remoteUrlSet = true; }
    void setLocalUrl(const QString& url)
    {
        if (isOff(url)) {
            m_localDisabled = true;
            return;
        }
        m_localUrl = url;
        m_localUrlSet = true;
    }

    static QString defaultPath() { return "/etc/robot-browser/browser.config"; }
    static QString describe(Availability value);

private:
    static bool parseAvailability(const QString& text, Availability* out);
    void setDebug(const QString& value);
    void setDebugPort(const QString& value);
    void setDebugHost(const QString& value);

    bool m_remoteUrlSet = false;
    bool m_localUrlSet = false;
    bool m_localDisabled = false;
    bool m_keyboardPopupOff = false;
    bool m_debug = false;
    bool m_debugForeign = false;
    quint16 m_debugPort = kDefaultDebugPort;
    Availability m_wifi;
    Availability m_lan;
    QString m_profileName;
    SecurityPolicy::Mode m_security = SecurityPolicy::Auto;
    int m_lockMinutes = SecurityPolicy::kDefaultIdleMinutes;
    qreal m_pageZoom = 1.0;
    QString m_remoteUrl;
    QString m_localUrl;
};

#endif
