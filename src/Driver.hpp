#ifndef DRIVER_HPP
#define DRIVER_HPP

// Only in builds for the simulator, see MatrixClient.pro: runs JavaScript in main.qml that
// comes over the network, for tests and screenshots. tools/sim.js is the other side. It must
// never be in a build for the phone, as it lets anyone on the network control the app.
#if defined(PINGBERRY_DRIVER) && !defined(__arm__)

#include <dlfcn.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <ucontext.h>
#include <screen/screen.h>
#include <bb/cascades/Application>
#include <bb/cascades/Window>
#include <bb/system/LocaleHandler>
#include <bb/system/LocaleType>
#include <QFile>
#include <QObject>
#include <QStringList>
#include <QTcpServer>
#include <QTcpSocket>
#include <QtDeclarative/QDeclarativeContext>
#include <QtDeclarative/QDeclarativeError>
#include <QtDeclarative/QDeclarativeExpression>
#include <QtDeclarative/qdeclarative.h>

// If the app crashes, this goes to its output, logs/log in its folder: what looks like
// addresses of code on the stack, as library + offset, for ntox86-addr2line
inline void driverCrashPlace(unsigned int address)
{
    Dl_info info;
    memset(&info, 0, sizeof info);
    if (dladdr((void *)address, &info) && info.dli_fname) {
        const char *name = strrchr(info.dli_fname, '/');
        fprintf(stderr, "CRASH %s + 0x%x %s\n", name ? name + 1 : info.dli_fname, address - (unsigned int)info.dli_fbase,
                info.dli_sname ? info.dli_sname : "");
    }
}

inline void driverCrash(int number, siginfo_t *info, void *context)
{
    signal(number, SIG_DFL);
    fprintf(stderr, "CRASH signal %d address %p\n", number, info ? info->si_addr : 0);
    const X86_CPU_REGISTERS &cpu = ((ucontext_t *)context)->uc_mcontext.cpu;
    driverCrashPlace(cpu.eip);
    const unsigned int *stack = (const unsigned int *)cpu.esp;
    for (int i = 0; i < 400; i++) driverCrashPlace(stack[i]);
    fflush(stderr);
    raise(number);
}

// The language of the simulator can only be changed by hand in its Settings. "language de"
// has the app start in another one from the next time on, "language" ends that again.
inline QString driverLanguage()
{
    QFile file("data/sim-language");
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

class Driver : public QObject
{
    Q_OBJECT
public:
    Driver(QObject *root, QObject *parent) : QObject(parent), mRoot(root)
    {
        struct sigaction action;
        memset(&action, 0, sizeof action);
        action.sa_sigaction = driverCrash;
        action.sa_flags = SA_SIGINFO;
        sigaction(SIGSEGV, &action, 0);
        sigaction(SIGBUS, &action, 0);
        sigaction(SIGABRT, &action, 0);
        connect(&mServer, SIGNAL(newConnection()), this, SLOT(onConnection()));
        mServer.listen(QHostAddress::Any, 5599);
    }

private slots:
    void onConnection()
    {
        while (QTcpSocket *socket = mServer.nextPendingConnection()) {
            connect(socket, SIGNAL(readyRead()), this, SLOT(onData()));
            connect(socket, SIGNAL(disconnected()), socket, SLOT(deleteLater()));
        }
    }

    // One line is one expression
    void onData()
    {
        QTcpSocket *socket = qobject_cast<QTcpSocket*>(sender());
        while (socket && socket->canReadLine()) {
            QString code = QString::fromUtf8(socket->readLine()).trimmed();
            if (code == "shot") {
                socket->write(picture() + "\n");
                continue;
            }
            if (code.section(' ', 0, 0) == "language") {
                QFile file("data/sim-language");
                file.remove();
                if (code.contains(' ') && file.open(QIODevice::WriteOnly)) file.write(code.section(' ', 1).toUtf8());
                file.close();
                socket->write("the phone has " + bb::system::LocaleHandler(bb::system::LocaleType::Messages).locale().name().toUtf8() + ", next start: " +
                              (driverLanguage().isEmpty() ? QByteArray("the same") : driverLanguage().toUtf8()) + "\n");
                continue;
            }
            QDeclarativeExpression expression(qmlContext(mRoot), mRoot, code);
            QVariant result = expression.evaluate();
            QString answer = expression.hasError() ? "error: " + expression.error().toString()
                           : result.type() == QVariant::StringList || result.type() == QVariant::List
                           ? result.toStringList().join(", ") : result.toString();
            socket->write(answer.replace('\n', ' ').toUtf8() + "\n");
        }
    }

private:
    // What our window shows: "shot width height " and the packed pixels, red, green and blue
    static QByteArray picture()
    {
        screen_window_t window = bb::cascades::Application::instance()->mainWindow()->handle();
        screen_context_t context = 0;
        screen_pixmap_t pixmap = 0;
        screen_buffer_t buffer = 0;
        int usage = SCREEN_USAGE_READ | SCREEN_USAGE_WRITE | SCREEN_USAGE_NATIVE, format = SCREEN_FORMAT_RGBX8888;
        int size[2] = { 0, 0 }, stride = 0;
        void *pointer = 0;
        QByteArray result = "error: no picture";
        if (screen_get_window_property_iv(window, SCREEN_PROPERTY_SIZE, size) == 0 &&
            screen_create_context(&context, SCREEN_APPLICATION_CONTEXT) == 0 &&
            screen_create_pixmap(&pixmap, context) == 0 &&
            screen_set_pixmap_property_iv(pixmap, SCREEN_PROPERTY_USAGE, &usage) == 0 &&
            screen_set_pixmap_property_iv(pixmap, SCREEN_PROPERTY_FORMAT, &format) == 0 &&
            screen_set_pixmap_property_iv(pixmap, SCREEN_PROPERTY_BUFFER_SIZE, size) == 0 &&
            screen_create_pixmap_buffer(pixmap) == 0 &&
            screen_get_pixmap_property_pv(pixmap, SCREEN_PROPERTY_RENDER_BUFFERS, (void**)&buffer) == 0 &&
            screen_get_buffer_property_pv(buffer, SCREEN_PROPERTY_POINTER, &pointer) == 0 &&
            screen_get_buffer_property_iv(buffer, SCREEN_PROPERTY_STRIDE, &stride) == 0 && pointer &&
            screen_read_window(window, buffer, 0, 0, 0) == 0) {
            QByteArray pixels(size[0] * size[1] * 3, 0);
            char *to = pixels.data();
            for (int y = 0; y < size[1]; y++) {
                const char *from = (const char*)pointer + y * stride;
                for (int x = 0; x < size[0]; x++, from += 4, to += 3) {
                    to[0] = from[2]; // Screen has them as blue, green, red
                    to[1] = from[1];
                    to[2] = from[0];
                }
            }
            result = "shot " + QByteArray::number(size[0]) + " " + QByteArray::number(size[1]) + " " + qCompress(pixels, 3).toBase64();
        }
        if (pixmap) screen_destroy_pixmap(pixmap);
        if (context) screen_destroy_context(context);
        return result;
    }

    QObject *mRoot;
    QTcpServer mServer;
};

#endif
#endif
