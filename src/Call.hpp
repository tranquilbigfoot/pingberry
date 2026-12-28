#ifndef CALL_HPP
#define CALL_HPP

#include <QMutex>
#include <QString>
#include <QStringList>
#include <QThread>

#include <screen/screen.h>
#include <QTimer>
#include <QVariantMap>

class CallKeys;
class Microphone;
class Speaker;
class MatrixApi;
class RoomCall;
class VideoReceive;
class VideoSend;
class VideoWindow;

// A call, and what the page for it shows. There are two ways to make them:
// - As Element Call does it, also with several people: RoomCall sets it up, and CallRoom has
//   the connection to the server that passes on the sound.
// - With one person, in the older way of Matrix (m.call.invite and so on). Those
//   events only set it up; the sound goes directly to the other side, see CallLink.
//
// run() has the connection; the microphone and the speaker have threads of their own.
class Call : public QThread
{
    Q_OBJECT
    // "incoming" (accept() or decline()), "outgoing", "connecting", "talking", "unanswered"
    // (no one picked up; a message can be left), "ended" with the reason in state, or empty
    Q_PROPERTY(QString phase READ phase NOTIFY phaseChanged)
    Q_PROPERTY(bool active READ active NOTIFY phaseChanged)
    Q_PROPERTY(QString state READ state NOTIFY phaseChanged)    // for the user
    Q_PROPERTY(QString roomId READ roomId NOTIFY phaseChanged)
    Q_PROPERTY(int seconds READ seconds NOTIFY secondsChanged)  // since both could talk
    Q_PROPERTY(bool muted READ muted WRITE setMuted NOTIFY soundChanged)
    Q_PROPERTY(bool loud READ loud WRITE setLoud NOTIFY soundChanged)
    // The ringer is silenced without declining; the other side still rings
    Q_PROPERTY(bool ringerMuted READ ringerMuted WRITE setRingerMuted NOTIFY soundChanged)
    // There is a normal phone call, so ours is silent in both directions
    Q_PROPERTY(bool held READ held NOTIFY soundChanged)
    // The phone is at the ear, so touches are by accident
    Q_PROPERTY(bool atEar READ atEar NOTIFY atEarChanged)
    // The other side's video is being shown (phase 1c: receive only)
    Q_PROPERTY(bool video READ videoActive NOTIFY videoChanged)
    // Our camera: "" if the other side takes no video, or "off", "starting", "on", "stopping",
    // "failed". It is never on before it is asked for with setCamera().
    Q_PROPERTY(QString camera READ camera NOTIFY cameraChanged)
    // It began as a call with video, whoever called. Set before the phase becomes "incoming".
    Q_PROPERTY(bool videoOffered READ videoOffered NOTIFY phaseChanged)
    // The other side, as our account in the call knows them. face is a file, or empty.
    Q_PROPERTY(QString name READ name NOTIFY whoChanged)
    Q_PROPERTY(QString face READ face NOTIFY whoChanged)
    // The call goes through a server, and others can join. people: who else is in it.
    Q_PROPERTY(bool shared READ shared NOTIFY whoChanged)
    Q_PROPERTY(QString people READ people NOTIFY whoChanged)
    // A setting, on at first: call one person in the way of Element Call too, if the server
    // can do it. Groups can only be called that way.
    Q_PROPERTY(bool newWay READ newWay WRITE setNewWay NOTIFY newWayChanged)
    // Which of our accounts is called, if it isn't the one in use, or empty
    Q_PROPERTY(QString forAccount READ forAccount NOTIFY whoChanged)
    // This call was set up without encryption, so the servers could put themselves in the
    // middle. Stays so until it ends, also if the chat is encrypted meanwhile.
    Q_PROPERTY(bool plain READ plain NOTIFY plainChanged)
    // A setting, on at first: whether there are calls at all, both ways
    Q_PROPERTY(bool allowed READ allowed WRITE setAllowed NOTIFY allowedChanged)
    // A setting, off at first: answering a video call also turns our camera on
    Q_PROPERTY(bool cameraOnAnswer READ cameraOnAnswer WRITE setCameraOnAnswer NOTIFY cameraOnAnswerChanged)

public:
    explicit Call(MatrixApi *api, QObject *parent = 0);
    virtual ~Call();

    QString phase() const  { return mPhase; }
    // The call is over in "ended" and "unanswered"; the page stays open in the latter
    bool active() const    { return !mPhase.isEmpty() && mPhase != "ended" && mPhase != "unanswered"; }
    QString state() const  { return mState; }
    QString roomId() const { return mRoom; }
    QString name() const;   // the other side's display name
    int seconds() const    { return mSeconds; }
    bool muted() const     { return mMuted; }
    void setMuted(bool muted);
    bool loud() const      { return mLoud; }
    void setLoud(bool loud);
    bool ringerMuted() const { return mRingerMuted; }
    void setRingerMuted(bool muted);
    bool held() const      { return mHeld; }
    bool atEar() const;
    bool videoActive() const { return mVideoActive; }
    QString camera() const { return mCamera; }
    bool videoOffered() const { return mVideoOffered; }
    bool plain() const { return mPlain; }
    QString face() const { return mFace; }
    QString forAccount() const { return mForAccount; }
    bool shared() const { return mRoomCall != 0; }
    QString people() const { return mPeople; }
    bool newWay() const;
    void setNewWay(bool on);
    bool allowed() const;
    void setAllowed(bool allow);
    bool cameraOnAnswer() const;
    void setCameraOnAnswer(bool on);
    Q_INVOKABLE void setCamera(bool on);

    // With video, our camera turns on as soon as they answer
    Q_INVOKABLE void begin(const QString &roomId, bool video = false);
    // The call of this room, for everyone in it. Joins the one that is going on, if there is.
    Q_INVOKABLE void beginShared(const QString &roomId, bool video = false);
    Q_INVOKABLE void accept();
    Q_INVOKABLE void decline();
    // Close the page after "unanswered", without sending anything more
    Q_INVOKABLE void dismiss();
    // The ForeignWindowControl on the call page that shows the other side's video
    Q_INVOKABLE void attachVideoView(QObject *view);
    // And the one for our own picture
    Q_INVOKABLE void attachPreview(QObject *view);

public slots:
    void hangUp();
    // Calls can come in for the other accounts too. The call then stays with that account,
    // and the app with the one in use.
    void watch(MatrixApi *api);
    void forget(MatrixApi *api);

signals:
    void phaseChanged();
    void secondsChanged();
    void soundChanged();
    void atEarChanged();
    void videoChanged();
    void cameraChanged();
    void cameraOnAnswerChanged();
    void allowedChanged();
    void newWayChanged();
    void plainChanged();
    void whoChanged();
    void ringing(bool on);
    // An outgoing call: a soft tone while the other side rings. loud: through the
    // loudspeaker, or the earpiece, as the call is set
    void ringback(bool on, bool loud);
    // The call connected: a short beep, through the same way as the call
    void beep(bool loud);
    // For a notification: someone is calling, or did
    void noticed(int account, const QString &roomId, const QString &title, const QString &text);
    void note(const QString &text); // for the log

    // From run()
    void described(const QString &sdp); // our offer or answer
    void connected();
    void broken(const QString &reason);
    void soundLost();           // of a shared call: it can be connected again

protected:
    void run();

private slots:
    void onDescribed(const QString &sdp);
    void onConnected();
    void onBroken(const QString &reason);
    void onCallEvent(const QString &roomId, const QString &sender, const QString &type,
                     const QVariantMap &content, double age, bool encrypted);
    void onEventFailed(const QString &type);
    // A shared call
    void onRoomCallEvent(const QString &roomId, const QString &sender, const QString &type,
                         const QVariantMap &content, double age, const QString &eventId);
    void onCallMembers(const QString &roomId);
    void onRoomReady(const QString &url, const QString &token, bool encrypted);
    void onRoomKey(const QString &identity, int index, const QByteArray &key);
    void onRoomEntered(bool alone);
    void onRoomDeclined(const QString &userId);
    void onRoomFailed(const QString &message, bool noServer);
    void onSoundLost();
    // From CallRoom, in the thread of run()
    void onRoomJoined(const QString &identity);
    void onRoomLeft(const QString &reason);
    void onRoomSound(const QString &identity, int number, const QByteArray &opus);
    void onRoomPicture(const QByteArray &unit);
    void onRoomVideoFrom(const QString &identity);
    void onRoomNote(const QString &text);
    void onTheirVideo(bool on);
    void onRingTimeout();
    void onSecond();
    void onGreen();
    void onButton();
    void onVolume();
    void onPhoneInUse(bool inUse);
    void onTurnServer(const QString &server, const QString &user, const QString &password);
    void onRoomEncryption(const QString &roomId);
    void onMediaDownloaded(const QString &mxcUrl, const QString &localPath);
    void onAccountGone();
    void setPlain(bool plain);
    void onVideoBegun();
    void onVideoOver();
    void onVideoWanted();
    void onCameraBegun();
    void onCameraClosed();
    void onPreviewAttached(screen_window_t window);

private:
    void showCamera(const QString &camera);
    // Whether our camera is on. Without it, the other side goes on showing the last picture.
    void tellCamera(bool on);
    // The same from the other side, if the event says so
    void noteTheirCamera(const QVariantMap &content);
    void showTheirs(bool on);
    void setPhase(const QString &phase, const QString &state);
    // tell: the other side doesn't know yet
    void end(const QString &state, bool tell, const QString &reason = "user_hangup");
    void start(MatrixApi *api, const QString &roomId, const QString &callId);
    void takeCandidates(const QVariantMap &content);
    void joinRoom(const QString &kind);
    void leaveRoom();
    void beginDirect(const QString &roomId, bool video);
    void runShared();
    void noteEnd(Microphone &microphone, Speaker &speaker);
    QVariantMap event() const;  // what every event of this call has

    MatrixApi *mApi;
    QString mPhase, mState, mRoom, mCallId, mPartyId, mTheirParty;
    bool mCalled;               // they called us
    bool mTold;                 // the other side knows about the call
    int mSeconds;
    QTimer mRingTimer, mSecondTimer;

    CallKeys *mKeys;

    RoomCall *mRoomCall;        // or 0 in a call of the older way
    bool mAnswer;               // there are others in the shared call, or were
    bool mOneToOne;             // it is over when the other side leaves
    QString mRingEvent, mPeople;
    int mLostTimes;
    struct RoomKey {
        QString identity;       // empty for ours
        int index;
        QByteArray key;
    };

    volatile bool mStop, mMuted, mLoud, mHeld, mRingerMuted, mVideoActive, mVideoWanted;
    volatile bool mCameraOn;    // pictures of ours can go out
    volatile bool mShared;      // which kind run() is for
    volatile bool mSpeak;       // the shared call is one that both are in
    Speaker *mSpeaker;          // of runShared()
    volatile bool mSoundIn, mSoundOut; // CallRoom has joined, or has left
    QMutex mMutex;              // for the rest up to mTurnReady
    QString mServerUrl, mServerToken;   // for CallRoom, taken by it
    bool mServerEncrypted;
    QList<RoomKey> mRoomKeys;   // all of this call, as a new connection needs them again
    QString mTheirs;            // their offer or answer
    QStringList mCandidates;    // more of their addresses
    QString mTurnServer, mTurnUser, mTurnPassword; // the relay, if the server has one
    bool mTurnReady;            // the answer to fetchTurnServer() is there (possibly empty)

    QString mCamera;
    MatrixApi *mMain;           // the account in use. mApi is the one of the call.
    QString mName, mFaceUrl, mFace, mForAccount;
    bool mPlain;
    bool mVideoOffered;
    bool mCameraWished;         // turn it on once the call is through
    bool mCameraTold;           // the other side knows that our camera is on
    bool mVideoBegun;           // a picture of theirs was decoded in this call
    bool mTheirCameraOff;       // they said so
    VideoSend *mVideoSend;      // our camera
    VideoReceive *mVideo;       // decodes the other side's video (phase 1c)
    VideoWindow *mVideoWindow;  // shows it on a direct Screen window
};

#endif
