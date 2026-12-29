#ifndef TLS_HPP
#define TLS_HPP

#include <QString>

// Turns on the newest TLS that the phone's OpenSSL has, for each connection of the program.
// BB10's own has 1.2, and turns it off in programs without a screen. Trellis replaces it by a
// newer one, which has 1.3. Only the background program gets that one: BB10 starts an app with a
// screen with its own libraries already loaded. The log then gets the version that each server agreed to.
namespace Tls
{
    void prepare();   // before anything connects
    bool has13();     // Trellis is active, or something like it
    QString state();  // for the log
}

#endif
