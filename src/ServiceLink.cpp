#include "ServiceLink.hpp"
#include "AppId.hpp"
#include "LogFile.hpp"
#include "Turn.hpp"

#include <QSettings>
#include <bb/system/InvokeRequest>
#include <bb/system/InvokeTargetReply>

using namespace bb::system;

ServiceLink::ServiceLink(QObject *parent)
    : QObject(parent), mTries(0), mStarted(false)
{
    mTimer.setSingleShot(true);
    connect(&mTimer, SIGNAL(timeout()), this, SLOT(connectNow()));
    connect(&mSocket, SIGNAL(connected()), this, SLOT(onConnected()));
    connect(&mSocket, SIGNAL(disconnected()), this, SLOT(onGone()));
    connect(&mSocket, SIGNAL(error(QAbstractSocket::SocketError)), this, SLOT(onGone()));
    if (enabled()) mTimer.start(4000); // once the chats are there
}

bool ServiceLink::enabled()
{
    return QSettings(APP_ID, "accounts").value("whenClosed", true).toBool();
}

void ServiceLink::setEnabled(bool enabled)
{
    QSettings settings(APP_ID, "accounts");
    settings.setValue("whenClosed", enabled);
    settings.sync();
    mTries = 0;
    if (enabled) connectNow();
    else mTimer.stop(); // it stays connected, and opens nothing after that
}

// Starts it if it doesn't run, and does nothing otherwise
void ServiceLink::connectNow()
{
    if (mSocket.state() != QAbstractSocket::UnconnectedState) return;
    quint16 port = 0;
    QByteArray secret;
    qint64 process = 0;
    // The first time, it may run already. If not, it has to be started first.
    const bool started = mStarted;
    mStarted = false;
    if ((mTries > 0 && !started) || !Turn::readAddress(port, secret, process)) {
        InvokeRequest request;
        request.setTarget(APP_ID ".service");
        request.setAction(APP_ID ".START");
        InvokeTargetReply *reply = mInvokes.invoke(request);
        if (reply) {
            reply->setParent(this);
            connect(reply, SIGNAL(finished()), this, SLOT(onReply()));
            return;
        }
        mProblem = "no reply";
        tryAgain();
        return;
    }
    mSocket.connectToHost("127.0.0.1", port);
}

void ServiceLink::onReply()
{
    InvokeTargetReply *reply = qobject_cast<InvokeTargetReply *>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (reply->error() != InvokeReplyError::None) {
        // Also while the app is minimised: it may not start anything then
        mProblem = "error " + QString::number(int(reply->error()));
        emit message("The background program could not be started, " + mProblem);
        tryAgain();
        return;
    }
    mProblem.clear();
    mStarted = true;
    mTimer.start(2500);
}

void ServiceLink::onConnected()
{
    quint16 port = 0;
    QByteArray secret;
    qint64 process = 0;
    if (!Turn::readAddress(port, secret, process)) {
        mSocket.abort();
        return;
    }
    mTries = 0;
    mSocket.write(secret + "\n");
    emit message("Connected to the background program");
}

void ServiceLink::onGone()
{
    if (mTimer.isActive() || !enabled()) return;
    tryAgain();
}

// Less and less often, as this uses the battery too
void ServiceLink::tryAgain()
{
    static const int waits[] = { 3, 5, 15, 60, 300 }; // seconds
    mTimer.start(waits[qMin(mTries++, 4)] * 1000);
}

QString ServiceLink::status() const
{
    if (!enabled()) return "Turned off";
    QString text = mSocket.state() == QAbstractSocket::ConnectedState ? QString("Running, and waits until the app is closed")
                 : "NOT running" + (mProblem.isEmpty() ? QString() : ": " + mProblem);
    // What it did last
    const QStringList lines = QString::fromUtf8(LogFile::readOther("pingberry-service.log")).split('\n', QString::SkipEmptyParts);
    foreach (const QString &line, lines.mid(qMax(0, lines.size() - 12)))
        text += "\n" + line.left(160);
    return text;
}
