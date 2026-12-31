#ifndef OTHERACCOUNTS_HPP
#define OTHERACCOUNTS_HPP

#include <QMap>
#include <QObject>
#include <QString>
#include <QTimer>

class HubConnection;
class HubTab;
class MatrixApi;

// Receives messages for the accounts that are not in use, if the user wants that.
// Each has a MatrixApi of its own, without anything on screen.
//
// An account must never be open twice: both would change its encryption keys. So
// the one here is closed before the app itself switches to that account.
class OtherAccounts : public QObject
{
    Q_OBJECT
public:
    // current is the one that the app itself uses
    OtherAccounts(MatrixApi *current, HubConnection *hub, QObject *parent = 0);
    virtual ~OtherAccounts();

    // One setting for all accounts
    static bool enabled();
    void setEnabled(bool enabled);

    // Chats with something new and invites, 0 if the account isn't open
    int unread(int number) const;
    int totalUnread() const;

    // See HubTab::alert()
    bool alertInHub(int number, const QString &roomId);
    // The user changed whether the account is in the Hub
    void refreshHub(int number);

signals:
    // Something that unread() counts
    void changed();
    void messagesArrived(int number, const QString &roomId, const QString &title, const QString &text);
    void roomRead(int number, const QString &roomId);
    void pinged();
    // For calls, which can come in for any account. closing() comes while it still works.
    void opened(MatrixApi *api);
    void closing(MatrixApi *api);

public slots:
    // Open those that should be, soon
    void update();
    // Close one right now
    void close(int number);
    void onNetworkChanged(bool online);

private slots:
    void openNext();
    void onMessagesArrived(const QString &roomId, const QString &title, const QString &text);
    void onRoomRead(const QString &roomId);

private:
    struct Account {
        MatrixApi *api;
        HubTab *hubTab;
    };
    MatrixApi *mCurrent;
    HubConnection *mHub;
    QMap<int, Account> mOpen;
    QTimer mTimer;
    bool mOnline;
};

#endif
