#ifndef MATRIXAPI_HPP
#define MATRIXAPI_HPP

#include <QObject>
#include <QFutureWatcher>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSslError>
#include <QVariantList>
#include <QVariantMap>
#include <QScriptEngine>
#include <QSettings>
#include <QTime>
#include <QTimer>
#include <QSet>
#include <QMap>
#include <QPointer>
#include <QPair>
#include <string>
#include "AccountFiles.hpp"
#include "Database.hpp"
#include "MediaWorker.hpp"
#include "OlmManager.hpp"
#include "SasVerification.hpp"

class MatrixApi : public QObject
{
    Q_OBJECT

    Q_PROPERTY(bool loggedIn READ loggedIn NOTIFY loggedInChanged)
    Q_PROPERTY(QString userId READ userId NOTIFY userIdChanged)
    // We are on the server where people are named after their PIN, see Pin.hpp
    Q_PROPERTY(bool usesPins READ usesPins NOTIFY userIdChanged)
    // A new account whose recovery key was not saved as a file yet
    Q_PROPERTY(bool recoveryPending READ recoveryPending NOTIFY recoveryPendingChanged)
    Q_PROPERTY(QString accessToken READ accessToken NOTIFY loggedInChanged)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY errorMessageChanged)
    Q_PROPERTY(QString successMessage READ successMessage NOTIFY successMessageChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(QString debugLog READ debugLog NOTIFY debugLogChanged)
    Q_PROPERTY(bool hasSavedSession READ hasSavedSession NOTIFY hasSavedSessionChanged)
    // Whether new message keys are saved in the key backup, to show to the user
    Q_PROPERTY(QString backupStatus READ backupStatus NOTIFY backupStatusChanged)
    Q_PROPERTY(QString recoveryKey READ recoveryKey WRITE setRecoveryKey NOTIFY recoveryKeyChanged)
    Q_PROPERTY(QString backupPassphrase READ backupPassphrase WRITE setBackupPassphrase NOTIFY backupPassphraseChanged)
    // Whether others can see what we have read. Our own devices always do.
    Q_PROPERTY(bool showReadReceipts READ showReadReceipts WRITE setShowReadReceipts NOTIFY showReadReceiptsChanged)
    // Names that people chose for themselves, instead of the start of their address
    Q_PROPERTY(bool showDisplayNames READ showDisplayNames WRITE setShowDisplayNames NOTIFY showDisplayNamesChanged)
    // Contacts with the name and picture that people have everywhere, instead of the ones
    // they chose for our chat
    Q_PROPERTY(bool usualLooks READ usualLooks WRITE setUsualLooks NOTIFY usualLooksChanged)
    // People who verify their devices only get message keys on those they verified. Others
    // get them on all devices.
    Q_PROPERTY(bool leaveOutUnverified READ leaveOutUnverified WRITE setLeaveOutUnverified NOTIFY leaveOutUnverifiedChanged)
    // Whether others can see that we are writing
    Q_PROPERTY(bool showTyping READ showTyping WRITE setShowTyping NOTIFY showTypingChanged)
    // Whether others can see that we are online. If not, we always look offline.
    Q_PROPERTY(bool showPresence READ showPresence WRITE setShowPresence NOTIFY showPresenceChanged)
    // The six emoji that are offered first for reacting to a message
    Q_PROPERTY(QStringList quickReactions READ quickReactions NOTIFY quickReactionsChanged)
    // Whether photos are sent without what the camera wrote into them, such as the place
    Q_PROPERTY(bool cleanPhotos READ cleanPhotos WRITE setCleanPhotos NOTIFY cleanPhotosChanged)
    // Whether the Enter key sends a message, or starts a new line in it
    Q_PROPERTY(bool enterSends READ enterSends WRITE setEnterSends NOTIFY enterSendsChanged)
    Q_PROPERTY(QObject* voicePlayer   READ voicePlayer   CONSTANT)
    Q_PROPERTY(QObject* voiceRecorder READ voiceRecorder CONSTANT)
    Q_PROPERTY(int audioPositionMs READ audioPositionMs NOTIFY audioPositionMsChanged)
    Q_PROPERTY(bool audioPlaying READ audioPlaying NOTIFY audioPlayingChanged)

public:
    // otherAccount is 0 for the account in use. With any other number, it is for that
    // account and only receives, see OtherAccounts.
    explicit MatrixApi(QObject *parent = 0, int otherAccount = 0);
    virtual ~MatrixApi();

    int accountNumber() const    { return mAccount; }
    // False until everything that was missed since the last time has arrived
    bool caughtUp() const        { return mCaughtUp; }
    bool loggedIn() const        { return !mAccessToken.isEmpty(); }
    bool usesPins() const;
    bool recoveryPending() const;
    // What belongs in the file with the recovery key
    Q_INVOKABLE QString recoveryFileText();
    QString userId() const       { return mUserId; }
    QString accessToken() const  { return mAccessToken; }
    QString errorMessage() const { return mErrorMessage; }
    QString successMessage() const { return mSuccessMessage; }
    bool loading() const         { return mLoading; }
    QString debugLog() const     { return mDebugLog; }
    bool hasSavedSession() const { return mHasSavedSession; }

    bool showReadReceipts() const { return mSettings->value("showReadReceipts", true).toBool(); }
    void setShowReadReceipts(bool show);
    bool showDisplayNames() const { return mSettings->value("showDisplayNames", true).toBool(); }
    void setShowDisplayNames(bool show);
    bool usualLooks() const { return mSettings->value("usualLooks", false).toBool(); }
    void setUsualLooks(bool usual);
    bool leaveOutUnverified() const { return mSettings->value("leaveOutUnverified", true).toBool(); }
    void setLeaveOutUnverified(bool leaveOut);
    bool showTyping() const { return mSettings->value("showTyping", true).toBool(); }
    void setShowTyping(bool show);
    bool enterSends() const { return mSettings->value("enterSends", true).toBool(); }
    void setEnterSends(bool sends);
    bool cleanPhotos() const { return mSettings->value("cleanPhotos", true).toBool(); }
    void setCleanPhotos(bool clean);
    bool showPresence() const { return mSettings->value("showPresence", true).toBool(); }
    void setShowPresence(bool show);
    QStringList quickReactions() const;
    // at: from 0. If another place has this emoji, the two change places.
    Q_INVOKABLE void setQuickReaction(int at, const QString &key);
    Q_INVOKABLE void resetQuickReactions();

    QObject* voicePlayer()   const { return mVoicePlayer; }
    QObject* voiceRecorder() const { return mVoiceRecorder; }
    int audioPositionMs() const { return mAudioPositionMs; }
    bool audioPlaying() const { return mAudioPlaying; }
    void setVoicePlayer(QObject *p) {
        mVoicePlayer = p;
        if (p) {
            connect(p, SIGNAL(playbackStarted(QString)),
                    this, SIGNAL(audioPlaybackStarted(QString)));
            connect(p, SIGNAL(playbackPaused(QString)),
                    this, SIGNAL(audioPlaybackPaused(QString)));
            connect(p, SIGNAL(playbackFinished()),
                    this, SIGNAL(audioPlaybackFinished()));
            connect(p, SIGNAL(positionMsChanged()),
                    this, SLOT(onAudioPositionChanged()));
            connect(p, SIGNAL(playingChanged()),
                    this, SLOT(onAudioPlayingChanged()));
        }
    }
    void setVoiceRecorder(QObject *r) { mVoiceRecorder = r; }
    
    QString recoveryKey() const    { return mRecoveryKey; }
    void setRecoveryKey(const QString &key);

    QString backupPassphrase() const { return mBackupPassphrase; }
    void setBackupPassphrase(const QString &pass);

public slots:
    void login(const QString &homeserver, const QString &username, const QString &password);
    // Make an account on our own server and log in to it. Emits signUpFailed(), or
    // errorMessage says if only the login failed.
    void signUp(const QString &pin, const QString &password, const QString &invite);
    // For a new account: make its keys, and store them on the server, locked with a new
    // recovery key. Emits recoveryCreated() or recoveryFailed(), and can be called again.
    void createRecovery();
    // The user has the file with the recovery key, so go on
    void recoverySaved();
    Q_INVOKABLE void restoreSession();
    // False if the encryption keys of this device can't be opened. Then nothing is received,
    // and keysUnreadable() follows restoreSession() and retryKeys().
    Q_INVOKABLE bool keysReady() const { return mOlm.isInitialized(); }
    Q_INVOKABLE void retryKeys();
    Q_INVOKABLE void readRecoveryKeyFromFile(const QString &filePath);
    Q_INVOKABLE void importBackupFile(const QString &filePath, const QString &passphrase);
    Q_INVOKABLE QVariantList loadRooms();
    Q_INVOKABLE QVariantList getMessages(const QString &roomId);
    // Get the messages before the given one, from this phone or the server. Emits
    // olderMessages() or olderMessagesFailed().
    Q_INVOKABLE void loadOlderMessages(const QString &roomId, double beforeTime,
                                       const QString &beforeId);
    Q_INVOKABLE bool hasOlderMessages(const QString &roomId, double beforeTime,
                                      const QString &beforeId);
    // How many chats have unread messages: direct and rooms
    Q_INVOKABLE QVariantMap unreadChats();
    Q_INVOKABLE void setCurrentRoom(const QString &roomId);
    // True if there are at least two people in the room besides us
    Q_INVOKABLE bool isGroupChat(const QString &roomId) const;
    // What to call someone in a room, depending on showDisplayNames. If we don't
    // know their name yet, memberNameChanged() follows.
    Q_INVOKABLE QString memberName(const QString &roomId, const QString &userId);
    // The address of someone's picture in a small size, for localMediaUrl(). Empty if
    // there is none, or if we don't know yet. memberNameChanged() follows then.
    Q_INVOKABLE QString memberAvatar(const QString &roomId, const QString &userId);
    // Our own. It is looked up in this room if we don't have it from another one.
    Q_INVOKABLE QString ownAvatar(const QString &roomId);
    // The name we have everywhere, not one for a single room. ownProfileChanged() says when
    // to ask again.
    Q_INVOKABLE QString ownName();
    // "encrypted", "plain", or empty if we don't know. roomEncryptionChanged()
    // follows then.
    Q_INVOKABLE QString roomEncryption(const QString &roomId);
    // What is wrong with how someone else's message was sent, such as "Not
    // encrypted", or empty. messageWarningsChanged() says when to ask again.
    Q_INVOKABLE QString messageWarning(const QString &eventId);
    // Something about the keys of people in an encrypted chat that the user should know: kind
    // ("changed" or "unreachable"), title and text, or empty. It comes back until
    // dismissKeyNote(). keyNotesChanged() says when to ask again.
    Q_INVOKABLE QVariantMap keyNote(const QString &roomId);
    Q_INVOKABLE void dismissKeyNote(const QString &roomId, const QString &kind);
    // The devices of someone in words, for their profile. Empty if we don't know them yet;
    // messageWarningsChanged() follows then.
    Q_INVOKABLE QString deviceText(const QString &userId);
    // A message as in messagesReceived(), empty if it isn't shown any more
    Q_INVOKABLE QVariantMap message(const QString &roomId, const QString &eventId);
    // Change or delete one of our own messages. messageChanged() follows, or
    // messageFailed() for an edit and actionFailed() for a deletion.
    Q_INVOKABLE void editMessage(const QString &roomId, const QString &eventId,
                                 const QString &body, const QString &txnId);
    Q_INVOKABLE void deleteMessage(const QString &roomId, const QString &eventId);
    // The reactions to a message: key, count and mine. reactionsChanged() says
    // when to ask again.
    Q_INVOKABLE QVariantList reactions(const QString &roomId, const QString &eventId);
    // Add our reaction, or take it back. May emit actionFailed().
    Q_INVOKABLE void toggleReaction(const QString &roomId, const QString &eventId, const QString &key);
    // Start an encrypted chat with someone, or join a room. address may be a
    // Matrix ID, a room alias or a matrix.to link; the server part may be left
    // out for our own. Emits newChatReady() or newChatFailed().
    // On our own server, a PIN is enough.
    Q_INVOKABLE void startDirectChat(const QString &address);
    // The user ID that a phone with this PIN gets on our own server
    Q_INVOKABLE QString pinAddress(const QString &pin) const;
    // Ask if accounts can be made there. Nothing about the phone is sent. Emits signUpChecked().
    Q_INVOKABLE void checkSignUp();
    // What was typed can be used as someone's address
    Q_INVOKABLE bool isPersonAddress(const QString &text) const;
    // Look someone up before inviting them. Emits personFound() or personNotFound().
    Q_INVOKABLE void findPerson(const QString &address);
    // A new private room, with invites for people, who are user IDs from personFound().
    // Emits newChatReady() or newChatFailed().
    Q_INVOKABLE void createRoom(const QString &name, const QVariantList &people, bool encrypted);
    // name and space say what to show until the server tells us
    // Where a link in a message leads, if it is a Matrix one: kind ("user" or "room"), id,
    // event, address for joinRoom(), and known if we are in that room. Otherwise empty.
    Q_INVOKABLE QVariantMap linkTarget(const QUrl &link);
    // Who can be mentioned with what was typed after the @: userId and name. The first
    // time, they have to be loaded, and mentionsLoaded() says when to ask again.
    Q_INVOKABLE QVariantList mentionCandidates(const QString &roomId, const QString &typed);
    // Call this before sending: whom the message with this ID mentions. people has the
    // userId and the text that stands for them, such as "@Anna". html is the text with its
    // formatting, if it has any.
    Q_INVOKABLE void setMentions(const QString &txnId, const QVariantList &people,
                                 const QString &html = QString());
    Q_INVOKABLE void joinRoom(const QString &address, const QString &name = QString(),
                              bool space = false);
    // Invites we haven't answered: roomId, name, inviter and direct.
    // Accepting emits newChatReady(); either may emit inviteFailed().
    Q_INVOKABLE QVariantList loadInvites();
    Q_INVOKABLE void acceptInvite(const QString &roomId);
    Q_INVOKABLE void declineInvite(const QString &roomId);
    // Leave a room and remove it from this phone. Emits roomLeft() or
    // leaveFailed().
    Q_INVOKABLE void leaveRoom(const QString &roomId);
    // Search the directory of our own server. Emits searchFinished().
    Q_INVOKABLE void searchPeople(const QString &term);
    Q_INVOKABLE void searchRooms(const QString &term);
    // A room as in loadRooms(), empty if it doesn't exist
    Q_INVOKABLE QVariantMap roomInfo(const QString &roomId);
    // True if there is exactly one other person in the room. People who were
    // invited count, here and in isGroupChat().
    Q_INVOKABLE bool isDirectChat(const QString &roomId) const;
    // True if a chat with one other person is a direct message, and not a group with a name of
    // its own that nobody else has joined yet. The account has a list of the direct ones.
    Q_INVOKABLE bool isDirectMessage(const QString &roomId) const;
    // Spaces group other rooms. They are left out of loadRooms(). This gives
    // roomId, displayName and unread, the number of its chats with new messages.
    Q_INVOKABLE QVariantList loadSpaces();
    // The chats we are in that belong to a space or to a space inside it. The
    // room IDs are the keys.
    Q_INVOKABLE QVariantMap spaceRooms(const QString &spaceId) const;
    Q_INVOKABLE bool isSpace(const QString &roomId) const { return mSpaces.contains(roomId); }
    // Look up the rooms of a space that we are not in. Emits spaceBrowsed().
    Q_INVOKABLE void browseSpace(const QString &spaceId);
    void fetchMessages(const QString &roomId);
    // For these three: replyTo is the message that it answers, threadRoot the first
    // message of the thread that it belongs to
    void sendMessage(const QString &roomId, const QString &body, const QString &txnId = QString(),
                     const QString &replyTo = QString(), const QString &threadRoot = QString());
    void uploadFile(const QString &roomId, const QString &filePath, const QString &txnId = QString(),
                    const QString &replyTo = QString(), const QString &threadRoot = QString(),
                    // What it is shown as: "m.file", "m.video", or empty for a photo
                    const QString &kind = QString(),
                    // A picture of the video, if there is one
                    const QString &preview = QString(),
                    // A text that goes with it
                    const QString &caption = QString());
    void sendVoiceMessage(const QString &roomId, const QString &filePath, int durationMs, const QString &txnId = QString(),
                          const QVariantList &waveform = QVariantList(),
                          const QString &replyTo = QString(), const QString &threadRoot = QString());
    // Messages of a chat that could not be sent, the oldest first, as in messagesReceived()
    // and with a txnId. They are only kept while the app is open.
    Q_INVOKABLE QVariantList failedMessages(const QString &roomId) const;
    // What was typed in a chat or in one of its threads, but not sent: text, replyTo and
    // mentions as in setMentions(). Empty if there is nothing. The one of a chat is also in
    // roomInfo() and loadRooms(), as "draft"; draftChanged() says when to look.
    Q_INVOKABLE QVariantMap loadDraft(const QString &roomId, const QString &threadRoot);
    Q_INVOKABLE void saveDraft(const QString &roomId, const QString &threadRoot, const QString &text,
                               const QString &replyTo, const QVariantList &mentions);
    // Send it again. It has the same transaction ID, so if the server did get it the first
    // time, it doesn't appear twice. Returns false if there is no such message.
    Q_INVOKABLE bool sendAgain(const QString &txnId);
    Q_INVOKABLE void forgetFailed(const QString &txnId);
    // What to show of a message that another one refers to: name and text. If we
    // don't have it yet, messageLoaded() says when to ask again.
    Q_INVOKABLE QVariantMap quote(const QString &roomId, const QString &eventId);
    // "Anna is typing...", or empty. typingChanged() says when to ask again.
    Q_INVOKABLE QString typingText(const QString &roomId);
    // Something was typed. Others see it until we send it or pause for a while.
    Q_INVOKABLE void noteTyping(const QString &roomId);
    static QString mimeType(const QString &path); // by the ending of its name
    // The text of a ping. Other apps show it as any other message.
    Q_INVOKABLE static QString pingText() { return "PING!!!"; }
    // A message and the ones around it. Emits aroundLoaded(), with none if it doesn't
    // exist.
    Q_INVOKABLE void loadAround(const QString &roomId, const QString &eventId);
    // Messages with this text on the phone, the newest first, with name
    Q_INVOKABLE QVariantList searchMessages(const QString &roomId, const QString &text);
    // Get more of them, so that searchMessages() finds more: if the server can read
    // the chat, it searches everything. Otherwise this loads older messages. Emits
    // searchExtended().
    Q_INVOKABLE void extendSearch(const QString &roomId, const QString &text);
    // Look up who is in a room and what it is about. Emits roomDetailsLoaded().
    Q_INVOKABLE void loadRoomDetails(const QString &roomId);
    // What a room notifies about: "all", "mentions" or "none". It is kept by the
    // server, so it counts for other apps too. notificationsChanged() follows, or
    // actionFailed() as well if it didn't work.
    Q_INVOKABLE QString notificationMode(const QString &roomId) const;
    Q_INVOKABLE void setNotificationMode(const QString &roomId, const QString &mode);
    // No notifications from a room until then, only on this phone. 0 ends it, and is what
    // mutedUntil() returns if there is none. notificationsChanged() follows.
    Q_INVOKABLE void muteUntil(const QString &roomId, double until);
    Q_INVOKABLE double mutedUntil(const QString &roomId);
    // address is as for startDirectChat(). Emits invited() or actionFailed().
    Q_INVOKABLE void inviteToRoom(const QString &roomId, const QString &address);
    // If a room was replaced by a newer one: replaced, and the roomId of the new one with
    // an address for joinRoom(). Those two are empty if it doesn't say which.
    // roomReplaced() tells when that changes.
    Q_INVOKABLE QVariantMap roomReplacement(const QString &roomId);
    // Marked as unread by the user, here or in another app. Reading the chat ends it.
    Q_INVOKABLE bool markedUnread(const QString &roomId);
    // Mark a chat as unread, or as read. roomPreviewChanged() or roomRead() follow, but not
    // before this returns, so that it can be called from the row of the chat.
    Q_INVOKABLE void setUnread(const QString &roomId, bool unread);
    // Pinned messages, the newest pin first: eventId, name, text and timestamp. Those we
    // don't have yet are loaded, and messageLoaded() says when to ask again.
    Q_INVOKABLE QVariantList pinnedMessages(const QString &roomId);
    Q_INVOKABLE int pinnedCount(const QString &roomId) { return pinnedIds(roomId).size(); }
    Q_INVOKABLE bool isPinned(const QString &roomId, const QString &eventId)
        { return pinnedIds(roomId).contains(eventId); }
    // pinsChanged() follows, or actionFailed()
    Q_INVOKABLE void setPinned(const QString &roomId, const QString &eventId, bool pinned);
    // Our own name and picture: the usual ones, or with a roomId those in that room. Emits
    // profileLoaded() or profileFailed().
    Q_INVOKABLE void loadProfile(const QString &roomId);
    // changes has what should change: name, and picture, a file or empty to remove it. With
    // usual, a room gets the usual ones again. Emits profileSaved() or profileFailed().
    Q_INVOKABLE void saveProfile(const QString &roomId, const QVariantMap &changes);
    // The other person in a direct chat: "online", "away", or empty if offline or not known
    Q_INVOKABLE QString presenceState(const QString &roomId) const;
    // The same in words, such as "Last seen 5 min ago". Looks it up if it isn't known.
    Q_INVOKABLE QString presenceText(const QString &roomId);
    // What someone wrote about themselves, such as "At work", with their emoji in front, or
    // empty. Theirs is looked up now and then, and statusChanged() follows.
    Q_INVOKABLE QString statusMessage(const QString &userId);
    // Their pronouns and IANA time zone name, from the extended profile fields
    // (io.fsky.nyx.pronouns, m.tz or the older us.cloke.msc4175.tz), or empty.
    // Looked up like the status.
    Q_INVOKABLE QString pronouns(const QString &userId);
    Q_INVOKABLE QString timeZoneName(const QString &userId);
    // Their local time at utcMs as "HH:mm" in the phone's own format, or empty when the
    // zone is not known. The zone's offset comes from TimeZones.
    Q_INVOKABLE QString localTime(const QString &userId, double utcMs);
    // Our own: emoji and text
    Q_INVOKABLE QVariantMap ownStatus();
    // Either may be empty. Emits statusChanged(), and actionFailed() if the server doesn't
    // take it.
    Q_INVOKABLE void setOwnStatus(const QString &emoji, const QString &text);
    // The people we have direct chats with, by name: roomId, userId, name, faceUrl for
    // localMediaUrl(), presence and status
    Q_INVOKABLE QVariantList contacts();
    // name and faceUrl of one of them, depending on usualLooks
    Q_INVOKABLE QVariantMap contactLook(const QString &roomId, const QString &userId);
    // "favourite", "low" (priority) or empty, shared with other apps. setRoomTag() can be
    // called from the row of the chat, see setUnread().
    Q_INVOKABLE QString roomTag(const QString &roomId);
    Q_INVOKABLE void setRoomTag(const QString &roomId, const QString &tag);
    // People whose messages and invites we don't want to see. The account has the list, so it
    // counts in other apps too. blockedChanged() follows, or actionFailed().
    Q_INVOKABLE QStringList blockedUsers() { return mDb.loadBlocked(); }
    Q_INVOKABLE bool isBlocked(const QString &userId) const { return mBlocked.contains(userId); }
    Q_INVOKABLE void setBlocked(const QString &userId, bool blocked);
    // Tell the admins of our server about a message, or about the room if eventId is empty
    Q_INVOKABLE void report(const QString &roomId, const QString &eventId, const QString &reason);
    // How many answers a thread has, as far as we know
    Q_INVOKABLE int threadSize(const QString &rootId);
    // Which of the newest messages of others are in a thread: threadRoot and eventId
    Q_INVOKABLE QVariantList newInThreads(const QString &roomId, int count)
        { return mDb.newInThreads(roomId, mUserId, count); }
    // The first message and its answers. loadThread() gets those we don't have, and
    // emits threadLoaded().
    Q_INVOKABLE QVariantList threadMessages(const QString &roomId, const QString &rootId);
    Q_INVOKABLE void loadThread(const QString &roomId, const QString &rootId);
    // Several photos, one after the other, so that they arrive in this order and are not all
    // in memory. The caption and what it answers go with the first.
    Q_INVOKABLE void sendPhotos(const QString &roomId, const QVariantList &paths, const QVariantList &txnIds,
                                const QString &replyTo, const QString &threadRoot, const QString &caption);
    // Photos, videos and files that this account has downloaded, in bytes. They can be loaded
    // again, unlike those that we sent, so those are left out. So are the pictures of people.
    Q_INVOKABLE double mediaSize();
    Q_INVOKABLE void clearMedia();
    Q_INVOKABLE QString localMediaUrl(const QString &mxcUrl);
    // The same for a picture in the list of chats. It is asked for once the list is there, and not
    // for a day if the server doesn't have it. mediaDownloaded() follows.
    Q_INVOKABLE QString listPicture(const QString &mxcUrl);
    // The same for a picture from memberAvatar(), cut to a circle. When it is downloaded but
    // not cut yet, this is empty too. pictureReady() says when to ask again.
    Q_INVOKABLE QString roundFace(const QString &mxcUrl);
    // The same for a photo, in a size for a chat where photos are that wide
    Q_INVOKABLE QString photoPreview(const QString &mxcUrl, double width);
    // What to show until then: a blurred picture, if the sender's app added one, or empty
    Q_INVOKABLE QString photoBlur(const QString &mxcUrl);
    // Who has read a message, besides us and who wrote it. The one who read something most
    // recently comes first. readersChanged() says when to ask again.
    Q_INVOKABLE QStringList readers(const QString &roomId, const QString &eventId);
    Q_INVOKABLE void playAudio(const QString &filePath);
    Q_INVOKABLE void pauseAudio();
    Q_INVOKABLE void stopAudio();
    void startSync();
    void stopSync();
    // More one-time keys, a new fallback key, or both
    void uploadKeys(bool oneTime = true, bool fallback = true);
    void queryDeviceKeys(const QStringList &userIds);
    void fetchBackupVersion();
    // Restore room keys from the account's backup. recoveryKey is only kept if
    // it works. Always emits keyRestoreFinished().
    Q_INVOKABLE void restoreKeyBackup(const QString &recoveryKey);
    // Sign this device with the account's cross-signing key, so others see it as
    // verified. Needs a saved recovery key. Emits deviceVerifyFinished().
    // restoreKeyBackup() also does this by itself.
    Q_INVOKABLE void verifyDevice();
    // The same by comparing emoji with another device of this account, which then
    // signs this one and shares the backup key. See verification().
    Q_INVOKABLE void verifyWithDevice();
    SasVerification *verification() const { return mSas; }
    // Create a backup and upload all our room keys. Refuses if the account
    // already has a backup. Emits keyBackupCreated() with the recovery key.
    Q_INVOKABLE void createKeyBackup();
    QString backupStatus();
    // How many message keys would be lost with this phone
    Q_INVOKABLE int keysNotBackedUp();
    // Removes the account from this phone. If there is another one, it is used
    // next. Emits accountChanged(). Also ends the session on the server, unless
    // it has ended already.
    void logout(bool tellServer = true);
    // The accounts that are logged in: number, userId and current
    Q_INVOKABLE QVariantList accounts() const;
    // Use another account. The current one stays logged in, but does nothing until
    // it is used again. Emits accountChanged(), or returns false after
    // actionFailed().
    bool switchAccount(int number);
    // The same, but a moment later, so that the UI can show that it is busy.
    // accountSwitchDone() follows in any case.
    Q_INVOKABLE void requestAccount(int number);
    // Use a new account that nobody has logged in to
    Q_INVOKABLE void addAccount();
    // Go back from there
    Q_INVOKABLE void cancelAddAccount();
    Q_INVOKABLE void addToLog(const QString &text) { log(text); }
    // Part of setting up a call, see Call. callEventFailed() if it can't be sent.
    void sendCallEvent(const QString &roomId, const QString &type, const QVariantMap &content);
    // For calls as Element Call makes them, see RoomCall. A request with our login, for a path
    // on our server, or without it, for any https address. 0 if we are not logged in. The
    // caller deletes the reply, and can read it with parseJson().
    QNetworkReply *ask(const QString &method, const QString &path, const QVariantMap &body = QVariantMap());
    QNetworkReply *askOutside(const QUrl &url, const QVariantMap &body = QVariantMap());
    QVariantMap parseJson(const QByteArray &data);
    QString deviceId() const { return mOlm.deviceId(); }
    QString homeserver() const { return mHomeserver; }
    // Who is in the call of a room now, the longest first: userId, deviceId, eventId, since,
    // and service (where they get into the server for the sound). Known since the app was
    // started, or after fetchCallMembers(). callMembersChanged() follows that in any case.
    QVariantList callMembers(const QString &roomId) const;
    // Everyone else who is in the room or invited, as far as we know
    QStringList othersIn(const QString &roomId) const;
    Q_INVOKABLE void fetchCallMembers(const QString &roomId);
    // The same for the chat: the names of the others, or empty
    Q_INVOKABLE QString callPeople(const QString &roomId);
    // Encrypted for each of these devices ("userId deviceId"), if it may have our keys.
    // deviceMessageSent() follows with those that it was sent to.
    void sendToDevices(int id, const QString &type, const QVariantMap &content, const QStringList &devices);
    // Ask the server for a relay (TURN) for calls. turnServerReady() comes with the answer,
    // or with empty strings if there is none. The login is never written to the log.
    void fetchTurnServer();
    // Messages from others since the room was last opened or read elsewhere
    int unreadCount(const QString &roomId);
    // The last message of a room from loadRooms(), e.g. "You: Photo"
    QString previewText(const QVariantMap &room);
    // The known room whose ID occurs in text, or empty
    QString findRoomIn(const QString &text);
    // Sync at a slower pace, to save power
    void setInBackground(bool inBackground);
    // See NetworkWatch
    void onNetworkChanged(bool online);

signals:
    // Just now, also from our other devices. age is in ms. In an encrypted room, only
    // encrypted ones count: the server could make up others, and listen to the call.
    void callEvent(const QString &roomId, const QString &sender, const QString &type, const QVariantMap &content, double age, bool encrypted);
    void callEventFailed(const QString &type);
    void callEventSent(const QString &roomId, const QString &type, const QString &eventId);
    // The same for calls as Element Call makes them: someone started one, or declines
    void roomCallEvent(const QString &roomId, const QString &sender, const QString &type, const QVariantMap &content, double age, const QString &eventId);
    void callMembersChanged(const QString &roomId);
    // The sender and the device are proven. content has the key for the sound.
    void callKeyReceived(const QString &sender, const QString &deviceId, const QVariantMap &content);
    void deviceMessageSent(int id, const QStringList &devices);
    // The answer to fetchTurnServer(): the relay's address as "host:port", and its login.
    // All empty if the server has none or the question failed.
    void turnServerReady(const QString &server, const QString &user, const QString &password);
    void loggedInChanged();
    void keysUnreadable();
    void roomReplaced(const QString &roomId);
    void mentionsLoaded(const QString &roomId);
    void pinsChanged(const QString &roomId);
    void blockedChanged();
    // Something worked that can't be seen otherwise
    void noticed(const QString &message);
    // picture is an address for localMediaUrl(), or empty
    void profileLoaded(const QString &roomId, const QString &name, const QString &picture);
    void profileSaved(const QString &roomId);
    void profileFailed(const QString &roomId, const QString &message);
    // The usual name or picture is not what it was
    void ownProfileChanged();
    void userIdChanged();
    void errorMessageChanged();
    void successMessageChanged();
    void loadingChanged();
    void debugLogChanged();
    void hasSavedSessionChanged();
    void recoveryKeyChanged();
    void backupStatusChanged();
    void backupPassphraseChanged();
    void showReadReceiptsChanged();
    void showDisplayNamesChanged();
    void showTypingChanged();
    void usualLooksChanged();
    void leaveOutUnverifiedChanged();
    // See keyNote()
    void keyNotesChanged();
    void enterSendsChanged();
    void cleanPhotosChanged();
    void showPresenceChanged();
    void quickReactionsChanged();
    // Ask again for presenceState() and presenceText(). Without a roomId, for all chats.
    void presenceChanged(const QString &roomId);
    // See statusMessage()
    void statusChanged(const QString &userId);
    void typingChanged(const QString &roomId);
    void memberNameChanged(const QString &roomId, const QString &userId);
    void roomEncryptionChanged(const QString &roomId);
    void messageWarningsChanged();
    void reactionsChanged(const QString &roomId, const QString &eventId);
    void actionFailed(const QString &message);
    // Devices of our own account that don't get the keys to new messages. Only once for each.
    void ownDevicesLeftOut(const QString &names);
    void aroundLoaded(const QString &roomId, const QString &eventId, QVariantList messages);
    // more: if it is worth asking again. since is the time of the oldest message on
    // the phone, or 0 for all.
    void searchExtended(const QString &roomId, bool more, double since, const QString &problem);
    // details: topic, address, canInvite, problem, and members: userId, name, role,
    // invited and own
    void roomDetailsLoaded(const QString &roomId, const QVariantMap &details);
    void notificationsChanged(const QString &roomId);
    void invited(const QString &roomId, const QString &userId);
    // See quote()
    void messageLoaded(const QString &roomId, const QString &eventId);
    // There is another answer; see threadSize()
    void threadChanged(const QString &roomId, const QString &rootId);
    void threadLoaded(const QString &roomId, const QString &rootId);
    // It was edited or deleted; see message()
    void messageChanged(const QString &roomId, const QString &eventId);
    void backupImported(bool success, const QString &message);
    // Result of restoreKeyBackup(); automatic restores emit backupImported()
    void keyRestoreFinished(bool success, const QString &message);
    void deviceVerifyFinished(bool success, const QString &message);
    // The user must be shown recoveryKey so they can write it down
    void keyBackupCreated(const QString &recoveryKey);
    void roomsReceived(QVariantList rooms);
    // A room was added, or changed between direct chat and group. Reload with
    // loadRooms().
    void roomListChanged();
    void invitesChanged();
    void inviteFailed(const QString &message);
    void roomLeft(const QString &roomId);
    // Also used to say that someone else removed us
    void leaveFailed(const QString &message);
    // New messages from others, for a notification. Not for muted rooms.
    void messagesArrived(const QString &roomId, const QString &title, const QString &text);
    // Someone sent "PING!!!" just now, to get our attention. Not for muted rooms.
    void pinged(const QString &roomId);
    // Opened here, or read on another device
    void roomRead(const QString &roomId);
    // The current account is about to be removed
    void loggedOut();
    // The current account is about to be put aside for another one
    void accountClosing();
    // The files of this account are about to be opened, so nothing else may use them
    void accountOpening(int number);
    // From requestAccount()
    void accountSwitching(const QString &userId);
    void accountSwitchDone(bool success);
    // Another account is in use, or none. Nothing is loaded yet: call
    // restoreSession() if there is a hasSavedSession.
    void accountChanged();
    // There is a newer last message; see roomInfo()
    void roomPreviewChanged(const QString &roomId);
    void draftChanged(const QString &roomId);
    // The app was minimised, or the screen went off. It may be closed after that.
    void wentToBackground();
    void newChatReady(const QString &roomId);
    void newChatFailed(const QString &message);
    // state is "open", "closed" or "unreachable"
    void signUpChecked(const QString &state);
    void signUpFailed(const QString &message);
    void recoveryPendingChanged();
    void recoveryCreated();
    void recoveryFailed(const QString &message);
    void personFound(const QString &userId, const QString &name);
    void personNotFound(const QString &message);
    // results: address, name and detail. message is empty if there are any.
    void searchFinished(QVariantList results, const QString &message);
    // rooms: address, for joinRoom(), name, topic, members, space and canJoin.
    // message is empty unless there is something to say about them.
    void spaceBrowsed(QVariantList rooms, const QString &message);
    void mediaDownloaded(const QString &mxcUrl, const QString &localPath);
    void mediaFailed(const QString &mxcUrl);
    void pictureReady(const QString &mxcUrl); // see roundFace() and photoPreview()
    void avatarUpdated(const QString &roomId, const QString &avatarUrl);

    // Forwarded from VoicePlayer so QML inside ComponentDefinitions can connect
    void audioPlaybackStarted(const QString &filePath);
    void audioPlaybackPaused(const QString &filePath);
    void audioPlaybackFinished();
    void audioPositionMsChanged();
    void audioPlayingChanged();

    void messagesReceived(const QString &roomId, QVariantList messages);
    void newMessages(const QString &roomId, QVariantList messages);
    void olderMessages(const QString &roomId, QVariantList messages, bool more);
    void olderMessagesFailed(const QString &roomId, const QString &message);
    // Messages are missing in the open room; call fetchMessages() again
    void historyReset(const QString &roomId);
    // Messages already on screen as locked that can now be read
    void messagesDecrypted(const QString &roomId, QVariantList messages);
    void roomNameUpdated(const QString &roomId, const QString &name);
    void messageSent(const QString &roomId, const QString &txnId, const QString &eventId);
    // A server's certificate was rejected. Emitted once until a sync succeeds.
    void secureConnectionFailed(const QString &message);
    void messageFailed(const QString &roomId, const QString &txnId, const QString &message);
    void receiptReceived(const QString &roomId, const QString &eventId, const QString &userId);
    // See readers()
    void readersChanged(const QString &roomId);

private slots:
    void switchToRequested();
    void onServerLookupReply();
    void onDeviceNameReply();
    void onLoginReply();
    void onServerLogoutReply();
    void onSyncReply();
    void onMessagesReply();
    void onMediaDownloadReply();
    void loadNextListPicture();
    void saveMissingPictures();
    void onUploadReply();
    void onUploadLimitReply();
    void onPreviewUploadReply();
    void onSendReply();
    void sendDelayed();
    void onKeysUploadReply();
    void onDeviceKeysReply();
    void onBackupVersionReply();
    void onBackupKeysReply();
    void onBackupSecretReply();
    void onSigningSecretReply();
    void onOwnKeysReply();
    void onSignatureUploadReply();
    void queueVerification(const QString &type, const QVariantMap &contents);
    void onVerificationSent();
    void lookUpOwnDevices();
    void onVerificationDevicesReply();
    void onSessionListReply();
    void onDeviceVerified(const QString &deviceId, const QString &ed25519, const QString &curve25519,
                          const QString &masterKey);
    void checkVerified();
    void onCheckVerifiedReply();
    void onBackupCheckReply();
    void onBackupCreateReply();
    void onBackupUploadReply();
    void sendBackupChunk();
    void onSslErrors(QNetworkReply *reply, const QList<QSslError> &errors);
    void onRoomNameReply();
    void onRoomAvatarReply();
    void onAvatarMembersReply();
    void onMemberNameReply();
    void onReactionReply();
    void onAroundReply();
    void onServerSearchReply();
    void onSearchHistoryReply();
    void onRoomDetailsReply();
    void onNotificationModeReply();
    void onInviteReply();
    void stopTyping();
    void onQuotedMessageReply();
    void onThreadReply();
    void onDeleteReply();
    void queryWantedDevices();
    void onMissingMembersReply();
    void onOldInvitesReply();
    void onOldSpacesReply();
    void onSpaceBrowseReply();
    void onPushRulesReply();
    void onReadMarkerReply();
    void onCallEventSent();
    void onCallMembersReply();
    void onDeviceMessageReply();
    void onTurnServerReply();
    void onReceiptsReply();
    void sendNextPhoto();
    void onPhotoDone(const QString &roomId, const QString &txnId, const QString &result);
    void onOlderMessagesReply();
    void onSyncTimeout();
    void onPreviewReply();
    void onRoomLeaveReply();
    void onJoinedRoomsReply();
    void onInviteAccepted();
    void onInviteDeclined();
    void onNewChatProfileReply();
    void onDirectChatCreated();
    void onPersonReply();
    void onSignUpStatusReply();
    void onSignUpReply();
    void onRecoveryCheckReply();
    void onRecoveryStepReply();
    void onRoomCreated();
    void onDirectListReply();
    void onRoomJoined();
    void onSearchReply();
    void onRoomEncryptionReply();
    void onRoomMembersReply();
    void onMentionMembersReply();
    void applyUnread(const QString &roomId, bool unread);
    void onMarkReply();
    void onPinsReply();
    void onPinSaved();
    void onPresenceReply();
    void onOwnStatusReply();
    void onStatusSent();
    void onProfileStatusSent();
    void onOtherProfileReply();
    void onProfileFieldReply();
    void applyTag(const QString &roomId, const QString &tag);
    void onTagReply();
    void onBlockedLoaded();
    void onDirectRoomsLoaded();
    void onBlockedReply();
    void onBlockedSaved();
    void onReportReply();
    void onPresenceTick();
    void onProfileReply();
    void onLookPictureReady();
    void onMediaWorkDone(int kind, const QString &mxcUrl, const QString &target, bool ok, int ms);
    void onLookUploaded();
    void onLookUsualReply();
    void onLookMemberReply();
    void onLookSaved();
    void onRoomDevicesReply();
    void onRoomKeyClaimReply();
    void onRoomKeySharedReply();
    void onAudioPositionChanged();
    void onAudioPlayingChanged();
    void doSync();
    void onTooLate();
    void autoRestoreBackup();
    void announceKeyProblem();
    void uploadNewKeys();
    void onNewKeysReply();
    void importBackupKeys();

private:
    QScriptValue evaluateJson(const QString &json);
    bool unlockShown(const QVariantList &messages);
    // Downloaded from the key backup, and not imported yet
    struct BackupKey {
        QString roomId, sessionId;
        QVariantMap data;
    };
    bool canBackUp() const;
    void backUpSoon(int ms);
    QTimer *mBackupTimer;               // until uploadNewKeys()
    QVariantList mUploadingKeys;        // being sent to the backup
    int mBackupCount;                   // how many keys the server has, if mBackupInStep
    // We know everything that is in the backup, so its state after our own uploads
    // is not news at the next start
    bool mBackupInStep;
    QString mBackupProblem;
    QList<BackupKey> mBackupKeys;
    QStringList mBackupImported;
    int mBackupKnown, mBackupFailed;
    QString mBackupState;               // version and etag: changes when the backup does
    // Another device of the account asks for the key to a message
    struct KeyRequest {
        QString roomId, senderKey, sessionId, deviceId;
    };
    void handleKeyRequest(const KeyRequest &request);
    void answerKeyRequests();
    // Our own device with this ID if it may have our keys, otherwise empty
    QVariantMap trustedOwnDevice(const QString &deviceId);
    void forwardRoomKey(const KeyRequest &request, const QString &targetCurve25519);
    void trustOwnKey(const QString &name, const QString &key);
    bool ownDeviceTrusted(const QString &deviceId, const QString &ed25519, const QString &curve25519,
                          const QString &masterKey, const QString &signingKey, bool isSigned);

    struct OutgoingEvent {
        QString roomId;
        QString txnId;
        QString type;           // empty for m.room.message, else m.call. and so on
        QVariantMap content;    // unencrypted
        QString url;
        QString editTarget;     // the message that this is an edit of
        int duration;
        int tries;              // how often the server had no time for it
        OutgoingEvent() : duration(0), tries(0) {}
    };
    struct WaitingUpload {
        QString roomId;
        QString path;
        QString txnId;
        int duration;
        bool voice;
        QVariantList waveform;
        QString replyTo;
        QString threadRoot;
        QString kind;
        QString preview;
        WaitingUpload() : duration(0), voice(false) {}
    };
    // What could not be sent. If the file is on the server already, only the event is left.
    struct FailedSend {
        bool isUpload;
        OutgoingEvent event;
        WaitingUpload upload;
        QString caption;
        QVariantMap mentions;   // see setMentions()
        qint64 time;
        FailedSend() : isUpload(false), time(0) {}
    };

    void setError(const QString &msg);
    void setSuccessMessage(const QString &msg);
    void setLoading(bool loading);
    void log(const QString &msg);
    // Use the files of this account
    void openStorage(const AccountFiles &files);
    void openNetwork();
    // New requests get new connections. Those that are running keep theirs.
    void renewConnections();
    void abortAfter(QNetworkReply *reply, int ms);
    void dropOldConnections();
    int nextSyncDelay();
    // Forget everything about the account that is only in memory
    void resetState();
    void announceAccount();
    void endServerSession();
    bool isSending() const;
    void lookUpServer(const QUrl &url, const QString &username, const QString &password,
                      int redirects);
    void sendLogin(const QString &username, const QString &password);
    void nameDevice(const QString &deviceId);
    void saveSession();
    void clearSession();
    QNetworkRequest buildRequest(const QString &endpoint);
    QVariant parseJsonValue(const QByteArray &data); // any JSON value, not only an object
    QString stringifyJson(const QVariant &val);
    QString buildLoginJson(const QString &username, const QString &password);
    QString encodeRoomId(const QString &roomId);
    QString mxcToHttp(const QString &mxcUrl);
    QString downloadMedia(const QString &mxcUrl, const QVariantMap &fileInfo);
    QString mediaCachePath(const QString &mxcUrl) const;
    void saveRelation(const QString &roomId, const QString &eventId, const QVariantMap &content);
    void sendTyping(const QString &roomId, bool typing);
    void setTypingUsers(const QString &roomId, const QStringList &userIds);
    void addRelation(QVariantMap &content, const QString &replyTo, const QString &threadRoot);
    void addMentions(QVariantMap &content, const QString &txnId);
    void noteMention(const QString &eventId, const QVariantMap &content);
    void saveFormat(const QString &roomId, const QString &eventId, const QVariantMap &content,
                    bool encrypted);
    void fetchQuotedMessage(const QString &roomId, const QString &eventId);
    void failMedia(const QString &mxcUrl);
    void saveThumbnail(const QString &eventId, const QVariantMap &content);
    void savePhotoBlur(const QString &eventId, const QVariantMap &content);
    void uploadPreview(const WaitingUpload &video);
    void failUpload(const QString &roomId, const QString &txnId, const QString &msg);
    void downloadBackupKeys();
    void finishRestore(bool success, const QString &message);
    void finishVerify(bool success, const QString &message);
    void sendNextVerification();
    void handleVerification(const QString &type, const QString &sender, const QVariantMap &content);
    void requestBackupKey();
    void receiveSecret(const QVariantMap &payload, const QString &senderKey);
    void uploadNextBackupChunk();
    void failKeyBackup(const QString &msg);
    void decryptPendingMessages(const QString &sessionId);
    QVariantList decryptLockedMessages(const QVariantList &locked);
    void readDecryptedEvent(const QString &decrypted, QString &body, QString &msgType,
                            QString &mediaUrl, int &duration);
    void updateCaption(const QString &roomId, const QString &eventId, const QString &body,
                       const QString &mediaUrl, bool encrypted);
    // Returns false if the same sync has to be done again
    bool processSyncResponse(const QByteArray &data);
    void applySync(const QScriptValue &val, bool isInitialSync);
    void saveInitialMembers(const QString &roomId, int memberCount);
    int otherMembers(const QString &roomId) const;
    bool isServiceMember(const QString &roomId, const QString &userId) const;
    // How many of the members we know of are those, not counting us
    int serviceMembers(const QString &roomId) const;
    void processToDeviceEvents(const QScriptValue &toDevice);
    // Adds what is in the events to name and alias, which stay null if there is nothing about them
    void processRoomState(const QString &roomId, const QScriptValue &stateEvents,
                          QString &name, QString &alias, QMap<QString, QString> &memberNames);
    void processTimeline(const QString &roomId, const QScriptValue &tlEvents,
                         bool isInitialSync);
    void processEphemeral(const QString &roomId, const QScriptValue &ephemeral);
    // content is that of an m.receipt event
    void saveReceipts(const QString &roomId, const QVariantMap &content);
    void fetchReceipts(const QString &roomId);
    QVariantMap parseTimelineEvent(const QScriptValue &ev, const QString &roomId);

    void sendMediaMessage(const QString &roomId, const QString &mxcUri, const QString &filename, const QString &mimetype, const QString &txnId = QString());

    bool roomEncryptionKnown(const QString &roomId) const;
    void markRoomEncrypted(const QString &roomId);
    // Store the devices in a /keys/query reply and whether they are verified
    void storeDeviceKeys(const QVariantMap &obj);
    bool saveMember(const QString &roomId, const QString &userId, const QVariant &displayName,
                    const QVariant &avatarUrl);
    void queueNameLookup(const QString &roomId, const QString &userId);
    void lookUpNextName();
    bool refreshEdits(const QString &roomId, const QString &eventId);
    void applyRedaction(const QString &roomId, const QString &eventId);
    QVariantList currentMessages(const QString &roomId, const QVariantList &messages);
    // Returns true if members changed, so the room needs a new key
    bool handleRoomStateEvent(const QString &roomId, const QScriptValue &ev);
    void checkRoomEncryption(const QString &roomId);
    void setRoomMembers(const QString &roomId, const QStringList &members);
    void fetchNextMissingMembers();
    QNetworkRequest roomMembersRequest(const QString &roomId);
    QVariantMap parseRoomMembers(const QByteArray &data);
    QString ownServer() const;
    // The user ID for what was typed: an ID, a link, or a name or PIN on our own server. Empty
    // if it can't be one.
    QString personAddress(const QString &text) const;
    bool processInvites(const QScriptValue &invited);
    void fetchOldInvites();
    void applyPushRules(const QVariantMap &global);
    void saveMutes();
    void loadMutes();
    void notifyAbout(const QString &roomId, const QVariantList &messages);
    void markRoomRead(const QString &roomId);
    void sendMark(const QString &roomId, bool unread);
    // The account data of a room, from a sync
    void readRoomData(const QString &roomId, const QVariantList &events);
    QStringList pinnedIds(const QString &roomId);
    void saveBlocked(const QVariantMap &content);
    QVariantList withoutBlocked(const QVariantList &messages) const;
    QNetworkRequest blockedRequest();
    // What the server should show others about us
    QString ownPresence() const;
    // Start a new sync now, as the one that is waiting has an old status
    void restartSync();
    void cutSync();
    bool openKeys();
    void lockKeys();
    void saveSecret(const QString &name, const QString &value);
    bool loadSecret(const QString &name, QString &value);
    // The other person in a direct chat, or empty
    QString partnerOf(const QString &roomId) const;
    void notePresence(const QString &userId, const QVariantMap &content);
    void tellPresence(const QSet<QString> &users);
    void queuePresence(const QString &userId);
    QString lastSeenText(const QString &userId) const;
    // starting: also set the online status again
    void fetchOwnStatus(bool starting);
    // In the profile, and after that with the online status. unstable: on a server from
    // before profiles had other fields than name and picture.
    void sendOwnStatus(bool tell, bool unstable = false);
    void sendPresenceStatus(bool tell);
    void queueProfile(const QString &userId);
    void queueProfileField(const QString &userId, const QString &field, bool unstable = false);
    void lookUpNextProfile();
    void lookUpNextPresence();
    void noteOwnProfile(const QString &name, const QString &picture);
    void applyLook();
    void failLook(const QString &message);
    // Tie a request to the look that is being saved
    void sendLook(QNetworkReply *reply, const char *slot);
    // The reply, if it belongs to the look that is being saved
    QNetworkReply *lookReply();
    void savePins(const QString &roomId, const QVariantMap &content);
    void sendReadMarker(const QString &roomId);
    bool historyLoaded(const QString &roomId);
    void storeHistoryPage(const QString &roomId, const QScriptValue &page);
    void queuePreview(const QString &roomId);
    void fetchNextPreview();
    QString memberEventText(const QScriptValue &ev);
    void forgetRooms(const QStringList &roomIds);
    void checkJoinedRooms();
    // Why the server refused something in a room. If we may not be in it any
    // more, this also starts checkJoinedRooms().
    QString roomError(QNetworkReply *reply, const QByteArray &data);
    void processLeftRooms(const QScriptValue &left);
    void recordDirectChat(const QString &roomId, const QString &userId);
    QNetworkRequest directRoomsRequest();
    // content is that of m.direct. Returns true if a chat belongs in the other list now.
    bool saveDirectRooms(const QVariantMap &content);
    void failNewChat(const QString &msg);
    void addNewRoom(const QString &roomId, const QString &name, const QStringList &members,
                    bool space = false);
    void fetchOldSpaces();
    // tell: notify the user, as it happened just now
    void handleTombstone(const QString &roomId, const QString &sender, const QVariantMap &content,
                         bool tell);
    void fetchBrowsePage(const QString &from);
    void finishBrowse(const QString &message);
    // These return true if something changed
    bool markSpace(const QString &roomId);
    bool handleSpaceEvent(const QString &roomId, const QString &type, const QString &stateKey,
                          const QVariantMap &content);
    void queueAvatarLookup(const QString &roomId);
    void lookUpNextAvatar();
    void lookUpRoomState(const QString &roomId, const QString &type);
    // Where a room's name is from: "name", "alias" (its address), "none" if it is called after
    // its members, or empty if we don't know yet
    QString nameSource(const QString &roomId);
    // Returns true if the chat belongs in the other list now
    bool setNameSource(const QString &roomId, const QString &source);
    void setRoomName(const QString &roomId, const QString &name, const QString &source);
    QString nameAfterMembers(const QString &roomId);
    static QString joinNames(const QStringList &names, int total);
    void setRoomAvatar(const QString &roomId, const QString &avatarUrl);
    void queueEvent(const OutgoingEvent &ev);
    void putEvent(const OutgoingEvent &ev, const QString &type, const QVariantMap &content);
    void failEvent(const OutgoingEvent &ev, const QString &msg);
    void keepFailed(const OutgoingEvent &ev);
    // What to say if there is no connection, or empty if something else is wrong
    QString offlineError(QNetworkReply *reply);
    QString draftText(const QString &value);
    void flushWaiting(const QString &roomId);
    void failWaiting(const QString &roomId, const QString &msg);
    void prepareRoomKey(const QString &roomId);
    // Those that get the key to new messages. leftOut: those of other people that don't,
    // because their owner hasn't verified them.
    QVariantList roomDevices(const QString &roomId, bool leftOut = false);
    QVariantList devicesOf(const QStringList &userIds, bool leftOut);
    // For one of those, or empty if there is no way to encrypt it
    QVariantMap encryptFor(const QVariantMap &device, const QString &type, const QVariantMap &content, const QVariantMap &oneTimeKeys);
    QVariantMap keyClaims(const QVariantList &devices);
    // On its way to other devices, see sendToDevices()
    struct DeviceMessage {
        QString type;
        QVariantMap content;
        QStringList devices;
    };
    QMap<int, DeviceMessage> mDeviceMessages;
    QVariantList messageDevices(const DeviceMessage &message);
    void claimForMessage(int id);
    void finishDeviceMessage(int id, const QVariantMap &oneTimeKeys);
    struct CallMember {
        QString userId, deviceId, eventId, service;
        double changed, since, until;   // ms. No deviceId: has left
    };
    QMap<QString, QMap<QString, CallMember> > mCallMembers; // by room and state key
    void noteCallMember(const QString &roomId, const QVariantMap &event);
    void noteCallKey(const QString &sender, const QString &senderKey, const QString &signingKey, const QVariantMap &content);
    QVariantList mWaitingCallKeys;      // from devices that we have to ask the server about
    void tellLeftOut(const QString &roomId, const QString &sessionId);
    void wantDevices(const QString &userId);
    void putCallEvent(const OutgoingEvent &ev, const QString &type, const QVariantMap &content);
    void noteCallEvent(const QScriptValue &ev, const QString &roomId, const QString &type, const QVariantMap &content);
    QStringList clearableMedia();
    QString madeFrom(const QString &mxcUrl, int kind, const QString &ending, int side);
    void removeMedia(const QString &mxcUrl);
    QStringList inRoom(const QStringList &userIds, const QString &roomId) const;
    void shareRoomKey(const QString &roomId, const QVariantMap &oneTimeKeys);

    QNetworkAccessManager *mNam;
    QList<QNetworkAccessManager*> mOldNams; // with requests from before the network changed
    QScriptEngine mScript;
    QSettings *mSettings;               // of the account in use, see AccountFiles
    QTimer *mSyncTimer;
    SasVerification *mSas;
    QList<QPair<QString, QVariantMap> > mVerificationQueue; // type and contents, the first is being sent
    SasVerification::Device mVerifiedWith;  // only this device may send us secrets
    QString mSecretRequest;                 // the ID of what we asked it for
    bool mBackupKeyShared;                  // it is being used for a restore
    int mVerifyChecks;
    QTimer *mVerifyTimer;
    Database mDb;
    OlmManager mOlm;
    QString mCacheDir;
    QString mHomeserver;
    QString mAccessToken;
    QString mUserId;
    QString mSyncToken;
    QString mCurrentRoomId;
    QString mErrorMessage;
    QString mSuccessMessage;
    QString mDebugLog;
    QString mRecoveryKey;
    QString mBackupPassphrase;
    QString mBackupPublicKey;
    QString mBackupVersion;
    QString mRestoreMessage;        // restore succeeded, now verifying the device
    std::string mSelfSigningSeed;   // only held while verifying
    int mAccount;                   // the number of the account in use
    bool mOnlyReceives;             // see the constructor
    int mRequestedAccount;
    int mPreviousAccount;           // before addAccount(), or 0
    QString mPreviousRecoveryKey;   // put back if restoreKeyBackup() fails
    std::string mBackupPrivateKey;  // raw key matching mBackupPublicKey
    QVariantList mBackupQueue;      // sessions still to be uploaded
    QVariantMap mBackupChunk;       // upload in progress
    bool mLoading;
    bool mHasSavedSession;
    bool mSyncing;
    bool mCaughtUp;
    int mKeysUploadCooldown;
    bool mVerifyingDevice;
    // Signing up. The password is only kept here until the login is done
    void beginLogin(const QString &homeserver, const QString &username, const QString &password);
    void failRecovery(const QString &message);
    void nextRecoveryStep();
    bool mSigningUp;
    bool mSignUpUnclear;         // sent, but no answer came: the account may exist
    QString mSignUpPin;
    QString mSignUpInvite;
    QString mSignUpPassword;     // empty if no sign-up is on
    void sendSignUp(const QVariantMap &step);
    void failSignUp(const QString &message);
    bool mCreatingRecovery;
    QVariantList mRecoverySteps; // requests still to send: method, path and body
    std::string mNewBackupKey;
    int mBackupUploaded;            // sessions sent so far
    bool mCreatingBackup;
    bool mRestoringBackup;          // restoreKeyBackup() in progress

    // Rooms where encryption is enabled
    QSet<QString> mEncryptedRooms;

    // Members per room (userId list) for key queries
    QMap<QString, QSet<QString> > mRoomMembers;

    // Joined and invited, for rooms where mRoomMembers is only part of them. The
    // first sync leaves most out; prepareRoomKey() gets the full list.
    QMap<QString, int> mMemberCounts;
    // Bridge bots and the like, which aren't people in the chat. Rooms that list them
    // themselves (io.element.functional_members) are here; see isServiceMember().
    QHash<QString, QSet<QString> > mServiceMembers;

    QSet<QString> mSpaces;
    QMap<QString, QSet<QString> > mSpaceChildren;   // by space; also rooms we aren't in
    bool mSpacesDiffer;                 // changed by the sync being processed

    // Sent event IDs - prevent sync echo from adding duplicates
    QSet<QString> mSentEventIds;
    // Being sent: transaction ID, and the event ID if the sync brought it before
    // the server answered
    QMap<QString, QString> mSending;
    // By transaction ID too: the messages and the files that are being sent, and those that
    // failed. In between, those that the server had no time for.
    QHash<QString, OutgoingEvent> mSendingEvents;
    QHash<QString, WaitingUpload> mUploads;
    QList<OutgoingEvent> mDelayed;
    QMap<QString, FailedSend> mFailed;

    // mxc URLs being downloaded, decrypted or saved
    QSet<QString> mMediaDownloads;
    QStringList mListPictures;          // see listPicture(), still to be asked for
    QSet<QString> mListPicturesAsked;
    QHash<QString, qint64> mMissingPictures; // when the server said that it doesn't have them
    MediaWorker mMediaWorker;
    // Pictures that need no smaller or round copy, or of which none could be made
    QSet<QString> mShownAsTheyAre;
    // By transaction ID: videos whose preview is being uploaded first, and what to
    // say about the preview after that
    QMap<QString, WaitingUpload> mPreviewUploads;
    QMap<QString, QVariantMap> mPreviewInfos;
    QHash<QString, QString> mCaptions;  // transaction ID -> text for what is being uploaded
    QHash<QString, QVariantMap> mMentionsOut;  // transaction ID -> see setMentions()
    // Event ID -> if it mentions us. Only while a sync is read, for the notification.
    QHash<QString, bool> mMentionsIn;
    QList<WaitingUpload> mPhotoQueue;   // see sendPhotos()
    QHash<QString, QString> mPhotoCaptions; // by transaction ID
    QString mPhotoSending;              // the transaction ID of the one on its way
    bool mLive;                         // the events being read have just happened
    QString mReceiptsRoom;              // the room that mReceipts is for, or empty
    QList<Database::Receipt> mReceipts;
    QSet<QString> mReceiptsAsked;       // rooms, see fetchReceipts()
    QSet<QString> mBlocked;
    QSet<QString> mDirectRooms;         // the account's direct chats, from m.direct
    bool mDirectRoomsKnown;             // until then, all chats with one other person count as direct
    QSet<QString> mNamedRooms;          // those with a name or an address of their own, see nameSource()
    struct Presence {
        QString state;      // "online", "away" or "offline"
        qint64 lastActive;  // 0 if not known
        QString status;     // what they wrote about themselves
    };
    QHash<QString, Presence> mPresence; // user ID -> what we last heard
    QStringList mPresenceQueue;         // still to be looked up
    QSet<QString> mPresenceAsked;
    bool mPresenceBusy;
    qint64 mStatusSetAt;                // when we last changed our own status
    qint64 mStatusAskedAt;              // when we last looked it up
    QStringList mProfileQueue;          // people whose usual profile is to be looked up
    QHash<QString, qint64> mProfileAsked;   // and when that was last done
    bool mProfileBusy;
    int mPresenceFailures;              // in a row
    int mSyncFailures;                  // in a row
    bool mOnline;                       // as far as the phone knows
    bool mSyncFailing;                  // so that nobody seems to be online while we aren't
    QTimer mPresenceTimer;
    // The look that is being saved, see saveProfile()
    bool mLookBusy;
    int mLookId;
    int mLookPictureId;                 // whose picture mLookWorker is preparing
    QString mLookRoom;
    QVariantMap mLookChanges;           // name and url, once they are known
    QFutureWatcher<QVariantMap> mLookWorker;
    QString mMentionRoom;               // the room that mMentionPeople is for
    QVariantList mMentionPeople;
    qint64 mMentionAsked;               // when they were last asked for
    qint64 mUploadLimit;                // of the server in bytes, 0 if it didn't say

    QSet<QString> mPlainRooms;          // server said: not encrypted
    QSet<QString> mEncryptionChecks;    // asking the server
    QSet<QString> mPreparingRooms;      // sharing a new room key
    QList<OutgoingEvent> mWaitingEvents;
    QList<WaitingUpload> mWaitingUploads;
    int mToDeviceCounter;
    QStringList mMissingMembers;        // rooms whose member list was never saved
    QStringList mPreviewQueue;          // rooms without messages to show in the list
    bool mPreviewActive;
    QList<QPair<QString, QString> > mNameQueue; // room and user ID, to look up
    bool mNameLookupActive;
    QSet<QString> mReactionsBusy;       // being sent or taken back
    void loadSearchHistory(const QString &roomId, int pages);
    int mDetailsId;                     // the latest loadRoomDetails()
    int mDetailsMissing;                // answers that it is still waiting for
    QVariantMap mDetails;
    QMap<QString, QStringList> mTyping; // others, by room
    QString mTypingRoom;                // where the server knows that we are typing
    QTime mTypingSent;                  // when we last told it
    QTimer *mTypingTimer;               // runs out when we stop
    QSet<QString> mQuotesAsked;         // messages that others refer to, being loaded
    QSet<QString> mQuotesMissing;       // the server doesn't have or show them
    QList<KeyRequest> mKeyRequests;     // waiting for our own device list
    QSet<QString> mDevicesKnown;        // users whose device list is up to date
    QSet<QString> mDevicesAsked;        // the same, or being loaded
    QStringList mDevicesWanted;         // to be loaded by queryWantedDevices()
    QStringList mAvatarQueue;           // rooms whose picture to look up
    bool mAvatarLookupActive;
    bool mSslErrorShown;
    bool mNewChatBusy;
    QSet<QString> mLeavingRooms;
    QSet<QString> mInviteActions;       // being accepted or declined
    bool mInBackground;
    bool mAllMuted;
    QSet<QString> mMutedRooms;          // by push rules, set in any client
    QSet<QString> mMentionRooms;        // only notify when we are mentioned
    QPointer<QNetworkReply> mSyncReply;
    QTimer *mSyncWatchdog;
    int mSearchId;                      // the latest search
    int mBrowseId;                      // the latest browseSpace()
    QString mBrowseSpace;
    QVariantList mBrowseRooms;          // as the server describes them
    int mBrowsePages;
    QSet<QString> mNewRooms;            // added by addNewRoom(), not synced yet
    bool mInitialSync;                  // the sync being processed is the first

    QObject *mVoicePlayer;
    QObject *mVoiceRecorder;
    int mAudioPositionMs;
    bool mAudioPlaying;
};

#endif
