#include "OtherAccounts.hpp"
#include "AppId.hpp"
#include "AccountFiles.hpp"
#include "HubTab.hpp"
#include "MatrixApi.hpp"

#include <QSettings>

OtherAccounts::OtherAccounts(MatrixApi *current, HubConnection *hub, QObject *parent)
    : QObject(parent)
    , mCurrent(current)
    , mHub(hub)
    , mOnline(true)
{
    // Not together with the account in use, which should come first
    mTimer.setSingleShot(true);
    mTimer.setInterval(6000);
    connect(&mTimer, SIGNAL(timeout()), this, SLOT(openNext()));
    connect(mCurrent, SIGNAL(accountOpening(int)), this, SLOT(close(int)));
    connect(mCurrent, SIGNAL(accountChanged()), this, SLOT(update()));
}

OtherAccounts::~OtherAccounts()
{
    foreach (int number, mOpen.keys())
        close(number);
}

bool OtherAccounts::enabled()
{
    return QSettings(APP_ID, "accounts").value("allActive", false).toBool();
}

void OtherAccounts::setEnabled(bool enabled)
{
    QSettings(APP_ID, "accounts").setValue("allActive", enabled);
    if (!enabled) {
        foreach (int number, mOpen.keys())
            close(number);
        emit changed();
    }
    update();
}

void OtherAccounts::update()
{
    if (enabled()) mTimer.start();
    else mTimer.stop();
}

// One at a time, so that the app stays usable meanwhile
void OtherAccounts::openNext()
{
    if (!enabled()) return;
    QList<int> wanted = AccountFiles::loggedIn();
    wanted.removeAll(mCurrent->accountNumber());
    foreach (int number, mOpen.keys()) {
        if (!wanted.contains(number)) close(number);
    }
    foreach (int number, wanted) {
        if (mOpen.contains(number)) continue;
        Account account;
        account.api    = new MatrixApi(this, number);
        account.hubTab = new HubTab(account.api, mHub, this);
        mOpen[number]  = account;
        connect(account.api, SIGNAL(messagesArrived(QString,QString,QString)),
                this, SLOT(onMessagesArrived(QString,QString,QString)));
        connect(account.api, SIGNAL(roomRead(QString)), this, SLOT(onRoomRead(QString)));
        connect(account.api, SIGNAL(pinged(QString)), this, SIGNAL(pinged()));
        connect(account.api, SIGNAL(roomPreviewChanged(QString)), this, SIGNAL(changed()));
        connect(account.api, SIGNAL(roomListChanged()),           this, SIGNAL(changed()));
        connect(account.api, SIGNAL(invitesChanged()),            this, SIGNAL(changed()));
        emit opened(account.api);
        account.api->setInBackground(true); // it syncs at the slower pace
        if (!mOnline) account.api->onNetworkChanged(false);
        account.api->restoreSession();
        mCurrent->addToLog(account.api->keysReady() ? "Receiving for account " + QString::number(number) + " too"
                           : "Can't open the keys of account " + QString::number(number) + ", so it doesn't receive");
        emit changed();
        mTimer.start(); // for the next one
        return;
    }
}

void OtherAccounts::onNetworkChanged(bool online)
{
    mOnline = online;
    foreach (const Account &account, mOpen.values())
        account.api->onNetworkChanged(online);
}

void OtherAccounts::close(int number)
{
    if (!mOpen.contains(number)) return;
    emit closing(mOpen[number].api);
    Account account = mOpen.take(number);
    account.hubTab->finish();
    delete account.hubTab;
    account.api->disconnect(this);
    // Not deleteLater(): its files have to be closed when this returns
    delete account.api;
    mCurrent->addToLog("Closed account " + QString::number(number));
}

void OtherAccounts::refreshHub(int number)
{
    if (mOpen.contains(number)) mOpen[number].hubTab->refreshExcluded();
}

bool OtherAccounts::alertInHub(int number, const QString &roomId)
{
    return mOpen.contains(number) && mOpen[number].hubTab->alert(roomId);
}

int OtherAccounts::unread(int number) const
{
    if (!mOpen.contains(number)) return 0;
    MatrixApi *api = mOpen[number].api;
    QVariantMap chats = api->unreadChats();
    return chats["direct"].toInt() + chats["rooms"].toInt() + api->loadInvites().size();
}

int OtherAccounts::totalUnread() const
{
    int total = 0;
    foreach (int number, mOpen.keys())
        total += unread(number);
    return total;
}

void OtherAccounts::onMessagesArrived(const QString &roomId, const QString &title, const QString &text)
{
    MatrixApi *api = qobject_cast<MatrixApi*>(sender());
    // What was missed while the app was closed only shows as unread
    if (api && api->caughtUp()) emit messagesArrived(api->accountNumber(), roomId, title, text);
}

void OtherAccounts::onRoomRead(const QString &roomId)
{
    MatrixApi *api = qobject_cast<MatrixApi*>(sender());
    if (!api) return;
    emit roomRead(api->accountNumber(), roomId);
    emit changed();
}
