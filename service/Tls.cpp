// A program without a screen starts with TLS 1.1 and 1.2 turned off, and today's servers want
// nothing older. Qt 4.8 has no setting for it. But it looks up each function of OpenSSL with
// QLibrary::resolve(), and the one below is found before Qt's own. It hands Qt an SSL_new()
// that turns them on for each connection.
#include "Tls.hpp"

#include <QByteArray>
#include <QLibrary>
#include <dlfcn.h>
#include <openssl/ssl.h>

typedef void *(*Resolve)(QLibrary *, const char *);
static SSL *(*realNew)(SSL_CTX *) = 0;
static long (*realControl)(SSL *, int, long, void *) = 0;
static int connections = 0;

static SSL *newConnection(SSL_CTX *context)
{
    SSL *ssl = realNew(context);
    if (ssl) realControl(ssl, SSL_CTRL_CLEAR_OPTIONS, SSL_OP_NO_TLSv1_1 | SSL_OP_NO_TLSv1_2, 0);
    connections++;
    return ssl;
}

static Resolve qtsOwn()
{
    static Resolve found = 0;
    if (found) return found;
    void *core = dlopen("libQtCore.so.4", RTLD_NOW); // it is loaded already
    if (core) found = reinterpret_cast<Resolve>(dlsym(core, "_ZN8QLibrary7resolveEPKc"));
    return found;
}

void *QLibrary::resolve(const char *symbol)
{
    Resolve own = qtsOwn();
    void *function = own ? own(this, symbol) : 0;
    if (!function || qstrcmp(symbol, "SSL_new") != 0) return function;
    realNew     = reinterpret_cast<SSL *(*)(SSL_CTX *)>(function);
    realControl = reinterpret_cast<long (*)(SSL *, int, long, void *)>(own(this, "SSL_ctrl"));
    return realControl ? reinterpret_cast<void *>(newConnection) : function;
}

QString Tls::state()
{
    return !qtsOwn() ? QString("TLS: Qt's own function was not found") : !realControl ? QString("TLS: not set up")
         : "TLS 1.2 is on, " + QString::number(connections) + " connections";
}
