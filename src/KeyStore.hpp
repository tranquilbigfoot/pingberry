#ifndef KEYSTORE_HPP
#define KEYSTORE_HPP

#include <QByteArray>
#include <QString>
#include <QStringList>

// The key of each account, which locks its login and its encryption keys on this phone. It is
// kept by BB10's Credential Manager, not in our files, so a copy of those is of no use alone.
//
// All keys are read at once when the first is needed, and stay in memory: the Credential
// Manager may refuse while the phone is locked. Only for the main thread.
namespace KeyStore
{
    // Starts reading the keys, which takes a second, so that other things can go on meanwhile.
    // The first use of a key waits for what is left of it.
    void prepare();

    // Empty if there is none, or if it can't be read; exists() tells which
    QByteArray key(int account);
    bool exists(int account);

    // Make the key of an account. Empty if it could not be stored and read back.
    QByteArray create(int account);

    // When logging out. What it locked can't be opened any more.
    void remove(int account);

    // Read the keys again that could not be read
    void retry();

    // The app may have made or removed keys meanwhile, so read them all again when needed. For
    // the background program.
    void forget();

    // Around locking everything again with a new key. If the app dies in between, startLocking()
    // returns false for the rest of this build, so that it does not happen at every start.
    bool startLocking();
    void finishLocking();

    // What happened, never with any keys in it. The history is kept after closing the app.
    void note(const QString &text);
    // New lines since the last call, and all that are kept
    QStringList takeNotes();
    QStringList history();
}

#endif // KEYSTORE_HPP
