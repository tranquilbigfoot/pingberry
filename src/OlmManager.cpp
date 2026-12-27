#include "OlmManager.hpp"
#include "Database.hpp"
#include "BackupCrypto.hpp"

#include <string.h>
#include <QDebug>
#include <QByteArray>
#include <QString>
#include <QVariantMap>
#include <QVariantList>
#include <QScriptEngine>

// libolm
#include <olm/olm.h>
#include <olm/crypto.h>

// Fill buf with secure random bytes. Callers must give up on failure.
static bool fillRandom(QByteArray &buf)
{
    std::string random;
    if (!BackupCrypto::secureRandom(buf.size(), random)) {
        qDebug() << "[OLM] No secure random source available";
        return false;
    }
    memcpy(buf.data(), random.data(), random.size());
    return true;
}

OlmManager::OlmManager(Database *db, QObject *parent)
    : QObject(parent)
    , mDb(db)
    , mAccount(NULL)
    , mPickleKey(oldPickleKey())
    , mInitialized(false)
    , mUploadedOneTimeKeyCount(0)
{
}

OlmManager::~OlmManager()
{
    if (mAccount) {
        olm_clear_account(mAccount);
        free(mAccount);
        mAccount = NULL;
    }
}

void OlmManager::log(const QString &msg)
{
    qDebug() << "[OLM]" << msg;
}

void OlmManager::reset()
{
    if (mAccount) {
        olm_clear_account(mAccount);
        free(mAccount);
        mAccount = 0;
    }
    mInitialized = false;
    mPickleKey = oldPickleKey();
    mUploadedOneTimeKeyCount = 0;
    mUserId.clear();
    mDeviceId.clear();
    mEd25519PublicKey.clear();
    mCurve25519PublicKey.clear();
    log("Olm account and state reset");
}

QString OlmManager::toBase64(const QByteArray &data)
{
    return QString::fromLatin1(data.toBase64());
}

QByteArray OlmManager::fromBase64(const QString &b64)
{
    return QByteArray::fromBase64(b64.toLatin1());
}

// ---------------------------------------------------------------------------
// Initialization
// ---------------------------------------------------------------------------

bool OlmManager::initialize(const QString &userId, const QString &deviceId, bool newLogin)
{
    mUserId   = userId;
    mDeviceId = deviceId;

    // Try to load existing keys from DB first
    QVariantMap saved = mDb->loadOwnDeviceKeys();
    if (!saved.isEmpty() && saved["deviceId"].toString() == deviceId) {
        log("Loading existing device keys for " + deviceId);
        if (loadKeys())
            return true;
        log("Failed to load saved keys");
    }
    if (!newLogin) {
        log("The keys of this device can't be opened, and are left as they are");
        return false;
    }

    // Generate fresh keys
    log("Generating new device keys...");
    return generateKeys(userId, deviceId);
}

bool OlmManager::generateKeys(const QString &/*userId*/, const QString &deviceId)
{
    // Allocate OlmAccount
    size_t accountSize = olm_account_size();
    mAccount = (OlmAccount*)malloc(accountSize);
    olm_account(mAccount);

    // Generate random bytes for account creation
    size_t randomLen = olm_create_account_random_length(mAccount);
    QByteArray random(randomLen, 0);
    if (!fillRandom(random)) {
        olm_clear_account(mAccount);
        free(mAccount);
        mAccount = NULL;
        return false;
    }

    size_t result = olm_create_account(mAccount, random.data(), randomLen);
    if (result == olm_error()) {
        log("Failed to create OlmAccount: " + QString(olm_account_last_error(mAccount)));
        return false;
    }

    // Get identity keys (Ed25519 + Curve25519)
    size_t keysLen = olm_account_identity_keys_length(mAccount);
    QByteArray keysJson(keysLen, 0);
    result = olm_account_identity_keys(mAccount, keysJson.data(), keysLen);
    if (result == olm_error()) {
        log("Failed to get identity keys: " + QString(olm_account_last_error(mAccount)));
        return false;
    }

    // Parse the JSON: {"curve25519":"...","ed25519":"..."}
    QScriptEngine engine;
    QScriptValue val = engine.evaluate("(" + QString::fromUtf8(keysJson) + ")");
    if (engine.hasUncaughtException()) {
        log("Failed to parse identity keys JSON: " + engine.uncaughtException().toString());
        return false;
    }

    mCurve25519PublicKey = val.property("curve25519").toString();
    mEd25519PublicKey    = val.property("ed25519").toString();

    if (mCurve25519PublicKey.isEmpty() || mEd25519PublicKey.isEmpty()) {
        log("Identity keys missing in JSON: " + QString::fromUtf8(keysJson));
        return false;
    }

    log("Curve25519: " + mCurve25519PublicKey);
    log("Ed25519:    " + mEd25519PublicKey);

    // Pickle (serialize) the account for storage
    size_t pickleLen = olm_pickle_account_length(mAccount);
    QByteArray pickle(pickleLen, 0);
    QByteArray pickleKey = mPickleKey;
    result = olm_pickle_account(mAccount,
                                pickleKey.data(), pickleKey.size(),
                                pickle.data(), pickleLen);
    if (result == olm_error()) {
        log("Failed to pickle account: " + QString(olm_account_last_error(mAccount)));
        return false;
    }

    // Save to database
    mDb->saveOwnDeviceKeys(
        deviceId,
        mEd25519PublicKey,
        mCurve25519PublicKey,
        QString::fromLatin1(pickle),  // store pickle as ed25519Priv field
        ""                             // curve25519Priv not needed separately
    );

    mDb->saveSyncState("secure_device_key", mEd25519PublicKey);

    log("Keys generated and saved successfully");
    mInitialized = true;
    return true;
}

bool OlmManager::loadKeys()
{
    QVariantMap saved = mDb->loadOwnDeviceKeys();
    if (saved.isEmpty()) return false;

    mEd25519PublicKey    = saved["ed25519Pub"].toString();
    mCurve25519PublicKey = saved["curve25519Pub"].toString();

    // Restore OlmAccount from pickle
    QString pickleStr = saved["ed25519Priv"].toString(); // we stored pickle here
    if (pickleStr.isEmpty()) return false;

    size_t accountSize = olm_account_size();
    mAccount = (OlmAccount*)malloc(accountSize);
    olm_account(mAccount);

    QByteArray pickle = pickleStr.toLatin1();
    QByteArray pickleKey = mPickleKey;
    QByteArray pickleCopy = pickle; // olm_unpickle modifies the buffer

    size_t result = olm_unpickle_account(mAccount,
                                         pickleKey.data(), pickleKey.size(),
                                         pickleCopy.data(), pickleCopy.size());
    if (result == olm_error()) {
        log("Failed to unpickle account: " + QString(olm_account_last_error(mAccount)));
        free(mAccount);
        mAccount = NULL;
        return false;
    }

    log("Account restored from pickle");
    log("Curve25519: " + mCurve25519PublicKey);
    log("Ed25519:    " + mEd25519PublicKey);
    mInitialized = true;
    return true;
}

// ---------------------------------------------------------------------------
// One-time keys
// ---------------------------------------------------------------------------

int OlmManager::uploadedOneTimeKeyCount() const
{
    return mUploadedOneTimeKeyCount;
}

void OlmManager::setUploadedOneTimeKeyCount(int count)
{
    mUploadedOneTimeKeyCount = count;
}

bool OlmManager::needsMoreOneTimeKeys() const
{
    // Top up when fewer than 5 remain on the server
    return mUploadedOneTimeKeyCount < 5;
}

QVariantMap OlmManager::generateOneTimeKeys(int count)
{
    if (!mAccount) return QVariantMap();

    // Cap at 50 - safe maximum for this version of libolm
    if (count > 50) count = 50;

    // Generate random bytes
    size_t randomLen = olm_account_generate_one_time_keys_random_length(mAccount, count);
    QByteArray random(randomLen, 0);
    if (!fillRandom(random))
        return QVariantMap();

    size_t result = olm_account_generate_one_time_keys(mAccount,
                                                        count,
                                                        random.data(),
                                                        randomLen);
    if (result == olm_error()) {
        log("Failed to generate one-time keys: " +
            QString(olm_account_last_error(mAccount)));
        return QVariantMap();
    }

    // Get the keys as JSON
    size_t keysLen = olm_account_one_time_keys_length(mAccount);
    QByteArray keysJson(keysLen, 0);
    olm_account_one_time_keys(mAccount, keysJson.data(), keysLen);

    // Parse using QScriptEngine
    QScriptEngine engine;
    QScriptValue val = engine.evaluate("(" + QString::fromUtf8(keysJson) + ")");
    if (engine.hasUncaughtException()) {
        log("Failed to parse one-time keys JSON: " + engine.uncaughtException().toString());
        return QVariantMap();
    }

    QVariantMap obj = val.property("curve25519").toVariant().toMap();
    QVariantMap oneTimeKeys;

    foreach (const QString &keyId, obj.keys()) {
        QString keyVal = obj[keyId].toString();

        // Sign each key
        QVariantMap keyObj;
        keyObj["key"] = keyVal;
        QString sig = signJson(keyObj);

        QVariantMap sigMap;
        QVariantMap userSig;
        userSig["ed25519:" + mDeviceId] = sig;
        sigMap[mUserId] = userSig;
        keyObj["signatures"] = sigMap;

        oneTimeKeys["signed_curve25519:" + keyId] = keyObj;
    }

    log("Generated " + QString::number(oneTimeKeys.size()) + " signed one-time keys");
    return oneTimeKeys;
}

// The fallback key that isn't uploaded yet, or empty
static QVariantMap unpublishedFallback(OlmAccount *account)
{
    size_t len = olm_account_unpublished_fallback_key_length(account);
    QByteArray json(len, 0);
    if (olm_account_unpublished_fallback_key(account, json.data(), len) == olm_error())
        return QVariantMap();
    QScriptEngine engine;
    QScriptValue val = engine.evaluate("(" + QString::fromUtf8(json) + ")");
    if (engine.hasUncaughtException()) return QVariantMap();
    return val.property("curve25519").toVariant().toMap();
}

QVariantMap OlmManager::fallbackKey()
{
    QVariantMap result;
    if (!mAccount) return result;

    // After a failed upload the same one is used again. libolm only keeps one older key,
    // so making another would lose the one that others still use.
    QVariantMap keys = unpublishedFallback(mAccount);
    if (keys.isEmpty()) {
        QByteArray random(olm_account_generate_fallback_key_random_length(mAccount), 0);
        if (!fillRandom(random)) return result;
        if (olm_account_generate_fallback_key(mAccount, random.data(), random.size()) == olm_error()) {
            log("Failed to generate a fallback key: " + QString(olm_account_last_error(mAccount)));
            return result;
        }
        keys = unpublishedFallback(mAccount);
    }

    foreach (const QString &keyId, keys.keys()) {
        QVariantMap key, signature, signatures;
        key["key"]      = keys.value(keyId).toString();
        key["fallback"] = true; // is signed too
        QString signedBy = signJson(key);
        if (signedBy.isEmpty()) return QVariantMap();
        signature["ed25519:" + mDeviceId] = signedBy;
        signatures[mUserId] = signature;
        key["signatures"] = signatures;
        result["signed_curve25519:" + keyId] = key;
    }
    return result;
}

void OlmManager::forgetOldFallbackKey()
{
    if (!mAccount) return;
    olm_account_forget_old_fallback_key(mAccount);
    saveAccount();
}

bool OlmManager::saveAccount()
{
    if (!mAccount) return false;
    size_t pickleLen = olm_pickle_account_length(mAccount);
    QByteArray pickle(pickleLen, 0);
    QByteArray pickleKey = mPickleKey;
    if (olm_pickle_account(mAccount, pickleKey.data(), pickleKey.size(),
                           pickle.data(), pickleLen) == olm_error()) {
        log("Failed to pickle account: " + QString(olm_account_last_error(mAccount)));
        return false;
    }
    mDb->saveOwnDeviceKeys(mDeviceId, mEd25519PublicKey, mCurve25519PublicKey,
                           QString::fromLatin1(pickle), "");
    return true;
}

void OlmManager::markOneTimeKeysAsPublished()
{
    if (!mAccount) return;
    olm_account_mark_keys_as_published(mAccount); // the fallback key too
    if (saveAccount())
        log("Marked one-time keys as published and saved account state");
}

// ---------------------------------------------------------------------------
// Key upload payload
// ---------------------------------------------------------------------------

QVariantMap OlmManager::buildKeysUploadPayload()
{
    // Build device_keys object
    QVariantMap deviceKeys;
    deviceKeys["user_id"]   = mUserId;
    deviceKeys["device_id"] = mDeviceId;

    QVariantList algorithms;
    algorithms << "m.olm.v1.curve25519-aes-sha2"
               << "m.megolm.v1.aes-sha2";
    deviceKeys["algorithms"] = algorithms;

    QVariantMap keys;
    keys["curve25519:" + mDeviceId] = mCurve25519PublicKey;
    keys["ed25519:" + mDeviceId]    = mEd25519PublicKey;
    deviceKeys["keys"] = keys;

    // Sign the device_keys object
    QString sig = signJson(deviceKeys);
    QVariantMap sigMap;
    QVariantMap userSigMap;
    userSigMap["ed25519:" + mDeviceId] = sig;
    sigMap[mUserId] = userSigMap;
    deviceKeys["signatures"] = sigMap;

    QVariantMap payload;
    payload["device_keys"] = deviceKeys;

    return payload;
}

// Escape a string for canonical JSON per Matrix spec:
// escape \, ", and control characters U+0000-U+001F.
static QString escapeCanonicalJsonString(const QString &s)
{
    QString out;
    out.reserve(s.size() + 8);
    for (int i = 0; i < s.size(); i++) {
        ushort c = s.at(i).unicode();
        switch (c) {
        case '"':  out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b";  break;
        case '\f': out += "\\f";  break;
        case '\n': out += "\\n";  break;
        case '\r': out += "\\r";  break;
        case '\t': out += "\\t";  break;
        default:
            if (c < 0x20) {
                out += QString("\\u%1").arg(c, 4, 16, QLatin1Char('0'));
            } else {
                out += s.at(i);
            }
        }
    }
    return out;
}

// Recursively serialize a QVariant to canonical JSON:
// object keys sorted lexicographically, no whitespace,
// numbers and booleans unquoted, strings properly escaped.
static QString canonicalJson(const QVariant &val)
{
    switch (val.type()) {
    case QVariant::Map: {
        QVariantMap map = val.toMap();
        QStringList keys = map.keys();
        keys.sort();
        QStringList items;
        foreach (const QString &k, keys) {
            items << "\"" + escapeCanonicalJsonString(k) + "\":" + canonicalJson(map[k]);
        }
        return "{" + items.join(",") + "}";
    }
    case QVariant::List:
    case QVariant::StringList: {
        QVariantList list = val.toList();
        QStringList items;
        foreach (const QVariant &v, list)
            items << canonicalJson(v);
        return "[" + items.join(",") + "]";
    }
    case QVariant::String:
        return "\"" + escapeCanonicalJsonString(val.toString()) + "\"";
    case QVariant::Int:
    case QVariant::UInt:
    case QVariant::LongLong:
    case QVariant::ULongLong:
    case QVariant::Double:
        return val.toString();
    case QVariant::Bool:
        return val.toBool() ? "true" : "false";
    case QVariant::Invalid:
        return "null";
    default: {
        if (val.isNull())
            return "null";
        return "\"" + escapeCanonicalJsonString(val.toString()) + "\"";
    }
    }
}

QString OlmManager::signJson(const QVariantMap &obj)
{
    if (!mAccount) return QString();

    // Canonical JSON per Matrix spec: copy the object, strip signatures/unsigned,
    // then serialize with sorted keys, no whitespace, correct escaping.
    QVariantMap stripped = obj;
    stripped.remove("signatures");
    stripped.remove("unsigned");

    QString canonical = canonicalJson(stripped);

    QByteArray msg = canonical.toUtf8();
    size_t sigLen = olm_account_signature_length(mAccount);
    QByteArray sig(sigLen, 0);

    size_t result = olm_account_sign(mAccount,
                                     msg.data(), msg.size(),
                                     sig.data(), sigLen);
    if (result == olm_error()) {
        log("Sign error: " + QString(olm_account_last_error(mAccount)));
        return QString();
    }

    return QString::fromLatin1(sig);
}

QByteArray OlmManager::signedBytes(const QVariantMap &obj)
{
    QVariantMap stripped = obj;
    stripped.remove("signatures");
    stripped.remove("unsigned");
    return canonicalJson(stripped).toUtf8();
}

bool OlmManager::deviceKeySecure() const
{
    return !mEd25519PublicKey.isEmpty() &&
           mDb->loadSyncState("secure_device_key") == mEd25519PublicKey;
}

bool OlmManager::verifySignedJson(const QVariantMap &obj, const QString &userId,
                                  const QString &deviceId, const QString &ed25519Key)
{
    QByteArray sig = obj["signatures"].toMap()[userId].toMap()
                        ["ed25519:" + deviceId].toString().toLatin1();
    QByteArray key = ed25519Key.toLatin1();
    if (sig.isEmpty() || key.isEmpty()) return false;

    QByteArray msg = signedBytes(obj);

    QByteArray mem(olm_utility_size(), 0);
    OlmUtility *utility = olm_utility(mem.data());
    size_t result = olm_ed25519_verify(utility,
                                       key.constData(), key.size(),
                                       msg.constData(), msg.size(),
                                       sig.data(), sig.size());
    olm_clear_utility(utility);
    return result != olm_error();
}

// ---------------------------------------------------------------------------
// Outbound Megolm sessions
// ---------------------------------------------------------------------------

QString OlmManager::createOutboundMegolmSession(const QString &roomId)
{
    size_t sessionSize = olm_outbound_group_session_size();
    OlmOutboundGroupSession *session =
        (OlmOutboundGroupSession*)malloc(sessionSize);
    olm_outbound_group_session(session);

    size_t randomLen = olm_init_outbound_group_session_random_length(session);
    QByteArray random(randomLen, 0);
    if (!fillRandom(random)) {
        free(session);
        return QString();
    }

    size_t result = olm_init_outbound_group_session(session,
                                                     (uint8_t*)random.data(),
                                                     randomLen);
    if (result == olm_error()) {
        log("Failed to create outbound session: " +
            QString(olm_outbound_group_session_last_error(session)));
        free(session);
        return QString();
    }

    // Get session ID
    size_t idLen = olm_outbound_group_session_id_length(session);
    QByteArray sessionId(idLen, 0);
    olm_outbound_group_session_id(session,
                                   (uint8_t*)sessionId.data(), idLen);

    // Get session key (to share with other devices)
    size_t keyLen = olm_outbound_group_session_key_length(session);
    QByteArray sessionKey(keyLen, 0);
    olm_outbound_group_session_key(session,
                                    (uint8_t*)sessionKey.data(), keyLen);

    QString sessionIdStr  = QString::fromLatin1(sessionId);
    QString sessionKeyStr = QString::fromLatin1(sessionKey);

    // Pickle and store
    size_t pickleLen = olm_pickle_outbound_group_session_length(session);
    QByteArray pickle(pickleLen, 0);
    QByteArray pickleKey = mPickleKey;
    olm_pickle_outbound_group_session(session,
                                       pickleKey.data(), pickleKey.size(),
                                       pickle.data(), pickleLen);

    mDb->saveOutboundMegolmSession(roomId, sessionIdStr,
                                    QString::fromLatin1(pickle), 0);

    olm_clear_outbound_group_session(session);
    free(session);

    log("Created outbound Megolm session " + sessionIdStr +
        " for room " + roomId);

    // Keep a copy for reading our own messages back from the server
    importMegolmSession(roomId, mCurve25519PublicKey, sessionIdStr, sessionKeyStr,
                        mEd25519PublicKey);

    return sessionKeyStr;
}

QString OlmManager::outboundSessionId(const QString &roomId)
{
    return mDb->loadOutboundSessionId(roomId);
}

QVariantMap OlmManager::encryptMegolmMessage(const QString &roomId,
                                              const QString &plaintext)
{
    QString sessionId;
    QString pickleStr = mDb->loadOutboundMegolmSession(roomId, sessionId);
    if (pickleStr.isEmpty()) {
        log("No outbound session for room " + roomId);
        return QVariantMap();
    }

    size_t sessionSize = olm_outbound_group_session_size();
    OlmOutboundGroupSession *session =
        (OlmOutboundGroupSession*)malloc(sessionSize);
    olm_outbound_group_session(session);

    QByteArray pickle = pickleStr.toLatin1();
    QByteArray pickleKey = mPickleKey;
    size_t r = olm_unpickle_outbound_group_session(session,
                                                    pickleKey.data(),
                                                    pickleKey.size(),
                                                    pickle.data(),
                                                    pickle.size());
    if (r == olm_error()) {
        log("Unpickle outbound session error");
        free(session);
        return QVariantMap();
    }

    QByteArray pt = plaintext.toUtf8();
    size_t ctLen = olm_group_encrypt_message_length(session, pt.size());
    QByteArray ciphertext(ctLen, 0);

    r = olm_group_encrypt(session,
                          (uint8_t*)pt.data(), pt.size(),
                          (uint8_t*)ciphertext.data(), ctLen);
    if (r == olm_error()) {
        log("Megolm encrypt error: " +
            QString(olm_outbound_group_session_last_error(session)));
        free(session);
        return QVariantMap();
    }

    // Re-pickle to save updated message index
    size_t newPickleLen = olm_pickle_outbound_group_session_length(session);
    QByteArray newPickle(newPickleLen, 0);
    olm_pickle_outbound_group_session(session,
                                       pickleKey.data(), pickleKey.size(),
                                       newPickle.data(), newPickleLen);

    uint32_t msgIndex = olm_outbound_group_session_message_index(session);
    mDb->saveOutboundMegolmSession(roomId, sessionId,
                                    QString::fromLatin1(newPickle), msgIndex);

    olm_clear_outbound_group_session(session);
    free(session);

    QVariantMap result;
    result["algorithm"]  = QString("m.megolm.v1.aes-sha2");
    result["sender_key"] = mCurve25519PublicKey;
    result["session_id"] = sessionId;
    result["ciphertext"] = QString::fromLatin1(ciphertext);
    result["device_id"]  = mDeviceId;
    return result;
}

// ---------------------------------------------------------------------------
// Olm encryption (for sending to-device messages)
// ---------------------------------------------------------------------------

QVariantMap OlmManager::encryptOlmMessage(const QString &recipientCurve25519,
                                           const QString &recipientOneTimeKey,
                                           const QString &plaintext)
{
    if (!mAccount) return QVariantMap();

    size_t sessionSize = olm_session_size();
    OlmSession *session = (OlmSession*)malloc(sessionSize);
    olm_session(session);

    QByteArray pickleKey = mPickleKey;
    bool sessionLoaded = false;
    QString sessionId;

    // Try to find existing session in DB
    QVariantList sessions = mDb->loadOlmSessions(recipientCurve25519);
    if (!sessions.isEmpty()) {
        QVariantMap s = sessions.first().toMap();
        sessionId = s["sessionId"].toString();
        QByteArray pickle = s["sessionData"].toString().toLatin1();
        size_t r = olm_unpickle_session(session,
                                         pickleKey.data(), pickleKey.size(),
                                         pickle.data(), pickle.size());
        if (r != olm_error()) {
            log("Loaded existing Olm session " + sessionId +
                " for " + recipientCurve25519);
            sessionLoaded = true;
        }
    }

    if (!sessionLoaded) {
        if (recipientOneTimeKey.isEmpty()) {
            log("No session and no OTK provided for " + recipientCurve25519);
            free(session);
            return QVariantMap();
        }

        log("Creating new outbound Olm session for " + recipientCurve25519);
        size_t randomLen = olm_create_outbound_session_random_length(session);
        QByteArray random(randomLen, 0);
        if (!fillRandom(random)) {
            olm_clear_session(session);
            free(session);
            return QVariantMap();
        }

        QByteArray recipKey  = recipientCurve25519.toUtf8();
        QByteArray recipOtk  = recipientOneTimeKey.toUtf8();

        size_t r = olm_create_outbound_session(session, mAccount,
                                               recipKey.data(), recipKey.size(),
                                               recipOtk.data(), recipOtk.size(),
                                               random.data(), randomLen);
        if (r == olm_error()) {
            log("Create outbound Olm session error: " +
                QString(olm_session_last_error(session)));
            olm_clear_session(session);
            free(session);
            return QVariantMap();
        }

        // Get new session ID
        size_t idLen = olm_session_id_length(session);
        QByteArray id(idLen, 0);
        olm_session_id(session, id.data(), idLen);
        sessionId = QString::fromLatin1(id);
        sessionLoaded = true;
    }

    // Encrypt
    QByteArray pt = plaintext.toUtf8();
    size_t msgType = olm_encrypt_message_type(session);
    size_t ctLen   = olm_encrypt_message_length(session, pt.size());
    QByteArray ciphertext(ctLen, 0);
    size_t randomLen2 = olm_encrypt_random_length(session);
    QByteArray random2(randomLen2, 0);
    if (!fillRandom(random2)) {
        olm_clear_session(session);
        free(session);
        return QVariantMap();
    }

    size_t r = olm_encrypt(session,
                            pt.data(), pt.size(),
                            random2.data(), randomLen2,
                            ciphertext.data(), ctLen);

    if (r == olm_error()) {
        log("Olm encrypt error: " + QString(olm_session_last_error(session)));
        olm_clear_session(session);
        free(session);
        return QVariantMap();
    }

    // Pickle and save session back to DB
    size_t pickleLen = olm_pickle_session_length(session);
    QByteArray newPickle(pickleLen, 0);
    olm_pickle_session(session,
                        pickleKey.data(), pickleKey.size(),
                        newPickle.data(), pickleLen);

    mDb->saveOlmSession(recipientCurve25519, sessionId,
                         QString::fromLatin1(newPickle));

    olm_clear_session(session);
    free(session);

    // Build ciphertext map keyed by recipient curve25519
    QVariantMap ctEntry;
    ctEntry["type"] = (int)msgType;
    ctEntry["body"] = QString::fromLatin1(ciphertext);

    QVariantMap ctMap;
    ctMap[recipientCurve25519] = ctEntry;

    QVariantMap result;
    result["algorithm"]  = QString("m.olm.v1.curve25519-aes-sha2");
    result["sender_key"] = mCurve25519PublicKey;
    result["ciphertext"] = ctMap;
    return result;
}

// ---------------------------------------------------------------------------
// Megolm session import
// ---------------------------------------------------------------------------

bool OlmManager::importMegolmSession(const QString &roomId,
                                      const QString &senderKey,
                                      const QString &sessionId,
                                      const QString &sessionKey,
                                      const QString &claimedEd25519)
{
    size_t sessionSize = olm_inbound_group_session_size();
    OlmInboundGroupSession *session = (OlmInboundGroupSession*)malloc(sessionSize);
    olm_inbound_group_session(session);

    QByteArray keyBytes = sessionKey.toUtf8();
    size_t result = olm_init_inbound_group_session(session,
                                                    (const uint8_t*)keyBytes.data(),
                                                    keyBytes.size());
    if (result == olm_error()) {
        log("Failed to init inbound session: " +
            QString(olm_inbound_group_session_last_error(session)));
        free(session);
        return false;
    }

    // The session ID is the session's public key. Without this check, a key could be
    // stored under the ID of someone else's messages.
    QByteArray id(olm_inbound_group_session_id_length(session), 0);
    olm_inbound_group_session_id(session, (uint8_t*)id.data(), id.size());
    if (QString::fromLatin1(id) != sessionId) {
        log("Message key does not match its ID " + sessionId);
        olm_clear_inbound_group_session(session);
        free(session);
        return false;
    }

    // Pickle and store
    size_t pickleLen = olm_pickle_inbound_group_session_length(session);
    QByteArray pickle(pickleLen, 0);
    QByteArray pickleKey = mPickleKey;
    olm_pickle_inbound_group_session(session,
                                     pickleKey.data(), pickleKey.size(),
                                     pickle.data(), pickleLen);

    mDb->saveMegolmInboundSession(roomId, senderKey, sessionId,
                                   QString::fromLatin1(pickle), claimedEd25519);

    olm_clear_inbound_group_session(session);
    free(session);

    log("Imported Megolm session " + sessionId + " for room " + roomId);
    return true;
}

// ---------------------------------------------------------------------------
// Key backup
// ---------------------------------------------------------------------------

qint64 OlmManager::megolmSessionFirstIndex(const QString &roomId, const QString &sessionId)
{
    QByteArray pickle = mDb->findMegolmInboundSession(roomId, sessionId).toLatin1();
    if (pickle.isEmpty()) return -1;

    QByteArray mem(olm_inbound_group_session_size(), 0);
    OlmInboundGroupSession *session = olm_inbound_group_session(mem.data());
    QByteArray pickleKey = mPickleKey;

    qint64 index = -1;
    if (olm_unpickle_inbound_group_session(session,
                                           pickleKey.data(), pickleKey.size(),
                                           pickle.data(), pickle.size()) != olm_error())
        index = olm_inbound_group_session_first_known_index(session);
    olm_clear_inbound_group_session(session);
    return index;
}

bool OlmManager::importExportedMegolmSession(const QString &roomId,
                                              const QString &senderKey,
                                              const QString &sessionId,
                                              const QString &sessionKey,
                                              const QString &claimedEd25519,
                                              const QStringList &forwardingChain)
{
    QByteArray mem(olm_inbound_group_session_size(), 0);
    OlmInboundGroupSession *session = olm_inbound_group_session(mem.data());

    QByteArray key = sessionKey.toLatin1();
    if (olm_import_inbound_group_session(session,
                                         (const uint8_t*)key.constData(),
                                         key.size()) == olm_error()) {
        log("Failed to import exported session " + sessionId + ": " +
            QString(olm_inbound_group_session_last_error(session)));
        olm_clear_inbound_group_session(session);
        return false;
    }

    // The session ID is the session's public key, so it must match
    QByteArray id(olm_inbound_group_session_id_length(session), 0);
    olm_inbound_group_session_id(session, (uint8_t*)id.data(), id.size());
    if (QString::fromLatin1(id) != sessionId) {
        log("Exported session does not match its ID " + sessionId);
        olm_clear_inbound_group_session(session);
        return false;
    }

    qint64 ownIndex = megolmSessionFirstIndex(roomId, sessionId);
    if (ownIndex >= 0 &&
        ownIndex <= (qint64)olm_inbound_group_session_first_known_index(session)) {
        olm_clear_inbound_group_session(session);
        return true;
    }

    QByteArray pickleKey = mPickleKey;
    QByteArray pickle(olm_pickle_inbound_group_session_length(session), 0);
    size_t result = olm_pickle_inbound_group_session(session,
                                                     pickleKey.data(), pickleKey.size(),
                                                     pickle.data(), pickle.size());
    olm_clear_inbound_group_session(session);
    if (result == olm_error()) return false;

    mDb->saveMegolmInboundSession(roomId, senderKey, sessionId,
                                  QString::fromLatin1(pickle),
                                  claimedEd25519, forwardingChain);
    return true;
}

QVariantMap OlmManager::buildKeyBackupData(const QVariantMap &session,
                                           const QString &backupPublicKey)
{
    QString senderKey   = session["senderKey"].toString();
    QStringList chain   = session["forwardingChain"].toStringList();
    QString claimedKey  = session["claimedEd25519"].toString();

    quint32 firstIndex = 0;
    QString sessionKey = exportMegolmSession(session["roomId"].toString(), senderKey,
                                             session["sessionId"].toString(), &firstIndex);
    if (sessionKey.isEmpty()) return QVariantMap();

    QVariantMap claimedKeys;
    if (!claimedKey.isEmpty())
        claimedKeys["ed25519"] = claimedKey;

    QVariantMap plain;
    plain["algorithm"]   = QString("m.megolm.v1.aes-sha2");
    plain["sender_key"]  = senderKey;
    plain["session_key"] = sessionKey;
    plain["sender_claimed_keys"] = claimedKeys;
    plain["forwarding_curve25519_key_chain"] = chain;

    std::string random, ephemeral, ciphertext, mac;
    if (!BackupCrypto::secureRandom(BackupCrypto::KEY_LENGTH, random)) {
        log("No secure random source, not encrypting for backup");
        return QVariantMap();
    }
    if (!BackupCrypto::encryptSessionData(backupPublicKey.toLatin1().constData(),
                                          canonicalJson(plain).toUtf8().constData(),
                                          random, ephemeral, ciphertext, mac))
        return QVariantMap();

    QVariantMap sessionData;
    sessionData["ephemeral"]  = QString::fromLatin1(ephemeral.data(), ephemeral.size());
    sessionData["ciphertext"] = QString::fromLatin1(ciphertext.data(), ciphertext.size());
    sessionData["mac"]        = QString::fromLatin1(mac.data(), mac.size());

    QVariantMap data;
    data["first_message_index"] = (qlonglong)firstIndex;
    data["forwarded_count"]     = chain.size();
    data["is_verified"]         = false;
    data["session_data"]        = sessionData;
    return data;
}

QString OlmManager::decryptMegolmMessage(const QString &roomId,
                                          const QString &senderKey,
                                          const QString &sessionId,
                                          const QString &ciphertext)
{
    QString pickleStr = mDb->loadMegolmInboundSession(roomId, senderKey, sessionId);
    // sender_key is deprecated in events and may be missing or differ from the
    // backup's. The session ID identifies the session on its own.
    if (pickleStr.isEmpty())
        pickleStr = mDb->findMegolmInboundSession(roomId, sessionId);
    if (pickleStr.isEmpty()) {
        log("No inbound session found for " + sessionId);
        return QString();
    }

    size_t sessionSize = olm_inbound_group_session_size();
    OlmInboundGroupSession *session = (OlmInboundGroupSession*)malloc(sessionSize);
    olm_inbound_group_session(session);

    QByteArray pickle = pickleStr.toLatin1();
    QByteArray pickleKey = mPickleKey;
    olm_unpickle_inbound_group_session(session,
                                       pickleKey.data(), pickleKey.size(),
                                       pickle.data(), pickle.size());

    QByteArray ct = ciphertext.toUtf8();
    size_t maxPlainLen = olm_group_decrypt_max_plaintext_length(session,
                                                                 (uint8_t*)ct.data(),
                                                                 ct.size());
    if (maxPlainLen == olm_error()) {
        log("Decrypt length error: " +
            QString(olm_inbound_group_session_last_error(session)));
        free(session);
        return QString();
    }

    QByteArray plaintext(maxPlainLen, 0);
    QByteArray ct2 = ciphertext.toUtf8(); // olm_group_decrypt modifies buffer
    uint32_t messageIndex = 0;
    size_t plainLen = olm_group_decrypt(session,
                                        (uint8_t*)ct2.data(), ct2.size(),
                                        (uint8_t*)plaintext.data(), maxPlainLen,
                                        &messageIndex);

    olm_clear_inbound_group_session(session);
    free(session);

    if (plainLen == olm_error()) {
        log("Decrypt error");
        return QString();
    }

    return QString::fromUtf8(plaintext.data(), plainLen);
}

QString OlmManager::exportMegolmSession(const QString &roomId,
                                         const QString &senderKey,
                                         const QString &sessionId,
                                         quint32 *firstIndex)
{
    QString pickleStr = mDb->loadMegolmInboundSession(roomId, senderKey, sessionId);
    if (pickleStr.isEmpty()) return QString();

    size_t sessionSize = olm_inbound_group_session_size();
    OlmInboundGroupSession *session = (OlmInboundGroupSession*)malloc(sessionSize);
    olm_inbound_group_session(session);

    QByteArray pickle = pickleStr.toUtf8();
    QByteArray pickleKey = mPickleKey;
    if (olm_unpickle_inbound_group_session(session,
                                           pickleKey.data(), pickleKey.size(),
                                           pickle.data(), pickle.size()) == olm_error()) {
        log("Failed to unpickle session " + sessionId);
        olm_clear_inbound_group_session(session);
        free(session);
        return QString();
    }

    // Sessions we joined part-way through can't be exported from index 0
    quint32 index = olm_inbound_group_session_first_known_index(session);
    if (firstIndex) *firstIndex = index;

    size_t keyLen = olm_export_inbound_group_session_length(session);
    QByteArray key(keyLen, 0);
    size_t result = olm_export_inbound_group_session(session,
                                                      (uint8_t*)key.data(), keyLen,
                                                      index);

    olm_clear_inbound_group_session(session);
    free(session);

    if (result == olm_error()) return QString();
    return QString::fromLatin1(key);
}

// ---------------------------------------------------------------------------
// To-device event processing
// ---------------------------------------------------------------------------

QString OlmManager::processToDeviceEvent(const QVariantMap &event)
{
    QString type = event["type"].toString();

    if (type != "m.room.encrypted") {
        // Not encrypted - return content as-is for future use
        return QString();
    }

    QVariantMap content   = event["content"].toMap();
    QString algorithm     = content["algorithm"].toString();

    if (algorithm != "m.olm.v1.curve25519-aes-sha2") {
        log("Unsupported to-device algorithm: " + algorithm);
        return QString();
    }

    // ciphertext is a map of recipientCurve25519Key -> {type, body}
    QVariantMap ciphertext = content["ciphertext"].toMap();

    // Find our key in the map
    if (!ciphertext.contains(mCurve25519PublicKey)) {
        log("To-device message not addressed to us");
        return QString();
    }

    QVariantMap ourCt  = ciphertext[mCurve25519PublicKey].toMap();
    int msgType        = ourCt["type"].toInt();
    QString body       = ourCt["body"].toString();
    QString senderKey  = content["sender_key"].toString();

    log("Decrypting to-device Olm message type " + QString::number(msgType) +
        " from " + senderKey);

    return decryptOlmMessage(senderKey, body, msgType);
}

// ---------------------------------------------------------------------------
// Olm 1:1 decrypt (for to-device messages like m.room_key)
// ---------------------------------------------------------------------------

// Returns the plaintext length, or olm_error(). Failure leaves session usable.
static size_t olmDecrypt(OlmSession *session, int messageType,
                         const QByteArray &ciphertext, QByteArray &plaintext)
{
    QByteArray ct = ciphertext; // libolm destroys its input
    size_t maxLen = olm_decrypt_max_plaintext_length(session, messageType, ct.data(), ct.size());
    if (maxLen == olm_error()) return olm_error();
    plaintext = QByteArray(maxLen, 0);
    ct = ciphertext;
    return olm_decrypt(session, messageType, ct.data(), ct.size(), plaintext.data(), maxLen);
}

QString OlmManager::decryptOlmMessage(const QString &senderKey,
                                       const QString &ciphertext,
                                       int messageType)
{
    if (!mAccount) return QString();

    size_t sessionSize = olm_session_size();
    OlmSession *session = (OlmSession*)malloc(sessionSize);
    olm_session(session);

    QByteArray pickleKey = mPickleKey;
    bool sessionLoaded = false;
    QString sessionId;

    QByteArray ct = ciphertext.toUtf8();

    QByteArray plaintext;
    size_t plainLen = olm_error();

    // Try every session we have with this device. There can be several, when
    // both sides started one, and only decrypting shows which one it is.
    foreach (const QVariant &sv, mDb->loadOlmSessions(senderKey)) {
        QVariantMap s = sv.toMap();
        QByteArray pickle = s["sessionData"].toString().toLatin1();
        olm_clear_session(session);
        session = olm_session(session);
        if (olm_unpickle_session(session,
                                 pickleKey.data(), pickleKey.size(),
                                 pickle.data(), pickle.size()) == olm_error())
            continue;

        if (messageType == 0) {
            QByteArray ctCopy = ct;
            if (olm_matches_inbound_session(session, ctCopy.data(), ctCopy.size()) != 1)
                continue;
        }
        plainLen = olmDecrypt(session, messageType, ct, plaintext);
        if (plainLen != olm_error()) {
            sessionId = s["sessionId"].toString();
            sessionLoaded = true;
            log("Using existing Olm session " + sessionId + " for " + senderKey);
            break;
        }
    }

    if (!sessionLoaded && messageType == 0) {
        // PRE_KEY message for a session we don't have yet
        olm_clear_session(session);
        session = olm_session(session);
        QByteArray senderKeyBytes = senderKey.toUtf8();
        QByteArray ctCopy = ct;
        size_t r = olm_create_inbound_session_from(session, mAccount,
                                                    senderKeyBytes.data(),
                                                    senderKeyBytes.size(),
                                                    ctCopy.data(),
                                                    ctCopy.size());
        if (r == olm_error()) {
            log("Create inbound session error: " +
                QString(olm_session_last_error(session)));
            olm_clear_session(session);
            free(session);
            return QString();
        }

        plainLen = olmDecrypt(session, messageType, ct, plaintext);
        if (plainLen == olm_error()) {
            log("Olm decrypt error: " + QString(olm_session_last_error(session)));
            olm_clear_session(session);
            free(session);
            return QString();
        }

        // Get session ID
        size_t idLen = olm_session_id_length(session);
        QByteArray id(idLen, 0);
        olm_session_id(session, id.data(), idLen);
        sessionId = QString::fromLatin1(id);
        sessionLoaded = true;

        // Remove the used one-time key from our account
        olm_remove_one_time_keys(mAccount, session);

        // Re-pickle account to persist the used key removal
        size_t accountPickleLen = olm_pickle_account_length(mAccount);
        QByteArray accountPickle(accountPickleLen, 0);
        olm_pickle_account(mAccount, pickleKey.data(), pickleKey.size(),
                           accountPickle.data(), accountPickleLen);
        mDb->saveOwnDeviceKeys(mDeviceId, mEd25519PublicKey, mCurve25519PublicKey,
                               QString::fromLatin1(accountPickle), "");

        log("Created new inbound Olm session " + sessionId + " from " + senderKey);
    }

    if (!sessionLoaded) {
        log("Could not find a session for Olm message from " + senderKey);
        olm_clear_session(session);
        free(session);
        return QString();
    }

    // Pickle and save session back to DB
    size_t pickleLen = olm_pickle_session_length(session);
    QByteArray newPickle(pickleLen, 0);
    olm_pickle_session(session,
                        pickleKey.data(), pickleKey.size(),
                        newPickle.data(), pickleLen);

    mDb->saveOlmSession(senderKey, sessionId,
                         QString::fromLatin1(newPickle));

    olm_clear_session(session);
    free(session);

    return QString::fromUtf8(plaintext.data(), plainLen);
}
