#include "systemcontroller.h"
#include <QCoreApplication>
#include <QProcess>
#include <QSysInfo>
#include <QNetworkInterface>
#include <QDebug>
#include <QDateTime>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QVariant>

#include "trust.h"

SystemController::SystemController(QObject* parent)
    : QObject(parent)
{
}

void SystemController::reboot()
{
    QProcess::execute("/sbin/reboot", QStringList());
}

void SystemController::resetDefaults()
{
    QProcess::execute("/bin/sh", QStringList() << "/home/root/RobotBrowser/resetDefaults.sh");
}


QString SystemController::systemInfo() const
{
    return QString("robot-browser %1\n"
                   "Qt: %2\n"
                   "Arch: %3\n"
                   "Kernel: %4")
        .arg(APP_VERSION)
        .arg(qVersion())
        .arg(QSysInfo::currentCpuArchitecture())
        .arg(QSysInfo::kernelVersion());
}

bool SystemController::networkAvailable() const
{
    for (const QNetworkInterface& iface : QNetworkInterface::allInterfaces()) {
        if (iface.flags().testFlag(QNetworkInterface::IsUp)
            && !iface.flags().testFlag(QNetworkInterface::IsLoopBack)
            && !iface.addressEntries().isEmpty()) {
            return true;
        }
    }
    return false;
}

// systemd-timedated says whether a time server is keeping the clock right; it
// starts on demand and answers in milliseconds. On a machine without it (a
// container, a PC without systemd) the clock is only judged plausible or not.
SystemController::Clock SystemController::clock() const
{
    Clock c;
    const QDateTime now = QDateTime::currentDateTime();
    const QString shown = now.toString("d MMM yyyy HH:mm");

    if (!Trust::clockIsSet()) {
        c.state = Clock::NotSet;
        c.text = tr("%1 - NOT SET, secure pages cannot load").arg(shown);
        return c;
    }

    QDBusInterface timedate("org.freedesktop.timedate1", "/org/freedesktop/timedate1",
                            "org.freedesktop.timedate1", QDBusConnection::systemBus());
    timedate.setTimeout(1500);
    const QVariant synced = timedate.isValid() ? timedate.property("NTPSynchronized") : QVariant();
    const QVariant ntp = timedate.isValid() ? timedate.property("NTP") : QVariant();

    if (synced.isValid() && synced.toBool()) {
        c.state = Clock::Synchronised;
        c.text = tr("%1, synchronised").arg(shown);
    } else if (ntp.isValid() && !ntp.toBool()) {
        c.text = tr("%1, time server off").arg(shown);
    } else if (synced.isValid()) {
        c.text = tr("%1, not synchronised").arg(shown);
    } else {
        c.text = shown;
    }
    return c;
}
