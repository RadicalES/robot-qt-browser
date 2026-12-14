#ifndef SYSTEMCONTROLLER_H
#define SYSTEMCONTROLLER_H

#include <QObject>
#include <QString>

class SystemController : public QObject {
    Q_OBJECT

public:
    explicit SystemController(QObject* parent = nullptr);

    Q_INVOKABLE void reboot();
    Q_INVOKABLE void resetDefaults();
    Q_INVOKABLE QString systemInfo() const;
    Q_INVOKABLE bool networkAvailable() const;

    // The clock, as the Info dialog shows it (#22). HTTPS stands or falls on
    // it: at 1970 every certificate is "not yet valid".
    struct Clock {
        enum State {
            Synchronised,   // set, and kept right by a time server
            Unsynchronised, // plausible, but nothing is keeping it right
            NotSet,         // before the RadSys root existed: HTTPS cannot work
        };
        State state = Unsynchronised;
        QString text;       // one line: the time and what keeps it
    };
    Clock clock() const;
};

#endif
