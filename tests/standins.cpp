// What only the phone has, for the tests: the store for keys, and reading photos
#include "KeyStore.hpp"
#include "PhotoFile.hpp"

#include <QMap>

static QMap<int, QByteArray> sKeys;

void KeyStore::prepare()                 {}
QByteArray KeyStore::key(int account)    { return sKeys.value(account); }
bool KeyStore::exists(int account)       { return sKeys.contains(account); }
QByteArray KeyStore::create(int account) { return sKeys[account] = QByteArray(32, char('a' + account)); }
void KeyStore::remove(int account)       { sKeys.remove(account); }
void KeyStore::retry()                   {}
void KeyStore::forget()                  {}
bool KeyStore::startLocking()            { return true; }
void KeyStore::finishLocking()           {}
void KeyStore::note(const QString &)     {}
QStringList KeyStore::takeNotes()        { return QStringList(); }
QStringList KeyStore::history()          { return QStringList(); }

QVariantMap PhotoFile::prepare(const QString &, const QString &, int, double) { return QVariantMap(); }
