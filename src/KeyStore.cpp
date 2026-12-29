
#include "KeyStore.hpp"
#include "AppId.hpp"
#include "BackupCrypto.hpp"
#include "LogFile.hpp"

#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QMap>
#include <QSettings>
#include <QThread>
#include <bb/PackageInfo>

#include <dlfcn.h>
#include <sys/credential_client.h>
#include <sys/credential_pwd.h>
#include <sys/credential_store.h>

static const char *COMPANY = APP_ID;
static const char *ENTRIES = "keys";         // where to find each key
static const char *NOTES   = "keystore_log"; // apart from those, so that it can be passed on

static const int LONGEST_WAIT = 10000; // ms
static const int MOST_CRASHES = 3;     // in a row, before we only visit when the user asks

static QMap<int, QByteArray> keys;
static bool loaded = false;
static QStringList newNotes;

using KeyStore::note;

void KeyStore::note(const QString &text)
{
    QString line = "Key store: " + text;
    newNotes << line;
    QSettings settings(COMPANY, NOTES);
    QStringList lines = settings.value("history").toStringList();
    lines << QDateTime::currentDateTime().toString("d MMM hh:mm") + ", " + line;
    while (lines.size() > 60) lines.removeFirst();
    settings.setValue("history", lines);
}

// ---------------------------------------------------------------------------
// The Credential Manager. Its library is opened by hand: if a phone doesn't have it or doesn't
// let us use it, linking it would keep the whole app from starting.
// ---------------------------------------------------------------------------

#define FUNCTION(name) __typeof__(&::name) name

struct Library
{
    void *file;
    QString problem;
    FUNCTION(credential_client_is_available);
    FUNCTION(credential_client_initialize);
    FUNCTION(credential_perimeter_store_open);
    FUNCTION(credential_store_close);
    FUNCTION(credential_pwd_create);
    FUNCTION(credential_pwd_get_password);
    FUNCTION(credential_to_handle_string);
    FUNCTION(credential_from_handle_string);
    FUNCTION(credential_delete);
    FUNCTION(credential_release);
    FUNCTION(credential_util_free);

    template <typename T> void find(T &function, const char *name)
    {
        function = reinterpret_cast<T>(dlsym(file, name));
        if (!function && problem.isEmpty()) problem = QString(name) + " is missing";
    }

    Library()
    {
        // Never closed again, as it may have threads of its own
        file = dlopen("libcredential.so.1", RTLD_NOW);
        if (!file) {
            problem = "the library does not open";
            return;
        }
#define FIND(name) find(name, #name)
        FIND(credential_client_is_available);
        FIND(credential_client_initialize);
        FIND(credential_perimeter_store_open);
        FIND(credential_store_close);
        FIND(credential_pwd_create);
        FIND(credential_pwd_get_password);
        FIND(credential_to_handle_string);
        FIND(credential_from_handle_string);
        FIND(credential_delete);
        FIND(credential_release);
        FIND(credential_util_free);
#undef FIND
        if (!problem.isEmpty()) return;
        if (!credential_client_is_available()) {
            problem = "this phone has no Credential Manager";
            return;
        }
        // Not with a log buffer of its own (SLOG2_CREATE_BUFFER): builds 129 and 133 did that,
        // and crashed. It only prints which call failed, and no values.
        int code = credential_client_initialize(CREDENTIAL_LOG_TARGET_STDIO);
        if (code != 0) problem = failure("connecting", code);
    }

    static QString failure(const QString &what, int code)
    {
        return what + " failed, 0x" + QString::number((uint)code, 16);
    }

    QByteArray read(const QString &handle)
    {
        QByteArray value;
        credential_t *entry = 0;
        int code = credential_from_handle_string(handle.toLatin1().constData(), &entry);
        if (code != 0) {
            problem = failure("finding", code);
            return value;
        }
        char *text = 0;
        code = credential_pwd_get_password(entry, &text);
        if (code == 0 && text) value = QByteArray::fromHex(QByteArray(text));
        else problem = failure("reading", code);
        if (text) credential_util_free(text);
        credential_release(&entry);
        return value;
    }
};

// Written down before each part, to know which one it was if the app does not survive it
static void step(const QString &name)
{
    QSettings settings(COMPANY, NOTES);
    settings.setValue("step", name);
    settings.sync();
}

// One visit to the Credential Manager: read all of handles, then store or delete one
class Visit : public QThread
{
public:
    Visit()
    {
        // The usual size is small, and the library is large
        setStackSize(1024 * 1024);
    }

    QMap<int, QString> handles;     // to read
    QMap<int, QByteArray> found;
    QByteArray toStore;
    QString toStoreName;
    QString stored;                 // the handle of it, if it could be read back
    QStringList toDelete;           // handles
    QStringList problems;

protected:
    virtual void run()
    {
        step("connect");
        Library lib;
        if (!lib.problem.isEmpty()) {
            problems << lib.problem;
            return;
        }
        if (!handles.isEmpty()) step("read");
        foreach (int account, handles.keys()) {
            QByteArray value = lib.read(handles[account]);
            if (value.size() == (int)BackupCrypto::KEY_LENGTH) found[account] = value;
            else problems << "account " + QString::number(account) + ": " +
                             (lib.problem.isEmpty() ? QString("wrong size") : lib.problem);
        }
        if (!toStore.isEmpty()) {
            step("store");
            store(lib);
        }
        if (!toDelete.isEmpty()) step("delete");
        foreach (const QString &handle, toDelete) {
            credential_t *entry = 0;
            int code = lib.credential_from_handle_string(handle.toLatin1().constData(), &entry);
            if (code == 0) code = lib.credential_delete(entry);
            if (entry) lib.credential_release(&entry);
            if (code != 0) problems << Library::failure("deleting", code);
        }
        step("done");
    }

private:
    void store(Library &lib)
    {
        // The other parts of the store, which stay open while the phone is locked, refuse to
        // save anything for us
        credential_store_t *place = 0;
        int code = lib.credential_perimeter_store_open(CREDENTIAL_STORE_PERIMETER_TYPE_DEFAULT, &place);
        if (code != 0) {
            problems << Library::failure("opening", code);
            return;
        }
        credential_t *entry = 0;
        code = lib.credential_pwd_create(APP_ID, toStoreName.toLatin1().constData(), toStore.toHex().constData(),
                                         CREDENTIAL_OWNER_TYPE_APPLICATION, place, &entry);
        if (code != 0 || !entry) {
            problems << Library::failure("saving", code);
        } else {
            char *text = 0;
            code = lib.credential_to_handle_string(entry, &text);
            QString handle = code == 0 && text ? QString::fromLatin1(text) : QString();
            if (text) lib.credential_util_free(text);
            if (!handle.isEmpty() && lib.read(handle) == toStore) {
                stored = handle;
            } else {
                problems << "a new key could not be read back";
                lib.credential_delete(entry);
            }
            lib.credential_release(&entry);
        }
        lib.credential_store_close(&place);
    }
};

// One that did not answer in time. It can't be stopped, and nothing new is asked meanwhile.
static Visit *waitingFor = 0;

// Starts it without waiting. Returns false if that isn't possible, and deletes the visit then.
// asked is for when the user wants to try again: without the keys, the account can't be used at all.
static bool begin(Visit *visit, bool asked)
{
    QString version = bb::PackageInfo().version();
    QSettings settings(COMPANY, ENTRIES);
    if (waitingFor && waitingFor->isFinished()) {
        delete waitingFor;
        waitingFor = 0;
    }
    // If the app died in the middle of the last ones, it must not do so at every start. Once
    // can also be the phone's battery, or someone closing the app.
    if (settings.value("visiting").toBool()) {
        int crashes = settings.value("crashes").toInt() + 1;
        settings.setValue("visiting", false);
        // Other parts of the app start during a visit. If it was done, it wasn't the reason.
        const bool wasDone = QSettings(COMPANY, NOTES).value("step").toString() == "done";
        if (!wasDone) settings.setValue("crashes", crashes);
        if (!wasDone) note("the app ended during the last visit, at: " + QSettings(COMPANY, NOTES).value("step").toString() +
             ", " + QString::number(crashes) + " in a row");
        if (!wasDone && crashes >= MOST_CRASHES) {
            settings.setValue("avoid", version);
            note("this build, " + version + ", makes no more by itself");
        }
    }
    if (waitingFor || (!asked && settings.value("avoid").toString() == version)) {
        delete visit;
        return false;
    }
    step("start");
    settings.setValue("visiting", true);
    settings.sync();
    visit->start();
    return true;
}

// Waits for one that was started. Returns false if it didn't get done, and takes over the visit then.
static bool finish(Visit *visit)
{
    QSettings settings(COMPANY, ENTRIES);
    bool done = visit->wait(LONGEST_WAIT);
    settings.setValue("visiting", false);
    if (done) {
        settings.remove("crashes");
        settings.remove("avoid");
    }
    settings.sync();
    if (!done) {
        note("no answer");
        waitingFor = visit;
        return false;
    }
    foreach (const QString &problem, visit->problems)
        note(problem);
    return true;
}

static bool make(Visit *visit, bool asked = false)
{
    return begin(visit, asked) && finish(visit);
}

// ---------------------------------------------------------------------------

static QString entryName(int account) { return "entry_" + QString::number(account); }
// Builds 133 to 211 kept a copy of each key here, in case the Credential Manager fails. But it
// opened everything for whoever has our files. load() deletes it.
static QString spareName(int account) { return "spare_" + QString::number(account); }

// What builds 127 to 132 left from trying this out
static void cleanUpTest(Visit *visit)
{
    QSettings test(COMPANY, "keystore_test");
    if (!QFile::exists(test.fileName())) return;
    QString handle = test.value("handle").toString();
    if (!handle.isEmpty()) visit->toDelete << handle;
    test.clear();
    test.sync();
    QFile::remove(test.fileName());
    QFile::remove(QDir::homePath() + "/keystore_output.txt");
}

// The first visit, if prepare() started it and load() hasn't used it yet
static Visit *early = 0;

static void load(bool asked = false)
{
    loaded = true;
    QSettings settings(COMPANY, ENTRIES);
    Visit *started = early, *visit = started ? started : new Visit;
    early = 0;
    QMap<int, QByteArray> spares;
    foreach (const QString &name, settings.childKeys()) {
        if (name.startsWith("spare_"))
            spares[name.mid(6).toInt()] = QByteArray::fromHex(settings.value(name).toString().toLatin1());
        else if (!started && name.startsWith("entry_") && !keys.contains(name.mid(6).toInt()))
            visit->handles[name.mid(6).toInt()] = settings.value(name).toString();
    }
    QList<int> wanted = visit->handles.keys();
    if (!started) cleanUpTest(visit);
    if (!started && wanted.isEmpty() && visit->toDelete.isEmpty()) {
        delete visit;
        return;
    }
    QElapsedTimer time;
    time.start();
    bool made = started ? finish(visit) : make(visit, asked);
    LogFile::write("Timing: waited for the key store for " + QString::number(time.elapsed()) + " ms");
    if (made) {
        foreach (int account, visit->found.keys())
            keys[account] = visit->found[account];
        delete visit;
    }
    foreach (int account, wanted) {
        bool hasSpare = spares[account].size() == (int)BackupCrypto::KEY_LENGTH;
        if (!keys.contains(account)) {
            if (hasSpare) keys[account] = spares[account];
            note("account " + QString::number(account) + ": NOT READ, " +
                 (hasSpare ? "using the spare key" : "and there is no spare key"));
        } else if (hasSpare && keys[account] != spares[account]) {
            // The spare one was stored together with the first locking, so it is right
            keys[account] = spares[account];
            note("account " + QString::number(account) + ": WRONG KEY, using the spare key");
        } else {
            note("account " + QString::number(account) + ": read, version " + bb::PackageInfo().version());
            // Only now, as the real one was just read and is the same. In the other two cases, the
            // spare one is all there is.
            if (hasSpare) {
                settings.remove(spareName(account));
                settings.sync();
                note("account " + QString::number(account) + ": deleted the spare key");
            }
        }
    }
}

void KeyStore::prepare()
{
    if (loaded || early) return;
    QSettings settings(COMPANY, ENTRIES);
    Visit *visit = new Visit;
    foreach (const QString &name, settings.childKeys())
        if (name.startsWith("entry_")) visit->handles[name.mid(6).toInt()] = settings.value(name).toString();
    if (visit->handles.isEmpty()) delete visit;
    else if (begin(visit, false)) early = visit;
    // Otherwise load() tries again, and notes the reason
}

QByteArray KeyStore::key(int account)
{
    if (!loaded) load();
    return keys.value(account);
}

void KeyStore::forget()
{
    keys.clear();
    loaded = false;
}

bool KeyStore::exists(int account)
{
    return QSettings(COMPANY, ENTRIES).contains(entryName(account));
}

QByteArray KeyStore::create(int account)
{
    if (!loaded) load();
    if (exists(account)) return keys.value(account); // never over one that locks something

    std::string random;
    if (!BackupCrypto::secureRandom(BackupCrypto::KEY_LENGTH, random)) return QByteArray();

    // Try the locking itself, before anything depends on it
    std::string locked = BackupCrypto::lock(random, "a test"), opened;
    std::string changed = locked, other = random;
    if (!changed.empty()) changed[3] = changed[3] == 'A' ? 'B' : 'A';
    other[0] ^= 1;
    if (!BackupCrypto::unlock(random, locked, opened) || opened != "a test" ||
        BackupCrypto::unlock(random, changed, opened) || BackupCrypto::unlock(other, locked, opened)) {
        note("the locking itself does not work, so nothing is locked");
        return QByteArray();
    }

    Visit *visit = new Visit;
    visit->toStore = QByteArray(random.data(), random.size());
    visit->toStoreName = "account " + QString::number(account);
    QByteArray value = visit->toStore;
    if (!make(visit)) return QByteArray();
    QString handle = visit->stored;
    delete visit;
    if (handle.isEmpty()) return QByteArray();

    QSettings settings(COMPANY, ENTRIES);
    settings.setValue(entryName(account), handle);
    settings.sync();
    if (settings.status() != QSettings::NoError) {
        note("where to find the key could not be saved, so nothing is locked");
        settings.remove(entryName(account));
        return QByteArray();
    }
    keys[account] = value;
    note("account " + QString::number(account) + ": made a key");
    return value;
}

void KeyStore::remove(int account)
{
    if (!exists(account)) return;
    if (early) load(); // only one visit at a time
    QSettings settings(COMPANY, ENTRIES);
    Visit *visit = new Visit;
    visit->toDelete << settings.value(entryName(account)).toString();
    settings.remove(entryName(account));
    settings.remove(spareName(account));
    settings.sync();
    keys.remove(account);
    if (make(visit)) delete visit;
    note("account " + QString::number(account) + ": deleted its key");
}

void KeyStore::retry()
{
    if (early) load();
    load(true); // only looks for those that are missing
}

bool KeyStore::startLocking()
{
    QString version = bb::PackageInfo().version();
    QSettings settings(COMPANY, ENTRIES);
    if (settings.value("locking").toBool()) {
        settings.setValue("locking", false);
        settings.setValue("avoidLocking", version);
        note("the app ended while locking the encryption keys, so build " + version + " leaves them as they are");
    }
    if (settings.value("avoidLocking").toString() == version) return false;
    settings.setValue("locking", true);
    settings.sync();
    return true;
}

void KeyStore::finishLocking()
{
    QSettings settings(COMPANY, ENTRIES);
    settings.setValue("locking", false);
    settings.sync();
}

QStringList KeyStore::takeNotes()
{
    QStringList lines = newNotes;
    newNotes.clear();
    return lines;
}

QStringList KeyStore::history()
{
    return QSettings(COMPANY, NOTES).value("history").toStringList();
}
