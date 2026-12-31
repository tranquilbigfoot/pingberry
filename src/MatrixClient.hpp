#ifndef MATRIXCLIENT_HPP
#define MATRIXCLIENT_HPP

#include <QObject>
#include <QTimer>
#include <QSize>
#include <bb/cascades/Application>
#include <bb/cascades/QmlDocument>
#include <bb/cascades/AbstractPane>
#include <bb/system/InvokeManager>

class MatrixApi;
class VoiceRecorder;
class VoicePlayer;
class ChatBackground;
class Notifier;
class HubTab;
class ServiceLink;
class HubConnection;
class NetworkWatch;
class OtherAccounts;
class Call;

namespace bb {
    namespace cascades {
        class SceneCover;
        class Label;
        class ImageView;
    }
}

class MatrixClient : public QObject
{
    Q_OBJECT
    // Receive messages for every account, not only for the one in use
    Q_PROPERTY(bool allActive READ allActive WRITE setAllActive NOTIFY allActiveChanged)
    // Receive messages with the background program while the app is closed
    Q_PROPERTY(bool whenClosed READ whenClosed WRITE setWhenClosed NOTIFY whenClosedChanged)

public:
    MatrixClient(QObject *parent = 0);
    virtual ~MatrixClient();

    // The room whose notification was tapped, once. Empty if there is none.
    Q_INVOKABLE QString takeRequestedRoom();
    // Save a copy in the phone's downloads, where other apps can see it, and open it
    // there. name is only a suggestion by whoever sent it.
    Q_INVOKABLE void openFile(const QString &path, const QString &name);

    // The copies of files that were opened, see openFile(), in bytes
    Q_INVOKABLE double openedSize() const;
    Q_INVOKABLE void clearOpened();

    // Emits waited() after a moment. Cascades has no timer for QML.
    Q_INVOKABLE void wait(int ms, const QString &what);
    // Into the phone's clipboard, for the menu of a message
    Q_INVOKABLE void copyText(const QString &text);
    // Save a photo among the phone's own. fileSaved() or fileFailed() follows.
    Q_INVOKABLE void savePhoto(const QString &path, const QString &name);
    // Save the debug log in the phone's downloads, over the one before. Only when the user
    // asks for it, as other apps can read it there. fileSaved() or fileFailed() follows.
    Q_INVOKABLE void saveLog();

    // This phone's PIN, like 2BF1C34A. Empty if the user doesn't let us read it.
    Q_INVOKABLE QString phonePin() const;
    // Write the file with a new recovery key to the phone's documents, and read it back.
    // Not among the opened files, as clearOpened() deletes those. Returns its name, or an
    // empty text if it isn't there as it should be.
    Q_INVOKABLE QString saveRecoveryFile(const QString &userId, const QString &text);
    // The welcome pages were shown once on this phone
    Q_INVOKABLE bool welcomeSeen() const;
    Q_INVOKABLE void setWelcomeSeen();
    // The licenses of the app and of its parts, as paragraphs
    Q_INVOKABLE QVariantList licenseText() const;

    bool allActive() const;
    bool whenClosed() const;
    void setWhenClosed(bool on);
    void setAllActive(bool active);
    // Unread chats and invites of an account that isn't in use
    Q_INVOKABLE int unreadIn(int account) const;
    // Whether an account is left out of the Hub
    Q_INVOKABLE bool hubExcluded(int account) const;
    Q_INVOKABLE void setHubExcluded(int account, bool excluded);
    // How far connecting to the Hub got
    Q_INVOKABLE QString hubStatus() const;

signals:
    // There is a new takeRequestedRoom()
    void roomRequested();
    void allActiveChanged();
    void whenClosedChanged();
    void fileFailed(const QString &message);
    void waited(const QString &what);
    void fileSaved(const QString &message);
    // See unreadIn()
    void unreadChanged();

private slots:
    void onDirectLaunch();
    void onInvoked(const bb::system::InvokeRequest& request);
    // Mark the app's icon if there are unread chats or invites, like the tabs do
    void updateBadge();
    // The summary in the recents window (the Active Frame)
    void updateCover();
    // The app is open again: a missed call on the cover has been seen
    void onForeground();
    // The cover knows its size only once it is shown
    void onCoverSizeChanged(const QSize &size);
    // A caller's picture arrived while a call is on
    void onCoverMediaDownloaded();
    void onMessagesArrived(const QString &roomId, const QString &title, const QString &text);
    void onHubAlertFailed(const QVariantMap &item);
    void onOtherMessagesArrived(int account, const QString &roomId, const QString &title, const QString &text);
    void onCallChanged();
    void onCallNoticed(int account, const QString &roomId, const QString &title, const QString &text);
    void onRoomRead(const QString &roomId);
    void onLoggedOut();
    void onAccountSwitchDone(bool success);
    void onFileOpened();
    void onWaited();

private:
    void openFromHub(const QString &details);
    void openRoom(int account, const QString &roomId);

    bb::cascades::QmlDocument *mQml;
    bb::cascades::AbstractPane *mRoot;
    MatrixApi *mApi;
    VoiceRecorder *mRecorder;
    VoicePlayer *mPlayer;
    ChatBackground *mBackground;
    Notifier *mNotifier;
    HubConnection *mHub;
    HubTab *mHubTab;
    ServiceLink *mService;
    NetworkWatch *mNetwork;
    OtherAccounts *mOthers;
    QString mRequestedRoom;
    int mRequestedAccount;  // the account that it is in
    bool mOpenAfterCall;    // a call is on, so it waits
    bb::system::InvokeManager mInvokeManager;
    QTimer mBadgeTimer;     // collects changes that come close together
    int mBadge;             // 1 if it is shown, 0 if not, -1 if we don't know
    bb::cascades::SceneCover *mCover;
    bb::cascades::Label *mCoverText;
    bb::cascades::ImageView *mCoverImage;
    QString mMissedFrom;    // who a missed call was from, until the app is opened
    Call *mCall;
};

#endif
