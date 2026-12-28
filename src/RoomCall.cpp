#include "RoomCall.hpp"
#include "MatrixApi.hpp"

#include <QDateTime>
#include <QNetworkReply>
#include <openssl/rand.h>
#include <openssl/sha.h>

static const char *MEMBER       = "org.matrix.msc3401.call.member";
static const char *NOTIFICATION = "org.matrix.msc4075.rtc.notification";
static const char *DECLINE      = "org.matrix.msc4310.rtc.decline";
static const int STAY_MS      = 5000;           // how often we say that we are still there
static const int GONE_MS      = 20000;          // the server takes us out after this
static const double EXPIRES   = 4 * 3600000.0;  // for servers that don't
static const int SHARE_MS     = 10000;          // someone new can get a key that is this new
static const int USE_MS       = 5000;           // until everyone should have a new key
static const int RING_LIFE_MS = 90000;          // it ends when we leave; this is for clocks that differ

static double now() { return QDateTime::currentMSecsSinceEpoch(); }
static QString coded(const QString &text) { return QString::fromLatin1(QUrl::toPercentEncoding(text)); }

RoomCall::RoomCall(MatrixApi *api, const QString &roomId, QObject *parent)
    : QObject(parent), mApi(api), mRoom(roomId), mEncrypted(true), mKnown(false), mAsked(false), mEntered(false),
      mLeft(false), mTold(false), mVideo(false), mOldServer(false), mPeopleKnown(false), mSince(0), mRenewed(0), mKeyIndex(-1), mKeyTries(0), mKeyMade(0)
{
    connect(mApi, SIGNAL(callMembersChanged(QString)), this, SLOT(onMembers(QString)));
    connect(mApi, SIGNAL(roomEncryptionChanged(QString)), this, SLOT(onEncryption(QString)));
    connect(mApi, SIGNAL(callKeyReceived(QString,QString,QVariantMap)), this, SLOT(onKey(QString,QString,QVariantMap)));
    connect(mApi, SIGNAL(deviceMessageSent(int,QStringList)), this, SLOT(onKeySent(int,QStringList)));
    connect(mApi, SIGNAL(roomCallEvent(QString,QString,QString,QVariantMap,double,QString)),
            this, SLOT(onEvent(QString,QString,QString,QVariantMap,double,QString)));
    connect(mApi, SIGNAL(callEventSent(QString,QString,QString)), this, SLOT(onEventSent(QString,QString,QString)));
    mStay.setInterval(STAY_MS);
    connect(&mStay, SIGNAL(timeout()), this, SLOT(onStay()));
    mKeyTimer.setSingleShot(true);
    connect(&mKeyTimer, SIGNAL(timeout()), this, SLOT(updateKeys()));
    mUseTimer.setSingleShot(true);
    connect(&mUseTimer, SIGNAL(timeout()), this, SLOT(useKey()));
}

QString RoomCall::device() const { return mApi->userId() + " " + mApi->deviceId(); }

QStringList RoomCall::others() const
{
    QStringList found;
    foreach (const QVariant &v, mApi->callMembers(mRoom)) {
        const QString other = v.toMap().value("userId").toString() + " " + v.toMap().value("deviceId").toString();
        if (other != device() && !found.contains(other)) found << other;
    }
    return found;
}

void RoomCall::fail(const QString &message, bool noServer)
{
    if (mLeft) return;
    if (mEntered) {
        emit note(message);
        return;
    }
    leave();
    emit failed(message, noServer);
}

// ---------------------------------------------------------------------------
// The way in. Who is in the call and whether the chat is encrypted is needed first.
// ---------------------------------------------------------------------------

void RoomCall::join(const QString &kind, bool video)
{
    mVideo = video;
    mKind = kind;
    // Who is called has to be named, and we may not know everyone in the room
    if (mKind == "ring") request("people", mApi->ask("GET", "/_matrix/client/v3/rooms/" + coded(mRoom) + "/joined_members"));
    mApi->fetchCallMembers(mRoom);
    onEncryption(mRoom);
}

void RoomCall::onEncryption(const QString &roomId)
{
    if (roomId != mRoom || mAsked || mLeft) return;
    const QString encryption = mApi->roomEncryption(mRoom); // asks the server if it isn't known
    if (encryption.isEmpty() || !mKnown) return;
    mEncrypted = encryption != "plain";
    mAsked = true;
    findService();
}

void RoomCall::onMembers(const QString &roomId)
{
    if (roomId != mRoom || mLeft) return;
    mKnown = true;
    onEncryption(mRoom);
    emit othersChanged();
    if (mEntered) updateKeys();
}

void RoomCall::request(const QString &step, QNetworkReply *reply)
{
    if (!reply) {
        fail(tr("The call could not be set up."), false);
        return;
    }
    reply->setProperty("step", step);
    connect(reply, SIGNAL(finished()), this, SLOT(onReply()));
    connect(reply, SIGNAL(finished()), reply, SLOT(deleteLater())); // also if this is gone by then
}

// Everyone uses the server of who came first. Without anyone, ours says where it is in the
// file that apps also find it with.
void RoomCall::findService()
{
    foreach (const QVariant &v, mApi->callMembers(mRoom)) {
        const QVariantMap member = v.toMap();
        if (member.value("userId").toString() + " " + member.value("deviceId").toString() == device()) continue;
        if (mService.isEmpty()) mService = member.value("service").toString();
        else if (!member.value("service").toString().isEmpty() && member.value("service").toString() != mService)
            emit note("Someone uses another server for the sound, so they may not be heard");
    }
    if (!mService.isEmpty()) {
        askLogin();
        return;
    }
    QUrl file;
#ifdef PINGBERRY_DRIVER
    file = QUrl(mApi->homeserver() + "/.well-known/matrix/client");
#else
    file = QUrl("https://" + mApi->userId().section(':', 1) + "/.well-known/matrix/client");
#endif
    request("service", mApi->askOutside(file));
}

void RoomCall::askLogin()
{
    while (mService.endsWith("/")) mService.chop(1);
    request("proof", mApi->ask("POST", "/_matrix/client/v3/user/" + coded(mApi->userId()) + "/openid/request_token"));
}

void RoomCall::again()
{
    if (mEntered && !mLeft) askLogin();
}

static QString serviceIn(const QVariantList &ways)
{
    foreach (const QVariant &v, ways)
        if (v.toMap().value("type").toString() == "livekit" && !v.toMap().value("livekit_service_url").toString().isEmpty())
            return v.toMap().value("livekit_service_url").toString();
    return QString();
}

void RoomCall::onReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply || mLeft) return;
    const QString step = reply->property("step").toString();
    const bool ok = reply->error() == QNetworkReply::NoError;
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QVariantMap answer = mApi->parseJson(reply->readAll());
    if (!ok) emit note(step + ": " + QString::number(status) + " " + answer.value("errcode").toString() + " " + reply->errorString());

    if (step == "service") {
        mService = serviceIn(answer.value("org.matrix.msc4143.rtc_foci").toList());
        if (mService.isEmpty()) request("transports", mApi->ask("GET", "/_matrix/client/unstable/org.matrix.msc4143/rtc/transports"));
        else askLogin();
    } else if (step == "transports") {
        mService = serviceIn(answer.value("rtc_transports").toList());
        if (mService.isEmpty()) fail(tr("Your server has nothing for calls with several people."), status != 0);
        else askLogin();
    } else if (step == "people") {
        mPeople = ok ? answer.value("joined").toMap().keys() : mApi->othersIn(mRoom);
        mPeople.removeAll(mApi->userId());
        mPeopleKnown = true;
        tell();
    } else if (step == "proof") {
        // It shows the service who we are, and is good for nothing else
        if (!ok) {
            fail(tr("The call could not be set up."), false);
            return;
        }
        QVariantMap body;
        body["room"]         = mRoom;
        body["openid_token"] = answer;
        body["device_id"]    = mApi->deviceId();
        request("login", mApi->askOutside(QUrl(mService + "/sfu/get"), body));
    } else if (step == "login") {
        const QString url = answer.value("url").toString(), token = answer.value("jwt").toString();
        if (!ok || url.isEmpty() || token.isEmpty()) {
            // In the server's own words, as only its owner can do something about most of them
            QString why = answer.value("error").toString().left(200);
            if (why.isEmpty()) why = status ? QString() : reply->errorString();
            if (status) why = ("HTTP " + QString::number(status) + " " + why).trimmed();
            emit note("login: " + why);
            fail(tr("The server for calls did not let us in.") + "\n\n" + why, false);
            return;
        }
        emit ready(url, token, mEncrypted);
        if (!mEntered) enter();
    } else if (step == "later") {
        // Without this, the others see us for hours if the phone loses the connection
        mLeaveId = answer.value("delay_id").toString();
        if (mLeaveId.isEmpty()) emit note("The server can't take us out of the call by itself");
        if (!mEntered) sendMembership();
    } else if (step == "stay") {
        if (!ok && answer.value("errcode").toString() == "M_UNRECOGNIZED" && !mOldServer) {
            mOldServer = true;
            onStay();
            return;
        }
        if (status != 404) return;
        // The server took us out, so go in again
        mLeaveId.clear();
        mRenewed = 0;
        onStay();
    } else if (step == "enter") {
        if (!ok) {
            if (mEntered) mRenewed = 0; // onStay() tries again
            else fail(status == 403 ? tr("You are not allowed to join calls in this chat.") : tr("The call could not be set up."), status == 403);
            return;
        }
        if (mEntered) return;
        mEntered = true;
        mStay.start();
        const bool alone = others().isEmpty();
        if (alone) mOurEvent = answer.value("event_id").toString();
        tell();
        emit entered(alone);
        updateKeys();
    }
}

// Tell the others, once we are in the call and know whom to name
void RoomCall::tell()
{
    if (mOurEvent.isEmpty() || mKind.isEmpty() || mTold || (mKind == "ring" && !mPeopleKnown)) return;
    QVariantMap content, about, mentions;
    about["rel_type"] = QString("m.reference");
    about["event_id"] = mOurEvent;
    // By name, as not everyone may call the whole room, and Sable wouldn't ring then
    if (mKind == "ring") mentions["user_ids"] = mPeople;
    else mentions["room"] = true;
    content["m.relates_to"]      = about;
    content["m.mentions"]        = mentions;
    content["notification_type"] = mKind;
    content["sender_ts"]         = now();
    content["lifetime"]          = RING_LIFE_MS;
    content["m.call.intent"]     = QString(mVideo ? "video" : "audio");
    mTold = true;
    mApi->sendCallEvent(mRoom, NOTIFICATION, content);
}

// ---------------------------------------------------------------------------
// Being in it
// ---------------------------------------------------------------------------

QString RoomCall::stateKey() const
{
    return "_" + mApi->userId() + "_" + mApi->deviceId() + "_m.call";
}

QString RoomCall::statePath(bool later) const
{
    return "/_matrix/client/v3/rooms/" + coded(mRoom) + "/state/" + MEMBER + "/" + coded(stateKey()) +
           (later ? "?org.matrix.msc4140.delay=" + QString::number(GONE_MS) : QString());
}

// First the event that takes us out, so that there is no time without one
void RoomCall::enter()
{
    mSince = now();
    request("later", mApi->ask("PUT", statePath(true)));
}

void RoomCall::sendMembership()
{
    QVariantMap content, active, focus;
    active["type"]                 = QString("livekit");
    active["focus_selection"]      = QString("multi_sfu");
    focus["type"]                  = QString("livekit");
    focus["livekit_service_url"]   = mService;
    focus["livekit_alias"]         = mRoom;
    content["application"]    = QString("m.call");
    content["call_id"]        = QString("");
    content["scope"]          = QString("m.room");
    content["device_id"]      = mApi->deviceId();
    content["membershipID"]   = mApi->userId() + ":" + mApi->deviceId();
    content["created_ts"]     = mSince;
    content["expires"]        = now() - mSince + EXPIRES;
    content["m.call.intent"]  = QString(mVideo ? "video" : "audio");
    content["focus_active"]   = active;
    content["foci_preferred"] = QVariantList() << focus;
    mRenewed = now();
    request("enter", mApi->ask("PUT", statePath(false), content));
}

// The action was not always a part of the address
QNetworkReply *RoomCall::changeLeave(const QString &action)
{
    const QString path = "/_matrix/client/unstable/org.matrix.msc4140/delayed_events/" + coded(mLeaveId);
    QVariantMap body;
    if (mOldServer) body["action"] = action;
    return mApi->ask("POST", mOldServer ? path : path + "/" + action, body);
}

void RoomCall::onStay()
{
    if (mLeft) return;
    if (mLeaveId.isEmpty() && mRenewed == 0) request("later", mApi->ask("PUT", statePath(true)));
    else if (!mLeaveId.isEmpty())
        request("stay", changeLeave("restart"));
    if (now() - mRenewed > EXPIRES / 2) sendMembership();
}

void RoomCall::leave()
{
    if (mLeft) return;
    mLeft = true;
    mStay.stop();
    mKeyTimer.stop();
    mUseTimer.stop();
    if (mSince == 0) return; // never got that far
    QNetworkReply *reply = mApi->ask("PUT", statePath(false));
    if (reply) connect(reply, SIGNAL(finished()), reply, SLOT(deleteLater()));
    if (mLeaveId.isEmpty()) return;
    reply = changeLeave("cancel");
    if (reply) connect(reply, SIGNAL(finished()), reply, SLOT(deleteLater()));
}

void RoomCall::onEventSent(const QString &roomId, const QString &type, const QString &eventId)
{
    if (roomId == mRoom && type == NOTIFICATION && mTold) mNotification = eventId;
}

void RoomCall::onEvent(const QString &roomId, const QString &sender, const QString &type, const QVariantMap &content, double, const QString &)
{
    if (roomId != mRoom || type != DECLINE || mLeft || mNotification.isEmpty() || sender == mApi->userId()) return;
    if (content.value("m.relates_to").toMap().value("event_id").toString() == mNotification) emit declined(sender);
}

// ---------------------------------------------------------------------------
// Keys. Each device makes one for what it sends, and gives it to the others. There is a new
// one when someone leaves, so that they can't listen on, and when someone comes, so that they
// can't listen to what was before.
// ---------------------------------------------------------------------------

static QString hashed(const QByteArray &text)
{
    unsigned char hash[SHA256_DIGEST_LENGTH];
    SHA256(reinterpret_cast<const unsigned char *>(text.constData()), text.size(), hash);
    return QString::fromLatin1(QByteArray(reinterpret_cast<char *>(hash), sizeof hash).toBase64()).remove('=');
}

// As a JSON list
static QString hashed(const QStringList &parts)
{
    QStringList quoted;
    foreach (QString part, parts) quoted << "\"" + part.replace("\\", "\\\\").replace("\"", "\\\"") + "\"";
    return hashed(("[" + quoted.join(",") + "]").toUtf8());
}

// What the server for the sound can call someone. It depends on which login their app used:
// /sfu/get as we do, /get_token of the same service (which did it in another way until 0.4),
// or that of their homeserver (MSC4195). We aren't told which, so the key is for all of them. The sender is known for certain, so
// nobody can give a key for someone else.
QStringList RoomCall::identities(const QString &userId, const QString &deviceId, const QString &memberId)
{
    const QString plain = userId + ":" + deviceId, member = memberId.isEmpty() ? plain : memberId;
    return QStringList() << plain << hashed(QStringList() << userId << deviceId << member) << hashed(QStringList() << userId << member)
                         << hashed((userId + "|" + deviceId + "|" + member).toUtf8());
}

void RoomCall::onKey(const QString &sender, const QString &deviceId, const QVariantMap &content)
{
    if (content.value("room_id").toString() != mRoom || mLeft) return;
    QVariantMap found = content.value("media_key").toMap();
    if (found.isEmpty()) found = content.value("keys").toMap();
    const QByteArray raw = QByteArray::fromBase64(found.value("key").toByteArray());
    bool ok = false;
    const int index = found.value("index").toInt(&ok);
    if (!ok || index < 0 || index > 255 || raw.size() < 16 || raw.size() > 64) {
        emit note("A key makes no sense");
        return;
    }
    emit note("Key " + QString::number(index) + " came from " + deviceId);
    QString member = content.value("member_id").toString();
    if (member.isEmpty()) member = content.value("member").toMap().value("id").toString();
    foreach (const QString &identity, identities(sender, deviceId, member)) emit key(identity, index, raw);
}

void RoomCall::updateKeys()
{
    if (!mEncrypted || !mEntered || mLeft) return;
    QMap<QString, double> present;
    foreach (const QVariant &v, mApi->callMembers(mRoom)) {
        const QVariantMap member = v.toMap();
        const QString other = member.value("userId").toString() + " " + member.value("deviceId").toString();
        if (other != device()) present[other] = member.value("since").toDouble();
    }
    bool gone = false;
    foreach (const QString &other, mHaveKey.keys()) {
        if (!present.contains(other)) gone = true;
        else if (present.value(other) != mHaveKey.value(other)) mHaveKey.remove(other); // came again, without our key
    }
    QStringList to;
    foreach (const QString &other, present.keys())
        if (!mHaveKey.contains(other)) to << other;

    const double age = now() - mKeyMade;
    const bool first = mKey.isEmpty();
    if (first || gone || (!to.isEmpty() && age > SHARE_MS && mKeyTries == 0)) {
        if (!first && age < USE_MS + 1000) {
            mKeyTimer.start((int)(USE_MS + 1000 - age)); // one after the other
        } else {
            QByteArray made(16, 0);
            if (RAND_bytes(reinterpret_cast<unsigned char *>(made.data()), made.size()) != 1) return;
            mKey      = made;
            mKeyIndex = (mKeyIndex + 1) % 256;
            mKeyMade  = now();
            mHaveKey.clear();
            to = present.keys();
            if (first) useKey();
            else mUseTimer.start(USE_MS);
        }
    }
    if (to.isEmpty()) return;

    QVariantMap content, media, member, session;
    media["index"] = mKeyIndex;
    media["key"]   = QString::fromLatin1(mKey.toBase64().replace("=", ""));
    member["claimed_device_id"] = mApi->deviceId();
    member["id"]                = mApi->userId() + ":" + mApi->deviceId();
    session["application"] = QString("m.call");
    session["call_id"]     = QString("");
    session["scope"]       = QString("m.room");
    content["room_id"]   = mRoom;
    content["member_id"] = member["id"];
    content["member"]    = member;
    content["media_key"] = media;
    content["keys"]      = media; // for older apps
    content["session"]   = session;
    content["sent_ts"]   = now();
    foreach (const QString &other, to) mHaveKey[other] = present.value(other);
    static int id = 0;
    mKeyMessages[++id] = to;
    mApi->sendToDevices(id, "io.element.call.encryption_keys", content, to);
}

void RoomCall::useKey()
{
    emit key(QString(), mKeyIndex, mKey);
}

void RoomCall::onKeySent(int id, const QStringList &devices)
{
    if (!mKeyMessages.contains(id) || mLeft) return;
    bool missed = false;
    foreach (const QString &other, mKeyMessages.take(id)) {
        if (devices.contains(other)) continue;
        mHaveKey.remove(other);
        missed = true;
    }
    if (!missed) {
        mKeyTries = 0;
        return;
    }
    emit note("Someone could not get our key, so they can't hear us");
    if (++mKeyTries < 5) mKeyTimer.start(3000);
}
