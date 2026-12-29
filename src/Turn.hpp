#ifndef TURN_HPP
#define TURN_HPP

#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QString>
#include <QTcpServer>
#include <QTimer>

class QTcpSocket;

// Whose turn it is to use the accounts: the app's, or that of the background program. Never
// both, as each would change the encryption keys without the other knowing, and messages could
// not be read any more.
//
// The turn is a lock on a file, which the system takes back when a program ends, however it
// ends. Nobody opens an account without it.
namespace Turn
{
    enum Result { Mine, Taken, Unknown }; // Unknown: the phone can't lock files
    Result take();
    void give();

    // For the app when it starts: takes the turn, and has the background program let go first if
    // needed. One that doesn't answer is ended. Blocks for at most this long.
    Result waitFor(int mostMs, int answerMs = 10000);

    // How to reach the background program: port, secret and process number. False if unknown.
    bool readAddress(quint16 &port, QByteArray &secret, qint64 &process);
    bool writeAddress(quint16 port, const QByteArray &secret);
}

// The side of the background program. It has the turn whenever the app is closed. The app stays
// connected as long as it runs, so no one has to look every now and then.
class TurnKeeper : public QObject
{
    Q_OBJECT
public:
    explicit TurnKeeper(QObject *parent = 0);
    virtual ~TurnKeeper();
    bool start();
    bool mine() const { return mMine; }
    // Not needed now. Until the app was opened and closed again.
    void giveBack();

signals:
    void taken();
    // Everything has to be closed when this returns
    void giveUp();
    void message(const QString &text);

private slots:
    void onConnection();
    void onData();
    void onGone();
    void tryNow();

private:
    QTcpServer mServer;
    QByteArray mSecret;
    QHash<QTcpSocket *, bool> mSockets; // true once it said the secret
    QTimer mRetry;
    int mTries;
    bool mMine;
};

#endif
