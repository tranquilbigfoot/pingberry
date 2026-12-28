#ifndef DATABASE_HPP
#define DATABASE_HPP

#include <QObject>
#include <QtSql/QSqlDatabase>
#include <QtSql/QSqlQuery>
#include <QtSql/QSqlError>
#include <QVariantList>
#include <QVariantMap>
#include <QStringList>
#include <stdint.h>

class Database : public QObject
{
    Q_OBJECT

public:
    explicit Database(QObject *parent = 0);
    virtual ~Database();

    // Closes the one that was open
    bool open(const QString &path);
    // The room whose ID occurs in text, from a database that isn't in use
    static QString findRoomIn(const QString &path, const QString &text);
    void close();
    bool isOpen() const;
    // Versions, and how the last migration went, for the debug log
    QString status() const { return mStatus; }

    // Rooms
    // Returns true if the room is new. An existing room is left alone.
    bool saveRoom(const QString &roomId, const QString &displayName);
    void updateRoomName(const QString &roomId, const QString &displayName);
    // Newest message first. Each has roomId, displayName, avatarUrl (missing if
    // it was never looked up), and lastBody, lastType, lastSender and lastTime,
    // which are empty or 0 without messages.
    QVariantList loadRooms();
    QVariantMap loadRoom(const QString &roomId);
    // Spaces are rooms that group other rooms
    bool setSpace(const QString &roomId);   // false if there is no such room
    QStringList loadSpaces();
    // child may be a room we are not in
    void saveSpaceChild(const QString &spaceId, const QString &childId, bool present);
    QStringList loadSpaceChildren(const QString &spaceId);
    void saveRoomAvatar(const QString &roomId, const QString &avatarUrl);
    void saveRoomMember(const QString &roomId, const QString &userId);
    QStringList loadRoomMembers(const QString &roomId);
    void removeRoomMember(const QString &roomId, const QString &userId);
    void clearRoomMembers(const QString &roomId);
    // Display names and pictures, per room. Empty means that there is none.
    void saveMember(const QString &roomId, const QString &userId, const QString &name,
                    const QString &avatarUrl);
    // Null if we never looked
    QString loadMemberAvatar(const QString &roomId, const QString &userId);
    // The one that was saved last in any room, or empty
    QString latestAvatar(const QString &userId);
    // Null if we never looked. shared is set if someone else uses it as well.
    QString loadMemberName(const QString &roomId, const QString &userId, bool *shared = 0);
    // Reactions to messages. key is usually an emoji.
    void saveReaction(const QString &roomId, const QString &eventId, const QString &targetId,
                      const QString &sender, const QString &key, qint64 timestamp);
    // Returns the message it belonged to, or empty if it wasn't a reaction
    QString removeReaction(const QString &roomId, const QString &eventId);
    // eventId, sender and key, the oldest first
    QVariantList loadReactions(const QString &roomId, const QString &targetId);
    // Edits, each an event of its own that replaces the text of a message. A null
    // body means that it is still locked.
    void saveEdit(const QString &roomId, const QString &eventId, const QString &targetId,
                  const QString &sender, const QString &body, qint64 timestamp, bool encrypted);
    // The message that an edit is for, or empty if it isn't an edit
    QString loadEditTarget(const QString &roomId, const QString &eventId);
    QString removeEdit(const QString &roomId, const QString &eventId);
    // Don't show this event as a message. A locked one is kept, for its key.
    void hideEdit(const QString &eventId, bool locked);
    // Give a message the text of its latest edit, or its own if there is none.
    // Returns true if that changed it.
    bool applyEdits(const QString &roomId, const QString &eventId, const QString &ownId,
                    bool roomEncrypted);
    // Leaves only a note that something was here. Returns false if there was
    // nothing to delete. url is the picture or recording it had.
    bool markDeleted(const QString &roomId, const QString &eventId, QString &url);
    // As in loadMessages(), empty if it isn't shown
    QVariantMap loadMessage(const QString &roomId, const QString &eventId);
    // roomId, sender, algorithm, msgType, and the sender key of the room key that
    // decrypts it, if we have it
    QVariantMap loadMessageOrigin(const QString &eventId);

    // Delete a room with its members, messages and outbound key. Returns true
    // if it existed.
    bool deleteRoom(const QString &roomId);
    QStringList loadMediaUrls(const QString &roomId);
    // What we sent ourselves, encrypted or not. We don't keep the keys for it.
    QStringList loadSentMediaUrls(const QString &ownId);

    // Invites. Entries have roomId, name, inviter and direct.
    void saveInvite(const QString &roomId, const QString &name,
                    const QString &inviter, bool direct, bool space);
    QVariantMap loadInvite(const QString &roomId);
    QVariantList loadInvites();
    // Returns true if there was one
    bool removeInvite(const QString &roomId);

    // Messages
    void saveMessage(const QString &roomId,
                     const QString &eventId,
                     const QString &sender,
                     const QString &body,
                     qint64 timestamp,
                     const QString &msgType = "m.text",
                     const QString &url = QString(),
                     int duration = 0,
                     const QString &algorithm = QString(),
                     const QString &senderKey = QString(),
                     const QString &sessionId = QString(),
                     const QString &ciphertext = QString());
    bool messageExists(const QString &eventId);
    // The preview of a video. info is what is needed to decrypt it, as JSON, or empty.
    void saveThumbnail(const QString &eventId, const QString &url, const QString &info);
    QString loadThumbnailInfo(const QString &url);
    // Photos have no thumbnail of their own, so what is known for the time until they are
    // loaded is in the same place: width, height and BlurHash, with spaces between them
    void savePhotoBlur(const QString &eventId, const QString &blur);
    QString loadPhotoBlur(const QString &url);
    // What a message belongs to: the one it answers and the first one of its
    // thread, either may be empty. Returns true if this is new.
    bool saveRelation(const QString &roomId, const QString &eventId, const QString &replyTo,
                      const QString &threadRoot);
    int threadSize(const QString &rootId);
    QString lastInThread(const QString &rootId);
    // The first message and the newest ones after it, as in loadMessages()
    QVariantList loadThread(const QString &roomId, const QString &rootId, int limit);
    // A message with up to count before and after it, as far as they are stored
    QVariantList loadAround(const QString &roomId, const QString &eventId, int count);
    // Messages that contain the text, the newest first
    QVariantList searchMessages(const QString &roomId, const QString &text, int limit);
    // Apps used to repeat the message they answer: "> <@anna:example.org> Hi\n\nHello"
    static QString withoutQuote(const QString &body);
    // The newest messages, not older than since. Oldest first, as below.
    // Without the answers in threads, like loadOlderMessages()
    QVariantList loadMessages(const QString &roomId, int limit, qint64 since);
    // Which of the newest messages of others are in a thread: threadRoot and eventId
    QVariantList newInThreads(const QString &roomId, const QString &ownId, int count);
    // The ones just before a given message, not older than since
    QVariantList loadOlderMessages(const QString &roomId, qint64 beforeTime,
                                   const QString &beforeId, qint64 since, int limit);
    // Rooms with unread messages, and how many. 1 for those that are only marked as unread.
    QVariantMap loadUnreadCounts();
    // Messages still shown as locked, for one session or a whole room
    QVariantList loadUndecryptedMessages(const QString &sessionId);
    QVariantList loadUndecryptedMessagesInRoom(const QString &roomId);
    // The message a media URL came from. Empty if there is none.
    QVariantMap loadMessageByUrl(const QString &url);
    void updateDecryptedMessage(const QString &eventId, const QString &body,
                                const QString &msgType, const QString &url,
                                int duration);
    // The HTML of a message or an edit. An unencrypted one never replaces an encrypted one.
    void saveFormat(const QString &roomId, const QString &eventId, const QString &html, bool encrypted);
    // People whose messages are kept, but not shown
    void saveBlocked(const QStringList &userIds);
    QStringList loadBlocked();
    // The text from before any edits, which stay in place
    void updateOriginalBody(const QString &eventId, const QString &body);
    void markMessageRead(const QString &eventId);
    // How far someone has read. thread is "main", the first message of a thread, or empty
    // if it counts for everything.
    struct Receipt {
        QString userId, thread;
        qint64 upTo;    // the time of the last message they have read, 0 if not known
        qint64 readAt;
    };
    // upTo is only used if eventId isn't stored. An older one never replaces a newer one.
    void saveReceipt(const QString &roomId, const QString &userId, const QString &thread,
                     const QString &eventId, qint64 upTo, qint64 readAt);
    QList<Receipt> loadReceipts(const QString &roomId); // the latest first
    // False if the message isn't stored. threadRoot is empty in the main chat.
    bool loadMessagePlace(const QString &eventId, QString &sender, qint64 &timestamp,
                          QString &threadRoot);
    void clearAll();
    qint64 getMaxTimestamp(const QString &roomId);

    // Messages from others in a room that are newer than an event, or than time
    // if the event isn't stored
    int countNewerMessages(const QString &roomId, const QString &ownId,
                           const QString &eventId, qint64 time);
    QString latestEventId(const QString &roomId);

    // Sync token
    void saveSyncToken(const QString &token);
    QString loadSyncToken();
    // Whether there are encryption keys of this device, and whether key opens them
    bool hasOwnKeys();
    bool keysOpenWith(const QByteArray &key);
    // Lock all encryption keys with another key. Either all of them or, if anything goes wrong,
    // none. Those that could not be opened before are left as they are, and counted.
    bool relockKeys(const QByteArray &oldKey, const QByteArray &newKey, int *relocked, int *unreadable);

    void saveSyncState(const QString &key, const QString &value);
    QString loadSyncState(const QString &key);
    void removeSyncState(const QString &key);
    // Those whose key starts with prefix, by the rest of the key
    QMap<QString, QString> loadSyncStates(const QString &prefix);
    QStringList loadEncryptedRooms();

    // E2EE - Own device keys
    void saveOwnDeviceKeys(const QString &deviceId,
                           const QString &ed25519Pub,
                           const QString &curve25519Pub,
                           const QString &ed25519Priv,
                           const QString &curve25519Priv);
    QVariantMap loadOwnDeviceKeys();

    // E2EE - Megolm inbound sessions
    void saveMegolmInboundSession(const QString &roomId,
                                  const QString &senderKey,
                                  const QString &sessionId,
                                  const QString &sessionData,
                                  const QString &claimedEd25519 = QString(),
                                  const QStringList &forwardingChain = QStringList());
    QString loadMegolmInboundSession(const QString &roomId,
                                     const QString &senderKey,
                                     const QString &sessionId);
    // Same, when the sender key is not known. Empty if not found.
    QString findMegolmInboundSession(const QString &roomId,
                                     const QString &sessionId);
    QVariantList loadAllMegolmInboundSessions();
    // The keys that are not in this version of the key backup
    QVariantList loadKeysToBackUp(const QString &version, int limit);
    int countKeysToBackUp(const QString &version);
    // savedAt: from loadKeysToBackUp(), or 0
    void markBackedUp(const QString &roomId, const QString &sessionId, const QString &version,
                      qint64 savedAt = 0);

    // Group many writes into one transaction
    // Can be nested: only the outermost commit writes anything
    void beginTransaction();
    bool commitTransaction(); // false if nothing was saved
    void rollbackTransaction();

    // E2EE - Megolm outbound sessions
    void saveOutboundMegolmSession(const QString &roomId,
                                   const QString &sessionId,
                                   const QString &sessionData,
                                   uint32_t messageIndex);
    QString loadOutboundMegolmSession(const QString &roomId,
                                      QString &sessionIdOut);
    QString loadOutboundSessionId(const QString &roomId);
    void clearOutboundMegolmSession(const QString &roomId);
    void clearOutboundMegolmSessions(); // of all rooms
    // Whether keys of our account were proven on this phone, see MatrixApi::trustOwnKey()
    bool hasTrustedKeys();
    // Usable = its key reached everyone, and it is not due for replacement
    void markOutboundSessionShared(const QString &roomId, const QString &sessionId);
    bool outboundSessionUsable(const QString &roomId);

    // E2EE - Other users' device keys
    void saveDeviceKey(const QString &userId,
                       const QString &deviceId,
                       const QString &ed25519Key,
                       const QString &curve25519Key,
                       bool verified);
    // The signing keys of other people, as first seen. changed: tell the user about it.
    QString loadIdentity(const QString &userId);
    void saveIdentity(const QString &userId, const QString &masterKey, bool changed);
    QStringList loadIdentityUsers();
    // Those whose key changed, or who have no verified device, until the user has seen it
    QStringList loadChangedIdentities();
    QStringList loadUnreachable();
    void noteIdentitySeen(const QString &userId);
    void noteUnreachableSeen(const QString &userId, bool seen);
    // Whether the owner has verified the device with this key: 1 or 0, or -1 if
    // we don't know the device or haven't checked
    int deviceVerified(const QString &userId, const QString &curve25519Key);
    QVariantList loadDeviceKeys(const QString &userId);
    void clearDeviceKeys(const QString &userId);

    // E2EE - Olm sessions
    void saveOlmSession(const QString &deviceKey,
                        const QString &sessionId,
                        const QString &sessionData);
    QVariantList loadOlmSessions(const QString &deviceKey);

private:
    QVariantList querySessions(const QString &condition, const QString &version, int limit);
    // blockedToo: also from people who are blocked
    QVariantList queryMessages(const QString &condition, const QVariantMap &values, int limit,
                               bool blockedToo = false);
    QVariantList queryRooms(const QString &where, const QString &roomId);
    QVariantList queryUndecryptedMessages(const QString &column, const QString &value);
    bool migrate();
    void log(const QString &msg);

    QSqlDatabase mDb;
    QString mStatus;
    QString mConnection;    // its name; there is one for each account that is open
    int mTransactionDepth;
};

#endif
