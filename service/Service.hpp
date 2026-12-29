#ifndef SERVICE_HPP
#define SERVICE_HPP

#include "NetworkWatch.hpp"
#include "Turn.hpp"

#include <QHash>
#include <QList>
#include <QMap>
#include <QObject>
#include <QTimer>
#include <QVariantMap>
#include <bb/system/InvokeManager>
#include <bb/system/InvokeRequest>

class HubConnection;
class HubTab;
class MatrixApi;

// Receives messages while the app is closed, with the same code as the app for the accounts
// that are not in use there. Tells of new ones in the Hub, which is the only thing that also
// works without the app. While the app runs, it does nothing at all.
class Service : public QObject
{
    Q_OBJECT
public:
    explicit Service(QObject *parent = 0);

private slots:
    void onStarted();
    void onTaken();
    void onGiveUp();
    void openNext();
    void onNetworkChanged(bool online);
    void onMessages(const QString &roomId, const QString &title, const QString &text);
    void onCallEvent(const QString &roomId, const QString &sender, const QString &type,
                     const QVariantMap &content, double age, bool encrypted);
    void onRoomCallEvent(const QString &roomId, const QString &sender, const QString &type,
                         const QVariantMap &content, double age, const QString &eventId);
    void onMemory();
    void addToLog(const QString &text);

private:
    struct Account {
        MatrixApi *api;
        HubTab *hubTab;
    };
    void close(int number);
    HubTab *tabOf(QObject *api) const;

    bb::system::InvokeManager mInvokes; // the phone starts us with it
    TurnKeeper mTurn;
    NetworkWatch mNetwork;
    HubConnection *mHub;
    QMap<int, Account> mOpen;
    QList<int> mWaiting;                // to be opened
    QTimer mNext, mMemory;
    QHash<QString, QString> mCalls;     // that ring: ID -> chat
};

#endif
