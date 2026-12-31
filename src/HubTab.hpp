#ifndef HUBTAB_HPP
#define HUBTAB_HPP

#include <QHash>
#include <QMap>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QThread>
#include <QTimer>
#include <QVariantMap>

class MatrixApi;

// Talks to the BlackBerry Hub. Every call waits for the Hub's answer, so this
// lives in its own thread; use it through signals only.
class HubWorker : public QObject
{
    Q_OBJECT
public:
    HubWorker();
    virtual ~HubWorker();

public slots:
    // known: the users of all our accounts. The tabs of others are removed.
    // account is our own number for it, here and below.
    void openAccount(int account, const QString &userId, const QStringList &known);
    // item: account, roomId, name, text, time, unread, total, direct, alert and mark, which
    // comes back when the item is tapped. With alert, the Hub makes the phone's sound, LED and
    // preview for it.
    void updateItem(const QVariantMap &item);
    void removeItem(int account, const QString &roomId);
    void removeAccount(int account);
    // Until the next account is opened. The app does it itself meanwhile.
    void letGo();

signals:
    // The Hub tab is there. Without this signal it isn't, and message says why.
    void ready();
    void opened(const QString &userId, qlonglong id);
    void message(const QString &text);
    // An item with alert didn't get to the Hub
    void alertFailed(const QVariantMap &item);

private:
    bool connectToHub();
    void disconnectFromHub();
    bool failed(const QString &what, int code);
    qint64 findAccount(const QString &userId, const QStringList &known);

    void *mHub;             // uds_context_t
    QMap<int, qint64> mAccountIds;  // the Hub's numbers, for those that are open
    QByteArray mAssets;
    int mReconnects;
};

// The thread and the worker, shared by the tabs of all accounts
class HubConnection : public QObject
{
    Q_OBJECT
public:
    HubConnection(QObject *parent = 0);
    virtual ~HubConnection();

    HubWorker *worker() const { return mWorker; }
    // Every step so far, with its time. The last one is where it got stuck, if
    // it did.
    QString status() const;

signals:
    void ready();
    void message(const QString &text);

public slots:
    void addStatus(const QString &text);

private slots:
    void onOpened(const QString &userId, qlonglong id);

private:
    HubWorker *mWorker;
    QThread mThread;
    QStringList mStatus;
};

// Keeps the tab of one account in the Hub in step with its room list
class HubTab : public QObject
{
    Q_OBJECT
public:
    HubTab(MatrixApi *api, HubConnection *hub, QObject *parent = 0);

    // Something new in a chat that the user should hear about. Returns false if the Hub can't
    // tell, as it doesn't show the chat.
    // evenBefore: also while the tab is still being added. It waits for that then.
    bool alert(const QString &roomId, bool evenBefore = false);
    // The same with a text of its own, such as for a call. Also for what isn't in the list of
    // chats, such as an invite. Without sound, it only changes what the Hub shows.
    void tell(const QString &roomId, const QString &title, const QString &text, bool sound);
    // Remove what isn't in the list of chats: the app is open now
    void removeExtras();
    // The user changed whether this account is in the Hub: add or remove its tab now
    void refreshExcluded();

    // Send what is left. The tab stays as it is after that.
    void finish() { onAccountClosing(); }

signals:
    // To the worker
    void openAccount(int account, const QString &userId, const QStringList &known);
    void updateItem(const QVariantMap &item);
    void removeItem(int account, const QString &roomId);
    void removeAccount(int account);

private slots:
    void onOpened(const QString &userId, qlonglong id);
    void onRoomsChanged();
    void onRoomChanged(const QString &roomId);
    void onRoomLeft(const QString &roomId);
    void onLoggedOut();
    void onAccountClosing();
    void sendChanges();

private:
    MatrixApi *mApi;
    HubConnection *mHub;
    QTimer mTimer;                  // collects changes that come close together
    QSet<QString> mChanged;
    QSet<QString> mAlerts;          // of those, the ones to make a sound for
    bool mReady;                    // the tab is in the Hub
    bool excluded() const;
    QSet<QString> mExtras;          // see tell()
    QHash<QString, QString> mSent;  // room ID -> what the Hub shows for it
    QString mUserId;
};

#endif
