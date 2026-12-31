#include "MatrixClient.hpp"
#include "AppId.hpp"
#include "Pin.hpp"
#include "MatrixApi.hpp"
#include "VoiceRecorder.hpp"
#include "VoicePlayer.hpp"
#include "ChatBackground.hpp"
#include "Emoji.hpp"
#include "PhoneBook.hpp"
#include "Call.hpp"
#include "KeyStore.hpp"
#include "LogFile.hpp"
#include "ServiceLink.hpp"
#include "NetworkWatch.hpp"
#include "Notifier.hpp"
#include "HubTab.hpp"
#include "OtherAccounts.hpp"
#include "VideoPreview.hpp"
#include "Driver.hpp"

#include <bb/cascades/Application>
#include <bb/cascades/QmlDocument>
#include <QDeclarativeError>
#include <bb/cascades/AbstractPane>
#include <bb/cascades/Page>
#include <bb/cascades/SceneCover>
#include <bb/cascades/Container>
#include <bb/cascades/Label>
#include <bb/cascades/ImageView>
#include <bb/IconBadge>
#include <bb/PackageInfo>
#include <bb/cascades/ScreenIdleMode>
#include <bb/cascades/Window>
#include <bb/device/DisplayInfo>
#include <bb/device/HardwareInfo>
#include <bb/system/Clipboard>
#include <bb/system/InvokeReplyError>
#include <bb/system/InvokeRequest>
#include <bb/system/InvokeTargetReply>
#include <QDir>
#include <QFile>
#include <QRegExp>
#include <QSettings>
#include <QTimer>
#include <QUrl>

// In BB10 Cascades, QmlDocument's setContextProperty only takes QObject*
// To set QVariant values, we need the DeclarativeContext
#include <QtDeclarative/QDeclarativeContext>
#include <QtDeclarative/qdeclarative.h>

using namespace bb::cascades;
using namespace bb::system;

MatrixClient::MatrixClient(QObject *parent)
    : QObject(parent)
    , mQml(0)
    , mRoot(0)
    , mRequestedAccount(0)
    , mOpenAfterCall(false)
    , mBadge(-1)
    , mCover(0)
    , mCoverText(0)
    , mCall(0)
{
    qmlRegisterType<MatrixApi>(APP_ID, 1, 0, "MatrixApi");

    // Create the API object - QML will call into this
    mApi = new MatrixApi(this);

    // Create player and recorder here so they are ready before QML loads
    mRecorder = new VoiceRecorder(this);
    mPlayer = new VoicePlayer(this);
    mBackground = new ChatBackground(this);
    mNotifier = new Notifier(this);
    connect(mApi, SIGNAL(messagesArrived(QString,QString,QString)),
            this, SLOT(onMessagesArrived(QString,QString,QString)));
    connect(mApi, SIGNAL(roomRead(QString)), this, SLOT(onRoomRead(QString)));
    connect(mApi, SIGNAL(loggedOut()), this, SLOT(onLoggedOut()));
    connect(mApi, SIGNAL(accountSwitchDone(bool)), this, SLOT(onAccountSwitchDone(bool)));
    connect(mApi, SIGNAL(loggedOut()), mBackground, SLOT(reset())); // it may be a private photo
    connect(mApi, SIGNAL(accountChanged()), mBackground, SLOT(reload()));
    mBadgeTimer.setSingleShot(true);
    mBadgeTimer.setInterval(300);
    connect(&mBadgeTimer, SIGNAL(timeout()), this, SLOT(updateBadge()));
    connect(mApi, SIGNAL(roomsReceived(QVariantList)), &mBadgeTimer, SLOT(start()));
    connect(mApi, SIGNAL(roomListChanged()),           &mBadgeTimer, SLOT(start()));
    connect(mApi, SIGNAL(roomPreviewChanged(QString)), &mBadgeTimer, SLOT(start()));
    connect(mApi, SIGNAL(roomRead(QString)),           &mBadgeTimer, SLOT(start()));
    connect(mApi, SIGNAL(invitesChanged()),            &mBadgeTimer, SLOT(start()));
    connect(mApi, SIGNAL(accountChanged()),            &mBadgeTimer, SLOT(start()));
    connect(mNotifier, SIGNAL(backgroundChanged(bool)), mApi, SLOT(setInBackground(bool)));
    mHub = new HubConnection(this);
    connect(mHub, SIGNAL(ready()), mNotifier, SLOT(useOwnHubTab()));
    connect(mHub, SIGNAL(message(QString)), mApi, SLOT(addToLog(QString)));
    connect(mHub->worker(), SIGNAL(alertFailed(QVariantMap)), this, SLOT(onHubAlertFailed(QVariantMap)));
    mApi->addToLog(mNotifier->settings());
    mHubTab = new HubTab(mApi, mHub, this);
    mService = new ServiceLink(this);
    connect(mService, SIGNAL(message(QString)), mApi, SLOT(addToLog(QString)));
    mOthers = new OtherAccounts(mApi, mHub, this);
    connect(mOthers, SIGNAL(messagesArrived(int,QString,QString,QString)),
            this, SLOT(onOtherMessagesArrived(int,QString,QString,QString)));
    connect(mOthers, SIGNAL(roomRead(int,QString)), mNotifier, SLOT(clear(int,QString)));
    connect(mOthers, SIGNAL(changed()), &mBadgeTimer, SLOT(start()));
    connect(mOthers, SIGNAL(pinged()), mNotifier, SLOT(buzz()));
    connect(mApi, SIGNAL(pinged(QString)), mNotifier, SLOT(buzz()));
    mNetwork = new NetworkWatch(this);
    connect(mNetwork, SIGNAL(message(QString)), mApi, SLOT(addToLog(QString)));
    connect(mNetwork, SIGNAL(changed(bool)), mApi, SLOT(onNetworkChanged(bool)));
    connect(mNetwork, SIGNAL(changed(bool)), mOthers, SLOT(onNetworkChanged(bool)));
    if (!mNetwork->online()) {
        mApi->onNetworkChanged(false);
        mOthers->onNetworkChanged(false);
    }
    mOthers->update();
    mApi->setVoicePlayer(mPlayer);
    mApi->setVoiceRecorder(mRecorder);

    connect(&mInvokeManager, SIGNAL(invoked(const bb::system::InvokeRequest&)),
            this, SLOT(onInvoked(const bb::system::InvokeRequest&)));

    // Load the main UI immediately on direct launch.
    // A zero-interval single-shot timer defers until the event loop starts,
    // giving InvokeManager a chance to fire first if this is an invoke launch.
    QTimer::singleShot(0, this, SLOT(onDirectLaunch()));
}

MatrixClient::~MatrixClient()
{
    delete mOthers; // while the rest is still there
}

// A file name from someone else, without anything that could lead out of the folder
static QString safeFileName(const QString &name)
{
    QString safe;
    foreach (const QChar &c, name.section('\n', 0, 0)) {
        bool bad = c.unicode() < 0x20 || c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' ||
                   c == '"' || c == '<' || c == '>' || c == '|';
        safe += bad ? QChar('_') : c;
    }
    safe = safe.trimmed();
    while (safe.startsWith('.')) safe.remove(0, 1);
    if (safe.size() > 100) { // keep the ending, which says what it is
        QString ending = safe.contains('.') ? "." + safe.section('.', -1).left(10) : QString();
        safe = safe.left(100 - ending.size()) + ending;
    }
    return safe.isEmpty() ? QString("File") : safe;
}

static bool sameFile(const QString &a, const QString &b)
{
    QFile first(a), second(b);
    if (first.size() != second.size() || !first.open(QIODevice::ReadOnly) ||
        !second.open(QIODevice::ReadOnly)) return false;
    while (!first.atEnd()) {
        if (first.read(65536) != second.read(65536)) return false;
    }
    return true;
}

void MatrixClient::copyText(const QString &text)
{
    bb::system::Clipboard clipboard;
    clipboard.clear();
    clipboard.insert("text/plain", text.toUtf8());
}

void MatrixClient::wait(int ms, const QString &what)
{
    QTimer *timer = new QTimer(this);
    timer->setSingleShot(true);
    timer->setProperty("what", what);
    connect(timer, SIGNAL(timeout()), this, SLOT(onWaited()));
    timer->start(ms);
}

void MatrixClient::onWaited()
{
    QString what = sender()->property("what").toString();
    sender()->deleteLater();
    emit waited(what);
}

// Copy a file to where other apps can see it. If it was saved there before, that one
// is used again. Returns where it is, or empty if it could not be saved.
static QString saveCopy(const QString &source, const QString &folder, const QString &name)
{
    // One that we sent is there already
    if (source.startsWith("/accounts/1000/shared/")) return source;
    int dot = name.lastIndexOf('.');
    QString base   = dot > 0 ? name.left(dot) : name;
    QString ending = dot > 0 ? name.mid(dot) : QString();
    QDir().mkpath(folder);
    QString target = folder + "/" + name;
    for (int i = 2; QFile::exists(target) && !sameFile(source, target); i++)
        target = folder + "/" + base + " (" + QString::number(i) + ")" + ending;
    return QFile::exists(target) || QFile::copy(source, target) ? target : QString();
}

void MatrixClient::savePhoto(const QString &path, const QString &name)
{
    QString source = path.startsWith("file://") ? path.mid(7) : path;
    if (source.startsWith("/accounts/1000/shared/")) {
        emit fileSaved(tr("This photo is on your phone already."));
        return;
    }
    // The gallery goes by the ending, so it has to be right, whatever the name says
    QFile file(source);
    QByteArray start = file.open(QIODevice::ReadOnly) ? file.read(12) : QByteArray();
    file.close();
    QString ending = start.startsWith("\x89PNG") ? ".png" : start.startsWith("GIF8") ? ".gif"
                   : start.mid(8, 4) == "WEBP" ? ".webp" : start.startsWith("BM") ? ".bmp" : ".jpg";
    QString base = safeFileName(name);
    if (base.contains('.')) base = base.left(base.lastIndexOf('.'));
    // The name can also be a text that was written with it
    if (base.isEmpty() || base.size() > 60 || base == "File" || base == MatrixApi::tr("File")) base = "Photo";
    QString target = saveCopy(source, "/accounts/1000/shared/photos/Pingberry", base + ending);
    if (target.isEmpty())
        emit fileFailed(tr("The photo could not be saved. Is there enough space on the phone?"));
    else
        emit fileSaved(tr("Saved in Photos, Pingberry."));
}

void MatrixClient::saveLog()
{
    // Also from before the last start, unless the file could not be written
    QByteArray log = LogFile::read();
    if (log.isEmpty()) log = mApi->debugLog().toUtf8();
    QByteArray text = "Pingberry " + bb::PackageInfo().version().toUtf8() + "\n\n" +
                      KeyStore::history().join("\n").toUtf8() + "\n\n" + log;
    text += "\n\n==== While the app was closed\n\n" + LogFile::readOther("pingberry-service.log");
    QString folder("/accounts/1000/shared/downloads/Pingberry");
    QDir().mkpath(folder);
    QFile file(folder + "/pingberry-log.txt");
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(text) == text.size() && file.flush())
        emit fileSaved(tr("Saved in Downloads, Pingberry, as pingberry-log.txt."));
    else
        emit fileFailed(tr("The log could not be saved: %1").arg(file.errorString()));
}

static const char *OPENED_FILES = "/accounts/1000/shared/downloads/Pingberry";

double MatrixClient::openedSize() const
{
    double size = 0;
    foreach (const QFileInfo &file, QDir(OPENED_FILES).entryInfoList(QDir::Files))
        size += file.size();
    return size;
}

void MatrixClient::clearOpened()
{
    foreach (const QString &name, QDir(OPENED_FILES).entryList(QDir::Files))
        QFile::remove(QString(OPENED_FILES) + "/" + name);
}

void MatrixClient::openFile(const QString &path, const QString &name)
{
    QString source = path.startsWith("file://") ? path.mid(7) : path;
    QString target = saveCopy(source, "/accounts/1000/shared/downloads/Pingberry", safeFileName(name));
    if (target.isEmpty()) {
        emit fileFailed(tr("The file could not be saved. Is there enough space on the phone?"));
        return;
    }

    InvokeRequest request;
    request.setAction("bb.action.OPEN");
    request.setMimeType(MatrixApi::mimeType(target));
    request.setUri(QUrl::fromLocalFile(target));
    InvokeTargetReply *reply = mInvokeManager.invoke(request);
    if (!reply) {
        emit fileFailed(tr("The file is saved in Downloads, Pingberry, but could not be opened."));
        return;
    }
    reply->setParent(this);
    connect(reply, SIGNAL(finished()), this, SLOT(onFileOpened()));
}

void MatrixClient::onFileOpened()
{
    InvokeTargetReply *reply = qobject_cast<InvokeTargetReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (reply->error() == InvokeReplyError::None) return;
    mApi->addToLog("Could not open a file, error " + QString::number((int)reply->error()));
    emit fileFailed(reply->error() == InvokeReplyError::NoTarget
        ? tr("No app on this phone can open this kind of file. It is saved in Downloads, Pingberry.")
        : tr("The file is saved in Downloads, Pingberry, but could not be opened."));
}

QString MatrixClient::phonePin() const
{
    QString pin = bb::device::HardwareInfo().pin().trimmed().toUpper(); // 0x2BF1C34A
    if (pin.startsWith("0X")) pin.remove(0, 2);
    if (pin.isEmpty()) return QString();
    pin = pin.rightJustified(8, '0');
    return Pin::toName(pin).isEmpty() ? QString() : pin;
}

QString MatrixClient::saveRecoveryFile(const QString &userId, const QString &text)
{
    const QString folder("/accounts/1000/shared/documents");
    const QString name = "pingberry-recovery-key-" + safeFileName(Pin::shownName(userId)) + ".txt";
    const QByteArray data = text.toUtf8();
    QDir().mkpath(folder);
    QFile file(folder + "/" + name);
    bool written = file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(data) == data.size() && file.flush();
    file.close();
    QFile check(folder + "/" + name);
    if (written && file.error() == QFile::NoError && check.open(QIODevice::ReadOnly) && check.readAll() == data) return name;
    mApi->addToLog("The recovery key could not be saved as a file: " + file.errorString());
    return QString();
}

bool MatrixClient::welcomeSeen() const
{
    return QSettings(APP_ID, "accounts").value("welcomeSeen", false).toBool();
}

void MatrixClient::setWelcomeSeen()
{
    QSettings(APP_ID, "accounts").setValue("welcomeSeen", true);
}

QVariantList MatrixClient::licenseText() const
{
    QVariantList paragraphs;
    QFile file("app/native/assets/licenses/licenses.txt");
    if (!file.open(QIODevice::ReadOnly)) {
        paragraphs << tr("The licenses could not be read. The app's own is at gnu.org/licenses/gpl-3.0.html");
        return paragraphs;
    }
    // The lines are broken for a wide screen, so join them again
    foreach (const QString &part, QString::fromUtf8(file.readAll()).split(QRegExp("\\n\\s*\\n"), QString::SkipEmptyParts))
        paragraphs << part.simplified();
    return paragraphs;
}

bool MatrixClient::whenClosed() const
{
    return ServiceLink::enabled();
}

void MatrixClient::setWhenClosed(bool on)
{
    if (on == whenClosed()) return;
    mService->setEnabled(on);
    emit whenClosedChanged();
}

bool MatrixClient::allActive() const
{
    return OtherAccounts::enabled();
}

void MatrixClient::setAllActive(bool active)
{
    if (active == allActive()) return;
    mOthers->setEnabled(active);
    emit allActiveChanged();
}

int MatrixClient::unreadIn(int account) const
{
    return mOthers->unread(account);
}

bool MatrixClient::hubExcluded(int account) const
{
    return AccountFiles(account).hubExcluded();
}

void MatrixClient::setHubExcluded(int account, bool excluded)
{
    if (excluded == hubExcluded(account)) return;
    AccountFiles(account).setHubExcluded(excluded);
    if (account == mApi->accountNumber()) mHubTab->refreshExcluded();
    else mOthers->refreshHub(account);
}

void MatrixClient::onMessagesArrived(const QString &roomId, const QString &title, const QString &text)
{
    // The Hub does it if it can, as the LED doesn't blink for what Notifier sends
    if (!mNotifier->inBackground()) return;
    mApi->addToLog(mNotifier->settings());
    if (mHubTab->alert(roomId)) return;
    mNotifier->show(mApi->accountNumber(), roomId, title, text, false);
}

void MatrixClient::onHubAlertFailed(const QVariantMap &item)
{
    mNotifier->show(item["account"].toInt(), item["roomId"].toString(), item["name"].toString(),
                    item["text"].toString(), true);
}

void MatrixClient::onOtherMessagesArrived(int account, const QString &roomId, const QString &title,
                                          const QString &text)
{
    if (mOthers->alertInHub(account, roomId)) return;
    // Say for whom it is, as "Anna (to ben)"
    QString name = Pin::shownName(AccountFiles(account).userId());
    mNotifier->show(account, roomId, title + " (to " + name + ")", text, true);
}

// Only while the app isn't on screen, as its page for the call opens by itself
void MatrixClient::onCallNoticed(int account, const QString &roomId, const QString &title, const QString &text)
{
    const bool other = account != mApi->accountNumber();
    mNotifier->show(account, roomId, other ? tr("%1 (to %2)").arg(title).arg(Pin::shownName(AccountFiles(account).userId()))
                                           : title, text, false);
}

// The screen stays on during a call
void MatrixClient::onCallChanged()
{
    Call *call = qobject_cast<Call*>(sender());
    if (call) {
        Application::instance()->mainWindow()->setScreenIdleMode(call->active() ? ScreenIdleMode::KeepAwake
                                                                                          : ScreenIdleMode::Normal);
        // A missed call stays on the cover until the app is opened (onForeground)
        if (call->phase() == "ended" && call->state() == Call::tr("Missed call"))
            mMissedFrom = call->name();
        if (call->phase() == "ended" && mOpenAfterCall) {
            mOpenAfterCall = false;
            openRoom(mRequestedAccount, mRequestedRoom);
        }
    }
}

void MatrixClient::onRoomRead(const QString &roomId)
{
    mNotifier->clear(mApi->accountNumber(), roomId);
}

void MatrixClient::onLoggedOut()
{
    mNotifier->clearAll(mApi->accountNumber());
}

// Open a chat of any account. The UI asks for it once it shows that account's rooms.
void MatrixClient::openRoom(int account, const QString &roomId)
{
    mRequestedRoom    = roomId;
    mRequestedAccount = account;
    // Changing the account closes the one of the call. That can wait until it is over.
    if (mCall && mCall->active() && account != mApi->accountNumber()) {
        mOpenAfterCall = true;
        return;
    }
    if (account == mApi->accountNumber()) {
        emit roomRequested();
    } else if (mRoot) {
        mApi->requestAccount(account);
    } else if (!mApi->switchAccount(account)) { // nothing is on screen yet
        mRequestedRoom.clear();
    }
}

void MatrixClient::onAccountSwitchDone(bool success)
{
    if (!success) mRequestedRoom.clear();
}

void MatrixClient::onDirectLaunch()
{
    // Only load main UI if no invoke has already loaded it
    if (mRoot) return;
    bb::system::InvokeRequest request;
    onInvoked(request);
}

void MatrixClient::onInvoked(const bb::system::InvokeRequest& request)
{
    if (request.action() == "bb.action.OPEN" &&
        request.mimeType() == "application/x-matrixclient-room") {
        // The account's number and the room, see Notifier. Those of builds before 83
        // are only the room.
        QString data = QString::fromUtf8(request.data());
        int account  = data.section(' ', 0, 0).toInt();
        QString room = account > 0 ? data.section(' ', 1) : data;
        if (!AccountFiles::loggedIn().contains(account)) account = mApi->accountNumber();
        if (!room.isEmpty()) openRoom(account, room);
    }

    if (request.target() == APP_ID ".hub") {
        // The Hub describes the item in its own way, which isn't documented, but
        // the room ID that we gave it is in there
        QString details = QUrl::fromPercentEncoding(request.uri().toEncoded()) + "\n" +
                          QString::fromUtf8(request.data()).replace("\\/", "/");
        openFromHub(details);
    }

    if (mRoot) return; // Already loaded

    // Load the QML document
    mQml = QmlDocument::create("asset:///main.qml").parent(this);

    // Expose objects to QML
    mQml->setContextProperty("matrixApi", mApi);
    mQml->setContextProperty("voiceRecorder", mRecorder);
    mQml->setContextProperty("voicePlayer", mPlayer);
    mQml->setContextProperty("chatBackground", mBackground);
    mQml->setContextProperty("emoji", new Emoji(this));
    PhoneBook *phoneBook = new PhoneBook(this);
    connect(phoneBook, SIGNAL(message(QString)), mApi, SLOT(addToLog(QString)));
    mQml->setContextProperty("phoneBook", phoneBook);
    Call *call = new Call(mApi, this);
    mCall = call;
    connect(call, SIGNAL(note(QString)), mApi, SLOT(addToLog(QString)));
    connect(call, SIGNAL(ringing(bool)), mNotifier, SLOT(ring(bool)));
    connect(call, SIGNAL(ringback(bool,bool)), mNotifier, SLOT(ringback(bool,bool)));
    connect(call, SIGNAL(beep(bool)), mNotifier, SLOT(beep(bool)));
    connect(call, SIGNAL(noticed(int,QString,QString,QString)), this, SLOT(onCallNoticed(int,QString,QString,QString)));
    connect(call, SIGNAL(whoChanged()), this, SLOT(updateCover()));
    connect(mOthers, SIGNAL(opened(MatrixApi*)), call, SLOT(watch(MatrixApi*)));
    connect(mOthers, SIGNAL(closing(MatrixApi*)), call, SLOT(forget(MatrixApi*)));
    connect(call, SIGNAL(phaseChanged()), this, SLOT(onCallChanged()));
    connect(call, SIGNAL(phaseChanged()), this, SLOT(updateCover()));
    connect(call, SIGNAL(secondsChanged()), this, SLOT(updateCover()));
    mQml->setContextProperty("call", call);
    mQml->setContextProperty("accountService", this);
    mQml->setContextProperty("verification", mApi->verification());
    VideoPreview *preview = new VideoPreview(this);
    connect(preview, SIGNAL(message(QString)), mApi, SLOT(addToLog(QString)));
    mQml->setContextProperty("videoPreview", preview);
    
    // For non-QObject types, use the document context directly
    // The Q5, Q10 and Q20 have 720 x 720 pixels, so height is scarce there. The Passport
    // is square too, but has twice as many.
    mQml->documentContext()->setContextProperty("smallScreen",
        bb::device::DisplayInfo().pixelSize().height() <= 720);
    mQml->documentContext()->setContextProperty("hasKeys",
        bb::device::HardwareInfo().isPhysicalKeyboardDevice());
    mQml->documentContext()->setContextProperty("invokeTarget", request.target());

    // Create the root UI pane
    mRoot = mQml->createRootObject<AbstractPane>();
    if (!mRoot || mQml->hasErrors()) {
        // Then there is nothing on screen that could tell
        foreach (const QDeclarativeError &error, mQml->errors())
            LogFile::write("The interface could not be loaded: " + error.toString());
    }
    Application::instance()->setScene(mRoot);
#ifdef PINGBERRY_DRIVER
    new Driver(mRoot, this);
#endif

    // The summary in the recents window (the Active Frame), from assets/cover.qml
    QmlDocument *coverQml = QmlDocument::create("asset:///cover.qml").parent(this);
    Container *coverContent = coverQml->createRootObject<Container>();
    mCoverText = coverContent->findChild<Label*>("coverText");
    mCoverImage = coverContent->findChild<ImageView*>("coverImage");
    mCover = SceneCover::create().content(coverContent);
    Application::instance()->setCover(mCover);
    // Update when the app is minimised, and when the unread count changes
    connect(Application::instance(), SIGNAL(thumbnail()), this, SLOT(updateCover()));
    connect(Application::instance(), SIGNAL(fullscreen()), this, SLOT(onForeground()));
    connect(mCover, SIGNAL(sizeChanged(QSize)), this, SLOT(onCoverSizeChanged(QSize)));
    connect(mApi, SIGNAL(mediaDownloaded(QString,QString)), this, SLOT(onCoverMediaDownloaded()));
    connect(&mBadgeTimer, SIGNAL(timeout()), this, SLOT(updateCover()));
    updateCover();
}

// A chat of any account
void MatrixClient::openFromHub(const QString &details)
{
    int current = mApi->accountNumber();
    int marked  = AccountFiles::findIn(details);
    // The Hub should say which account it is. If not, look in this one first.
    QList<int> places;
    if (marked > 0) places << marked;
    else places << current << AccountFiles::loggedIn();

    foreach (int number, places) {
        QString roomId = number == current ? mApi->findRoomIn(details)
                       : Database::findRoomIn(AccountFiles(number).database(), details);
        if (roomId.isEmpty()) continue;
        mApi->addToLog("Hub: opening a chat of account " + QString::number(number) +
                       (marked > 0 ? "" : ", which the Hub did not mention"));
        openRoom(number, roomId);
        return;
    }
    mApi->addToLog("Hub: room not found");
}

void MatrixClient::updateBadge()
{
    QVariantMap unread = mApi->unreadChats();
    int badge = unread["direct"].toInt() + unread["rooms"].toInt() > 0 ||
                !mApi->loadInvites().isEmpty() || mOthers->totalUnread() > 0 ? 1 : 0;
    emit unreadChanged();
    if (badge == mBadge) return;
    // The phone keeps it after the app is closed, but not after a restart
    if (Application::instance()->setIconBadge(badge ? bb::IconBadge::Splat : bb::IconBadge::None))
        mBadge = badge;
    else
        mApi->addToLog("Could not change the mark on the app's icon");
}

// What the recents window shows: a call if there is one (the other side's
// picture and name), then a missed call, then unread messages of all accounts,
// then "No new messages". The app's name is written under the cover by the
// phone itself, so it is not repeated here.
void MatrixClient::updateCover()
{
    if (!mCoverText) return;
    QString text, image = "asset:///images/logo.png";
    if (mCall && mCall->active()) {
        QString name = mCall->name();
        QString avatar = mCall->face();
        image = avatar.isEmpty() ? "asset:///images/default_avatar.png" : avatar;
        QString phase = mCall->phase();
        if (phase == "talking") {
            int seconds = mCall->seconds();
            // arg's third parameter is the base, not the fill character: without
            // the 10 the seconds come out in base 48 (1..9, then a, b, c, ...)
            text = name + "\n" + QString("%1:%2").arg(seconds / 60).arg(seconds % 60, 2, 10, QLatin1Char('0'));
        } else if (phase == "incoming") {
            text = name + "\n" + (mCall->videoOffered() ? tr("Incoming video call") : tr("Incoming call"));
        } else if (phase == "outgoing") {
            text = name + "\n" + tr("Calling...");
        } else {
            text = name + "\n" + (mCall->state().isEmpty() ? tr("Call") : mCall->state());
        }
    } else if (!mMissedFrom.isEmpty()) {
        text = tr("Missed call from %1").arg(mMissedFrom);
    } else {
        QVariantMap unread = mApi->unreadChats();
        int count = unread["direct"].toInt() + unread["rooms"].toInt() + mOthers->totalUnread();
        int invites = mApi->loadInvites().size();
        if (count > 0 && invites > 0)
            text = tr("%1 unread\n%2 invites").arg(count).arg(invites);
        else if (count > 0)
            text = tr("%1 unread").arg(count);
        else if (invites > 0)
            text = tr("%1 invites").arg(invites);
        else
            text = tr("No new messages");
    }
    mCoverText->setText(text);
    if (mCoverImage) mCoverImage->setImageSource(QUrl(image));
    // The cover's description is deliberately left empty: the phone renders it
    // itself, outside the tile (the SDK: "shown under the cover in navigator"),
    // which repeated the same text in a bigger font next to the in-tile one.
    // The app's name under the cover is enough.
}

// The app is open again: a missed call on the cover has been seen
void MatrixClient::onForeground()
{
    if (mMissedFrom.isEmpty()) return;
    mMissedFrom.clear();
    updateCover();
}

// The cover knows its size only once it is shown; log it for the design
void MatrixClient::onCoverSizeChanged(const QSize &size)
{
    mApi->addToLog(QString("Cover size: %1x%2").arg(size.width()).arg(size.height()));
}

// A caller's picture arrived while a call is on: the cover can show it now
void MatrixClient::onCoverMediaDownloaded()
{
    if (mCall && mCall->active()) updateCover();
}

QString MatrixClient::hubStatus() const
{
    return mHub->status() + "\n\nWhile the app is closed\n" + mService->status();
}

QString MatrixClient::takeRequestedRoom()
{
    if (mRequestedAccount != mApi->accountNumber()) return QString(); // still switching
    QString roomId = mRequestedRoom;
    mRequestedRoom.clear();
    return roomId;
}

