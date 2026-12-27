#ifndef PIN_HPP
#define PIN_HPP

#include <QRegExp>
#include <QString>

// On our own server, people are named after their phone's PIN: @2bf1c34a:pingberry.online.
// Matrix only has lower case there, and Synapse refuses names of digits alone, so those have
// a "p" in front. A second account for the same PIN ends in "-2".
namespace Pin
{
    inline QString server() { return "pingberry.online"; }
#ifdef PINGBERRY_DRIVER
    // Builds for the simulator use a made-up server on the PC, tools/demo-server.js
    inline QString testServer() { return "http://192.168.80.1:8009"; }
    inline QString loginServer() { return testServer(); }
    inline QString signUpUrl() { return testServer() + "/_matrix/client/v3/register"; }
#else
    inline QString loginServer() { return "https://" + server(); }
    // Before the login, so before the server's address was looked up
    inline QString signUpUrl() { return "https://matrix.pingberry.online/_matrix/client/v3/register"; }
#endif

    // "2BF1C34A" or "PIN 2BF1C34A" -> "2bf1c34a". Empty if it is no PIN.
    inline QString toName(const QString &typed)
    {
        QRegExp pin("(?:pin:?\\s*)?([0-9a-f]{8})(-[1-9][0-9]?)?", Qt::CaseInsensitive);
        if (!pin.exactMatch(typed.trimmed())) return QString();
        QString digits = pin.cap(1).toLower();
        if (!digits.contains(QRegExp("[a-f]"))) digits.prepend("p");
        return digits + pin.cap(2);
    }

    // The name in a user ID, to show if someone has chosen none. PINs as on the phone.
    inline QString shownName(const QString &userId)
    {
        QString name = userId.startsWith("@") ? userId.mid(1).section(':', 0, 0) : userId;
        if (!userId.startsWith("@") || userId.section(':', 1) != server()) return name;
        QString bare = QRegExp("p[0-9]{8}(-[1-9][0-9]?)?").exactMatch(name) ? name.mid(1) : name;
        return toName(bare) == name ? bare.toUpper() : name;
    }
}

#endif
