#include "Tls.hpp"
#include "LogFile.hpp"

#include <QMutex>
#include <QMutexLocker>
#include <QSet>
#include <dlfcn.h>
#include <openssl/ssl.h>

// What the SDK's OpenSSL 1.0.1 doesn't know yet
static const unsigned long NO_TLS_1_3 = 0x20000000UL;
static const int SET_NEWEST = 124; // SSL_CTRL_SET_MAX_PROTO_VERSION

typedef unsigned long (*ClearOptions)(SSL *, unsigned long);
static ClearOptions clearOptions = 0;
static bool newer = false;
static QMutex *mutex = 0;
static QSet<QString> *logged = 0;
static int connections = 0;

// Qt's connections have a thread of their own
static void onProgress(const SSL *ssl, int where, int)
{
    if (!(where & SSL_CB_HANDSHAKE_DONE)) return;
    const char *server = SSL_get_servername(ssl, TLSEXT_NAMETYPE_host_name);
    if (!server) return; // a call
    const QString line = QString::fromLatin1(server) + " uses " + QString::fromLatin1(SSL_get_version(ssl));
    {
        QMutexLocker lock(mutex);
        connections++;
        if (logged->contains(line)) return;
        logged->insert(line);
    }
    LogFile::write("TLS: " + line);
}

// OpenSSL calls this for every new connection, after giving it its settings. Qt 4.8 has no
// setting for the newer versions, but it uses the same library.
static int onNew(void *connection, void *, CRYPTO_EX_DATA *, int, long, void *)
{
    SSL *ssl = static_cast<SSL *>(connection);
    const unsigned long off = SSL_OP_NO_TLSv1_1 | SSL_OP_NO_TLSv1_2 | (newer ? NO_TLS_1_3 : 0);
    // Since OpenSSL 1.1 this is a function, and SSL_ctrl() ignores it
    if (clearOptions) clearOptions(ssl, off);
    else SSL_ctrl(ssl, 77 /* SSL_CTRL_CLEAR_OPTIONS */, off, 0);
    if (newer) SSL_ctrl(ssl, SET_NEWEST, 0, 0); // no limit
    SSL_set_info_callback(ssl, onProgress);
    return 1;
}

void Tls::prepare()
{
    if (mutex) return;
    mutex  = new QMutex;
    logged = new QSet<QString>;
    SSL_library_init();
    clearOptions = reinterpret_cast<ClearOptions>(dlsym(RTLD_DEFAULT, "SSL_clear_options"));
    // The library that is really loaded, as Trellis may be installed but not active
    newer = SSLeay() >= 0x10101000L;
    // OpenSSL 3 calls onNew() too early, which would crash. It has 1.2 and 1.3 on by itself.
    if (SSLeay() < 0x30000000L) SSL_get_ex_new_index(0, 0, reinterpret_cast<CRYPTO_EX_new *>(onNew), 0, 0);
    LogFile::write(state());
}

bool Tls::has13() { return newer; }

QString Tls::state()
{
    if (!mutex) return "TLS: not set up";
    QMutexLocker lock(mutex);
    return "TLS: " + QString::fromLatin1(SSLeay_version(SSLEAY_VERSION)) +
           (newer ? ", as with Trellis, so up to 1.3. " : ", the phone's own, so up to 1.2. ") +
           QString::number(connections) + " connections";
}
