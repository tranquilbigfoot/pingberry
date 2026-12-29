#include "ServerTest.hpp"
#include "LogFile.hpp"

#include <QHostAddress>
#include <QNetworkInterface>
#include <QStringList>

ServerTest::ServerTest(int account, const QString &server, QObject *parent)
    : QObject(parent), mAccount(account), mDone(false)
{
    const QUrl url(server);
    connect(&mSocket, SIGNAL(hostFound()), this, SLOT(onFound()));
    connect(&mSocket, SIGNAL(connected()), this, SLOT(onConnected()));
    connect(&mSocket, SIGNAL(error(QAbstractSocket::SocketError)), this, SLOT(onError()));
    connect(&mLimit, SIGNAL(timeout()), this, SLOT(onTooLate()));
    mLimit.setSingleShot(true);
    mLimit.start(15000);
    mTime.start();
    mSocket.connectToHost(url.host(), quint16(url.port(url.scheme() == "http" ? 80 : 443)));
}

void ServerTest::onFound() { mFound = "name found after " + QString::number(mTime.elapsed()) + " ms, "; }

void ServerTest::onConnected()
{
    done("connected to " + mSocket.peerAddress().toString() + " from " + mSocket.localAddress().toString());
}

void ServerTest::onError() { done("failed: " + mSocket.errorString()); }

void ServerTest::onTooLate() { done(mFound.isEmpty() ? "the name was not found in time" : "no connection in time"); }

void ServerTest::done(const QString &result)
{
    if (mDone) return;
    mDone = true;
    mLimit.stop();
    QStringList own;
    foreach (const QNetworkInterface &i, QNetworkInterface::allInterfaces())
        foreach (const QNetworkAddressEntry &a, i.addressEntries())
            if (a.ip().protocol() == QAbstractSocket::IPv4Protocol && a.ip() != QHostAddress(QHostAddress::LocalHost))
                own << i.name() + " " + a.ip().toString();
    LogFile::write("(account " + QString::number(mAccount) + ") Server test: " + mFound + result + ", after " +
                   QString::number(mTime.elapsed()) + " ms. The phone's addresses: " + own.join(", "));
    deleteLater();
}
