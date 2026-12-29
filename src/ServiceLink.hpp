#ifndef SERVICELINK_HPP
#define SERVICELINK_HPP

#include <QObject>
#include <QString>
#include <QTcpSocket>
#include <QTimer>
#include <bb/system/InvokeManager>

// The app's side of the background program, which receives messages while the app is closed.
// Starts it, and stays connected, so that it knows when the app is gone. See Turn.
class ServiceLink : public QObject
{
    Q_OBJECT
public:
    explicit ServiceLink(QObject *parent = 0);
    // Whether the user wants it. The program reads it when the app closes.
    static bool enabled();
    void setEnabled(bool enabled);
    // For the page about the Hub
    QString status() const;

signals:
    void message(const QString &text);

private slots:
    void onReply();
    void connectNow();
    void onConnected();
    void onGone();

private:
    void tryAgain();

    bb::system::InvokeManager mInvokes;
    QTcpSocket mSocket;
    QTimer mTimer;
    int mTries;
    bool mStarted;          // just now, so it should be there
    QString mProblem;
};

#endif
