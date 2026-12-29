#ifndef SERVERTEST_HPP
#define SERVERTEST_HPP

#include <QElapsedTimer>
#include <QObject>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>

// Connects to a server once and writes to the log how that went, as a request that gets no
// answer doesn't say why. Deletes itself.
class ServerTest : public QObject
{
    Q_OBJECT
public:
    ServerTest(int account, const QString &server, QObject *parent);

private slots:
    void onFound();
    void onConnected();
    void onError();
    void onTooLate();

private:
    void done(const QString &result);

    int           mAccount;
    QString       mFound;
    QTcpSocket    mSocket;
    QTimer        mLimit;
    QElapsedTimer mTime;
    bool          mDone;
};

#endif
