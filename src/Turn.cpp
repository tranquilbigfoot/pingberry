#include "Turn.hpp"
#include "LogFile.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QTcpSocket>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static QString lockPath()    { return QDir::homePath() + "/pingberry.turn"; }
static QString addressPath() { return QDir::homePath() + "/pingberry.service"; }

// Closing any handle of the file gives up the lock, so there is only this one
static int sFile = -1;
static bool sMine = false;

static struct flock wholeFile(short type)
{
    struct flock lock;
    memset(&lock, 0, sizeof lock);
    lock.l_type = type;
    lock.l_whence = SEEK_SET;
    return lock;
}

Turn::Result Turn::take()
{
    if (sMine) return Mine;
    if (sFile < 0) {
        sFile = open(QFile::encodeName(lockPath()).constData(), O_RDWR | O_CREAT, 0600);
        if (sFile < 0) return Unknown;
        fcntl(sFile, F_SETFD, FD_CLOEXEC);
    }
    struct flock lock = wholeFile(F_WRLCK);
    if (fcntl(sFile, F_SETLK, &lock) == 0) {
        sMine = true;
        return Mine;
    }
    return errno == EACCES || errno == EAGAIN ? Taken : Unknown;
}

void Turn::give()
{
    if (!sMine) return;
    struct flock lock = wholeFile(F_UNLCK);
    fcntl(sFile, F_SETLK, &lock);
    sMine = false;
}

static qint64 holder()
{
    struct flock lock = wholeFile(F_WRLCK);
    if (sFile < 0 || fcntl(sFile, F_GETLK, &lock) != 0 || lock.l_type == F_UNLCK) return 0;
    return lock.l_pid;
}

bool Turn::readAddress(quint16 &port, QByteArray &secret, qint64 &process)
{
    QFile file(addressPath());
    if (!file.open(QIODevice::ReadOnly)) return false;
    const QList<QByteArray> parts = file.readAll().trimmed().split(' ');
    if (parts.size() != 3 || parts[1].size() < 32) return false;
    port    = parts[0].toUShort();
    secret  = parts[1];
    process = parts[2].toLongLong();
    return port > 0;
}

// Only for this app: others on the phone could connect too
bool Turn::writeAddress(quint16 port, const QByteArray &secret)
{
    const QByteArray path = QFile::encodeName(addressPath()), part = path + ".part";
    const QByteArray text = QByteArray::number(port) + " " + secret + " " + QByteArray::number(qint64(getpid())) + "\n";
    ::unlink(part.constData());
    int file = open(part.constData(), O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (file < 0) return false;
    bool ok = ::write(file, text.constData(), text.size()) == text.size();
    ok = ::close(file) == 0 && ok;
    return ok && ::rename(part.constData(), path.constData()) == 0;
}

Turn::Result Turn::waitFor(int mostMs, int answerMs)
{
    QElapsedTimer time;
    time.start();
    Result result = take();
    if (result != Taken) return result;

    quint16 port = 0;
    QByteArray secret;
    qint64 process = 0;
    const bool known = readAddress(port, secret, process);
    QTcpSocket socket;
    bool asked = false, ended = false;
    while (time.elapsed() < mostMs) {
        if (known && !asked && time.elapsed() < answerMs) {
            socket.abort();
            socket.connectToHost("127.0.0.1", port);
            if (socket.waitForConnected(500)) {
                socket.write(secret + "\n");
                asked = socket.waitForBytesWritten(500);
            }
        }
        // Its answer, or a moment
        if (asked && socket.state() == QAbstractSocket::ConnectedState) socket.waitForReadyRead(100);
        else usleep(50 * 1000);
        socket.readAll();

        result = take();
        if (result != Taken) {
            LogFile::write("Timing: the background program let go after " + QString::number(time.elapsed()) + " ms");
            return result;
        }
        // Stuck. Only if it is certainly that program, and not this app that is still closing.
        if (known && !ended && time.elapsed() >= answerMs && process > 1 && holder() == process) {
            ended = true;
            LogFile::write("The background program doesn't answer, so it is ended");
            ::kill(pid_t(process), SIGKILL);
        }
    }
    LogFile::write("WARNING: the accounts are still in use by process " + QString::number(holder()));
    return Taken;
}

// ---------------------------------------------------------------------------

TurnKeeper::TurnKeeper(QObject *parent)
    : QObject(parent), mTries(0), mMine(false)
{
    mRetry.setSingleShot(true);
    connect(&mRetry, SIGNAL(timeout()), this, SLOT(tryNow()));
    connect(&mServer, SIGNAL(newConnection()), this, SLOT(onConnection()));
}

TurnKeeper::~TurnKeeper()
{
    if (mMine) Turn::give();
}

bool TurnKeeper::start()
{
    QFile random("/dev/urandom");
    if (random.open(QIODevice::ReadOnly | QIODevice::Unbuffered)) mSecret = random.read(24).toHex();
    if (mSecret.size() != 48 || !mServer.listen(QHostAddress::LocalHost, 0) ||
        !Turn::writeAddress(mServer.serverPort(), mSecret)) {
        emit message("The app could not reach us, so nothing is opened");
        return false;
    }
    tryNow();
    return true;
}

void TurnKeeper::giveBack()
{
    mRetry.stop();
    if (!mMine) return;
    mMine = false;
    Turn::give();
}

void TurnKeeper::tryNow()
{
    if (mMine || mSockets.values().contains(true)) return; // the app is there
    Turn::Result result = Turn::take();
    if (result == Turn::Mine) {
        mTries = 0;
        mMine = true;
        emit taken();
        return;
    }
    if (result == Turn::Unknown) {
        emit message(QString("The accounts can't be locked, so nothing is opened: ") + strerror(errno));
        return;
    }
    // The app is closing, or didn't connect yet
    static const int waits[] = { 1, 1, 2, 5, 15, 60 }; // seconds
    mRetry.start(waits[qMin(mTries++, 5)] * 1000);
}

void TurnKeeper::onConnection()
{
    while (QTcpSocket *socket = mServer.nextPendingConnection()) {
        if (mSockets.size() >= 8) { // not us
            socket->abort();
            socket->deleteLater();
            continue;
        }
        mSockets[socket] = false;
        connect(socket, SIGNAL(readyRead()), this, SLOT(onData()));
        connect(socket, SIGNAL(disconnected()), this, SLOT(onGone()));
        // The app may have been quicker than the signals
        if (socket->bytesAvailable() > 0) QMetaObject::invokeMethod(socket, "readyRead", Qt::QueuedConnection);
    }
}

void TurnKeeper::onData()
{
    QTcpSocket *socket = qobject_cast<QTcpSocket *>(sender());
    if (!socket || !mSockets.contains(socket)) return;
    if (mSockets.value(socket)) {
        socket->readAll();
        return;
    }
    if (!socket->canReadLine() && socket->bytesAvailable() < 100) return;
    if (socket->readLine(100).trimmed() != mSecret) {
        socket->abort();
        return;
    }
    mSockets[socket] = true;
    mRetry.stop();
    if (mMine) {
        emit giveUp();
        mMine = false;
        Turn::give();
    }
    socket->write("free\n");
}

void TurnKeeper::onGone()
{
    QTcpSocket *socket = qobject_cast<QTcpSocket *>(sender());
    if (!socket) return;
    bool app = mSockets.take(socket);
    socket->deleteLater();
    if (!app || mMine) return;
    mTries = 0;
    mRetry.start(1000);
}
