#include "MatrixApi.hpp"
#include "LogFile.hpp"
#include "MediaFile.hpp"
#include "AppId.hpp"
#include "VideoInfo.hpp"
#include "BackupCrypto.hpp"
#include "KeyStore.hpp"

#include "PhotoCleaner.hpp"
#include "PhotoFile.hpp"
#include "Pin.hpp"
#include "TimeZones.hpp"
#include <QtConcurrentRun>
#include <QNetworkRequest>
#include <QNetworkReply>
#include <QUrl>
#include <QDateTime>
#include <QTime>
#include <QSslConfiguration>
#include <QScriptEngine>
#include <QScriptValue>
#include <QScriptValueIterator>
#include <QSettings>
#include <QTimer>
#include <QMetaObject>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QCoreApplication>
#include <math.h>

#include <QtGui/QImageReader>

using MediaFile::aes256CtrCrypt;
using MediaFile::sha256Hash;

// Secure random bytes, or an empty array if there is no secure source
static QByteArray randomBytes(int n)
{
    std::string random;
    if (!BackupCrypto::secureRandom(n, random))
        return QByteArray();
    return QByteArray(random.data(), random.size());
}

// Matrix uses base64 without padding, and the URL-safe alphabet for the key.
// Browsers refuse to load a key in any other form.
static QString toBase64Unpadded(const QByteArray &data, bool urlSafe = false)
{
    QByteArray b64 = data.toBase64();
    while (b64.endsWith('=')) b64.chop(1);
    if (urlSafe) b64.replace('+', '-').replace('/', '_');
    return QString::fromLatin1(b64);
}

// Build the "file" object for an encrypted attachment per Matrix spec.
// Files and videos are only downloaded when they are tapped. The size is kept where
// voice messages have their duration.
static const qint64 MAX_FILE_SIZE = 64 * 1024 * 1024; // it has to fit in memory, more than once

static bool isFile(const QString &msgType)
{
    return msgType == "m.file" || msgType == "m.video";
}

// The name of a photo or file, and below it the text that was written with it.
// If there is only a body, that is the name.
// Free function, so callers pass noName through QCoreApplication::translate("MatrixApi", ...).
static QString nameAndCaption(const QVariantMap &content, const QString &noName)
{
    QString body = content["body"].toString();
    QString name = content["filename"].toString();
    if (name.isEmpty()) return body.isEmpty() ? noName : body;
    QString line = name.simplified(); // the caption starts at the first line break
    if (line.isEmpty()) line = noName;
    return body.isEmpty() || body == name ? line : line + "\n" + body;
}

static void readFile(const QVariantMap &content, QString &body, QString &mediaUrl, int &size)
{
    body = nameAndCaption(content, QCoreApplication::translate("MatrixApi", "File"));
    mediaUrl = content.contains("file") ? content["file"].toMap()["url"].toString()
                                        : content["url"].toString();
    size = (int)qBound((qint64)0, content["info"].toMap()["size"].toLongLong(), (qint64)0x7FFFFFFF);
}

// What is stored as the text of a message with this content
static QString storedBody(const QVariantMap &content)
{
    QString type = content["msgtype"].toString();
    if (type == "m.image") return nameAndCaption(content, QCoreApplication::translate("MatrixApi", "Photo"));
    if (isFile(type)) return nameAndCaption(content, QCoreApplication::translate("MatrixApi", "File"));
    return content["body"].toString();
}

static QString mimeTypeOf(const QString &path)
{
    static const char *TYPES[][2] = {
        { "pdf", "application/pdf" }, { "txt", "text/plain" }, { "csv", "text/csv" },
        { "htm", "text/html" }, { "html", "text/html" }, { "vcf", "text/vcard" }, { "ics", "text/calendar" },
        { "doc", "application/msword" }, { "xls", "application/vnd.ms-excel" },
        { "ppt", "application/vnd.ms-powerpoint" }, { "rtf", "application/rtf" },
        { "docx", "application/vnd.openxmlformats-officedocument.wordprocessingml.document" },
        { "xlsx", "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet" },
        { "pptx", "application/vnd.openxmlformats-officedocument.presentationml.presentation" },
        { "zip", "application/zip" }, { "epub", "application/epub+zip" },
        { "apk", "application/vnd.android.package-archive" },
        { "jpg", "image/jpeg" }, { "jpeg", "image/jpeg" }, { "png", "image/png" }, { "gif", "image/gif" },
        { "bmp", "image/bmp" }, { "mp3", "audio/mpeg" }, { "m4a", "audio/mp4" }, { "wav", "audio/wav" },
        { "ogg", "audio/ogg" }, { "flac", "audio/flac" }, { "mp4", "video/mp4" }, { "m4v", "video/mp4" },
        { "mov", "video/quicktime" }, { "3gp", "video/3gpp" }, { "avi", "video/x-msvideo" },
        { "mkv", "video/x-matroska" }, { "webm", "video/webm" }
    };
    QString ending = path.section('.', -1).toLower();
    for (size_t i = 0; i < sizeof(TYPES) / sizeof(TYPES[0]); i++) {
        if (ending == TYPES[i][0]) return TYPES[i][1];
    }
    return "application/octet-stream";
}

QString MatrixApi::mimeType(const QString &path)
{
    return mimeTypeOf(path);
}

static QVariantMap buildEncryptedFileInfo(const QString &mxcUrl,
                                          const QByteArray &key,
                                          const QByteArray &iv,
                                          const QByteArray &hash,
                                          qint64 fileSize,
                                          const QString &mimetype)
{
    QVariantMap keyObj;
    keyObj["kty"] = "oct";
    keyObj["k"]   = toBase64Unpadded(key, true);
    keyObj["ext"] = true;
    QVariantList keyOps;
    keyOps << "encrypt" << "decrypt";
    keyObj["key_ops"] = keyOps;
    keyObj["alg"] = "A256CTR";

    QVariantMap hashes;
    hashes["sha256"] = toBase64Unpadded(hash);

    QVariantMap fileObj;
    fileObj["url"]    = mxcUrl;
    fileObj["key"]    = keyObj;
    fileObj["iv"]     = toBase64Unpadded(iv);
    fileObj["hashes"] = hashes;
    fileObj["v"]      = "v2";

    QVariantMap info;
    info["mimetype"] = mimetype;
    info["size"]     = fileSize;

    QVariantMap result;
    result["file"] = fileObj;
    result["info"] = info;
    return result;
}

MatrixApi::MatrixApi(QObject *parent, int otherAccount)
    : QObject(parent)
    , mBackupTimer(new QTimer(this))
    , mBackupCount(0)
    , mBackupInStep(false)
    , mBackupKnown(0)
    , mBackupFailed(0)
    , mNam(0)
    , mSettings(0)
    , mSyncTimer(new QTimer(this))
    , mSas(new SasVerification(this))
    , mBackupKeyShared(false)
    , mVerifyChecks(0)
    , mVerifyTimer(new QTimer(this))
    , mOlm(&mDb, this)
    , mAccount(0)
    , mOnlyReceives(otherAccount > 0)
    , mRequestedAccount(0)
    , mPreviousAccount(0)
    , mLoading(false)
    , mHasSavedSession(false)
    , mSyncing(false)
    , mCaughtUp(false)
    , mKeysUploadCooldown(0)
    , mVerifyingDevice(false)
    , mBackupUploaded(0)
    , mCreatingBackup(false)
    , mRestoringBackup(false)
    , mSpacesDiffer(false)
    , mPresenceBusy(false)
    , mStatusSetAt(0)
    , mLive(false)
    , mDirectRoomsKnown(false)
    , mStatusAskedAt(0)
    , mProfileBusy(false)
    , mPresenceFailures(0)
    , mSyncFailures(0)
    , mOnline(true)
    , mSyncFailing(false)
    , mLookBusy(false)
    , mLookId(0)
    , mLookPictureId(0)
    , mMentionAsked(0)
    , mUploadLimit(0)
    , mToDeviceCounter(0)
    , mPreviewActive(false)
    , mNameLookupActive(false)
    , mDetailsId(0)
    , mDetailsMissing(0)
    , mTypingTimer(new QTimer(this))
    , mAvatarLookupActive(false)
    , mSslErrorShown(false)
    , mNewChatBusy(false)
    , mSigningUp(false)
    , mSignUpUnclear(false)
    , mCreatingRecovery(false)
    , mInBackground(false)
    , mAllMuted(false)
    , mSyncWatchdog(new QTimer(this))
    , mSearchId(0)
    , mBrowseId(0)
    , mBrowsePages(0)
    , mInitialSync(false)
    , mVoicePlayer(0)
    , mVoiceRecorder(0)
    , mAudioPositionMs(0)
    , mAudioPlaying(false)
{
    connect(&mMediaWorker, SIGNAL(done(int,QString,QString,bool,int)),
            this, SLOT(onMediaWorkDone(int,QString,QString,bool,int)));
    openStorage(mOnlyReceives ? AccountFiles(otherAccount) : AccountFiles::current());
    openNetwork();
    mSyncTimer->setSingleShot(true);
    connect(mSyncTimer, SIGNAL(timeout()), this, SLOT(doSync()));
    mPresenceTimer.setInterval(60000);
    connect(&mPresenceTimer, SIGNAL(timeout()), this, SLOT(onPresenceTick()));
    if (!mOnlyReceives) mPresenceTimer.start();
    connect(this, SIGNAL(messageSent(QString,QString,QString)), this, SLOT(onPhotoDone(QString,QString,QString)));
    connect(this, SIGNAL(messageFailed(QString,QString,QString)), this, SLOT(onPhotoDone(QString,QString,QString)));
    mTypingTimer->setSingleShot(true);
    connect(mTypingTimer, SIGNAL(timeout()), this, SLOT(stopTyping()));
    mVerifyTimer->setSingleShot(true);
    mBackupTimer->setSingleShot(true);
    connect(mBackupTimer, SIGNAL(timeout()), this, SLOT(uploadNewKeys()));
    connect(mVerifyTimer, SIGNAL(timeout()), this, SLOT(checkVerified()));
    connect(mSas, SIGNAL(lookUpDevices()), this, SLOT(lookUpOwnDevices()));
    connect(mSas, SIGNAL(send(QString,QVariantMap)), this, SLOT(queueVerification(QString,QVariantMap)));
    connect(mSas, SIGNAL(verified(QString,QString,QString,QString)),
            this, SLOT(onDeviceVerified(QString,QString,QString,QString)));
    mSyncWatchdog->setSingleShot(true);
    connect(mSyncWatchdog, SIGNAL(timeout()), this, SLOT(onSyncTimeout()));

    // Initialize JSON object if not present (Qt 4.8 might need this)
    if (!mScript.globalObject().property("JSON").isObject()) {
        mScript.evaluate("JSON = { parse: function(s){return eval('('+s+')');}, stringify: function(o){"
                         "if(o===null)return 'null';"
                         "if(typeof o=='string')return '\"'+o.replace(/\\\\/g,'\\\\\\\\').replace(/\"/g,'\\\\\"').replace(/\\n/g,'\\\\n').replace(/\\r/g,'\\\\r')+'\"';"
                         "if(typeof o=='number'||typeof o=='boolean')return o.toString();"
                         "if(o instanceof Array || (typeof o=='object' && o.length !== undefined)){"
                         "var s='[';for(var i=0;i<o.length;i++)s+=(i>0?',':'')+JSON.stringify(o[i]);return s+']';"
                         "}"
                         "if(typeof o=='object'){"
                         "var s='{';var first=true;for(var k in o){if(!first)s+=',';s+='\"'+k+'\":'+JSON.stringify(o[k]);first=false;}return s+'}';"
                         "}"
                         "return 'null';} };");
        log("Manual JSON object initialized");
    }

    log("MatrixApi created, hasSavedSession: " + QString(mHasSavedSession ? "yes" : "no"));
}

void MatrixApi::openStorage(const AccountFiles &files)
{
    mAccount = files.number();
    log("Using account " + QString::number(mAccount));
    delete mSettings;
    mSettings = new QSettings(APP_ID, files.sessionSettings(), this);

    mCacheDir = files.mediaCache();
    if (!QDir().exists(mCacheDir)) {
        QDir().mkpath(mCacheDir);
    }

    // A kill during a download or a face rounding leaves a .part file behind.
    // It is not a finished download, so remove it and let the download run again.
    // No download is in flight here: resetState() aborts them before an account
    // switch, and this also runs from the constructor before any download starts.
    mMediaWorker.wait(); // it may still finish a file of this account
    foreach (const QString &name, QDir(mCacheDir).entryList(QStringList() << "*.part", QDir::Files))
        QFile::remove(mCacheDir + "/" + name);

    // Older versions could cache encrypted media without decrypting it
    if (mSettings->value("mediaCacheVersion").toInt() < 2) {
        foreach (const QString &name, QDir(mCacheDir).entryList(QDir::Files))
            QFile::remove(mCacheDir + "/" + name);
        mSettings->setValue("mediaCacheVersion", 2);
    }

    mHasSavedSession = mSettings->contains("accessToken");

    if (!mDb.open(files.database()))
        log("WARNING: Database failed to open");
    else
        log("Database ready: " + mDb.status());
}

MatrixApi::~MatrixApi()
{
    mLookWorker.waitForFinished();
    stopSync();
}

// ---------------------------------------------------------------------------
// Logging
// ---------------------------------------------------------------------------

void MatrixApi::log(const QString &msg)
{
    // Shown on screen and easily shared, so never pass message text, keys or
    // tokens to this
    mDebugLog += msg + "\n";
    if (mDebugLog.size() > 100000)
        mDebugLog.remove(0, mDebugLog.indexOf('\n', 50000) + 1);
    emit debugLogChanged();
    LogFile::write(mOnlyReceives ? "(account " + QString::number(mAccount) + ") " + msg : msg);
}

// ---------------------------------------------------------------------------
// JSON helpers
// ---------------------------------------------------------------------------

// Much faster than running it as a script, and what the server sends is only read
QScriptValue MatrixApi::evaluateJson(const QString &text)
{
    QScriptValue json = mScript.globalObject().property("JSON");
    return json.property("parse").call(json, QScriptValueList() << text);
}

QVariantMap MatrixApi::parseJson(const QByteArray &data)
{
    return parseJsonValue(data).toMap();
}

// The same, but keeping any JSON value: a per-key profile answer is a bare
// string or array, which toMap() would lose.
QVariant MatrixApi::parseJsonValue(const QByteArray &data)
{
    QScriptValue json = mScript.globalObject().property("JSON");
    QScriptValue parse = json.property("parse");
    QScriptValue val = parse.call(json, QScriptValueList() << QString::fromUtf8(data));
    if (mScript.hasUncaughtException()) {
        log("JSON Parse Exception: " + mScript.uncaughtException().toString());
        mScript.clearExceptions(); // or the next answer would seem broken too
        return QVariant();
    }
    return val.toVariant();
}

QString MatrixApi::stringifyJson(const QVariant &val)
{
    if (val.type() == QVariant::Map) {
        QVariantMap map = val.toMap();
        QStringList items;
        for (QVariantMap::const_iterator it = map.begin(); it != map.end(); ++it) {
            items << "\"" + it.key() + "\":" + stringifyJson(it.value());
        }
        return "{" + items.join(",") + "}";
    } else if (val.type() == QVariant::List || val.type() == QVariant::StringList) {
        QVariantList list = val.toList();
        QStringList items;
        foreach (const QVariant &v, list) {
            items << stringifyJson(v);
        }
        return "[" + items.join(",") + "]";
    } else if (val.type() == QVariant::String) {
        QString s = val.toString();
        s.replace("\\", "\\\\").replace("\"", "\\\"").replace("\n", "\\n").replace("\r", "\\r").replace("\t", "\\t");
        return "\"" + s + "\"";
    } else if (val.type() == QVariant::Int || val.type() == QVariant::LongLong || val.type() == QVariant::Double) {
        return val.toString();
    } else if (val.type() == QVariant::Bool) {
        return val.toBool() ? "true" : "false";
    } else if (val.isNull()) {
        return "null";
    }
    
    QString s = val.toString();
    if (s.isEmpty() && !val.isValid()) return "null";
    s.replace("\\", "\\\\").replace("\"", "\\\"").replace("\n", "\\n").replace("\r", "\\r").replace("\t", "\\t");
    return "\"" + s + "\"";
}

// What this login is called in the account's list of devices
static const char *DEVICE_NAME = "Pingberry on BlackBerry 10";
static const char *OLD_DEVICE_NAME = "Matrix for BlackBerry 10"; // builds 72 to 77

QString MatrixApi::buildLoginJson(const QString &username, const QString &password)
{
    QVariantMap identifier;
    identifier["type"] = "m.id.user";
    identifier["user"] = username;
    
    QVariantMap obj;
    obj["type"] = "m.login.password";
    obj["identifier"] = identifier;
    obj["password"] = password;
    obj["user"] = username;
    
    obj["initial_device_display_name"] = QString(DEVICE_NAME);
    return stringifyJson(obj);
}

QString MatrixApi::encodeRoomId(const QString &roomId)
{
    // Fully percent-encode the room ID for use in URL paths.
    // Matrix spec expects the entire room ID (!abc:matrix.org) to be encoded.
    return QString::fromLatin1(QUrl::toPercentEncoding(roomId));
}

// At the end of a media address: only a small version of the picture is wanted. People's
// pictures can be large, and a chat shows many of them.
static const QString SMALL_PICTURE("#small");
// The ending of the file with the smaller copy of a photo, see photoPreview()
static const QString PREVIEW("_preview");
static const QString BLUR("_blur"); // see photoBlur()

QString MatrixApi::mxcToHttp(const QString &mxcUrl)
{
    if (mxcUrl.indexOf("mxc://") != 0) return mxcUrl;
    
    QString sub = mxcUrl.mid(6);
    int slash = sub.indexOf("/");
    if (slash < 0) return mxcUrl;
    
    QString server = sub.left(slash);
    QString mediaId = sub.mid(slash + 1);
    
    QString base = mHomeserver;
    while (base.endsWith("/")) base.chop(1);
    
    // A small version, made by the server
    if (mediaId.endsWith(SMALL_PICTURE)) {
        mediaId.chop(SMALL_PICTURE.size());
        return base + "/_matrix/client/v1/media/thumbnail/" + server + "/" + mediaId +
               "?width=160&height=160&method=crop";
    }

    // Use the most modern authenticated media endpoint (MSC3916 / client-v1)
    // This is required for Beeper and newer Synapse versions.
    QString httpUrl = base + "/_matrix/client/v1/media/download/" + server + "/" + mediaId;
    
    log("mxcToHttp: " + mxcUrl + " -> " + httpUrl);
    return httpUrl;
}

// ---------------------------------------------------------------------------
// Session persistence
// ---------------------------------------------------------------------------

// The login, the recovery key and the backup password are locked with the key of the account.
// Those that were stored before that existed don't start with this.
static const QString LOCKED("locked1:");

// Not the very same key as for the encryption keys, so that neither can be put in the other's place
static std::string settingsKey(const QByteArray &key, const QString &name)
{
    QByteArray full = key + " settings " + name.toLatin1();
    return std::string(full.constData(), full.size());
}

void MatrixApi::saveSecret(const QString &name, const QString &value)
{
    QByteArray key = KeyStore::key(mAccount), text = value.toUtf8();
    if (key.isEmpty() || value.isEmpty()) {
        mSettings->setValue(name, value);
        return;
    }
    std::string locked = BackupCrypto::lock(settingsKey(key, name), std::string(text.constData(), text.size()));
    mSettings->setValue(name, locked.empty() ? value : LOCKED + QString::fromLatin1(locked.data(), locked.size()));
}

// Returns false if it is there, but can't be opened
bool MatrixApi::loadSecret(const QString &name, QString &value)
{
    value = mSettings->value(name).toString();
    if (!value.startsWith(LOCKED)) return true;
    QByteArray key = KeyStore::key(mAccount), locked = value.mid(LOCKED.size()).toLatin1();
    value.clear();
    std::string text;
    if (key.isEmpty() || !BackupCrypto::unlock(settingsKey(key, name), std::string(locked.constData(), locked.size()), text))
        return false;
    value = QString::fromUtf8(text.data(), text.size());
    return true;
}

// Have the encryption keys locked with the key of the account, and tell mOlm what they are
// locked with. If that is not possible, everything stays as it was.
void MatrixApi::lockKeys()
{
    QByteArray oldKey = OlmManager::oldPickleKey(), key = KeyStore::key(mAccount);
    if (key.isEmpty() && !KeyStore::exists(mAccount)) key = KeyStore::create(mAccount);
    if (!key.isEmpty() && mDb.hasOwnKeys() && !mDb.keysOpenWith(key) && mDb.keysOpenWith(oldKey)) {
        QTime timer;
        timer.start();
        int relocked = 0, unreadable = 0;
        bool done = false;
        if (KeyStore::startLocking()) {
            done = mDb.relockKeys(oldKey, key, &relocked, &unreadable);
            KeyStore::finishLocking();
        }
        KeyStore::note("locking the encryption keys of account " + QString::number(mAccount) +
            (done ? " done, " : " FAILED, left as they were, ") + QString::number(relocked) + " locked, " +
            QString::number(unreadable) + " could not be opened before, " + QString::number(timer.elapsed()) + " ms");
        if (!done) key.clear();
    }
    mOlm.setPickleKey(key.isEmpty() ? oldKey : key);
    foreach (const QString &line, KeyStore::takeNotes())
        log(line);
}

void MatrixApi::saveSession()
{
    // Never over a login that could not be opened
    if (mAccessToken.isEmpty()) return;
    saveSecret("accessToken", mAccessToken);
    mSettings->setValue("userId", mUserId);
    mSettings->setValue("homeserver", mHomeserver);
    saveSecret("recoveryKey", mRecoveryKey);
    saveSecret("backupPassphrase", mBackupPassphrase);
    mSettings->sync();
    mHasSavedSession = true;
    emit hasSavedSessionChanged();
    log("Session saved");
}

void MatrixApi::clearSession()
{
    mSettings->remove("accessToken");
    mSettings->remove("userId");
    mSettings->remove("homeserver");
    mSettings->remove("homeServer");
    mSettings->remove("recoveryKey");
    mSettings->remove("backupPassphrase");
    mSettings->remove("recoveryPending");
    mSettings->sync();
    mHasSavedSession = false;
    emit hasSavedSessionChanged();
    log("Session cleared");
}

// ---------------------------------------------------------------------------
// Auth
// ---------------------------------------------------------------------------

void MatrixApi::login(const QString &homeserver, const QString &username, const QString &password)
{
    mSigningUp = false;
    beginLogin(homeserver, username, password);
}

void MatrixApi::beginLogin(const QString &homeserver, const QString &username, const QString &password)
{
    QString server = homeserver.trimmed();
    if (!server.contains("://"))
        server.prepend("https://");
    // Without a secure connection, anyone in between could read the password
    bool secure = server.startsWith("https://", Qt::CaseInsensitive);
#ifdef PINGBERRY_DRIVER
    secure = secure || server == Pin::testServer(); // only in the simulator, see Driver.hpp
#endif
    if (!secure) {
        setError(tr("This address has no secure connection. Pingberry only logs in to servers with https://."));
        return;
    }
    while (server.endsWith("/"))
        server.chop(1);
    mHomeserver = server;

    mSslErrorShown = false;
    setLoading(true);
    mErrorMessage.clear();
    emit errorMessageChanged();

    lookUpServer(QUrl(mHomeserver + "/.well-known/matrix/client"), username, password, 0);
}

// The name of a server, like example.org, is often not where Matrix runs. If so,
// this file on its website has the real address.
void MatrixApi::lookUpServer(const QUrl &url, const QString &username, const QString &password,
                             int redirects)
{
    log("Looking up the server at " + url.toString());
    QNetworkReply *reply = mNam->get(QNetworkRequest(url));
    reply->setProperty("username", username);
    reply->setProperty("password", password);
    reply->setProperty("redirects", redirects);
    connect(reply, SIGNAL(finished()), this, SLOT(onServerLookupReply()));
    abortAfter(reply, 15000); // continues without an answer
}

void MatrixApi::onServerLookupReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    QString username = reply->property("username").toString();
    QString password = reply->property("password").toString();
    int redirects    = reply->property("redirects").toInt();

    // Websites often send example.org on to www.example.org. The password goes to
    // whatever this ends up with, so never leave a secure connection.
    QUrl target = reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
    if (reply->error() == QNetworkReply::NoError && !target.isEmpty()) {
        target = reply->url().resolved(target);
        if (redirects < 5 && target.scheme() == "https") {
            lookUpServer(target, username, password, redirects + 1);
            return;
        }
    }

    QString address;
    if (reply->error() == QNetworkReply::NoError && target.isEmpty())
        address = parseJson(reply->readAll())["m.homeserver"].toMap()["base_url"].toString();
    while (address.endsWith("/"))
        address.chop(1);
    if (address.startsWith("https://") && QUrl(address).isValid() && !QUrl(address).host().isEmpty())
        mHomeserver = address;
    else
        log("It names no other address");
    sendLogin(username, password);
}

void MatrixApi::sendLogin(const QString &username, const QString &password)
{
    log("Logging in to: " + mHomeserver);
    QByteArray postData = buildLoginJson(username, password).toUtf8();
    QNetworkRequest req = buildRequest("/_matrix/client/v3/login");
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    QNetworkReply *reply = mNam->post(req, postData);
    connect(reply, SIGNAL(finished()), this, SLOT(onLoginReply()));
}

// Logins from before build 72 have no name, and later ones may have our old one. A
// name that the user chose is left alone.
void MatrixApi::nameDevice(const QString &deviceId)
{
    if (deviceId.isEmpty() ||
        mSettings->value("deviceNamed").toString() == deviceId + " " + DEVICE_NAME) return;
    QNetworkReply *reply = mNam->get(buildRequest("/_matrix/client/v3/devices/" +
        QString::fromLatin1(QUrl::toPercentEncoding(deviceId))));
    reply->setProperty("deviceId", deviceId);
    connect(reply, SIGNAL(finished()), this, SLOT(onDeviceNameReply()));
}

void MatrixApi::onDeviceNameReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (reply->error() != QNetworkReply::NoError) {
        log("Could not check this device's name: " + reply->errorString()); // again at next start
        return;
    }
    QString deviceId = reply->property("deviceId").toString();
    bool renamed = reply->operation() == QNetworkAccessManager::PutOperation;
    QString name  = renamed ? QString(DEVICE_NAME)
                            : parseJson(reply->readAll())["display_name"].toString().trimmed();
    if (name.isEmpty() || name == OLD_DEVICE_NAME) {
        QVariantMap body;
        body["display_name"] = QString(DEVICE_NAME);
        QNetworkReply *put = mNam->put(buildRequest("/_matrix/client/v3/devices/" +
            QString::fromLatin1(QUrl::toPercentEncoding(deviceId))), stringifyJson(body).toUtf8());
        put->setProperty("deviceId", deviceId);
        connect(put, SIGNAL(finished()), this, SLOT(onDeviceNameReply()));
        return;
    }
    if (renamed)
        log("Named this device " + QString(DEVICE_NAME));
    mSettings->setValue("deviceNamed", deviceId + " " + DEVICE_NAME);
    mSettings->sync();
}

void MatrixApi::readRecoveryKeyFromFile(const QString &filePath)
{
    QString path = filePath;
    if (path.startsWith("file://"))
        path = path.mid(7);

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        log("Could not open recovery key file: " + path);
        return;
    }

    QString content = QString::fromUtf8(file.readAll()).trimmed();
    file.close();

    if (content.length() > 0) {
        log("Imported recovery key from: " + path);
        setRecoveryKey(content);
        setSuccessMessage(tr("Key imported from %1").arg(QFileInfo(path).fileName()));
    }
}

void MatrixApi::restoreSession()
{
    if (!mSettings->contains("accessToken")) {
        log("No saved session found");
        return;
    }
    mUserId = mSettings->value("userId").toString();
    bool opened = loadSecret("accessToken", mAccessToken);
    opened = loadSecret("recoveryKey", mRecoveryKey) && opened;
    opened = loadSecret("backupPassphrase", mBackupPassphrase) && opened;
    if (!opened) {
        // Nothing can be done without them, and nothing may be saved over them
        log("WARNING: the login of this account can't be opened");
        mAccessToken.clear();
        mRecoveryKey.clear();
        mBackupPassphrase.clear();
        QTimer::singleShot(1500, this, SLOT(announceKeyProblem()));
        return;
    }
    mHomeserver  = mSettings->value("homeserver").toString();
    if (mHomeserver.isEmpty())
        mHomeserver = mSettings->value("homeServer").toString();
    
    if (mHomeserver.endsWith("/"))
        mHomeserver.chop(1);

    QString deviceId = mSettings->value("deviceId").toString();

    // Restore sync token from DB so we resume where we left off
    mSyncToken = mDb.loadSyncToken();
    log("Session restored for: " + mUserId + " syncToken: " + (mSyncToken.isEmpty() ? "none" : "found"));

    // Restore encrypted room list
    loadMutes();
    mBlocked = mDb.loadBlocked().toSet();
    mDirectRooms = mDb.loadSyncState("direct_rooms").split('\n', QString::SkipEmptyParts).toSet();
    mDirectRoomsKnown = mDb.loadSyncState("direct_loaded") == "1";
    const qint64 yesterday = QDateTime::currentMSecsSinceEpoch() - 24 * 3600 * 1000LL;
    foreach (const QString &line, mDb.loadSyncState("missing_pictures").split('\n', QString::SkipEmptyParts)) {
        qint64 asked = line.section(' ', 0, 0).toLongLong();
        if (asked > yesterday) mMissingPictures[line.section(' ', 1)] = asked;
    }
    QStringList encryptedRooms = mDb.loadEncryptedRooms();
    foreach (const QString &roomId, encryptedRooms)
        mEncryptedRooms.insert(roomId);
    log("Restored " + QString::number(mEncryptedRooms.size()) + " encrypted rooms");

    emit loggedInChanged();
    emit userIdChanged();

    openKeys();

    mSpaces = mDb.loadSpaces().toSet();
    foreach (const QString &spaceId, mSpaces)
        mSpaceChildren[spaceId] = mDb.loadSpaceChildren(spaceId).toSet();

    nameDevice(deviceId);

    // Populate room list from DB so the UI can show rooms immediately
    QVariantList rooms = mDb.loadRooms();
    if (!rooms.isEmpty()) {
        log("Restored " + QString::number(rooms.count()) + " rooms from DB");
        const QMap<QString, QString> named = mDb.loadSyncStates("named:");
        // Up to build 258, a bridge bot made a chat look like a group, so chats that are one-to-one
        // now have their picture looked up once more
        const bool botsSeen = mDb.loadSyncState("bots_left_out") == "1";
        mDb.saveSyncState("bots_left_out", "1");
        foreach (const QVariant &rv, rooms) {
            QString rid = rv.toMap()["roomId"].toString();
            if (named.value(rid) == "name" || named.value(rid) == "alias") mNamedRooms.insert(rid);
            mRoomMembers[rid] = mDb.loadRoomMembers(rid).toSet();
            const QString service = mDb.loadSyncState("service:" + rid);
            if (!service.isEmpty()) mServiceMembers[rid] = service.split(' ').toSet();
            int memberCount = mDb.loadSyncState("members:" + rid).toInt();
            if (memberCount > 0)
                mMemberCounts[rid] = memberCount;
            // We are in all of these rooms, so a list without us is incomplete.
            // Older versions lost the members they got in the first sync.
            // In a small room we need to know who the other person is.
            if (!mRoomMembers.value(rid).contains(mUserId) ||
                (memberCount > 0 && memberCount <= 2))
                mMissingMembers << rid;
            // Up to build 238, groups were called after the first person who joined, and had
            // their picture. Where the name is from wasn't stored then, so all are looked up once.
            if (!rv.toMap().contains("avatarUrl") || named.value(rid).isEmpty() || (!botsSeen && isDirectChat(rid)))
                queueAvatarLookup(rid);
            if (rv.toMap()["lastTime"].toLongLong() == 0 && !isSpace(rid))
                queuePreview(rid);
        }
        emit roomsReceived(loadRooms());
        fetchNextMissingMembers();
        fetchOldInvites();
        checkJoinedRooms();
        fetchOldSpaces();
        if (mDb.loadSyncState("blocked_loaded") != "1") {
            QNetworkReply *blocked = mNam->get(blockedRequest());
            connect(blocked, SIGNAL(finished()), this, SLOT(onBlockedLoaded()));
        }
        if (!mDirectRoomsKnown) {
            QNetworkReply *direct = mNam->get(directRoomsRequest());
            connect(direct, SIGNAL(finished()), this, SLOT(onDirectRoomsLoaded()));
        }
        QNetworkReply *rules = mNam->get(buildRequest("/_matrix/client/v3/pushrules/"));
        connect(rules, SIGNAL(finished()), this, SLOT(onPushRulesReply()));
    } else {
        // No rooms in DB yet; clear sync token so we do a full initial sync
        mSyncToken.clear();
        log("No rooms in DB, falling back to initial sync");
    }

    if (keysReady()) startSync();
    else QTimer::singleShot(1500, this, SLOT(announceKeyProblem())); // once the account is showing
}

bool MatrixApi::openKeys()
{
    QString deviceId = mSettings->value("deviceId").toString();
    lockKeys();
    if (deviceId.isEmpty() || !mOlm.initialize(mUserId, deviceId, false)) {
        log("WARNING: OlmManager init failed on restore");
        return false;
    }
    log("Olm ready, device: " + deviceId);
    // The first time, they are still stored as plain text
    if (!KeyStore::key(mAccount).isEmpty() && !mSettings->value("accessToken").toString().startsWith(LOCKED))
        saveSession();
    // Not together with showing the account
    if (!mRecoveryKey.isEmpty() && !mOnlyReceives)
        QTimer::singleShot(10000, this, SLOT(autoRestoreBackup()));
    return true;
}

// Without our keys we don't sync: the server sends each message key only once, and those that
// came now would be lost
void MatrixApi::announceKeyProblem()
{
    if (mHasSavedSession && !keysReady()) emit keysUnreadable();
}

void MatrixApi::retryKeys()
{
    if (!mHasSavedSession || keysReady()) return;
    KeyStore::retry();
    if (mAccessToken.isEmpty()) {
        restoreSession(); // it didn't get further than the login
        return;
    }
    if (openKeys()) startSync();
    else QTimer::singleShot(500, this, SLOT(announceKeyProblem()));
}

static const char *BACKUP_ALGORITHM = "m.megolm_backup.v1.curve25519-aes-sha2";
static const char *BACKUP_SECRET    = "m.megolm_backup.v1";
static const int BACKUP_CHUNK_SIZE  = 100;

static std::string toStdString(const QVariant &v)
{
    QByteArray b = v.toString().toUtf8();
    return std::string(b.constData(), b.size());
}

static int httpStatus(QNetworkReply *reply)
{
    return reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
}

// ---------------------------------------------------------------------------
// Key backup restore
//
// 1. GET room_keys/version for the backup's public key.
// 2. The recovery key is either the backup key itself, or (usual for Element)
//    the secret storage key, which decrypts the backup key in account data.
// 3. GET room_keys/keys and import every session we don't already have.
// ---------------------------------------------------------------------------

void MatrixApi::restoreKeyBackup(const QString &recoveryKey)
{
    if (mRestoringBackup) return;

    std::string key;
    if (mAccessToken.isEmpty()) {
        emit keyRestoreFinished(false, tr("Please log in first."));
        return;
    }
    if (!BackupCrypto::decodeRecoveryKey(toStdString(recoveryKey), key)) {
        emit keyRestoreFinished(false, tr("That is not a valid recovery key. Please check it for typos."));
        return;
    }

    mRestoringBackup = true;
    mPreviousRecoveryKey = mRecoveryKey;
    setRecoveryKey(recoveryKey.simplified());
    fetchBackupVersion();
}

void MatrixApi::finishRestore(bool success, const QString &message)
{
    emit backupStatusChanged();
    if (!mRestoringBackup) {
        emit backupImported(success, message);
        return;
    }
    if (mBackupKeyShared) {
        // From another device, which has verified this one already
        mBackupKeyShared = false;
        mRestoringBackup = false;
        if (success) {
            saveSession();
            mPreviousRecoveryKey.clear();
            emit keyRestoreFinished(true, tr("Your other device shared the key to your message backup.\n\n%1")
                                          .arg(message));
        } else {
            setRecoveryKey(mPreviousRecoveryKey);
            mPreviousRecoveryKey.clear();
            emit actionFailed(message);
        }
        return;
    }
    if (success) {
        // The recovery key works, so use it to verify this device as well.
        // finishVerify() then reports both results.
        saveSession();
        mPreviousRecoveryKey.clear();
        mRestoreMessage = message;
        verifyDevice();
        return;
    }
    mRestoringBackup = false;
    setRecoveryKey(mPreviousRecoveryKey);
    mPreviousRecoveryKey.clear();
    emit keyRestoreFinished(false, message);
}

// ---------------------------------------------------------------------------
// Verifying this device
//
// 1. The recovery key decrypts the account's private self-signing key.
// 2. GET our published keys, and check that they are really ours.
// 3. Sign this device's keys and upload the signature.
// ---------------------------------------------------------------------------

static const char *SELF_SIGNING_SECRET = "m.cross_signing.self_signing";

void MatrixApi::verifyDevice()
{
    if (mVerifyingDevice) return;
    mVerifyingDevice = true;

    std::string key;
    if (mAccessToken.isEmpty() || !mOlm.isInitialized()) {
        finishVerify(false, tr("Please log in first."));
        return;
    }
    if (!BackupCrypto::decodeRecoveryKey(toStdString(mRecoveryKey), key)) {
        finishVerify(false, tr("Enter your recovery key first, under Restore encrypted messages."));
        return;
    }
    if (!mOlm.deviceKeySecure()) {
        finishVerify(false, tr("This device was not verified, because its key was made by an older, less secure version of the app. Log out, log in again and enter your recovery key to get a new one."));
        return;
    }

    log("Verifying this device...");
    QNetworkReply *reply = mNam->get(buildRequest("/_matrix/client/v3/user/" +
        QString::fromLatin1(QUrl::toPercentEncoding(mUserId)) +
        "/account_data/" + SELF_SIGNING_SECRET));
    connect(reply, SIGNAL(finished()), this, SLOT(onSigningSecretReply()));
}

void MatrixApi::finishVerify(bool success, const QString &message)
{
    log("Device verification: " + message);
    mVerifyingDevice = false;
    mSelfSigningSeed.clear();

    if (mCreatingRecovery) {
        if (!success) {
            failRecovery(message);
            return;
        }
        mCreatingRecovery = false;
        fetchBackupVersion(); // starts backing up, and shows it in the settings
        emit recoveryCreated();
        return;
    }
    if (mRestoringBackup && !mRestoreMessage.isEmpty()) {
        QString both = mRestoreMessage + "\n\n" + message;
        mRestoringBackup = false;
        mRestoreMessage.clear();
        emit keyRestoreFinished(true, both);
        return;
    }
    emit deviceVerifyFinished(success, message);
}

void MatrixApi::onSigningSecretReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (!mVerifyingDevice) return; // logged out meanwhile

    if (httpStatus(reply) == 404) {
        finishVerify(false, tr("This device was not verified: your account has no saved signing key. Set up recovery in Element first."));
        return;
    }
    if (reply->error() != QNetworkReply::NoError) {
        finishVerify(false, tr("This device was not verified: %1").arg(reply->errorString()));
        return;
    }

    std::string storageKey, secret;
    BackupCrypto::decodeRecoveryKey(toStdString(mRecoveryKey), storageKey);
    QVariantMap encrypted = parseJson(reply->readAll())["encrypted"].toMap();
    foreach (const QVariant &v, encrypted) {
        QVariantMap e = v.toMap();
        if (BackupCrypto::decryptSecret(storageKey, SELF_SIGNING_SECRET, toStdString(e["iv"]),
                                        toStdString(e["ciphertext"]), toStdString(e["mac"]), secret))
            break;
    }
    if (!BackupCrypto::decodeBase64(secret, mSelfSigningSeed) ||
        mSelfSigningSeed.size() != BackupCrypto::KEY_LENGTH) {
        finishVerify(false, tr("This device was not verified: your recovery key does not unlock your account's signing key."));
        return;
    }

    QVariantMap users, payload;
    users[mUserId] = QVariantList();
    payload["device_keys"] = users;
    QNetworkReply *query = mNam->post(buildRequest("/_matrix/client/v3/keys/query"),
                                      stringifyJson(payload).toUtf8());
    connect(query, SIGNAL(finished()), this, SLOT(onOwnKeysReply()));
}

void MatrixApi::onOwnKeysReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (!mVerifyingDevice) return;

    if (reply->error() != QNetworkReply::NoError) {
        finishVerify(false, tr("This device was not verified: %1").arg(reply->errorString()));
        return;
    }

    QVariantMap obj = parseJson(reply->readAll());
    QVariantMap selfSigning = obj["self_signing_keys"].toMap()[mUserId].toMap();
    std::string pubStd = BackupCrypto::signingPublicKey(mSelfSigningSeed);
    QString pub = QString::fromLatin1(pubStd.data(), pubStd.size());
    if (pub.isEmpty() || selfSigning["keys"].toMap()["ed25519:" + pub].toString() != pub) {
        finishVerify(false, tr("This device was not verified: the saved signing key is out of date. Reset recovery in Element, then try again."));
        return;
    }

    // It was locked with the recovery key, so it didn't come from the server
    trustOwnKey("signing", pub);

    // Only ever sign keys that are the ones on this phone
    QString deviceId   = mOlm.deviceId();
    QVariantMap device = obj["device_keys"].toMap()[mUserId].toMap()[deviceId].toMap();
    QVariantMap keys   = device["keys"].toMap();
    if (device["user_id"].toString() != mUserId || device["device_id"].toString() != deviceId ||
        keys["ed25519:" + deviceId].toString() != mOlm.ed25519Key() ||
        keys["curve25519:" + deviceId].toString() != mOlm.curve25519Key() ||
        !mOlm.verifySignedJson(device, mUserId, deviceId, mOlm.ed25519Key())) {
        finishVerify(false, tr("This device was not verified: the server does not have this phone's keys. Please try again in a minute."));
        return;
    }

    QByteArray message = OlmManager::signedBytes(device);
    std::string sig = BackupCrypto::sign(mSelfSigningSeed,
                                         std::string(message.constData(), message.size()));
    if (sig.empty()) {
        finishVerify(false, tr("This device was not verified: signing failed."));
        return;
    }

    QVariantMap userSig, signatures, devices, payload;
    userSig["ed25519:" + pub] = QString::fromLatin1(sig.data(), sig.size());
    signatures[mUserId]  = userSig;
    device.remove("unsigned");
    device["signatures"] = signatures;
    devices[deviceId]    = device;
    payload[mUserId]     = devices;
    QNetworkReply *upload = mNam->post(buildRequest("/_matrix/client/v3/keys/signatures/upload"),
                                       stringifyJson(payload).toUtf8());
    connect(upload, SIGNAL(finished()), this, SLOT(onSignatureUploadReply()));
}

void MatrixApi::onSignatureUploadReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (!mVerifyingDevice) return;

    // Rejected signatures are reported in a 200 reply
    QByteArray data = reply->readAll();
    if (reply->error() != QNetworkReply::NoError ||
        !parseJson(data)["failures"].toMap().isEmpty()) {
        log("Signature upload reply: " + QString::fromUtf8(data.left(500)));
        finishVerify(false, tr("This device was not verified: the server rejected the signature."));
        return;
    }
    finishVerify(true, tr("This device is now verified."));
}

// ---------------------------------------------------------------------------
// Verifying with another device, by comparing emoji
//
// SasVerification does the comparing. After that the other device, which has the
// account's keys, signs this one, and gives us the backup key if we ask for it.
// ---------------------------------------------------------------------------

void MatrixApi::verifyWithDevice()
{
    if (mSas->busy()) return;
    if (mAccessToken.isEmpty() || !mOlm.isInitialized()) {
        mSas->fail(tr("Please log in first."));
        return;
    }
    if (!mOlm.deviceKeySecure()) {
        mSas->fail(tr("This device can't be verified, because its key was made by an older, less secure version of the app. Log out and log in again to get a new one."));
        return;
    }
    mSas->setIdentity(mUserId, mOlm.deviceId(), mOlm.ed25519Key());
    mSas->start();
}

void MatrixApi::handleVerification(const QString &type, const QString &sender,
                                   const QVariantMap &content)
{
    if (!mOlm.isInitialized() || !mOlm.deviceKeySecure()) return;
    log("Verification: received " + type);
    mSas->setIdentity(mUserId, mOlm.deviceId(), mOlm.ed25519Key());
    mSas->handle(type, sender, content);
}

// One at a time: requests that are sent together can overtake each other, and the
// other device gives up when something is out of order
void MatrixApi::queueVerification(const QString &type, const QVariantMap &contents)
{
    mVerificationQueue.append(qMakePair(type, contents));
    if (mVerificationQueue.size() == 1)
        sendNextVerification();
}

void MatrixApi::sendNextVerification()
{
    if (mVerificationQueue.isEmpty() || mAccessToken.isEmpty()) return;
    QString type = mVerificationQueue.first().first;
    QVariantMap messages, body;
    messages[mUserId] = mVerificationQueue.first().second;
    body["messages"]  = messages;
    log("Verification: sending " + type);
    QNetworkReply *reply = mNam->put(
        buildRequest("/_matrix/client/v3/sendToDevice/m.key.verification." + type + "/verify" +
                     QString::number(QDateTime::currentMSecsSinceEpoch()) + "." +
                     QString::number(++mToDeviceCounter)),
        stringifyJson(body).toUtf8());
    connect(reply, SIGNAL(finished()), this, SLOT(onVerificationSent()));
}

void MatrixApi::onVerificationSent()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (mVerificationQueue.isEmpty()) return;
    mVerificationQueue.removeFirst();
    if (reply->error() != QNetworkReply::NoError) {
        log("Verification: could not send, " + reply->errorString());
        mVerificationQueue.clear();
        if (mSas->busy())
            mSas->fail(tr("Could not reach your other device: %1").arg(reply->errorString()));
        return;
    }
    sendNextVerification();
}

void MatrixApi::lookUpOwnDevices()
{
    QVariantMap users, payload;
    users[mUserId] = QVariantList();
    payload["device_keys"] = users;
    QNetworkReply *reply = mNam->post(buildRequest("/_matrix/client/v3/keys/query"),
                                      stringifyJson(payload).toUtf8());
    connect(reply, SIGNAL(finished()), this, SLOT(onVerificationDevicesReply()));
}

void MatrixApi::onVerificationDevicesReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (reply->error() != QNetworkReply::NoError) {
        if (mSas->busy())
            mSas->fail(tr("Could not look up your devices: %1").arg(reply->errorString()));
        return;
    }
    QVariantMap obj     = parseJson(reply->readAll());
    QVariantMap devices = obj["device_keys"].toMap()[mUserId].toMap();
    QVariantMap master  = obj["master_keys"].toMap()[mUserId].toMap()["keys"].toMap();
    QList<SasVerification::Device> others;
    QVariantMap problems; // by device ID
    foreach (const QString &id, devices.keys()) {
        // const, as reading a missing entry of any other map adds it, and then the
        // signature doesn't match any more
        const QVariantMap device = devices[id].toMap();
        QVariantMap keys   = device["keys"].toMap();
        SasVerification::Device d;
        d.id         = id;
        d.name       = device["unsigned"].toMap()["device_display_name"].toString();
        d.ed25519    = keys["ed25519:" + id].toString();
        d.curve25519 = keys["curve25519:" + id].toString();
        if (d.name.isEmpty()) d.name = id;
        QString problem;
        if (id == mOlm.deviceId())
            problem = tr("this phone");
        // It only collects keys, and nobody can look at it. Not all are marked, but
        // they are named after their key.
        else if (device["dehydrated"].toBool() || id == d.curve25519)
            problem = tr("a stand-in made by another app, not a real device");
        else if (d.ed25519.isEmpty() || d.curve25519.isEmpty())
            problem = tr("its keys are incomplete");
        else if (device["user_id"].toString() != mUserId || device["device_id"].toString() != id)
            problem = tr("its keys name another device");
        else if (!mOlm.verifySignedJson(device, mUserId, id, d.ed25519))
            problem = tr("its keys have no valid signature");
        else
            others << d;
        problems[id] = problem;
        log("Verification: device " + id + ": " + (problem.isEmpty() ? QString("usable") : problem));
    }
    log("Verification: " + QString::number(others.size()) + " other devices of " + mUserId);
    if (others.isEmpty()) {
        // Find out what there is instead, to be able to say why none will do
        QNetworkReply *sessions = mNam->get(buildRequest("/_matrix/client/v3/devices"));
        sessions->setProperty("problems", problems);
        connect(sessions, SIGNAL(finished()), this, SLOT(onSessionListReply()));
        return;
    }
    mSas->setDevices(others, master.isEmpty() ? QString() : master.constBegin().value().toString());
}

void MatrixApi::onSessionListReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (!mSas->busy()) return; // cancelled meanwhile
    if (reply->error() != QNetworkReply::NoError) {
        log("Verification: no list of sessions, " + reply->errorString());
        mSas->setDevices(QList<SasVerification::Device>(), QString());
        return;
    }
    QVariantMap problems = reply->property("problems").toMap();
    QString text;
    bool ownKeys = false;
    foreach (const QVariant &v, parseJson(reply->readAll())["devices"].toList()) {
        QVariantMap session = v.toMap();
        QString id      = session["device_id"].toString();
        QString name    = session["display_name"].toString();
        QString problem = problems.contains(id) ? problems[id].toString()
                                                : tr("has not set up encryption");
        if (id == mOlm.deviceId()) {
            ownKeys = problems.contains(id);
            problem = ownKeys ? tr("this phone") : tr("this phone, but the server does not have its keys");
        }
        log("Verification: session " + id + ": " + problem);
        text += tr("\n\n%1 (%2): %3").arg(name.isEmpty() ? tr("Unnamed device") : name).arg(id).arg(problem);
    }
    mSas->fail(tr("None of your other devices can be used to verify this one. The server lists these for %1:%2")
               .arg(mUserId).arg(text.isEmpty() ? tr("\n\nnone") : text));
}

void MatrixApi::onDeviceVerified(const QString &deviceId, const QString &ed25519,
                                 const QString &curve25519, const QString &masterKey)
{
    log("Verification: the keys of " + deviceId + " are confirmed");
    trustOwnKey("device:" + deviceId, ed25519 + " " + curve25519);
    trustOwnKey("master", masterKey);
    mVerifiedWith.id         = deviceId;
    mVerifiedWith.ed25519    = ed25519;
    mVerifiedWith.curve25519 = curve25519;
    mSecretRequest.clear();
    mVerifyChecks = 0;
    mVerifyTimer->start(2000); // the other device needs a moment to sign ours
}

// Ask the server whether we are signed by now, and the other device for the backup
// key. It only answers once it considers us verified, so ask more than once.
void MatrixApi::checkVerified()
{
    if (mAccessToken.isEmpty() || mVerifiedWith.id.isEmpty()) return;
    mVerifyChecks++;
    requestBackupKey();

    QVariantMap users, payload;
    users[mUserId] = QVariantList();
    payload["device_keys"] = users;
    QNetworkReply *reply = mNam->post(buildRequest("/_matrix/client/v3/keys/query"),
                                      stringifyJson(payload).toUtf8());
    connect(reply, SIGNAL(finished()), this, SLOT(onCheckVerifiedReply()));
}

void MatrixApi::onCheckVerifiedReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();

    bool isSigned = false;
    if (reply->error() == QNetworkReply::NoError) {
        QVariantMap obj = parseJson(reply->readAll());
        storeDeviceKeys(obj);
        foreach (const QVariant &v, mDb.loadDeviceKeys(mUserId)) {
            QVariantMap d = v.toMap();
            if (d["deviceId"].toString() != mOlm.deviceId() ||
                d["ed25519Key"].toString() != mOlm.ed25519Key()) continue;
            QVariantMap device  = obj["device_keys"].toMap()[mUserId].toMap()[mOlm.deviceId()].toMap();
            QVariantMap signing = obj["self_signing_keys"].toMap()[mUserId].toMap()["keys"].toMap();
            QString key = signing.isEmpty() ? QString() : signing.constBegin().value().toString();
            isSigned = !key.isEmpty() && mOlm.verifySignedJson(device, mUserId, key, key);
        }
    }

    bool haveBackupKey = !mBackupPrivateKey.empty() || mRestoringBackup;
    bool last = mVerifyChecks >= 5;
    QString text;
    if (isSigned)
        text = tr("This device is now verified.");
    else if (last)
        text = tr("The devices match, but the other one did not sign this phone. Check that it is verified itself, and try again.");
    if (isSigned && !haveBackupKey)
        text += last ? tr("\n\nYour other device did not share a backup key, so older messages may stay locked.")
                     : tr("\n\nWaiting for the key to your older messages...");
    if (!text.isEmpty()) {
        log("Verification: " + text);
        mSas->setResult(text);
    }
    if (!last && (!isSigned || !haveBackupKey))
        mVerifyTimer->start(4000);
}

void MatrixApi::requestBackupKey()
{
    if (!mBackupPrivateKey.empty() || mRestoringBackup) return;
    if (mSecretRequest.isEmpty()) {
        std::string random;
        if (!BackupCrypto::secureRandom(16, random)) return;
        mSecretRequest = QString::fromLatin1(QByteArray(random.data(), random.size()).toHex());
    }
    QVariantMap content, devices, messages, body;
    content["action"]               = QString("request");
    content["name"]                 = QString(BACKUP_SECRET);
    content["request_id"]           = mSecretRequest;
    content["requesting_device_id"] = mOlm.deviceId();
    devices[mVerifiedWith.id] = content;
    messages[mUserId]         = devices;
    body["messages"]          = messages;
    log("Asking " + mVerifiedWith.id + " for the backup key");
    QNetworkReply *reply = mNam->put(
        buildRequest("/_matrix/client/v3/sendToDevice/m.secret.request/secret" +
                     QString::number(QDateTime::currentMSecsSinceEpoch()) + "." +
                     QString::number(++mToDeviceCounter)),
        stringifyJson(body).toUtf8());
    connect(reply, SIGNAL(finished()), reply, SLOT(deleteLater()));
}

// payload is what was encrypted for us, senderKey who encrypted it
void MatrixApi::receiveSecret(const QVariantMap &payload, const QString &senderKey)
{
    QVariantMap content = payload["content"].toMap();
    if (mSecretRequest.isEmpty() || content["request_id"].toString() != mSecretRequest) return;
    // Only from the device that the user compared emoji with
    if (mVerifiedWith.curve25519.isEmpty() || senderKey != mVerifiedWith.curve25519 ||
        payload["sender"].toString() != mUserId || payload["recipient"].toString() != mUserId ||
        payload["keys"].toMap()["ed25519"].toString() != mVerifiedWith.ed25519 ||
        payload["recipient_keys"].toMap()["ed25519"].toString() != mOlm.ed25519Key()) {
        log("Ignoring a secret from a device that was not asked");
        return;
    }
    std::string key;
    if (mRestoringBackup || !BackupCrypto::decodeBase64(toStdString(content["secret"]), key) ||
        key.size() != BackupCrypto::KEY_LENGTH) {
        log("The backup key can't be used");
        return;
    }
    log("Received the backup key");
    mSecretRequest.clear();
    mBackupKeyShared = true;
    std::string recoveryKey = BackupCrypto::encodeRecoveryKey(key);
    restoreKeyBackup(QString::fromLatin1(recoveryKey.data(), recoveryKey.size()));
}

// Accounts whose backup was read since the app started. It can be large, so only once
// for each, not at every switch.
static QSet<QString> backupsRead;

// Find the backup and its key, to read what is new and to add our own keys
void MatrixApi::autoRestoreBackup()
{
    if (mAccessToken.isEmpty() || mRecoveryKey.isEmpty() || mOnlyReceives || mRestoringBackup ||
        !mBackupKeys.isEmpty()) return;
    fetchBackupVersion();
}

void MatrixApi::fetchBackupVersion()
{
    if (mAccessToken.isEmpty()) return;
    log("Checking for room key backup...");
    QNetworkRequest req = buildRequest("/_matrix/client/v3/room_keys/version");
    QNetworkReply *reply = mNam->get(req);
    connect(reply, SIGNAL(finished()), this, SLOT(onBackupVersionReply()));
}

void MatrixApi::onBackupVersionReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (mAccessToken.isEmpty()) return; // logged out meanwhile

    if (reply->error() != QNetworkReply::NoError) {
        log("No room key backup found (or error): " + reply->errorString());
        bool none = httpStatus(reply) == 404;
        mBackupVersion.clear();
        mBackupProblem = none ? tr("Your account has no key backup") : tr("Waiting for the server");
        emit backupStatusChanged();
        if (!none && !mRestoringBackup)
            QTimer::singleShot(300000, this, SLOT(autoRestoreBackup()));
        if (mRestoringBackup)
            finishRestore(false, httpStatus(reply) == 404
                ? tr("Your account has no key backup. Turn it on in Element first.")
                : tr("Could not check for a key backup: %1").arg(reply->errorString()));
        return;
    }

    QVariantMap obj = parseJson(reply->readAll());
    QString version = obj["version"].toString();
    if (version.isEmpty()) {
        finishRestore(false, tr("The server sent an invalid reply. Please try again."));
        return;
    }

    if (obj["algorithm"].toString() != BACKUP_ALGORITHM) {
        log("Unsupported backup algorithm: " + obj["algorithm"].toString());
        finishRestore(false, tr("This key backup uses an unsupported format."));
        return;
    }

    mBackupVersion   = version;
    QString etag     = obj["etag"].toString();
    mBackupState     = etag.isEmpty() ? QString() : version + ":" + etag;
    mBackupCount     = obj["count"].toInt();
    mBackupInStep    = false;
    mBackupProblem   = tr("The recovery key does not fit the key backup"); // until it does
    mBackupPublicKey = obj["auth_data"].toMap()["public_key"].toString();
    while (mBackupPublicKey.endsWith("=")) mBackupPublicKey.chop(1);
    log("Found backup version " + version);

    std::string key;
    if (!BackupCrypto::decodeRecoveryKey(toStdString(mRecoveryKey), key)) {
        log("Invalid recovery key provided");
        finishRestore(false, tr("The recovery key provided is invalid."));
        return;
    }

    if (BackupCrypto::publicKeyFromPrivate(key) == toStdString(mBackupPublicKey)) {
        mBackupPrivateKey = key;
        downloadBackupKeys();
        return;
    }

    log("Recovery key is not the backup key, trying secret storage...");
    QNetworkRequest req = buildRequest("/_matrix/client/v3/user/" +
        QString::fromLatin1(QUrl::toPercentEncoding(mUserId)) +
        "/account_data/" + BACKUP_SECRET);
    QNetworkReply *secretReply = mNam->get(req);
    connect(secretReply, SIGNAL(finished()), this, SLOT(onBackupSecretReply()));
}

void MatrixApi::onBackupSecretReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (mAccessToken.isEmpty()) return;

    if (reply->error() != QNetworkReply::NoError && httpStatus(reply) != 404) {
        log("Failed to fetch backup secret: " + reply->errorString());
        finishRestore(false, tr("Could not reach secret storage. Please try again."));
        return;
    }

    std::string storageKey;
    BackupCrypto::decodeRecoveryKey(toStdString(mRecoveryKey), storageKey);

    // { "encrypted": { keyId: { iv, ciphertext, mac } } }. The MAC tells us
    // which entry, if any, our key belongs to.
    QVariantMap encrypted = parseJson(reply->readAll())["encrypted"].toMap();
    foreach (const QVariant &v, encrypted) {
        QVariantMap e = v.toMap();
        std::string secret, key;
        if (BackupCrypto::decryptSecret(storageKey, BACKUP_SECRET,
                                        toStdString(e["iv"]),
                                        toStdString(e["ciphertext"]),
                                        toStdString(e["mac"]), secret) &&
            BackupCrypto::decodeBase64(secret, key) &&
            BackupCrypto::publicKeyFromPrivate(key) == toStdString(mBackupPublicKey)) {
            log("Backup key unlocked from secret storage");
            mBackupPrivateKey = key;
            downloadBackupKeys();
            return;
        }
    }

    log("Recovery key does not match this account's backup");
    finishRestore(false, tr("This recovery key does not match your account's key backup."));
}

void MatrixApi::downloadBackupKeys()
{
    mBackupProblem.clear();
    mDb.saveSyncState("backup_version", mBackupVersion);
    if (!mRestoringBackup) {
        bool same = !mBackupState.isEmpty() && mDb.loadSyncState("backup_state") == mBackupState;
        if (same || backupsRead.contains(mUserId)) {
            log(same ? "The key backup has not changed" : "The key backup was read before");
            backupsRead.insert(mUserId);
            mBackupInStep = same;
            backUpSoon(2000);
            return;
        }
    }
    QNetworkRequest req = buildRequest("/_matrix/client/v3/room_keys/keys?version=" +
        QString::fromLatin1(QUrl::toPercentEncoding(mBackupVersion)));
    QNetworkReply *reply = mNam->get(req);
    connect(reply, SIGNAL(finished()), this, SLOT(onBackupKeysReply()));
}

void MatrixApi::onBackupKeysReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (mAccessToken.isEmpty() || mBackupPrivateKey.empty()) return;

    if (reply->error() != QNetworkReply::NoError) {
        log("Failed to download backup keys: " + reply->errorString());
        finishRestore(false, tr("Could not download the key backup. Please try again."));
        return;
    }

    mBackupKeys.clear();
    mBackupImported.clear();
    mBackupKnown = mBackupFailed = 0;
    QVariantMap rooms = parseJson(reply->readAll())["rooms"].toMap();
    for (QVariantMap::const_iterator r = rooms.constBegin(); r != rooms.constEnd(); ++r) {
        QVariantMap sessions = r.value().toMap()["sessions"].toMap();
        for (QVariantMap::const_iterator s = sessions.constBegin(); s != sessions.constEnd(); ++s) {
            BackupKey key;
            key.roomId    = r.key();
            key.sessionId = s.key();
            key.data      = s.value().toMap();
            mBackupKeys << key;
        }
    }
    if (mBackupKeys.isEmpty()) {
        mBackupKeys << BackupKey(); // importBackupKeys() reports the result
        mBackupKnown = -1;
    }
    importBackupKeys();
}

// There can be thousands, so a few at a time. The app would stand still otherwise.
void MatrixApi::importBackupKeys()
{
    if (mBackupKeys.isEmpty() || mAccessToken.isEmpty() || mBackupPrivateKey.empty()) return;
    bool none = mBackupKnown < 0;
    if (none) {
        mBackupKeys.clear();
        mBackupKnown = 0;
    }

    QTime timer;
    timer.start();
    mDb.beginTransaction();
    while (!mBackupKeys.isEmpty() && timer.elapsed() < 60) {
        const BackupKey next = mBackupKeys.takeFirst();

        // Skip what we have before the slow part
        qint64 ownIndex = mOlm.megolmSessionFirstIndex(next.roomId, next.sessionId);
        qint64 theirIndex = next.data["first_message_index"].toLongLong();
        if (ownIndex >= 0 && ownIndex <= theirIndex) {
            // If ours goes further back, it is still worth adding
            if (ownIndex == theirIndex)
                mDb.markBackedUp(next.roomId, next.sessionId, mBackupVersion);
            mBackupKnown++;
            continue;
        }

        QVariantMap enc = next.data["session_data"].toMap();
        std::string plain;
        if (!BackupCrypto::decryptSessionData(mBackupPrivateKey,
                                              toStdString(enc["ephemeral"]),
                                              toStdString(enc["ciphertext"]),
                                              toStdString(enc["mac"]), plain)) {
            mBackupFailed++;
            continue;
        }

        QVariantMap key = parseJson(QByteArray(plain.data(), plain.size()));
        if (key["algorithm"].toString() == "m.megolm.v1.aes-sha2" &&
            mOlm.importExportedMegolmSession(
                next.roomId, key["sender_key"].toString(), next.sessionId,
                key["session_key"].toString(),
                key["sender_claimed_keys"].toMap()["ed25519"].toString(),
                key["forwarding_curve25519_key_chain"].toStringList())) {
            mBackupImported << next.sessionId;
            mDb.markBackedUp(next.roomId, next.sessionId, mBackupVersion);
        } else
            mBackupFailed++;
    }
    mDb.commitTransaction();
    if (!mBackupKeys.isEmpty()) {
        // The app is waiting for it if the user asked, otherwise leave it some air
        QTimer::singleShot(mRestoringBackup ? 0 : 60, this, SLOT(importBackupKeys()));
        return;
    }

    const QStringList imported = mBackupImported;
    const int known = mBackupKnown, failed = mBackupFailed;
    mBackupImported.clear();
    if (!mBackupState.isEmpty())
        mDb.saveSyncState("backup_state", mBackupState);
    backupsRead.insert(mUserId);
    mBackupInStep = true;
    backUpSoon(2000);

    log("Key backup: " + QString::number(imported.size()) + " imported, " +
        QString::number(known) + " already known, " + QString::number(failed) + " failed");

    foreach (const QString &sessionId, imported)
        decryptPendingMessages(sessionId);

    if (!imported.isEmpty()) {
        QString msg = tr("Imported %1 keys from backup").arg(imported.size());
        setSuccessMessage(msg);
        finishRestore(true, tr("Imported %1 keys from backup.").arg(imported.size()));
    } else if (failed > 0) {
        finishRestore(false, tr("No keys could be imported from the backup."));
    } else {
        finishRestore(true, known > 0 ? tr("All backed up keys are already on this device.")
                                      : tr("The key backup is empty."));
    }
}

// ---------------------------------------------------------------------------
// Adding new keys to the backup
//
// A key that is not in this version of the backup is sent there, a few at a time.
// Database::markBackedUp() remembers which are.
// ---------------------------------------------------------------------------

// The server says which public key the backup has. Whoever has the private key for it
// can read what we send, so it has to be the one from the user's recovery key.
bool MatrixApi::canBackUp() const
{
    return !mAccessToken.isEmpty() && !mBackupVersion.isEmpty() && !mBackupPrivateKey.empty() &&
           BackupCrypto::publicKeyFromPrivate(mBackupPrivateKey) == toStdString(mBackupPublicKey);
}

// Several keys often arrive together. An earlier time that is already set stays.
void MatrixApi::backUpSoon(int ms)
{
    if (!mBackupTimer->isActive() || mBackupTimer->interval() > ms) mBackupTimer->start(ms);
    emit backupStatusChanged();
}

int MatrixApi::keysNotBackedUp()
{
    QString version = canBackUp() ? mBackupVersion : mDb.loadSyncState("backup_version");
    // Without a backup it is all of them, and no key has this version
    return mDb.countKeysToBackUp(version.isEmpty() ? QString("-") : version);
}

QString MatrixApi::backupStatus()
{
    if (mAccessToken.isEmpty()) return QString();
    if (mRecoveryKey.isEmpty())
        return tr("New message keys are only on this phone. Enter your recovery key to back them up.");
    if (!mBackupProblem.isEmpty()) return tr("Key backup: %1").arg(mBackupProblem);
    if (!canBackUp()) return tr("Key backup: checking...");
    int left = mDb.countKeysToBackUp(mBackupVersion);
    if (left == 0) return tr("All message keys are backed up");
    return left == 1 ? tr("%1 message key is waiting to be backed up").arg(left)
                     : tr("%1 message keys are waiting to be backed up").arg(left);
}

void MatrixApi::uploadNewKeys()
{
    if (!canBackUp() || !mUploadingKeys.isEmpty() || mCreatingBackup) return;
    if (mRestoringBackup || !mBackupKeys.isEmpty()) return; // it calls backUpSoon() at the end

    QVariantMap rooms;
    foreach (const QVariant &v, mDb.loadKeysToBackUp(mBackupVersion, 20)) {
        QVariantMap session = v.toMap();
        QString roomId    = session["roomId"].toString();
        QString sessionId = session["sessionId"].toString();
        QVariantMap data  = mOlm.buildKeyBackupData(session, mBackupPublicKey);
        if (data.isEmpty()) {
            // It can't be read, so there is nothing to save. Don't try it forever.
            log("Could not read a message key for the backup: " + sessionId);
            mDb.markBackedUp(roomId, sessionId, mBackupVersion);
            continue;
        }

        // Make sure that it can be restored, before anyone relies on it
        QVariantMap enc = data["session_data"].toMap();
        std::string plain;
        QString expected = mOlm.exportMegolmSession(roomId, session["senderKey"].toString(), sessionId);
        if (!BackupCrypto::decryptSessionData(mBackupPrivateKey, toStdString(enc["ephemeral"]),
                                              toStdString(enc["ciphertext"]), toStdString(enc["mac"]), plain) ||
            parseJson(QByteArray(plain.data(), plain.size()))["session_key"].toString() != expected) {
            log("Encrypting for the key backup does not work, so nothing was sent");
            mBackupProblem = tr("Encrypting the keys failed");
            mUploadingKeys.clear();
            emit backupStatusChanged();
            return;
        }

        QVariantMap room     = rooms[roomId].toMap();
        QVariantMap sessions = room["sessions"].toMap();
        sessions[sessionId]  = data;
        room["sessions"]     = sessions;
        rooms[roomId]        = room;
        mUploadingKeys << session;
    }
    if (mUploadingKeys.isEmpty()) {
        // Perhaps they all were unreadable
        if (mDb.countKeysToBackUp(mBackupVersion) > 0) backUpSoon(500);
        else emit backupStatusChanged();
        return;
    }

    QVariantMap body;
    body["rooms"] = rooms;
    QNetworkReply *reply = mNam->put(
        buildRequest("/_matrix/client/v3/room_keys/keys?version=" +
                     QString::fromLatin1(QUrl::toPercentEncoding(mBackupVersion))),
        stringifyJson(body).toUtf8());
    reply->setProperty("version", mBackupVersion);
    connect(reply, SIGNAL(finished()), this, SLOT(onNewKeysReply()));
}

void MatrixApi::onNewKeysReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (mAccessToken.isEmpty()) return;

    const QVariantList sent = mUploadingKeys;
    mUploadingKeys.clear();
    QVariantMap answer = parseJson(reply->readAll());
    int status = httpStatus(reply);
    if (status == 429) {
        backUpSoon(qBound(1000, answer["retry_after_ms"].toInt(), 300000));
        return;
    }
    if (status == 403 || status == 404) {
        // Another device deleted the backup or made a new one. Look for it, but not
        // over and over.
        log("The key backup is not there any more");
        mBackupVersion.clear();
        mBackupProblem = tr("The backup was replaced");
        emit backupStatusChanged();
        QTimer::singleShot(300000, this, SLOT(autoRestoreBackup()));
        return;
    }
    if (reply->error() != QNetworkReply::NoError) {
        log("Could not add keys to the backup: " + reply->errorString());
        backUpSoon(300000);
        return;
    }

    QString version = reply->property("version").toString();
    mDb.beginTransaction();
    foreach (const QVariant &v, sent) {
        const QVariantMap s = v.toMap();
        mDb.markBackedUp(s.value("roomId").toString(), s.value("sessionId").toString(), version,
                         s.value("savedAt").toLongLong());
    }
    mDb.commitTransaction();

    // If the server has exactly ours more than before, no other device added any, and
    // the whole backup doesn't have to be read at the next start
    int count = answer["count"].toInt();
    if (count != mBackupCount + sent.size()) mBackupInStep = false;
    mBackupCount = count;
    QString etag = answer["etag"].toString();
    if (mBackupInStep && !etag.isEmpty())
        mDb.saveSyncState("backup_state", version + ":" + etag);

    int left = mDb.countKeysToBackUp(version);
    log("Added " + QString::number(sent.size()) + " keys to the backup, " + QString::number(left) + " left");
    if (left > 0) backUpSoon(500);
    else emit backupStatusChanged();
}

// ---------------------------------------------------------------------------
// Key backup creation
//
// 1. GET room_keys/version - stop if a backup exists, as creating another
//    would replace it for the user's other devices too.
// 2. POST room_keys/version with a new public key.
// 3. PUT room_keys/keys in chunks.
// ---------------------------------------------------------------------------

void MatrixApi::failKeyBackup(const QString &msg)
{
    log("Key backup failed: " + msg);
    mCreatingBackup = false;
    mBackupQueue.clear();
    mBackupChunk.clear();
    setLoading(false);
    setError(msg);
}

void MatrixApi::createKeyBackup()
{
    if (mCreatingBackup) return;
    if (mAccessToken.isEmpty() || !mOlm.isInitialized()) {
        setError(tr("Not logged in or encryption not initialized"));
        return;
    }

    log("Creating new key backup...");
    mCreatingBackup = true;
    setLoading(true);

    QNetworkReply *reply = mNam->get(buildRequest("/_matrix/client/v3/room_keys/version"));
    connect(reply, SIGNAL(finished()), this, SLOT(onBackupCheckReply()));
}

void MatrixApi::onBackupCheckReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (!mCreatingBackup) return;

    if (reply->error() == QNetworkReply::NoError) {
        failKeyBackup(tr("Your account already has a key backup. Restore it with your recovery key instead."));
        return;
    }
    if (httpStatus(reply) != 404) {
        failKeyBackup(tr("Could not check for an existing key backup: %1").arg(reply->errorString()));
        return;
    }

    std::string key;
    if (!BackupCrypto::secureRandom(BackupCrypto::KEY_LENGTH, key)) {
        failKeyBackup(tr("No secure random source available, cannot create a backup key."));
        return;
    }
    std::string pub = BackupCrypto::publicKeyFromPrivate(key);
    if (pub.empty()) {
        failKeyBackup(tr("Failed to generate backup key"));
        return;
    }
    mBackupPrivateKey = key;
    mBackupPublicKey  = QString::fromLatin1(pub.data(), pub.size());

    QVariantMap authData;
    authData["public_key"] = mBackupPublicKey;
    QVariantMap userSig;
    userSig["ed25519:" + mOlm.deviceId()] = mOlm.signJson(authData);
    QVariantMap signatures;
    signatures[mUserId] = userSig;
    authData["signatures"] = signatures;

    QVariantMap body;
    body["algorithm"] = QString(BACKUP_ALGORITHM);
    body["auth_data"] = authData;

    QNetworkReply *create = mNam->post(buildRequest("/_matrix/client/v3/room_keys/version"),
                                       stringifyJson(body).toUtf8());
    connect(create, SIGNAL(finished()), this, SLOT(onBackupCreateReply()));
}

void MatrixApi::onBackupCreateReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (!mCreatingBackup) return;

    QString version = parseJson(reply->readAll())["version"].toString();
    if (reply->error() != QNetworkReply::NoError || version.isEmpty()) {
        failKeyBackup(tr("Failed to create key backup: %1").arg(reply->errorString()));
        return;
    }
    log("Created backup version " + version);
    mBackupVersion = version;

    // The backup now exists, so hand over the key before uploading anything
    std::string recoveryKey = BackupCrypto::encodeRecoveryKey(mBackupPrivateKey);
    setRecoveryKey(QString::fromLatin1(recoveryKey.data(), recoveryKey.size()));
    saveSession();
    emit keyBackupCreated(mRecoveryKey);

    mBackupUploaded = 0;
    mBackupQueue = mDb.loadAllMegolmInboundSessions();
    uploadNextBackupChunk();
}

void MatrixApi::uploadNextBackupChunk()
{
    QVariantMap rooms;
    int count = 0;
    while (!mBackupQueue.isEmpty() && count < BACKUP_CHUNK_SIZE) {
        QVariantMap session = mBackupQueue.takeFirst().toMap();
        QVariantMap data = mOlm.buildKeyBackupData(session, mBackupPublicKey);
        if (data.isEmpty()) {
            log("Could not back up session " + session["sessionId"].toString());
            continue;
        }
        QString roomId = session["roomId"].toString();
        QVariantMap room = rooms[roomId].toMap();
        QVariantMap sessions = room["sessions"].toMap();
        sessions[session["sessionId"].toString()] = data;
        room["sessions"] = sessions;
        rooms[roomId] = room;
        count++;
    }

    if (count == 0) {
        mCreatingBackup = false;
        mBackupChunk.clear();
        setLoading(false);
        log("Key backup complete");
        setSuccessMessage(tr("Key backup created with %1 keys").arg(mBackupUploaded));
        return;
    }

    mBackupChunk.clear();
    mBackupChunk["rooms"] = rooms;
    mBackupUploaded += count;
    sendBackupChunk();
}

void MatrixApi::sendBackupChunk()
{
    if (!mCreatingBackup) return;
    QNetworkReply *reply = mNam->put(
        buildRequest("/_matrix/client/v3/room_keys/keys?version=" +
                     QString::fromLatin1(QUrl::toPercentEncoding(mBackupVersion))),
        stringifyJson(mBackupChunk).toUtf8());
    connect(reply, SIGNAL(finished()), this, SLOT(onBackupUploadReply()));
}

void MatrixApi::onBackupUploadReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (!mCreatingBackup) return;

    if (httpStatus(reply) == 429) {
        int delay = parseJson(reply->readAll())["retry_after_ms"].toInt();
        QTimer::singleShot(qBound(1000, delay, 60000), this, SLOT(sendBackupChunk()));
        return;
    }
    if (reply->error() != QNetworkReply::NoError) {
        failKeyBackup(tr("The key backup was created, but not all keys could be uploaded: %1")
                      .arg(reply->errorString()));
        return;
    }
    uploadNextBackupChunk();
}

// Requests that are still running belong to the account that made them. Their
// answers must not end up in another one, so each gets its own connections.
void MatrixApi::openNetwork()
{
    if (mNam) {
        mNam->disconnect(this);
        foreach (QNetworkReply *reply, mNam->findChildren<QNetworkReply*>()) {
            reply->disconnect(this);
            reply->abort();
        }
        mNam->deleteLater(); // this may be called because of one of its replies
    }
    foreach (QNetworkAccessManager *old, mOldNams) {
        old->disconnect(this);
        foreach (QNetworkReply *reply, old->findChildren<QNetworkReply*>()) {
            reply->disconnect(this);
            reply->abort();
        }
        old->deleteLater();
    }
    mOldNams.clear();
    mNam = new QNetworkAccessManager(this);
    connect(mNam, SIGNAL(sslErrors(QNetworkReply*,QList<QSslError>)),
            this, SLOT(onSslErrors(QNetworkReply*,QList<QSslError>)));
}

// If it isn't done by then. QTimer::singleShot() can't do it: in Qt 4.8, abort() is not a slot.
void MatrixApi::abortAfter(QNetworkReply *reply, int ms)
{
    QTimer *timer = new QTimer(reply); // goes with it
    timer->setSingleShot(true);
    connect(timer, SIGNAL(timeout()), this, SLOT(onTooLate()));
    timer->start(ms);
}

void MatrixApi::onTooLate()
{
    QNetworkReply *reply = sender() ? qobject_cast<QNetworkReply*>(sender()->parent()) : 0;
    if (reply && reply->isRunning()) reply->abort();
}

// Connections are kept open and used again. After a change of network they lead nowhere,
// and what is sent through one of them waits forever.
void MatrixApi::renewConnections()
{
    // What a message waits for. If it isn't done soon, the message fails and can be sent
    // again. The server recognizes one that did arrive. Files may take longer.
    foreach (QNetworkReply *reply, mNam->findChildren<QNetworkReply*>()) {
        QString path = reply->url().path();
        if (reply->isRunning() && (path.contains("/send/") || path.contains("/sendToDevice/") ||
                                   path.contains("/keys/") || path.endsWith("/members") ||
                                   path.contains("/state/m.room.encryption")))
            abortAfter(reply, 30000);
    }
    mOldNams << mNam;
    mNam = new QNetworkAccessManager(this);
    connect(mNam, SIGNAL(sslErrors(QNetworkReply*,QList<QSslError>)),
            this, SLOT(onSslErrors(QNetworkReply*,QList<QSslError>)));
    dropOldConnections();
}

void MatrixApi::dropOldConnections()
{
    for (int i = mOldNams.size() - 1; i >= 0; i--) {
        if (mOldNams.at(i)->findChild<QNetworkReply*>()) continue;
        mOldNams.takeAt(i)->deleteLater();
    }
}

void MatrixApi::resetState()
{
    stopSync();
    stopAudio();
    openNetwork();
    setLoading(false);
    setError(QString());

    mOlm.reset();

    mSigningUp = false;
    mSignUpUnclear = false;
    mSignUpPin.clear();
    mSignUpInvite.clear();
    mSignUpPassword.clear();
    mCreatingRecovery = false;
    mRecoverySteps.clear();
    mNewBackupKey.clear();

    // Forget backup keys, so they aren't used for the next account
    setRecoveryKey(QString());
    setBackupPassphrase(QString());
    mBackupPrivateKey.clear();
    mBackupPublicKey.clear();
    mBackupVersion.clear();
    mBackupState.clear();
    mBackupTimer->stop();
    mUploadingKeys.clear();
    mBackupCount = 0;
    mBackupInStep = false;
    mBackupProblem.clear();
    mBackupKeys.clear();
    mBackupImported.clear();
    mBackupQueue.clear();
    mBackupChunk.clear();
    mCreatingBackup = false;
    mRestoringBackup = false;
    mVerifyingDevice = false;
    mRestoreMessage.clear();
    mSelfSigningSeed.clear();
    mPreviousRecoveryKey.clear();
    mSas->reset();
    mVerificationQueue.clear();
    mVerifyTimer->stop();
    mVerifiedWith = SasVerification::Device();
    mSecretRequest.clear();
    mBackupKeyShared = false;

    mAccessToken.clear();
    mUserId.clear();
    mSyncToken.clear();
    mCurrentRoomId = "";
    mEncryptedRooms.clear();
    mRoomMembers.clear();
    mMemberCounts.clear();
    mServiceMembers.clear();
    mSpaces.clear();
    mSpaceChildren.clear();
    mSentEventIds.clear();
    mSending.clear();
    mSendingEvents.clear();
    mUploads.clear();
    mDelayed.clear();
    mFailed.clear();
    mPlainRooms.clear();
    mEncryptionChecks.clear();
    mPreparingRooms.clear();
    mWaitingEvents.clear();
    mWaitingUploads.clear();
    mAllMuted = false;
    mMutedRooms.clear();
    mMentionRooms.clear();
    mNewChatBusy = false;
    mInviteActions.clear();
    mLeavingRooms.clear();
    mSearchId++;
    mDetailsId++;
    mDetails.clear();
    mBrowseId++;
    mBrowseSpace.clear();
    mBrowseRooms.clear();
    mNewRooms.clear();
    mMissingMembers.clear();
    mPreviewQueue.clear();
    mPreviewActive = false;
    mNameQueue.clear();
    mNameLookupActive = false;
    mReactionsBusy.clear();
    mQuotesAsked.clear();
    mQuotesMissing.clear();
    mTyping.clear();
    mPresence.clear();
    mPresenceQueue.clear();
    mPresenceAsked.clear();
    mBlocked.clear();
    mDirectRooms.clear();
    mDirectRoomsKnown = false;
    mNamedRooms.clear();
    mPhotoQueue.clear();
    mPhotoCaptions.clear();
    mPhotoSending.clear();
    mReceiptsRoom.clear();
    mReceipts.clear();
    mReceiptsAsked.clear();
    mPresenceBusy = false;
    mStatusSetAt = 0;
    mStatusAskedAt = 0;
    mProfileQueue.clear();
    mProfileAsked.clear();
    mProfileBusy = false;
    mPresenceFailures = 0;
    mSyncFailures = 0;
    mSyncFailing = false;
    mTypingRoom.clear();
    mTypingTimer->stop();
    mCallMembers.clear();
    mDeviceMessages.clear();
    mWaitingCallKeys.clear();
    mKeyRequests.clear();
    mDevicesKnown.clear();
    mDevicesAsked.clear();
    mDevicesWanted.clear();
    mAvatarQueue.clear();
    mAvatarLookupActive = false;
    mMediaDownloads.clear();
    mListPictures.clear();
    mListPicturesAsked.clear();
    mMissingPictures.clear();
    mMediaWorker.cancel();
    mShownAsTheyAre.clear();
    mPreviewUploads.clear();
    mPreviewInfos.clear();
    mCaptions.clear();
    mLookBusy = false;
    mLookId++; // what is still on its way doesn't count
    mLookChanges.clear();
    mMentionsOut.clear();
    mMentionsIn.clear();
    mMentionRoom.clear();
    mMentionPeople.clear();
    mMentionAsked = 0;
    mUploadLimit = 0;
    mBackupPassphrase.clear();
    mHomeserver.clear();
    mKeysUploadCooldown = 0;
    mSslErrorShown = false;
    mInitialSync = false;
}

void MatrixApi::announceAccount()
{
    emit loggedInChanged();
    emit userIdChanged();
    emit hasSavedSessionChanged();
    emit showReadReceiptsChanged();
    emit showDisplayNamesChanged();
    emit showTypingChanged();
    emit enterSendsChanged();
    emit cleanPhotosChanged();
    emit showPresenceChanged();
    emit quickReactionsChanged();
    emit backupStatusChanged();
    emit accountChanged();
    emit backupStatusChanged(); // logged in again by now
}

// Otherwise it stays in the account's list of devices, and its token keeps working
void MatrixApi::endServerSession()
{
    if (mAccessToken.isEmpty()) return;
    // resetState() cuts off everything on mNam, but this has to get through
    QNetworkAccessManager *nam = new QNetworkAccessManager(this);
    QNetworkReply *reply = nam->post(buildRequest("/_matrix/client/v3/logout"), QByteArray("{}"));
    reply->setProperty("userId", mUserId);
    connect(reply, SIGNAL(finished()), this, SLOT(onServerLogoutReply()));
    abortAfter(reply, 30000);
}

void MatrixApi::onServerLogoutReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->manager()->deleteLater(); // and the reply with it
    // 401: it had ended already
    if (reply->error() == QNetworkReply::NoError || httpStatus(reply) == 401) {
        log("The server ended the session");
        return;
    }
    log("The server did not end the session: " + reply->errorString());
    emit actionFailed(tr("%1 is logged out on this phone, but the server could not be told. Remove this session on another device.")
                      .arg(reply->property("userId").toString()));
}

void MatrixApi::logout(bool tellServer)
{
    log("Logging out and clearing session data...");
    stopSync();
    if (tellServer)
        endServerSession();
    emit loggedOut();

    clearSession();
    mDb.clearAll();
    KeyStore::remove(mAccount);
    log("Clearing media cache: " + mCacheDir);
    mMediaWorker.cancel();
    mMediaWorker.wait(); // or it would write one more file
    foreach (const QString &file, QDir(mCacheDir).entryList(QDir::Files))
        QFile::remove(mCacheDir + "/" + file);
    resetState();
    mDebugLog.clear(); // Clear old account logs too
    LogFile::clear();

    // Without another account, the next login uses the same, now empty, files
    AccountFiles gone = AccountFiles::current();
    QList<int> others = AccountFiles::loggedIn();
    others.removeAll(gone.number());
    if (!others.isEmpty()) {
        emit accountOpening(others.first());
        AccountFiles::setCurrent(others.first());
        openStorage(AccountFiles::current());
        gone.remove();
    }
    log("Logout complete, notifying UI...");
    announceAccount();
}

QVariantList MatrixApi::accounts() const
{
    QVariantList list;
    int current = AccountFiles::current().number();
    foreach (int number, AccountFiles::loggedIn()) {
        QVariantMap account;
        account["number"]  = number;
        account["userId"]  = AccountFiles(number).userId();
        account["current"] = number == current;
        list.append(account);
    }
    return list;
}

// Whether switching now could lose a message
bool MatrixApi::isSending() const
{
    if (!mWaitingEvents.isEmpty() || !mWaitingUploads.isEmpty() || !mPhotoQueue.isEmpty() ||
        !mDelayed.isEmpty()) return true;
    foreach (QNetworkAccessManager *nam, QList<QNetworkAccessManager*>(mOldNams) << mNam) {
        foreach (QNetworkReply *reply, nam->findChildren<QNetworkReply*>()) {
            QString path = reply->url().path();
            if (reply->isRunning() && (path.contains("/send/") || path.contains("/sendToDevice/") ||
                                       path.contains("/upload")))
                return true;
        }
    }
    return false;
}

bool MatrixApi::switchAccount(int number)
{
    AccountFiles before = AccountFiles::current();
    if (number == before.number()) return true;
    if (!AccountFiles::numbers().contains(number)) return false;
    if (isSending()) {
        emit actionFailed(tr("Something is still being sent. Please try again in a moment."));
        return false;
    }
    QTime timer;
    timer.start();
    emit accountClosing();
    bool unused = !mHasSavedSession;
    resetState();
    int closed = timer.elapsed();
    emit accountOpening(number);
    AccountFiles::setCurrent(number);
    openStorage(AccountFiles::current());
    int opened = timer.elapsed();
    if (unused)
        before.remove(); // nobody logged in to it
    announceAccount();
    log("Timing: switched account, closed after " + QString::number(closed) + " ms, opened after " +
        QString::number(opened) + " ms, shown after " + QString::number(timer.elapsed()) + " ms");
    return true;
}

void MatrixApi::requestAccount(int number)
{
    if (mRequestedAccount > 0) return; // busy with it
    mRequestedAccount = number;
    emit accountSwitching(AccountFiles(number).userId());
    QTimer::singleShot(250, this, SLOT(switchToRequested()));
}

void MatrixApi::switchToRequested()
{
    bool success = switchAccount(mRequestedAccount);
    mRequestedAccount = 0;
    emit accountSwitchDone(success);
}

void MatrixApi::addAccount()
{
    if (isSending()) {
        emit actionFailed(tr("Something is still being sent. Please try again in a moment."));
        return;
    }
    int number = AccountFiles::add();
    {
        // Someone who hides what they read wants that in every account
        QSettings settings(APP_ID, AccountFiles(number).sessionSettings());
        settings.setValue("showReadReceipts", showReadReceipts());
        settings.setValue("showDisplayNames", showDisplayNames());
        settings.setValue("showTyping", showTyping());
        settings.setValue("enterSends", enterSends());
        settings.setValue("cleanPhotos", cleanPhotos());
        settings.setValue("showPresence", showPresence());
        settings.setValue("leaveOutUnverified", leaveOutUnverified());
        settings.setValue("usualLooks", usualLooks());
        settings.setValue("quickReactions", quickReactions());
    }
    mPreviousAccount = AccountFiles::current().number();
    switchAccount(number);
}

void MatrixApi::cancelAddAccount()
{
    QList<int> others = AccountFiles::loggedIn();
    if (mHasSavedSession || others.isEmpty()) return;
    switchAccount(others.contains(mPreviousAccount) ? mPreviousAccount : others.first());
}

void MatrixApi::onLoginReply()
{
    setLoading(false);
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();

    QByteArray data = reply->readAll();
    QVariantMap obj = parseJson(data);

    if (reply->error() != QNetworkReply::NoError) {
        int status = httpStatus(reply);
        if (obj.contains("error"))
            setError(obj["error"].toString());
        else if (status == 404 || status == 405)
            setError(tr("There is no Matrix server at %1. Please check the homeserver address.")
                     .arg(mHomeserver));
        else
            setError(reply->errorString());
        return;
    }

    mAccessToken = obj["access_token"].toString();
    mUserId = obj["user_id"].toString();

    if (mAccessToken.isEmpty()) {
        setError(tr("No access token in response"));
        return;
    }

    foreach (int number, AccountFiles::loggedIn()) {
        if (AccountFiles(number).userId() != mUserId) continue;
        // Two copies of an account would get in each other's way in the Hub
        QNetworkReply *undo = mNam->post(buildRequest("/_matrix/client/v3/logout"), QByteArray("{}"));
        connect(undo, SIGNAL(finished()), undo, SLOT(deleteLater()));
        QString userId = mUserId;
        mAccessToken.clear();
        mUserId.clear();
        setError(tr("%1 is already logged in on this phone.").arg(userId));
        return;
    }

    log("Logged in as: " + mUserId);
    saveSession();
    emit loggedInChanged();
    emit userIdChanged();

    // Initialise Olm and upload device keys
    QString deviceId = obj["device_id"].toString();
    if (deviceId.isEmpty())
        deviceId = mSettings->value("deviceId").toString();
    if (deviceId.isEmpty()) {
        // Generate a simple device ID if server didn't return one
        deviceId = "BB10_" + QString::number(QDateTime::currentMSecsSinceEpoch());
    }
    mSettings->setValue("deviceId", deviceId);
    mSettings->sync();

    lockKeys();
    saveSession(); // now that there is a key to lock it with
    if (mSigningUp) {
        // Stays until the recovery key is saved, also if the app is closed before
        mSettings->setValue("recoveryPending", true);
        mSettings->sync();
        mSigningUp = false;
        mSignUpUnclear = false;
        mSignUpPin.clear();
        mSignUpInvite.clear();
        // The server takes the name as it is in the address, in small letters
        QVariantMap shown;
        shown["displayname"] = Pin::shownName(mUserId);
        QNetworkReply *name = mNam->put(buildRequest("/_matrix/client/v3/profile/" +
            QString::fromLatin1(QUrl::toPercentEncoding(mUserId)) + "/displayname"), stringifyJson(shown).toUtf8());
        connect(name, SIGNAL(finished()), name, SLOT(deleteLater()));
        emit recoveryPendingChanged();
    }
    if (mOlm.initialize(mUserId, deviceId, true)) {
        uploadKeys();
        if (!mRecoveryKey.isEmpty())
            fetchBackupVersion();
    } else
        log("WARNING: OlmManager init failed");

    startSync();
}

// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// Audio playback wrappers — called from QML via matrixApi.playAudio() etc.
// Using wrappers because QObject* Q_PROPERTY slots aren't directly callable
// from QML on BB10/Cascades without going through the owning object.
// ---------------------------------------------------------------------------

void MatrixApi::playAudio(const QString &filePath)
{
    if (!mVoicePlayer) return;
    qDebug() << "MatrixApi::playAudio:" << filePath;
    QMetaObject::invokeMethod(mVoicePlayer, "play", Q_ARG(QString, filePath));
}

void MatrixApi::pauseAudio()
{
    if (!mVoicePlayer) return;
    QMetaObject::invokeMethod(mVoicePlayer, "pause");
}

void MatrixApi::stopAudio()
{
    if (!mVoicePlayer) return;
    QMetaObject::invokeMethod(mVoicePlayer, "stop");
}

void MatrixApi::onAudioPositionChanged()
{
    if (!mVoicePlayer) return;
    mAudioPositionMs = mVoicePlayer->property("positionMs").toInt();
    emit audioPositionMsChanged();
}

void MatrixApi::onAudioPlayingChanged()
{
    if (!mVoicePlayer) return;
    mAudioPlaying = mVoicePlayer->property("playing").toBool();
    emit audioPlayingChanged();
}

// Sync
// ---------------------------------------------------------------------------

void MatrixApi::startSync()
{
    if (mSyncing) return;
    mSyncing = true;
    mCaughtUp = false;
    log("Starting sync...");
    if (!mOnlyReceives) {
        QNetworkReply *config = mNam->get(buildRequest("/_matrix/client/v1/media/config"));
        connect(config, SIGNAL(finished()), this, SLOT(onUploadLimitReply()));
        loadProfile(QString());
    }
    doSync();
}

void MatrixApi::stopSync()
{
    mSyncing = false;
    mSyncTimer->stop();
    mSyncWatchdog->stop();
    // The answer may come after logging in to another account, and must not end
    // up there. onSyncReply() ignores it once mSyncReply is cleared.
    QNetworkReply *reply = mSyncReply;
    mSyncReply = 0;
    if (reply) reply->abort();
}

// ---------------------------------------------------------------------------
// Sharing message keys with our other devices
//
// Whoever controls the server can add a device to the account, and can also send
// signing keys of their own that make it look verified. So the server's word is not
// enough: the device has to match something that was proven on this phone, by the
// recovery key or by comparing emoji. See ownDeviceTrusted().
// ---------------------------------------------------------------------------

void MatrixApi::handleKeyRequest(const KeyRequest &request)
{
    if (request.deviceId.isEmpty() || request.deviceId == mOlm.deviceId()) return;
    if (mKeyRequests.isEmpty() && mDevicesKnown.contains(mUserId)) {
        QVariantMap device = trustedOwnDevice(request.deviceId);
        if (!device.isEmpty()) {
            forwardRoomKey(request, device["curve25519Key"].toString());
            return;
        }
    }
    // It may be new, or verified just now: decide with a fresh list
    if (mKeyRequests.size() >= 200) return;
    mKeyRequests.append(request);
    if (mKeyRequests.size() == 1)
        queryDeviceKeys(QStringList() << mUserId);
}

void MatrixApi::answerKeyRequests()
{
    QList<KeyRequest> requests = mKeyRequests;
    mKeyRequests.clear();
    foreach (const KeyRequest &request, requests) {
        QVariantMap device = trustedOwnDevice(request.deviceId);
        if (device.isEmpty())
            log("Not sharing a message key: device " + request.deviceId + " is not verified on this phone");
        else
            forwardRoomKey(request, device["curve25519Key"].toString());
    }
}

QVariantMap MatrixApi::trustedOwnDevice(const QString &deviceId)
{
    foreach (const QVariant &v, mDb.loadDeviceKeys(mUserId)) {
        QVariantMap device = v.toMap();
        if (device["deviceId"].toString() == deviceId)
            return device["verified"].toBool() ? device : QVariantMap();
    }
    return QVariantMap();
}

// Remember a key of the account that was proven on this phone. It is deleted with
// everything else when logging out.
void MatrixApi::trustOwnKey(const QString &name, const QString &key)
{
    if (key.isEmpty()) return;
    if (mDb.loadSyncState("trusted:" + name) != key) {
        mDb.saveSyncState("trusted:" + name, key);
        mDb.clearOutboundMegolmSessions(); // other devices may get the next keys now
    }
    mDevicesKnown.remove(mUserId); // look at our devices again before the next answer
}

// isSigned: the signing key has signed the device, and the master key the signing key
bool MatrixApi::ownDeviceTrusted(const QString &deviceId, const QString &ed25519, const QString &curve25519,
                                 const QString &masterKey, const QString &signingKey, bool isSigned)
{
    if (isSigned && !signingKey.isEmpty() && mDb.loadSyncState("trusted:signing") == signingKey) return true;
    if (isSigned && !masterKey.isEmpty() && mDb.loadSyncState("trusted:master") == masterKey) return true;
    // The user compared emoji with this very device
    return mDb.loadSyncState("trusted:device:" + deviceId) == ed25519 + " " + curve25519;
}

void MatrixApi::forwardRoomKey(const KeyRequest &request, const QString &targetCurve25519)
{
    const QString roomId = request.roomId, senderKey = request.senderKey;
    const QString sessionId = request.sessionId, requestingDeviceId = request.deviceId;
    QString sessionKey = mOlm.exportMegolmSession(roomId, senderKey, sessionId);
    if (sessionKey.isEmpty()) {
        log("Cannot forward key: session not found in DB: " + sessionId);
        return;
    }

    QVariantMap content;
    content["algorithm"]  = "m.megolm.v1.aes-sha2";
    content["room_id"]    = roomId;
    content["session_id"] = sessionId;
    content["session_key"]= sessionKey;
    content["sender_key"] = senderKey;
    content["sender_claimed_ed25519_key"] = ""; // TODO: store this in DB if needed
    content["forwarding_curve25519_key_chain"] = QVariantList() << mOlm.curve25519Key();

    QVariantMap event;
    event["type"]    = "m.forwarded_room_key";
    event["content"] = content;

    QString eventJson = stringifyJson(event);

    // Encrypt with Olm (uses existing session if available)
    QVariantMap olmMsg = mOlm.encryptOlmMessage(targetCurve25519, "", eventJson);
    if (olmMsg.isEmpty()) {
        log("No Olm session for device " + requestingDeviceId + ", cannot forward key yet");
        return;
    }

    QVariantMap ctMap   = olmMsg["ciphertext"].toMap();
    QVariantMap ctEntry = ctMap[targetCurve25519].toMap();

    QVariantMap deviceMsg;
    deviceMsg["algorithm"]  = "m.olm.v1.curve25519-aes-sha2";
    deviceMsg["sender_key"] = mOlm.curve25519Key();
    
    QVariantMap finalCtMap;
    QVariantMap finalCtEntry;
    finalCtEntry["type"] = ctEntry["type"].toInt();
    finalCtEntry["body"] = ctEntry["body"].toString();
    finalCtMap[targetCurve25519] = finalCtEntry;
    deviceMsg["ciphertext"] = finalCtMap;

    QVariantMap userMsg;
    userMsg[requestingDeviceId] = deviceMsg;

    QVariantMap messages;
    messages[mUserId] = userMsg;

    QVariantMap payload;
    payload["messages"] = messages;

    QString endpoint = "/_matrix/client/v3/sendToDevice/m.room.encrypted/" +
                       QString::number(QDateTime::currentMSecsSinceEpoch());
    QNetworkRequest req = buildRequest(endpoint);
    QNetworkReply *reply = mNam->put(req, stringifyJson(payload).toUtf8());
    connect(reply, SIGNAL(finished()), reply, SLOT(deleteLater()));
    
    log("Forwarded key for session " + sessionId + " to device " + requestingDeviceId);
}

void MatrixApi::doSync()
{
    if (!mSyncing || mAccessToken.isEmpty()) return;

    QString endpoint;
    if (mSyncToken.isEmpty()) {
        // Initial sync - only what the room list needs, as it can be huge. Messages
        // are loaded on demand, and lazy_load_members leaves out most members.
        // Later syncs must not use that: they have to report everyone who leaves,
        // so that the room gets a new key.
        QString none = "{\"types\":[]}";
        QString filter = "{\"presence\":" + none +
            ",\"account_data\":{\"types\":[\"m.push_rules\",\"m.ignored_user_list\",\"m.direct\"]}"
            ",\"room\":{\"ephemeral\":" + none +
            ",\"account_data\":{\"types\":[\"m.marked_unread\",\"com.famedly.marked_unread\",\"m.tag\"]}"
            ",\"timeline\":{\"limit\":1}"
            ",\"state\":{\"lazy_load_members\":true,\"types\":[\"m.room.name\","
            "\"m.room.canonical_alias\",\"m.room.encryption\",\"m.room.member\","
            "\"m.room.create\",\"m.space.child\",\"m.room.tombstone\",\"m.room.pinned_events\"]}}}";
        endpoint = "/_matrix/client/v3/sync?timeout=0&set_presence=" + ownPresence() + "&filter=" +
                   QString::fromLatin1(QUrl::toPercentEncoding(filter));
        log("Starting initial sync");
    } else {
        // Incremental sync - the server answers as soon as there is something new,
        // or after the timeout
        // The first one of an account that only receives is answered at once, so a dead
        // connection shows soon. Longer each time, as a lot may have come in.
        const bool first = mOnlyReceives && !mCaughtUp;
        endpoint = "/_matrix/client/v3/sync?timeout=" +
                   QString(first ? "0" : mInBackground ? "60000" : "20000") + "&set_presence=" + ownPresence() +
                   "&since=" + mSyncToken;
        // Who is online or typing isn't shown then, and each change would wake the phone
        if (mOnlyReceives)
            endpoint += "&filter=" + QString::fromLatin1(QUrl::toPercentEncoding(
                "{\"presence\":{\"types\":[]},\"room\":{\"ephemeral\":{\"not_types\":[\"m.typing\"]}}}"));
        mSyncWatchdog->start(first ? qMin(20000 << qMin(mSyncFailures, 3), 100000) : mInBackground ? 100000 : 60000);
    }

    QNetworkRequest req = buildRequest(endpoint);
    QNetworkReply *reply = mNam->get(req);
    mSyncReply = reply;
    connect(reply, SIGNAL(finished()), this, SLOT(onSyncReply()));
}

// The phone doesn't notice every change of network, and then a request can wait forever.
// Aborting it makes onSyncReply() start a new one.
void MatrixApi::onSyncTimeout()
{
    if (!mSyncReply) return;
    log("Sync got no answer, trying again");
    mSyncReply->abort();
    renewConnections();
}

void MatrixApi::onNetworkChanged(bool online)
{
    mOnline = online;
    if (!online) return; // the sync finds out by itself, and asks less often then
    renewConnections();
    mSyncFailures = 0;
    if (!mSyncing) return;
    if (mSyncReply) cutSync();
    else if (mSyncTimer->isActive()) mSyncTimer->start(0);
}

// Longer after each failure, as trying costs battery. A new network and opening the app
// both end the wait.
int MatrixApi::nextSyncDelay()
{
    int longest = !mInBackground ? 30000 : mOnline ? 120000 : 300000;
    int delay = qMin(5000 << qMin(mSyncFailures, 6), longest);
    mSyncFailures++;
    return delay;
}

void MatrixApi::setInBackground(bool inBackground)
{
    bool changed = mInBackground != inBackground;
    mInBackground = inBackground;
    if (!inBackground && !mCurrentRoomId.isEmpty())
        sendReadMarker(mCurrentRoomId); // it is on screen again
    // The other way around it is soon enough with the next sync
    if (changed && !inBackground && showPresence()) restartSync();
    if (changed && !inBackground && mSyncing && !mSyncReply && mSyncFailures > 0) {
        mSyncFailures = 0;
        mSyncTimer->start(0);
    }
    if (changed && !inBackground) onPresenceTick();
    if (changed && inBackground) emit wentToBackground();
}

void MatrixApi::restartSync()
{
    // Not the first one, which can take long. Nothing gets lost: what comes with a sync
    // is only marked as received by the one after it.
    if (!mSyncReply || !mSyncing || mSyncToken.isEmpty()) return;
    cutSync();
}

void MatrixApi::cutSync()
{
    QNetworkReply *reply = mSyncReply;
    mSyncReply = 0; // onSyncReply() ignores it then
    mSyncWatchdog->stop();
    reply->abort();
    mSyncTimer->start(0);
}

// ---------------------------------------------------------------------------
// Who is online. The server takes our own status from each sync, and would show us as
// online if we didn't say anything. Some servers don't pass on anyone's status.
// ---------------------------------------------------------------------------

static const int MAX_PRESENCE_LOOKUPS = 30; // direct chats, the most recent ones

static QString cleanName(const QString &displayName);
static QString cleanMediaUrl(const QString &url);

// For one line, and without characters that change the writing direction
static QString cleanStatus(const QString &text)
{
    QString status = text.left(500);
    status.remove(QRegExp("[\\x202A-\\x202E\\x2066-\\x2069\\x200E\\x200F]"));
    status = status.simplified().left(100);
    // Not half an emoji
    if (!status.isEmpty() && status.at(status.size() - 1).isHighSurrogate()) status.chop(1);
    return status;
}

QString MatrixApi::ownPresence() const
{
    if (!showPresence()) return "offline";
    return mInBackground || mOnlyReceives ? "unavailable" : "online";
}

void MatrixApi::setShowPresence(bool show)
{
    if (show == showPresence()) return;
    mSettings->setValue("showPresence", show);
    mSettings->sync();
    emit showPresenceChanged();
    restartSync();
    if (show && !mAccessToken.isEmpty() && !statusMessage(mUserId).isEmpty()) sendPresenceStatus(false);
}

QString MatrixApi::partnerOf(const QString &roomId) const
{
    if (!isDirectMessage(roomId)) return QString();
    foreach (const QString &userId, mRoomMembers.value(roomId)) {
        if (userId != mUserId) return userId;
    }
    return QString();
}

void MatrixApi::notePresence(const QString &userId, const QVariantMap &content)
{
    QString state = content["presence"].toString();
    Presence presence;
    presence.state = state == "online" ? "online" : state == "offline" || state.isEmpty() ? "offline" : "away";
    presence.lastActive = content.contains("last_active_ago")
        ? QDateTime::currentMSecsSinceEpoch() - content["last_active_ago"].toLongLong()
        : mPresence.value(userId).lastActive;
    presence.status = cleanStatus(content["status_msg"].toString());
    bool newStatus = mPresence.value(userId).status != presence.status;
    mPresence[userId] = presence;
    if (newStatus) {
        mProfileAsked.remove(userId); // it may have changed there too
        emit statusChanged(userId);
    }
}

// Which chats show these people
void MatrixApi::tellPresence(const QSet<QString> &users)
{
    if (users.isEmpty() || mOnlyReceives) return;
    foreach (const QString &roomId, mRoomMembers.keys()) {
        if (users.contains(partnerOf(roomId))) emit presenceChanged(roomId);
    }
}

QString MatrixApi::presenceState(const QString &roomId) const
{
    if (mSyncFailing) return QString("");
    QString userId = partnerOf(roomId);
    if (userId.isEmpty() || !mPresence.contains(userId)) return QString("");
    QString state = mPresence.value(userId).state;
    return state == "offline" ? QString("") : state;
}

QString MatrixApi::presenceText(const QString &roomId)
{
    QString userId = partnerOf(roomId);
    if (userId.isEmpty() || mSyncFailing) return QString("");
    if (!mPresence.contains(userId)) queuePresence(userId);
    QString seen = lastSeenText(userId), status = statusMessage(userId);
    if (seen.isEmpty() || status.isEmpty()) return seen + status;
    return seen + QString::fromUtf8(" \xC2\xB7 ") + status;
}

QString MatrixApi::lastSeenText(const QString &userId) const
{
    const Presence presence = mPresence.value(userId);
    if (presence.state == "online") return tr("Online");
    // Servers that don't pass it on say "offline", but not since when
    QString away = presence.state == "away" ? tr("Away") : QString();
    if (presence.lastActive <= 0) return away;
    qint64 minutes = qMax((qint64)0, QDateTime::currentMSecsSinceEpoch() - presence.lastActive) / 60000;
    if (minutes >= 60 * 24 * 60) return away; // two months
    QString ago = minutes < 1 ? tr("just now")
                : minutes < 60 ? tr("%1 min ago").arg(minutes)
                : minutes < 24 * 60 ? tr("%1 h ago").arg(minutes / 60)
                : minutes < 48 * 60 ? tr("yesterday")
                : tr("%1 days ago").arg(minutes / (24 * 60));
    return away.isEmpty() ? tr("Last seen %1").arg(ago)
                          : tr("%1, last seen %2").arg(away).arg(ago);
}

// The times go on, also if nothing else happens
void MatrixApi::onPresenceTick()
{
    if (!mInBackground && !mAccessToken.isEmpty()) emit presenceChanged(QString(""));
}

// Syncs only bring changes, so what was before has to be asked for, one after the other
void MatrixApi::queuePresence(const QString &userId)
{
    if (mOnlyReceives || userId.isEmpty() || mPresenceAsked.contains(userId) || mPresenceFailures >= 3) return;
    mPresenceAsked.insert(userId);
    mPresenceQueue << userId;
    if (!mPresenceBusy) lookUpNextPresence();
}

// ---------------------------------------------------------------------------
// Status messages. The proposal for them, MSC4426, puts an emoji and a text into the
// profile, as Sable does. Other apps only know the text that comes with the online status,
// so we set both. The server doesn't tell when a profile changes, so it is looked up again
// now and then, or when the online status has another text.
// ---------------------------------------------------------------------------

static const char *STATUS_FIELD = "org.matrix.msc4426.status";
static const int PROFILE_AGE = 10 * 60 * 1000; // before it is looked up again

// The proposal has limits in bytes
static QString cutBytes(QString text, int bytes)
{
    while (text.toUtf8().size() > bytes) text.chop(1);
    if (!text.isEmpty() && text.at(text.size() - 1).isHighSurrogate()) text.chop(1);
    return text;
}

static QString joinStatus(const QString &emoji, const QString &text)
{
    return emoji.isEmpty() ? text : text.isEmpty() ? emoji : emoji + " " + text;
}

// Returns false if there is none in a profile
static bool readStatus(const QVariantMap &profile, QString &emoji, QString &text)
{
    emoji = text = QString("");
    foreach (const QString &field, QStringList() << STATUS_FIELD << "m.status") {
        const QVariantMap status = profile.value(field).toMap();
        if (status.value("text").type() != QVariant::String) continue;
        text = cleanStatus(status.value("text").toString());
        if (status.value("emoji").type() == QVariant::String)
            emoji = cutBytes(cleanStatus(status.value("emoji").toString()), 32);
        return !text.isEmpty() || !emoji.isEmpty();
    }
    text = cleanStatus(profile.value("chat.commet.profile_status").toString());
    return !text.isEmpty();
}

// Pronouns are an array of {language, summary} (io.fsky.nyx.pronouns, what Sable
// and others write); show the summaries. A plain string is accepted too.
static QString joinPronouns(const QVariant &value)
{
    if (value.type() == QVariant::String) return cleanStatus(value.toString());
    QStringList parts;
    foreach (const QVariant &entry, value.toList()) {
        const QString summary = cleanStatus(entry.toMap().value("summary").toString());
        if (!summary.isEmpty() && !parts.contains(summary)) parts << cutBytes(summary, 64);
    }
    return parts.join(", ");
}

QString MatrixApi::statusMessage(const QString &userId)
{
    if (userId.isEmpty()) return QString("");
    if (userId == mUserId)
        return joinStatus(mDb.loadSyncState("own_status_emoji"), mDb.loadSyncState("own_status")) + "";
    queueProfile(userId);
    QString status = mDb.loadSyncState("status:" + userId);
    if (!status.isEmpty()) return status;
    if (mPresence.contains(userId)) {
        status = mPresence.value(userId).status;
    } else {
        // The server only tells it of people we share a room with
        foreach (const QString &roomId, mRoomMembers.keys()) {
            if (!mRoomMembers.value(roomId).contains(userId)) continue;
            queuePresence(userId);
            break;
        }
    }
    return status.isNull() ? QString("") : status;
}

QString MatrixApi::pronouns(const QString &userId)
{
    if (userId.isEmpty()) return QString("");
    queueProfile(userId);
    return mDb.loadSyncState("pronouns:" + userId);
}

QString MatrixApi::timeZoneName(const QString &userId)
{
    if (userId.isEmpty()) return QString("");
    queueProfile(userId);
    return mDb.loadSyncState("tz:" + userId);
}

QString MatrixApi::localTime(const QString &userId, double utcMs)
{
    const QString zone = mDb.loadSyncState("tz:" + userId);
    if (zone.isEmpty()) return QString();
    const int offset = TimeZones::offsetMinutes(zone, (qint64)utcMs);
    if (offset < 0) return QString(); // not in the table: the name is shown without a time
    const QDateTime local = QDateTime::fromMSecsSinceEpoch((qint64)utcMs).toUTC().addSecs(offset * 60);
    return local.time().toString(Qt::SystemLocaleShortDate); // the phone's own format
}

QVariantMap MatrixApi::ownStatus()
{
    QVariantMap status;
    status["emoji"] = mDb.loadSyncState("own_status_emoji") + "";
    status["text"]  = mDb.loadSyncState("own_status") + "";
    return status;
}

void MatrixApi::setOwnStatus(const QString &emoji, const QString &text)
{
    QString newText = cutBytes(cleanStatus(text), 256) + "", newEmoji = cutBytes(emoji.simplified(), 32) + "";
    const QVariantMap before = ownStatus();
    if (mAccessToken.isEmpty() || (newText == before.value("text").toString() &&
                                   newEmoji == before.value("emoji").toString())) return;
    mDb.saveSyncState("own_status", newText);
    mDb.saveSyncState("own_status_emoji", newEmoji);
    mDb.saveSyncState("own_status_unsent", "1");
    emit statusChanged(mUserId);
    sendOwnStatus(true);
}

// tell: the user is waiting for it
void MatrixApi::sendOwnStatus(bool tell, bool unstable)
{
    mStatusSetAt = QDateTime::currentMSecsSinceEpoch();
    QNetworkRequest request = buildRequest(QString(unstable ? "/_matrix/client/unstable/uk.tcpip.msc4133" : "/_matrix/client/v3") +
        "/profile/" + QString::fromLatin1(QUrl::toPercentEncoding(mUserId)) + "/" + STATUS_FIELD);
    const QVariantMap status = ownStatus();
    QNetworkReply *reply;
    if (statusMessage(mUserId).isEmpty()) {
        reply = mNam->deleteResource(request);
    } else {
        QVariantMap body;
        body[STATUS_FIELD] = status;
        reply = mNam->put(request, stringifyJson(body).toUtf8());
    }
    reply->setProperty("tell", tell);
    reply->setProperty("unstable", unstable);
    connect(reply, SIGNAL(finished()), this, SLOT(onProfileStatusSent()));
}

void MatrixApi::onProfileStatusSent()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (mAccessToken.isEmpty()) return;
    bool tell = reply->property("tell").toBool();
    int status = httpStatus(reply);
    if (reply->error() == QNetworkReply::NoError) {
        mDb.saveSyncState("own_status_unsent", "");
        mDb.saveSyncState("own_status_profile", statusMessage(mUserId).isEmpty() ? "" : "1");
        tell = false; // it doesn't matter if the other one fails
    } else if ((status == 404 || status == 405) && !reply->property("unstable").toBool()) {
        sendOwnStatus(tell, true);
        return;
    } else {
        log("Could not set the status in the profile: " + reply->errorString());
    }
    sendPresenceStatus(tell);
}

void MatrixApi::sendPresenceStatus(bool tell)
{
    QVariantMap body;
    body["presence"]   = ownPresence();
    body["status_msg"] = statusMessage(mUserId);
    QNetworkReply *reply = mNam->put(buildRequest("/_matrix/client/v3/presence/" +
        QString::fromLatin1(QUrl::toPercentEncoding(mUserId)) + "/status"), stringifyJson(body).toUtf8());
    reply->setProperty("tell", tell);
    connect(reply, SIGNAL(finished()), this, SLOT(onStatusSent()));
}

void MatrixApi::onStatusSent()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (mAccessToken.isEmpty()) return;
    // Without a connection it is tried again. A server that refuses it will do so again.
    if (httpStatus(reply) != 0) mDb.saveSyncState("own_status_unsent", "");
    if (reply->error() == QNetworkReply::NoError) return;
    log("Could not set the status: " + reply->errorString());
    if (reply->property("tell").toBool())
        emit actionFailed(httpStatus(reply) == 0
            ? tr("No connection. Your status is sent the next time the app starts.")
            : tr("Your server didn't accept the status. Some have this turned off."));
}

void MatrixApi::fetchOwnStatus(bool starting)
{
    mStatusAskedAt = QDateTime::currentMSecsSinceEpoch();
    QNetworkReply *reply = mNam->get(buildRequest("/_matrix/client/v3/profile/" +
        QString::fromLatin1(QUrl::toPercentEncoding(mUserId))));
    reply->setProperty("starting", starting);
    reply->setProperty("setAt", mStatusSetAt);
    connect(reply, SIGNAL(finished()), this, SLOT(onOwnStatusReply()));
}

void MatrixApi::onOwnStatusReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (mAccessToken.isEmpty() || reply->error() != QNetworkReply::NoError) return;
    const QVariantMap profile = parseJson(reply->readAll());
    if (!mLookBusy) // or it may be the one from before a change
        noteOwnProfile(cleanName(profile.value("displayname").toString()),
                       cleanMediaUrl(profile.value("avatar_url").toString()));
    if (reply->property("setAt").toLongLong() != mStatusSetAt) return; // changed meanwhile
    if (mDb.loadSyncState("own_status_unsent") == "1") {
        sendOwnStatus(false);
        return;
    }
    QString emoji, text;
    bool found = readStatus(profile, emoji, text);
    // If it was in the profile and isn't any more, it was removed in another app
    if (found || mDb.loadSyncState("own_status_profile") == "1") {
        const QVariantMap before = ownStatus();
        mDb.saveSyncState("own_status_profile", found ? "1" : "");
        if (before.value("emoji").toString() != emoji || before.value("text").toString() != text) {
            mDb.saveSyncState("own_status_emoji", emoji);
            mDb.saveSyncState("own_status", text);
            emit statusChanged(mUserId);
        }
    }
    if (!reply->property("starting").toBool() || statusMessage(mUserId).isEmpty()) return;
    if (!found) sendOwnStatus(false); // from build 137, which only set the other one
    else if (showPresence()) sendPresenceStatus(false); // servers may forget it while we are offline
}

// The profile that someone has everywhere, with their status. The name and picture are kept
// like those in a room, but without a room ID.
void MatrixApi::queueProfile(const QString &userId)
{
    if (mOnlyReceives || mAccessToken.isEmpty() || userId.isEmpty() || mProfileQueue.contains(userId)) return;
    qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (mProfileAsked.contains(userId) && now - mProfileAsked.value(userId) < PROFILE_AGE) return;
    mProfileAsked[userId] = now;
    mProfileQueue << userId;
    if (!mProfileBusy) lookUpNextProfile();
}

void MatrixApi::lookUpNextProfile()
{
    mProfileBusy = false;
    if (mProfileQueue.isEmpty() || mAccessToken.isEmpty()) return;
    mProfileBusy = true;
    QString userId = mProfileQueue.takeFirst();
    QNetworkReply *reply = mNam->get(buildRequest("/_matrix/client/v3/profile/" +
        QString::fromLatin1(QUrl::toPercentEncoding(userId))));
    reply->setProperty("userId", userId);
    connect(reply, SIGNAL(finished()), this, SLOT(onOtherProfileReply()));
}

void MatrixApi::onOtherProfileReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (!mProfileBusy) return; // logged out meanwhile
    QString userId = reply->property("userId").toString();
    if (reply->error() == QNetworkReply::NoError) {
        const QVariantMap profile = parseJson(reply->readAll());
        if (saveMember("", userId, profile.value("displayname"), profile.value("avatar_url")))
            emit memberNameChanged("", userId);
        QString emoji, text;
        readStatus(profile, emoji, text);
        QString status = joinStatus(emoji, text) + "";
        bool changed = false;
        if (mDb.loadSyncState("status:" + userId) != status) {
            mDb.saveSyncState("status:" + userId, status);
            changed = true;
            tellPresence(QSet<QString>() << userId); // it is shown next to that
        }
        // Pronouns and time zone, the extended profile fields Sable and others use.
        // The zone went stable as m.tz in Matrix 1.16; us.cloke.msc4175.tz is what
        // clients used before that, so read both, the stable name first.
        QString tz = cleanStatus(profile.value("m.tz").toString());
        if (tz.isEmpty()) tz = cleanStatus(profile.value("us.cloke.msc4175.tz").toString());
        if (mDb.loadSyncState("tz:" + userId) != tz) {
            mDb.saveSyncState("tz:" + userId, cutBytes(tz, 64));
            changed = true;
        }
        const QString them = joinPronouns(profile.value("io.fsky.nyx.pronouns"));
        if (mDb.loadSyncState("pronouns:" + userId) != them) {
            mDb.saveSyncState("pronouns:" + userId, them);
            changed = true;
        }
        // The server may give extended fields only per key, not in the whole
        // profile: ask for the missing ones directly. The log shows what it has.
        log("Profile fields of " + userId + ": " + QStringList(profile.keys()).join(", "));
        if (!profile.contains("m.tz") && !profile.contains("us.cloke.msc4175.tz") &&
            mDb.loadSyncState("tz:" + userId).isEmpty())
            queueProfileField(userId, "m.tz");
        if (!profile.contains("io.fsky.nyx.pronouns") && mDb.loadSyncState("pronouns:" + userId).isEmpty())
            queueProfileField(userId, "io.fsky.nyx.pronouns");
        if (changed) emit statusChanged(userId); // the profile page reads all of these
    } else if (httpStatus(reply) == 0) {
        mProfileAsked.remove(userId); // no connection
    }
    lookUpNextProfile();
}

// One extended profile field of someone, asked per key: the whole profile may
// not carry it. Like our own status, the v3 path may be refused, and the
// unstable one (msc4133, extended profiles) may be the one the server has.
void MatrixApi::queueProfileField(const QString &userId, const QString &field, bool unstable)
{
    if (mOnlyReceives || mAccessToken.isEmpty() || userId.isEmpty()) return;
    QString base = unstable ? "/_matrix/client/unstable/uk.tcpip.msc4133"
                            : "/_matrix/client/v3";
    QNetworkReply *reply = mNam->get(buildRequest(base + "/profile/" +
        QString::fromLatin1(QUrl::toPercentEncoding(userId)) + "/" +
        QString::fromLatin1(QUrl::toPercentEncoding(field))));
    reply->setProperty("userId", userId);
    reply->setProperty("field", field);
    reply->setProperty("unstable", unstable);
    connect(reply, SIGNAL(finished()), this, SLOT(onProfileFieldReply()));
}

void MatrixApi::onProfileFieldReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (mAccessToken.isEmpty()) return;
    const QString userId = reply->property("userId").toString();
    const QString field = reply->property("field").toString();
    const int status = httpStatus(reply);
    if (reply->error() == QNetworkReply::NoError) {
        const QVariant value = parseJsonValue(reply->readAll());
        QString seen;
        if (field == "m.tz" || field == "us.cloke.msc4175.tz") {
            seen = cutBytes(cleanStatus(value.toString()), 64);
            if (mDb.loadSyncState("tz:" + userId) != seen) {
                mDb.saveSyncState("tz:" + userId, seen);
                emit statusChanged(userId);
            }
        } else if (field == "io.fsky.nyx.pronouns") {
            seen = joinPronouns(value);
            if (mDb.loadSyncState("pronouns:" + userId) != seen) {
                mDb.saveSyncState("pronouns:" + userId, seen);
                emit statusChanged(userId);
            }
        }
        log("Profile field " + field + " of " + userId + ": " +
            (seen.isEmpty() ? "empty" : "set"));
    } else if (status == 404 || status == 405) {
        // Not set under this name, or the server does not know the field. Try the
        // other name for the zone and the unstable path before giving up. m.tz has
        // been the stable name since Matrix 1.16; us.cloke.msc4175.tz came before.
        const bool unstable = reply->property("unstable").toBool();
        QString next;
        bool nextUnstable = true;
        if (field == "m.tz" && !unstable) {
            next = "us.cloke.msc4175.tz";
            nextUnstable = false;
        } else if (field == "us.cloke.msc4175.tz" && !unstable) {
            next = "m.tz";
        } else if (field == "m.tz") {
            next = "us.cloke.msc4175.tz";
        } else if (!unstable) {
            next = field; // pronouns: the same field on the unstable path
        }
        if (!next.isEmpty()) {
            log("Profile field " + field + " of " + userId + ": HTTP " + QString::number(status) +
                ", trying " + next + (nextUnstable ? " on the unstable path" : ""));
            queueProfileField(userId, next, nextUnstable);
            return;
        }
        log("Profile field " + field + " of " + userId + ": HTTP " + QString::number(status));
    } else {
        log("Profile field " + field + " of " + userId + ": HTTP " + QString::number(status));
    }
}

void MatrixApi::setUsualLooks(bool usual)
{
    if (usual == usualLooks()) return;
    mSettings->setValue("usualLooks", usual);
    mSettings->sync();
    emit usualLooksChanged();
}

QVariantMap MatrixApi::contactLook(const QString &roomId, const QString &userId)
{
    // Until the usual one is here, the one in the chat is better than nothing
    bool usual = usualLooks() && !mDb.loadMemberName("", userId).isNull();
    QVariantMap look;
    look["name"]    = memberName(usual ? QString("") : roomId, userId);
    look["faceUrl"] = memberAvatar(usual ? QString("") : roomId, userId);
    return look;
}

QVariantList MatrixApi::contacts()
{
    QMap<QString, QVariant> found; // by name
    QSet<QString> seen;
    foreach (const QVariant &v, mDb.loadRooms()) { // the newest chat first
        QString roomId = v.toMap()["roomId"].toString();
        QString userId = partnerOf(roomId);
        if (userId.isEmpty() || seen.contains(userId) || isBlocked(userId)) continue;
        seen << userId;
        QVariantMap contact = contactLook(roomId, userId);
        contact["roomId"]   = roomId;
        contact["userId"]   = userId;
        contact["presence"] = presenceState(roomId);
        contact["status"]   = statusMessage(userId);
        found[contact["name"].toString().toLower() + " " + userId] = contact;
    }
    return found.values();
}

void MatrixApi::lookUpNextPresence()
{
    mPresenceBusy = false;
    if (mPresenceQueue.isEmpty() || mAccessToken.isEmpty()) return;
    mPresenceBusy = true;
    QString userId = mPresenceQueue.takeFirst();
    QNetworkReply *reply = mNam->get(buildRequest("/_matrix/client/v3/presence/" +
        QString::fromLatin1(QUrl::toPercentEncoding(userId)) + "/status"));
    reply->setProperty("userId", userId);
    connect(reply, SIGNAL(finished()), this, SLOT(onPresenceReply()));
}

void MatrixApi::onPresenceReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (!mPresenceBusy) return; // logged out meanwhile
    QString userId = reply->property("userId").toString();
    if (reply->error() == QNetworkReply::NoError) {
        mPresenceFailures = 0;
        // A sync may have been faster
        if (!mPresence.contains(userId)) {
            notePresence(userId, parseJson(reply->readAll()));
            tellPresence(QSet<QString>() << userId);
        }
    } else if (httpStatus(reply) == 0) {
        mPresenceAsked.remove(userId); // no connection, so ask again when the chat is opened
    } else if (++mPresenceFailures >= 3) {
        log("The server doesn't tell who is online: " + reply->errorString());
        mPresenceQueue.clear();
    }
    lookUpNextPresence();
}

// ---------------------------------------------------------------------------
// Notifications
// ---------------------------------------------------------------------------

void MatrixApi::onPushRulesReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (mAccessToken.isEmpty()) return;
    if (reply->error() == QNetworkReply::NoError)
        applyPushRules(parseJson(reply->readAll())["global"].toMap());
    else
        log("Could not load push rules: " + reply->errorString());
}

// Respect what is muted in other clients. A muted room is an "override" rule for
// that room without "notify"; "mentions only" is a "room" rule without it.
void MatrixApi::applyPushRules(const QVariantMap &global)
{
    mAllMuted = false;
    mMutedRooms.clear();
    mMentionRooms.clear();

    foreach (const QVariant &v, global["override"].toList()) {
        QVariantMap rule = v.toMap();
        if (!rule["enabled"].toBool() ||
            rule["actions"].toList().contains(QString("notify"))) continue;
        if (rule["rule_id"].toString() == ".m.rule.master") {
            mAllMuted = true;
            continue;
        }
        QVariantList conditions = rule["conditions"].toList();
        QVariantMap condition = conditions.value(0).toMap();
        if (conditions.size() == 1 && condition["kind"].toString() == "event_match" &&
            condition["key"].toString() == "room_id")
            mMutedRooms.insert(condition["pattern"].toString());
    }
    foreach (const QVariant &v, global["room"].toList()) {
        QVariantMap rule = v.toMap();
        if (rule["enabled"].toBool() && !rule["actions"].toList().contains(QString("notify")))
            mMentionRooms.insert(rule["rule_id"].toString());
    }
    log("Push rules: " + QString::number(mMutedRooms.size()) + " rooms muted, " +
        QString::number(mMentionRooms.size()) + " mentions only");
    saveMutes();
    emit notificationsChanged(QString()); // any of them
}

// Kept for the next start, as messages may come in before the server has sent the rules
void MatrixApi::saveMutes()
{
    QStringList lines;
    if (mAllMuted) lines << "all";
    foreach (const QString &roomId, mMutedRooms) lines << "none " + roomId;
    foreach (const QString &roomId, mMentionRooms) lines << "mentions " + roomId;
    mDb.saveSyncState("mutes", lines.join("\n"));
}

void MatrixApi::loadMutes()
{
    foreach (const QString &line, mDb.loadSyncState("mutes").split('\n', QString::SkipEmptyParts)) {
        const QString roomId = line.section(' ', 1);
        if (line == "all") mAllMuted = true;
        else if (line.startsWith("none ")) mMutedRooms.insert(roomId);
        else if (line.startsWith("mentions ")) mMentionRooms.insert(roomId);
    }
}

QVariantMap MatrixApi::unreadChats()
{
    int direct = 0, rooms = 0;
    QVariantMap counts = mDb.loadUnreadCounts();
    foreach (const QString &roomId, counts.keys()) {
        if (!isSpace(roomId))
            (isDirectMessage(roomId) ? direct : rooms)++;
    }
    QVariantMap result;
    result["direct"] = direct;
    result["rooms"]  = rooms;
    return result;
}

int MatrixApi::unreadCount(const QString &roomId)
{
    return mDb.loadSyncState("unread:" + roomId).toInt();
}

void MatrixApi::markRoomRead(const QString &roomId)
{
    if (unreadCount(roomId) > 0)
        mDb.saveSyncState("unread:" + roomId, "0");
    if (markedUnread(roomId)) {
        mDb.saveSyncState("marked:" + roomId, "");
        sendMark(roomId, false);
    }
    emit roomRead(roomId);
}

bool MatrixApi::markedUnread(const QString &roomId)
{
    return mDb.loadSyncState("marked:" + roomId) == "1";
}

void MatrixApi::setUnread(const QString &roomId, bool unread)
{
    QMetaObject::invokeMethod(this, "applyUnread", Qt::QueuedConnection,
                              Q_ARG(QString, roomId), Q_ARG(bool, unread));
}

void MatrixApi::applyUnread(const QString &roomId, bool unread)
{
    if (mAccessToken.isEmpty()) return;
    if (!unread) {
        sendReadMarker(roomId);
    } else if (!markedUnread(roomId)) {
        mDb.saveSyncState("marked:" + roomId, "1");
        sendMark(roomId, true);
        emit roomPreviewChanged(roomId);
    }
}

void MatrixApi::sendMark(const QString &roomId, bool unread)
{
    if (mAccessToken.isEmpty()) return;
    QVariantMap body;
    body["unread"] = unread;
    QNetworkReply *reply = mNam->put(buildRequest("/_matrix/client/v3/user/" +
        QString::fromLatin1(QUrl::toPercentEncoding(mUserId)) + "/rooms/" + encodeRoomId(roomId) +
        "/account_data/m.marked_unread"), stringifyJson(body).toUtf8());
    connect(reply, SIGNAL(finished()), this, SLOT(onMarkReply()));
}

void MatrixApi::onMarkReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (reply->error() != QNetworkReply::NoError) // it still counts on this phone
        log("Could not tell the server about an unread mark: " + reply->errorString());
}

void MatrixApi::readRoomData(const QString &roomId, const QVariantList &events)
{
    int marked = -1;
    foreach (const QVariant &v, events) {
        const QVariantMap ev = v.toMap();
        QString type = ev["type"].toString();
        // The second is from before it was part of the specification
        if (type == "m.marked_unread" || (type == "com.famedly.marked_unread" && marked < 0))
            marked = ev["content"].toMap()["unread"].toBool() ? 1 : 0;
        if (type != "m.tag") continue;
        const QVariantMap tags = ev["content"].toMap()["tags"].toMap();
        QString tag = tags.contains("m.favourite") ? "favourite" : tags.contains("m.lowpriority") ? "low" : "";
        if (tag == roomTag(roomId)) continue;
        mDb.saveSyncState("tag:" + roomId, tag);
        if (!mInitialSync)
            emit roomPreviewChanged(roomId);
    }
    if (marked < 0 || (marked == 1) == markedUnread(roomId)) return;
    mDb.saveSyncState("marked:" + roomId, marked == 1 ? "1" : "");
    if (!mInitialSync)
        emit roomPreviewChanged(roomId);
}

static QString serverError(QNetworkReply *reply, const QVariantMap &obj);

// ---------------------------------------------------------------------------
// Favourites and low priority
// ---------------------------------------------------------------------------

QString MatrixApi::roomTag(const QString &roomId)
{
    QString tag = mDb.loadSyncState("tag:" + roomId);
    return tag.isEmpty() ? QString("") : tag;
}

void MatrixApi::setRoomTag(const QString &roomId, const QString &tag)
{
    QMetaObject::invokeMethod(this, "applyTag", Qt::QueuedConnection,
                              Q_ARG(QString, roomId), Q_ARG(QString, tag));
}

void MatrixApi::applyTag(const QString &roomId, const QString &tag)
{
    QString before = roomTag(roomId);
    if (mAccessToken.isEmpty() || tag == before) return;
    mDb.saveSyncState("tag:" + roomId, tag);
    emit roomPreviewChanged(roomId);

    QString path = "/_matrix/client/v3/user/" + QString::fromLatin1(QUrl::toPercentEncoding(mUserId)) +
                   "/rooms/" + encodeRoomId(roomId) + "/tags/";
    QList<QNetworkReply*> replies;
    if (!before.isEmpty())
        replies << mNam->deleteResource(buildRequest(path + (before == "low" ? "m.lowpriority" : "m.favourite")));
    if (!tag.isEmpty()) {
        QVariantMap body;
        body["order"] = 0.5; // in the middle of those that have one
        replies << mNam->put(buildRequest(path + (tag == "low" ? "m.lowpriority" : "m.favourite")),
                             stringifyJson(body).toUtf8());
    }
    foreach (QNetworkReply *reply, replies) {
        reply->setProperty("roomId", roomId);
        reply->setProperty("before", before);
        connect(reply, SIGNAL(finished()), this, SLOT(onTagReply()));
    }
}

void MatrixApi::onTagReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (mAccessToken.isEmpty() || reply->error() == QNetworkReply::NoError) return;
    if (httpStatus(reply) == 404 && reply->operation() == QNetworkAccessManager::DeleteOperation) return;
    QString roomId = reply->property("roomId").toString();
    mDb.saveSyncState("tag:" + roomId, reply->property("before").toString());
    emit roomPreviewChanged(roomId);
    emit actionFailed(tr("Could not move the chat: %1").arg(roomError(reply, reply->readAll())));
}

// ---------------------------------------------------------------------------
// Blocking and reporting. The server leaves out new messages and invites of people who are
// blocked. What we have from before stays stored, but isn't shown.
// ---------------------------------------------------------------------------

QNetworkRequest MatrixApi::blockedRequest()
{
    return buildRequest("/_matrix/client/v3/user/" + QString::fromLatin1(QUrl::toPercentEncoding(mUserId)) +
                        "/account_data/m.ignored_user_list");
}

// Once, for accounts from before this was supported. Later syncs bring each change.
void MatrixApi::onBlockedLoaded()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (mAccessToken.isEmpty()) return;
    if (reply->error() == QNetworkReply::NoError)
        saveBlocked(parseJson(reply->readAll()));
    else if (httpStatus(reply) != 404) // 404: nobody was ever blocked
        return;
    mDb.saveSyncState("blocked_loaded", "1");
}

void MatrixApi::saveBlocked(const QVariantMap &content)
{
    QSet<QString> blocked;
    foreach (const QString &userId, content["ignored_users"].toMap().keys()) {
        if (userId.startsWith("@") && userId != mUserId) blocked << userId;
    }
    if (blocked == mBlocked) return;
    QSet<QString> back = mBlocked - blocked;
    mBlocked = blocked;
    mDb.saveBlocked(blocked.toList());
    if (mInitialSync) return;

    // What they wrote in the meantime was left out, so load it again
    foreach (const QString &roomId, mRoomMembers.keys()) {
        foreach (const QString &userId, back) {
            if (mRoomMembers.value(roomId).contains(userId))
                mDb.saveSyncState("history:" + roomId, "");
        }
    }
    emit blockedChanged();
    if (!mCurrentRoomId.isEmpty()) emit historyReset(mCurrentRoomId);
    emit roomListChanged(); // for the last messages
}

QVariantList MatrixApi::withoutBlocked(const QVariantList &messages) const
{
    if (mBlocked.isEmpty()) return messages;
    QVariantList result;
    foreach (const QVariant &v, messages) {
        if (!mBlocked.contains(v.toMap()["sender"].toString())) result << v;
    }
    return result;
}

void MatrixApi::setBlocked(const QString &userId, bool blocked)
{
    if (mAccessToken.isEmpty() || !userId.startsWith("@") || userId == mUserId) return;
    // The list is replaced as a whole, so start from what the server has
    QNetworkReply *reply = mNam->get(blockedRequest());
    reply->setProperty("userId",  userId);
    reply->setProperty("blocked", blocked);
    connect(reply, SIGNAL(finished()), this, SLOT(onBlockedReply()));
}

void MatrixApi::onBlockedReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (mAccessToken.isEmpty()) return;
    QVariantMap content = parseJson(reply->readAll());
    if (httpStatus(reply) == 404) {
        content.clear();
    } else if (reply->error() != QNetworkReply::NoError) {
        emit actionFailed(tr("Could not load who is blocked: %1").arg(serverError(reply, content)));
        return;
    }
    QString userId = reply->property("userId").toString();
    bool blocked   = reply->property("blocked").toBool();
    QVariantMap users = content["ignored_users"].toMap();
    if (blocked) users[userId] = QVariantMap();
    else users.remove(userId);
    content["ignored_users"] = users;

    QNetworkReply *put = mNam->put(blockedRequest(), stringifyJson(content).toUtf8());
    put->setProperty("content", content);
    put->setProperty("userId",  userId);
    put->setProperty("blocked", blocked);
    connect(put, SIGNAL(finished()), this, SLOT(onBlockedSaved()));
}

void MatrixApi::onBlockedSaved()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (mAccessToken.isEmpty()) return;
    bool blocked = reply->property("blocked").toBool();
    if (reply->error() != QNetworkReply::NoError) {
        emit actionFailed((blocked ? tr("Could not block them: %1") : tr("Could not unblock them: %1"))
                          .arg(serverError(reply, parseJson(reply->readAll()))));
        return;
    }
    saveBlocked(reply->property("content").toMap());
    emit noticed((blocked ? tr("Blocked %1.") : tr("Unblocked %1.")).arg(reply->property("userId").toString()));
}

void MatrixApi::report(const QString &roomId, const QString &eventId, const QString &reason)
{
    if (mAccessToken.isEmpty() || roomId.isEmpty()) return;
    QVariantMap body;
    body["reason"] = reason.trimmed().left(500);
    QNetworkReply *reply = mNam->post(buildRequest("/_matrix/client/v3/rooms/" + encodeRoomId(roomId) + "/report" +
        (eventId.isEmpty() ? QString() : "/" + QString::fromLatin1(QUrl::toPercentEncoding(eventId)))),
        stringifyJson(body).toUtf8());
    reply->setProperty("room", eventId.isEmpty());
    connect(reply, SIGNAL(finished()), this, SLOT(onReportReply()));
}

void MatrixApi::onReportReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (mAccessToken.isEmpty()) return;
    QVariantMap obj = parseJson(reply->readAll());
    if (reply->error() == QNetworkReply::NoError)
        emit noticed(tr("Sent to the admins of your server."));
    else if (reply->property("room").toBool() &&
             (obj["errcode"].toString() == "M_UNRECOGNIZED" || httpStatus(reply) == 405))
        emit actionFailed(tr("Your server doesn't take reports about whole rooms. You can report single messages."));
    else
        emit actionFailed(tr("Could not send the report: %1").arg(serverError(reply, obj)));
}

void MatrixApi::setShowReadReceipts(bool show)
{
    if (show == showReadReceipts()) return;
    mSettings->setValue("showReadReceipts", show);
    mSettings->sync();
    emit showReadReceiptsChanged();
}

// ---------------------------------------------------------------------------
// Edits and deletions
// ---------------------------------------------------------------------------

QVariantMap MatrixApi::message(const QString &roomId, const QString &eventId)
{
    return mDb.loadMessage(roomId, eventId);
}

// Returns true if the message changed
bool MatrixApi::refreshEdits(const QString &roomId, const QString &eventId)
{
    if (!mDb.applyEdits(roomId, eventId, mUserId, mEncryptedRooms.contains(roomId))) return false;
    emit messageChanged(roomId, eventId);
    emit roomPreviewChanged(roomId);
    return true;
}

// The server only passes these on if the sender was allowed to delete it
void MatrixApi::applyRedaction(const QString &roomId, const QString &eventId)
{
    if (eventId.isEmpty()) return;
    QString targetId = mDb.removeReaction(roomId, eventId);
    if (!targetId.isEmpty()) {
        emit reactionsChanged(roomId, targetId);
        return;
    }
    targetId = mDb.removeEdit(roomId, eventId);
    if (!targetId.isEmpty()) {
        refreshEdits(roomId, targetId);
        return;
    }
    QString url;
    QString thumbnail = mDb.loadMessage(roomId, eventId)["thumbnail"].toString();
    if (!mDb.markDeleted(roomId, eventId, url)) return;
    if (thumbnail.startsWith("mxc://"))
        removeMedia(thumbnail);
    if (url.startsWith("mxc://") && mDb.loadMessageByUrl(url).isEmpty())
        removeMedia(url);
    emit messageChanged(roomId, eventId);
    emit roomPreviewChanged(roomId);
}

// The same messages as they are now
QVariantList MatrixApi::currentMessages(const QString &roomId, const QVariantList &messages)
{
    QVariantList result;
    foreach (const QVariant &v, messages) {
        QVariantMap now = mDb.loadMessage(roomId, v.toMap()["eventId"].toString());
        result << (now.isEmpty() ? v : QVariant(now));
    }
    return result;
}

void MatrixApi::editMessage(const QString &roomId, const QString &eventId,
                            const QString &body, const QString &txnId)
{
    if (mAccessToken.isEmpty() || eventId.isEmpty() || body.trimmed().isEmpty()) return;
    QVariantMap newContent, relation;
    newContent["msgtype"] = QString("m.text");
    newContent["body"]    = body;
    addMentions(newContent, txnId);
    relation["rel_type"]  = QString("m.replace");
    relation["event_id"]  = eventId;

    OutgoingEvent ev;
    ev.roomId     = roomId;
    ev.txnId      = txnId;
    ev.editTarget = eventId;
    ev.content["msgtype"]       = QString("m.text");
    ev.content["body"]          = "* " + body; // for apps that don't know edits
    ev.content["m.new_content"] = newContent;
    ev.content["m.mentions"]    = newContent["m.mentions"];
    ev.content["m.relates_to"]  = relation;
    queueEvent(ev);
}

void MatrixApi::deleteMessage(const QString &roomId, const QString &eventId)
{
    if (mAccessToken.isEmpty() || eventId.isEmpty()) return;
    QNetworkReply *reply = mNam->put(buildRequest("/_matrix/client/v3/rooms/" + encodeRoomId(roomId) +
        "/redact/" + QString::fromLatin1(QUrl::toPercentEncoding(eventId)) + "/del" +
        QString::number(QDateTime::currentMSecsSinceEpoch()) + "." +
        QString::number(++mToDeviceCounter)), QByteArray("{}"));
    reply->setProperty("roomId",  roomId);
    reply->setProperty("eventId", eventId);
    connect(reply, SIGNAL(finished()), this, SLOT(onDeleteReply()));
}

void MatrixApi::onDeleteReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (mAccessToken.isEmpty()) return;
    QString roomId = reply->property("roomId").toString();
    QByteArray data = reply->readAll();
    if (reply->error() != QNetworkReply::NoError) {
        log("Delete error: " + reply->errorString() + " Body: " + QString::fromUtf8(data.left(300)));
        emit actionFailed(tr("Could not delete the message: %1").arg(roomError(reply, data)));
        return;
    }
    applyRedaction(roomId, reply->property("eventId").toString());
}

// ---------------------------------------------------------------------------
// Reactions. They are never encrypted, in any client.
// ---------------------------------------------------------------------------

QVariantList MatrixApi::reactions(const QString &roomId, const QString &eventId)
{
    QStringList keys;
    QHash<QString, QSet<QString> > senders;
    foreach (const QVariant &v, mDb.loadReactions(roomId, eventId)) {
        QVariantMap r = v.toMap();
        QString key = r["key"].toString();
        if (!keys.contains(key)) keys << key;
        senders[key].insert(r["sender"].toString());
    }
    QVariantList result;
    foreach (const QString &key, keys) {
        QVariantMap r;
        r["key"]   = key;
        r["count"] = senders.value(key).size();
        r["mine"]  = senders.value(key).contains(mUserId);
        result << r;
    }
    return result;
}

void MatrixApi::toggleReaction(const QString &roomId, const QString &eventId, const QString &key)
{
    if (mAccessToken.isEmpty() || roomId.isEmpty() || eventId.isEmpty() || key.isEmpty()) return;
    QString busyKey = eventId + "|" + key;
    if (mReactionsBusy.contains(busyKey)) return;
    mReactionsBusy.insert(busyKey);

    QString ownId; // of our reaction, if there is one
    foreach (const QVariant &v, mDb.loadReactions(roomId, eventId)) {
        QVariantMap r = v.toMap();
        if (r["sender"].toString() == mUserId && r["key"].toString() == key)
            ownId = r["eventId"].toString();
    }

    QString txnId = "react" + QString::number(QDateTime::currentMSecsSinceEpoch()) + "." +
                    QString::number(++mToDeviceCounter);
    QString path = "/_matrix/client/v3/rooms/" + encodeRoomId(roomId);
    QVariantMap content;
    if (ownId.isEmpty()) {
        QVariantMap relation;
        relation["rel_type"]    = QString("m.annotation");
        relation["event_id"]    = eventId;
        relation["key"]         = key;
        content["m.relates_to"] = relation;
        path += "/send/m.reaction/" + txnId;
    } else {
        path += "/redact/" + QString::fromLatin1(QUrl::toPercentEncoding(ownId)) + "/" + txnId;
    }
    QNetworkReply *reply = mNam->put(buildRequest(path), stringifyJson(content).toUtf8());
    reply->setProperty("roomId",  roomId);
    reply->setProperty("eventId", eventId);
    reply->setProperty("key",     key);
    reply->setProperty("ownId",   ownId);
    connect(reply, SIGNAL(finished()), this, SLOT(onReactionReply()));
}

void MatrixApi::onReactionReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    QString roomId  = reply->property("roomId").toString();
    QString eventId = reply->property("eventId").toString();
    QString key     = reply->property("key").toString();
    QString ownId   = reply->property("ownId").toString();
    if (!mReactionsBusy.remove(eventId + "|" + key)) return; // logged out meanwhile

    QByteArray data = reply->readAll();
    if (reply->error() != QNetworkReply::NoError) {
        log("Reaction error: " + reply->errorString() + " Body: " + QString::fromUtf8(data.left(300)));
        emit actionFailed((ownId.isEmpty() ? tr("Could not react: %1")
                                           : tr("Could not take back your reaction: %1"))
                          .arg(roomError(reply, data)));
        return;
    }
    if (ownId.isEmpty()) {
        QString id = parseJson(data)["event_id"].toString();
        if (!id.isEmpty()) // the sync brings it again, with the same ID
            mDb.saveReaction(roomId, id, eventId, mUserId, key,
                             QDateTime::currentMSecsSinceEpoch());
    } else {
        mDb.removeReaction(roomId, ownId);
    }
    emit reactionsChanged(roomId, eventId);
}

// ---------------------------------------------------------------------------
// People's names. Syncs bring those of members who join or change something;
// others are looked up when they are needed, one at a time.
// ---------------------------------------------------------------------------

void MatrixApi::setShowDisplayNames(bool show)
{
    if (show == showDisplayNames()) return;
    mSettings->setValue("showDisplayNames", show);
    mSettings->sync();
    emit showDisplayNamesChanged();
    if (!mAccessToken.isEmpty())
        emit roomListChanged(); // the last messages say who wrote them
}

QString MatrixApi::memberName(const QString &roomId, const QString &userId)
{
    QString userName = Pin::shownName(userId);
    if (!showDisplayNames()) return userName;

    bool shared = false;
    QString name = mDb.loadMemberName(roomId, userId, &shared);
    if (name.isNull()) queueNameLookup(roomId, userId);
    if (name.isEmpty()) return userName;
    // Anyone can call themselves anything, so tell people with the same name apart
    return shared ? name + " (" + userId + ")" : name;
}

QString MatrixApi::memberAvatar(const QString &roomId, const QString &userId)
{
    QString url = mDb.loadMemberAvatar(roomId, userId);
    if (url.isNull()) queueNameLookup(roomId, userId);
    return url.isEmpty() ? QString("") : url + SMALL_PICTURE;
}

QString MatrixApi::ownName()
{
    QString name = showDisplayNames() ? mDb.loadSyncState("own_name") : QString();
    return name.isEmpty() ? Pin::shownName(mUserId) : name;
}

QString MatrixApi::ownAvatar(const QString &roomId)
{
    // The newest one we know may be for a single room
    QString own = mDb.loadSyncState("own_avatar");
    if (own == "-") return QString("");
    QString url = own.isEmpty() ? mDb.latestAvatar(mUserId) : own;
    if (url.isEmpty() && roomId.isEmpty()) return QString("");
    return url.isEmpty() ? memberAvatar(roomId, mUserId) : url + SMALL_PICTURE;
}

// The answer has both the name and the picture
void MatrixApi::queueNameLookup(const QString &roomId, const QString &userId)
{
    if (roomId.isEmpty()) return; // someone from the phone's contacts
    QPair<QString, QString> wanted(roomId, userId);
    // The chat on screen goes before the room list
    if (!mNameQueue.contains(wanted)) {
        if (roomId == mCurrentRoomId) mNameQueue.prepend(wanted);
        else mNameQueue.append(wanted);
    }
    if (!mNameLookupActive)
        lookUpNextName();
}

static QString cleanName(const QString &displayName)
{
    QString name = displayName;
    // Characters that change the writing direction could garble what follows
    name.remove(QRegExp("[\\x202A-\\x202E\\x2066-\\x2069\\x200E\\x200F]"));
    return name.simplified().left(60);
}

static QString cleanMediaUrl(const QString &url)
{
    // Anything else could make us ask for something that isn't a picture
    return QRegExp("mxc://[A-Za-z0-9.:\\[\\]-]+/[A-Za-z0-9_-]+").exactMatch(url) ? url : QString("");
}

// Returns true if this is news
bool MatrixApi::saveMember(const QString &roomId, const QString &userId, const QVariant &displayName,
                           const QVariant &avatarUrl)
{
    QString name = cleanName(displayName.toString());
    QString url = cleanMediaUrl(avatarUrl.toString());
    QString before = mDb.loadMemberName(roomId, userId);
    QString urlBefore = mDb.loadMemberAvatar(roomId, userId);
    if (!before.isNull() && before == name && !urlBefore.isNull() && urlBefore == url) return false;
    mDb.saveMember(roomId, userId, name, url);
    return true;
}

void MatrixApi::lookUpNextName()
{
    mNameLookupActive = false;
    if (mNameQueue.isEmpty() || mAccessToken.isEmpty()) return;
    mNameLookupActive = true;

    QPair<QString, QString> next = mNameQueue.takeFirst();
    QNetworkReply *reply = mNam->get(buildRequest("/_matrix/client/v3/rooms/" +
        encodeRoomId(next.first) + "/state/m.room.member/" +
        QString::fromLatin1(QUrl::toPercentEncoding(next.second))));
    reply->setProperty("roomId", next.first);
    reply->setProperty("userId", next.second);
    connect(reply, SIGNAL(finished()), this, SLOT(onMemberNameReply()));
}

void MatrixApi::onMemberNameReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (!mNameLookupActive) return; // logged out meanwhile

    QString roomId = reply->property("roomId").toString();
    QString userId = reply->property("userId").toString();
    int status = httpStatus(reply);
    if (reply->error() == QNetworkReply::NoError) {
        const QVariantMap member = parseJson(reply->readAll());
        if (saveMember(roomId, userId, member.value("displayname"), member.value("avatar_url")))
            emit memberNameChanged(roomId, userId);
    } else if (status == 404 || status == 403) {
        // Don't ask again, but keep a name that we had
        saveMember(roomId, userId, mDb.loadMemberName(roomId, userId), QVariant());
    } else {
        log("Could not look up a name: " + reply->errorString());
    }
    lookUpNextName();
}

// The room is on screen: tell the server that we have read everything in it.
// This also clears it on our other devices.
void MatrixApi::sendReadMarker(const QString &roomId)
{
    if (mAccessToken.isEmpty() || roomId.isEmpty() || mInBackground) return;
    markRoomRead(roomId);

    // The last event of any kind, as reactions and the like may be unread too
    QString eventId = mDb.loadSyncState("latest_event:" + roomId);
    if (eventId.isEmpty()) eventId = mDb.latestEventId(roomId);
    if (eventId.isEmpty() || mDb.loadSyncState("read_event:" + roomId) == eventId) return;

    QVariantMap body;
    body["m.fully_read"] = eventId;
    body[showReadReceipts() ? "m.read" : "m.read.private"] = eventId;
    QNetworkReply *reply = mNam->post(buildRequest("/_matrix/client/v3/rooms/" +
        encodeRoomId(roomId) + "/read_markers"), stringifyJson(body).toUtf8());
    reply->setProperty("roomId", roomId);
    reply->setProperty("eventId", eventId);
    connect(reply, SIGNAL(finished()), this, SLOT(onReadMarkerReply()));
}

void MatrixApi::sendCallEvent(const QString &roomId, const QString &type, const QVariantMap &content)
{
    if (mAccessToken.isEmpty()) return;
    OutgoingEvent ev;
    ev.roomId  = roomId;
    ev.type    = type;
    ev.content = content;
    ev.txnId   = "call" + QString::number(QDateTime::currentMSecsSinceEpoch()) + "." + QString::number(++mToDeviceCounter);
    queueEvent(ev); // encrypts it if the room is
}

// type is that of the event as it goes out, ev.type what it is about
void MatrixApi::putCallEvent(const OutgoingEvent &ev, const QString &type, const QVariantMap &content)
{
    QNetworkReply *reply = mNam->put(buildRequest("/_matrix/client/v3/rooms/" + encodeRoomId(ev.roomId) + "/send/" +
                                                  type + "/" + ev.txnId), stringifyJson(content).toUtf8());
    reply->setProperty("type", ev.type);
    reply->setProperty("roomId", ev.roomId);
    connect(reply, SIGNAL(finished()), this, SLOT(onCallEventSent()));
}

void MatrixApi::noteCallEvent(const QScriptValue &ev, const QString &roomId, const QString &type, const QVariantMap &content)
{
    const bool room = type == "org.matrix.msc4075.rtc.notification" || type == "org.matrix.msc4310.rtc.decline";
    if (!mLive || (!room && !type.startsWith("m.call.") && !type.startsWith("org.matrix.call.sdp_"))) return;
    QString sender = ev.property("sender").toString();
    if (mBlocked.contains(sender)) return;
    QScriptValue known = ev.property("unsigned").property("age");
    double age = known.isNumber() ? known.toNumber()
               : QDateTime::currentMSecsSinceEpoch() - ev.property("origin_server_ts").toNumber();
    log("Call: " + type + (sender == mUserId ? " from another device of ours" : "") + ", " + QString::number((int)(age / 1000)) + " s old");
    if (room) {
        QVariantMap whole = content; // what it is about stays outside of the encrypted part
        if (!whole.contains("m.relates_to")) whole["m.relates_to"] = ev.property("content").property("m.relates_to").toVariant();
        emit roomCallEvent(roomId, sender, type, whole, qMax(0.0, age), ev.property("event_id").toString());
        return;
    }
    emit callEvent(roomId, sender, type, content, qMax(0.0, age), ev.property("type").toString() == "m.room.encrypted");
}

void MatrixApi::onCallEventSent()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (reply->error() == QNetworkReply::NoError) {
        emit callEventSent(reply->property("roomId").toString(), reply->property("type").toString(),
                           parseJson(reply->readAll())["event_id"].toString());
        return;
    }
    log("Could not send " + reply->property("type").toString() + ": " + reply->errorString());
    emit callEventFailed(reply->property("type").toString());
}

// ---------------------------------------------------------------------------
// Calls as Element Call makes them, see RoomCall
// ---------------------------------------------------------------------------

QNetworkReply *MatrixApi::ask(const QString &method, const QString &path, const QVariantMap &body)
{
    if (mAccessToken.isEmpty()) return 0;
    const QByteArray data = stringifyJson(body).toUtf8();
    QNetworkReply *reply = method == "GET" ? mNam->get(buildRequest(path)) :
                           method == "PUT" ? mNam->put(buildRequest(path), data) : mNam->post(buildRequest(path), data);
    abortAfter(reply, 15000);
    return reply;
}

QNetworkReply *MatrixApi::askOutside(const QUrl &url, const QVariantMap &body)
{
    bool secure = url.scheme() == "https";
#ifdef PINGBERRY_DRIVER
    secure = true; // the servers of the tests have no certificates
#endif
    if (mAccessToken.isEmpty() || !secure || url.host().isEmpty()) return 0;
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    QNetworkReply *reply = body.isEmpty() ? mNam->get(request) : mNam->post(request, stringifyJson(body).toUtf8());
    abortAfter(reply, 15000);
    return reply;
}

// Each device in a call has a state event of its own (MSC3401), which is empty after it left
void MatrixApi::noteCallMember(const QString &roomId, const QVariantMap &event)
{
    const QVariantMap content = event.value("content").toMap();
    const QString key = event.value("state_key").toString(), sender = event.value("sender").toString();
    if (sender.isEmpty() || (!key.startsWith("_" + sender + "_") && !key.startsWith(sender + "_"))) return;
    CallMember member;
    member.userId  = sender;
    member.eventId = event.value("event_id").toString();
    member.changed = event.value("origin_server_ts").toDouble();
    member.since   = content.value("created_ts", member.changed).toDouble();
    member.until   = member.since + content.value("expires", 14400000).toDouble();
    if (content.value("application").toString() == "m.call" && content.value("call_id").toString().isEmpty() &&
        content.value("scope", "m.room").toString() == "m.room")
        member.deviceId = content.value("device_id").toString();
    foreach (const QVariant &v, content.value("foci_preferred").toList()) {
        const QVariantMap focus = v.toMap();
        if (member.service.isEmpty() && focus.value("type").toString() == "livekit")
            member.service = focus.value("livekit_service_url").toString();
    }
    QMap<QString, CallMember> &members = mCallMembers[roomId];
    if (members.contains(key) && members.value(key).changed > member.changed) return; // we had a newer one
    if (!members.contains(key) && members.size() >= 500) return;
    members[key] = member;
}

static bool earlier(const QVariant &a, const QVariant &b)
{
    return a.toMap().value("since").toDouble() < b.toMap().value("since").toDouble();
}

QVariantList MatrixApi::callMembers(const QString &roomId) const
{
    QVariantList found;
    const double now = QDateTime::currentMSecsSinceEpoch();
    foreach (const CallMember &member, mCallMembers.value(roomId)) {
        if (member.deviceId.isEmpty() || member.until < now || mBlocked.contains(member.userId)) continue;
        QVariantMap m;
        m["userId"]   = member.userId;
        m["deviceId"] = member.deviceId;
        m["eventId"]  = member.eventId;
        m["service"]  = member.service;
        m["since"]    = member.since;
        found << m;
    }
    qSort(found.begin(), found.end(), earlier);
    return found;
}

QStringList MatrixApi::othersIn(const QString &roomId) const
{
    QStringList found = mRoomMembers.value(roomId).toList();
    found.removeAll(mUserId);
    return found;
}

QString MatrixApi::callPeople(const QString &roomId)
{
    QStringList names;
    foreach (const QVariant &v, callMembers(roomId)) {
        const QString userId = v.toMap().value("userId").toString();
        const QString name = userId == mUserId ? tr("You") : memberName(roomId, userId);
        if (!names.contains(name)) names << name;
    }
    return names.join(", ");
}

// Like fetchReceipts(): only this from only this room, without a part in the normal sync
void MatrixApi::fetchCallMembers(const QString &roomId)
{
    QVariantMap none, state, room, filter;
    none["types"]        = QVariantList();
    state["types"]       = QVariantList() << "org.matrix.msc3401.call.member";
    room["rooms"]        = QVariantList() << roomId;
    room["state"]        = state;
    room["timeline"]     = none;
    room["ephemeral"]    = none;
    room["account_data"] = none;
    filter["room"]         = room;
    filter["presence"]     = none;
    filter["account_data"] = none;
    QNetworkReply *reply = ask("GET", "/_matrix/client/v3/sync?timeout=0&set_presence=" + ownPresence() + "&filter=" +
        QString::fromLatin1(QUrl::toPercentEncoding(stringifyJson(filter))));
    if (!reply) return;
    reply->setProperty("roomId", roomId);
    connect(reply, SIGNAL(finished()), this, SLOT(onCallMembersReply()));
}

void MatrixApi::onCallMembersReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (mAccessToken.isEmpty()) return;
    const QString roomId = reply->property("roomId").toString();
    if (reply->error() != QNetworkReply::NoError) log("Could not ask who is in the call: " + reply->errorString());
    const QVariantMap room = parseJson(reply->readAll())["rooms"].toMap()["join"].toMap()[roomId].toMap();
    foreach (const QVariant &v, room.value("state").toMap().value("events").toList())
        if (v.toMap().value("type").toString() == "org.matrix.msc3401.call.member") noteCallMember(roomId, v.toMap());
    emit callMembersChanged(roomId);
}

// Whoever knows the key can listen, and send as this person, so it has to be from the device
// that it says
void MatrixApi::noteCallKey(const QString &sender, const QString &senderKey, const QString &signingKey, const QVariantMap &content)
{
    const QString claimed = content.value("member").toMap().value("claimed_device_id").toString();
    foreach (const QVariant &v, mDb.loadDeviceKeys(sender)) {
        const QVariantMap d = v.toMap();
        if (d.value("curve25519Key").toString() != senderKey) continue;
        if (d.value("ed25519Key").toString() != signingKey || (!claimed.isEmpty() && d.value("deviceId").toString() != claimed))
            log("Call: ignoring a key that names another device");
        else
            emit callKeyReceived(sender, d.value("deviceId").toString(), content);
        return;
    }
    if (mWaitingCallKeys.size() >= 50) return;
    QVariantMap waiting;
    waiting["sender"]     = sender;
    waiting["senderKey"]  = senderKey;
    waiting["signingKey"] = signingKey;
    waiting["content"]    = content;
    mWaitingCallKeys << waiting;
    queryDeviceKeys(QStringList() << sender); // onDeviceKeysReply() goes on
}

QVariantList MatrixApi::messageDevices(const DeviceMessage &message)
{
    QStringList userIds;
    foreach (const QString &device, message.devices) {
        const QString userId = device.section(' ', 0, 0);
        if (!userIds.contains(userId)) userIds << userId;
    }
    QVariantList found;
    foreach (const QVariant &v, devicesOf(userIds, false)) {
        const QVariantMap d = v.toMap();
        if (message.devices.contains(d.value("userId").toString() + " " + d.value("deviceId").toString())) found << d;
    }
    return found;
}

void MatrixApi::sendToDevices(int id, const QString &type, const QVariantMap &content, const QStringList &devices)
{
    DeviceMessage message;
    message.type    = type;
    message.content = content;
    message.devices = devices;
    mDeviceMessages[id] = message;
    if (messageDevices(message).size() == devices.size()) {
        claimForMessage(id);
        return;
    }
    // Some are new to us
    QVariantMap users, body;
    foreach (const QString &device, devices) users[device.section(' ', 0, 0)] = QVariantList();
    body["device_keys"] = users;
    QNetworkReply *reply = ask("POST", "/_matrix/client/v3/keys/query", body);
    if (!reply) return;
    reply->setProperty("id", id);
    reply->setProperty("step", "query");
    connect(reply, SIGNAL(finished()), this, SLOT(onDeviceMessageReply()));
}

void MatrixApi::claimForMessage(int id)
{
    const QVariantMap claims = keyClaims(messageDevices(mDeviceMessages.value(id)));
    if (claims.isEmpty()) {
        finishDeviceMessage(id, QVariantMap());
        return;
    }
    QVariantMap body;
    body["one_time_keys"] = claims;
    QNetworkReply *reply = ask("POST", "/_matrix/client/v3/keys/claim", body);
    if (!reply) return;
    reply->setProperty("id", id);
    reply->setProperty("step", "claim");
    connect(reply, SIGNAL(finished()), this, SLOT(onDeviceMessageReply()));
}

void MatrixApi::finishDeviceMessage(int id, const QVariantMap &oneTimeKeys)
{
    const DeviceMessage message = mDeviceMessages.value(id);
    QVariantMap messages;
    QStringList reached;
    mDb.beginTransaction();
    foreach (const QVariant &v, messageDevices(message)) {
        const QVariantMap d = v.toMap();
        const QVariantMap encrypted = encryptFor(d, message.type, message.content, oneTimeKeys);
        if (encrypted.isEmpty()) continue;
        const QString userId = d.value("userId").toString(), deviceId = d.value("deviceId").toString();
        QVariantMap forUser = messages[userId].toMap();
        forUser[deviceId] = encrypted;
        messages[userId] = forUser;
        reached << userId + " " + deviceId;
    }
    mDb.commitTransaction();
    log("Sending " + message.type + " to " + QString::number(reached.size()) + " of " + QString::number(message.devices.size()) + " devices");
    if (reached.isEmpty()) {
        mDeviceMessages.remove(id);
        emit deviceMessageSent(id, reached);
        return;
    }
    mDeviceMessages[id].devices = reached;
    QVariantMap body;
    body["messages"] = messages;
    QNetworkReply *reply = ask("PUT", "/_matrix/client/v3/sendToDevice/m.room.encrypted/call" +
        QString::number(QDateTime::currentMSecsSinceEpoch()) + "." + QString::number(++mToDeviceCounter), body);
    if (!reply) return;
    reply->setProperty("id", id);
    reply->setProperty("step", "send");
    connect(reply, SIGNAL(finished()), this, SLOT(onDeviceMessageReply()));
}

void MatrixApi::onDeviceMessageReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    const int id = reply->property("id").toInt();
    const QString step = reply->property("step").toString();
    if (mAccessToken.isEmpty() || !mDeviceMessages.contains(id)) return;
    if (reply->error() != QNetworkReply::NoError) {
        log("Could not send " + mDeviceMessages.value(id).type + " (" + step + "): " + reply->errorString());
        mDeviceMessages.remove(id);
        emit deviceMessageSent(id, QStringList());
        return;
    }
    if (step == "query") {
        storeDeviceKeys(parseJson(reply->readAll()));
        claimForMessage(id);
    } else if (step == "claim") {
        finishDeviceMessage(id, parseJson(reply->readAll())["one_time_keys"].toMap());
    } else {
        const QStringList reached = mDeviceMessages.take(id).devices;
        emit deviceMessageSent(id, reached);
    }
}

void MatrixApi::fetchTurnServer()
{
    if (mAccessToken.isEmpty()) {
        emit turnServerReady(QString(), QString(), QString());
        return;
    }
    QNetworkReply *reply = mNam->get(buildRequest("/_matrix/client/v3/voip/turnServer"));
    connect(reply, SIGNAL(finished()), this, SLOT(onTurnServerReply()));
}

void MatrixApi::onTurnServerReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    QString server, user, password;
    if (reply->error() == QNetworkReply::NoError) {
        // The answer: uris (like "turn:host:port?transport=udp"), username, password, ttl.
        // Empty or {} means there is none. Only UDP is used; turns: and TCP are left out.
        QVariantMap answer = parseJson(reply->readAll());
        QString uri;
        foreach (const QVariant &v, answer.value("uris").toList()) {
            QString one = v.toString();
            if (one.startsWith("turn:") && !one.contains("transport=tcp")) { uri = one; break; }
        }
        if (!uri.isEmpty()) {
            // Take out the "turn:" and anything after a "?", so that "host:port" is left
            server = uri.mid(5);
            int query = server.indexOf('?');
            if (query >= 0) server = server.left(query);
            user     = answer.value("username").toString();
            password = answer.value("password").toString();
        }
    }
    // The login never goes to the log; only that a relay was found or not
    log(server.isEmpty() ? "Call: the server has no relay" : "Call: a relay was found");
    emit turnServerReady(server, user, password);
}

void MatrixApi::onReadMarkerReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (mAccessToken.isEmpty()) return;
    if (reply->error() == QNetworkReply::NoError)
        mDb.saveSyncState("read_event:" + reply->property("roomId").toString(),
                          reply->property("eventId").toString());
    else // tried again when the room is opened or gets a message
        log("Could not mark as read: " + reply->errorString());
}

QString MatrixApi::previewText(const QVariantMap &room)
{
    QString type   = room["lastType"].toString();
    QString sender = room["lastSender"].toString();
    QString text   = type == "m.image" ? tr("Photo")
                   : type == "m.video" ? tr("Video")
                   : isFile(type) ? tr("File: %1").arg(room["lastBody"].toString().section('\n', 0, 0))
                   : type == "m.audio" ? tr("Voice message")
                   : room["lastBody"].toString().simplified();
    if (sender == mUserId) return tr("You: %1").arg(text);
    if (!isGroupChat(room["roomId"].toString())) return text;
    return memberName(room["roomId"].toString(), sender) + ": " + text;
}

QString MatrixApi::findRoomIn(const QString &text)
{
    foreach (const QVariant &v, mDb.loadRooms()) {
        QString roomId = v.toMap()["roomId"].toString();
        if (text.contains(roomId)) return roomId;
    }
    return QString();
}

// Lines that nobody wrote: "Anna joined", or where a message was deleted
static bool isNote(const QString &msgType)
{
    return msgType == "m.status" || msgType == "m.deleted";
}

static bool containsWord(const QString &text, const QString &word)
{
    if (word.isEmpty()) return false;
    for (int at = text.indexOf(word, 0, Qt::CaseInsensitive); at >= 0;
         at = text.indexOf(word, at + 1, Qt::CaseInsensitive)) {
        int end = at + word.size();
        if ((at == 0 || !text.at(at - 1).isLetterOrNumber()) &&
            (end == text.size() || !text.at(end).isLetterOrNumber())) return true;
    }
    return false;
}

void MatrixApi::noteMention(const QString &eventId, const QVariantMap &content)
{
    if (!content.contains("m.mentions")) return;
    const QVariantMap mentions = content["m.mentions"].toMap();
    mMentionsIn[eventId] = mentions["room"].toBool() ||
                           mentions["user_ids"].toList().contains(mUserId);
}

void MatrixApi::notifyAbout(const QString &roomId, const QVariantList &messages)
{
    // Count them, unless they are on screen right now
    if (roomId != mCurrentRoomId || mInBackground) {
        int unread = 0;
        foreach (const QVariant &v, messages) {
            QVariantMap m = v.toMap();
            if (m["sender"].toString() != mUserId && !isNote(m["msgType"].toString()))
                unread++;
        }
        if (unread > 0)
            mDb.saveSyncState("unread:" + roomId, QString::number(unreadCount(roomId) + unread));
    }

    if (mAllMuted || mMutedRooms.contains(roomId) || mutedUntil(roomId) > 0) return;

    QString ownName = mUserId.mid(1).section(':', 0, 0);
    QVariantMap last;
    int count = 0;
    bool lastToUs = false, lastMentions = false;
    foreach (const QVariant &v, messages) {
        QVariantMap m = v.toMap();
        if (m["sender"].toString() == mUserId || isNote(m["msgType"].toString())) continue;
        QString replyTo = m["replyTo"].toString();
        // Apps that don't say whom they mean leave only the text to go by
        QString eventId = m["eventId"].toString();
        bool mentions = mMentionsIn.contains(eventId) ? mMentionsIn.value(eventId)
                                                      : containsWord(m["body"].toString(), ownName);
        bool toUs = mentions ||
                    (!replyTo.isEmpty() &&
                     mDb.loadMessageOrigin(replyTo)["sender"].toString() == mUserId);
        if (mMentionRooms.contains(roomId) && !toUs) continue;
        // Not for one that only arrives now because we were offline
        if (m["body"].toString() == pingText() && m["msgType"].toString() == "m.text" &&
            qAbs(QDateTime::currentMSecsSinceEpoch() - m["timestamp"].toLongLong()) < 2 * 60000)
            emit pinged(roomId);
        // What is meant for us goes before what came after it
        if (toUs || !lastToUs) {
            last = m;
            lastToUs = toUs;
            lastMentions = mentions;
        }
        count++;
    }
    if (count == 0) return;

    QString type = last["msgType"].toString();
    QString text = type == "m.image" ? tr("Photo")
                 : type == "m.video" ? tr("Video")
                 : isFile(type) ? tr("File: %1").arg(last["body"].toString().section('\n', 0, 0))
                 : type == "m.audio" ? tr("Voice message")
                 : last["body"].toString().simplified().left(200);
    if (isGroupChat(roomId))
        text = lastMentions ? tr("%1 mentioned you: %2").arg(memberName(roomId, last["sender"].toString())).arg(text)
                            : memberName(roomId, last["sender"].toString()) + ": " + text;
    if (count > 1)
        text += tr(" (+%1 more)").arg(count - 1);
    emit messagesArrived(roomId, roomInfo(roomId)["displayName"].toString(), text);
}

void MatrixApi::onSyncReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (mSyncReply != reply) return; // from before stopSync()
    mSyncWatchdog->stop();

    if (reply->error() != QNetworkReply::NoError) {
        int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        log("Sync error HTTP " + QString::number(httpStatus) + ": " + reply->errorString());
        if (httpStatus == 401) {
            if (mOnlyReceives) {
                // It is dealt with when the user switches to it
                log("The session has expired");
                stopSync();
                return;
            }
            // Token expired - force logout
            QString message = tr("The session of %1 has expired. Please log in again.").arg(mUserId);
            logout(false);
            setError(message);
            emit actionFailed(message); // another account may be on screen now
            return;
        }
        // Nobody tells us now when they stop
        foreach (const QString &roomId, mTyping.keys())
            setTypingUsers(roomId, QStringList());
        if (!mSyncFailing) {
            mSyncFailing = true;
            emit presenceChanged(QString(""));
        }
        if (mSyncing) {
            int delay = nextSyncDelay();
            log("Next sync in " + QString::number(delay / 1000) + " s");
            mSyncTimer->start(delay);
        }
        return;
    }

    mSslErrorShown = false;
    QByteArray data = reply->readAll();
    bool ok = processSyncResponse(data);
    if (ok && mSyncFailing) {
        mSyncFailing = false;
        emit presenceChanged(QString(""));
    }
    if (ok && !mCaughtUp && !mOnlyReceives) {
        int asked = 0;
        foreach (const QVariant &v, mDb.loadRooms()) {
            QString userId = partnerOf(v.toMap()["roomId"].toString());
            if (userId.isEmpty()) continue;
            if (!mPresence.contains(userId)) queuePresence(userId);
            if (++asked >= MAX_PRESENCE_LOOKUPS) break;
        }
        fetchOwnStatus(true);
    }
    if (ok) {
        mCaughtUp = true;
        mSyncFailures = 0;
    }
    dropOldConnections();

    // Chain next sync immediately
    if (mSyncing)
        mSyncTimer->start(ok ? 0 : nextSyncDelay());
}

void MatrixApi::sendPhotos(const QString &roomId, const QVariantList &paths, const QVariantList &txnIds,
                           const QString &replyTo, const QString &threadRoot, const QString &caption)
{
    for (int i = 0; i < paths.size() && i < txnIds.size(); i++) {
        WaitingUpload photo;
        photo.roomId     = roomId;
        photo.path       = paths.at(i).toString();
        photo.txnId      = txnIds.at(i).toString();
        photo.duration   = 0;
        photo.voice      = false;
        photo.replyTo    = i == 0 ? replyTo : QString();
        photo.threadRoot = threadRoot;
        if (i == 0 && !caption.isEmpty()) mPhotoCaptions[photo.txnId] = caption;
        mPhotoQueue << photo;
    }
    sendNextPhoto();
}

void MatrixApi::sendNextPhoto()
{
    if (!mPhotoSending.isEmpty() || mPhotoQueue.isEmpty()) return;
    WaitingUpload photo = mPhotoQueue.takeFirst();
    mPhotoSending = photo.txnId;
    uploadFile(photo.roomId, photo.path, photo.txnId, photo.replyTo, photo.threadRoot, QString(), QString(),
               mPhotoCaptions.take(photo.txnId));
}

// Sent or failed; the others go on either way
void MatrixApi::onPhotoDone(const QString &roomId, const QString &txnId, const QString &result)
{
    Q_UNUSED(roomId); Q_UNUSED(result);
    if (mPhotoSending.isEmpty() || txnId != mPhotoSending) return;
    mPhotoSending.clear();
    QTimer::singleShot(0, this, SLOT(sendNextPhoto()));
}

QStringList MatrixApi::clearableMedia()
{
    QSet<QString> keep;
    foreach (const QString &url, mDb.loadSentMediaUrls(mUserId))
        keep << mediaCachePath(url);
    // See SMALL_PICTURE, mediaCachePath() and roundFace()
    QRegExp face("_small(_round\\.png)?$");
    QStringList paths;
    foreach (const QString &name, QDir(mCacheDir).entryList(QDir::Files)) {
        if (name.endsWith(".part"))
            continue; // an interrupted write, not a download; openStorage() removes these
        QString path = mCacheDir + "/" + name;
        if (face.indexIn(name) < 0 && !keep.contains(path)) paths << path;
    }
    return paths;
}

double MatrixApi::mediaSize()
{
    double size = 0;
    foreach (const QString &path, clearableMedia())
        size += QFileInfo(path).size();
    return size;
}

void MatrixApi::clearMedia()
{
    int count = 0;
    foreach (const QString &path, clearableMedia())
        if (QFile::remove(path)) count++;
    mShownAsTheyAre.clear();
    log("Removed " + QString::number(count) + " downloaded files");
}

QString MatrixApi::localMediaUrl(const QString &mxcUrl)
{
    return downloadMedia(mxcUrl, QVariantMap());
}

QString MatrixApi::listPicture(const QString &mxcUrl)
{
    if (!mxcUrl.startsWith("mxc://")) return QString();
    QString path = mediaCachePath(mxcUrl);
    if (QFile::exists(path)) return "file://" + path;
    if (mMissingPictures.contains(mxcUrl) || mListPictures.contains(mxcUrl)) return QString();
    // One by one, as each takes some time to start, and the screen would stand still
    if (mListPictures.isEmpty()) QTimer::singleShot(0, this, SLOT(loadNextListPicture()));
    mListPictures << mxcUrl;
    return QString();
}

void MatrixApi::loadNextListPicture()
{
    if (mListPictures.isEmpty() || mAccessToken.isEmpty()) return;
    QString mxcUrl = mListPictures.takeFirst();
    mListPicturesAsked.insert(mxcUrl);
    downloadMedia(mxcUrl, QVariantMap());
    if (!mListPictures.isEmpty()) QTimer::singleShot(0, this, SLOT(loadNextListPicture()));
}

// Each line has the time and the address
void MatrixApi::saveMissingPictures()
{
    if (mAccessToken.isEmpty()) return;
    QStringList lines;
    foreach (const QString &url, mMissingPictures.keys())
        lines << QString::number(mMissingPictures[url]) + " " + url;
    if (mDb.loadSyncState("missing_pictures") != lines.join("\n"))
        mDb.saveSyncState("missing_pictures", lines.join("\n"));
}

QString MatrixApi::roundFace(const QString &mxcUrl)
{
    return madeFrom(mxcUrl, MediaJob::Round, "_round.png", 0);
}

QString MatrixApi::photoPreview(const QString &mxcUrl, double width)
{
    if (mxcUrl.startsWith("file://")) return mxcUrl; // one that is being sent
    return madeFrom(mxcUrl, MediaJob::Preview, PREVIEW, qBound(320, (int)ceil(width), 1440));
}

// What the worker makes from a download. Empty if it isn't there yet; pictureReady() follows.
QString MatrixApi::madeFrom(const QString &mxcUrl, int kind, const QString &ending, int side)
{
    QString local = localMediaUrl(mxcUrl);
    if (local.isEmpty() || mShownAsTheyAre.contains(mxcUrl)) return local;
    MediaJob job;
    job.kind   = (MediaJob::Kind)kind;
    job.mxcUrl = mxcUrl;
    job.source = mediaCachePath(mxcUrl);
    job.target = job.source + ending;
    job.side   = side;
    if (QFile::exists(job.target)) return "file://" + job.target;
    mMediaWorker.add(job);
    return QString();
}

void MatrixApi::onMediaWorkDone(int kind, const QString &mxcUrl, const QString &target, bool ok, int ms)
{
    if (kind == MediaJob::Save) {
        mMediaDownloads.remove(mxcUrl);
        if (ok) {
            log("Media cached in " + QString::number(ms) + " ms, " + QString::number(QFileInfo(target).size() / 1024) + " KB: " + target);
            emit mediaDownloaded(mxcUrl, "file://" + target);
        } else {
            log("Could not decrypt or save media: " + mxcUrl);
            failMedia(mxcUrl);
        }
        return;
    }
    if (kind == MediaJob::Preview) QFile::remove(mediaCachePath(mxcUrl) + BLUR); // not needed any more
    // Deleted in the meantime, so nothing of it may stay
    if (!QFile::exists(mediaCachePath(mxcUrl))) {
        QFile::remove(target);
        return;
    }
    if (ok) log("Timing: picture made in " + QString::number(ms) + " ms");
    else mShownAsTheyAre.insert(mxcUrl);
    emit pictureReady(mxcUrl);
}

// A download, and what was made from it
void MatrixApi::removeMedia(const QString &mxcUrl)
{
    QString path = mediaCachePath(mxcUrl);
    QFile::remove(path);
    QFile::remove(path + PREVIEW);
    QFile::remove(path + BLUR);
}

QString MatrixApi::mediaCachePath(const QString &mxcUrl) const
{
    QString safeName = mxcUrl;
    safeName.replace("/", "_").replace(":", "_").replace("#", "_");
    return mCacheDir + "/" + safeName;
}

// Later, as whoever asked for it may not be listening yet
void MatrixApi::failMedia(const QString &mxcUrl)
{
    QMetaObject::invokeMethod(this, "mediaFailed", Qt::QueuedConnection, Q_ARG(QString, mxcUrl));
}

// The small picture that may come with a video. It is loaded right away, like photos.
void MatrixApi::saveThumbnail(const QString &eventId, const QVariantMap &content)
{
    const QVariantMap info = content.value("info").toMap();
    QVariantMap file = info["thumbnail_file"].toMap();
    QString url = file.isEmpty() ? info["thumbnail_url"].toString() : file["url"].toString();
    if (!url.startsWith("mxc://")) return;
    mDb.saveThumbnail(eventId, url, file.isEmpty() ? QString("") : stringifyJson(file));
    downloadMedia(url, file);
}

void MatrixApi::savePhotoBlur(const QString &eventId, const QVariantMap &content)
{
    const QVariantMap info = content.value("info").toMap();
    QString hash = info["xyz.amorgan.blurhash"].toString();
    if (hash.size() < 6 || hash.size() > 166 || hash.contains(' ')) return;
    mDb.savePhotoBlur(eventId, QString::number(info["w"].toInt()) + " " + QString::number(info["h"].toInt()) + " " + hash);
}

QString MatrixApi::photoBlur(const QString &mxcUrl)
{
    if (!mxcUrl.startsWith("mxc://")) return QString();
    QString path = mediaCachePath(mxcUrl) + BLUR;
    if (QFile::exists(path)) return "file://" + path;
    QStringList blur = mDb.loadPhotoBlur(mxcUrl).split(' ');
    if (blur.size() != 3 || !MediaFile::makeBlur(blur.at(2), blur.at(0).toInt(), blur.at(1).toInt(), path))
        return QString();
    return "file://" + path;
}

QString MatrixApi::downloadMedia(const QString &mxcUrl, const QVariantMap &knownFileInfo)
{
    if (mxcUrl.isEmpty()) return QString();
    if (mxcUrl.startsWith("file://")) return mxcUrl; // Already local

    QString localPath = mediaCachePath(mxcUrl);

    if (QFile::exists(localPath)) {
        return "file://" + localPath;
    }

    // Not in cache, start download
    QString httpUrl = mxcToHttp(mxcUrl);
    if (httpUrl == mxcUrl) return QString(); // Not a valid MXC URL

    if (mMediaDownloads.contains(mxcUrl)) return QString();

    // The UI only knows the URL. If the media is encrypted, get its key from the
    // message, or we would save scrambled data as if it were the real file.
    QVariantMap fileInfo = knownFileInfo;
    if (fileInfo.isEmpty()) {
        QString thumbnail = mDb.loadThumbnailInfo(mxcUrl);
        if (!thumbnail.isEmpty()) fileInfo = parseJson(thumbnail.toUtf8());
    }
    if (fileInfo.isEmpty()) {
        QVariantMap m = mDb.loadMessageByUrl(mxcUrl);
        if (!m["ciphertext"].toString().isEmpty()) {
            QString dec = mOlm.decryptMegolmMessage(m["roomId"].toString(), m["senderKey"].toString(),
                                                    m["sessionId"].toString(), m["ciphertext"].toString());
            if (dec.isEmpty()) {
                failMedia(mxcUrl);
                return QString();
            }
            fileInfo = parseJson(dec.toUtf8())["content"].toMap()["file"].toMap();
        } else if (mEncryptedRooms.contains(m["roomId"].toString())) {
            log("No key for media we sent earlier: " + mxcUrl);
            failMedia(mxcUrl);
            return QString();
        }
    }
    mMediaDownloads.insert(mxcUrl);

    log("Downloading media to cache: " + mxcUrl);
    QNetworkRequest req;
    req.setUrl(QUrl(httpUrl));
    if (!mAccessToken.isEmpty()) {
        req.setRawHeader("Authorization", ("Bearer " + mAccessToken).toUtf8());
    }

    QNetworkReply *reply = mNam->get(req);
    reply->setProperty("mxcUrl", mxcUrl);
    reply->setProperty("localPath", localPath);
    reply->setProperty("fileInfo", fileInfo); // empty if it is not encrypted
    connect(reply, SIGNAL(finished()), this, SLOT(onMediaDownloadReply()));

    return QString(); // Will be provided via signal later
}

void MatrixApi::onMediaDownloadReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();

    QString mxcUrl = reply->property("mxcUrl").toString();

    if (reply->error() != QNetworkReply::NoError) {
        int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        log("Media download failed [" + QString::number(status) + "]: " +
            reply->url().toString());
        if (status == 404 && mListPicturesAsked.contains(mxcUrl)) {
            if (mMissingPictures.isEmpty() || !mMissingPictures.contains(mxcUrl))
                QTimer::singleShot(1000, this, SLOT(saveMissingPictures()));
            mMissingPictures[mxcUrl] = QDateTime::currentMSecsSinceEpoch();
        }
        mMediaDownloads.remove(mxcUrl);
        failMedia(mxcUrl);
        return;
    }

    // It counts as being downloaded until onMediaWorkDone()
    MediaJob job;
    job.kind     = MediaJob::Save;
    job.mxcUrl   = mxcUrl;
    job.target   = reply->property("localPath").toString();
    job.data     = reply->readAll();
    job.fileInfo = reply->property("fileInfo").toMap();
    mMediaWorker.add(job);
}

// Parses a single timeline event (m.room.message or m.room.encrypted) into a
// QVariantMap with keys: eventId, sender, body, timestamp, msgType, url, duration.
// Returns an empty map for event types we don't display.
// "Anna joined" and the like, or empty if the event isn't someone joining or
// leaving. A profile change is also a "join", so compare with the state before.
QString MatrixApi::memberEventText(const QScriptValue &ev)
{
    if (!ev.property("state_key").isString()) return QString();
    QString userId      = ev.property("state_key").toString();
    QString sender      = ev.property("sender").toString();
    QVariantMap content = ev.property("content").toVariant().toMap();
    QVariantMap unsignedData = ev.property("unsigned").toVariant().toMap();
    QVariantMap before  = unsignedData["prev_content"].toMap();
    QString membership  = content["membership"].toString();
    QString previous    = before["membership"].toString();

    // There was something before, but the server doesn't say what
    if (previous.isEmpty() && unsignedData.contains("replaces_state")) return QString();

    // Leaving clears the name, so use the one from before
    QString name = content["displayname"].toString();
    if (name.isEmpty()) name = before["displayname"].toString();
    name = name.simplified().left(60);
    if (name.isEmpty()) name = Pin::shownName(userId);
    if (userId == mUserId) name = tr("You");

    if (membership == "join" && previous != "join")
        return tr("%1 joined").arg(name);
    if (membership == "leave" && previous == "join")
        return sender == userId ? tr("%1 left").arg(name)
             : userId == mUserId ? tr("%1 were removed").arg(name)
                                 : tr("%1 was removed").arg(name);
    if (membership == "ban" && previous != "ban")
        return userId == mUserId ? tr("%1 were banned").arg(name)
                                 : tr("%1 was banned").arg(name);
    return QString();
}

// Types that only we use, in the database, so nobody can send them
static QString foreignType(const QString &msgType)
{
    return msgType == "m.status" || msgType == "m.edit" || msgType == "m.deleted"
           ? QString("m.text") : msgType;
}

// The message that this content is an edit of, or empty
static QString editTarget(const QVariantMap &content)
{
    QVariantMap relation = content["m.relates_to"].toMap();
    return relation["rel_type"].toString() == "m.replace" ? relation["event_id"].toString() : QString();
}

static QString editBody(const QVariantMap &content)
{
    const QVariantMap newContent = content["m.new_content"].toMap();
    QString type = newContent["msgtype"].toString();
    // The name has to stay in front of a changed caption
    if (type == "m.image" || isFile(type))
        return nameAndCaption(newContent, type == "m.image" ? QCoreApplication::translate("MatrixApi", "Photo")
                                                              : QCoreApplication::translate("MatrixApi", "File"));
    QString body = newContent["body"].toString();
    // The text itself is for apps that don't know edits
    if (body.isEmpty()) body = content["body"].toString();
    return body.isNull() ? QString("") : body;
}

QVariantMap MatrixApi::parseTimelineEvent(const QScriptValue &ev, const QString &roomId)
{
    QString evType  = ev.property("type").toString();
    QString eventId = ev.property("event_id").toString();
    QString sender  = ev.property("sender").toString();
    qint64  ts      = (qint64)ev.property("origin_server_ts").toNumber();
    QScriptValue content = ev.property("content");

    QString body;
    QString msgType  = "m.text";
    QString mediaUrl;
    int     duration = 0;

    bool isMessage = evType == "m.room.message" || evType == "m.room.encrypted";
    if (isMessage && ev.property("unsigned").property("redacted_because").isObject()) {
        // Deleted before we got it, so there is nothing left in it
        if (mDb.messageExists(eventId) || !mDb.loadEditTarget(roomId, eventId).isEmpty())
            applyRedaction(roomId, eventId);
        else
            mDb.saveMessage(roomId, eventId, sender, tr("Message deleted"), ts, "m.deleted");
        return mDb.loadMessage(roomId, eventId);
    }

    if (evType == "m.room.message") {
        QVariantMap contentMap = content.toVariant().toMap();
        QString targetId = editTarget(contentMap);
        if (!targetId.isEmpty()) {
            mDb.saveEdit(roomId, eventId, targetId, sender, editBody(contentMap), ts, false);
            saveFormat(roomId, eventId, contentMap, false);
            mDb.hideEdit(eventId, false);
            refreshEdits(roomId, targetId);
            return QVariantMap();
        }

        saveRelation(roomId, eventId, contentMap);
        noteMention(eventId, contentMap);
        saveFormat(roomId, eventId, contentMap, false);
        msgType  = foreignType(content.property("msgtype").toString());
        body     = content.property("body").toString();

        if (msgType == "m.image" || msgType == "m.audio") {
            // Check for encrypted attachment (file field) vs plain URL
            QScriptValue fileObj = content.property("file");
            if (fileObj.isObject()) {
                QVariantMap fileInfo = fileObj.toVariant().toMap();
                QString mxc = fileInfo["url"].toString();
                if (!mxc.isEmpty())
                    downloadMedia(mxc, fileInfo);
                mediaUrl = mxc;
            } else {
                mediaUrl = content.property("url").toString();
                if (!mediaUrl.isEmpty())
                    localMediaUrl(mediaUrl);
            }
        }
        if (msgType == "m.audio")
            duration = content.property("info").property("duration").toInt32();
        if (msgType == "m.image")
            body = nameAndCaption(contentMap, tr("Photo"));
        if (isFile(msgType))
            readFile(contentMap, body, mediaUrl, duration);

        if (!mDb.messageExists(eventId))
            mDb.saveMessage(roomId, eventId, sender, body, ts, msgType, mediaUrl, duration);
        else if (isFile(msgType) && mDb.loadMessage(roomId, eventId)["url"].toString().isEmpty() &&
                 mDb.loadMessage(roomId, eventId)["msgType"].toString() == msgType)
            // Builds before 86 only kept its name
            mDb.updateDecryptedMessage(eventId, body, msgType, mediaUrl, duration);
        else if (msgType == "m.image")
            updateCaption(roomId, eventId, body, mediaUrl, false);
        if (msgType == "m.video")
            saveThumbnail(eventId, contentMap);
        if (msgType == "m.image")
            savePhotoBlur(eventId, contentMap);

    } else if (evType == "m.room.encrypted") {
        QString algorithm  = content.property("algorithm").toString();
        QString sessionId  = content.property("session_id").toString();
        QString senderKey  = content.property("sender_key").toString();
        QString ciphertext = content.property("ciphertext").toString();

        if (algorithm != "m.megolm.v1.aes-sha2")
            return QVariantMap();

        QString decrypted = mOlm.decryptMegolmMessage(roomId, senderKey, sessionId, ciphertext);

        // What an edit is for is outside the encrypted part, or in both
        QVariantMap inner;
        if (!decrypted.isEmpty()) {
            const QVariantMap whole = parseJson(decrypted.toUtf8());
            inner = whole.value("content").toMap();
            noteCallEvent(ev, roomId, whole.value("type").toString(), inner);
        }
        QString targetId = editTarget(inner);
        if (targetId.isEmpty()) targetId = editTarget(content.toVariant().toMap());
        if (!targetId.isEmpty()) {
            bool locked = decrypted.isEmpty();
            mDb.saveEdit(roomId, eventId, targetId, sender, locked ? QString() : editBody(inner), ts, true);
            if (!locked) saveFormat(roomId, eventId, inner, true);
            if (locked && !mDb.messageExists(eventId))
                mDb.saveMessage(roomId, eventId, sender,
                                QString::fromUtf8("\xF0\x9F\x94\x92") + tr(" Encrypted message (no key yet)"),
                                ts, "m.edit", QString(), 0, algorithm, senderKey, sessionId, ciphertext);
            mDb.hideEdit(eventId, locked);
            refreshEdits(roomId, targetId);
            return QVariantMap();
        }

        // Usually only outside
        saveRelation(roomId, eventId, content.toVariant().toMap());
        saveRelation(roomId, eventId, inner);
        noteMention(eventId, inner);
        if (!decrypted.isEmpty()) saveFormat(roomId, eventId, inner, true);

        if (!decrypted.isEmpty()) {
            readDecryptedEvent(decrypted, body, msgType, mediaUrl, duration);
        } else {
            body = QString::fromUtf8("\xF0\x9F\x94\x92") + tr(" Encrypted message (no key yet)");
        }

        if (!mDb.messageExists(eventId))
            mDb.saveMessage(roomId, eventId, sender, body, ts,
                            msgType, mediaUrl, duration,
                            algorithm, senderKey, sessionId, ciphertext);
        else if (isFile(msgType) && mDb.loadMessage(roomId, eventId)["url"].toString().isEmpty() &&
                 mDb.loadMessage(roomId, eventId)["msgType"].toString() == msgType)
            mDb.updateDecryptedMessage(eventId, body, msgType, mediaUrl, duration);
        else if (msgType == "m.image")
            updateCaption(roomId, eventId, body, mediaUrl, true);
        if (msgType == "m.video")
            saveThumbnail(eventId, inner);
        if (msgType == "m.image")
            savePhotoBlur(eventId, inner);

        if (body.isEmpty())
            return QVariantMap();
    } else if (evType == "m.room.member") {
        // Stored like a message, with a type that no real message can have
        body = memberEventText(ev);
        if (body.isEmpty())
            return QVariantMap();
        msgType = "m.status";
        if (!mDb.messageExists(eventId))
            mDb.saveMessage(roomId, eventId, sender, body, ts, msgType);
    } else if (evType == "m.reaction") {
        // Stored apart from the messages, and shown below the one they are for
        QScriptValue relation = content.property("m.relates_to");
        QString targetId = relation.property("event_id").toVariant().toString();
        QString key      = relation.property("key").toVariant().toString().left(100);
        if (relation.property("rel_type").toString() == "m.annotation" &&
            !targetId.isEmpty() && !key.isEmpty()) {
            mDb.saveReaction(roomId, eventId, targetId, sender, key, ts);
            emit reactionsChanged(roomId, targetId);
        }
        return QVariantMap();
    } else if (evType == "m.room.redaction") {
        // Newer room versions have it in the content
        QString redacted = ev.property("redacts").toVariant().toString();
        if (redacted.isEmpty()) redacted = content.property("redacts").toVariant().toString();
        applyRedaction(roomId, redacted);
        return QVariantMap();
    } else {
        return QVariantMap();
    }

    // Its edits may have come first, as history is loaded backwards
    if (refreshEdits(roomId, eventId))
        body = mDb.loadMessage(roomId, eventId)["body"].toString();

    QVariantMap msg;
    msg["eventId"]   = eventId;
    msg["sender"]    = sender;
    msg["body"]      = body;
    msg["timestamp"] = ts;
    msg["msgType"]   = msgType;
    msg["url"]       = mediaUrl;
    msg["duration"]  = duration;
    return msg;
}

// Keep the formatted text of a message or an edit. What it may contain is decided when it is
// shown, see richHtml() in main.qml.
void MatrixApi::saveFormat(const QString &roomId, const QString &eventId, const QVariantMap &content,
                           bool encrypted)
{
    const QVariantMap written = content.contains("m.new_content") ? content["m.new_content"].toMap() : content;
    QString html;
    if (written["format"].toString() == "org.matrix.custom.html")
        html = written["formatted_body"].toString();
    if (html.size() > 30000 || (!html.contains('<') && !html.contains('&')))
        html.clear(); // the plain text will do
    if (!encrypted) {
        if (html.isEmpty()) return;
        // The server must not change how an encrypted message looks, see updateCaption()
        const QVariantMap stored = mDb.loadMessage(roomId, eventId);
        if (!stored["algorithm"].toString().isEmpty() ||
            (stored["sender"].toString() == mUserId && mEncryptedRooms.contains(roomId))) return;
    }
    // For encrypted ones also if there is none, so that the server can't add one
    mDb.saveFormat(roomId, eventId, html, encrypted);
}

// Builds before 111 stored photos without the name in front of the caption
void MatrixApi::updateCaption(const QString &roomId, const QString &eventId, const QString &body,
                              const QString &mediaUrl, bool encrypted)
{
    const QVariantMap stored = mDb.loadMessage(roomId, eventId);
    if (stored["msgType"].toString() != "m.image" || stored["url"].toString() != mediaUrl ||
        stored["body"].toString() == body) return;
    // The server must not change the text of an encrypted one. What we sent from here
    // is stored without an algorithm.
    if (!encrypted && (!stored["algorithm"].toString().isEmpty() ||
                       (stored["sender"].toString() == mUserId && mEncryptedRooms.contains(roomId))))
        return;
    mDb.updateOriginalBody(eventId, body);
}

// Pull the fields we display out of a decrypted room event
void MatrixApi::readDecryptedEvent(const QString &decrypted, QString &body, QString &msgType,
                                   QString &mediaUrl, int &duration)
{
    QVariantMap content = parseJson(decrypted.toUtf8())["content"].toMap();
    body    = content["body"].toString();
    msgType = foreignType(content["msgtype"].toString());
    if (msgType == "m.image" || msgType == "m.audio") {
        // Check for encrypted attachment (file field) vs plain URL
        if (content.contains("file")) {
            QVariantMap fileInfo = content["file"].toMap();
            QString mxc = fileInfo["url"].toString();
            if (!mxc.isEmpty())
                downloadMedia(mxc, fileInfo);
            mediaUrl = mxc;
        } else {
            mediaUrl = content["url"].toString();
            if (!mediaUrl.isEmpty())
                localMediaUrl(mediaUrl);
        }
    }
    if (msgType == "m.audio")
        duration = content["info"].toMap()["duration"].toInt();
    if (msgType == "m.image")
        body = nameAndCaption(content, tr("Photo"));
    if (isFile(msgType))
        readFile(content, body, mediaUrl, duration);
}

// Try to decrypt stored messages again. Saves and returns those that worked.
QVariantList MatrixApi::decryptLockedMessages(const QVariantList &locked)
{
    QVariantList unlocked;
    if (locked.isEmpty()) return unlocked;

    mDb.beginTransaction();
    foreach (const QVariant &v, locked) {
        QVariantMap m = v.toMap();
        QString dec = mOlm.decryptMegolmMessage(
            m["roomId"].toString(), m["senderKey"].toString(),
            m["sessionId"].toString(), m["ciphertext"].toString());
        if (dec.isEmpty()) continue;

        QVariantMap content = parseJson(dec.toUtf8())["content"].toMap();
        QString editId   = m["eventId"].toString();
        QString roomId   = m["roomId"].toString();
        QString targetId = editTarget(content);
        if (targetId.isEmpty()) targetId = mDb.loadEditTarget(roomId, editId);
        if (!targetId.isEmpty()) {
            mDb.saveEdit(roomId, editId, targetId, m["sender"].toString(), editBody(content),
                         m["timestamp"].toLongLong(), true);
            saveFormat(roomId, editId, content, true);
            mDb.hideEdit(editId, false);
            refreshEdits(roomId, targetId);
            // Older versions may still show it as a message; an empty one goes away
            m["body"] = QString("");
            unlocked.append(m);
            continue;
        }

        QString body, msgType, mediaUrl;
        int duration = 0;
        readDecryptedEvent(dec, body, msgType, mediaUrl, duration);
        mDb.updateDecryptedMessage(m["eventId"].toString(), body, msgType, mediaUrl, duration);
        if (msgType == "m.video")
            saveThumbnail(editId, content);
        if (msgType == "m.image")
            savePhotoBlur(editId, content);

        QVariantMap msg;
        msg["eventId"]      = m["eventId"];
        msg["roomId"]       = m["roomId"];
        msg["sender"]       = m["sender"];
        msg["timestamp"]    = m["timestamp"];
        msg["readByOthers"] = m["readByOthers"];
        msg["body"]         = body;
        msg["msgType"]      = msgType;
        msg["url"]          = mediaUrl;
        msg["duration"]     = duration;
        saveRelation(roomId, editId, content);
        saveFormat(roomId, editId, content, true);
        refreshEdits(roomId, editId);
        QVariantMap stored = mDb.loadMessage(roomId, editId); // with what it answers
        unlocked.append(stored.isEmpty() ? msg : stored);
    }
    mDb.commitTransaction();

    log("Unlocked " + QString::number(unlocked.size()) + " of " +
        QString::number(locked.size()) + " locked messages");
    return unlocked;
}

void MatrixApi::decryptPendingMessages(const QString &sessionId)
{
    QVariantList onScreen;
    QSet<QString> rooms;
    foreach (const QVariant &v, decryptLockedMessages(mDb.loadUndecryptedMessages(sessionId))) {
        rooms.insert(v.toMap()["roomId"].toString());
        if (v.toMap()["roomId"].toString() == mCurrentRoomId)
            onScreen.append(v);
    }
    onScreen = withoutBlocked(onScreen);
    if (!onScreen.isEmpty())
        emit messagesDecrypted(mCurrentRoomId, onScreen);
    foreach (const QString &roomId, rooms)
        emit roomPreviewChanged(roomId);
}

// Encrypted messages between devices name inside who they are from and for. If that isn't who
// the server says sent it, or not this device, someone passed on a message that was meant for
// somebody else, or put another name on it. Returns what is wrong, or an empty text.
static QString deviceMessageProblem(const QVariantMap &payload, const QString &sender,
                                    const QString &ownId, const QString &ownKey)
{
    if (sender.isEmpty() || payload["sender"].toString() != sender) return "another sender";
    if (payload["recipient"].toString() != ownId) return "another recipient";
    if (ownKey.isEmpty() || payload["recipient_keys"].toMap()["ed25519"].toString() != ownKey)
        return "another device";
    return QString();
}

void MatrixApi::processToDeviceEvents(const QScriptValue &toDevice)
{
    QScriptValue events = toDevice.property("events");
    if (!events.isArray()) return;

    int len = events.property("length").toInt32();
    log("To-device events: " + QString::number(len));

    for (int i = 0; i < len; i++) {
        QScriptValue ev    = events.property(i);
        QVariantMap  evMap = ev.toVariant().toMap();
        QString evType     = ev.property("type").toString();

        if (evType == "m.room.encrypted") {
            QString decrypted = mOlm.processToDeviceEvent(evMap);
            if (decrypted.isEmpty()) {
                log("Failed to decrypt to-device message");
                continue;
            }
            QVariantMap payload      = parseJson(decrypted.toUtf8());
            QString innerType        = payload["type"].toString();
            // Never log the payload: it contains room keys
            log("Decrypted to-device: " + innerType);
            QString problem = deviceMessageProblem(payload, evMap["sender"].toString(), mUserId, mOlm.ed25519Key());
            if (!problem.isEmpty()) {
                log("Ignoring a device message, as it names " + problem);
                continue;
            }
            QVariantMap innerContent = payload["content"].toMap();

            if (innerType == "m.secret.send") {
                receiveSecret(payload, evMap["content"].toMap()["sender_key"].toString());
            } else if (innerType.startsWith("m.key.verification.")) {
                handleVerification(innerType.mid(19), payload["sender"].toString(), innerContent);
            } else if (innerType == "io.element.call.encryption_keys" || innerType == "m.rtc.encryption_key") {
                noteCallKey(payload["sender"].toString(), evMap["content"].toMap()["sender_key"].toString(),
                            payload["keys"].toMap()["ed25519"].toString(), innerContent);
            }

            // Passed on by another device. The app never asks for these, and nothing proves
            // whose key it is, so a message could look like it is from someone else.
            if (innerType == "m.forwarded_room_key")
                log("Ignoring a message key that we did not ask for");

            if (innerType == "m.room_key") {
                QString algorithm  = innerContent["algorithm"].toString();
                QString rId        = innerContent["room_id"].toString();
                QString sessionId  = innerContent["session_id"].toString();
                QString sessionKey = innerContent["session_key"].toString();
                QString senderKey  = evMap["content"].toMap()["sender_key"].toString();

                if (algorithm == "m.megolm.v1.aes-sha2") {
                    log("Received " + innerType + " for room " + rId + " session " + sessionId);
                    // Olm payloads carry the sending device's signing key
                    QString claimedKey = payload["keys"].toMap()["ed25519"].toString();
                    if (mOlm.importMegolmSession(rId, senderKey, sessionId, sessionKey, claimedKey)) {
                        decryptPendingMessages(sessionId);
                        backUpSoon(20000);
                    }
                }
            }

        } else if (evType.startsWith("m.key.verification.")) {
            handleVerification(evType.mid(19), evMap["sender"].toString(), evMap["content"].toMap());

        } else if (evType == "m.room_key_request") {
            QVariantMap content = evMap["content"].toMap();
            if (content["action"].toString() == "request") {
                QVariantMap body      = content["body"].toMap();
                QString requestingUser = evMap["sender"].toString();
                if (requestingUser == mUserId) {
                    KeyRequest request;
                    request.roomId    = body["room_id"].toString();
                    request.senderKey = body["sender_key"].toString();
                    request.sessionId = body["session_id"].toString();
                    request.deviceId  = content["requesting_device_id"].toString();
                    handleKeyRequest(request);
                }
            }
        }
    }
}

void MatrixApi::processRoomState(const QString &roomId, const QScriptValue &stateEvents,
                                  QString &name, QString &alias, QMap<QString, QString> &memberNames)
{
    if (!stateEvents.isArray()) return;
    int len = stateEvents.property("length").toInt32();
    bool membersChanged = false;
    for (int i = 0; i < len; i++) {
        QScriptValue ev    = stateEvents.property(i);
        QString evType     = ev.property("type").toString();
        QScriptValue cnt   = ev.property("content");
        // Anyone can send a message event of any type; only state counts here
        if (!ev.property("state_key").isString()) continue;
        if (handleRoomStateEvent(roomId, ev)) membersChanged = true;

        // toVariant() first: a missing property would become "undefined"
        if (evType == "m.room.name") {
            name = cnt.property("name").toVariant().toString() + ""; // not null: it may have been removed

        } else if (evType == "m.room.canonical_alias") {
            alias = cnt.property("alias").toVariant().toString() + "";

        } else if (evType == "m.room.member") {
            QString membership  = cnt.property("membership").toString();
            QString stateKey    = ev.property("state_key").toString();
            if (membership == "join" || membership == "invite") {
                if (stateKey != mUserId) {
                    QString dn = cnt.property("displayname").toVariant().toString();
                    if (dn.isEmpty()) dn = stateKey;
                    memberNames[stateKey] = dn;
                }
            }
        }
    }
    if (membersChanged)
        mDb.clearOutboundMegolmSession(roomId);
}

void MatrixApi::processTimeline(const QString &roomId, const QScriptValue &tlEvents,
                                 bool isInitialSync)
{
    if (!tlEvents.isArray()) return;
    int len = tlEvents.property("length").toInt32();

    // On initial sync, messages are loaded on demand
    if (isInitialSync) return;

    bool isCurrentRoom = (roomId == mCurrentRoomId);
    log("Sync timeline: room=" + roomId + " events=" + QString::number(len)
        + " isCurrentRoom=" + (isCurrentRoom ? "YES" : "NO"));

    QVariantList newMsgs;
    QVariantList arrived;
    QMap<QString, QString> cameAnyway; // transaction ID, event ID
    bool newPreview = false;
    mMentionsIn.clear();
    for (int i = 0; i < len; i++) {
        QScriptValue ev     = tlEvents.property(i);
        QString eventId     = ev.property("event_id").toString();

        // The sync can be faster than the answer to sending it. onSendReply() takes
        // care of it then.
        QString txnId = ev.property("unsigned").property("transaction_id").toVariant().toString();
        if (!txnId.isEmpty() && mSending.contains(txnId) &&
            ev.property("sender").toString() == mUserId) {
            log("Sent message came back early: " + eventId);
            mSending[txnId] = eventId;
            continue;
        }
        // Only the answer of the server got lost
        if (!txnId.isEmpty() && mFailed.contains(txnId) && ev.property("sender").toString() == mUserId) {
            log("Failed message was sent after all: " + eventId);
            mFailed.remove(txnId);
            cameAnyway[txnId] = eventId;
        }

        if (mSentEventIds.contains(eventId)) {
            log("Skipping echo of sent message: " + eventId);
            mSentEventIds.remove(eventId);
            continue;
        }

        mLive = true; // from here on, as noteCallEvent() only takes what is happening now
        if (!mEncryptedRooms.contains(roomId))
            noteCallEvent(ev, roomId, ev.property("type").toString(), ev.property("content").toVariant().toMap());
        QVariantMap msg = parseTimelineEvent(ev, roomId);
        mLive = false;
        if (msg.isEmpty()) continue;
        if (msg["msgType"].toString() != "m.status")
            newPreview = true;
        arrived.append(msg);

        if (isCurrentRoom)
            newMsgs.append(msg);
    }
    // Later events may have edited or deleted them already
    arrived = withoutBlocked(currentMessages(roomId, arrived));
    newMsgs = withoutBlocked(currentMessages(roomId, newMsgs));
    if (newPreview) {
        notifyAbout(roomId, arrived);
        emit roomPreviewChanged(roomId);
    }
    if (len > 0) {
        QString latest = tlEvents.property(len - 1).property("event_id").toVariant().toString();
        if (!latest.isEmpty())
            mDb.saveSyncState("latest_event:" + roomId, latest);
        if (isCurrentRoom)
            sendReadMarker(roomId);
    }

    if (!newMsgs.isEmpty() && isCurrentRoom) {
        log("EMIT newMessages (sync) for " + roomId + ": " + QString::number(newMsgs.size()));
        emit newMessages(roomId, newMsgs);
    }
    for (QMap<QString, QString>::const_iterator it = cameAnyway.constBegin(); it != cameAnyway.constEnd(); ++it)
        emit messageSent(roomId, it.key(), it.value());
}

// ---------------------------------------------------------------------------
// Who has read what. The server only tells the last thing that each person has read, which
// stands for everything before it.
// ---------------------------------------------------------------------------

void MatrixApi::saveReceipts(const QString &roomId, const QVariantMap &content)
{
    QString latest = mDb.loadSyncState("latest_event:" + roomId);
    for (QVariantMap::const_iterator event = content.constBegin(); event != content.constEnd(); ++event) {
        const QVariantMap readers = event.value().toMap().value("m.read").toMap();
        if (readers.isEmpty()) continue;
        // Not everything is stored, such as a new topic. If it is the last event of the
        // room, they have read all there is. Otherwise we can't tell.
        qint64 upTo = event.key() == latest ? mDb.getMaxTimestamp(roomId) : 0;
        for (QVariantMap::const_iterator it = readers.constBegin(); it != readers.constEnd(); ++it) {
            if (it.key() == mUserId) continue;
            const QVariantMap receipt = it.value().toMap();
            mDb.saveReceipt(roomId, it.key(), receipt.value("thread_id").toString(), event.key(),
                            upTo, receipt.value("ts").toLongLong());
        }
    }
    if (mReceiptsRoom == roomId) mReceiptsRoom.clear(); // load them again
}

QStringList MatrixApi::readers(const QString &roomId, const QString &eventId)
{
    QStringList userIds;
    QString sender, thread;
    qint64 time = 0;
    if (!mDb.loadMessagePlace(eventId, sender, time, thread)) return userIds;
    if (thread.isEmpty()) thread = "main";

    // Kept, as a chat asks this for each of our messages
    if (mReceiptsRoom != roomId) {
        mReceipts = mDb.loadReceipts(roomId);
        mReceiptsRoom = roomId;
    }
    QSet<QString> found; // someone can have one for each thread
    foreach (const Database::Receipt &r, mReceipts) {
        if (r.upTo < time || (!r.thread.isEmpty() && r.thread != thread)) continue;
        if (r.userId == sender || r.userId == mUserId || found.contains(r.userId)) continue;
        found << r.userId;
        userIds << r.userId;
    }
    return userIds;
}

// Those from before they were stored, and from before we logged in. Like fetchOldInvites(),
// this doesn't affect the normal sync. Once for each room, when it is opened.
void MatrixApi::fetchReceipts(const QString &roomId)
{
    if (!isGroupChat(roomId) || mReceiptsAsked.contains(roomId) ||
        mDb.loadSyncState("receipts:" + roomId) == "1") return;
    mReceiptsAsked << roomId;

    QVariantMap none, receipts, room, filter;
    none["types"] = QVariantList();
    receipts["types"] = QVariantList() << "m.receipt";
    room["rooms"] = QVariantList() << roomId;
    room["ephemeral"] = receipts;
    room["state"] = none;
    room["timeline"] = none;
    room["account_data"] = none;
    filter["room"] = room;
    filter["presence"] = none;
    filter["account_data"] = none;
    QNetworkReply *reply = mNam->get(buildRequest("/_matrix/client/v3/sync?timeout=0&set_presence=" + ownPresence() + "&filter=" +
        QString::fromLatin1(QUrl::toPercentEncoding(stringifyJson(filter)))));
    reply->setProperty("roomId", roomId);
    reply->setProperty("userId", mUserId);
    connect(reply, SIGNAL(finished()), this, SLOT(onReceiptsReply()));
}

void MatrixApi::onReceiptsReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (mAccessToken.isEmpty() || reply->property("userId").toString() != mUserId) return;
    QString roomId = reply->property("roomId").toString();
    mReceiptsAsked.remove(roomId);
    const QVariantMap obj = parseJson(reply->readAll());
    if (reply->error() != QNetworkReply::NoError || !obj.contains("next_batch")) {
        log("Could not load who has read what: " + reply->errorString()); // again at the next opening
        return;
    }
    if (mDb.loadRoom(roomId).isEmpty()) return; // left meanwhile

    const QVariantMap joined = obj.value("rooms").toMap().value("join").toMap();
    mDb.beginTransaction();
    foreach (const QVariant &v, joined.value(roomId).toMap().value("ephemeral").toMap().value("events").toList()) {
        const QVariantMap ev = v.toMap();
        if (ev.value("type").toString() == "m.receipt")
            saveReceipts(roomId, ev.value("content").toMap());
    }
    mDb.saveSyncState("receipts:" + roomId, "1");
    mDb.commitTransaction();
    emit readersChanged(roomId);
}

void MatrixApi::processEphemeral(const QString &roomId, const QScriptValue &ephemeral)
{
    QScriptValue events = ephemeral.property("events");
    if (!events.isArray()) return;

    int len = events.property("length").toInt32();
    for (int i = 0; i < len; i++) {
        QScriptValue ev = events.property(i);
        if (ev.property("type").toString() == "m.typing")
            setTypingUsers(roomId, ev.property("content").property("user_ids").toVariant().toStringList());
        if (ev.property("type").toString() != "m.receipt") continue;

        QVariantMap content = ev.property("content").toVariant().toMap();
        saveReceipts(roomId, content);
        foreach (const QString &eid, content.keys()) {
            QVariantMap receipt = content[eid].toMap();
            // Read on another device, or the echo of our own marker. Newer messages
            // may have arrived since.
            foreach (const QString &type, QStringList() << "m.read" << "m.read.private") {
                QVariantMap readers = receipt[type].toMap();
                if (!readers.contains(mUserId) || unreadCount(roomId) == 0) continue;
                int newer = mDb.countNewerMessages(roomId, mUserId, eid,
                                                   readers[mUserId].toMap()["ts"].toLongLong());
                if (newer == 0) {
                    markRoomRead(roomId);
                } else if (newer < unreadCount(roomId)) {
                    mDb.saveSyncState("unread:" + roomId, QString::number(newer));
                    emit roomPreviewChanged(roomId);
                }
            }
            if (!receipt.contains("m.read")) continue;
            QVariantMap readMap = receipt["m.read"].toMap();
            foreach (const QString &uid, readMap.keys()) {
                // Saved first, as the room list looks it up
                if (uid != mUserId)
                    mDb.markMessageRead(eid);
                emit receiptReceived(roomId, eid, uid);
            }
        }
        emit readersChanged(roomId);
    }
}

bool MatrixApi::processSyncResponse(const QByteArray &data)
{
    QTime timer;
    timer.start();
    QString json = QString::fromUtf8(data);
    QScriptValue val = evaluateJson(json);
    int parsed = timer.elapsed();

    if (mScript.hasUncaughtException()) {
        log("Sync JSON error: " + mScript.uncaughtException().toString());
        mScript.clearExceptions();
        return false;
    }

    bool isInitialSync = mSyncToken.isEmpty();
    mInitialSync = isInitialSync;
    QString nextBatch  = val.property("next_batch").toVariant().toString();
    log("processSyncResponse: isInitialSync=" + QString(isInitialSync ? "YES" : "NO")
        + " nextBatch=" + (nextBatch.isEmpty() ? "(empty)" : nextBatch.left(20)));
    if (nextBatch.isEmpty()) return false;

    // The token says that everything before it has been saved, so it is saved
    // together with it: if the app is closed halfway, this sync is done again.
    mDb.beginTransaction();
    applySync(val, isInitialSync);
    mDb.saveSyncToken(nextBatch);
    bool saved = mDb.commitTransaction();
    if (isInitialSync || timer.elapsed() > 300)
        log("Timing: sync of " + QString::number(data.size() / 1024) + " KB, read in " +
            QString::number(parsed) + " ms, all in " + QString::number(timer.elapsed()) + " ms");

    if (!saved) {
        log("Could not save the sync");
        if (isInitialSync) {
            // Nothing was stored, so don't take it for known when trying again
            mRoomMembers.clear();
            mMemberCounts.clear();
            mSpaces.clear();
            mSpaceChildren.clear();
            mMissingMembers.clear();
            mEncryptedRooms.clear();
            return false;
        }
        // Later syncs are already on screen. Go on; the next start repeats them.
    }
    mSyncToken = nextBatch;
    return true;
}

// The room list from the initial sync may name only a few members. Remember how
// many there are, so that a group isn't mistaken for a one-to-one chat.
void MatrixApi::saveInitialMembers(const QString &roomId, int memberCount)
{
    if (!mRoomMembers.value(roomId).contains(mUserId)) {
        mRoomMembers[roomId].insert(mUserId);
        mDb.saveRoomMember(roomId, mUserId);
    }
    if (memberCount > 0 && mRoomMembers.value(roomId).size() >= memberCount) return;

    if (memberCount > 0) {
        mMemberCounts[roomId] = memberCount;
        mDb.saveSyncState("members:" + roomId, QString::number(memberCount));
    }
    // Who the other person is matters, and so does a count we weren't given
    if (memberCount <= 2)
        mMissingMembers << roomId;
}

void MatrixApi::applySync(const QScriptValue &val, bool isInitialSync)
{
    QScriptValue keyCounts = val.property("device_one_time_keys_count");
    if (keyCounts.isObject()) {
        int count = keyCounts.property("signed_curve25519").toVariant().isValid()
                    ? keyCounts.property("signed_curve25519").toInt32()
                    : keyCounts.property("curve25519").toInt32();
        mOlm.setUploadedOneTimeKeyCount(count);
    }
    // While device messages are still coming in, some may need the old fallback key
    bool caughtUp = val.property("to_device").property("events").property("length").toInt32() == 0;
    // Servers that don't know fallback keys leave this out
    QScriptValue unused = val.property("device_unused_fallback_key_types");
    bool newFallback = caughtUp && unused.isArray() &&
                       !unused.toVariant().toStringList().contains("signed_curve25519");
    bool moreKeys = keyCounts.isObject() && mOlm.needsMoreOneTimeKeys();
    if (mKeysUploadCooldown > 0) {
        mKeysUploadCooldown--;
    } else if (moreKeys || newFallback) {
        log(QString("The server needs ") + (moreKeys ? "one-time keys" : "") +
            (moreKeys && newFallback ? " and " : "") + (newFallback ? "a fallback key" : ""));
        uploadKeys(moreKeys, newFallback);
    }

    processToDeviceEvents(val.property("to_device"));

    // A day after a new fallback key, nothing should need the one before it any more
    if (caughtUp) {
        qint64 since = mDb.loadSyncState("fallback_since").toLongLong();
        if (since > 0 && QDateTime::currentMSecsSinceEpoch() - since > 24 * 3600 * 1000LL) {
            mOlm.forgetOldFallbackKey();
            mDb.saveSyncState("fallback_since", "");
        }
    }

    // Someone added or removed a device: rooms shared with them need a new key
    QStringList changedUsers =
        val.property("device_lists").property("changed").toVariant().toStringList() +
        val.property("device_lists").property("left").toVariant().toStringList();
    foreach (const QString &userId, changedUsers) {
        mDevicesKnown.remove(userId);
        mDevicesAsked.remove(userId);
        if (userId == mUserId) {
            mDb.clearOutboundMegolmSessions(); // we are in every room
            continue;
        }
        foreach (const QString &rid, mRoomMembers.keys()) {
            if (mRoomMembers.value(rid).contains(userId))
                mDb.clearOutboundMegolmSession(rid);
        }
    }

    bool listsDiffer = false; // a chat moved between the direct messages and the rooms
    foreach (const QVariant &v, val.property("account_data").property("events").toVariant().toList()) {
        if (v.toMap()["type"].toString() == "m.push_rules")
            applyPushRules(v.toMap()["content"].toMap()["global"].toMap());
        else if (v.toMap()["type"].toString() == "m.ignored_user_list")
            saveBlocked(v.toMap()["content"].toMap());
        else if (v.toMap()["type"].toString() == "m.direct")
            listsDiffer = saveDirectRooms(v.toMap()["content"].toMap()) || listsDiffer;
    }
    if (isInitialSync && !mDirectRoomsKnown) saveDirectRooms(QVariantMap()); // there are none

    QSet<QString> seen;
    foreach (const QVariant &v, mOnlyReceives ? QVariantList()
                                              : val.property("presence").property("events").toVariant().toList()) {
        const QVariantMap ev = v.toMap();
        QString userId = ev["sender"].toString();
        if (ev["type"].toString() != "m.presence" || userId.isEmpty()) continue;
        if (userId == mUserId) {
            // Changed in another app. Right after we did it here, it may still be the old one.
            QString status = cleanStatus(ev["content"].toMap()["status_msg"].toString());
            qint64 now = QDateTime::currentMSecsSinceEpoch();
            if (status.isEmpty() || status == cleanStatus(statusMessage(mUserId)) || now - mStatusSetAt < 15000) continue;
            if (mDb.loadSyncState("own_status_profile") == "1") { // that one counts
                if (now - mStatusAskedAt > 60000) fetchOwnStatus(false);
            } else {
                mDb.saveSyncState("own_status", status);
                mDb.saveSyncState("own_status_emoji", "");
                emit statusChanged(mUserId);
            }
            continue;
        }
        notePresence(userId, ev["content"].toMap());
        seen << userId;
    }
    tellPresence(seen);

    bool invitesDiffer = processInvites(val.property("rooms").property("invite"));
    if (isInitialSync) {
        mDb.saveSyncState("invites_loaded", "1");
        mDb.saveSyncState("blocked_loaded", "1");
        mDb.saveSyncState("spaces_loaded", "4");
    }
    // Answered on another device, or withdrawn
    foreach (const QVariant &v, mDb.loadInvites()) {
        QString rid = v.toMap()["roomId"].toString();
        if (val.property("rooms").property("join").property(rid).isObject() ||
            val.property("rooms").property("leave").property(rid).isObject()) {
            mDb.removeInvite(rid);
            invitesDiffer = true;
        }
    }
    if (invitesDiffer)
        emit invitesChanged();
    if (!isInitialSync)
        processLeftRooms(val.property("rooms").property("leave"));

    QScriptValue joinedRooms = val.property("rooms").property("join");
    if (!joinedRooms.isObject()) {
        log("No joined rooms in sync");
        if (!isInitialSync) {
            if (listsDiffer) emit roomListChanged();
            return;
        }
        // A new account without any. Servers leave the list out then, but the pages wait for it.
        joinedRooms = mScript.newObject();
    }

    mSpacesDiffer = false;
    QVariantList roomList;
    QStringList newRooms;
    bool loadingMembers = !mMissingMembers.isEmpty();
    QScriptValueIterator it(joinedRooms);
    while (it.hasNext()) {
        it.next();
        QString roomId        = it.name();
        QScriptValue roomData = it.value();

        QString roomName, givenName, alias;
        QMap<QString, QString> memberNames;     // user ID -> name
        const QSet<QString> membersBefore = mRoomMembers.value(roomId);

        // The room has to exist first, or the database refuses its members and
        // messages. It gets its name below.
        bool isNewRoom = mDb.saveRoom(roomId, roomId);
        if (isNewRoom && !isInitialSync) {
            log("New room: " + roomId);
            newRooms << roomId;
        }
        if (mNewRooms.remove(roomId)) isNewRoom = true; // we added it ourselves

        processRoomState(roomId,
                         roomData.property("state").property("events"),
                         givenName, alias, memberNames);

        QScriptValue tlEvents = roomData.property("timeline").property("events");
        // Recent changes, including encryption being turned on, are only here
        processRoomState(roomId, tlEvents, givenName, alias, memberNames);
        if (!isSpace(roomId))
            processTimeline(roomId, tlEvents, isInitialSync);

        QScriptValue summary = roomData.property("summary");
        int memberCount = 0;
        if (isInitialSync) {
            memberCount = summary.property("m.joined_member_count").toVariant().toInt() +
                          summary.property("m.invited_member_count").toVariant().toInt();
            saveInitialMembers(roomId, memberCount);
        }

        // After a long time offline, the server leaves out all but the newest
        if (!isInitialSync && historyLoaded(roomId) &&
            roomData.property("timeline").property("limited").toBool()) {
            log("Messages are missing in " + roomId);
            mDb.saveSyncState("history:" + roomId, "");
            if (roomId == mCurrentRoomId)
                emit historyReset(roomId);
        }

        // Later syncs only mention what changed, so without a name in them the room keeps the
        // one it has
        QString source = isInitialSync ? QString() : nameSource(roomId);
        if (source.isEmpty() && (isInitialSync || isNewRoom)) source = "none"; // everything is in it
        const QString sourceBefore = source;
        if (!givenName.isEmpty()) {
            roomName = givenName;
            source = "name";
        } else if (!givenName.isNull() && source == "name") {
            source = ""; // it was removed. The server knows whether there is an address.
        } else if (!alias.isEmpty() && (source == "none" || source == "alias")) {
            roomName = alias;
            source = "alias";
        } else if (!alias.isNull() && source == "alias") {
            source = "";
        }
        if (isInitialSync || isNewRoom || source != sourceBefore)
            listsDiffer = setNameSource(roomId, source) || listsDiffer;
        if (source.isEmpty() && !isInitialSync && (!givenName.isNull() || !alias.isNull() || !memberNames.isEmpty()))
            queueAvatarLookup(roomId);

        if (source == "none" && (isInitialSync || isNewRoom || isDirectChat(roomId))) {
            // The server suggests whom to name the room after
            QStringList names;
            if (memberCount > 1) {
                foreach (const QVariant &v, summary.property("m.heroes").toVariant().toList()) {
                    QString hero = v.toString();
                    if (hero != mUserId && !isServiceMember(roomId, hero)) names << memberNames.value(hero, hero);
                }
            }
            if (names.isEmpty()) {
                for (QMap<QString, QString>::const_iterator n = memberNames.constBegin(); n != memberNames.constEnd(); ++n)
                    if (!isServiceMember(roomId, n.key())) names << n.value();
            }
            if (!names.isEmpty())
                roomName = joinNames(names, qMax(names.size(), memberCount - 1 - serviceMembers(roomId)));
        }
        if (source == "none" && roomName.isEmpty() && !isInitialSync &&
            (!memberNames.isEmpty() || mRoomMembers.value(roomId) != membersBefore))
            roomName = nameAfterMembers(roomId);
        if (roomName.isEmpty()) roomName = roomId;

        if (!isInitialSync && !roomName.isEmpty() && roomName != roomId)
            emit roomNameUpdated(roomId, roomName);

        if (isInitialSync) {
            QVariantMap room;
            room["roomId"]      = roomId;
            room["displayName"] = roomName;
            if (!isSpace(roomId))
                roomList.append(room);
            mDb.updateRoomName(roomId, roomName);
        } else if (roomName != roomId) {
            mDb.updateRoomName(roomId, roomName);
        }

        processEphemeral(roomId, roomData.property("ephemeral"));
        readRoomData(roomId, roomData.property("account_data").property("events").toVariant().toList());
    }

    if (!isInitialSync && (!newRooms.isEmpty() || mSpacesDiffer || listsDiffer))
        emit roomListChanged();
    foreach (const QString &rid, newRooms) {
        queueAvatarLookup(rid);
        if (!isSpace(rid))
            queuePreview(rid);
    }

    if (isInitialSync) {
        log("Initial sync complete, rooms: " + QString::number(roomList.count()));
        emit roomsReceived(roomList);
        foreach (const QVariant &rv, roomList) {
            queueAvatarLookup(rv.toMap()["roomId"].toString());
            queuePreview(rv.toMap()["roomId"].toString());
        }
    }
    if (!loadingMembers)
        fetchNextMissingMembers();
}

// ---------------------------------------------------------------------------
// Device key upload
// ---------------------------------------------------------------------------

void MatrixApi::uploadKeys(bool oneTime, bool fallback)
{
    if (mAccessToken.isEmpty() || !mOlm.isInitialized()) return;

    // The next syncs may still be from before the upload
    mKeysUploadCooldown = 10;
    QVariantMap payload = mOlm.buildKeysUploadPayload();

    if (oneTime) {
        QVariantMap oneTimeKeys = mOlm.generateOneTimeKeys(50);
        payload["one_time_keys"] = oneTimeKeys;
        log("Prepared " + QString::number(oneTimeKeys.size()) + " one-time keys for upload");
    }
    QVariantMap fallbackKeys;
    if (fallback) fallbackKeys = mOlm.fallbackKey();
    if (!fallbackKeys.isEmpty()) {
        payload["fallback_keys"] = fallbackKeys;
        log("Prepared a fallback key for upload");
    }
    if (!mOlm.saveAccount()) return;

    QString json = stringifyJson(payload);
    log("Keys upload payload length: " + QString::number(json.length()));

    QNetworkRequest req = buildRequest("/_matrix/client/v3/keys/upload");
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    QNetworkReply *reply = mNam->post(req, json.toUtf8());
    reply->setProperty("fallback", !fallbackKeys.isEmpty());
    connect(reply, SIGNAL(finished()), this, SLOT(onKeysUploadReply()));
}

void MatrixApi::onKeysUploadReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();

    QByteArray data = reply->readAll();
    QString responseStr = QString::fromUtf8(data);
    log("Keys upload response: " + responseStr.left(500));

    if (reply->error() != QNetworkReply::NoError) {
        log("Keys upload failed (HTTP " + 
            reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toString() + 
            "): " + reply->errorString());
        mKeysUploadCooldown = qMin(mKeysUploadCooldown, 2); // try again soon
        return;
    }

    // Parse one_time_key_counts from response
    QVariantMap obj = parseJson(data);
    if (obj.contains("one_time_key_counts")) {
        QVariantMap counts = obj["one_time_key_counts"].toMap();
        int curve25519Count = counts.contains("signed_curve25519") 
                              ? counts["signed_curve25519"].toInt()
                              : counts["curve25519"].toInt();
        mOlm.setUploadedOneTimeKeyCount(curve25519Count);
        log("Server now has " + QString::number(curve25519Count) + " one-time keys for us");
        
        // Success! Tell Olm library we published them
        mOlm.markOneTimeKeysAsPublished();
        if (reply->property("fallback").toBool())
            mDb.saveSyncState("fallback_since", QString::number(QDateTime::currentMSecsSinceEpoch()));
    } else {
        log("WARNING: Keys upload response missing one_time_key_counts");
    }
}

// ---------------------------------------------------------------------------
// Device key query
// ---------------------------------------------------------------------------

void MatrixApi::queryDeviceKeys(const QStringList &userIds)
{
    if (mAccessToken.isEmpty() || userIds.isEmpty()) return;

    log("Querying device keys for " + QString::number(userIds.size()) + " users");

    QVariantMap deviceKeys;
    foreach (const QString &uid, userIds)
        deviceKeys[uid] = QVariantList();
    QVariantMap payload;
    payload["device_keys"] = deviceKeys;
    QString json = stringifyJson(payload);

    QNetworkRequest req = buildRequest("/_matrix/client/v3/keys/query");
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    QNetworkReply *reply = mNam->post(req, json.toUtf8());
    reply->setProperty("userIds", userIds);
    connect(reply, SIGNAL(finished()), this, SLOT(onDeviceKeysReply()));
}

void MatrixApi::onDeviceKeysReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();

    if (mAccessToken.isEmpty()) return;

    if (reply->error() != QNetworkReply::NoError) {
        log("Device key query failed: " + reply->errorString());
        foreach (const QString &userId, reply->property("userIds").toStringList())
            mDevicesAsked.remove(userId); // the next message tries again
        if (reply->property("userIds").toStringList().contains(mUserId))
            mKeyRequests.clear(); // no list, no keys
        return;
    }
    storeDeviceKeys(parseJson(reply->readAll()));
    if (reply->property("userIds").toStringList().contains(mUserId))
        mKeyRequests.clear(); // in case we were missing from the list
    const QVariantList waiting = mWaitingCallKeys;
    mWaitingCallKeys.clear();
    foreach (const QVariant &v, waiting) {
        const QVariantMap w = v.toMap();
        const QString from = w.value("sender").toString();
        bool known = false;
        foreach (const QVariant &d, mDb.loadDeviceKeys(from))
            if (d.toMap().value("curve25519Key") == w.value("senderKey")) known = true;
        if (known) noteCallKey(from, w.value("senderKey").toString(), w.value("signingKey").toString(), w.value("content").toMap());
        else if (!reply->property("userIds").toStringList().contains(from)) mWaitingCallKeys << w;
        else log("Call: ignoring a key from an unknown device");
    }
}

// ---------------------------------------------------------------------------
// Sending
//
// Every outgoing event goes through queueEvent(), which never falls back to
// plain text:
//   1. If we don't know whether the room is encrypted, ask the server.
//   2. In an encrypted room, make sure there is a current room key that has
//      been delivered to everyone's devices (prepareRoomKey() and onwards).
//   3. Encrypt and send. If any step fails, the message is not sent.
// Events wait in mWaitingEvents meanwhile, in order.
// ---------------------------------------------------------------------------

bool MatrixApi::roomEncryptionKnown(const QString &roomId) const
{
    return mEncryptedRooms.contains(roomId) || mPlainRooms.contains(roomId);
}

void MatrixApi::markRoomEncrypted(const QString &roomId)
{
    // Encryption can't be turned off again, so this is permanent
    mPlainRooms.remove(roomId);
    if (mEncryptedRooms.contains(roomId)) return;
    mEncryptedRooms.insert(roomId);
    mDb.saveSyncState("encrypted_room:" + roomId, "1");
    log("Room is encrypted: " + roomId);
    if (!mInitialSync)
        emit roomEncryptionChanged(roomId);
}

QString MatrixApi::roomEncryption(const QString &roomId)
{
    if (mEncryptedRooms.contains(roomId)) return "encrypted";
    if (mPlainRooms.contains(roomId)) return "plain";
    if (!mAccessToken.isEmpty() && !roomId.isEmpty())
        checkRoomEncryption(roomId);
    return QString();
}

// ---------------------------------------------------------------------------
// Warnings about messages
//
// A device counts as verified if its owner signed it: the account's master key
// signs the self-signing key, and that signs the device.
// ---------------------------------------------------------------------------

QString MatrixApi::messageWarning(const QString &eventId)
{
    QVariantMap origin = mDb.loadMessageOrigin(eventId);
    QString sender = origin["sender"].toString();
    if (sender.isEmpty() || sender == mUserId || isNote(origin["msgType"].toString()) ||
        !mEncryptedRooms.contains(origin["roomId"].toString())) return QString();
    if (origin["algorithm"].toString().isEmpty())
        return tr("Not encrypted");

    // The key that came with the room key, not the one the message claims
    QString key = origin["sessionKey"].toString();
    if (key.isEmpty()) return QString(); // still locked

    wantDevices(sender);
    int verified = mDb.deviceVerified(sender, key);
    if (verified == 1) return QString();
    if (verified == 0) return tr("Unverified device");
    return mDevicesKnown.contains(sender) ? tr("Unknown device") : QString();
}

void MatrixApi::queryWantedDevices()
{
    QStringList users = mDevicesWanted;
    mDevicesWanted.clear();
    queryDeviceKeys(users);
}

void MatrixApi::wantDevices(const QString &userId)
{
    if (mDevicesAsked.contains(userId)) return;
    mDevicesAsked.insert(userId);
    if (mDevicesWanted.isEmpty()) // together with others, such as the senders of more messages
        QTimer::singleShot(0, this, SLOT(queryWantedDevices()));
    mDevicesWanted << userId;
}

void MatrixApi::setLeaveOutUnverified(bool leaveOut)
{
    if (leaveOut == leaveOutUnverified()) return;
    mSettings->setValue("leaveOutUnverified", leaveOut);
    mSettings->sync();
    mDb.clearOutboundMegolmSessions(); // the next keys go to others
    emit leaveOutUnverifiedChanged();
    emit keyNotesChanged();
}

QStringList MatrixApi::inRoom(const QStringList &userIds, const QString &roomId) const
{
    const QSet<QString> members = mRoomMembers.value(roomId);
    QStringList found;
    foreach (const QString &userId, userIds)
        if (userId != mUserId && members.contains(userId)) found << userId;
    return found;
}

QVariantMap MatrixApi::keyNote(const QString &roomId)
{
    QVariantMap note;
    if (!mEncryptedRooms.contains(roomId)) return note;
    QString kind = "changed";
    QStringList people = inRoom(mDb.loadChangedIdentities(), roomId);
    if (people.isEmpty() && leaveOutUnverified()) {
        kind = "unreachable";
        people = inRoom(mDb.loadUnreachable(), roomId);
    }
    if (people.isEmpty()) return note;

    QStringList names;
    foreach (const QString &userId, people.mid(0, 10))
        names << tr("%1 (%2)").arg(memberName(roomId, userId)).arg(userId);
    if (people.size() > names.size())
        names << tr("and %1 more").arg(people.size() - names.size());
    QString who = memberName(roomId, people.first());
    int more = people.size() - 1;
    if (more > 0) who += more == 1 ? tr(" and %1 other").arg(more)
                                   : tr(" and %1 others").arg(more);
    note["kind"] = kind;
    if (kind == "changed") {
        note["title"] = tr("New signing key: %1").arg(who);
        note["text"]  = tr("The key that proves who they are has changed. Most often they reset the encryption of their account. It could also be someone pretending to be them, so if it matters, ask them in another way, such as by phone. Your messages are still sent.\n\n%1").arg(names.join("\n"));
    } else {
        note["title"] = tr("%1 can't read new messages from you").arg(who);
        note["text"]  = tr("None of their devices are verified, so this phone doesn't give them the keys. They can verify a device in their app. In the settings, under Security, you can choose to send to unverified devices as well.\n\n%1").arg(names.join("\n"));
    }
    return note;
}

void MatrixApi::dismissKeyNote(const QString &roomId, const QString &kind)
{
    if (kind == "changed") {
        foreach (const QString &userId, inRoom(mDb.loadChangedIdentities(), roomId))
            mDb.noteIdentitySeen(userId);
    } else {
        foreach (const QString &userId, inRoom(mDb.loadUnreachable(), roomId))
            mDb.noteUnreachableSeen(userId, true);
    }
    emit keyNotesChanged();
}

QString MatrixApi::deviceText(const QString &userId)
{
    if (userId.isEmpty() || userId == mUserId) return QString("");
    wantDevices(userId);
    int verified = 0, others = 0;
    foreach (const QVariant &v, mDb.loadDeviceKeys(userId)) {
        if (v.toMap()["verified"].toBool()) verified++;
        else others++;
    }
    if (verified + others == 0) return QString("");
    if (mDb.loadIdentity(userId).isEmpty())
        return others == 1 ? tr("%1 device. They haven't set up verification.").arg(others)
                           : tr("%1 devices. They haven't set up verification.").arg(others);
    QString text = verified == 1 ? tr("%1 verified device").arg(verified)
                                 : tr("%1 verified devices").arg(verified);
    if (others > 0)
        text += (leaveOutUnverified() ? tr(", %1 unverified without the keys to your new messages").arg(others)
                                      : tr(", %1 unverified").arg(others));
    return text;
}

void MatrixApi::storeDeviceKeys(const QVariantMap &obj)
{
    // Replace what we know about each user, so removed devices don't linger.
    // Users missing from the reply (their server is down) keep their old list.
    QVariantMap users = obj["device_keys"].toMap();
    QStringList leftOut;
    mDb.beginTransaction();
    for (QVariantMap::const_iterator u = users.constBegin(); u != users.constEnd(); ++u) {
        const QString userId = u.key();

        QVariantMap master      = obj["master_keys"].toMap()[userId].toMap();
        QVariantMap selfSigning = obj["self_signing_keys"].toMap()[userId].toMap();
        QVariantMap masterKeys  = master["keys"].toMap();
        QVariantMap signingKeys = selfSigning["keys"].toMap();
        QString masterKey  = masterKeys.isEmpty()  ? QString() : masterKeys.constBegin().value().toString();
        QString signingKey = signingKeys.isEmpty() ? QString() : signingKeys.constBegin().value().toString();
        bool canVerify = master["user_id"].toString() == userId &&
                         selfSigning["user_id"].toString() == userId &&
                         selfSigning["usage"].toList().contains(QString("self_signing")) &&
                         mOlm.verifySignedJson(selfSigning, userId, masterKey, masterKey);

        // The first key we see of someone is remembered. The server could show another one
        // later, or none, to pass off a device of its own as theirs.
        QString identity = userId == mUserId ? QString() : mDb.loadIdentity(userId);
        QHash<QString, QString> verifiedBefore; // device ID -> its keys
        if (userId != mUserId && canVerify && identity != masterKey) {
            if (!identity.isEmpty()) log("The signing key of " + userId + " has changed");
            mDb.saveIdentity(userId, masterKey, !identity.isEmpty());
        } else if (!canVerify && !identity.isEmpty()) {
            // Nothing new can be verified now, but what was still is
            log("No valid signing keys for " + userId + ", though there were some before");
            foreach (const QVariant &v, mDb.loadDeviceKeys(userId)) {
                const QVariantMap d = v.toMap();
                if (d.value("verified").toBool())
                    verifiedBefore[d.value("deviceId").toString()] =
                        d.value("ed25519Key").toString() + " " + d.value("curve25519Key").toString();
            }
        }
        bool anyVerified = false;

        mDb.clearDeviceKeys(userId);
        QVariantMap devices = u.value().toMap();
        for (QVariantMap::const_iterator d = devices.constBegin(); d != devices.constEnd(); ++d) {
            QVariantMap device = d.value().toMap();
            QVariantMap keys   = device["keys"].toMap();
            QString ed25519    = keys["ed25519:" + d.key()].toString();
            QString curve25519 = keys["curve25519:" + d.key()].toString();
            if (device["user_id"].toString() != userId ||
                device["device_id"].toString() != d.key() || curve25519.isEmpty() ||
                !mOlm.verifySignedJson(device, userId, d.key(), ed25519)) {
                log("Ignoring device with invalid keys: " + userId + " " + d.key());
                continue;
            }
            bool verified = canVerify &&
                            mOlm.verifySignedJson(device, userId, signingKey, signingKey);
            // Our own devices can get message keys, so this needs more than the server's word
            if (userId == mUserId)
                verified = ownDeviceTrusted(d.key(), ed25519, curve25519, masterKey, signingKey, verified);
            else if (!verified && verifiedBefore.contains(d.key()))
                verified = verifiedBefore.value(d.key()) == ed25519 + " " + curve25519;
            if (verified) anyVerified = true;
            mDb.saveDeviceKey(userId, d.key(), ed25519, curve25519, verified);

            // Tell the user once, unless it is only a stand-in made by another app
            if (userId != mUserId || verified || mOnlyReceives || d.key() == mOlm.deviceId() ||
                d.key() == curve25519 || device.value("dehydrated").toBool() || !mDb.hasTrustedKeys() ||
                mDb.loadSyncState("left_out:" + d.key()) == ed25519) continue;
            mDb.saveSyncState("left_out:" + d.key(), ed25519);
            QString name = device.value("unsigned").toMap().value("device_display_name").toString()
                                 .simplified().left(40);
            leftOut << (name.isEmpty() ? d.key() : name + " (" + d.key() + ")");
        }
        if (anyVerified && userId != mUserId)
            mDb.noteUnreachableSeen(userId, false); // so that the note comes back if it happens again
        mDevicesAsked.insert(userId);
        mDevicesKnown.insert(userId);
    }
    mDb.commitTransaction();
    if (users.contains(mUserId)) answerKeyRequests();
    if (!leftOut.isEmpty()) {
        log("Own devices that get no message keys: " + leftOut.join(", "));
        emit ownDevicesLeftOut(leftOut.join("\n"));
    }
    emit messageWarningsChanged();
    emit keyNotesChanged();
}

bool MatrixApi::handleRoomStateEvent(const QString &roomId, const QScriptValue &ev)
{
    if (!ev.property("state_key").isString()) return false;
    bool membersChanged = false;
    QString type = ev.property("type").toString();

    if (type == "m.room.encryption") {
        markRoomEncrypted(roomId);
    } else if (type == "io.element.functional_members" && ev.property("state_key").toString().isEmpty()) {
        // Bots and bridges that the room itself says aren't people in it
        QSet<QString> service;
        foreach (const QVariant &v, ev.property("content").property("service_members").toVariant().toList())
            service.insert(v.toString());
        mServiceMembers[roomId] = service;
        mDb.saveSyncState("service:" + roomId, QStringList(service.toList()).join(" "));
        if (!mInitialSync) emit roomListChanged();
    } else if (type == "m.room.member") {
        QString userId     = ev.property("state_key").toString();
        QString membership = ev.property("content").property("membership").toString();
        bool known = mRoomMembers[roomId].contains(userId);
        bool wasDirect = isDirectChat(roomId);

        bool isMember  = membership == "join" || membership == "invite";
        bool hasLeft   = membership == "leave" || membership == "ban";

        if (isMember && !known) {
            mRoomMembers[roomId].insert(userId);
            mDb.saveRoomMember(roomId, userId);
            membersChanged = true; // they need a key too
        } else if (hasLeft && known) {
            mRoomMembers[roomId].remove(userId);
            mDb.removeRoomMember(roomId, userId);
            membersChanged = true; // must not read new messages
        }

        if (isMember && saveMember(roomId, userId,
                ev.property("content").property("displayname").toVariant(),
                ev.property("content").property("avatar_url").toVariant()) && !mInitialSync)
            emit memberNameChanged(roomId, userId);

        // Keep the count up to date where we don't know everyone
        if (mMemberCounts.contains(roomId)) {
            QString before = ev.property("unsigned").property("prev_content")
                               .property("membership").toVariant().toString();
            bool wasMember = known || before == "join" || before == "invite";
            int count = mMemberCounts.value(roomId);
            if (isMember && !wasMember) count++;
            else if (hasLeft && wasMember) count--;
            if (count != mMemberCounts.value(roomId)) {
                mMemberCounts[roomId] = count;
                mDb.saveSyncState("members:" + roomId, QString::number(count));
                if (count <= 2 && !mMissingMembers.contains(roomId))
                    mMissingMembers << roomId; // applySync() gets the list
            }
        }

        if (isDirectChat(roomId) != wasDirect && !mInitialSync)
            emit roomListChanged();

        // In a one-to-one chat this may be a new profile picture, and a chat that becomes a
        // group must not keep it. During the initial sync every room is looked up afterwards
        // anyway.
        if (userId != mUserId && (otherMembers(roomId) <= 1 || wasDirect) && !mInitialSync)
            queueAvatarLookup(roomId);
    } else if (type == "m.room.avatar" && !mInitialSync) {
        queueAvatarLookup(roomId);
    } else if (type == "m.room.create" || type == "m.space.child") {
        if (handleSpaceEvent(roomId, type, ev.property("state_key").toString(),
                             ev.property("content").toVariant().toMap()))
            mSpacesDiffer = true;
    } else if (type == "m.room.tombstone" && ev.property("state_key").toString().isEmpty()) {
        handleTombstone(roomId, ev.property("sender").toString(),
                        ev.property("content").toVariant().toMap(), !mInitialSync);
    } else if (type == "m.room.pinned_events" && ev.property("state_key").toString().isEmpty()) {
        savePins(roomId, ev.property("content").toVariant().toMap());
    } else if (type == "org.matrix.msc3401.call.member") {
        noteCallMember(roomId, ev.toVariant().toMap());
        emit callMembersChanged(roomId);
    }
    return membersChanged;
}


// ---------------------------------------------------------------------------
// Our own name and picture. The usual ones are in the account's profile. The server copies
// them into every room, where they can be replaced for that room alone.
// ---------------------------------------------------------------------------

static const int LOOK_SIZE = 640; // pixels

void MatrixApi::loadProfile(const QString &roomId)
{
    if (mAccessToken.isEmpty()) return;
    QString user = QString::fromLatin1(QUrl::toPercentEncoding(mUserId));
    QNetworkReply *reply = mNam->get(buildRequest(roomId.isEmpty()
        ? "/_matrix/client/v3/profile/" + user
        : "/_matrix/client/v3/rooms/" + encodeRoomId(roomId) + "/state/m.room.member/" + user));
    reply->setProperty("roomId", roomId);
    connect(reply, SIGNAL(finished()), this, SLOT(onProfileReply()));
}

void MatrixApi::onProfileReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (mAccessToken.isEmpty()) return;
    QString roomId = reply->property("roomId").toString();
    QVariantMap obj = parseJson(reply->readAll());
    // 404: nothing was ever set
    if (reply->error() != QNetworkReply::NoError && !(roomId.isEmpty() && httpStatus(reply) == 404)) {
        log("Could not load our own profile: " + reply->errorString());
        emit profileFailed(roomId, tr("Could not load your profile: %1").arg(serverError(reply, obj)));
        return;
    }
    if (httpStatus(reply) == 404) obj.clear();
    QString name = obj["displayname"].toString();
    QString url  = cleanMediaUrl(obj["avatar_url"].toString());
    if (roomId.isEmpty()) noteOwnProfile(name, url);
    emit profileLoaded(roomId, name, url.isEmpty() ? QString("") : url + SMALL_PICTURE);
}

void MatrixApi::noteOwnProfile(const QString &name, const QString &picture)
{
    QString own = picture.isEmpty() ? QString("-") : picture;
    if (mDb.loadSyncState("own_avatar") == own && mDb.loadSyncState("own_name") == name) return;
    mDb.saveSyncState("own_avatar", own);
    mDb.saveSyncState("own_name", name);
    emit ownProfileChanged();
}

void MatrixApi::saveProfile(const QString &roomId, const QVariantMap &changes)
{
    if (mAccessToken.isEmpty()) return;
    if (mLookBusy || mLookWorker.isRunning()) {
        emit profileFailed(roomId, tr("Something is still being saved. Please try again in a moment."));
        return;
    }
    mLookBusy = true;
    mLookId++;
    mLookRoom = roomId;
    mLookChanges.clear();

    if (changes["usual"].toBool()) {
        sendLook(mNam->get(buildRequest("/_matrix/client/v3/profile/" +
                 QString::fromLatin1(QUrl::toPercentEncoding(mUserId)))), SLOT(onLookUsualReply()));
        return;
    }
    if (changes.contains("name"))
        mLookChanges["name"] = changes["name"].toString().simplified().left(100);
    QString picture = changes["picture"].toString();
    if (changes.contains("picture") && picture.isEmpty())
        mLookChanges["url"] = QString("");
    if (picture.isEmpty()) {
        applyLook();
        return;
    }
    if (picture.startsWith("file://")) picture = picture.mid(7);
    mLookPictureId = mLookId;
    connect(&mLookWorker, SIGNAL(finished()), this, SLOT(onLookPictureReady()), Qt::UniqueConnection);
    mLookWorker.setFuture(QtConcurrent::run(PhotoFile::prepare, picture,
        mCacheDir + "/look_" + QString::number(QDateTime::currentMSecsSinceEpoch()) + ".jpg",
        LOOK_SIZE, 1.0));
}

void MatrixApi::onLookPictureReady()
{
    QString path = mLookWorker.result()["path"].toString();
    if (!mLookBusy || mLookPictureId != mLookId) {
        if (!path.isEmpty()) QFile::remove(path); // another account is in use now
        return;
    }
    QFile file(path);
    QByteArray data;
    if (!path.isEmpty() && file.open(QIODevice::ReadOnly)) data = file.readAll();
    file.close();
    if (data.isEmpty()) {
        failLook(tr("This picture could not be used. Please try another one."));
        return;
    }
    // Not encrypted: everyone who sees us has to be able to load it
    QNetworkRequest req = buildRequest("/_matrix/media/v3/upload?filename=picture.jpg");
    req.setHeader(QNetworkRequest::ContentTypeHeader, "image/jpeg");
    req.setHeader(QNetworkRequest::ContentLengthHeader, QByteArray::number(data.size()));
    QNetworkReply *reply = mNam->post(req, data);
    reply->setProperty("path", path);
    sendLook(reply, SLOT(onLookUploaded()));
}

void MatrixApi::onLookUploaded()
{
    QNetworkReply *sent = qobject_cast<QNetworkReply*>(sender());
    QString path = sent ? sent->property("path").toString() : QString();
    QNetworkReply *reply = lookReply();
    if (!reply) {
        if (!path.isEmpty()) QFile::remove(path);
        return;
    }
    QVariantMap obj = parseJson(reply->readAll());
    QString url = cleanMediaUrl(obj["content_uri"].toString());
    if (reply->error() != QNetworkReply::NoError || url.isEmpty()) {
        QFile::remove(path);
        failLook(tr("Could not upload the picture: %1").arg(serverError(reply, obj)));
        return;
    }
    QFile::copy(path, mediaCachePath(url + SMALL_PICTURE)); // no need to load it again
    QFile::rename(path, mediaCachePath(url));
    mLookChanges["url"] = url;
    applyLook();
}

void MatrixApi::onLookUsualReply()
{
    QNetworkReply *reply = lookReply();
    if (!reply) return;
    QVariantMap obj = parseJson(reply->readAll());
    if (reply->error() != QNetworkReply::NoError && httpStatus(reply) != 404) {
        failLook(tr("Could not load your usual look: %1").arg(serverError(reply, obj)));
        return;
    }
    if (httpStatus(reply) == 404) obj.clear();
    mLookChanges["name"] = obj["displayname"].toString();
    mLookChanges["url"]  = cleanMediaUrl(obj["avatar_url"].toString());
    applyLook();
}

// Send what is in mLookChanges, one after the other
void MatrixApi::applyLook()
{
    QString user = QString::fromLatin1(QUrl::toPercentEncoding(mUserId));
    if (!mLookRoom.isEmpty()) {
        // What else is in our membership has to stay
        sendLook(mNam->get(buildRequest("/_matrix/client/v3/rooms/" + encodeRoomId(mLookRoom) +
                 "/state/m.room.member/" + user)), SLOT(onLookMemberReply()));
        return;
    }
    QString part = mLookChanges.contains("name") ? "name" : mLookChanges.contains("url") ? "url" : "";
    if (part.isEmpty()) {
        mLookBusy = false;
        emit profileSaved(QString(""));
        loadProfile(QString()); // for the picture above the chats
        return;
    }
    QString key = part == "name" ? "displayname" : "avatar_url";
    QVariantMap body;
    body[key] = mLookChanges.take(part).toString();
    sendLook(mNam->put(buildRequest("/_matrix/client/v3/profile/" + user + "/" + key),
                       stringifyJson(body).toUtf8()), SLOT(onLookSaved()));
}

void MatrixApi::onLookMemberReply()
{
    QNetworkReply *reply = lookReply();
    if (!reply) return;
    QByteArray data = reply->readAll();
    QVariantMap content = parseJson(data);
    if (reply->error() != QNetworkReply::NoError || content["membership"].toString() != "join") {
        failLook(tr("Could not change your look here: %1")
                 .arg(reply->error() != QNetworkReply::NoError ? roomError(reply, data)
                                                               : tr("you are not in this room.")));
        return;
    }
    if (mLookChanges.contains("name")) content["displayname"] = mLookChanges["name"].toString();
    if (mLookChanges.contains("url"))  content["avatar_url"]  = mLookChanges["url"].toString();
    // Left out rather than empty, which some servers don't accept
    if (content["displayname"].toString().isEmpty()) content.remove("displayname");
    if (content["avatar_url"].toString().isEmpty())  content.remove("avatar_url");
    mLookChanges.clear();
    sendLook(mNam->put(buildRequest("/_matrix/client/v3/rooms/" + encodeRoomId(mLookRoom) +
             "/state/m.room.member/" + QString::fromLatin1(QUrl::toPercentEncoding(mUserId))),
             stringifyJson(content).toUtf8()), SLOT(onLookSaved()));
}

void MatrixApi::onLookSaved()
{
    QNetworkReply *reply = lookReply();
    if (!reply) return;
    QByteArray data = reply->readAll();
    if (reply->error() != QNetworkReply::NoError) {
        failLook(tr("Could not save: %1").arg(mLookRoom.isEmpty() ? serverError(reply, parseJson(data))
                                                                  : roomError(reply, data)));
        return;
    }
    if (mLookRoom.isEmpty()) {
        applyLook(); // the next part
        return;
    }
    mLookBusy = false;
    emit profileSaved(mLookRoom);
}

void MatrixApi::failLook(const QString &message)
{
    log("Could not change our look: " + message);
    mLookBusy = false;
    mLookChanges.clear();
    emit profileFailed(mLookRoom, message);
}

void MatrixApi::sendLook(QNetworkReply *reply, const char *slot)
{
    reply->setProperty("lookId", mLookId);
    connect(reply, SIGNAL(finished()), this, slot);
}

QNetworkReply *MatrixApi::lookReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return 0;
    reply->deleteLater();
    return mLookBusy && reply->property("lookId").toInt() == mLookId ? reply : 0;
}

// ---------------------------------------------------------------------------
// Pinned messages. The room has one list of them, which is always replaced as a whole.
// ---------------------------------------------------------------------------

static const int MAX_PINS = 100; // that are shown

QStringList MatrixApi::pinnedIds(const QString &roomId)
{
    return mDb.loadSyncState("pinned:" + roomId).split('\n', QString::SkipEmptyParts);
}

void MatrixApi::savePins(const QString &roomId, const QVariantMap &content)
{
    QStringList ids;
    foreach (const QVariant &v, content["pinned"].toList()) {
        QString id = v.toString();
        if (id.startsWith("$") && !id.contains('\n') && !ids.contains(id)) ids << id;
    }
    while (ids.size() > MAX_PINS) ids.removeFirst(); // new ones are added at the end
    QString value = ids.join("\n");
    if (mDb.loadSyncState("pinned:" + roomId) == value) return;
    mDb.saveSyncState("pinned:" + roomId, value);
    if (!mInitialSync)
        emit pinsChanged(roomId);
}

QVariantList MatrixApi::pinnedMessages(const QString &roomId)
{
    QVariantList messages;
    foreach (const QString &id, pinnedIds(roomId)) {
        QVariantMap pin = quote(roomId, id);
        pin["eventId"]   = id;
        pin["timestamp"] = mDb.loadMessage(roomId, id).value("timestamp", 0);
        messages.prepend(pin);
    }
    return messages;
}

void MatrixApi::setPinned(const QString &roomId, const QString &eventId, bool pinned)
{
    if (mAccessToken.isEmpty() || !eventId.startsWith("$")) return;
    // Someone else may have changed the list, so start from what the server has
    QNetworkReply *reply = mNam->get(buildRequest("/_matrix/client/v3/rooms/" + encodeRoomId(roomId) +
                                                  "/state/m.room.pinned_events"));
    reply->setProperty("roomId",  roomId);
    reply->setProperty("eventId", eventId);
    reply->setProperty("pinned",  pinned);
    connect(reply, SIGNAL(finished()), this, SLOT(onPinsReply()));
}

void MatrixApi::onPinsReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (mAccessToken.isEmpty()) return;
    QString roomId  = reply->property("roomId").toString();
    QString eventId = reply->property("eventId").toString();
    bool pinned     = reply->property("pinned").toBool();

    QByteArray data = reply->readAll();
    QVariantMap content;
    if (reply->error() == QNetworkReply::NoError) {
        content = parseJson(data);
    } else if (httpStatus(reply) != 404) { // 404: nothing was ever pinned
        emit actionFailed(tr("Could not load the pinned messages: %1").arg(roomError(reply, data)));
        return;
    }
    QVariantList ids = content["pinned"].toList();
    if (ids.contains(eventId) == pinned) {
        savePins(roomId, content);
        return;
    }
    if (pinned) ids << eventId;
    else ids.removeAll(eventId);
    content["pinned"] = ids;
    QNetworkReply *put = mNam->put(buildRequest("/_matrix/client/v3/rooms/" + encodeRoomId(roomId) +
        "/state/m.room.pinned_events"), stringifyJson(content).toUtf8());
    put->setProperty("roomId",  roomId);
    put->setProperty("content", content);
    put->setProperty("pinned",  pinned);
    connect(put, SIGNAL(finished()), this, SLOT(onPinSaved()));
}

void MatrixApi::onPinSaved()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (mAccessToken.isEmpty()) return;
    QByteArray data = reply->readAll();
    if (reply->error() != QNetworkReply::NoError) {
        emit actionFailed((reply->property("pinned").toBool() ? tr("Could not pin the message: %1")
                                                              : tr("Could not unpin the message: %1"))
                          .arg(httpStatus(reply) == 403 ? tr("you are not allowed to in this room.")
                                                        : roomError(reply, data)));
        return;
    }
    savePins(reply->property("roomId").toString(), reply->property("content").toMap());
}

// ---------------------------------------------------------------------------
// Rooms that were replaced by a newer one, usually for a newer room version. Nobody can
// write in the old one any more. Stored as the ID of the new room, a line break, and the
// server of who did it, as a way to join.
// ---------------------------------------------------------------------------

void MatrixApi::handleTombstone(const QString &roomId, const QString &sender,
                                const QVariantMap &content, bool tell)
{
    QString value;
    if (!content.isEmpty()) { // it is when it was deleted
        QString newRoom = content["replacement_room"].toString();
        if (!QRegExp("![^\\s/]+").exactMatch(newRoom) || newRoom == roomId) newRoom.clear();
        value = newRoom + "\n" + sender.section(':', 1).simplified();
    }
    if (mDb.loadSyncState("replaced:" + roomId) == value) return;
    mDb.saveSyncState("replaced:" + roomId, value);
    log("Room was replaced: " + roomId);
    emit roomReplaced(roomId);
    if (tell && !value.isEmpty() && sender != mUserId && !mAllMuted && !mMutedRooms.contains(roomId) &&
        mutedUntil(roomId) == 0)
        emit messagesArrived(roomId, roomInfo(roomId)["displayName"].toString(),
                             tr("This room was replaced by a newer one"));
}

QVariantMap MatrixApi::roomReplacement(const QString &roomId)
{
    QVariantMap result;
    QString value   = mDb.loadSyncState("replaced:" + roomId);
    QString newRoom = value.section('\n', 0, 0);
    QString server  = value.section('\n', 1);
    result["replaced"] = !value.isEmpty();
    result["roomId"]   = newRoom;
    result["address"]  = newRoom.isEmpty() ? QString("")
        : "https://matrix.to/#/" + QString::fromLatin1(QUrl::toPercentEncoding(newRoom)) +
          (server.isEmpty() ? QString() : "?via=" + QString::fromLatin1(QUrl::toPercentEncoding(server)));
    return result;
}

// ---------------------------------------------------------------------------
// Spaces: rooms without messages, that list the rooms belonging to them
// ---------------------------------------------------------------------------

bool MatrixApi::markSpace(const QString &roomId)
{
    if (isSpace(roomId) || !mDb.setSpace(roomId)) return false;
    log("This is a space: " + roomId);
    mSpaces.insert(roomId);
    return true;
}

bool MatrixApi::handleSpaceEvent(const QString &roomId, const QString &type,
                                 const QString &stateKey, const QVariantMap &content)
{
    if (type == "m.room.create")
        return content["type"].toString() == "m.space" && markSpace(roomId);
    if (type != "m.space.child" || stateKey.isEmpty()) return false;

    // A room is taken out of a space by leaving out the servers to join it through
    bool present = !content["via"].toList().isEmpty();
    if (mSpaceChildren.value(roomId).contains(stateKey) == present) return false;
    if (present) mSpaceChildren[roomId].insert(stateKey);
    else mSpaceChildren[roomId].remove(stateKey);
    mDb.saveSpaceChild(roomId, stateKey, present);
    return true;
}

static bool spaceNameLess(const QVariant &a, const QVariant &b)
{
    return a.toMap()["displayName"].toString().toLower() <
           b.toMap()["displayName"].toString().toLower();
}

QVariantList MatrixApi::loadSpaces()
{
    QVariantMap unread = mDb.loadUnreadCounts();
    QVariantList spaces;
    foreach (const QString &spaceId, mSpaces) {
        int chats = 0;
        foreach (const QString &roomId, spaceRooms(spaceId).keys()) {
            if (unread.contains(roomId)) chats++;
        }
        QVariantMap space;
        space["roomId"]      = spaceId;
        space["displayName"] = roomInfo(spaceId)["displayName"];
        space["unread"]      = chats;
        spaces.append(space);
    }
    qSort(spaces.begin(), spaces.end(), spaceNameLess);
    return spaces;
}

QVariantMap MatrixApi::spaceRooms(const QString &spaceId) const
{
    QVariantMap rooms;
    QSet<QString> seen; // spaces can contain each other
    QStringList todo;
    todo << spaceId;
    while (!todo.isEmpty()) {
        QString id = todo.takeFirst();
        if (seen.contains(id)) continue;
        seen.insert(id);
        foreach (const QString &child, mSpaceChildren.value(id)) {
            if (isSpace(child)) todo << child;
            else if (mRoomMembers.contains(child)) rooms[child] = true;
        }
    }
    return rooms;
}

// Rooms from before spaces (1), replaced rooms (2), pins and unread marks (3), or
// favourites (4) were supported. Like
// fetchOldInvites(), this doesn't affect the normal sync.
void MatrixApi::fetchOldSpaces()
{
    if (mDb.loadSyncState("spaces_loaded") == "4") return;
    QString none = "{\"types\":[]}";
    QString filter = "{\"presence\":" + none + ",\"account_data\":" + none +
                     ",\"room\":{\"state\":{\"types\":[\"m.room.create\",\"m.space.child\",\"m.room.tombstone\","
                     "\"m.room.pinned_events\"]},\"ephemeral\":" + none +
                     ",\"account_data\":{\"types\":[\"m.marked_unread\",\"com.famedly.marked_unread\",\"m.tag\"]}"
                     ",\"timeline\":" + none + "}}";
    QNetworkReply *reply = mNam->get(buildRequest("/_matrix/client/v3/sync?timeout=0&set_presence=" + ownPresence() + "&filter=" +
        QString::fromLatin1(QUrl::toPercentEncoding(filter))));
    reply->setProperty("userId", mUserId);
    connect(reply, SIGNAL(finished()), this, SLOT(onOldSpacesReply()));
}

void MatrixApi::onOldSpacesReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (mAccessToken.isEmpty() || reply->property("userId").toString() != mUserId) return;
    if (reply->error() != QNetworkReply::NoError) {
        log("Could not look for spaces: " + reply->errorString()); // again at next start
        return;
    }

    QScriptValue json = mScript.globalObject().property("JSON");
    QScriptValue val  = json.property("parse").call(json, QScriptValueList()
                            << QString::fromUtf8(reply->readAll()));
    if (mScript.hasUncaughtException()) {
        mScript.clearExceptions();
        log("Could not read the list of spaces");
        return;
    }

    bool changed = false;
    mDb.beginTransaction();
    QScriptValue joined = val.property("rooms").property("join");
    if (joined.isObject()) {
        QScriptValueIterator it(joined);
        while (it.hasNext()) {
            it.next();
            QVariantList events =
                it.value().property("state").property("events").toVariant().toList() +
                it.value().property("timeline").property("events").toVariant().toList();
            foreach (const QVariant &v, events) {
                QVariantMap ev = v.toMap();
                if (ev.contains("state_key") && ev["type"].toString() == "m.room.tombstone" &&
                    ev["state_key"].toString().isEmpty())
                    handleTombstone(it.name(), ev["sender"].toString(), ev["content"].toMap(), false);
                else if (ev.contains("state_key") && ev["type"].toString() == "m.room.pinned_events" &&
                         ev["state_key"].toString().isEmpty())
                    savePins(it.name(), ev["content"].toMap());
                else if (ev.contains("state_key") &&
                    handleSpaceEvent(it.name(), ev["type"].toString(), ev["state_key"].toString(),
                                     ev["content"].toMap()))
                    changed = true;
            }
            readRoomData(it.name(), it.value().property("account_data").property("events").toVariant().toList());
        }
    }
    mDb.saveSyncState("spaces_loaded", "4");
    mDb.commitTransaction();
    log("Found " + QString::number(mSpaces.size()) + " spaces");
    if (changed)
        emit roomListChanged();
}

static const int MAX_BROWSE_PAGES = 5; // of 100 rooms each

void MatrixApi::browseSpace(const QString &spaceId)
{
    mBrowseId++;
    mBrowseSpace = spaceId;
    mBrowseRooms.clear();
    mBrowsePages = 0;
    fetchBrowsePage(QString());
}

void MatrixApi::fetchBrowsePage(const QString &from)
{
    QString endpoint = "/_matrix/client/v1/rooms/" + encodeRoomId(mBrowseSpace) +
                       "/hierarchy?limit=100";
    if (!from.isEmpty())
        endpoint += "&from=" + QString::fromLatin1(QUrl::toPercentEncoding(from));
    QNetworkReply *reply = mNam->get(buildRequest(endpoint));
    reply->setProperty("browseId", mBrowseId);
    connect(reply, SIGNAL(finished()), this, SLOT(onSpaceBrowseReply()));
}

void MatrixApi::onSpaceBrowseReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (reply->property("browseId").toInt() != mBrowseId) return; // there is a newer one

    QVariantMap obj = parseJson(reply->readAll());
    if (reply->error() != QNetworkReply::NoError) {
        finishBrowse(tr("Could not load all rooms: %1").arg(serverError(reply, obj)));
        return;
    }
    mBrowseRooms += obj["rooms"].toList();
    mBrowsePages++;
    QString next = obj["next_batch"].toString();
    if (next.isEmpty())
        finishBrowse(QString());
    else if (mBrowsePages >= MAX_BROWSE_PAGES)
        finishBrowse(tr("This space is very large, so only some of its rooms are shown."));
    else
        fetchBrowsePage(next);
}

void MatrixApi::finishBrowse(const QString &message)
{
    // Each space lists the servers through which its rooms can be joined
    QMap<QString, QStringList> via;
    foreach (const QVariant &v, mBrowseRooms) {
        foreach (const QVariant &c, v.toMap()["children_state"].toList()) {
            QVariantMap child = c.toMap();
            QString id = child["state_key"].toString();
            foreach (const QVariant &server, child["content"].toMap()["via"].toList()) {
                if (via.value(id).size() < 3 && !via.value(id).contains(server.toString()))
                    via[id] << server.toString();
            }
        }
    }

    QVariantList rooms;
    QSet<QString> seen;
    foreach (const QVariant &v, mBrowseRooms) {
        QVariantMap room = v.toMap();
        QString id = room["room_id"].toString();
        if (id.isEmpty() || id == mBrowseSpace || seen.contains(id) || mRoomMembers.contains(id))
            continue;
        seen.insert(id);

        QString address = "https://matrix.to/#/" + QString::fromLatin1(QUrl::toPercentEncoding(id));
        for (int i = 0; i < via.value(id).size(); i++)
            address += (i == 0 ? "?via=" : "&via=") +
                       QString::fromLatin1(QUrl::toPercentEncoding(via.value(id).at(i)));

        QString name = room["name"].toString();
        if (name.isEmpty()) name = room["canonical_alias"].toString();
        if (name.isEmpty()) name = tr("Unnamed room");
        // Others are listed because the server lets us in, or because anyone may
        // read them
        QString rule = room["join_rule"].toString();
        bool canJoin = (rule != "invite" && rule != "knock") || !mDb.loadInvite(id).isEmpty();

        QVariantMap r;
        r["address"] = address;
        r["name"]    = name;
        r["topic"]   = room["topic"].toString().simplified().left(200);
        r["members"] = room["num_joined_members"].toInt();
        r["space"]   = room["room_type"].toString() == "m.space";
        r["canJoin"] = canJoin;
        rooms.append(r);
    }
    mBrowseRooms.clear();
    log("Space has " + QString::number(rooms.size()) + " rooms we are not in");
    QString text = message;
    if (rooms.isEmpty() && text.isEmpty())
        text = tr("There are no other rooms that you can see in this space.");
    emit spaceBrowsed(rooms, text);
}

// ---------------------------------------------------------------------------
// Room pictures: the room's own, or the other person's in a one-to-one chat that has no name.
// Before that the room's name, if we don't know whether it has one.
// Looked up one room at a time, to keep the connection free for messages.
// ---------------------------------------------------------------------------

void MatrixApi::queueAvatarLookup(const QString &roomId)
{
    if (!mAvatarQueue.contains(roomId))
        mAvatarQueue.append(roomId);
    if (!mAvatarLookupActive)
        lookUpNextAvatar();
}

void MatrixApi::lookUpNextAvatar()
{
    mAvatarLookupActive = false;
    if (mAvatarQueue.isEmpty() || mAccessToken.isEmpty()) return;
    mAvatarLookupActive = true;

    QString roomId = mAvatarQueue.takeFirst();
    lookUpRoomState(roomId, nameSource(roomId).isEmpty() ? "m.room.name" : "m.room.avatar");
}

void MatrixApi::lookUpRoomState(const QString &roomId, const QString &type)
{
    QNetworkReply *reply = mNam->get(buildRequest(
        "/_matrix/client/v3/rooms/" + encodeRoomId(roomId) + "/state/" + type));
    reply->setProperty("roomId", roomId);
    reply->setProperty("type", type);
    if (type == "m.room.avatar") connect(reply, SIGNAL(finished()), this, SLOT(onRoomAvatarReply()));
    else connect(reply, SIGNAL(finished()), this, SLOT(onRoomNameReply()));
}

QString MatrixApi::nameSource(const QString &roomId)
{
    return mDb.loadSyncState("named:" + roomId);
}

void MatrixApi::setRoomName(const QString &roomId, const QString &name, const QString &source)
{
    QVariantMap room = mDb.loadRoom(roomId);
    if (room.isEmpty()) return; // we left it meanwhile
    bool moved = setNameSource(roomId, source);
    if (!name.isEmpty() && room["displayName"].toString() != name) {
        mDb.updateRoomName(roomId, name);
        emit roomNameUpdated(roomId, name);
    }
    if (moved) emit roomListChanged();
}

bool MatrixApi::setNameSource(const QString &roomId, const QString &source)
{
    bool wasDirect = isDirectMessage(roomId);
    mDb.saveSyncState("named:" + roomId, source);
    if (source == "name" || source == "alias") mNamedRooms.insert(roomId);
    else if (!source.isEmpty()) mNamedRooms.remove(roomId); // empty: stays as it was until we know
    return isDirectMessage(roomId) != wasDirect;
}

QString MatrixApi::joinNames(const QStringList &names, int total)
{
    if (total <= 3 && names.size() == total) return names.join(", ");
    QStringList first3 = names.mid(0, 3);
    int others = total - first3.size();
    return others == 1 ? tr("%1 and %2 other").arg(first3.join(", ")).arg(others)
                       : tr("%1 and %2 others").arg(first3.join(", ")).arg(others);
}

// Empty if we don't know everyone in it and what they are called, or nobody else is
QString MatrixApi::nameAfterMembers(const QString &roomId)
{
    if (mMemberCounts.contains(roomId)) return QString();
    QStringList names;
    foreach (const QString &userId, mRoomMembers.value(roomId)) {
        if (userId == mUserId || isServiceMember(roomId, userId)) continue;
        QString name = mDb.loadMemberName(roomId, userId);
        if (name.isNull()) return QString();
        names << (name.isEmpty() ? userId : name);
    }
    if (names.isEmpty()) return QString();
    names.sort();
    return joinNames(names, names.size());
}

void MatrixApi::onRoomNameReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (!mAvatarLookupActive) return; // logged out meanwhile

    QString roomId = reply->property("roomId").toString();
    bool isName = reply->property("type").toString() == "m.room.name";
    bool ok = reply->error() == QNetworkReply::NoError;
    if (!nameSource(roomId).isEmpty()) {
        // The sync was faster, and is newer
    } else if (ok || httpStatus(reply) == 404) {
        QString name = ok ? parseJson(reply->readAll())[isName ? "name" : "alias"].toString() : QString();
        if (name.isEmpty() && isName) {
            lookUpRoomState(roomId, "m.room.canonical_alias");
            return;
        }
        if (!name.isEmpty()) setRoomName(roomId, name, isName ? "name" : "alias");
        else setRoomName(roomId, nameAfterMembers(roomId), "none");
    } else {
        // Stays unknown, so the next start tries again
        log("Name lookup failed for " + roomId + ": " + reply->errorString());
    }
    lookUpRoomState(roomId, "m.room.avatar");
}

void MatrixApi::onRoomAvatarReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (!mAvatarLookupActive) return; // logged out meanwhile

    QString roomId = reply->property("roomId").toString();
    bool ok = reply->error() == QNetworkReply::NoError;
    QString url = ok ? parseJson(reply->readAll())["url"].toString() : QString();

    if (!url.isEmpty()) {
        setRoomAvatar(roomId, url);
    } else if (ok || httpStatus(reply) == 404) {
        QString source = nameSource(roomId);
        if (otherMembers(roomId) <= 1 && source != "name" && source != "alias") {
            QNetworkReply *members = mNam->get(roomMembersRequest(roomId));
            members->setProperty("roomId", roomId);
            connect(members, SIGNAL(finished()), this, SLOT(onAvatarMembersReply()));
            return;
        }
        setRoomAvatar(roomId, QString()); // a room without a picture
    } else {
        // Stays "not looked up", so the next start tries again
        log("Avatar lookup failed for " + roomId + ": " + reply->errorString());
    }
    lookUpNextAvatar();
}

void MatrixApi::onAvatarMembersReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (!mAvatarLookupActive) return;

    QString roomId = reply->property("roomId").toString();
    if (reply->error() == QNetworkReply::NoError) {
        QVariantMap members = parseRoomMembers(reply->readAll());
        members.remove(mUserId);
        foreach (const QString &userId, members.keys())
            if (isServiceMember(roomId, userId)) members.remove(userId);
        QString url;
        if (members.size() == 1)
            url = members.constBegin().value().toMap()["avatar_url"].toString();
        setRoomAvatar(roomId, url);
    } else {
        log("Avatar lookup failed for " + roomId + ": " + reply->errorString());
    }
    lookUpNextAvatar();
}

void MatrixApi::setRoomAvatar(const QString &roomId, const QString &avatarUrl)
{
    mDb.saveRoomAvatar(roomId, avatarUrl);
    emit avatarUpdated(roomId, avatarUrl);
}

void MatrixApi::queueEvent(const OutgoingEvent &ev)
{
    if (mPlainRooms.contains(ev.roomId) && !mEncryptedRooms.contains(ev.roomId)) {
        if (ev.type.isEmpty()) putEvent(ev, "m.room.message", ev.content);
        else putCallEvent(ev, ev.type, ev.content);
        return;
    }

    if (mEncryptedRooms.contains(ev.roomId)) {
        if (!mPreparingRooms.contains(ev.roomId) && mDb.outboundSessionUsable(ev.roomId)) {
            QVariantMap plain;
            plain["type"]    = ev.type.isEmpty() ? QString("m.room.message") : ev.type;
            plain["content"] = ev.content;
            plain["room_id"] = ev.roomId;
            QVariantMap encrypted = mOlm.encryptMegolmMessage(ev.roomId, stringifyJson(plain));
            // The server and other apps need to see what it belongs to
            if (!encrypted.isEmpty() && ev.content.contains("m.relates_to"))
                encrypted["m.relates_to"] = ev.content["m.relates_to"];
            if (encrypted.isEmpty())
                failEvent(ev, tr("The message could not be encrypted, so it was not sent."));
            else if (ev.type.isEmpty())
                putEvent(ev, "m.room.encrypted", encrypted);
            else
                putCallEvent(ev, "m.room.encrypted", encrypted);
            return;
        }
        mWaitingEvents.append(ev);
        prepareRoomKey(ev.roomId);
        return;
    }

    mWaitingEvents.append(ev);
    checkRoomEncryption(ev.roomId);
}

void MatrixApi::putEvent(const OutgoingEvent &ev, const QString &type, const QVariantMap &content)
{
    // Not with arg(): it would take the "%3A" in an encoded room ID for "%3"
    QNetworkRequest req = buildRequest("/_matrix/client/v3/rooms/" + encodeRoomId(ev.roomId) +
                                       "/send/" + type + "/" + ev.txnId);
    mSending[ev.txnId] = QString();
    mSendingEvents[ev.txnId] = ev;
    QNetworkReply *reply = mNam->put(req, stringifyJson(content).toUtf8());
    reply->setProperty("roomId",   ev.roomId);
    reply->setProperty("txnId",    ev.txnId);
    reply->setProperty("body",     ev.editTarget.isEmpty() ? storedBody(ev.content) : editBody(ev.content));
    reply->setProperty("editTarget", ev.editTarget);
    const QVariantMap written = ev.editTarget.isEmpty() ? ev.content : ev.content["m.new_content"].toMap();
    reply->setProperty("format",    written["format"]);
    reply->setProperty("formatted", written["formatted_body"]);
    reply->setProperty("relation", ev.content.value("m.relates_to"));
    reply->setProperty("info",     ev.content.value("info"));
    reply->setProperty("encrypted", type == "m.room.encrypted");
    reply->setProperty("msgType",  ev.content["msgtype"]);
    reply->setProperty("url",      ev.url);
    reply->setProperty("duration", ev.duration);
    connect(reply, SIGNAL(finished()), this, SLOT(onSendReply()));
    log("Sending " + type + " to " + ev.roomId + " tid: " + ev.txnId);
}

// The names of these problems, such as "Host not found", say little to most people
QString MatrixApi::offlineError(QNetworkReply *reply)
{
    if (httpStatus(reply) > 0) return QString(); // the server did answer
    switch (reply->error()) {
    case QNetworkReply::HostNotFoundError:
    case QNetworkReply::TimeoutError:
    case QNetworkReply::RemoteHostClosedError:
    case QNetworkReply::TemporaryNetworkFailureError:
    case QNetworkReply::UnknownNetworkError:
    case QNetworkReply::OperationCanceledError: // by renewConnections()
        log("No connection: " + reply->errorString());
        return tr("No connection. Please try again when you are online.");
    default:
        return QString();
    }
}

void MatrixApi::failEvent(const OutgoingEvent &ev, const QString &msg)
{
    log("Not sent, tid " + ev.txnId + ": " + msg);
    if (!ev.type.isEmpty()) {
        emit callEventFailed(ev.type);
        return;
    }
    keepFailed(ev);
    setError(msg);
    emit messageFailed(ev.roomId, ev.txnId, msg);
}

// Edits aren't kept, as the message that they are for is there to be edited again
void MatrixApi::keepFailed(const OutgoingEvent &ev)
{
    if (ev.txnId.isEmpty() || !ev.type.isEmpty() || !ev.editTarget.isEmpty()) return;
    FailedSend failed;
    failed.event = ev;
    failed.event.tries = 0;
    failed.time  = QDateTime::currentMSecsSinceEpoch();
    mFailed[ev.txnId] = failed;
}

bool MatrixApi::sendAgain(const QString &txnId)
{
    if (mAccessToken.isEmpty() || !mFailed.contains(txnId)) return false;
    const FailedSend failed = mFailed.take(txnId);
    log("Trying again, tid " + txnId);
    if (!failed.isUpload) {
        queueEvent(failed.event);
        return true;
    }
    const WaitingUpload &up = failed.upload;
    if (!failed.mentions.isEmpty()) mMentionsOut[txnId] = failed.mentions;
    // The preview of a video once more, if that is what didn't work
    if (mPreviewInfos.value(txnId).isEmpty()) mPreviewInfos.remove(txnId);
    if (up.voice)
        sendVoiceMessage(up.roomId, up.path, up.duration, txnId, up.waveform, up.replyTo, up.threadRoot);
    else
        uploadFile(up.roomId, up.path, txnId, up.replyTo, up.threadRoot, up.kind, up.preview, failed.caption);
    return true;
}

void MatrixApi::forgetFailed(const QString &txnId)
{
    mFailed.remove(txnId);
    mPreviewInfos.remove(txnId);
}

static bool failedEarlier(const QVariant &a, const QVariant &b)
{
    return a.toMap()["timestamp"].toLongLong() < b.toMap()["timestamp"].toLongLong();
}

QVariantList MatrixApi::failedMessages(const QString &roomId) const
{
    QVariantList messages;
    for (QMap<QString, FailedSend>::const_iterator it = mFailed.constBegin(); it != mFailed.constEnd(); ++it) {
        const FailedSend &failed = it.value();
        const OutgoingEvent &ev  = failed.event;
        const WaitingUpload &up  = failed.upload;
        if ((failed.isUpload ? up.roomId : ev.roomId) != roomId) continue;
        QVariantMap m;
        m["txnId"]     = it.key();
        m["sender"]    = mUserId;
        m["timestamp"] = failed.time;
        if (failed.isUpload) {
            QString path = up.path.startsWith("file://") ? up.path.mid(7) : up.path;
            m["msgType"]    = up.voice ? QString("m.audio") : up.kind.isEmpty() ? QString("m.image") : up.kind;
            m["body"]       = QFileInfo(path).fileName() + (failed.caption.isEmpty() ? QString() : "\n" + failed.caption);
            m["url"]        = "file://" + path;
            m["duration"]   = up.duration;
            m["replyTo"]    = up.replyTo;
            m["threadRoot"] = up.threadRoot;
            if (!up.preview.isEmpty()) m["previewPath"] = "file://" + up.preview;
        } else {
            m["msgType"]  = ev.content["msgtype"];
            m["body"]     = storedBody(ev.content);
            m["url"]      = ev.url;
            m["duration"] = ev.duration;
            // As in saveRelation()
            const QVariantMap relation = ev.content["m.relates_to"].toMap();
            bool inThread = relation["rel_type"].toString() == "m.thread";
            if (inThread) m["threadRoot"] = relation["event_id"];
            if (!inThread || !relation["is_falling_back"].toBool())
                m["replyTo"] = relation["m.in_reply_to"].toMap().value("event_id").toString();
        }
        messages << m;
    }
    qStableSort(messages.begin(), messages.end(), failedEarlier);
    return messages;
}

void MatrixApi::flushWaiting(const QString &roomId)
{
    QList<OutgoingEvent> events, otherEvents;
    foreach (const OutgoingEvent &ev, mWaitingEvents)
        (ev.roomId == roomId ? events : otherEvents).append(ev);
    mWaitingEvents = otherEvents;

    QList<WaitingUpload> uploads, otherUploads;
    foreach (const WaitingUpload &up, mWaitingUploads)
        (up.roomId == roomId ? uploads : otherUploads).append(up);
    mWaitingUploads = otherUploads;

    foreach (const OutgoingEvent &ev, events)
        queueEvent(ev);
    foreach (const WaitingUpload &up, uploads) {
        if (up.voice)
            sendVoiceMessage(up.roomId, up.path, up.duration, up.txnId, up.waveform,
                             up.replyTo, up.threadRoot);
        else
            uploadFile(up.roomId, up.path, up.txnId, up.replyTo, up.threadRoot, up.kind, up.preview);
    }
}

void MatrixApi::failWaiting(const QString &roomId, const QString &msg)
{
    mPreparingRooms.remove(roomId);
    for (int i = mWaitingEvents.size() - 1; i >= 0; i--) {
        if (mWaitingEvents.at(i).roomId == roomId)
            failEvent(mWaitingEvents.takeAt(i), msg);
    }
    for (int i = mWaitingUploads.size() - 1; i >= 0; i--) {
        if (mWaitingUploads.at(i).roomId == roomId)
            failUpload(roomId, mWaitingUploads.takeAt(i).txnId, msg);
    }
}

// --- Is the room encrypted? ---

void MatrixApi::checkRoomEncryption(const QString &roomId)
{
    if (mEncryptionChecks.contains(roomId)) return;
    mEncryptionChecks.insert(roomId);
    log("Checking whether room is encrypted: " + roomId);
    QNetworkReply *reply = mNam->get(buildRequest(
        "/_matrix/client/v3/rooms/" + encodeRoomId(roomId) + "/state/m.room.encryption"));
    reply->setProperty("roomId", roomId);
    connect(reply, SIGNAL(finished()), this, SLOT(onRoomEncryptionReply()));
}

void MatrixApi::onRoomEncryptionReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    QString roomId = reply->property("roomId").toString();
    if (!mEncryptionChecks.remove(roomId)) return; // logged out meanwhile

    QVariantMap obj = parseJson(reply->readAll());
    if (reply->error() == QNetworkReply::NoError) {
        markRoomEncrypted(roomId);
    } else if (httpStatus(reply) == 404 && obj["errcode"].toString() == "M_NOT_FOUND") {
        // The only answer that means "not encrypted"
        if (!mEncryptedRooms.contains(roomId))
            mPlainRooms.insert(roomId);
        emit roomEncryptionChanged(roomId);
    } else if (!mEncryptedRooms.contains(roomId)) {
        QString offline = offlineError(reply);
        failWaiting(roomId, !offline.isEmpty() ? offline : tr("Could not check whether this room is encrypted, so nothing was sent: %1")
                            .arg(reply->errorString()));
        return;
    }
    flushWaiting(roomId);
}

// --- Creating and sharing a room key ---

void MatrixApi::prepareRoomKey(const QString &roomId)
{
    if (mPreparingRooms.contains(roomId)) return;
    if (!mOlm.isInitialized()) {
        failWaiting(roomId, tr("Encryption is not set up on this device, so the message was not sent."));
        return;
    }
    mPreparingRooms.insert(roomId);
    log("Preparing room key for " + roomId);

    QNetworkReply *reply = mNam->get(roomMembersRequest(roomId));
    reply->setProperty("roomId", roomId);
    connect(reply, SIGNAL(finished()), this, SLOT(onRoomMembersReply()));
}

void MatrixApi::setRoomMembers(const QString &roomId, const QStringList &members)
{
    mRoomMembers[roomId] = members.toSet();
    mMemberCounts.remove(roomId); // now we know everyone
    mDb.beginTransaction();
    mDb.saveSyncState("members:" + roomId, "");
    mDb.clearRoomMembers(roomId);
    foreach (const QString &uid, members)
        mDb.saveRoomMember(roomId, uid);
    mDb.commitTransaction();
}

// Everyone who has joined or been invited. Invited people need the room keys too,
// to read what was written before they accepted.
QNetworkRequest MatrixApi::roomMembersRequest(const QString &roomId)
{
    return buildRequest("/_matrix/client/v3/rooms/" + encodeRoomId(roomId) +
                        "/members?not_membership=leave");
}

// Returns user ID -> membership event content
QVariantMap MatrixApi::parseRoomMembers(const QByteArray &data)
{
    QVariantMap members;
    foreach (const QVariant &v, parseJson(data)["chunk"].toList()) {
        QVariantMap event   = v.toMap();
        QVariantMap content = event["content"].toMap();
        QString membership  = content["membership"].toString();
        if (membership == "join" || membership == "invite")
            members[event["state_key"].toString()] = content;
    }
    return members;
}

void MatrixApi::fetchNextMissingMembers()
{
    if (mMissingMembers.isEmpty() || mAccessToken.isEmpty()) return;
    QString roomId = mMissingMembers.first();
    QNetworkReply *reply = mNam->get(roomMembersRequest(roomId));
    reply->setProperty("roomId", roomId);
    connect(reply, SIGNAL(finished()), this, SLOT(onMissingMembersReply()));
}

void MatrixApi::onMissingMembersReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    QString roomId = reply->property("roomId").toString();
    if (mMissingMembers.isEmpty() || mMissingMembers.first() != roomId) return; // logged out
    mMissingMembers.removeFirst();

    QStringList members = parseRoomMembers(reply->readAll()).keys();
    if (reply->error() == QNetworkReply::NoError && !members.isEmpty())
        setRoomMembers(roomId, members);
    else
        log("Could not load members of " + roomId + ": " + reply->errorString());

    // Sort the lists once at the end, rather than moving rooms about one by one
    if (mMissingMembers.isEmpty())
        emit roomListChanged();
    else
        fetchNextMissingMembers();
}

void MatrixApi::onRoomMembersReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    QString roomId = reply->property("roomId").toString();
    if (!mPreparingRooms.contains(roomId)) return;

    QByteArray data = reply->readAll();
    QStringList members = parseRoomMembers(data).keys();
    if (reply->error() != QNetworkReply::NoError || members.isEmpty()) {
        QString offline = offlineError(reply);
        failWaiting(roomId, !offline.isEmpty() ? offline : tr("Could not load the room's members, so the message was not sent: %1")
                            .arg(roomError(reply, data)));
        return;
    }

    bool wasDirect = isDirectChat(roomId);
    setRoomMembers(roomId, members);
    if (isDirectChat(roomId) != wasDirect)
        emit roomListChanged();
    QVariantMap users;
    foreach (const QString &uid, members)
        users[uid] = QVariantList(); // all devices

    QVariantMap payload;
    payload["device_keys"] = users;
    QNetworkReply *query = mNam->post(buildRequest("/_matrix/client/v3/keys/query"),
                                      stringifyJson(payload).toUtf8());
    query->setProperty("roomId", roomId);
    connect(query, SIGNAL(finished()), this, SLOT(onRoomDevicesReply()));
}

void MatrixApi::onRoomDevicesReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    QString roomId = reply->property("roomId").toString();
    if (!mPreparingRooms.contains(roomId)) return;

    if (reply->error() != QNetworkReply::NoError) {
        QString offline = offlineError(reply);
        failWaiting(roomId, !offline.isEmpty() ? offline : tr("Could not load encryption keys, so the message was not sent: %1")
                            .arg(reply->errorString()));
        return;
    }

    storeDeviceKeys(parseJson(reply->readAll()));

    // Claim one-time keys for devices we have never talked to
    QVariantMap claims = keyClaims(roomDevices(roomId));
    if (claims.isEmpty()) {
        shareRoomKey(roomId, QVariantMap());
        return;
    }

    QVariantMap payload;
    payload["one_time_keys"] = claims;
    QNetworkReply *claim = mNam->post(buildRequest("/_matrix/client/v3/keys/claim"),
                                      stringifyJson(payload).toUtf8());
    claim->setProperty("roomId", roomId);
    connect(claim, SIGNAL(finished()), this, SLOT(onRoomKeyClaimReply()));
}

QVariantMap MatrixApi::keyClaims(const QVariantList &devices)
{
    QVariantMap claims;
    foreach (const QVariant &v, devices) {
        QVariantMap d = v.toMap();
        if (!mDb.loadOlmSessions(d["curve25519Key"].toString()).isEmpty()) continue;
        QVariantMap userClaim = claims[d["userId"].toString()].toMap();
        userClaim[d["deviceId"].toString()] = QString("signed_curve25519");
        claims[d["userId"].toString()] = userClaim;
    }
    return claims;
}

void MatrixApi::onRoomKeyClaimReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    QString roomId = reply->property("roomId").toString();
    if (!mPreparingRooms.contains(roomId)) return;

    if (reply->error() != QNetworkReply::NoError) {
        QString offline = offlineError(reply);
        failWaiting(roomId, !offline.isEmpty() ? offline : tr("Could not set up encryption, so the message was not sent: %1")
                            .arg(reply->errorString()));
        return;
    }
    shareRoomKey(roomId, parseJson(reply->readAll())["one_time_keys"].toMap());
}

// Every device in the room that needs the key: all members', including our own
// other devices, but not this one. Once something of our account was proven on this
// phone, our own have to match it, as the server could add a device. Before that we
// can't tell, and leaving out all of them would lock the user out.
QVariantList MatrixApi::roomDevices(const QString &roomId, bool leftOut)
{
    return devicesOf(mRoomMembers.value(roomId).toList(), leftOut);
}

QVariantList MatrixApi::devicesOf(const QStringList &userIds, bool leftOut)
{
    QVariantList devices;
    bool onlyTrusted = mDb.hasTrustedKeys();
    // Those who never set up verification have nothing but unverified devices
    QSet<QString> verifying;
    if (leaveOutUnverified()) verifying = mDb.loadIdentityUsers().toSet();
    foreach (const QString &userId, userIds) {
        foreach (const QVariant &v, mDb.loadDeviceKeys(userId)) {
            QVariantMap d = v.toMap();
            if (d["curve25519Key"].toString() == mOlm.curve25519Key()) continue;
            if (userId == mUserId && d["deviceId"].toString() == mOlm.deviceId()) continue;
            if (userId == mUserId && onlyTrusted && !d["verified"].toBool()) continue;
            bool out = userId != mUserId && verifying.contains(userId) && !d["verified"].toBool();
            if (out != leftOut) continue;
            d["userId"] = userId;
            devices.append(d);
        }
    }
    return devices;
}

QVariantMap MatrixApi::encryptFor(const QVariantMap &device, const QString &type, const QVariantMap &content, const QVariantMap &oneTimeKeys)
{
    const QString userId = device["userId"].toString(), deviceId = device["deviceId"].toString();
    const QString ed25519 = device["ed25519Key"].toString(), curve25519 = device["curve25519Key"].toString();
    QString otk;
    if (mDb.loadOlmSessions(curve25519).isEmpty()) {
        // { "signed_curve25519:AAAA": { key, signatures } }
        const QVariantMap claimed = oneTimeKeys[userId].toMap()[deviceId].toMap();
        foreach (const QVariant &k, claimed) {
            QVariantMap signedKey = k.toMap();
            if (mOlm.verifySignedJson(signedKey, userId, deviceId, ed25519))
                otk = signedKey["key"].toString();
        }
        if (otk.isEmpty()) {
            log("No one-time key for " + userId + " " + deviceId);
            return QVariantMap();
        }
    }

    // Receivers reject it unless the payload names both ends
    QVariantMap recipientKeys, ourKeys, payload;
    recipientKeys["ed25519"]  = ed25519;
    ourKeys["ed25519"]        = mOlm.ed25519Key();
    payload["type"]           = type;
    payload["content"]        = content;
    payload["sender"]         = mUserId;
    payload["sender_device"]  = mOlm.deviceId();
    payload["keys"]           = ourKeys;
    payload["recipient"]      = userId;
    payload["recipient_keys"] = recipientKeys;
    return mOlm.encryptOlmMessage(curve25519, otk, stringifyJson(payload));
}

void MatrixApi::shareRoomKey(const QString &roomId, const QVariantMap &oneTimeKeys)
{
    QString sessionKey = mOlm.createOutboundMegolmSession(roomId);
    QString sessionId  = mOlm.outboundSessionId(roomId);
    if (sessionKey.isEmpty() || sessionId.isEmpty()) {
        failWaiting(roomId, tr("Could not create an encryption key, so the message was not sent."));
        return;
    }

    QVariantMap content;
    content["algorithm"]   = QString("m.megolm.v1.aes-sha2");
    content["room_id"]     = roomId;
    content["session_id"]  = sessionId;
    content["session_key"] = sessionKey;

    QVariantMap messages;
    int shared = 0, skipped = 0;
    mDb.beginTransaction();
    foreach (const QVariant &v, roomDevices(roomId)) {
        QVariantMap d      = v.toMap();
        QString userId     = d["userId"].toString();
        QString deviceId   = d["deviceId"].toString();
        QVariantMap encrypted = encryptFor(d, "m.room_key", content, oneTimeKeys);
        if (encrypted.isEmpty()) {
            skipped++;
            continue;
        }
        QVariantMap userMessages = messages[userId].toMap();
        userMessages[deviceId] = encrypted;
        messages[userId] = userMessages;
        shared++;
    }
    mDb.commitTransaction();
    log("Sharing room key with " + QString::number(shared) + " devices, " +
        QString::number(skipped) + " skipped");

    QVariantMap body;
    body["messages"] = messages;
    QNetworkReply *reply = mNam->put(
        buildRequest("/_matrix/client/v3/sendToDevice/m.room.encrypted/key" +
                     QString::number(QDateTime::currentMSecsSinceEpoch()) + "." +
                     QString::number(++mToDeviceCounter)),
        stringifyJson(body).toUtf8());
    reply->setProperty("roomId", roomId);
    reply->setProperty("sessionId", sessionId);
    connect(reply, SIGNAL(finished()), this, SLOT(onRoomKeySharedReply()));
    tellLeftOut(roomId, sessionId);
}

// So that their app can say why it can't read our messages. This isn't encrypted, and has
// nothing that the server doesn't know.
void MatrixApi::tellLeftOut(const QString &roomId, const QString &sessionId)
{
    QVariantMap content;
    content["algorithm"]  = QString("m.megolm.v1.aes-sha2");
    content["room_id"]    = roomId;
    content["session_id"] = sessionId;
    content["sender_key"] = mOlm.curve25519Key();
    content["code"]       = QString("m.unverified");
    content["reason"]     = QString("This device is not verified");
    QVariantMap messages;
    int count = 0;
    foreach (const QVariant &v, roomDevices(roomId, true)) {
        const QVariantMap d = v.toMap();
        QVariantMap userMessages = messages[d.value("userId").toString()].toMap();
        userMessages[d.value("deviceId").toString()] = content;
        messages[d.value("userId").toString()] = userMessages;
        count++;
    }
    if (count == 0) return;
    log(QString::number(count) + " unverified devices don't get the room key");
    QVariantMap body;
    body["messages"] = messages;
    QNetworkReply *reply = mNam->put(
        buildRequest("/_matrix/client/v3/sendToDevice/m.room_key.withheld/no" +
                     QString::number(QDateTime::currentMSecsSinceEpoch()) + "." +
                     QString::number(++mToDeviceCounter)),
        stringifyJson(body).toUtf8());
    connect(reply, SIGNAL(finished()), reply, SLOT(deleteLater()));
}

void MatrixApi::onRoomKeySharedReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    QString roomId = reply->property("roomId").toString();
    if (!mPreparingRooms.contains(roomId)) return;

    if (reply->error() != QNetworkReply::NoError) {
        mDb.clearOutboundMegolmSession(roomId);
        QString offline = offlineError(reply);
        failWaiting(roomId, !offline.isEmpty() ? offline : tr("Could not share the encryption key, so the message was not sent: %1")
                            .arg(reply->errorString()));
        return;
    }
    mDb.markOutboundSessionShared(roomId, reply->property("sessionId").toString());
    backUpSoon(20000); // for reading our own messages
    mPreparingRooms.remove(roomId);
    flushWaiting(roomId);
}

// ---------------------------------------------------------------------------
// Messages (manual fetch)
// ---------------------------------------------------------------------------

QVariantList MatrixApi::loadRooms()
{
    QVariantList rooms;
    QMap<QString, QString> drafts = mDb.loadSyncStates("draft:");
    // What the list shows of each room, as asking for every room takes long
    QMap<QString, QString> unread = mDb.loadSyncStates("unread:"), marked = mDb.loadSyncStates("marked:"),
                           tags = mDb.loadSyncStates("tag:"), mutes = mDb.loadSyncStates("mute:");
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    foreach (const QVariant &v, mDb.loadRooms()) {
        QVariantMap room = v.toMap();
        QString roomId = room["roomId"].toString();
        if (isSpace(roomId)) continue;
        if (drafts.contains(roomId)) room["draft"] = draftText(drafts[roomId]);
        room["unread"] = unread.value(roomId).toInt();
        room["marked"] = marked.value(roomId) == "1";
        room["tag"]    = tags.value(roomId, QString(""));
        room["muted"]  = mutes.value(roomId).toLongLong() > now || notificationMode(roomId) == "none";
        rooms.append(room);
    }
    return rooms;
}

QString MatrixApi::draftText(const QString &value)
{
    return value.isEmpty() ? QString() : parseJson(value.toUtf8())["text"].toString();
}

// Next to the chats, a thread has a draft of its own
static QString draftKey(const QString &roomId, const QString &threadRoot)
{
    return "draft:" + roomId + (threadRoot.isEmpty() ? QString() : " " + threadRoot);
}

QVariantMap MatrixApi::loadDraft(const QString &roomId, const QString &threadRoot)
{
    QString value = mDb.loadSyncState(draftKey(roomId, threadRoot));
    return value.isEmpty() ? QVariantMap() : parseJson(value.toUtf8());
}

void MatrixApi::saveDraft(const QString &roomId, const QString &threadRoot, const QString &text,
                          const QString &replyTo, const QVariantList &mentions)
{
    if (mAccessToken.isEmpty() || roomId.isEmpty()) return;
    QString key = draftKey(roomId, threadRoot), before = mDb.loadSyncState(key);
    if (text.trimmed().isEmpty()) {
        if (before.isEmpty()) return;
        mDb.removeSyncState(key);
    } else {
        if (mDb.loadRoom(roomId).isEmpty()) return; // left meanwhile
        QVariantMap draft;
        draft["text"] = text;
        if (!replyTo.isEmpty())  draft["replyTo"]  = replyTo;
        if (!mentions.isEmpty()) draft["mentions"] = mentions;
        QString value = stringifyJson(draft);
        if (value == before) return;
        mDb.saveSyncState(key, value);
    }
    if (threadRoot.isEmpty()) emit draftChanged(roomId);
}

QVariantList MatrixApi::getMessages(const QString &roomId)
{
    mCurrentRoomId = roomId;
    QVariantList msgs = mDb.loadMessages(roomId, 50, 0);
    log("getMessages(" + roomId + ") returned " + QString::number(msgs.size()) +
        " mCurrentRoomId=" + mCurrentRoomId);
    return msgs;
}

bool MatrixApi::isGroupChat(const QString &roomId) const
{
    return otherMembers(roomId) > 1;
}

bool MatrixApi::isDirectChat(const QString &roomId) const
{
    return otherMembers(roomId) == 1 && !isSpace(roomId);
}

bool MatrixApi::isDirectMessage(const QString &roomId) const
{
    return isDirectChat(roomId) &&
           (!mDirectRoomsKnown || mDirectRooms.contains(roomId) || !mNamedRooms.contains(roomId));
}

// Beeper's bridges have a bot in every chat (@whatsappbot:beeper.local) next to the one person
// we talk to. It isn't someone in the chat, so the chat isn't a group because of it.
bool MatrixApi::isServiceMember(const QString &roomId, const QString &userId) const
{
    if (mServiceMembers.value(roomId).contains(userId)) return true;
    static const QRegExp bot("^@[a-z0-9]+bot:beeper\\.(local|com)$");
    return bot.exactMatch(userId);
}

int MatrixApi::serviceMembers(const QString &roomId) const
{
    int count = 0;
    foreach (const QString &userId, mRoomMembers.value(roomId))
        if (userId != mUserId && isServiceMember(roomId, userId)) count++;
    return count;
}

int MatrixApi::otherMembers(const QString &roomId) const
{
    const QSet<QString> members = mRoomMembers.value(roomId);
    const int service = serviceMembers(roomId);
    int known = members.size() - (members.contains(mUserId) ? 1 : 0) - service;
    return qMax(known, mMemberCounts.value(roomId) - 1 - service);
}

// ---------------------------------------------------------------------------
// Starting and joining chats
// ---------------------------------------------------------------------------

// "https://matrix.to/#/%23room:example.org?via=example.org" -> "#room:example.org"
// and the servers to join through. Anything else is only trimmed.
static QString parseMatrixLink(const QString &input, QStringList &via)
{
    QString text = input.trimmed();
    int hash = text.indexOf("matrix.to/#/");
    if (hash < 0) return text;
    text = text.mid(hash + 12);

    int query = text.indexOf('?');
    if (query >= 0) {
        foreach (const QString &part, text.mid(query + 1).split('&')) {
            if (part.startsWith("via="))
                via << QUrl::fromPercentEncoding(part.mid(4).toUtf8());
        }
        text = text.left(query);
    }
    // A link to a message has its ID after another slash
    return QUrl::fromPercentEncoding(text.section('/', 0, 0).toUtf8());
}

QString MatrixApi::ownServer() const
{
    return mUserId.mid(mUserId.indexOf(':') + 1);
}

QVariantMap MatrixApi::linkTarget(const QUrl &link)
{
    QVariantMap target;
    QString text = QString::fromLatin1(link.toEncoded()), id, event;
    QStringList via;
    if (link.scheme().toLower() == "matrix") {
        // matrix:r/room:example.org/e/event?via=example.org
        QStringList parts = text.mid(7).section('?', 0, 0).split('/');
        QString kind = parts.value(0);
        QString sigil = kind == "u" ? "@" : kind == "r" ? "#" : kind == "roomid" ? "!" : "";
        if (sigil.isEmpty()) return target;
        id = sigil + QUrl::fromPercentEncoding(parts.value(1).toLatin1());
        if (parts.value(2) == "e") event = "$" + QUrl::fromPercentEncoding(parts.value(3).toLatin1());
        QString query = text.section('?', 1);
        text = "https://matrix.to/#/" + QString::fromLatin1(QUrl::toPercentEncoding(id)) +
               (query.isEmpty() ? QString() : "?" + query);
    } else if (link.host().toLower() == "matrix.to") {
        id    = parseMatrixLink(text, via);
        event = QUrl::fromPercentEncoding(text.section("/#/", 1).section('?', 0, 0)
                                              .section('/', 1, 1).toLatin1());
    } else {
        return target;
    }

    bool user = QRegExp("@[^:\\s]+:[^\\s/]+").exactMatch(id);
    bool room = QRegExp("#[^:\\s]+:[^\\s/]+|![^\\s/]+").exactMatch(id);
    if (!user && !room) return target;
    target["kind"]    = user ? QString("user") : QString("room");
    target["id"]      = id;
    target["event"]   = event.startsWith("$") ? event : QString("");
    target["address"] = text;
    target["known"]   = room && !roomInfo(id).isEmpty();
    return target;
}

// ---------------------------------------------------------------------------
// Mentions
// ---------------------------------------------------------------------------

QVariantList MatrixApi::mentionCandidates(const QString &roomId, const QString &typed)
{
    qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (mMentionRoom != roomId) {
        mMentionRoom = roomId;
        mMentionPeople.clear();
        mMentionAsked = 0;
    }
    // Someone may have joined, or the last time didn't work
    if (!mAccessToken.isEmpty() && now - mMentionAsked > (mMentionPeople.isEmpty() ? 30000 : 600000)) {
        mMentionAsked = now;
        QNetworkReply *reply = mNam->get(roomMembersRequest(roomId));
        reply->setProperty("roomId", roomId);
        connect(reply, SIGNAL(finished()), this, SLOT(onMentionMembersReply()));
    }

    static const int MAX = 3; // there is little space above the keyboard
    QVariantList first, others;
    foreach (const QVariant &v, mMentionPeople) {
        const QVariantMap person = v.toMap();
        QString name = person["name"].toString();
        if (name.startsWith(typed, Qt::CaseInsensitive) ||
            person["userId"].toString().startsWith("@" + typed, Qt::CaseInsensitive))
            first << v;
        else if (name.contains(" " + typed, Qt::CaseInsensitive))
            others << v;
        if (first.size() == MAX) break;
    }
    return (first + others).mid(0, MAX);
}

static bool mentionLess(const QVariant &a, const QVariant &b)
{
    return a.toMap()["name"].toString().toLower() < b.toMap()["name"].toString().toLower();
}

void MatrixApi::onMentionMembersReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    QString roomId = reply->property("roomId").toString();
    if (roomId != mMentionRoom) return;
    if (reply->error() != QNetworkReply::NoError) {
        log("Could not load whom to mention: " + reply->errorString());
        return;
    }
    const QVariantMap members = parseRoomMembers(reply->readAll());
    mMentionPeople.clear();
    foreach (const QString &userId, members.keys()) {
        if (userId == mUserId) continue;
        QString name = cleanName(members[userId].toMap()["displayname"].toString());
        QVariantMap person;
        person["userId"] = userId;
        person["name"]   = name.isEmpty() || !showDisplayNames() ? Pin::shownName(userId) : name;
        mMentionPeople << person;
    }
    qSort(mMentionPeople.begin(), mMentionPeople.end(), mentionLess);
    emit mentionsLoaded(roomId);
}

void MatrixApi::setMentions(const QString &txnId, const QVariantList &people, const QString &html)
{
    if (people.isEmpty() && html.isEmpty()) return;
    QVariantMap about;
    about["people"] = people;
    about["html"]   = html;
    mMentionsOut[txnId] = about;
}

static QString toHtml(QString text)
{
    return text.replace('&', "&amp;").replace('<', "&lt;").replace('>', "&gt;")
               .replace('"', "&quot;").replace('\n', "<br>");
}

// Say whom a message mentions, and make links of their names for other apps. It also says
// so if it is nobody, as they would look for names in the text otherwise.
void MatrixApi::addMentions(QVariantMap &content, const QString &txnId)
{
    const QVariantMap about = mMentionsOut.take(txnId);
    const QVariantList people = about["people"].toList();
    QStringList ids = content.value("m.mentions").toMap().value("user_ids").toStringList();
    QString body = content.value("body").toString();
    // Without a caption, the body of a file is its name
    bool written = content.value("msgtype").toString() == "m.text" ||
                   (content.contains("filename") && content.value("filename").toString() != body);

    QString source = about["html"].toString(), html;
    bool rich = !source.isEmpty();
    if (!rich) source = toHtml(body);
    int done = 0;
    QRegExp address("@[^\\s:@<>\"&;]+:[A-Za-z0-9](?:[A-Za-z0-9.-]*[A-Za-z0-9])?(?::\\d+)?");
    for (int at = 0; written && at < source.size(); at++) {
        if (source.at(at) == '<') {
            // Not in tags, links and code
            QString end = source.mid(at, 3) == "<a " ? "</a>" : source.mid(at, 5) == "<code" ? "</code>" : ">";
            int next = source.indexOf(end, at);
            if (next < 0) break;
            at = next + end.size() - 1;
            continue;
        }
        if (source.at(at) != '@' || (at > 0 && source.at(at - 1).isLetterOrNumber())) continue;
        QString id, text;
        foreach (const QVariant &v, people) {
            const QVariantMap person = v.toMap();
            QString name = toHtml(person["text"].toString());
            int end = at + name.size();
            if (name.size() > text.size() && source.mid(at, name.size()) == name &&
                (end >= source.size() || !source.at(end).isLetterOrNumber())) {
                text = name;
                id   = person["userId"].toString();
            }
        }
        if (id.isEmpty() && address.indexIn(source, at) == at)
            id = text = address.cap(0);
        if (id.isEmpty()) continue;
        if (!ids.contains(id)) ids << id;
        html += source.mid(done, at - done) + "<a href=\"https://matrix.to/#/" +
                QString::fromLatin1(QUrl::toPercentEncoding(id, "@:")) + "\">" + text + "</a>";
        done = at + text.size();
        at = done - 1;
    }
    if (written && (done > 0 || rich)) {
        content["format"]         = QString("org.matrix.custom.html");
        content["formatted_body"] = html + source.mid(done);
    }
    QVariantMap mentions;
    if (!ids.isEmpty()) mentions["user_ids"] = QVariant(ids).toList();
    content["m.mentions"] = mentions;
}

void MatrixApi::failNewChat(const QString &msg)
{
    log("New chat failed: " + msg);
    mNewChatBusy = false;
    emit newChatFailed(msg);
}

// The server's own explanation, if it gave one
static QString serverError(QNetworkReply *reply, const QVariantMap &obj)
{
    QString error = obj["error"].toString();
    return error.isEmpty() ? reply->errorString() : error;
}

bool MatrixApi::usesPins() const
{
    return ownServer() == Pin::server();
}

QString MatrixApi::personAddress(const QString &text) const
{
    QStringList via;
    QString userId = parseMatrixLink(text, via);
    if (userId.isEmpty()) return QString();
    QString pin = usesPins() ? Pin::toName(userId) : QString();
    if (!pin.isEmpty()) userId = pin;
    if (!userId.startsWith("@")) userId.prepend("@");
    if (!userId.contains(":")) userId += ":" + ownServer();
    if (!QRegExp("@[^:\\s]+:[^\\s/]+").exactMatch(userId)) return QString();
    // PINs are often copied in capitals, also with the server behind them
    QString name = userId.mid(1).section(':', 0, 0), server = userId.section(':', 1).toLower();
    if (server == Pin::server()) {
        pin = Pin::toName(name);
        userId = "@" + (pin.isEmpty() ? name.toLower() : pin) + ":" + server;
    }
    return userId;
}

QString MatrixApi::pinAddress(const QString &pin) const
{
    QString name = Pin::toName(pin);
    return name.isEmpty() ? QString() : "@" + name + ":" + Pin::server();
}

// Which steps a server wants for a new account, if we can do all of them. Empty if not.
static QStringList signUpSteps(const QVariantMap &answer)
{
    foreach (const QVariant &flow, answer.value("flows").toList()) {
        QStringList stages = flow.toMap().value("stages").toStringList();
        bool possible = !stages.isEmpty();
        foreach (const QString &stage, stages)
            possible = possible && (stage == "m.login.registration_token" || stage == "m.login.dummy");
        if (possible) return stages;
    }
    return QStringList();
}

void MatrixApi::checkSignUp()
{
    // Without a name and a password, it only answers with the steps
    QNetworkRequest request(QUrl(Pin::signUpUrl()));
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    QNetworkReply *reply = mNam->post(request, QByteArray("{}"));
    connect(reply, SIGNAL(finished()), this, SLOT(onSignUpStatusReply()));
    abortAfter(reply, 15000);
}

void MatrixApi::onSignUpStatusReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    int status = httpStatus(reply);
    bool open = status == 401 && !signUpSteps(parseJson(reply->readAll())).isEmpty();
    log("Sign-up at " + Pin::server() + ": " + (status == 0 ? reply->errorString() : QString::number(status) + (open ? " open" : "")));
    emit signUpChecked(status == 0 || status == 429 || status >= 500 ? "unreachable" : open ? "open" : "closed");
}

// ---------------------------------------------------------------------------
// Signing up on our own server
//
// 1. A normal registration of Matrix, with the PIN as the name. The server wants an invite
//    code, which it calls a registration token, and says after each step what is left.
// 2. A normal login.
// 3. createRecovery() makes the account's keys. The secret ones go to the server first,
//    locked with the recovery key, and the public ones last. If it stops on the way, the
//    account has no identity yet, and all of it can be done again.
// 4. The user saves the recovery key. Until then, recoveryPending() is true.
// ---------------------------------------------------------------------------

void MatrixApi::signUp(const QString &pin, const QString &password, const QString &invite)
{
    if (mLoading) return;
    if (mSignUpPin != pin) mSignUpUnclear = false;
    mSignUpPin      = pin;
    mSignUpPassword = password;
    mSignUpInvite   = invite.trimmed();
    setError(QString());
    setLoading(true);
    log("Signing up at " + Pin::server());
    sendSignUp(QVariantMap());
}

void MatrixApi::sendSignUp(const QVariantMap &step)
{
    QVariantMap body;
    body["username"]      = Pin::toName(mSignUpPin);
    body["password"]      = mSignUpPassword;
    body["inhibit_login"] = true; // that is a step of its own
    if (!step.isEmpty()) body["auth"] = step;
    QNetworkRequest request(QUrl(Pin::signUpUrl()));
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    QNetworkReply *reply = mNam->post(request, stringifyJson(body).toUtf8());
    reply->setProperty("step", step.value("type"));
    connect(reply, SIGNAL(finished()), this, SLOT(onSignUpReply()));
    abortAfter(reply, 60000);
}

void MatrixApi::failSignUp(const QString &message)
{
    setLoading(false);
    mSignUpPassword.clear();
    emit signUpFailed(message);
}

void MatrixApi::onSignUpReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (mSignUpPassword.isEmpty()) return; // another account is in use meanwhile
    const int status = httpStatus(reply);
    const QString step = reply->property("step").toString();
    const QVariantMap obj = parseJson(reply->readAll());
    const QString code = obj.value("errcode").toString();
    log("Sign-up answer: " + QString::number(status) + " " + code + " after " + (step.isEmpty() ? "the start" : step));

    QString userId = status == 200 ? obj.value("user_id").toString() : QString();
    if (code == "M_USER_IN_USE" && mSignUpUnclear) userId = pinAddress(mSignUpPin); // it was us
    if (!userId.isEmpty()) {
        const QString password = mSignUpPassword;
        mSignUpPassword.clear();
        mSigningUp = true;
        beginLogin(Pin::loginServer(), userId, password);
        return;
    }
    if (status == 401 && code.isEmpty()) {
        const QStringList done = obj.value("completed").toStringList();
        QVariantMap next;
        foreach (const QString &stage, signUpSteps(obj)) {
            if (done.contains(stage)) continue;
            next["type"]    = stage;
            next["session"] = obj.value("session");
            if (stage == "m.login.registration_token") next["token"] = mSignUpInvite;
            break;
        }
        if (!next.isEmpty() && next.value("type").toString() != step) {
            sendSignUp(next);
            return;
        }
    }
    mSignUpUnclear = mSignUpUnclear || status == 0 || status >= 500;
    if (code == "M_USER_IN_USE")
        failSignUp(tr("This PIN has an account already. Go back and log in with it. If it isn't yours, ask whoever invited you."));
    else if (step == "m.login.registration_token" && (status == 401 || status == 403))
        failSignUp(tr("This invite code is not right, or it has been used up. Capitals matter."));
    else if (status == 429)
        failSignUp(tr("Too many tries. Please wait a few minutes."));
    else if (status == 403)
        failSignUp(tr("New accounts are not possible at the moment."));
    else if (status == 0)
        failSignUp(tr("Could not reach pingberry.online. Check your connection and try again."));
    else if (status == 400 && !obj.value("error").toString().isEmpty())
        failSignUp(obj.value("error").toString()); // about the password, for example
    else
        failSignUp(tr("Something went wrong at pingberry.online. Please try again later."));
}

bool MatrixApi::recoveryPending() const
{
    return !mAccessToken.isEmpty() && mSettings->value("recoveryPending").toBool();
}

void MatrixApi::recoverySaved()
{
    mSettings->remove("recoveryPending");
    mSettings->sync();
    emit recoveryPendingChanged();
}

QString MatrixApi::recoveryFileText()
{
    const QString line = "\r\n"; // not inside tr(), as the .ts files would lose the \r
    return "Pingberry" + line + line + tr("Your address:") + line + mUserId + line + line +
        tr("Recovery key. It opens your encrypted messages on a new phone or in another app:") + line +
        mRecoveryKey + line + line +
        tr("Keep this file somewhere other than your phone, and show it to nobody. "
           "Whoever has it can read your messages. Pingberry never asks for it in a chat.") + line;
}

void MatrixApi::failRecovery(const QString &message)
{
    log("Creating recovery failed: " + message);
    mCreatingRecovery = false;
    mRecoverySteps.clear();
    mNewBackupKey.clear();
    emit recoveryFailed(message);
}

void MatrixApi::createRecovery()
{
    if (mCreatingRecovery) return;
    // Only for accounts that were just made: for others it would replace what they have
    if (!recoveryPending() || !mOlm.isInitialized()) {
        emit recoveryFailed(tr("This is only possible for a new account."));
        return;
    }
    mCreatingRecovery = true;
    log("Creating recovery...");
    QVariantMap users, payload;
    users[mUserId] = QVariantList();
    payload["device_keys"] = users;
    QNetworkReply *reply = mNam->post(buildRequest("/_matrix/client/v3/keys/query"),
                                      stringifyJson(payload).toUtf8());
    connect(reply, SIGNAL(finished()), this, SLOT(onRecoveryCheckReply()));
}

// One of the account's three signing keys, with its public part
static QVariantMap signingKey(const QString &userId, const QString &usage, const std::string &seed)
{
    std::string pub = BackupCrypto::signingPublicKey(seed);
    QString key = QString::fromLatin1(pub.data(), pub.size());
    QVariantMap keys, result;
    keys["ed25519:" + key] = key;
    result["user_id"] = userId;
    result["usage"]   = QVariantList() << usage;
    result["keys"]    = keys;
    return result;
}

static QString signedWith(const std::string &seed, const QVariantMap &object)
{
    QByteArray message = OlmManager::signedBytes(object);
    std::string signature = BackupCrypto::sign(seed, std::string(message.constData(), message.size()));
    return QString::fromLatin1(signature.data(), signature.size());
}

static QVariantMap requestStep(const QString &method, const QString &path, const QVariantMap &body)
{
    QVariantMap step;
    step["method"] = method;
    step["path"]   = path;
    step["body"]   = body;
    return step;
}

void MatrixApi::onRecoveryCheckReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (!mCreatingRecovery) return; // logged out meanwhile
    if (reply->error() != QNetworkReply::NoError) {
        failRecovery(tr("Could not reach the server: %1").arg(reply->errorString()));
        return;
    }
    const QVariantMap answer = parseJson(reply->readAll());
    if (answer.value("master_keys").toMap().contains(mUserId)) {
        // Everything is there from an earlier try, only this phone may not be signed yet
        if (mRecoveryKey.isEmpty()) failRecovery(tr("Another app has set up recovery for this account already."));
        else verifyDevice();
        return;
    }

    // The recovery key, the backup's key, and the seeds of the three signing keys
    std::string storage, backup, master, self, user;
    const size_t length = BackupCrypto::KEY_LENGTH;
    if (!BackupCrypto::secureRandom(length, storage) || !BackupCrypto::secureRandom(length, backup) ||
        !BackupCrypto::secureRandom(length, master) || !BackupCrypto::secureRandom(length, self) ||
        !BackupCrypto::secureRandom(length, user)) {
        failRecovery(tr("No secure random source available, so no recovery key can be made."));
        return;
    }
    QString storageId = toBase64Unpadded(randomBytes(24), true).remove('-').remove('_');
    std::string backupPublic = BackupCrypto::publicKeyFromPrivate(backup);
    if (storageId.isEmpty() || backupPublic.empty()) {
        failRecovery(tr("The recovery key could not be made."));
        return;
    }

    const QString account = "/_matrix/client/v3/user/" +
        QString::fromLatin1(QUrl::toPercentEncoding(mUserId)) + "/account_data/";
    mRecoverySteps.clear();

    // The secrets, locked. The first is only there to check a recovery key with.
    QList<QPair<QString, std::string> > secrets;
    secrets << qMakePair(QString(), std::string(length, '\0'))
            << qMakePair(QString("m.cross_signing.master"), BackupCrypto::encodeBase64(master))
            << qMakePair(QString(SELF_SIGNING_SECRET), BackupCrypto::encodeBase64(self))
            << qMakePair(QString("m.cross_signing.user_signing"), BackupCrypto::encodeBase64(user))
            << qMakePair(QString(BACKUP_SECRET), BackupCrypto::encodeBase64(backup));
    for (int i = 0; i < secrets.size(); i++) {
        std::string random, iv, text, mac;
        if (!BackupCrypto::secureRandom(16, random) ||
            !BackupCrypto::encryptSecret(storage, toStdString(secrets[i].first), secrets[i].second, random, iv, text, mac)) {
            failRecovery(tr("The recovery key could not be made."));
            return;
        }
        QVariantMap locked;
        locked["iv"]  = QString::fromLatin1(iv.data(), iv.size());
        locked["mac"] = QString::fromLatin1(mac.data(), mac.size());
        if (i == 0) {
            locked["algorithm"] = QString("m.secret_storage.v1.aes-hmac-sha2");
            mRecoverySteps << requestStep("PUT", account + "m.secret_storage.key." + storageId, locked);
            continue;
        }
        locked["ciphertext"] = QString::fromLatin1(text.data(), text.size());
        QVariantMap byKey, content;
        byKey[storageId]     = locked;
        content["encrypted"] = byKey;
        mRecoverySteps << requestStep("PUT", account + secrets[i].first, content);
    }
    QVariantMap standard;
    standard["key"] = storageId;
    mRecoverySteps << requestStep("PUT", account + "m.secret_storage.default_key", standard);

    // The public parts. The master key signs the other two and the backup
    QVariantMap masterKey = signingKey(mUserId, "master", master);
    QVariantMap selfKey   = signingKey(mUserId, "self_signing", self);
    QVariantMap userKey   = signingKey(mUserId, "user_signing", user);
    const QString masterPublic = masterKey.value("keys").toMap().constBegin().value().toString();
    const QString masterName = "ed25519:" + masterPublic, deviceName = "ed25519:" + mOlm.deviceId();
    QVariantMap backupKey, bySelf, byUser, byBackup, byDevice, signatures;
    backupKey["public_key"] = QString::fromLatin1(backupPublic.data(), backupPublic.size());
    bySelf[masterName]   = signedWith(master, selfKey);
    signatures[mUserId]  = bySelf;
    selfKey["signatures"] = signatures;
    byUser[masterName]   = signedWith(master, userKey);
    signatures[mUserId]  = byUser;
    userKey["signatures"] = signatures;
    byDevice[deviceName] = mOlm.signJson(masterKey);
    signatures[mUserId]  = byDevice;
    masterKey["signatures"] = signatures;
    byBackup[masterName] = signedWith(master, backupKey);
    byBackup[deviceName] = mOlm.signJson(backupKey);
    signatures[mUserId]  = byBackup;
    backupKey["signatures"] = signatures;

    QVariantMap version, identity;
    version["algorithm"] = QString(BACKUP_ALGORITHM);
    version["auth_data"] = backupKey;
    mRecoverySteps << requestStep("POST", "/_matrix/client/v3/room_keys/version", version);
    identity["master_key"]       = masterKey;
    identity["self_signing_key"] = selfKey;
    identity["user_signing_key"] = userKey;
    mRecoverySteps << requestStep("POST", "/_matrix/client/v3/keys/device_signing/upload", identity);

    mNewBackupKey = backup;
    std::string recovery = BackupCrypto::encodeRecoveryKey(storage);
    setRecoveryKey(QString::fromLatin1(recovery.data(), recovery.size()));
    saveSession(); // before the server has anything that needs it
    trustOwnKey("master", masterPublic); // made right here
    nextRecoveryStep();
}

void MatrixApi::nextRecoveryStep()
{
    if (mRecoverySteps.isEmpty()) {
        verifyDevice(); // signs this phone, and proves that the recovery key works. See finishVerify()
        return;
    }
    const QVariantMap step = mRecoverySteps.first().toMap();
    QNetworkRequest request = buildRequest(step.value("path").toString());
    QByteArray body = stringifyJson(step.value("body")).toUtf8();
    QNetworkReply *reply = step.value("method").toString() == "PUT" ? mNam->put(request, body) : mNam->post(request, body);
    connect(reply, SIGNAL(finished()), this, SLOT(onRecoveryStepReply()));
}

void MatrixApi::onRecoveryStepReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (!mCreatingRecovery || mRecoverySteps.isEmpty()) return;
    const QVariantMap obj = parseJson(reply->readAll());
    if (reply->error() != QNetworkReply::NoError) {
        failRecovery(tr("The server did not take the keys: %1").arg(serverError(reply, obj)));
        return;
    }
    if (mRecoverySteps.first().toMap().value("path").toString().endsWith("/room_keys/version")) {
        mBackupPrivateKey = mNewBackupKey;
        std::string pub   = BackupCrypto::publicKeyFromPrivate(mBackupPrivateKey);
        mBackupPublicKey  = QString::fromLatin1(pub.data(), pub.size());
        mBackupVersion    = obj.value("version").toString();
        mNewBackupKey.clear();
    }
    mRecoverySteps.removeFirst();
    nextRecoveryStep();
}

bool MatrixApi::isPersonAddress(const QString &text) const
{
    QString typed = text.trimmed();
    if (usesPins() && !Pin::toName(typed).isEmpty()) return true;
    if (!typed.startsWith("@") && !typed.contains("matrix.to/#/")) return false; // a name to search for
    return (typed.contains(":") || typed.contains("%3A", Qt::CaseInsensitive)) &&
           !personAddress(typed).isEmpty();
}

static QVariantMap encryptionEvent()
{
    QVariantMap content, event;
    content["algorithm"] = QString("m.megolm.v1.aes-sha2");
    event["type"]      = QString("m.room.encryption");
    event["state_key"] = QString("");
    event["content"]   = content;
    return event;
}

void MatrixApi::findPerson(const QString &address)
{
    QString userId = personAddress(address);
    if (userId.isEmpty()) {
        emit personNotFound(tr("That is not a valid address. It should look like @name:example.org"));
        return;
    }
    if (userId == mUserId) {
        emit personNotFound(tr("That is your own address. You are in the room anyway."));
        return;
    }
    QNetworkReply *reply = mNam->get(buildRequest("/_matrix/client/v3/profile/" +
        QString::fromLatin1(QUrl::toPercentEncoding(userId))));
    reply->setProperty("userId", userId);
    connect(reply, SIGNAL(finished()), this, SLOT(onPersonReply()));
}

void MatrixApi::onPersonReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (mAccessToken.isEmpty()) return;
    QString userId = reply->property("userId").toString();
    if (httpStatus(reply) == 404) {
        emit personNotFound(tr("There is no user %1.").arg(userId));
        return;
    }
    if (httpStatus(reply) == 0) {
        emit personNotFound(tr("Could not reach the server: %1").arg(reply->errorString()));
        return;
    }
    // Other errors are fine: some servers keep profiles private
    QString name = parseJson(reply->readAll())["displayname"].toString().simplified();
    emit personFound(userId, name.isEmpty() ? Pin::shownName(userId) : name);
}

void MatrixApi::createRoom(const QString &name, const QVariantList &people, bool encrypted)
{
    if (mNewChatBusy) {
        emit newChatFailed(tr("Still working on the last one. Please wait a moment."));
        return;
    }
    mNewChatBusy = true;

    QVariantMap body;
    body["preset"] = QString("private_chat"); // only for people who are invited
    body["name"]   = name.simplified();
    body["invite"] = people;
    if (encrypted) body["initial_state"] = QVariantList() << encryptionEvent();
    // Everyone may join calls, which only admins could otherwise. The rest are the usual
    // levels, as the server takes these instead of its own.
    QVariantMap events, levels;
    events["m.room.name"]               = 50;
    events["m.room.avatar"]             = 50;
    events["m.room.canonical_alias"]    = 50;
    events["m.room.power_levels"]       = 100;
    events["m.room.history_visibility"] = 100;
    events["m.room.encryption"]         = 100;
    events["m.room.server_acl"]         = 100;
    events["m.room.tombstone"]          = 100;
    events["org.matrix.msc3401.call.member"] = 0;
    levels["events"] = events;
    body["power_level_content_override"] = levels;

    log("Creating a room with " + QString::number(people.size()) + " invites");
    QNetworkReply *reply = mNam->post(buildRequest("/_matrix/client/v3/createRoom"),
                                      stringifyJson(body).toUtf8());
    reply->setProperty("name", name.simplified());
    reply->setProperty("people", QVariant(people).toStringList());
    reply->setProperty("encrypted", encrypted);
    connect(reply, SIGNAL(finished()), this, SLOT(onRoomCreated()));
}

void MatrixApi::onRoomCreated()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (!mNewChatBusy) return; // logged out meanwhile

    QVariantMap obj = parseJson(reply->readAll());
    QString roomId = obj["room_id"].toString();
    if (reply->error() != QNetworkReply::NoError || roomId.isEmpty()) {
        failNewChat(tr("Could not create the room: %1").arg(serverError(reply, obj)));
        return;
    }
    if (reply->property("encrypted").toBool()) markRoomEncrypted(roomId);
    addNewRoom(roomId, reply->property("name").toString(),
               QStringList() << mUserId << reply->property("people").toStringList());
    mNewChatBusy = false;
    emit newChatReady(roomId);
}

void MatrixApi::startDirectChat(const QString &address)
{
    if (mNewChatBusy) {
        emit newChatFailed(tr("Still working on the last one. Please wait a moment."));
        return;
    }
    mNewChatBusy = true;

    QString userId = personAddress(address);
    if (userId.isEmpty()) {
        failNewChat(tr("That is not a valid address. It should look like @name:example.org"));
        return;
    }
    if (userId == mUserId) {
        failNewChat(tr("That is your own address."));
        return;
    }

    // Reuse the chat if there is one already
    foreach (const QVariant &v, mDb.loadRooms()) {
        QString roomId = v.toMap()["roomId"].toString();
        if (isDirectMessage(roomId) && mRoomMembers.value(roomId).contains(userId)) {
            mNewChatBusy = false;
            emit newChatReady(roomId);
            return;
        }
    }

    // Otherwise a typing mistake would silently create a chat with nobody
    QNetworkReply *reply = mNam->get(buildRequest("/_matrix/client/v3/profile/" +
        QString::fromLatin1(QUrl::toPercentEncoding(userId))));
    reply->setProperty("userId", userId);
    connect(reply, SIGNAL(finished()), this, SLOT(onNewChatProfileReply()));
}

void MatrixApi::onNewChatProfileReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (!mNewChatBusy) return; // logged out meanwhile

    QString userId = reply->property("userId").toString();
    QVariantMap profile = parseJson(reply->readAll());
    if (httpStatus(reply) == 404) {
        failNewChat(tr("There is no user %1.").arg(userId));
        return;
    }
    if (httpStatus(reply) == 0) {
        failNewChat(tr("Could not reach the server: %1").arg(reply->errorString()));
        return;
    }
    // Other errors are fine: some servers keep profiles private

    QVariantMap encryption = encryptionEvent();

    QVariantMap body;
    body["preset"]        = QString("trusted_private_chat");
    body["is_direct"]     = true;
    body["invite"]        = QVariantList() << userId;
    body["initial_state"] = QVariantList() << encryption;

    log("Creating direct chat with " + userId);
    QNetworkReply *create = mNam->post(buildRequest("/_matrix/client/v3/createRoom"),
                                       stringifyJson(body).toUtf8());
    create->setProperty("userId", userId);
    create->setProperty("name", profile["displayname"]);
    connect(create, SIGNAL(finished()), this, SLOT(onDirectChatCreated()));
}

void MatrixApi::onDirectChatCreated()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (!mNewChatBusy) return;

    QVariantMap obj = parseJson(reply->readAll());
    QString roomId = obj["room_id"].toString();
    if (reply->error() != QNetworkReply::NoError || roomId.isEmpty()) {
        failNewChat(tr("Could not start the chat: %1").arg(serverError(reply, obj)));
        return;
    }

    QString userId = reply->property("userId").toString();
    QString name   = reply->property("name").toString();
    markRoomEncrypted(roomId);
    addNewRoom(roomId, name.isEmpty() ? userId : name, QStringList() << mUserId << userId);

    recordDirectChat(roomId, userId);
    mNewChatBusy = false;
    emit newChatReady(roomId);
}

QNetworkRequest MatrixApi::directRoomsRequest()
{
    return buildRequest("/_matrix/client/v3/user/" + QString::fromLatin1(QUrl::toPercentEncoding(mUserId)) +
                        "/account_data/m.direct");
}

// Once, for accounts from before the list was used. Later syncs bring each change.
void MatrixApi::onDirectRoomsLoaded()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (mAccessToken.isEmpty() || mDirectRoomsKnown) return; // the sync was faster, and is newer
    bool none = httpStatus(reply) == 404;
    if (reply->error() != QNetworkReply::NoError && !none) {
        log("Could not load the list of direct chats: " + reply->errorString()); // again at next start
        return;
    }
    if (saveDirectRooms(none ? QVariantMap() : parseJson(reply->readAll())))
        emit roomListChanged();
}

bool MatrixApi::saveDirectRooms(const QVariantMap &content)
{
    QSet<QString> rooms; // { userId: [roomId, ...] }
    foreach (const QVariant &v, content)
        rooms += v.toStringList().toSet();
    QSet<QString> before;
    foreach (const QString &roomId, mNamedRooms) // only these depend on the list
        if (isDirectMessage(roomId)) before << roomId;
    mDirectRooms = rooms;
    mDirectRoomsKnown = true;
    mDb.saveSyncState("direct_rooms", QStringList(rooms.toList()).join("\n"));
    mDb.saveSyncState("direct_loaded", "1");
    QSet<QString> now;
    foreach (const QString &roomId, mNamedRooms)
        if (isDirectMessage(roomId)) now << roomId;
    return now != before;
}

// Tell our other devices that this is a direct chat
void MatrixApi::recordDirectChat(const QString &roomId, const QString &userId)
{
    // Not a group in our own lists either, until the sync brings the changed list
    if (!mDirectRooms.contains(roomId)) {
        mDirectRooms.insert(roomId);
        mDb.saveSyncState("direct_rooms", QStringList(mDirectRooms.toList()).join("\n"));
    }
    QNetworkReply *direct = mNam->get(directRoomsRequest());
    direct->setProperty("roomId", roomId);
    direct->setProperty("userId", userId);
    connect(direct, SIGNAL(finished()), this, SLOT(onDirectListReply()));
}

void MatrixApi::onDirectListReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (mAccessToken.isEmpty()) return;

    // { userId: [roomId, ...] }. It is replaced as a whole, so only go on if we
    // know what is in it.
    QVariantMap direct = parseJson(reply->readAll());
    if (httpStatus(reply) == 404) {
        direct.clear();
    } else if (reply->error() != QNetworkReply::NoError) {
        log("Could not load m.direct, leaving it alone: " + reply->errorString());
        return;
    }
    QString userId = reply->property("userId").toString();
    QString roomId = reply->property("roomId").toString();
    QVariantList rooms = direct[userId].toList();
    if (rooms.contains(roomId)) return;
    rooms << roomId;
    direct[userId] = rooms;

    QNetworkReply *put = mNam->put(buildRequest("/_matrix/client/v3/user/" +
        QString::fromLatin1(QUrl::toPercentEncoding(mUserId)) + "/account_data/m.direct"),
        stringifyJson(direct).toUtf8());
    connect(put, SIGNAL(finished()), put, SLOT(deleteLater()));
}

void MatrixApi::joinRoom(const QString &address, const QString &name, bool space)
{
    if (mNewChatBusy) {
        emit newChatFailed(tr("Still working on the last one. Please wait a moment."));
        return;
    }
    mNewChatBusy = true;

    QStringList via;
    QString room = parseMatrixLink(address, via);
    if (!room.startsWith("#") && !room.startsWith("!")) room.prepend("#");
    if (room.startsWith("#") && !room.contains(":")) room += ":" + ownServer();
    if (!QRegExp("#[^:\\s]+:[^\\s/]+|![^\\s/]+").exactMatch(room)) {
        failNewChat(tr("That is not a valid address. It should look like #room:example.org"));
        return;
    }

    QString endpoint = "/_matrix/client/v3/join/" +
                       QString::fromLatin1(QUrl::toPercentEncoding(room));
    // Older servers call this parameter server_name
    for (int i = 0; i < via.size(); i++) {
        QString server = QString::fromLatin1(QUrl::toPercentEncoding(via.at(i)));
        endpoint += (i == 0 ? "?" : "&") + ("via=" + server) + "&server_name=" + server;
    }

    log("Joining " + room);
    QNetworkReply *reply = mNam->post(buildRequest(endpoint), QByteArray("{}"));
    reply->setProperty("name", name.isEmpty() ? room : name);
    reply->setProperty("space", space);
    connect(reply, SIGNAL(finished()), this, SLOT(onRoomJoined()));
}

void MatrixApi::onRoomJoined()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (!mNewChatBusy) return;

    QVariantMap obj = parseJson(reply->readAll());
    QString roomId = obj["room_id"].toString();
    if (reply->error() != QNetworkReply::NoError || roomId.isEmpty()) {
        failNewChat(tr("Could not join: %1").arg(serverError(reply, obj)));
        return;
    }
    // The next sync brings the real name and members
    addNewRoom(roomId, reply->property("name").toString(), QStringList() << mUserId,
               reply->property("space").toBool());
    mNewChatBusy = false;
    emit newChatReady(roomId);
}

// ---------------------------------------------------------------------------
// Invites
//
// A sync mentions each invite only once, so they are kept in the database until
// we join or leave the room, here or on another device.
// ---------------------------------------------------------------------------

// invited is the sync's rooms.invite. Returns true if there were any.
bool MatrixApi::processInvites(const QScriptValue &invited)
{
    if (!invited.isObject()) return false;
    bool any = false;
    QScriptValueIterator it(invited);
    while (it.hasNext()) {
        it.next();
        QString roomId = it.name();

        // A few state events that describe the room. The one about us says who
        // sent the invite.
        QString name, alias, inviter;
        bool direct = false, space = false;
        QVariantMap memberNames;
        foreach (const QVariant &v,
                 it.value().property("invite_state").property("events").toVariant().toList()) {
            QVariantMap ev      = v.toMap();
            QVariantMap content = ev["content"].toMap();
            QString type        = ev["type"].toString();
            QString stateKey    = ev["state_key"].toString();
            if (type == "m.room.name") {
                name = content["name"].toString();
            } else if (type == "m.room.canonical_alias") {
                alias = content["alias"].toString();
            } else if (type == "m.room.create") {
                space = content["type"].toString() == "m.space";
            } else if (type == "m.room.member") {
                memberNames[stateKey] = content["displayname"];
                if (stateKey == mUserId && content["membership"].toString() == "invite") {
                    inviter = ev["sender"].toString();
                    direct  = content["is_direct"].toBool();
                }
            }
        }
        if (inviter.isEmpty()) {
            log("Ignoring an invite without a sender for " + roomId);
            continue;
        }

        if (mBlocked.contains(inviter)) continue;

        QString inviterName = memberNames[inviter].toString();
        if (inviterName.isEmpty()) inviterName = inviter;
        if (name.isEmpty()) name = direct ? inviterName : alias;
        if (name.isEmpty()) name = space ? tr("Unnamed space") : tr("Unnamed room");

        log("Invited to " + roomId + " by " + inviter);
        mDb.saveInvite(roomId, name, inviter, direct, space);
        if (!mAllMuted)
            emit messagesArrived(roomId, name, tr("%1 invited you").arg(inviter));
        any = true;
    }
    return any;
}

QVariantList MatrixApi::loadInvites()
{
    return mDb.loadInvites();
}

// Invites from before this was supported. Asks for a sync without anything else
// in it, and doesn't use its token, so the normal sync isn't affected.
void MatrixApi::fetchOldInvites()
{
    if (mDb.loadSyncState("invites_loaded") == "1") return;
    QString none = "{\"types\":[]}";
    QString filter = "{\"presence\":" + none + ",\"account_data\":" + none +
                     ",\"room\":{\"state\":" + none + ",\"ephemeral\":" + none +
                     ",\"account_data\":" + none + ",\"timeline\":" + none + "}}";
    QNetworkReply *reply = mNam->get(buildRequest("/_matrix/client/v3/sync?timeout=0&set_presence=" + ownPresence() + "&filter=" +
        QString::fromLatin1(QUrl::toPercentEncoding(filter))));
    connect(reply, SIGNAL(finished()), this, SLOT(onOldInvitesReply()));
}

void MatrixApi::onOldInvitesReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (mAccessToken.isEmpty()) return;
    if (reply->error() != QNetworkReply::NoError) {
        log("Could not load older invites: " + reply->errorString()); // again at next start
        return;
    }

    QScriptValue json = mScript.globalObject().property("JSON");
    QScriptValue val  = json.property("parse").call(json, QScriptValueList()
                            << QString::fromUtf8(reply->readAll()));
    if (mScript.hasUncaughtException()) {
        log("Could not read older invites");
        return;
    }
    mDb.saveSyncState("invites_loaded", "1");
    if (processInvites(val.property("rooms").property("invite")))
        emit invitesChanged();
}

void MatrixApi::acceptInvite(const QString &roomId)
{
    QVariantMap invite = mDb.loadInvite(roomId);
    if (invite.isEmpty() || mInviteActions.contains(roomId)) return;
    mInviteActions.insert(roomId);

    // Our server may not know the room yet; the inviter's certainly does
    QString inviter = invite["inviter"].toString();
    QString server  = QString::fromLatin1(QUrl::toPercentEncoding(
                          inviter.mid(inviter.indexOf(':') + 1)));
    log("Accepting invite to " + roomId);
    QNetworkReply *reply = mNam->post(buildRequest("/_matrix/client/v3/join/" +
        encodeRoomId(roomId) + "?via=" + server + "&server_name=" + server), QByteArray("{}"));
    reply->setProperty("roomId", roomId);
    connect(reply, SIGNAL(finished()), this, SLOT(onInviteAccepted()));
}

void MatrixApi::onInviteAccepted()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    QString roomId = reply->property("roomId").toString();
    if (!mInviteActions.remove(roomId)) return; // logged out meanwhile

    QVariantMap obj = parseJson(reply->readAll());
    if (reply->error() != QNetworkReply::NoError) {
        emit invitesChanged(); // makes the buttons available again
        emit inviteFailed(tr("Could not accept the invite: %1").arg(serverError(reply, obj)));
        return;
    }

    // The sync may have removed it already
    QVariantMap invite = mDb.loadInvite(roomId);
    mDb.removeInvite(roomId);
    if (!invite.isEmpty()) {
        QStringList members;
        members << mUserId;
        if (invite["direct"].toBool()) {
            members << invite["inviter"].toString();
            recordDirectChat(roomId, invite["inviter"].toString());
        }
        addNewRoom(roomId, invite["name"].toString(), members, invite["space"].toBool());
    }
    emit invitesChanged();
    emit newChatReady(roomId);
}

void MatrixApi::declineInvite(const QString &roomId)
{
    if (mDb.loadInvite(roomId).isEmpty() || mInviteActions.contains(roomId)) return;
    mInviteActions.insert(roomId);
    log("Declining invite to " + roomId);
    QNetworkReply *reply = mNam->post(buildRequest("/_matrix/client/v3/rooms/" +
        encodeRoomId(roomId) + "/leave"), QByteArray("{}"));
    reply->setProperty("roomId", roomId);
    connect(reply, SIGNAL(finished()), this, SLOT(onInviteDeclined()));
}

void MatrixApi::onInviteDeclined()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    QString roomId = reply->property("roomId").toString();
    if (!mInviteActions.remove(roomId)) return;

    QVariantMap obj = parseJson(reply->readAll());
    // 403 and 404: the invite was withdrawn, or the room is gone
    int status = httpStatus(reply);
    if (reply->error() == QNetworkReply::NoError || status == 403 || status == 404)
        mDb.removeInvite(roomId);
    else
        emit inviteFailed(tr("Could not decline the invite: %1").arg(serverError(reply, obj)));
    emit invitesChanged();
}

// ---------------------------------------------------------------------------
// Leaving
// ---------------------------------------------------------------------------

void MatrixApi::leaveRoom(const QString &roomId)
{
    if (mLeavingRooms.contains(roomId)) return;
    mLeavingRooms.insert(roomId);
    log("Leaving " + roomId);
    QNetworkReply *reply = mNam->post(buildRequest("/_matrix/client/v3/rooms/" +
        encodeRoomId(roomId) + "/leave"), QByteArray("{}"));
    reply->setProperty("roomId", roomId);
    connect(reply, SIGNAL(finished()), this, SLOT(onRoomLeaveReply()));
}

void MatrixApi::onRoomLeaveReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    QString roomId = reply->property("roomId").toString();
    if (!mLeavingRooms.remove(roomId)) return; // logged out meanwhile

    QVariantMap obj = parseJson(reply->readAll());
    if (reply->error() != QNetworkReply::NoError) {
        emit leaveFailed(tr("Could not leave the chat: %1").arg(serverError(reply, obj)));
        return;
    }
    forgetRooms(QStringList() << roomId);
}

// Remove rooms we are no longer in, with their messages and media, from this
// phone. Keys are kept, in case we join again.
void MatrixApi::forgetRooms(const QStringList &roomIds)
{
    bool any = false;
    foreach (const QString &roomId, roomIds) {
        QStringList media = mDb.loadMediaUrls(roomId);
        if (!mDb.deleteRoom(roomId)) continue;
        any = true;
        log("Removed " + roomId + " from this phone");

        foreach (const QString &url, media) {
            if (url.startsWith("mxc://") && mDb.loadMessageByUrl(url).isEmpty())
                removeMedia(url);
        }
        mRoomMembers.remove(roomId);
        mMemberCounts.remove(roomId);
        mServiceMembers.remove(roomId);
        mSpaces.remove(roomId);
        mSpaceChildren.remove(roomId);
        mNewRooms.remove(roomId);
        mNamedRooms.remove(roomId);
        mAvatarQueue.removeAll(roomId);
        emit roomLeft(roomId);
    }
    if (any)
        emit roomListChanged();
}

QString MatrixApi::roomError(QNetworkReply *reply, const QByteArray &data)
{
    QVariantMap obj = parseJson(data);
    if (httpStatus(reply) == 403 && obj["errcode"].toString() == "M_FORBIDDEN") {
        checkJoinedRooms();
        if (obj["error"].toString().contains("not in room", Qt::CaseInsensitive))
            return tr("The server says you are not in this chat.");
    }
    return serverError(reply, obj);
}

// Rooms we left while the app wasn't following, or before it noticed
void MatrixApi::checkJoinedRooms()
{
    QStringList known;
    foreach (const QVariant &v, mDb.loadRooms())
        known << v.toMap()["roomId"].toString();
    QNetworkReply *reply = mNam->get(buildRequest("/_matrix/client/v3/joined_rooms"));
    // Rooms joined after this request must not be judged by its answer
    reply->setProperty("known", known);
    connect(reply, SIGNAL(finished()), this, SLOT(onJoinedRoomsReply()));
}

void MatrixApi::onJoinedRoomsReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (mAccessToken.isEmpty()) return;

    QVariantMap obj = parseJson(reply->readAll());
    // Rooms are deleted based on this, so it has to be a proper answer
    if (reply->error() != QNetworkReply::NoError ||
        !obj.contains("joined_rooms") || !obj["joined_rooms"].canConvert(QVariant::List)) {
        log("Could not check joined rooms: " + reply->errorString());
        return;
    }
    QStringList joined = obj["joined_rooms"].toStringList();
    QStringList gone;
    foreach (const QString &roomId, reply->property("known").toStringList()) {
        if (!joined.contains(roomId)) gone << roomId;
    }
    forgetRooms(gone);
}

// left is the sync's rooms.leave: rooms we left on another device, or that
// someone removed us from
void MatrixApi::processLeftRooms(const QScriptValue &left)
{
    if (!left.isObject()) return;
    QStringList gone;
    QScriptValueIterator it(left);
    while (it.hasNext()) {
        it.next();
        QString roomId = it.name();
        QString name = roomInfo(roomId)["displayName"].toString();
        if (name.isEmpty()) continue; // not in our list, e.g. a declined invite
        gone << roomId;

        QVariantList events = it.value().property("timeline").property("events").toVariant().toList() +
                              it.value().property("state").property("events").toVariant().toList();
        foreach (const QVariant &v, events) {
            QVariantMap ev = v.toMap();
            if (ev["type"].toString() == "m.room.member" &&
                ev["state_key"].toString() == mUserId && ev["sender"].toString() != mUserId) {
                emit leaveFailed(tr("You were removed from %1.").arg(name));
                break;
            }
        }
    }
    forgetRooms(gone);
}

// Show a room right away, without waiting for the sync that brings its details
void MatrixApi::addNewRoom(const QString &roomId, const QString &name, const QStringList &members,
                           bool space)
{
    if (!mDb.saveRoom(roomId, name)) return; // already there
    if (space) markSpace(roomId);
    mNewRooms.insert(roomId);
    setRoomMembers(roomId, members);
    emit roomListChanged();
    queueAvatarLookup(roomId);
}

QVariantMap MatrixApi::roomInfo(const QString &roomId)
{
    QVariantMap room = mDb.loadRoom(roomId);
    QString draft = draftText(mDb.loadSyncState(draftKey(roomId, QString())));
    if (!room.isEmpty() && !draft.isEmpty()) room["draft"] = draft;
    return room;
}

// ---------------------------------------------------------------------------
// Last messages for the room list. Rooms that were never opened have none
// stored, so get the last few, once per room.
// ---------------------------------------------------------------------------

void MatrixApi::queuePreview(const QString &roomId)
{
    if (mPreviewQueue.contains(roomId) || mDb.loadSyncState("preview:" + roomId) == "1") return;
    mPreviewQueue.append(roomId);
    if (!mPreviewActive)
        fetchNextPreview();
}

void MatrixApi::fetchNextPreview()
{
    mPreviewActive = false;
    if (mPreviewQueue.isEmpty() || mAccessToken.isEmpty()) return;
    mPreviewActive = true;

    QString roomId = mPreviewQueue.takeFirst();
    QString filter = "{\"types\":[\"m.room.message\",\"m.room.encrypted\"]}";
    QNetworkReply *reply = mNam->get(buildRequest("/_matrix/client/v3/rooms/" +
        encodeRoomId(roomId) + "/messages?dir=b&limit=3&filter=" +
        QString::fromLatin1(QUrl::toPercentEncoding(filter))));
    reply->setProperty("roomId", roomId);
    connect(reply, SIGNAL(finished()), this, SLOT(onPreviewReply()));
}

void MatrixApi::onPreviewReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (!mPreviewActive) return; // logged out meanwhile

    QString roomId = reply->property("roomId").toString();
    if (reply->error() == QNetworkReply::NoError) {
        QScriptValue json  = mScript.globalObject().property("JSON");
        QScriptValue val   = json.property("parse").call(json, QScriptValueList()
                                 << QString::fromUtf8(reply->readAll()));
        QScriptValue chunk = val.property("chunk");
        int len = chunk.isArray() ? chunk.property("length").toInt32() : 0;
        for (int i = 0; i < len; i++)
            parseTimelineEvent(chunk.property(i), roomId); // stores it
        mDb.saveSyncState("preview:" + roomId, "1");
        if (len > 0)
            emit roomPreviewChanged(roomId);
    } else {
        log("No preview for " + roomId + ": " + reply->errorString());
    }
    fetchNextPreview();
}

void MatrixApi::searchPeople(const QString &term)
{
    QVariantMap body;
    body["search_term"] = term.trimmed();
    body["limit"] = 20;
    QNetworkReply *reply = mNam->post(buildRequest("/_matrix/client/v3/user_directory/search"),
                                      stringifyJson(body).toUtf8());
    reply->setProperty("people", true);
    reply->setProperty("searchId", ++mSearchId);
    connect(reply, SIGNAL(finished()), this, SLOT(onSearchReply()));
}

void MatrixApi::searchRooms(const QString &term)
{
    QVariantMap filter, body;
    filter["generic_search_term"] = term.trimmed();
    body["filter"] = filter;
    body["limit"]  = 20;
    QNetworkReply *reply = mNam->post(buildRequest("/_matrix/client/v3/publicRooms"),
                                      stringifyJson(body).toUtf8());
    reply->setProperty("people", false);
    reply->setProperty("searchId", ++mSearchId);
    connect(reply, SIGNAL(finished()), this, SLOT(onSearchReply()));
}

void MatrixApi::onSearchReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (reply->property("searchId").toInt() != mSearchId) return; // there is a newer one

    QVariantMap obj = parseJson(reply->readAll());
    if (reply->error() != QNetworkReply::NoError) {
        emit searchFinished(QVariantList(), tr("Search failed: %1").arg(serverError(reply, obj)));
        return;
    }

    QVariantList results;
    if (reply->property("people").toBool()) {
        foreach (const QVariant &v, obj["results"].toList()) {
            QVariantMap user = v.toMap();
            QString id = user["user_id"].toString();
            if (id == mUserId) continue;
            QString name = user["display_name"].toString();
            QVariantMap r;
            r["address"] = id;
            r["name"]    = name.isEmpty() ? id : name;
            r["detail"]  = id;
            results << r;
        }
    } else {
        foreach (const QVariant &v, obj["chunk"].toList()) {
            QVariantMap room = v.toMap();
            QString alias   = room["canonical_alias"].toString();
            QString address = alias.isEmpty() ? room["room_id"].toString() : alias;
            QString name    = room["name"].toString();
            QVariantMap r;
            r["address"] = address;
            r["name"]    = name.isEmpty() ? address : name;
            r["detail"]  = tr("%1 members, %2").arg(room["num_joined_members"].toInt()).arg(address);
            results << r;
        }
    }
    emit searchFinished(results, results.isEmpty() ? tr("Nothing found on your server.") : QString());
}

void MatrixApi::setCurrentRoom(const QString &roomId)
{
    if (roomId != mTypingRoom) stopTyping();
    mCurrentRoomId = roomId;
    if (!roomId.isEmpty())
        sendReadMarker(roomId);
    log("Current room: " + roomId);
}

// ---------------------------------------------------------------------------
// History
//
// For each room, the database holds everything from "history_from" (a time) up
// to now without gaps, as long as "history" is set. "older_token" is where the
// server continues before that, or "-" at the very beginning.
// ---------------------------------------------------------------------------

static const int PAGE_SIZE = 50;

bool MatrixApi::historyLoaded(const QString &roomId)
{
    // Raised when something new is stored, so that everything is loaded again:
    // 3 = with reactions, 4 = with edits and deletions, 5 = with replies and threads,
    // 6 = with files, 7 = with captions of photos, 8 = with formatted text
    return mDb.loadSyncState("history:" + roomId) == "8";
}

// Store a page from /messages and note how far back it goes
void MatrixApi::storeHistoryPage(const QString &roomId, const QScriptValue &page)
{
    QScriptValue chunk = page.property("chunk");
    int len = chunk.isArray() ? chunk.property("length").toInt32() : 0;
    // The server sends the newest first
    for (int i = len - 1; i >= 0; i--)
        parseTimelineEvent(chunk.property(i), roomId);
    mReceiptsRoom.clear(); // some may be about these messages

    QString token = page.property("end").toVariant().toString();
    if (len > 0) {
        qint64 oldest = (qint64)chunk.property(len - 1).property("origin_server_ts").toNumber();
        mDb.saveSyncState("history_from:" + roomId, QString::number(oldest));
    }
    if (token.isEmpty()) {
        token = "-";
        mDb.saveSyncState("history_from:" + roomId, "0");
    }
    mDb.saveSyncState("older_token:" + roomId, token);
}

bool MatrixApi::hasOlderMessages(const QString &roomId, double beforeTime, const QString &beforeId)
{
    if (!historyLoaded(roomId)) return false; // they come with the next opening
    return mDb.loadSyncState("older_token:" + roomId) != "-" ||
           !mDb.loadOlderMessages(roomId, (qint64)beforeTime, beforeId, 0, 1).isEmpty();
}

void MatrixApi::loadOlderMessages(const QString &roomId, double beforeTime, const QString &beforeId)
{
    qint64 from = mDb.loadSyncState("history_from:" + roomId).toLongLong();
    QVariantList messages = mDb.loadOlderMessages(roomId, (qint64)beforeTime, beforeId, from, PAGE_SIZE);
    if (unlockShown(messages))
        messages = mDb.loadOlderMessages(roomId, (qint64)beforeTime, beforeId, from, PAGE_SIZE);
    QString token = mDb.loadSyncState("older_token:" + roomId);
    if (!messages.isEmpty() || token.isEmpty() || token == "-") {
        double oldest = messages.isEmpty() ? beforeTime
                                           : messages.first().toMap()["timestamp"].toDouble();
        QString oldestId = messages.isEmpty() ? beforeId
                                              : messages.first().toMap()["eventId"].toString();
        emit olderMessages(roomId, messages, hasOlderMessages(roomId, oldest, oldestId));
        return;
    }

    log("Loading older messages for " + roomId);
    QNetworkReply *reply = mNam->get(buildRequest("/_matrix/client/v3/rooms/" +
        encodeRoomId(roomId) + "/messages?dir=b&limit=" + QString::number(PAGE_SIZE) + "&from=" +
        QString::fromLatin1(QUrl::toPercentEncoding(token))));
    reply->setProperty("roomId", roomId);
    reply->setProperty("token", token);
    reply->setProperty("beforeTime", beforeTime);
    reply->setProperty("beforeId", beforeId);
    connect(reply, SIGNAL(finished()), this, SLOT(onOlderMessagesReply()));
}

void MatrixApi::onOlderMessagesReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (mAccessToken.isEmpty()) return;

    QString roomId = reply->property("roomId").toString();
    if (reply->error() != QNetworkReply::NoError) {
        log("Older messages error: " + reply->errorString());
        emit olderMessagesFailed(roomId, tr("Could not load older messages: %1").arg(reply->errorString()));
        return;
    }
    // Ignore it if the history was reset or continued in the meantime
    if (mDb.loadSyncState("older_token:" + roomId) == reply->property("token").toString()) {
        QScriptValue json = mScript.globalObject().property("JSON");
        QScriptValue page = json.property("parse").call(json, QScriptValueList()
                                << QString::fromUtf8(reply->readAll()));
        if (mScript.hasUncaughtException() || !page.property("chunk").isArray()) {
            emit olderMessagesFailed(roomId, tr("Could not load older messages."));
            return;
        }
        mDb.beginTransaction();
        storeHistoryPage(roomId, page);
        mDb.commitTransaction();
        // The same page again would go on forever
        if (mDb.loadSyncState("older_token:" + roomId) == reply->property("token").toString())
            mDb.saveSyncState("older_token:" + roomId, "-");
    }
    // A page may hold nothing to show, such as reactions; this then gets the next
    loadOlderMessages(roomId, reply->property("beforeTime").toDouble(),
                      reply->property("beforeId").toString());
}

// Usually messages are unlocked when their key arrives. This is for those that were missed.
// Returns true if some are different now.
bool MatrixApi::unlockShown(const QVariantList &messages)
{
    const QString lock = QString::fromUtf8("\xF0\x9F\x94\x92");
    QVariantList locked;
    foreach (const QVariant &v, messages) {
        const QVariantMap m = v.toMap();
        if (m.value("body").toString().startsWith(lock) && !m.value("ciphertext").toString().isEmpty())
            locked << m;
    }
    return !decryptLockedMessages(locked).isEmpty();
}

void MatrixApi::fetchMessages(const QString &roomId)
{
    if (mAccessToken.isEmpty()) return;
    mCurrentRoomId = roomId;
    log("fetchMessages: " + roomId);
    fetchReceipts(roomId);

    // A few messages may be stored without the history having been loaded: new
    // ones from a sync, or those for the room list
    if (historyLoaded(roomId)) {
        qint64 from = mDb.loadSyncState("history_from:" + roomId).toLongLong();
        QVariantList cached = mDb.loadMessages(roomId, 50, from);
        if (unlockShown(cached))
            cached = mDb.loadMessages(roomId, 50, from);
        log("Loaded " + QString::number(cached.count()) + " messages from DB");
        // Use queued invoke so the QML signal handler is fully connected
        // before the signal fires (createObject runs onCreationCompleted
        // synchronously, so a direct emit would fire before roomId is set)
        QMetaObject::invokeMethod(this, "messagesReceived",
                                  Qt::QueuedConnection,
                                  Q_ARG(QString, roomId),
                                  Q_ARG(QVariantList, cached));
        log("EMIT messagesReceived (cached) for " + roomId + ": " + QString::number(cached.count()));
        setLoading(false);
        return;
    }

    // Keys may have arrived since these messages were stored
    decryptLockedMessages(mDb.loadUndecryptedMessagesInRoom(roomId));

    // Nothing cached yet - fetch from network
    log("History not loaded yet, fetching from network...");
    setLoading(true);

    QString endpoint = "/_matrix/client/v3/rooms/" + encodeRoomId(roomId) +
                       "/messages?limit=50&dir=b";
    QNetworkRequest req = buildRequest(endpoint);
    QNetworkReply *reply = mNam->get(req);
    reply->setProperty("roomId", roomId);
    connect(reply, SIGNAL(finished()), this, SLOT(onMessagesReply()));
}

void MatrixApi::onMessagesReply()
{
    setLoading(false);
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (mAccessToken.isEmpty()) return;
    QString roomId = reply->property("roomId").toString();

    if (reply->error() != QNetworkReply::NoError) {
        log("Messages error: " + reply->errorString());
        setError(tr("Failed to fetch messages: %1").arg(reply->errorString()));
        emit messagesReceived(roomId, mDb.loadMessages(roomId, 50, 0)); // what we have
        return;
    }

    QByteArray data = reply->readAll();
    log("Messages response: " + QString::number(data.size()) + " bytes");

    QString json = QString::fromUtf8(data);
    QScriptValue val = evaluateJson(json);

    if (mScript.hasUncaughtException()) {
        log("JSON error: " + mScript.uncaughtException().toString());
        mScript.clearExceptions();
        setError(tr("Failed to parse messages response"));
        return;
    }

    if (val.property("chunk").isArray()) {
        storeHistoryPage(roomId, val);
        mDb.saveSyncState("history:" + roomId, "8");
    }

    // Together with newer ones that arrived meanwhile
    QVariantList messages = mDb.loadMessages(roomId, 50,
        mDb.loadSyncState("history_from:" + roomId).toLongLong());
    log("EMIT messagesReceived (network) for " + roomId + ": " + QString::number(messages.count()));
    emit messagesReceived(roomId, messages);
    emit roomPreviewChanged(roomId);
    if (roomId == mCurrentRoomId)
        sendReadMarker(roomId);
}

// ---------------------------------------------------------------------------
// Send
// ---------------------------------------------------------------------------

// ---------------------------------------------------------------------------
// Replies and threads
//
// A message names the one it answers, or the first one of its thread, in a part
// that is never encrypted. In a thread, apps also name the latest message as if it
// was an answer to that, for those that don't know threads ("falling back").
// ---------------------------------------------------------------------------

void MatrixApi::saveRelation(const QString &roomId, const QString &eventId,
                             const QVariantMap &content)
{
    const QVariantMap relation = content.value("m.relates_to").toMap();
    QString replyTo = relation["m.in_reply_to"].toMap().value("event_id").toString();
    QString threadRoot;
    if (relation["rel_type"].toString() == "m.thread") {
        threadRoot = relation["event_id"].toString();
        if (relation["is_falling_back"].toBool()) replyTo.clear();
    }
    if (mDb.saveRelation(roomId, eventId, replyTo, threadRoot) && !threadRoot.isEmpty())
        emit threadChanged(roomId, threadRoot);
}

void MatrixApi::addRelation(QVariantMap &content, const QString &replyTo, const QString &threadRoot)
{
    if (replyTo.isEmpty() && threadRoot.isEmpty()) return;
    QVariantMap relation, answered;
    answered["event_id"] = replyTo;
    if (!threadRoot.isEmpty()) {
        relation["rel_type"]        = QString("m.thread");
        relation["event_id"]        = threadRoot;
        relation["is_falling_back"] = replyTo.isEmpty();
        if (replyTo.isEmpty()) {
            QString last = mDb.lastInThread(threadRoot);
            answered["event_id"] = last.isEmpty() ? threadRoot : last;
        }
    }
    relation["m.in_reply_to"] = answered;
    content["m.relates_to"]   = relation;

    // So that they are notified
    QString author = replyTo.isEmpty() ? QString()
                                       : mDb.loadMessageOrigin(replyTo)["sender"].toString();
    if (!author.isEmpty() && author != mUserId) {
        QVariantMap mentions;
        mentions["user_ids"]  = QVariantList() << author;
        content["m.mentions"] = mentions;
    }
}

QVariantMap MatrixApi::quote(const QString &roomId, const QString &eventId)
{
    QVariantMap result;
    QVariantMap m = mDb.loadMessage(roomId, eventId);
    if (m.isEmpty()) {
        result["name"] = QString("");
        result["text"] = mQuotesMissing.contains(eventId) ? tr("Message not available")
                                                          : tr("Loading...");
        fetchQuotedMessage(roomId, eventId);
        return result;
    }
    QString type   = m["msgType"].toString();
    QString sender = m["sender"].toString();
    if (mBlocked.contains(sender)) {
        result["name"] = QString("");
        result["text"] = tr("Message from someone you blocked");
        return result;
    }
    result["name"] = sender == mUserId ? tr("You") : memberName(roomId, sender);
    result["text"] = type == "m.image" ? tr("Photo")
                   : type == "m.video" ? tr("Video")
                   : isFile(type) ? tr("File: %1").arg(m["body"].toString().section('\n', 0, 0))
                   : type == "m.audio" ? tr("Voice message")
                   : m["body"].toString().simplified().left(120);
    return result;
}

// It is stored like any other message. As it is older than what the chat has
// loaded, it isn't shown there; see historyLoaded().
void MatrixApi::fetchQuotedMessage(const QString &roomId, const QString &eventId)
{
    if (eventId.isEmpty() || mQuotesAsked.contains(eventId) || mQuotesMissing.contains(eventId) ||
        mDb.messageExists(eventId)) return;
    mQuotesAsked.insert(eventId);
    QNetworkReply *reply = mNam->get(buildRequest("/_matrix/client/v3/rooms/" + encodeRoomId(roomId) +
        "/event/" + QString::fromLatin1(QUrl::toPercentEncoding(eventId))));
    reply->setProperty("roomId", roomId);
    reply->setProperty("eventId", eventId);
    connect(reply, SIGNAL(finished()), this, SLOT(onQuotedMessageReply()));
}

void MatrixApi::onQuotedMessageReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    QString roomId  = reply->property("roomId").toString();
    QString eventId = reply->property("eventId").toString();
    mQuotesAsked.remove(eventId);
    if (reply->error() == QNetworkReply::NoError) {
        QScriptValue json = mScript.globalObject().property("JSON");
        QScriptValue ev   = json.property("parse").call(json, QScriptValueList()
                                << QString::fromUtf8(reply->readAll()));
        if (mScript.hasUncaughtException())
            mScript.clearExceptions();
        else if (ev.property("event_id").toString() == eventId)
            parseTimelineEvent(ev, roomId);
    }
    if (mDb.loadMessage(roomId, eventId).isEmpty())
        mQuotesMissing.insert(eventId);
    emit messageLoaded(roomId, eventId);
}

int MatrixApi::threadSize(const QString &rootId)
{
    return rootId.isEmpty() ? 0 : mDb.threadSize(rootId);
}

// ---------------------------------------------------------------------------
// Details of a room
// ---------------------------------------------------------------------------

void MatrixApi::loadRoomDetails(const QString &roomId)
{
    mDetailsId++;
    mDetails.clear();
    QStringList parts;
    parts << "members" << "m.room.topic" << "m.room.canonical_alias" << "m.room.power_levels";
    mDetailsMissing = parts.size();
    foreach (const QString &part, parts) {
        QNetworkReply *reply = mNam->get(part == "members" ? roomMembersRequest(roomId)
            : buildRequest("/_matrix/client/v3/rooms/" + encodeRoomId(roomId) + "/state/" + part));
        reply->setProperty("detailsId", mDetailsId);
        reply->setProperty("roomId", roomId);
        reply->setProperty("part", part);
        connect(reply, SIGNAL(finished()), this, SLOT(onRoomDetailsReply()));
    }
}

// ---------------------------------------------------------------------------
// Finding messages
// ---------------------------------------------------------------------------

static const int AROUND = 20;

void MatrixApi::loadAround(const QString &roomId, const QString &eventId)
{
    QNetworkReply *reply = mNam->get(buildRequest("/_matrix/client/v3/rooms/" + encodeRoomId(roomId) +
        "/context/" + QString::fromLatin1(QUrl::toPercentEncoding(eventId)) +
        "?limit=" + QString::number(2 * AROUND)));
    reply->setProperty("roomId", roomId);
    reply->setProperty("eventId", eventId);
    connect(reply, SIGNAL(finished()), this, SLOT(onAroundReply()));
}

void MatrixApi::onAroundReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    QString roomId  = reply->property("roomId").toString();
    QString eventId = reply->property("eventId").toString();
    if (reply->error() == QNetworkReply::NoError) {
        QScriptValue json = mScript.globalObject().property("JSON");
        QScriptValue page = json.property("parse").call(json, QScriptValueList()
                                << QString::fromUtf8(reply->readAll()));
        if (mScript.hasUncaughtException()) {
            mScript.clearExceptions();
        } else {
            // Stored like any others. If they are older than what the chat has loaded, it
            // doesn't show them; see historyLoaded().
            mDb.beginTransaction();
            foreach (const QString &part, QStringList() << "events_before" << "events_after") {
                QScriptValue events = page.property(part);
                int len = events.isArray() ? events.property("length").toInt32() : 0;
                for (int i = 0; i < len; i++)
                    parseTimelineEvent(events.property(i), roomId);
            }
            if (page.property("event").isObject())
                parseTimelineEvent(page.property("event"), roomId);
            mDb.commitTransaction();
        }
    } else {
        log("Could not load what is around a message: " + reply->errorString());
    }
    // Without a connection, there may still be something
    emit aroundLoaded(roomId, eventId, mDb.loadAround(roomId, eventId, AROUND));
}

QVariantList MatrixApi::searchMessages(const QString &roomId, const QString &text)
{
    QVariantList results;
    if (text.trimmed().isEmpty()) return results;
    foreach (const QVariant &v, mDb.searchMessages(roomId, text.trimmed(), 100)) {
        QVariantMap m = v.toMap();
        QString sender = m["sender"].toString();
        m["name"] = sender == mUserId ? tr("You") : memberName(roomId, sender);
        results.append(m);
    }
    return results;
}

void MatrixApi::extendSearch(const QString &roomId, const QString &text)
{
    if (!mPlainRooms.contains(roomId) || mEncryptedRooms.contains(roomId)) {
        loadSearchHistory(roomId, 5);
        return;
    }
    QVariantMap filter, events, categories, body;
    filter["rooms"]           = QVariantList() << roomId;
    filter["limit"]           = 100;
    events["search_term"]     = text.trimmed();
    events["filter"]          = filter;
    events["order_by"]        = QString("recent");
    events["keys"]            = QVariantList() << QString("content.body");
    categories["room_events"] = events;
    body["search_categories"] = categories;
    QNetworkReply *reply = mNam->post(buildRequest("/_matrix/client/v3/search"),
                                      stringifyJson(body).toUtf8());
    reply->setProperty("roomId", roomId);
    connect(reply, SIGNAL(finished()), this, SLOT(onServerSearchReply()));
}

void MatrixApi::onServerSearchReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    QString roomId = reply->property("roomId").toString();
    if (reply->error() != QNetworkReply::NoError) {
        log("The server could not search: " + reply->errorString());
        loadSearchHistory(roomId, 5); // not every server can
        return;
    }
    QScriptValue json = mScript.globalObject().property("JSON");
    QScriptValue page = json.property("parse").call(json, QScriptValueList()
                            << QString::fromUtf8(reply->readAll()));
    if (mScript.hasUncaughtException()) mScript.clearExceptions();
    QScriptValue results = page.property("search_categories").property("room_events").property("results");
    int len = results.isArray() ? results.property("length").toInt32() : 0;
    mDb.beginTransaction();
    for (int i = 0; i < len; i++)
        parseTimelineEvent(results.property(i).property("result"), roomId);
    mDb.commitTransaction();
    log("The server found " + QString::number(len) + " messages");
    emit searchExtended(roomId, false, 0, QString());
}

// The next pages of the history, as if the user had scrolled there
void MatrixApi::loadSearchHistory(const QString &roomId, int pages)
{
    QString token = mDb.loadSyncState("older_token:" + roomId);
    double since  = mDb.loadSyncState("history_from:" + roomId).toDouble();
    if (pages <= 0 || token.isEmpty() || token == "-") {
        emit searchExtended(roomId, !token.isEmpty() && token != "-", since, QString());
        return;
    }
    QNetworkReply *reply = mNam->get(buildRequest("/_matrix/client/v3/rooms/" + encodeRoomId(roomId) +
        "/messages?dir=b&limit=100&from=" + QString::fromLatin1(QUrl::toPercentEncoding(token))));
    reply->setProperty("roomId", roomId);
    reply->setProperty("token", token);
    reply->setProperty("pages", pages);
    connect(reply, SIGNAL(finished()), this, SLOT(onSearchHistoryReply()));
}

void MatrixApi::onSearchHistoryReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    QString roomId = reply->property("roomId").toString();
    QString token  = reply->property("token").toString();
    if (reply->error() != QNetworkReply::NoError) {
        emit searchExtended(roomId, true, mDb.loadSyncState("history_from:" + roomId).toDouble(),
                            tr("Could not load older messages: %1").arg(reply->errorString()));
        return;
    }
    // The chat may have loaded the same page meanwhile
    if (mDb.loadSyncState("older_token:" + roomId) == token) {
        QScriptValue json = mScript.globalObject().property("JSON");
        QScriptValue page = json.property("parse").call(json, QScriptValueList()
                                << QString::fromUtf8(reply->readAll()));
        if (mScript.hasUncaughtException() || !page.property("chunk").isArray()) {
            mScript.clearExceptions();
            emit searchExtended(roomId, false, mDb.loadSyncState("history_from:" + roomId).toDouble(),
                                tr("Could not load older messages."));
            return;
        }
        mDb.beginTransaction();
        storeHistoryPage(roomId, page);
        mDb.commitTransaction();
        if (mDb.loadSyncState("older_token:" + roomId) == token) // it would go on forever
            mDb.saveSyncState("older_token:" + roomId, "-");
    }
    loadSearchHistory(roomId, reply->property("pages").toInt() - 1);
}

static bool memberLess(const QVariant &a, const QVariant &b)
{
    QVariantMap x = a.toMap(), y = b.toMap();
    if (x["power"].toLongLong() != y["power"].toLongLong())
        return x["power"].toLongLong() > y["power"].toLongLong();
    if (x["invited"].toBool() != y["invited"].toBool()) return y["invited"].toBool();
    return x["name"].toString().toLower() < y["name"].toString().toLower();
}

void MatrixApi::onRoomDetailsReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (reply->property("detailsId").toInt() != mDetailsId) return; // there is a newer one
    QString roomId = reply->property("roomId").toString();
    QString part   = reply->property("part").toString();

    // A room without a topic, for example, answers with 404
    if (reply->error() == QNetworkReply::NoError)
        mDetails[part] = part == "members" ? parseRoomMembers(reply->readAll())
                                           : parseJson(reply->readAll());
    else if (part == "members")
        mDetails["problem"] = tr("Could not load the members: %1").arg(reply->errorString());
    if (--mDetailsMissing > 0) return;

    const QVariantMap power  = mDetails["m.room.power_levels"].toMap();
    const QVariantMap powers = power["users"].toMap();
    qint64 usual = power["users_default"].toLongLong();
    QVariantMap people = mDetails["members"].toMap();
    QVariantList members;
    foreach (const QString &userId, people.keys()) {
        QVariantMap content = people[userId].toMap();
        QString name = content["displayname"].toString().simplified();
        qint64 level = powers.contains(userId) ? powers[userId].toLongLong() : usual;
        QVariantMap member;
        member["userId"]  = userId;
        member["name"]    = name.isEmpty() ? userId : name;
        member["power"]   = level;
        member["role"]    = level >= 100 ? tr("Admin") : level >= 50 ? tr("Moderator") : QString();
        member["invited"] = content["membership"].toString() == "invite";
        member["own"]     = userId == mUserId;
        members.append(member);
    }
    qSort(members.begin(), members.end(), memberLess);

    qint64 ownPower = powers.contains(mUserId) ? powers[mUserId].toLongLong() : usual;
    QVariantMap details;
    details["members"]   = members;
    details["topic"]     = mDetails["m.room.topic"].toMap()["topic"].toString().trimmed();
    details["address"]   = mDetails["m.room.canonical_alias"].toMap()["alias"].toString();
    details["canInvite"] = ownPower >= power["invite"].toLongLong(); // 0 if it isn't there
    details["problem"]   = mDetails["problem"].toString();
    mDetails.clear();
    emit roomDetailsLoaded(roomId, details);
}

QString MatrixApi::notificationMode(const QString &roomId) const
{
    return mMutedRooms.contains(roomId) ? "none" : mMentionRooms.contains(roomId) ? "mentions" : "all";
}

// See applyPushRules() for the rules. The one that isn't wanted any more is deleted.
void MatrixApi::setNotificationMode(const QString &roomId, const QString &mode)
{
    if (mode == notificationMode(roomId) || mAccessToken.isEmpty()) return;
    bool wasMuted = mMutedRooms.remove(roomId), wasMentions = mMentionRooms.remove(roomId);
    QString id = encodeRoomId(roomId);
    QString muteRule = "/_matrix/client/v3/pushrules/global/override/" + id;
    QString roomRule = "/_matrix/client/v3/pushrules/global/room/" + id;

    QList<QNetworkReply*> replies;
    if (mode == "none") {
        mMutedRooms.insert(roomId);
        QVariantMap condition, rule;
        condition["kind"]    = QString("event_match");
        condition["key"]     = QString("room_id");
        condition["pattern"] = roomId;
        rule["conditions"]   = QVariantList() << condition;
        rule["actions"]      = QVariantList();
        replies << mNam->put(buildRequest(muteRule), stringifyJson(rule).toUtf8());
    } else if (wasMuted) {
        replies << mNam->deleteResource(buildRequest(muteRule));
    }
    if (mode == "mentions") {
        mMentionRooms.insert(roomId);
        QVariantMap rule;
        rule["actions"] = QVariantList();
        replies << mNam->put(buildRequest(roomRule), stringifyJson(rule).toUtf8());
    } else if (wasMentions) {
        replies << mNam->deleteResource(buildRequest(roomRule));
    }
    foreach (QNetworkReply *reply, replies) {
        reply->setProperty("roomId", roomId);
        connect(reply, SIGNAL(finished()), this, SLOT(onNotificationModeReply()));
    }
    saveMutes();
    emit notificationsChanged(roomId);
}

// Not a rule on the server, as nobody would remove it if the app isn't running by then
void MatrixApi::muteUntil(const QString &roomId, double until)
{
    mDb.saveSyncState("mute:" + roomId, until > 0 ? QString::number((qint64)until) : QString(""));
    // The row of the chat may have called this
    QMetaObject::invokeMethod(this, "notificationsChanged", Qt::QueuedConnection, Q_ARG(QString, roomId));
}

double MatrixApi::mutedUntil(const QString &roomId)
{
    qint64 until = mDb.loadSyncState("mute:" + roomId).toLongLong();
    return until > QDateTime::currentMSecsSinceEpoch() ? (double)until : 0;
}

void MatrixApi::onNotificationModeReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    // 404: the rule that should go wasn't there, or has another name
    if (reply->error() == QNetworkReply::NoError ||
        (httpStatus(reply) == 404 && reply->operation() == QNetworkAccessManager::DeleteOperation)) return;
    log("Could not change notifications: " + reply->errorString());
    emit actionFailed(tr("Could not change the notifications of this chat: %1")
                      .arg(serverError(reply, parseJson(reply->readAll()))));
    // Show what it really is
    QNetworkReply *rules = mNam->get(buildRequest("/_matrix/client/v3/pushrules/"));
    connect(rules, SIGNAL(finished()), this, SLOT(onPushRulesReply()));
}

void MatrixApi::inviteToRoom(const QString &roomId, const QString &address)
{
    if (address.trimmed().isEmpty()) return;
    QString userId = personAddress(address);
    if (userId.isEmpty()) {
        emit actionFailed(tr("That is not a valid address. It should look like @name:example.org"));
        return;
    }
    QVariantMap body;
    body["user_id"] = userId;
    QNetworkReply *reply = mNam->post(buildRequest("/_matrix/client/v3/rooms/" + encodeRoomId(roomId) +
                                                   "/invite"), stringifyJson(body).toUtf8());
    reply->setProperty("roomId", roomId);
    reply->setProperty("userId", userId);
    connect(reply, SIGNAL(finished()), this, SLOT(onInviteReply()));
}

void MatrixApi::onInviteReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    QString userId = reply->property("userId").toString();
    if (reply->error() == QNetworkReply::NoError)
        emit invited(reply->property("roomId").toString(), userId);
    else
        emit actionFailed(tr("Could not invite %1: %2").arg(userId)
                          .arg(serverError(reply, parseJson(reply->readAll()))));
}

static const int THREAD_SIZE = 100;

QVariantList MatrixApi::threadMessages(const QString &roomId, const QString &rootId)
{
    return mDb.loadThread(roomId, rootId, THREAD_SIZE);
}

void MatrixApi::loadThread(const QString &roomId, const QString &rootId)
{
    fetchQuotedMessage(roomId, rootId);
    QNetworkReply *reply = mNam->get(buildRequest("/_matrix/client/v1/rooms/" + encodeRoomId(roomId) +
        "/relations/" + QString::fromLatin1(QUrl::toPercentEncoding(rootId)) +
        "/m.thread?limit=" + QString::number(THREAD_SIZE)));
    reply->setProperty("roomId", roomId);
    reply->setProperty("rootId", rootId);
    connect(reply, SIGNAL(finished()), this, SLOT(onThreadReply()));
}

void MatrixApi::onThreadReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    QString roomId = reply->property("roomId").toString();
    if (reply->error() != QNetworkReply::NoError) {
        log("Could not load the thread: " + reply->errorString()); // what we have is shown
        return;
    }
    QScriptValue json = mScript.globalObject().property("JSON");
    QScriptValue page = json.property("parse").call(json, QScriptValueList()
                            << QString::fromUtf8(reply->readAll()));
    if (mScript.hasUncaughtException()) {
        mScript.clearExceptions();
        return;
    }
    QScriptValue chunk = page.property("chunk");
    int len = chunk.isArray() ? chunk.property("length").toInt32() : 0;
    mDb.beginTransaction();
    for (int i = len - 1; i >= 0; i--) // the newest comes first
        parseTimelineEvent(chunk.property(i), roomId);
    mDb.commitTransaction();
    emit threadLoaded(roomId, reply->property("rootId").toString());
}

// ---------------------------------------------------------------------------
// Typing
// ---------------------------------------------------------------------------

static const int TYPING_TIMEOUT = 30000; // the server forgets it after this
static const int TYPING_REPEAT  = 20000;
static const int TYPING_PAUSE   = 8000;

void MatrixApi::setTypingUsers(const QString &roomId, const QStringList &userIds)
{
    QStringList others = userIds;
    others.removeAll(mUserId);
    foreach (const QString &userId, userIds) {
        if (mBlocked.contains(userId)) others.removeAll(userId);
    }
    if (others == mTyping.value(roomId)) return;
    if (others.isEmpty()) mTyping.remove(roomId);
    else mTyping[roomId] = others;
    emit typingChanged(roomId);
}

QString MatrixApi::typingText(const QString &roomId)
{
    QStringList users = mTyping.value(roomId);
    if (users.isEmpty()) return QString();
    if (users.size() > 2) return tr("%1 people are typing...").arg(users.size());
    if (users.size() == 2)
        return tr("%1 and %2 are typing...").arg(memberName(roomId, users.at(0)))
                                            .arg(memberName(roomId, users.at(1)));
    return tr("%1 is typing...").arg(memberName(roomId, users.at(0)));
}

void MatrixApi::setShowTyping(bool show)
{
    if (show == showTyping()) return;
    if (!show) stopTyping();
    mSettings->setValue("showTyping", show);
    mSettings->sync();
    emit showTypingChanged();
}

void MatrixApi::setEnterSends(bool sends)
{
    if (sends == enterSends()) return;
    mSettings->setValue("enterSends", sends);
    mSettings->sync();
    emit enterSendsChanged();
}

static QStringList usualReactions()
{
    // Thumbs up, heart, tears of joy, surprise, crying, folded hands
    return QStringList() << QString::fromUtf8("\xF0\x9F\x91\x8D") << QString::fromUtf8("\xE2\x9D\xA4\xEF\xB8\x8F")
                         << QString::fromUtf8("\xF0\x9F\x98\x82") << QString::fromUtf8("\xF0\x9F\x98\xAE")
                         << QString::fromUtf8("\xF0\x9F\x98\xA2") << QString::fromUtf8("\xF0\x9F\x99\x8F");
}

QStringList MatrixApi::quickReactions() const
{
    QStringList usual = usualReactions();
    QStringList keys  = mSettings->value("quickReactions").toStringList();
    return keys.size() == usual.size() ? keys : usual;
}

void MatrixApi::setQuickReaction(int at, const QString &key)
{
    QStringList keys = quickReactions();
    if (at < 0 || at >= keys.size() || key.isEmpty() || keys.at(at) == key) return;
    int other = keys.indexOf(key);
    if (other >= 0) keys[other] = keys.at(at);
    keys[at] = key;
    mSettings->setValue("quickReactions", keys);
    mSettings->sync();
    emit quickReactionsChanged();
}

void MatrixApi::resetQuickReactions()
{
    mSettings->remove("quickReactions");
    mSettings->sync();
    emit quickReactionsChanged();
}

void MatrixApi::setCleanPhotos(bool clean)
{
    if (clean == cleanPhotos()) return;
    mSettings->setValue("cleanPhotos", clean);
    mSettings->sync();
    emit cleanPhotosChanged();
}

void MatrixApi::noteTyping(const QString &roomId)
{
    if (!showTyping() || mAccessToken.isEmpty() || roomId.isEmpty()) return;
    mTypingTimer->start(TYPING_PAUSE);
    if (mTypingRoom == roomId && mTypingSent.elapsed() < TYPING_REPEAT) return;
    if (mTypingRoom != roomId) {
        stopTyping();
        mTypingTimer->start(TYPING_PAUSE);
    }
    mTypingRoom = roomId;
    mTypingSent.start();
    sendTyping(roomId, true);
}

void MatrixApi::stopTyping()
{
    mTypingTimer->stop();
    if (mTypingRoom.isEmpty()) return;
    sendTyping(mTypingRoom, false);
    mTypingRoom.clear();
}

void MatrixApi::sendTyping(const QString &roomId, bool typing)
{
    QVariantMap body;
    body["typing"] = typing;
    if (typing) body["timeout"] = TYPING_TIMEOUT;
    QNetworkReply *reply = mNam->put(buildRequest("/_matrix/client/v3/rooms/" + encodeRoomId(roomId) +
        "/typing/" + QString::fromLatin1(QUrl::toPercentEncoding(mUserId))), stringifyJson(body).toUtf8());
    connect(reply, SIGNAL(finished()), reply, SLOT(deleteLater()));
}

void MatrixApi::sendMessage(const QString &roomId, const QString &body, const QString &txnId,
                            const QString &replyTo, const QString &threadRoot)
{
    if (mAccessToken.isEmpty()) return;
    stopTyping();

    OutgoingEvent ev;
    ev.roomId = roomId;
    ev.txnId  = txnId.isEmpty() ? QString::number(QDateTime::currentMSecsSinceEpoch()) : txnId;
    ev.content["msgtype"] = QString("m.text");
    ev.content["body"]    = body;
    addRelation(ev.content, replyTo, threadRoot);
    addMentions(ev.content, ev.txnId);
    queueEvent(ev);
}

// Take the place and the like out of a photo. Returns false if that didn't work.
static bool cleanPhoto(QByteArray &data)
{
    PhotoCleaner::Bytes in(data.constData(), data.constData() + data.size()), out;
    PhotoCleaner::Result result = PhotoCleaner::clean(in, out);
    if (result == PhotoCleaner::Failed) return false;
    if (result == PhotoCleaner::Cleaned)
        data = QByteArray((const char *)&out[0], (int)out.size());
    return true;
}

void MatrixApi::uploadFile(const QString &roomId, const QString &filePath, const QString &txnId,
                           const QString &replyTo, const QString &threadRoot, const QString &kind,
                           const QString &preview, const QString &caption)
{
    if (mAccessToken.isEmpty()) return;
    // Kept apart, as this can be called again for the same file once something it
    // waited for is there
    if (!caption.isEmpty()) {
        mCaptions[txnId] = caption;
        if (roomId == mTypingRoom) stopTyping();
    }
    WaitingUpload sending; // for sending it again if it fails
    sending.roomId     = roomId;
    sending.path       = filePath;
    sending.txnId      = txnId;
    sending.replyTo    = replyTo;
    sending.threadRoot = threadRoot;
    sending.kind       = kind;
    sending.preview    = preview;
    mUploads[txnId] = sending;

    QString localPath = filePath.startsWith("file://") ? filePath.mid(7) : filePath;
    qint64 fileSize = QFileInfo(localPath).size();
    qint64 limit = mUploadLimit > 0 ? qMin(mUploadLimit, MAX_FILE_SIZE) : MAX_FILE_SIZE;
    if (fileSize > limit) {
        failUpload(roomId, txnId, tr("This file is too large. It has %1 MB, and up to %2 MB can be sent.")
                   .arg(QString::number(fileSize / 1048576.0, 'f', 1))
                   .arg(QString::number(limit / 1048576)));
        return;
    }

    // Don't upload anything unencrypted until we know that's right
    if (!roomEncryptionKnown(roomId)) {
        WaitingUpload up;
        up.roomId   = roomId;
        up.path     = filePath;
        up.txnId    = txnId;
        up.duration = 0;
        up.voice    = false;
        up.kind     = kind;
        up.preview  = preview;
        up.replyTo    = replyTo;
        up.threadRoot = threadRoot;
        mWaitingUploads.append(up);
        checkRoomEncryption(roomId);
        return;
    }

    if (!preview.isEmpty() && !mPreviewInfos.contains(txnId)) {
        WaitingUpload video;
        video.roomId     = roomId;
        video.path       = filePath;
        video.txnId      = txnId;
        video.duration   = 0;
        video.voice      = false;
        video.replyTo    = replyTo;
        video.threadRoot = threadRoot;
        video.kind       = kind;
        video.preview    = preview;
        uploadPreview(video);
        return;
    }

    QString path = filePath;
    if (path.startsWith("file://")) path = path.mid(7);

    QFile *file = new QFile(path, this);
    if (!file->open(QIODevice::ReadOnly)) {
        log("Could not open file for upload: " + path);
        failUpload(roomId, txnId, tr("Could not read the file."));
        delete file;
        return;
    }

    QByteArray fileData = file->readAll();
    file->close();
    delete file;

    // Files are sent as they are, also if they are photos
    if (kind.isEmpty() && cleanPhotos() && !cleanPhoto(fileData)) {
        failUpload(roomId, txnId, tr("The location and camera data could not be removed from this photo, so it was not sent. You can turn that off in Settings, Chats and privacy."));
        return;
    }

    QString fileName = QFileInfo(path).fileName();
    log("Uploading a file (" + QString::number(fileData.size()) + " bytes)");
    setLoading(true);

    QString mime = "application/octet-stream";
    QString lower = path.toLower();
    if (lower.endsWith(".jpg") || lower.endsWith(".jpeg")) mime = "image/jpeg";
    else if (lower.endsWith(".png")) mime = "image/png";
    else if (lower.endsWith(".gif")) mime = "image/gif";
    if (!kind.isEmpty()) mime = mimeTypeOf(path);

    bool encrypt = mEncryptedRooms.contains(roomId);
    QByteArray uploadData = fileData;

    if (encrypt) {
        // Generate random AES-256 key and IV, encrypt file with AES-256-CTR
        QByteArray key = randomBytes(32);
        QByteArray iv  = randomBytes(8);
        if (key.isEmpty() || iv.isEmpty()) {
            failUpload(roomId, txnId, tr("Could not encrypt the attachment, so it was not sent."));
            return;
        }
        iv.append(QByteArray(8, 0)); // the counter half starts at zero
        QByteArray ciphertext;
        if (!aes256CtrCrypt(key, iv, fileData, ciphertext)) {
            failUpload(roomId, txnId, tr("Could not encrypt the attachment, so it was not sent."));
            return;
        }
        uploadData = ciphertext;

        // Stash key/iv on the reply so onUploadReply can build the file object
        log("Encrypting attachment for encrypted room " + roomId);
        QString encodedFileName = QString::fromAscii(QUrl::toPercentEncoding(fileName + ".encrypted"));
        QString endpoint = "/_matrix/media/v3/upload?filename=" + encodedFileName;
        QNetworkRequest req = buildRequest(endpoint);
        req.setHeader(QNetworkRequest::ContentTypeHeader, "application/octet-stream");
        req.setHeader(QNetworkRequest::ContentLengthHeader, QByteArray::number(uploadData.size()));

        QNetworkReply *reply = mNam->post(req, uploadData);
        reply->setProperty("roomId", roomId);
        reply->setProperty("filePath", path);
        reply->setProperty("fileName", fileName);
        reply->setProperty("mimeType", mime);
        if (!kind.isEmpty()) {
            reply->setProperty("msgType", kind);
            reply->setProperty("duration", (int)fileSize);
        }
        reply->setProperty("txnId", txnId);
        reply->setProperty("replyTo", replyTo);
        reply->setProperty("threadRoot", threadRoot);
        reply->setProperty("encrypted", true);
        reply->setProperty("encKey", QString::fromLatin1(key.toBase64()));
        reply->setProperty("encIv",  QString::fromLatin1(iv.toBase64()));
        reply->setProperty("origSize", (qint64)fileData.size());
        reply->setProperty("encHash", QString::fromLatin1(sha256Hash(ciphertext).toBase64()));
        connect(reply, SIGNAL(finished()), this, SLOT(onUploadReply()));
        return;
    }

    QString encodedFileName = QString::fromAscii(QUrl::toPercentEncoding(fileName));
    QString endpoint = "/_matrix/media/v3/upload?filename=" + encodedFileName;
    QNetworkRequest req = buildRequest(endpoint);

    req.setHeader(QNetworkRequest::ContentTypeHeader, mime);
    req.setHeader(QNetworkRequest::ContentLengthHeader, QByteArray::number(fileData.size()));

    QNetworkReply *reply = mNam->post(req, fileData);
    reply->setProperty("roomId", roomId);
    reply->setProperty("filePath", path);
    reply->setProperty("fileName", fileName);
    reply->setProperty("mimeType", mime);
    if (!kind.isEmpty()) {
        reply->setProperty("msgType", kind);
        reply->setProperty("duration", (int)fileSize);
    }
    reply->setProperty("txnId", txnId);
    reply->setProperty("replyTo", replyTo);
    reply->setProperty("threadRoot", threadRoot);
    reply->setProperty("encrypted", false);

    connect(reply, SIGNAL(finished()), this, SLOT(onUploadReply()));
}

void MatrixApi::sendVoiceMessage(const QString &roomId, const QString &filePath, int durationMs, const QString &txnId,
                                 const QVariantList &waveform, const QString &replyTo,
                                 const QString &threadRoot)
{
    if (mAccessToken.isEmpty()) return;
    WaitingUpload sending; // for sending it again if it fails
    sending.roomId     = roomId;
    sending.path       = filePath;
    sending.txnId      = txnId;
    sending.duration   = durationMs;
    sending.voice      = true;
    sending.waveform   = waveform;
    sending.replyTo    = replyTo;
    sending.threadRoot = threadRoot;
    mUploads[txnId] = sending;

    // Don't upload anything unencrypted until we know that's right
    if (!roomEncryptionKnown(roomId)) {
        WaitingUpload up;
        up.roomId   = roomId;
        up.path     = filePath;
        up.txnId    = txnId;
        up.duration = durationMs;
        up.waveform = waveform;
        up.voice    = true;
        up.replyTo    = replyTo;
        up.threadRoot = threadRoot;
        mWaitingUploads.append(up);
        checkRoomEncryption(roomId);
        return;
    }

    QString path = filePath;
    if (path.startsWith("file://")) path = path.mid(7);

    QFile *file = new QFile(path, this);
    if (!file->open(QIODevice::ReadOnly)) {
        log("Could not open file for voice upload: " + path);
        failUpload(roomId, txnId, tr("Could not read the recording."));
        delete file;
        return;
    }

    QByteArray fileData = file->readAll();
    file->close();
    delete file;

    bool opus = path.endsWith(".ogg");
    QString voiceName = opus ? "voice_note.ogg" : "voice_note.m4a";
    QString voiceMime = opus ? "audio/ogg" : "audio/mp4";

    log("Uploading voice message: " + path + " (" + QString::number(fileData.size()) + " bytes)");
    setLoading(true);

    bool encrypt = mEncryptedRooms.contains(roomId);
    QByteArray uploadData = fileData;

    if (encrypt) {
        QByteArray key = randomBytes(32);
        QByteArray iv  = randomBytes(8);
        if (key.isEmpty() || iv.isEmpty()) {
            failUpload(roomId, txnId, tr("Could not encrypt the attachment, so it was not sent."));
            return;
        }
        iv.append(QByteArray(8, 0)); // the counter half starts at zero
        QByteArray ciphertext;
        if (!aes256CtrCrypt(key, iv, fileData, ciphertext)) {
            failUpload(roomId, txnId, tr("Could not encrypt the attachment, so it was not sent."));
            return;
        }
        uploadData = ciphertext;

        QString endpoint = "/_matrix/media/v3/upload?filename=" + voiceName + ".encrypted";
        QNetworkRequest req = buildRequest(endpoint);
        req.setHeader(QNetworkRequest::ContentTypeHeader, "application/octet-stream");
        req.setHeader(QNetworkRequest::ContentLengthHeader, QByteArray::number(uploadData.size()));

        QNetworkReply *reply = mNam->post(req, uploadData);
        reply->setProperty("roomId", roomId);
        reply->setProperty("filePath", path);
        reply->setProperty("fileName", voiceName);
        reply->setProperty("waveform", waveform);
        reply->setProperty("mimeType", voiceMime);
        reply->setProperty("msgType", "m.audio");
        reply->setProperty("duration", durationMs);
        reply->setProperty("txnId", txnId);
        reply->setProperty("replyTo", replyTo);
        reply->setProperty("threadRoot", threadRoot);
        reply->setProperty("encrypted", true);
        reply->setProperty("encKey", QString::fromLatin1(key.toBase64()));
        reply->setProperty("encIv",  QString::fromLatin1(iv.toBase64()));
        reply->setProperty("origSize", (qint64)fileData.size());
        reply->setProperty("encHash", QString::fromLatin1(sha256Hash(ciphertext).toBase64()));
        connect(reply, SIGNAL(finished()), this, SLOT(onUploadReply()));
        return;
    }

    QString endpoint = "/_matrix/media/v3/upload?filename=" + voiceName;
    QNetworkRequest req = buildRequest(endpoint);
    req.setHeader(QNetworkRequest::ContentTypeHeader, voiceMime);
    req.setHeader(QNetworkRequest::ContentLengthHeader, QByteArray::number(fileData.size()));

    QNetworkReply *reply = mNam->post(req, fileData);
    reply->setProperty("roomId", roomId);
    reply->setProperty("filePath", path);
    reply->setProperty("fileName", voiceName);
    reply->setProperty("waveform", waveform);
    reply->setProperty("mimeType", voiceMime);
    reply->setProperty("msgType", "m.audio");
    reply->setProperty("duration", durationMs);
    reply->setProperty("txnId", txnId);
    reply->setProperty("replyTo", replyTo);
    reply->setProperty("threadRoot", threadRoot);
    reply->setProperty("encrypted", false);

    connect(reply, SIGNAL(finished()), this, SLOT(onUploadReply()));
}

void MatrixApi::failUpload(const QString &roomId, const QString &txnId, const QString &msg)
{
    log("Not sent, tid " + txnId + ": " + msg);
    if (!txnId.isEmpty() && mUploads.contains(txnId)) {
        FailedSend failed;
        failed.isUpload = true;
        failed.upload   = mUploads.value(txnId);
        failed.caption  = mCaptions.value(txnId);
        failed.mentions = mMentionsOut.value(txnId);
        failed.time     = QDateTime::currentMSecsSinceEpoch();
        mFailed[txnId]  = failed;
    }
    mUploads.remove(txnId);
    mCaptions.remove(txnId);
    mMentionsOut.remove(txnId);
    setLoading(false);
    setError(msg);
    emit messageFailed(roomId, txnId, msg);
}

// The preview goes first, as the message about the video has to say where it is. If
// this fails, the video is sent without one.
void MatrixApi::uploadPreview(const WaitingUpload &video)
{
    mPreviewUploads[video.txnId] = video;
    QFile file(video.preview);
    QByteArray data = file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    file.close();
    QSize size = QImageReader(video.preview).size();

    bool encrypt = mEncryptedRooms.contains(video.roomId);
    QByteArray key, iv, upload = data;
    if (encrypt && !data.isEmpty()) {
        key = randomBytes(32);
        iv  = randomBytes(8);
        if (key.isEmpty() || iv.isEmpty()) data.clear();
        iv.append(QByteArray(8, 0)); // the counter half starts at zero
        if (!data.isEmpty()) aes256CtrCrypt(key, iv, data, upload);
    }
    if (data.isEmpty()) {
        mPreviewUploads.remove(video.txnId);
        mPreviewInfos[video.txnId] = QVariantMap();
        uploadFile(video.roomId, video.path, video.txnId, video.replyTo, video.threadRoot,
                   video.kind, video.preview);
        return;
    }

    QNetworkRequest req = buildRequest("/_matrix/media/v3/upload?filename=preview.jpg" +
                                       QString(encrypt ? ".encrypted" : ""));
    req.setHeader(QNetworkRequest::ContentTypeHeader,
                  encrypt ? "application/octet-stream" : "image/jpeg");
    req.setHeader(QNetworkRequest::ContentLengthHeader, QByteArray::number(upload.size()));
    QNetworkReply *reply = mNam->post(req, upload);
    reply->setProperty("txnId", video.txnId);
    reply->setProperty("size", data.size());
    reply->setProperty("w", size.width());
    reply->setProperty("h", size.height());
    if (encrypt) {
        reply->setProperty("encKey",  key);
        reply->setProperty("encIv",   iv);
        reply->setProperty("encHash", sha256Hash(upload));
    }
    connect(reply, SIGNAL(finished()), this, SLOT(onPreviewUploadReply()));
}

void MatrixApi::onPreviewUploadReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    QString txnId = reply->property("txnId").toString();
    if (!mPreviewUploads.contains(txnId)) return;
    WaitingUpload video = mPreviewUploads.take(txnId);

    QVariantMap about; // goes into "info" of the video
    QString url = reply->error() == QNetworkReply::NoError
                  ? parseJson(reply->readAll())["content_uri"].toString() : QString();
    if (!url.isEmpty()) {
        QVariantMap info;
        info["mimetype"] = QString("image/jpeg");
        info["size"]     = reply->property("size").toInt();
        if (reply->property("w").toInt() > 0) {
            info["w"] = reply->property("w").toInt();
            info["h"] = reply->property("h").toInt();
        }
        about["thumbnail_info"] = info;
        QByteArray key = reply->property("encKey").toByteArray();
        if (key.isEmpty())
            about["thumbnail_url"] = url;
        else
            about["thumbnail_file"] = buildEncryptedFileInfo(url, key, reply->property("encIv").toByteArray(),
                reply->property("encHash").toByteArray(), info["size"].toInt(), "image/jpeg")["file"];
        QFile::copy(video.preview, mediaCachePath(url)); // for our own chat
    } else {
        log("Could not upload the preview: " + reply->errorString());
    }
    mPreviewInfos[txnId] = about;
    uploadFile(video.roomId, video.path, video.txnId, video.replyTo, video.threadRoot,
               video.kind, video.preview);
}

void MatrixApi::onUploadLimitReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (reply->error() == QNetworkReply::NoError)
        mUploadLimit = parseJson(reply->readAll())["m.upload.size"].toLongLong();
    log("Upload limit: " + QString::number(mUploadLimit));
}

void MatrixApi::onUploadReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    setLoading(false);

    int statusCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    QByteArray responseData = reply->readAll();
    QString responseStr = QString::fromUtf8(responseData);

    log("Upload response HTTP " + QString::number(statusCode) + ": " + responseStr);

    QString roomId = reply->property("roomId").toString();
    QString fileName = reply->property("fileName").toString();
    QString msgType = reply->property("msgType").toString();
    QString mimeType = reply->property("mimeType").toString();
    QString txnId = reply->property("txnId").toString();
    bool encrypted = reply->property("encrypted").toBool();
    if (msgType.isEmpty()) msgType = "m.image";

    if (reply->error() != QNetworkReply::NoError) {
        log("Upload failed error: " + reply->errorString());
        QString offline = offlineError(reply);
        failUpload(roomId, txnId, !offline.isEmpty() ? offline : statusCode == 413
                   ? tr("Your server does not accept files of this size.")
                   : tr("Could not upload the file: %1").arg(reply->errorString()));
        return;
    }

    QVariantMap obj = parseJson(responseData);
    QString contentUri = obj["content_uri"].toString();

    if (contentUri.isEmpty()) {
        log("Upload succeeded but content_uri is empty");
        failUpload(roomId, txnId, tr("Could not upload the file: the server sent an invalid reply."));
        return;
    }

    log("Upload successful: " + contentUri);
    mUploads.remove(txnId);

    // Keep our own copy: the one on the server may be encrypted, and we don't
    // store the key for media we send
    QFile::copy(reply->property("filePath").toString(), mediaCachePath(contentUri));

    QString tid = txnId;
    if (tid.isEmpty())
        tid = QString::number(QDateTime::currentMSecsSinceEpoch());

    // Build the message content
    QVariantMap content;
    content["msgtype"] = msgType;
    content["body"]    = fileName;

    if (encrypted) {
        // Build the encrypted file object per Matrix spec
        QByteArray key = QByteArray::fromBase64(reply->property("encKey").toString().toLatin1());
        QByteArray iv  = QByteArray::fromBase64(reply->property("encIv").toString().toLatin1());
        QByteArray hash = QByteArray::fromBase64(reply->property("encHash").toString().toLatin1());
        qint64 origSize = reply->property("origSize").toLongLong();

        QVariantMap fileInfo = buildEncryptedFileInfo(contentUri, key, iv, hash,
                                                       origSize, mimeType);
        content["file"] = fileInfo["file"];
        content["info"] = fileInfo["info"];

        if (msgType == "m.audio") {
            QVariantMap info = content["info"].toMap();
            info["duration"] = reply->property("duration").toInt();
            content["info"] = info;
        }
    } else {
        content["url"] = contentUri;
        QVariantMap info;
        info["mimetype"] = mimeType;
        if (msgType == "m.audio") {
            info["duration"] = reply->property("duration").toInt();
        }
        if (isFile(msgType))
            info["size"] = reply->property("duration").toInt();
        content["info"] = info;
    }
    QString caption = mCaptions.take(txnId);
    if (!caption.isEmpty())
        content["body"] = caption;
    if (!caption.isEmpty() || isFile(msgType))
        content["filename"] = fileName;
    if (msgType == "m.video") {
        VideoInfo video = VideoInfo::read(reply->property("filePath").toString());
        QVariantMap info = content["info"].toMap();
        if (video.durationMs > 0) info["duration"] = video.durationMs;
        if (video.width > 0 && video.height > 0) {
            info["w"] = video.width;
            info["h"] = video.height;
        }
        QVariantMap preview = mPreviewInfos.take(tid);
        foreach (const QString &key, preview.keys())
            info[key] = preview[key];
        content["info"] = info;
    }

    if (msgType == "m.audio") {
        // Marks it as a voice message (MSC3245) rather than a music file
        QVariantMap audio;
        audio["duration"] = reply->property("duration").toInt();
        // Some clients only show their voice player if there is a waveform
        QVariantList waveform = reply->property("waveform").toList();
        if (!waveform.isEmpty())
            audio["waveform"] = waveform;
        content["org.matrix.msc1767.audio"] = audio;
        content["org.matrix.msc3245.voice"] = QVariantMap();
    } else if (msgType == "m.image") {
        QSize size = QImageReader(reply->property("filePath").toString()).size();
        if (size.isValid()) {
            QVariantMap info = content["info"].toMap();
            info["w"] = size.width();
            info["h"] = size.height();
            content["info"] = info;
        }
    }

    addRelation(content, reply->property("replyTo").toString(),
                reply->property("threadRoot").toString());
    addMentions(content, tid);

    OutgoingEvent ev;
    ev.roomId   = roomId;
    ev.txnId    = tid;
    ev.content  = content;
    ev.url      = contentUri;
    ev.duration = reply->property("duration").toInt();
    queueEvent(ev);
}

void MatrixApi::sendMediaMessage(const QString &roomId, const QString &mxcUri, const QString &filename, const QString &mimetype, const QString &txnId)
{
    // Kept for backwards compatibility - new code path is in onUploadReply
    Q_UNUSED(roomId); Q_UNUSED(mxcUri); Q_UNUSED(filename); Q_UNUSED(mimetype); Q_UNUSED(txnId);
    log("WARNING: sendMediaMessage called - use onUploadReply flow instead");
}


void MatrixApi::onSendReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();

    QString roomId = reply->property("roomId").toString();
    QString txnId  = reply->property("txnId").toString();
    QString body   = reply->property("body").toString();
    QString msgType = reply->property("msgType").toString();
    QString url    = reply->property("url").toString();
    int duration   = reply->property("duration").toInt();
    QString early  = mSending.take(txnId); // then it was sent, whatever the answer is
    OutgoingEvent ev = mSendingEvents.take(txnId);

    if (reply->error() != QNetworkReply::NoError && early.isEmpty()) {
        QByteArray errorData = reply->readAll();
        QString errorBody = QString::fromUtf8(errorData);
        log("Send error: " + reply->errorString() + " Body: " + errorBody);
        if (httpStatus(reply) == 429 && ++ev.tries < 5) {
            // Too much at once. It stays as being sent, and goes out when the server says so.
            int delay = qBound(1000, parseJson(errorData)["retry_after_ms"].toInt(), 60000);
            log("The server is busy, again in " + QString::number(delay) + " ms, tid: " + txnId);
            mDelayed << ev;
            QTimer::singleShot(delay, this, SLOT(sendDelayed()));
            return;
        }
        keepFailed(ev);
        QString msg = offlineError(reply);
        if (msg.isEmpty()) msg = tr("Failed to send message: %1").arg(roomError(reply, errorData));
        setError(msg);
        emit messageFailed(roomId, txnId, msg);
    } else {
        QByteArray data = reply->readAll();
        QVariantMap obj = parseJson(data);
        QString eventId = early.isEmpty() ? obj["event_id"].toString() : early;
        QString target  = reply->property("editTarget").toString();
        if (!eventId.isEmpty()) {
            QVariantMap formatted;
            formatted["format"]         = reply->property("format");
            formatted["formatted_body"] = reply->property("formatted");
            saveFormat(roomId, eventId, formatted, reply->property("encrypted").toBool());
        }
        if (!eventId.isEmpty() && !target.isEmpty()) {
            // The sync brings it again, which changes nothing
            mDb.saveEdit(roomId, eventId, target, mUserId, body, QDateTime::currentMSecsSinceEpoch(),
                         reply->property("encrypted").toBool());
            refreshEdits(roomId, target);
        } else if (!eventId.isEmpty()) {
            if (early.isEmpty()) mSentEventIds.insert(eventId);
            mDb.saveMessage(roomId, eventId, mUserId, body, QDateTime::currentMSecsSinceEpoch(), msgType, url, duration);
            QVariantMap content;
            content["m.relates_to"] = reply->property("relation");
            saveRelation(roomId, eventId, content);
            content["info"] = reply->property("info");
            if (msgType == "m.video") saveThumbnail(eventId, content);
            emit messageSent(roomId, txnId, eventId);
            emit roomPreviewChanged(roomId);
        }
        log("Message sent OK, event_id: " + eventId + " tid: " + txnId);
    }
}

// One for each call. None are left if the account was changed meanwhile.
void MatrixApi::sendDelayed()
{
    if (!mDelayed.isEmpty()) queueEvent(mDelayed.takeFirst());
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

QNetworkRequest MatrixApi::buildRequest(const QString &endpoint)
{
    QString base = mHomeserver;
    while (base.endsWith("/")) base.chop(1);
    
    // We use fromEncoded to ensure that we don't double-encode the already-encoded endpoint parts.
    // The endpoint must have been constructed using encodeRoomId() where appropriate.
    QUrl url = QUrl::fromEncoded((base + endpoint).toUtf8());
    
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");

    if (!mAccessToken.isEmpty())
        req.setRawHeader("Authorization", ("Bearer " + mAccessToken).toUtf8());

    return req;
}

// Only reports the problem. Never call reply->ignoreSslErrors() here: the
// request must fail before the access token or password is sent.
void MatrixApi::onSslErrors(QNetworkReply *reply, const QList<QSslError> &errors)
{
    QStringList reasons;
    foreach (const QSslError &e, errors) {
        log("TLS error for " + reply->url().host() + ": " + e.errorString() +
            " (" + e.certificate().subjectInfo(QSslCertificate::CommonName) + ")");
        if (!reasons.contains(e.errorString()))
            reasons << e.errorString();
    }
    if (mSslErrorShown) return;
    mSslErrorShown = true;
    emit secureConnectionFailed(
        tr("The app could not confirm that it is really talking to %1, so it did not connect.\n\nCheck that your phone's date is right, or try another network.\n\nReason: %2")
        .arg(reply->url().host()).arg(reasons.join("; ")));
}

void MatrixApi::setRecoveryKey(const QString &key)
{
    if (mRecoveryKey != key) {
        mRecoveryKey = key;
        emit recoveryKeyChanged();
    }
}

void MatrixApi::setBackupPassphrase(const QString &pass)
{
    if (mBackupPassphrase != pass) {
        mBackupPassphrase = pass;
        emit backupPassphraseChanged();
    }
}

void MatrixApi::importBackupFile(const QString &filePath, const QString &passphrase)
{
    QString path = filePath;
    if (path.startsWith("file://"))
        path = path.mid(7);

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        setError(tr("Could not open backup file: %1").arg(path));
        return;
    }

    QByteArray content = file.readAll();
    file.close();

    log("Importing backup file: " + QFileInfo(path).fileName() + " with passphrase");

    // Matrix export files have header/footer like:
    // -----BEGIN MEGOLM SESSION DATA-----
    // ... base64 data encrypted with passphrase (PBKDF2 + AES-256-CBC) ...
    // -----END MEGOLM SESSION DATA-----
    //
    // Full decryption requires PBKDF2 (not exposed by libolm) and AES-256-CBC
    // with a passphrase-derived key. This is a known limitation.
    //
    // For now, inform the user that this format is not yet supported and
    // suggest using the cloud backup restore instead (Settings > Security).

    setError(tr("Manual backup file import is not yet supported. Please use the cloud backup restore with your recovery key instead."));
}

void MatrixApi::setError(const QString &msg)
{
    mErrorMessage = msg;
    if (!msg.isEmpty())
        mSuccessMessage.clear();
    emit errorMessageChanged();
    emit successMessageChanged();
}

void MatrixApi::setSuccessMessage(const QString &msg)
{
    mSuccessMessage = msg;
    if (!msg.isEmpty())
        mErrorMessage.clear();
    emit successMessageChanged();
    emit errorMessageChanged();
}

void MatrixApi::setLoading(bool loading)
{
    if (mLoading != loading) {
        mLoading = loading;
        emit loadingChanged();
    }
}
