#ifndef OLMMANAGER_HPP
#define OLMMANAGER_HPP

#include <QObject>
#include <QString>
#include <QVariantMap>
#include <QStringList>
#include <QByteArray>

// libolm C API
#include <olm/olm.h>

class Database;

class OlmManager : public QObject
{
    Q_OBJECT

public:
    explicit OlmManager(Database *db, QObject *parent = 0);
    virtual ~OlmManager();

    // Opens the stored keys. New ones are only made if newLogin is set: in an account that is
    // in use they would replace its keys for good, also if those could be opened another time.
    bool initialize(const QString &userId, const QString &deviceId, bool newLogin);

    // What the stored keys are locked with. Before initialize(), and never changed while in use.
    void setPickleKey(const QByteArray &key) { mPickleKey = key; }
    // The one in accounts whose keys are not locked with a key of their own
    static QByteArray oldPickleKey() { return "matrixclient_pickle_key"; }

    // Clears all in-memory state and the Olm account
    void reset();

    // Returns true if we have keys ready
    bool isInitialized() const { return mInitialized; }

    // Our own device keys for upload to homeserver
    QString deviceId() const    { return mDeviceId; }
    QString ed25519Key() const  { return mEd25519PublicKey; }
    QString curve25519Key() const { return mCurve25519PublicKey; }

    // Build the /keys/upload JSON payload
    QVariantMap buildKeysUploadPayload();

    // Generate and return signed one-time keys ready for upload
    // count: how many to generate (server recommends keeping ~50 uploaded)
    QVariantMap generateOneTimeKeys(int count = 50);

    // A signed key that the server gives out when it has no one-time keys left. Unlike
    // those it can be used more than once. The one before it keeps working until
    // forgetOldFallbackKey().
    QVariantMap fallbackKey();
    void forgetOldFallbackKey();

    // Store new keys. Needed before they are uploaded: if the app is closed before the
    // server's answer, others may already be using them.
    bool saveAccount();

    // Mark generated keys as successfully uploaded to the server
    void markOneTimeKeysAsPublished();

    // Track how many one-time keys the server has for us
    int uploadedOneTimeKeyCount() const;
    void setUploadedOneTimeKeyCount(int count);
    bool needsMoreOneTimeKeys() const;

    // Sign a JSON object with our Ed25519 key
    // Returns the base64 signature string
    QString signJson(const QVariantMap &obj);

    // The exact bytes that signatures of obj cover
    static QByteArray signedBytes(const QVariantMap &obj);

    // False if this device's identity was made by an app version that used a
    // predictable random generator
    bool deviceKeySecure() const;

    // Check that obj is signed by the given device's Ed25519 key
    bool verifySignedJson(const QVariantMap &obj, const QString &userId,
                          const QString &deviceId, const QString &ed25519Key);

    // Process a to-device event from sync - returns decrypted payload or empty
    // Handles finding our key in the ciphertext map automatically
    QString processToDeviceEvent(const QVariantMap &event);

    // Decrypt an Olm-encrypted message (for to-device events)
    QString decryptOlmMessage(const QString &senderKey,
                              const QString &ciphertext,
                              int messageType);

    // Decrypt a Megolm-encrypted room message
    QString decryptMegolmMessage(const QString &roomId,
                                 const QString &senderKey,
                                 const QString &sessionId,
                                 const QString &ciphertext);

    // Import a new inbound Megolm session from an m.room_key event
    bool importMegolmSession(const QString &roomId,
                             const QString &senderKey,
                             const QString &sessionId,
                             const QString &sessionKey,
                             const QString &claimedEd25519 = QString());

    // Import a session in session-export format (as found in key backups).
    // A session we already hold is only replaced by one that reaches further back.
    bool importExportedMegolmSession(const QString &roomId,
                                     const QString &senderKey,
                                     const QString &sessionId,
                                     const QString &sessionKey,
                                     const QString &claimedEd25519,
                                     const QStringList &forwardingChain);

    // First message index our stored copy of a session can decrypt, -1 if none
    qint64 megolmSessionFirstIndex(const QString &roomId, const QString &sessionId);

    // Export an inbound Megolm session key, from the earliest index we have
    QString exportMegolmSession(const QString &roomId,
                                const QString &senderKey,
                                const QString &sessionId,
                                quint32 *firstIndex = 0);

    // Build the KeyBackupData object for one session, encrypted to the backup's
    // public key. session is an entry of Database::loadAllMegolmInboundSessions().
    // Returns an empty map on failure.
    QVariantMap buildKeyBackupData(const QVariantMap &session,
                                   const QString &backupPublicKey);

    // Create a new outbound Megolm session for a room
    // Returns the session key to share with other devices
    QString createOutboundMegolmSession(const QString &roomId);

    // Encrypt a message using the room's outbound Megolm session
    // Returns a map with: algorithm, sender_key, session_id, ciphertext
    QVariantMap encryptMegolmMessage(const QString &roomId,
                                     const QString &plaintext);

    // Get current outbound session ID for a room (empty if none)
    QString outboundSessionId(const QString &roomId);

    // Encrypt a payload with Olm for sending to a specific device
    // If recipientCurve25519 is provided, we try to use an existing session.
    // If not found, and recipientOneTimeKey is provided, we create a new one.
    // Returns a map with: algorithm, sender_key, ciphertext{deviceKey: {type, body}}
    QVariantMap encryptOlmMessage(const QString &recipientCurve25519,
                                  const QString &recipientOneTimeKey,
                                  const QString &plaintext);

private:
    bool generateKeys(const QString &userId, const QString &deviceId);
    bool loadKeys();
    QString toBase64(const QByteArray &data);
    QByteArray fromBase64(const QString &b64);
    void log(const QString &msg);

    Database *mDb;
    OlmAccount *mAccount;
    QByteArray mPickleKey;
    bool mInitialized;
    int mUploadedOneTimeKeyCount;

    QString mUserId;
    QString mDeviceId;
    QString mEd25519PublicKey;
    QString mCurve25519PublicKey;
};

#endif
