#include "SasVerification.hpp"
#include "BackupCrypto.hpp"
#include "OlmManager.hpp"
#include "SasEmoji.hpp"

#include <stdlib.h>
#include <string>

#include <QDateTime>
#include <QStringList>

#include <olm/olm.h>
#include <olm/sas.h>

static const char *METHOD       = "m.sas.v1";
static const char *AGREEMENT    = "curve25519-hkdf-sha256";
static const char *HASH         = "sha256";
static const char *MAC_METHOD   = "hkdf-hmac-sha256.v2";
static const char *OLD_MAC      = "hkdf-hmac-sha256"; // for older apps
static const int TIME_LIMIT     = 10 * 60000;
static const int PROMPT_LIMIT   = 2 * 60000;

static QString withoutPadding(QString base64)
{
    while (base64.endsWith("=")) base64.chop(1);
    return base64;
}

SasVerification::SasVerification(QObject *parent)
    : QObject(parent)
    , mStep(Idle)
    , mState("idle")
    , mIncoming(false)
    , mWeStarted(false)
    , mTheirMacOk(false)
    , mMasterConfirmed(false)
    , mSas(0)
{
    mTimeout.setSingleShot(true);
    connect(&mTimeout, SIGNAL(timeout()), this, SLOT(onTimeout()));
}

SasVerification::~SasVerification()
{
    clear();
}

void SasVerification::setIdentity(const QString &userId, const QString &deviceId,
                                  const QString &ed25519)
{
    mUserId   = userId;
    mDeviceId = deviceId;
    mEd25519  = ed25519;
}

// Forget the conversation, but not what is on screen
void SasVerification::clear()
{
    mTimeout.stop();
    if (mSas) {
        olm_clear_sas(mSas);
        free(mSas);
        mSas = 0;
    }
    mOther = Device();
    mDevices.clear();
    mMasterKey.clear();
    mTransaction.clear();
    mIncoming   = false;
    mWeStarted  = false;
    mTheirMacOk = false;
    mMasterConfirmed = false;
    mStart.clear();
    mCommitment.clear();
    mMacMethod.clear();
    mSasTypes.clear();
    mOurKey.clear();
    mTheirKey.clear();
}

void SasVerification::show(const QString &state, const QString &message)
{
    mState   = state;
    mMessage = message;
    if (state != "compare") {
        mEmoji.clear();
        mNumbers.clear();
    }
    emit changed();
}

void SasVerification::reset()
{
    clear();
    mStep = Idle;
    show("idle", QString());
}

void SasVerification::fail(const QString &message)
{
    clear();
    mStep = Idle;
    show("failed", message);
}

void SasVerification::setResult(const QString &message)
{
    if (mStep == Finished) show("done", message);
}

// ---------------------------------------------------------------------------
// Sending
// ---------------------------------------------------------------------------

// To the other device, or to all of them while we don't know which one it will be
void SasVerification::sendTo(const QString &type, const QVariantMap &content)
{
    QVariantMap full = content;
    full["transaction_id"] = mTransaction;
    QVariantMap contents;
    if (mOther.id.isEmpty()) {
        foreach (const Device &device, mDevices)
            contents[device.id] = full;
    } else {
        contents[mOther.id] = full;
    }
    emit send(type, contents);
}

void SasVerification::sendCancel(const QString &code, const QString &reason)
{
    QVariantMap content;
    content["code"]   = code;
    content["reason"] = reason;
    sendTo("cancel", content);
}

void SasVerification::abort(const QString &code, const QString &reason, const QString &message)
{
    sendCancel(code, reason);
    fail(message);
}

void SasVerification::onTimeout()
{
    if (!busy()) return;
    if (mStep == Incoming) { // nobody looked at it; another device may still answer
        reset();
        return;
    }
    if (mTransaction.isEmpty())
        fail(tr("This took too long. Please try again."));
    else
        abort("m.timeout", "Timed out", tr("This took too long. Please try again."));
}

void SasVerification::cancel()
{
    if (mStep != Idle && mStep != Finished && !mTransaction.isEmpty() && mStep != LookingUp)
        sendCancel("m.user", "Cancelled by the user");
    reset();
}

// ---------------------------------------------------------------------------
// Getting in touch
// ---------------------------------------------------------------------------

void SasVerification::start()
{
    if (busy()) return;
    clear();
    std::string random;
    if (!BackupCrypto::secureRandom(16, random)) {
        fail(tr("This phone could not create a secure random number."));
        return;
    }
    mTransaction = QString::fromLatin1(QByteArray(random.data(), random.size()).toHex());
    mStep = LookingUp;
    mTimeout.start(TIME_LIMIT);
    show("working", tr("Looking for your other devices..."));
    emit lookUpDevices();
}

void SasVerification::setDevices(const QList<Device> &devices, const QString &masterKey)
{
    if (mStep != LookingUp) return;
    mDevices   = devices;
    mMasterKey = masterKey;

    if (mIncoming) {
        foreach (const Device &device, devices) {
            if (device.id != mOther.id) continue;
            mOther = device;
            mStep  = Incoming;
            mTimeout.start(PROMPT_LIMIT);
            show("incoming", tr("Your device \"%1\" wants to verify this phone by comparing emoji. Only accept if you just started this yourself.").arg(device.name));
            return;
        }
        reset(); // not a device that we can check
        return;
    }

    if (devices.isEmpty()) {
        fail(tr("Your account has no other device with encryption. Log in to it somewhere else, or use your recovery key."));
        return;
    }
    QVariantMap content;
    content["from_device"] = mDeviceId;
    content["methods"]     = QVariantList() << QString(METHOD);
    content["timestamp"]   = QDateTime::currentMSecsSinceEpoch();
    mStep = Requested;
    sendTo("request", content);
    show("working", tr("Open Matrix on another device where you are logged in to this account, and accept the verification request there."));
}

void SasVerification::accept()
{
    if (mStep != Incoming) return;
    mTimeout.start(TIME_LIMIT);
    QVariantMap content;
    content["from_device"] = mDeviceId;
    content["methods"]     = QVariantList() << QString(METHOD);
    sendTo("ready", content);
    sendStart();
}

void SasVerification::decline()
{
    if (mStep == Incoming) cancel();
}

void SasVerification::handle(const QString &type, const QString &sender, const QVariantMap &content)
{
    // Other people verify in a chat, which isn't supported
    if (sender != mUserId || mDeviceId.isEmpty()) return;
    QString transaction = content["transaction_id"].toString();
    QString from        = content["from_device"].toString();
    if (transaction.isEmpty() || from == mDeviceId) return;

    if (type == "request") {
        qint64 age = QDateTime::currentMSecsSinceEpoch() - content["timestamp"].toLongLong();
        if (busy() || from.isEmpty() || age > TIME_LIMIT || age < -5 * 60000 ||
            !content["methods"].toList().contains(QString(METHOD))) return;
        clear();
        mStep        = LookingUp;
        mIncoming    = true;
        mTransaction = transaction;
        mOther.id    = from;
        mTimeout.start(PROMPT_LIMIT);
        emit lookUpDevices();
        return;
    }

    if (!busy() || transaction != mTransaction) return;
    if (type == "cancel")      onCancel(content);
    else if (type == "ready")  onReady(content);
    else if (type == "start")  onStart(content);
    else if (type == "accept") onAccept(content);
    else if (type == "key")    onKey(content);
    else if (type == "mac")    onMac(content);
}

void SasVerification::onCancel(const QVariantMap &content)
{
    QString code = content["code"].toString();
    if (code == "m.accepted" || mStep == Incoming || mStep == LookingUp) {
        reset(); // answered on another device, or withdrawn
        return;
    }
    if (mStep == Requested) {
        // One device said no, so the others can stop asking
        sendCancel("m.user", "Declined on another device");
        fail(tr("The request was declined on your other device."));
        return;
    }
    if (code == "m.mismatched_sas")
        fail(tr("The other device says that the emoji did not match. Nothing was verified."));
    else if (code == "m.timeout")
        fail(tr("The other device stopped waiting. Please try again."));
    else if (code == "m.user")
        fail(tr("The verification was cancelled on the other device."));
    else
        fail(tr("The other device stopped the verification (%1).").arg(code.left(60)));
}

void SasVerification::onReady(const QVariantMap &content)
{
    if (mStep != Requested) return;
    QString from = content["from_device"].toString();
    Device chosen;
    QVariantMap others;
    QVariantMap accepted;
    accepted["transaction_id"] = mTransaction;
    accepted["code"]           = QString("m.accepted");
    accepted["reason"]         = QString("Accepted on another device");
    foreach (const Device &device, mDevices) {
        if (device.id == from) chosen = device;
        else others[device.id] = accepted;
    }
    if (chosen.id.isEmpty()) return; // logged in since we asked; we can't check it
    mOther = chosen;
    if (!others.isEmpty())
        emit send("cancel", others);

    if (!content["methods"].toList().contains(QString(METHOD))) {
        abort("m.unknown_method", "No common method", tr("The other device can't compare emoji."));
        return;
    }
    sendStart();
}

// ---------------------------------------------------------------------------
// Exchanging keys
// ---------------------------------------------------------------------------

bool SasVerification::createKeys()
{
    if (mSas) {
        olm_clear_sas(mSas);
        free(mSas);
        mSas = 0;
    }
    void *memory = malloc(olm_sas_size());
    if (!memory) return false;
    mSas = olm_sas(memory);

    std::string random;
    if (!BackupCrypto::secureRandom(olm_create_sas_random_length(mSas), random)) return false;
    if (olm_create_sas(mSas, &random[0], random.size()) == olm_error()) return false;

    QByteArray key(olm_sas_pubkey_length(mSas), 0);
    if (olm_sas_get_pubkey(mSas, key.data(), key.size()) == olm_error()) return false;
    mOurKey = QString::fromLatin1(key.constData(), key.size());
    return true;
}

void SasVerification::sendStart()
{
    mStart.clear();
    mStart["from_device"]                 = mDeviceId;
    mStart["transaction_id"]              = mTransaction;
    mStart["method"]                      = QString(METHOD);
    mStart["key_agreement_protocols"]     = QVariantList() << QString(AGREEMENT);
    mStart["hashes"]                      = QVariantList() << QString(HASH);
    mStart["message_authentication_codes"] = QVariantList() << QString(MAC_METHOD) << QString(OLD_MAC);
    mStart["short_authentication_string"] = QVariantList() << QString("emoji") << QString("decimal");
    mWeStarted = true;
    mStep      = Started;
    sendTo("start", mStart);
    show("working", tr("Connecting to \"%1\"...").arg(mOther.name));
}

void SasVerification::onStart(const QVariantMap &content)
{
    // Both sides may start at the same time. Then the one from the device whose ID
    // comes first counts, and the other side answers it.
    if (mStep != Started || content["from_device"].toString() != mOther.id ||
        !(mOther.id < mDeviceId)) return;

    QVariantList macs = content["message_authentication_codes"].toList();
    QVariantList sas  = content["short_authentication_string"].toList();
    mSasTypes.clear();
    foreach (const QString &type, QStringList() << "emoji" << "decimal") {
        if (sas.contains(type)) mSasTypes << type;
    }
    mMacMethod = macs.contains(QString(MAC_METHOD)) ? QString(MAC_METHOD)
               : macs.contains(QString(OLD_MAC))    ? QString(OLD_MAC) : QString();
    if (content["method"].toString() != METHOD || mMacMethod.isEmpty() || mSasTypes.isEmpty() ||
        !content["key_agreement_protocols"].toList().contains(QString(AGREEMENT)) ||
        !content["hashes"].toList().contains(QString(HASH))) {
        abort("m.unknown_method", "No common method",
              tr("The other device uses a kind of verification that this app doesn't know."));
        return;
    }
    mStart     = content;
    mWeStarted = false;
    if (!createKeys()) {
        abort("m.user", "Internal error", tr("This phone could not create a key."));
        return;
    }
    QVariantMap accept;
    accept["method"]                      = QString(METHOD);
    accept["key_agreement_protocol"]      = QString(AGREEMENT);
    accept["hash"]                        = QString(HASH);
    accept["message_authentication_code"] = mMacMethod;
    accept["short_authentication_string"] = mSasTypes;
    accept["commitment"]                  = commitment(mOurKey);
    mStep = Accepted;
    sendTo("accept", accept);
}

// Fixes the accepting device's key before it sees the other one, so that nobody
// can look for a key that happens to give the right emoji
QString SasVerification::commitment(const QString &key) const
{
    QByteArray text = key.toLatin1() + OlmManager::signedBytes(mStart);
    QByteArray memory(olm_utility_size(), 0);
    OlmUtility *utility = olm_utility(memory.data());
    QByteArray hash(olm_sha256_length(utility), 0);
    size_t result = olm_sha256(utility, text.constData(), text.size(), hash.data(), hash.size());
    olm_clear_utility(utility);
    return result == olm_error() ? QString()
                                 : withoutPadding(QString::fromLatin1(hash.constData(), hash.size()));
}

void SasVerification::onAccept(const QVariantMap &content)
{
    if (mStep != Started) {
        abort("m.unexpected_message", "Unexpected accept", tr("The verification went wrong. Please try again."));
        return;
    }
    mSasTypes.clear();
    QVariantList sas = content["short_authentication_string"].toList();
    foreach (const QString &type, QStringList() << "emoji" << "decimal") {
        if (sas.contains(type)) mSasTypes << type;
    }
    mMacMethod  = content["message_authentication_code"].toString();
    mCommitment = withoutPadding(content["commitment"].toString());
    if (content["key_agreement_protocol"].toString() != AGREEMENT ||
        content["hash"].toString() != HASH || mCommitment.isEmpty() || mSasTypes.isEmpty() ||
        (mMacMethod != MAC_METHOD && mMacMethod != OLD_MAC)) {
        abort("m.unknown_method", "No common method",
              tr("The other device uses a kind of verification that this app doesn't know."));
        return;
    }
    if (!createKeys()) {
        abort("m.user", "Internal error", tr("This phone could not create a key."));
        return;
    }
    QVariantMap key;
    key["key"] = mOurKey;
    mStep = KeySent;
    sendTo("key", key);
}

void SasVerification::onKey(const QVariantMap &content)
{
    if (mStep != KeySent && mStep != Accepted) {
        abort("m.unexpected_message", "Unexpected key", tr("The verification went wrong. Please try again."));
        return;
    }
    mTheirKey = content["key"].toString();
    // Both checks matter: this is where someone in between would be caught
    if (mStep == KeySent) {
        QString expected = commitment(mTheirKey);
        if (expected.isEmpty() || expected != mCommitment) {
            abort("m.mismatched_commitment", "The key does not match its hash",
                  tr("The other device's key did not match. Nothing was verified."));
            return;
        }
    }
    QByteArray key = mTheirKey.toLatin1(); // libolm overwrites it
    if (key.isEmpty() || olm_sas_set_their_key(mSas, key.data(), key.size()) == olm_error()) {
        abort("m.invalid_message", "Invalid key", tr("The other device sent an invalid key."));
        return;
    }
    if (mStep == Accepted) {
        QVariantMap ours;
        ours["key"] = mOurKey;
        sendTo("key", ours);
    }
    if (!showComparison())
        abort("m.user", "Internal error", tr("This phone could not calculate the emoji."));
}

bool SasVerification::showComparison()
{
    QString ours   = mUserId + "|" + mDeviceId + "|" + mOurKey + "|";
    QString theirs = mUserId + "|" + mOther.id + "|" + mTheirKey + "|";
    QByteArray info = ("MATRIX_KEY_VERIFICATION_SAS|" + (mWeStarted ? ours + theirs : theirs + ours) +
                       mTransaction).toUtf8();
    bool useEmoji = mSasTypes.contains("emoji");
    QByteArray bytes(useEmoji ? 6 : 5, 0);
    if (olm_sas_generate_bytes(mSas, info.constData(), info.size(),
                               bytes.data(), bytes.size()) == olm_error()) return false;

    mEmoji.clear();
    mNumbers.clear();
    const unsigned char *b = (const unsigned char*)bytes.constData();
    if (useEmoji) {
        quint64 bits = 0;
        for (int i = 0; i < 6; i++) bits = (bits << 8) | b[i];
        for (int i = 0; i < 7; i++) {
            const SasEmoji &e = SAS_EMOJI[(bits >> (42 - 6 * i)) & 0x3F];
            QVariantMap item;
            item["emoji"] = QString::fromUtf8(e.emoji);
            item["name"]  = tr(e.name); // the table marks the names with QT_TRANSLATE_NOOP
            mEmoji.append(item);
        }
    } else {
        int first  = ((b[0] << 5) | (b[1] >> 3)) + 1000;
        int second = (((b[1] & 0x07) << 10) | (b[2] << 2) | (b[3] >> 6)) + 1000;
        int third  = (((b[3] & 0x3F) << 7) | (b[4] >> 1)) + 1000;
        mNumbers = QString::number(first) + "   " + QString::number(second) + "   " +
                   QString::number(third);
    }
    mStep = Compare;
    show("compare", tr("Does \"%1\" show the same, in the same order?").arg(mOther.name));
    return true;
}

// ---------------------------------------------------------------------------
// Confirming the real keys
// ---------------------------------------------------------------------------

// ours: sent by us to the other device, or else the other way round
QString SasVerification::mac(const QString &text, bool ours, const QString &keyId)
{
    QByteArray info = ("MATRIX_KEY_VERIFICATION_MAC" +
                       (ours ? mUserId + mDeviceId + mUserId + mOther.id
                             : mUserId + mOther.id + mUserId + mDeviceId) +
                       mTransaction + keyId).toUtf8();
    QByteArray input = text.toUtf8();
    QByteArray result(olm_sas_mac_length(mSas), 0);
    size_t r = mMacMethod == MAC_METHOD
        ? olm_sas_calculate_mac_fixed_base64(mSas, input.constData(), input.size(),
                                             info.constData(), info.size(), result.data(), result.size())
        : olm_sas_calculate_mac(mSas, input.constData(), input.size(),
                                info.constData(), info.size(), result.data(), result.size());
    return r == olm_error() ? QString()
                            : withoutPadding(QString::fromLatin1(result.constData(), result.size()));
}

void SasVerification::confirm()
{
    if (mStep != Compare) return;
    QString keyId = "ed25519:" + mDeviceId;
    QVariantMap macs, content;
    macs[keyId]     = mac(mEd25519, true, keyId);
    content["mac"]  = macs;
    content["keys"] = mac(keyId, true, "KEY_IDS");
    if (macs[keyId].toString().isEmpty() || content["keys"].toString().isEmpty()) {
        abort("m.user", "Internal error", tr("This phone could not confirm its key."));
        return;
    }
    mStep = Confirmed;
    sendTo("mac", content);
    if (mTheirMacOk)
        finish();
    else
        show("working", tr("Now confirm on \"%1\" too.").arg(mOther.name));
}

void SasVerification::mismatch()
{
    if (mStep != Compare) return;
    abort("m.mismatched_sas", "The emoji did not match",
          tr("Nothing was verified. If this happens again, someone may be interfering with your connection: try another network."));
}

void SasVerification::onMac(const QVariantMap &content)
{
    if (mStep != Compare && mStep != Confirmed) {
        abort("m.unexpected_message", "Unexpected mac", tr("The verification went wrong. Please try again."));
        return;
    }
    QVariantMap macs = content["mac"].toMap();
    QStringList ids  = macs.keys();
    ids.sort();
    QString deviceKey = "ed25519:" + mOther.id;
    QString list      = mac(ids.join(","), false, "KEY_IDS");
    bool ok = !list.isEmpty() && withoutPadding(content["keys"].toString()) == list &&
              ids.contains(deviceKey);
    bool master = false;
    foreach (const QString &id, ids) {
        QString key;
        if (id == deviceKey) key = mOther.ed25519;
        else if (!mMasterKey.isEmpty() && id == "ed25519:" + mMasterKey) {
            key = mMasterKey;
            master = true;
        } else continue; // a key we don't know, so there is nothing to check
        QString expected = mac(key, false, id);
        if (expected.isEmpty() || withoutPadding(macs[id].toString()) != expected) ok = false;
    }
    if (!ok) {
        abort("m.key_mismatch", "The keys do not match",
              tr("The other device's keys did not match. Nothing was verified."));
        return;
    }
    mTheirMacOk = true;
    mMasterConfirmed = master;
    if (mStep == Confirmed)
        finish();
}

void SasVerification::finish()
{
    sendTo("done", QVariantMap());
    Device other = mOther;
    QString masterKey = mMasterConfirmed ? mMasterKey : QString();
    clear();
    mStep = Finished;
    show("done", tr("The devices match. Finishing..."));
    emit verified(other.id, other.ed25519, other.curve25519, masterKey);
}
