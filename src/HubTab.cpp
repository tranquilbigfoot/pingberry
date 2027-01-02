#include "HubTab.hpp"
#include "AppId.hpp"
#include "AccountFiles.hpp"
#include "MatrixApi.hpp"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QStringList>

#include <bb/pim/account/Account>
#include <bb/pim/account/AccountService>
#include <bb/pim/account/Provider>
#include <bb/pim/account/Result>
#include <bb/pim/unified/unified_data_source.h>

using namespace bb::pim::account;

static const char *HUB_TARGET = APP_ID ".hub";
static const char *ROOM_TYPE  = "application/x-matrixclient-room";
static const int MAX_ROOMS    = 50; // the most recent ones

// ---------------------------------------------------------------------------
// HubWorker
// ---------------------------------------------------------------------------

HubWorker::HubWorker()
    : mHub(0)
    , mReconnects(0)
{
}

HubWorker::~HubWorker()
{
    disconnectFromHub();
}

void HubWorker::disconnectFromHub()
{
    if (mHub) uds_close(&mHub);
    mHub = 0;
}

bool HubWorker::connectToHub()
{
    if (mHub) return true;

    // The Hub loads icons itself, so it needs a path outside our sandbox, which
    // is named like the installed app
    if (mAssets.isEmpty()) {
        QString package = QDir(QDir::currentPath()).dirName();
        QStringList places;
        places << "/apps/" + package + "/public/hub/"
               << "/apps/" + package + "/app/public/hub/"
               << QDir::currentPath() + "/app/public/hub/";
        foreach (const QString &place, places) {
            if (QFile::exists(place + "hub.png")) {
                mAssets = QFile::encodeName(place);
                break;
            }
        }
        if (mAssets.isEmpty())
            emit message("Hub: icons not found for " + package);
    }

    emit message("Hub: connecting");
    int code = uds_init(&mHub, false);
    if (code != UDS_SUCCESS) {
        mHub = 0;
        emit message("Hub: no connection, error " + QString::number(code));
        return false;
    }
    emit message("Hub: connected, registering");
    code = UDS_ERROR_TIMEOUT;
    for (int i = 0; i < 3 && code == UDS_ERROR_TIMEOUT; i++)
        code = uds_register_client(mHub, APP_ID, "", mAssets.constData());
    if (code != UDS_SUCCESS) {
        emit message("Hub: could not register, error " + QString::number(code));
        disconnectFromHub();
        return false;
    }
    return true;
}

// Returns true if the call should be tried again
bool HubWorker::failed(const QString &what, int code)
{
    if (code == UDS_ERROR_DISCONNECTED && mReconnects < 5) {
        mReconnects++;
        disconnectFromHub();
        return connectToHub();
    }
    emit message("Hub: " + what + " failed, error " + QString::number(code));
    return false;
}

// The Hub wants an account from the phone's account list. Returns -1 on failure.
qint64 HubWorker::findAccount(const QString &userId, const QStringList &known)
{
    emit message("Hub: asking for the phone's accounts");
    AccountService service;
    qint64 found = -1;
    QList<Account> accounts = service.accounts();
    // Which kinds there are, but not whose
    QStringList kinds;
    foreach (const Account &account, accounts)
        kinds << account.provider().id() + (account.isExternalData() ? " (" + account.externalSetupInvokeTarget() + ")"
                                                                     : QString());
    emit message("Hub: the phone has " + QString::number(accounts.size()) + " accounts: " + kinds.join(", "));
    foreach (const Account &account, accounts) {
        // This tells which accounts are ours. The phone's Settings don't show them,
        // so there is no page behind it.
        QString mark = account.externalSetupInvokeTarget();
        if (!account.isExternalData() || mark != APP_ID) continue;
        QString user = account.settingsProperty("user").toString();
        if (found < 0 && user == userId)
            found = account.id();
        else if (user == userId || !known.contains(user))
            service.deleteAccount(account.id()); // left over from an earlier login
    }
    if (found >= 0)
        emit message("Hub: found our account, number " + QString::number(found));
    if (found >= 0) return found;

    Provider provider = service.provider("external");
    emit message(QString("Hub: creating our account, provider is ") + (provider.isValid() ? "valid" : "NOT valid"));
    Account account(provider);
    account.setExternalData(true);
    account.setExternalSetupInvokeTarget(APP_ID);
    account.setDisplayName("Pingberry");
    account.setSettingsValue("user", userId);
    Result result = service.createAccount(provider.id(), account);
    if (!result.isSuccess()) {
        emit message("Hub: could not create the account");
        return -1;
    }
    emit message("Hub: created our account, number " + QString::number(account.id()));
    return account.id();
}

void HubWorker::openAccount(int account, const QString &userId, const QStringList &known)
{
    mAccountIds.remove(account); // in case this fails
    if (!connectToHub()) return;
    qint64 id = findAccount(userId, known);
    if (id < 0) return;

    // These have to stay valid until the call is done
    QByteArray description = userId.toUtf8();
    uds_account_data_t *data = uds_account_data_create();
    uds_account_data_set_id(data, id);
    uds_account_data_set_type(data, UDS_ACCOUNT_TYPE_IM);
    uds_account_data_set_name(data, "Pingberry");
    uds_account_data_set_description(data, description.constData());
    uds_account_data_set_icon(data, "hub.png");
    uds_account_data_set_target_name(data, HUB_TARGET);
    uds_account_data_set_supports_compose(data, false);

    emit message("Hub: adding the tab");
    // It exists if the app ran before
    int code = uds_account_updated(mHub, data);
    if (code != UDS_SUCCESS)
        code = uds_account_added(mHub, data);
    uds_account_data_destroy(data);
    if (code != UDS_SUCCESS) {
        emit message("Hub: could not add the tab, error " + QString::number(code));
        return;
    }
    mAccountIds[account] = id;
    emit message("Hub: tab is ready");
    emit opened(userId, id);
    emit ready();
}

void HubWorker::updateItem(const QVariantMap &item)
{
    qint64 accountId = mAccountIds.value(item["account"].toInt(), -1);
    if (accountId < 0 || !mHub) {
        if (item["alert"].toBool()) {
            emit message("Hub: no tab to alert in");
            emit alertFailed(item);
        }
        return;
    }

    QByteArray roomId = item["roomId"].toString().toUtf8();
    QByteArray name   = item["name"].toString().toUtf8();
    QByteArray text   = item["text"].toString().toUtf8();
    QByteArray mark   = roomId + " " + item["mark"].toString().toUtf8();
    uds_inbox_item_data_t *data = uds_inbox_item_data_create();
    uds_inbox_item_data_set_account_id(data, accountId);
    uds_inbox_item_data_set_source_id(data, roomId.data());
    uds_inbox_item_data_set_name(data, name.constData());
    uds_inbox_item_data_set_description(data, text.constData());
    // Yellow with something new, grey without, as in the phone's own apps
    bool unread = item["unread"].toInt() > 0;
    uds_inbox_item_data_set_icon(data, item["direct"].toBool() ? (unread ? "dm_unread.png" : "dm_read.png")
                                                               : (unread ? "room_unread.png" : "room_read.png"));
    uds_inbox_item_data_set_mime_type(data, ROOM_TYPE);
    uds_inbox_item_data_set_user_data(data, mark.constData());
    uds_inbox_item_data_set_timestamp(data, item["time"].toLongLong());
    uds_inbox_item_data_set_unread_count(data, item["unread"].toInt());
    uds_inbox_item_data_set_total_count(data, item["total"].toInt());
    // Sound, LED and preview, as the phone is set for Pingberry. The LED only blinks for
    // something unread in the Hub, so not for a Notification that is kept out of it.
    bool alert = item["alert"].toBool();
    uds_inbox_item_data_set_notification_state(data, alert);

    int code;
    do {
        code = uds_item_updated(mHub, data);
        if (code != UDS_SUCCESS && code != UDS_ERROR_DISCONNECTED)
            code = uds_item_added(mHub, data);
    } while (code != UDS_SUCCESS && failed("updating a chat", code));
    if (code == UDS_SUCCESS) mReconnects = 0;
    uds_inbox_item_data_destroy(data);
    if (alert) {
        if (code == UDS_SUCCESS) emit message("Hub: alerted");
        else emit alertFailed(item);
    }
}

void HubWorker::letGo()
{
    mAccountIds.clear();
    disconnectFromHub();
}

void HubWorker::removeItem(int account, const QString &roomId)
{
    qint64 accountId = mAccountIds.value(account, -1);
    if (accountId < 0 || !mHub) return;
    QByteArray id = roomId.toUtf8();
    int code;
    do {
        code = uds_item_removed(mHub, accountId, id.data());
    } while (code != UDS_SUCCESS && failed("removing a chat", code));
}

void HubWorker::removeAccount(int account)
{
    qint64 accountId = mAccountIds.value(account, -1);
    if (accountId < 0) return;
    if (mHub) {
        int code = uds_account_removed(mHub, accountId);
        if (code != UDS_SUCCESS)
            emit message("Hub: could not remove the tab, error " + QString::number(code));
    }
    AccountService service;
    service.deleteAccount(accountId);
    mAccountIds.remove(account);
}

// ---------------------------------------------------------------------------
// HubConnection
// ---------------------------------------------------------------------------

HubConnection::HubConnection(QObject *parent)
    : QObject(parent)
    , mWorker(new HubWorker)
{
    mWorker->moveToThread(&mThread);
    connect(&mThread, SIGNAL(finished()), mWorker, SLOT(deleteLater()));
    connect(mWorker, SIGNAL(opened(QString,qlonglong)), this, SLOT(onOpened(QString,qlonglong)));
    connect(mWorker, SIGNAL(ready()),          this, SIGNAL(ready()));
    connect(mWorker, SIGNAL(message(QString)), this, SIGNAL(message(QString)));
    connect(mWorker, SIGNAL(message(QString)), this, SLOT(addStatus(QString)));
    mThread.start(QThread::LowPriority);
}

HubConnection::~HubConnection()
{
    mThread.quit();
    mThread.wait(5000);
}

QString HubConnection::status() const
{
    return mStatus.isEmpty() ? QString("Not started. It waits for the room list.") : mStatus.join("\n");
}

void HubConnection::addStatus(const QString &text)
{
    mStatus << QDateTime::currentDateTime().toString("hh:mm:ss") + "  " + text;
    while (mStatus.size() > 100) mStatus.removeFirst();
}

void HubConnection::onOpened(const QString &userId, qlonglong id)
{
    foreach (int number, AccountFiles::loggedIn()) {
        if (AccountFiles(number).userId() == userId)
            AccountFiles(number).setHubAccount(id);
    }
}

// ---------------------------------------------------------------------------
// HubTab
// ---------------------------------------------------------------------------

HubTab::HubTab(MatrixApi *api, HubConnection *hub, QObject *parent)
    : QObject(parent)
    , mApi(api)
    , mHub(hub)
    , mReady(false)
{
    HubWorker *worker = hub->worker();
    connect(worker, SIGNAL(opened(QString,qlonglong)), this, SLOT(onOpened(QString,qlonglong)));
    connect(this, SIGNAL(openAccount(int,QString,QStringList)),
            worker, SLOT(openAccount(int,QString,QStringList)));
    connect(this, SIGNAL(updateItem(QVariantMap)), worker, SLOT(updateItem(QVariantMap)));
    connect(this, SIGNAL(removeItem(int,QString)), worker, SLOT(removeItem(int,QString)));
    connect(this, SIGNAL(removeAccount(int)),      worker, SLOT(removeAccount(int)));

    mTimer.setSingleShot(true);
    mTimer.setInterval(1000);
    connect(&mTimer, SIGNAL(timeout()), this, SLOT(sendChanges()));

    connect(mApi, SIGNAL(roomsReceived(QVariantList)), this, SLOT(onRoomsChanged()));
    connect(mApi, SIGNAL(roomListChanged()),           this, SLOT(onRoomsChanged()));
    connect(mApi, SIGNAL(roomPreviewChanged(QString)), this, SLOT(onRoomChanged(QString)));
    connect(mApi, SIGNAL(roomNameUpdated(QString,QString)), this, SLOT(onRoomChanged(QString)));
    connect(mApi, SIGNAL(roomRead(QString)),           this, SLOT(onRoomChanged(QString)));
    connect(mApi, SIGNAL(roomLeft(QString)),           this, SLOT(onRoomLeft(QString)));
    connect(mApi, SIGNAL(loggedOut()),                 this, SLOT(onLoggedOut()));
    connect(mApi, SIGNAL(accountClosing()),            this, SLOT(onAccountClosing()));
}

void HubTab::onOpened(const QString &userId, qlonglong)
{
    if (userId == mUserId) mReady = true;
}

bool HubTab::excluded() const
{
    return AccountFiles(mApi->accountNumber()).hubExcluded();
}

void HubTab::refreshExcluded()
{
    if (excluded()) {
        if (mUserId.isEmpty()) return;
        removeExtras();
        onLoggedOut(); // the same: nothing more is sent, and the tab is removed
    } else if (mUserId.isEmpty()) {
        onRoomsChanged();
    }
}

void HubTab::tell(const QString &roomId, const QString &title, const QString &text, bool sound)
{
    if (mUserId.isEmpty() || excluded()) return;
    const bool listed = mApi->roomInfo(roomId)["lastTime"].toLongLong() > 0;
    if (!listed) mExtras.insert(roomId);
    mSent.remove(roomId); // what is written there next replaces it
    QVariantMap item;
    item["account"] = mApi->accountNumber();
    item["roomId"] = roomId;
    item["name"]   = title.simplified().left(60);
    item["text"]   = text.simplified().left(120);
    item["time"]   = QDateTime::currentMSecsSinceEpoch();
    item["unread"] = 1;
    item["total"]  = 1;
    item["mark"]   = AccountFiles(mApi->accountNumber()).mark();
    item["direct"] = !listed || mApi->isDirectMessage(roomId);
    item["alert"]  = sound;
    emit updateItem(item);
}

void HubTab::removeExtras()
{
    foreach (const QString &roomId, mExtras)
        emit removeItem(mApi->accountNumber(), roomId);
    mExtras.clear();
}

bool HubTab::alert(const QString &roomId, bool evenBefore)
{
    if ((!mReady && !evenBefore) || mUserId.isEmpty() || excluded()) return false;
    // Not for an invite, for example. See also sendChanges().
    if (mApi->unreadCount(roomId) == 0 || mApi->roomInfo(roomId)["lastTime"].toLongLong() == 0) return false;
    mAlerts.insert(roomId);
    onRoomChanged(roomId);
    return true;
}

void HubTab::onRoomsChanged()
{
    if (mApi->userId().isEmpty() || excluded()) return;
    if (mUserId != mApi->userId()) {
        mUserId = mApi->userId();
        mReady = false;
        mAlerts.clear();
        mSent.clear();
        mHub->addStatus("Starting account " + QString::number(mApi->accountNumber()));
        QStringList known;
        foreach (int number, AccountFiles::loggedIn())
            known << AccountFiles(number).userId();
        emit openAccount(mApi->accountNumber(), mUserId, known);
    }
    QVariantList rooms = mApi->loadRooms();
    for (int i = 0; i < rooms.size() && i < MAX_ROOMS; i++)
        mChanged.insert(rooms.at(i).toMap()["roomId"].toString());
    mTimer.start();
}

void HubTab::onRoomChanged(const QString &roomId)
{
    if (mUserId.isEmpty() || excluded()) return;
    mChanged.insert(roomId);
    if (!mTimer.isActive()) mTimer.start();
}

void HubTab::onRoomLeft(const QString &roomId)
{
    mChanged.remove(roomId);
    mAlerts.remove(roomId);
    mSent.remove(roomId);
    emit removeItem(mApi->accountNumber(), roomId);
}

void HubTab::onLoggedOut()
{
    mTimer.stop();
    mChanged.clear();
    mAlerts.clear();
    mReady = false;
    mSent.clear();
    mUserId.clear();
    emit removeAccount(mApi->accountNumber());
}

// Another account takes over. This one keeps its tab as it is.
void HubTab::onAccountClosing()
{
    mTimer.stop();
    if (!mUserId.isEmpty())
        sendChanges();
    mChanged.clear();
    mAlerts.clear();
    mReady = false;
    mSent.clear();
    mUserId.clear();
}

void HubTab::sendChanges()
{
    QString mark = AccountFiles(mApi->accountNumber()).mark();
    QSet<QString> changed = mChanged;
    mChanged.clear();
    foreach (const QString &roomId, changed) {
        bool alert = mAlerts.remove(roomId);
        QVariantMap room = mApi->roomInfo(roomId);
        if (room.isEmpty() || room["lastTime"].toLongLong() == 0) continue;

        QVariantMap item;
        item["account"] = mApi->accountNumber();
        item["roomId"] = roomId;
        item["name"]   = room["displayName"].toString().simplified().left(60);
        item["text"]   = mApi->previewText(room).left(120);
        item["time"]   = room["lastTime"];
        item["unread"] = qMax(mApi->unreadCount(roomId), mApi->markedUnread(roomId) ? 1 : 0);
        item["total"]  = 1;
        item["mark"]   = mark;
        item["direct"] = mApi->isDirectMessage(roomId);
        item["alert"]  = alert && item["unread"].toInt() > 0; // not if it was read meanwhile

        // Skip what the Hub already shows
        QString shown = item["name"].toString() + "\n" + item["text"].toString() + "\n" +
                        item["time"].toString() + "\n" + item["unread"].toString();
        if (mSent.value(roomId) == shown && !item["alert"].toBool()) continue;
        mSent[roomId] = shown;
        emit updateItem(item);
    }
}
