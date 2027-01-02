#include "Service.hpp"
#include "ServerTest.hpp"
#include "Tls.hpp"
#include "AccountFiles.hpp"
#include "AppId.hpp"
#include "HubTab.hpp"
#include "KeyStore.hpp"
#include "LogFile.hpp"
#include "MatrixApi.hpp"
#include "OtherAccounts.hpp"

#include <QCoreApplication>
#include <QDateTime>
#include <QSettings>
#include <malloc.h>
#include <sys/resource.h>

// What came in earlier than this doesn't make a sound any more
static const qint64 RECENT_MS = 15 * 60 * 1000;

Service::Service(QObject *parent)
    : QObject(parent)
    , mHub(new HubConnection(this))
{
    connect(&mTurn, SIGNAL(message(QString)), this, SLOT(addToLog(QString)));
    connect(&mTurn, SIGNAL(taken()), this, SLOT(onTaken()));
    connect(&mTurn, SIGNAL(giveUp()), this, SLOT(onGiveUp()));
    connect(&mNetwork, SIGNAL(message(QString)), this, SLOT(addToLog(QString)));
    connect(&mNetwork, SIGNAL(changed(bool)), this, SLOT(onNetworkChanged(bool)));
    connect(mHub, SIGNAL(message(QString)), this, SLOT(addToLog(QString)));
    mNext.setSingleShot(true);
    connect(&mNext, SIGNAL(timeout()), this, SLOT(openNext()));
    connect(&mMemory, SIGNAL(timeout()), this, SLOT(onMemory()));
    // Not here: BB10 ends a program without a screen that takes too long to report
    QTimer::singleShot(0, this, SLOT(onStarted()));
}

void Service::addToLog(const QString &text) { LogFile::write(text); }

void Service::onStarted()
{
    onMemory();
    mTurn.start();
}

void Service::onTaken()
{
    // With the app closed, the Hub is all there is to show a message in, so an account that is
    // left out of it is left alone
    QList<int> all;
    foreach (int number, AccountFiles::loggedIn())
        if (!AccountFiles(number).hubExcluded()) all << number;
    const bool wanted = QSettings(APP_ID, "accounts").value("whenClosed", true).toBool();
    if (!wanted || all.isEmpty()) {
        LogFile::write(wanted ? "The app is closed, and nobody is logged in" : "The app is closed, and this is turned off");
        mTurn.giveBack();
        return;
    }
    LogFile::write("The app is closed, so we receive now");
    KeyStore::forget();
    // The one in use first
    const int current = AccountFiles::current().number();
    mWaiting.clear();
    if (all.contains(current)) mWaiting << current;
    if (OtherAccounts::enabled() || mWaiting.isEmpty())
        foreach (int number, all)
            if (number != current) mWaiting << number;
    mMemory.start(10 * 60 * 1000);
    openNext();
}

void Service::openNext()
{
    if (!mTurn.mine() || mWaiting.isEmpty()) return;
    const int number = mWaiting.takeFirst();
    Account account;
    account.api    = new MatrixApi(this, number);
    account.hubTab = new HubTab(account.api, mHub, this);
    mOpen[number]  = account;
    connect(account.api, SIGNAL(messagesArrived(QString,QString,QString)), this, SLOT(onMessages(QString,QString,QString)));
    connect(account.api, SIGNAL(callEvent(QString,QString,QString,QVariantMap,double,bool)),
            this, SLOT(onCallEvent(QString,QString,QString,QVariantMap,double,bool)));
    connect(account.api, SIGNAL(roomCallEvent(QString,QString,QString,QVariantMap,double,QString)),
            this, SLOT(onRoomCallEvent(QString,QString,QString,QVariantMap,double,QString)));
    account.api->setInBackground(true);
    if (!mNetwork.online()) account.api->onNetworkChanged(false);
    account.api->restoreSession();
    if (!account.api->keysReady()) {
        // The key store may refuse now and then
        LogFile::write("Can't open the keys of account " + QString::number(number) + ", trying again in 5 minutes");
        close(number);
        KeyStore::retry();
        mWaiting << number;
        mNext.start(5 * 60 * 1000);
        return;
    }
    new ServerTest(number, account.api->homeserver(), this);
    if (!mWaiting.isEmpty()) mNext.start(6000); // one at a time, as each needs memory to start
    QTimer::singleShot(20000, this, SLOT(onMemory()));
}

void Service::close(int number)
{
    if (!mOpen.contains(number)) return;
    Account account = mOpen.take(number);
    account.hubTab->removeExtras();
    account.hubTab->finish();
    delete account.hubTab;
    account.api->disconnect(this);
    // Not deleteLater(): its files have to be closed when this returns
    delete account.api;
}

// The app was opened. It waits until this is done.
void Service::onGiveUp()
{
    mNext.stop();
    mMemory.stop();
    mWaiting.clear();
    mCalls.clear();
    foreach (int number, mOpen.keys())
        close(number);
    QMetaObject::invokeMethod(mHub->worker(), "letGo", Qt::QueuedConnection);
    LogFile::write("The app is open, so everything is closed here");
}

void Service::onNetworkChanged(bool online)
{
    foreach (const Account &account, mOpen.values())
        account.api->onNetworkChanged(online);
}

HubTab *Service::tabOf(QObject *api) const
{
    foreach (const Account &account, mOpen.values())
        if (account.api == api) return account.hubTab;
    return 0;
}

void Service::onMessages(const QString &roomId, const QString &title, const QString &text)
{
    MatrixApi *api = qobject_cast<MatrixApi *>(sender());
    HubTab *tab = tabOf(api);
    if (!tab) return;
    // What came in while the phone was off only shows as unread
    const qint64 time = api->roomInfo(roomId)["lastTime"].toLongLong();
    if (!api->caughtUp() && time > 0 && time < QDateTime::currentMSecsSinceEpoch() - RECENT_MS) return;
    if (!tab->alert(roomId, true)) tab->tell(roomId, title, text, true);
}

// The texts are those of Call, which can't be used here
static QString callText(const char *text) { return QCoreApplication::translate("Call", text); }
static bool callsAllowed() { return QSettings(APP_ID, "accounts").value("calls", true).toBool(); }

void Service::onCallEvent(const QString &roomId, const QString &sender, const QString &type,
                          const QVariantMap &content, double age, bool)
{
    MatrixApi *api = qobject_cast<MatrixApi *>(QObject::sender());
    HubTab *tab = tabOf(api);
    const QString id = content.value("call_id").toString();
    if (!tab || id.isEmpty()) return;
    const QString name = api->roomInfo(roomId)["displayName"].toString();
    if (type == "m.call.invite") {
        const QString invitee = content.value("invitee").toString();
        if (sender == api->userId() || !callsAllowed() || !api->isDirectChat(roomId) || mCalls.contains(id) ||
            content.value("lifetime", 60000).toDouble() - age < 2000 || (!invitee.isEmpty() && invitee != api->userId())) return;
        mCalls[id] = roomId;
        tab->tell(roomId, name, callText("Calling you"), true);
    } else if (mCalls.value(id) == roomId) {
        if (type == "m.call.hangup" && sender != api->userId()) tab->tell(roomId, name, callText("Missed call"), false);
        else if (sender != api->userId()) return;
        mCalls.remove(id); // or it was taken or declined on another device of ours
    }
}

void Service::onRoomCallEvent(const QString &roomId, const QString &sender, const QString &type,
                              const QVariantMap &content, double age, const QString &eventId)
{
    MatrixApi *api = qobject_cast<MatrixApi *>(QObject::sender());
    HubTab *tab = tabOf(api);
    if (!tab || type == "org.matrix.msc4310.rtc.decline" || sender == api->userId() || eventId.isEmpty() ||
        !callsAllowed() || qMin(content.value("lifetime", 60000).toDouble(), 120000.0) - age < 2000) return;
    const bool rings = content.value("notification_type").toString() == "ring" && api->isDirectChat(roomId);
    tab->tell(roomId, api->roomInfo(roomId)["displayName"].toString(),
              rings ? callText("Calling you") : callText("%1 started a call").arg(api->memberName(roomId, sender)), true);
}

// BB10 ends a program without a screen that uses too much
void Service::onMemory()
{
    struct rlimit limit;
    const bool known = getrlimit(RLIMIT_DATA, &limit) == 0 && limit.rlim_cur != RLIM_INFINITY;
    struct mallinfo info = mallinfo();
    LogFile::write("Memory: " + QString::number(info.arena / 1024) + " KB, of which " + QString::number(info.uordblks / 1024) +
                   " KB in use, limit " + (known ? QString::number(qint64(limit.rlim_cur) / 1024) + " KB" : QString("none")) +
                   ". " + Tls::state());
}
