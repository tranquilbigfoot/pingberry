#include "Call.hpp"
#include "AppId.hpp"
#include "Pin.hpp"
#include "CallKeys.hpp"
#include "CallLink.hpp"
#include "CallRoom.hpp"
#include "CallSound.hpp"
#include "MatrixApi.hpp"
#include "RoomCall.hpp"
#include "VideoReceive.hpp"
#include "VideoSend.hpp"
#include "VideoWindow.hpp"

#include <bb/cascades/ForeignWindowControl>

#include <QCoreApplication>
#include <QDateTime>
#include <QEventLoop>
#include <QMap>
#include <QMutexLocker>
#include <QSettings>
#include <QTime>

#include <openssl/rand.h>
#include <opus/opus.h>

// Element also falls back to this one if a server has none. It only sees that we ask.
static const char *ADDRESS_SERVER = "turn.matrix.org:3478";
static const int RING_MS = 30000;
static const double NOT_LATE = 5000; // for clocks that differ
static const int BUFFERED = 4;  // pieces to wait for at first, against uneven networks
static const int TOO_MANY = 15; // then some are left out, or the delay would stay

// ---------------------------------------------------------------------------
// Speaks into the call
// ---------------------------------------------------------------------------

class Microphone : public QThread
{
public:
    Microphone() : stop(false), muted(false), loudest(0), breaks(0) { setStackSize(1024 * 1024); }

    QList<QByteArray> take()
    {
        QMutexLocker lock(&mMutex);
        QList<QByteArray> pieces = mPieces;
        mPieces.clear();
        return pieces;
    }

    volatile bool stop, muted;
    int loudest, breaks;        // to be read when it has finished
    QString how, problems;

protected:
    void run()
    {
        int error = 0;
        OpusEncoder *encoder = opus_encoder_create(CALL_RATE, 1, OPUS_APPLICATION_VOIP, &error);
        if (!encoder) return;
        opus_encoder_ctl(encoder, OPUS_SET_BITRATE(24000));
        opus_encoder_ctl(encoder, OPUS_SET_SIGNAL(OPUS_SIGNAL_VOICE));
        opus_encoder_ctl(encoder, OPUS_SET_COMPLEXITY(4));
        opus_encoder_ctl(encoder, OPUS_SET_INBAND_FEC(1)); // helps the other side over lost pieces
        opus_encoder_ctl(encoder, OPUS_SET_PACKET_LOSS_PERC(5));
        // A phone call can take the microphone away, so try again until it is back
        while (!stop) {
            CallSound sound;
            QString why;
            if (sound.open(true, why)) {
                how = sound.how;
                loop(sound, encoder);
                breaks += sound.breaks;
            }
            if (problems.size() < 500) problems += why;
            if (!stop) msleep(500);
        }
        opus_encoder_destroy(encoder);
    }

private:
    void loop(CallSound &sound, OpusEncoder *encoder)
    {
        QByteArray in, part(sound.fragment, 0);
        while (!stop) {
            int size = snd_pcm_plugin_read(sound.pcm, part.data(), part.size());
            if (size <= 0) {
                if (!sound.recover()) {
                    problems += "The microphone stopped\n";
                    return;
                }
                msleep(2);
                continue;
            }
            in.append(part.constData(), size);
            while (in.size() >= CALL_FRAME_BYTES) {
                opus_int16 pcm[CALL_FRAME];
                memcpy(pcm, in.constData(), CALL_FRAME_BYTES);
                in.remove(0, CALL_FRAME_BYTES);
                if (muted) memset(pcm, 0, sizeof pcm); // goes on, or the way would close
                for (int i = 0; i < CALL_FRAME; i++) loudest = qMax(loudest, qAbs((int)pcm[i]));
                unsigned char coded[1000];
                int length = opus_encode(encoder, pcm, CALL_FRAME, coded, sizeof coded);
                if (length <= 0) continue;
                QMutexLocker lock(&mMutex);
                if (mPieces.size() < 50) mPieces << QByteArray(reinterpret_cast<char *>(coded), length);
            }
        }
    }

    QMutex mMutex;
    QList<QByteArray> mPieces;
};

// ---------------------------------------------------------------------------
// Plays what the other side says. In a shared call these are several people at once.
// ---------------------------------------------------------------------------

class Speaker : public QThread
{
public:
    Speaker() : stop(false), loud(false), silent(false), played(0), missing(0), late(0), leftOut(0), waits(0), breaks(0), most(0)
    {
        setStackSize(1024 * 1024);
    }

    void add(int number, const QByteArray &opus, const QString &who = QString())
    {
        QMutexLocker lock(&mMutex);
        if (!mVoices.contains(who) && mVoices.size() >= 50) return;
        Voice &voice = mVoices[who];
        if (voice.next >= 0 && number < voice.next - 200) { // began to count anew
            voice.waiting.clear();
            voice.next = -1;
        }
        if (voice.next >= 0 && number < voice.next) late++;
        else if (voice.waiting.size() < 200) voice.waiting[number] = opus;
    }

    // After the connection was made again, everything counts anew
    void forget()
    {
        QMutexLocker lock(&mMutex);
        mVoices.clear();
    }

    volatile bool stop, loud, silent;
    int played, missing, late, leftOut, waits, breaks, most; // to be read when it has finished
    QString how, problems, ways;

protected:
    void run()
    {
        while (!stop) { // see Microphone
            CallSound sound;
            QString why;
            if (sound.open(false, why)) {
                how = sound.how;
                loop(sound);
                breaks += sound.breaks;
            }
            if (problems.size() < 500) problems += why;
            if (!stop) msleep(500);
        }
        foreach (OpusDecoder *decoder, mDecoders) opus_decoder_destroy(decoder);
        mDecoders.clear();
    }

private:
    struct Voice {
        QMap<int, QByteArray> waiting; // by number
        int next;                      // the one to play, or -1 before the first
        Voice() : next(-1) {}
    };

    // The next piece, empty if it is missing. False: wait for more first.
    bool next(Voice &voice, QByteArray &opus)
    {
        if (voice.next < 0) {
            if (voice.waiting.size() < BUFFERED) return false;
            voice.next = voice.waiting.constBegin().key();
        }
        if (voice.waiting.isEmpty()) {
            voice.next = -1; // ran out, so collect some again
            waits++;
            return false;
        }
        if (voice.waiting.constBegin().key() - voice.next > 50) voice.next = voice.waiting.constBegin().key(); // after a long gap
        if (voice.waiting.size() > TOO_MANY) {
            voice.waiting.remove(voice.next++);
            leftOut++;
        }
        opus = voice.waiting.take(voice.next++);
        return true;
    }

    // The next piece of everyone who speaks
    QMap<QString, QByteArray> next()
    {
        QMutexLocker lock(&mMutex);
        QMap<QString, QByteArray> pieces;
        for (QMap<QString, Voice>::iterator it = mVoices.begin(); it != mVoices.end(); ++it) {
            QByteArray opus;
            if (next(it.value(), opus)) pieces[it.key()] = opus;
        }
        return pieces;
    }

    void loop(CallSound &sound)
    {
        QByteArray out;
        opus_int16 pcm[CALL_FRAME];
        bool wasLoud = !loud;
        int sinceRoute = 0;
        while (!stop) {
            if (wasLoud != loud) {
                wasLoud = loud;
                sinceRoute = 0;
                if (!sound.route(wasLoud)) problems += wasLoud ? "The loudspeaker can't be chosen\n" : "The earpiece can't be chosen\n";
            }
            // For the log, two seconds later: by then the beep has let go of its way out
            if (++sinceRoute == 100 && ways.size() < 500)
                ways += QString(ways.isEmpty() ? "" : ", ") + (wasLoud ? "loudspeaker" : "earpiece") +
                        " asked, " + CallSound::wayOut() + " used";
            const QMap<QString, QByteArray> pieces = next();
            int sum[CALL_FRAME];
            memset(sum, 0, sizeof sum); // silence keeps the time
            for (QMap<QString, QByteArray>::const_iterator it = pieces.constBegin(); it != pieces.constEnd(); ++it) {
                const QByteArray &opus = it.value();
                OpusDecoder *&decoder = mDecoders[it.key()];
                int error = 0;
                if (!decoder) decoder = opus_decoder_create(CALL_RATE, 1, &error);
                if (!decoder) continue;
                int samples = opus.isEmpty() ? opus_decode(decoder, 0, 0, pcm, CALL_FRAME, 0)
                            : opus_decode(decoder, reinterpret_cast<const unsigned char *>(opus.constData()),
                                          opus.size(), pcm, CALL_FRAME, 0);
                if (opus.isEmpty()) missing++;
                played++;
                if (samples != CALL_FRAME || silent) continue;
                for (int i = 0; i < CALL_FRAME; i++) sum[i] += pcm[i];
            }
            most = qMax(most, pieces.size());
            for (int i = 0; i < CALL_FRAME; i++) pcm[i] = (opus_int16)qBound(-32768, sum[i], 32767);
            out.append(reinterpret_cast<const char *>(pcm), sizeof pcm);
            while (out.size() >= sound.fragment) {
                int written = snd_pcm_plugin_write(sound.pcm, out.constData(), sound.fragment);
                if (written < sound.fragment) {
                    if (!sound.recover()) {
                        problems += "The speaker stopped\n";
                        return;
                    }
                    if (written <= 0) snd_pcm_plugin_write(sound.pcm, out.constData(), sound.fragment);
                }
                out.remove(0, sound.fragment);
            }
        }
    }

    QMutex mMutex;
    QMap<QString, Voice> mVoices;            // by who it is, and empty for the only one
    QMap<QString, OpusDecoder *> mDecoders;  // only used while it runs
};

// ---------------------------------------------------------------------------

Call::Call(MatrixApi *api, QObject *parent)
    : QThread(parent)
    , mApi(api)
    , mCalled(false)
    , mTold(false)
    , mSeconds(0)
    , mKeys(new CallKeys(this))
    , mRoomCall(0)
    , mAnswer(false)
    , mOneToOne(false)
    , mLostTimes(0)
    , mStop(false)
    , mMuted(false)
    , mLoud(false)
    , mHeld(false)
    , mRingerMuted(false)
    , mVideoActive(false)
    , mVideoWanted(false)
    , mCameraOn(false)
    , mShared(false)
    , mSpeak(false)
    , mSpeaker(0)
    , mSoundIn(false)
    , mSoundOut(false)
    , mServerEncrypted(true)
    , mTurnReady(false)
    , mMain(api)
    , mPlain(false)
    , mVideoOffered(false)
    , mCameraWished(false)
    , mCameraTold(false)
    , mVideoBegun(false)
    , mTheirCameraOff(false)
    , mVideoSend(new VideoSend(this))
    , mVideo(new VideoReceive(this))
    , mVideoWindow(new VideoWindow(this))
{
    connect(mKeys, SIGNAL(green()), this, SLOT(onGreen()));
    connect(mKeys, SIGNAL(red()), this, SLOT(hangUp()));
    connect(mKeys, SIGNAL(button()), this, SLOT(onButton()));
    connect(mKeys, SIGNAL(volume()), this, SLOT(onVolume()));
    connect(mKeys, SIGNAL(nearChanged()), this, SIGNAL(atEarChanged()));
    connect(mKeys, SIGNAL(phoneInUseChanged(bool)), this, SLOT(onPhoneInUse(bool)));
    setStackSize(1024 * 1024);
    mRingTimer.setSingleShot(true);
    connect(&mRingTimer, SIGNAL(timeout()), this, SLOT(onRingTimeout()));
    mSecondTimer.setInterval(1000);
    connect(&mSecondTimer, SIGNAL(timeout()), this, SLOT(onSecond()));
    // This object lives in the main thread, so these come over from run()
    connect(this, SIGNAL(described(QString)), this, SLOT(onDescribed(QString)), Qt::QueuedConnection);
    connect(this, SIGNAL(connected()), this, SLOT(onConnected()), Qt::QueuedConnection);
    connect(this, SIGNAL(broken(QString)), this, SLOT(onBroken(QString)), Qt::QueuedConnection);
    connect(this, SIGNAL(soundLost()), this, SLOT(onSoundLost()), Qt::QueuedConnection);
    watch(api);
    // The video decoder works on its own thread; these come over to the main thread
    connect(mVideo, SIGNAL(message(QString)), this, SIGNAL(note(QString)), Qt::QueuedConnection);
    connect(mVideo, SIGNAL(begun()), this, SLOT(onVideoBegun()), Qt::QueuedConnection);
    connect(mVideoSend, SIGNAL(message(QString)), this, SIGNAL(note(QString)), Qt::QueuedConnection);
    connect(mVideoSend, SIGNAL(begun()), this, SLOT(onCameraBegun()), Qt::QueuedConnection);
    connect(mVideoSend, SIGNAL(finished()), this, SLOT(onCameraClosed()), Qt::QueuedConnection);
    connect(mVideoWindow, SIGNAL(message(QString)), this, SIGNAL(note(QString)), Qt::QueuedConnection);
}

// What comes from an account is only for the call if it is the account of the call, so the
// slots compare sender() with mApi
void Call::watch(MatrixApi *api)
{
    // Later, as it comes in the middle of reading a sync
    connect(api, SIGNAL(callEvent(QString,QString,QString,QVariantMap,double,bool)),
            this, SLOT(onCallEvent(QString,QString,QString,QVariantMap,double,bool)), Qt::QueuedConnection);
    connect(api, SIGNAL(roomCallEvent(QString,QString,QString,QVariantMap,double,QString)),
            this, SLOT(onRoomCallEvent(QString,QString,QString,QVariantMap,double,QString)), Qt::QueuedConnection);
    connect(api, SIGNAL(callMembersChanged(QString)), this, SLOT(onCallMembers(QString)), Qt::QueuedConnection);
    connect(api, SIGNAL(callEventFailed(QString)), this, SLOT(onEventFailed(QString)), Qt::QueuedConnection);
    connect(api, SIGNAL(turnServerReady(QString,QString,QString)),
            this, SLOT(onTurnServer(QString,QString,QString)), Qt::QueuedConnection);
    connect(api, SIGNAL(roomEncryptionChanged(QString)), this, SLOT(onRoomEncryption(QString)));
    connect(api, SIGNAL(mediaDownloaded(QString,QString)), this, SLOT(onMediaDownloaded(QString,QString)));
    connect(api, SIGNAL(accountClosing()), this, SLOT(onAccountGone()));
    connect(api, SIGNAL(loggedOut()), this, SLOT(onAccountGone()));
}

// It is deleted after this
void Call::forget(MatrixApi *api)
{
    if (api != mApi || api == mMain) return;
    hangUp();
    mApi = mMain;
}

void Call::onAccountGone()
{
    if (sender() == mApi) hangUp();
}

void Call::onMediaDownloaded(const QString &mxcUrl, const QString &localPath)
{
    if (sender() != mApi || mFaceUrl.isEmpty() || mxcUrl != mFaceUrl) return;
    mFace = localPath;
    emit whoChanged();
}

Call::~Call()
{
    mStop = true;
    if (mRoomCall) mRoomCall->leave();
    mVideoSend->finish();
    wait();
    mVideo->finish();
    mVideo->wait(3000);
}

void Call::attachVideoView(QObject *view)
{
    bb::cascades::ForeignWindowControl *fwc = qobject_cast<bb::cascades::ForeignWindowControl*>(view);
    if (!fwc) {
        emit note("Call: attachVideoView got something that is not a ForeignWindowControl");
        return;
    }
    mVideoWindow->setShape((int)fwc->preferredWidth(), (int)fwc->preferredHeight());
    if (mVideoWindow->create(fwc->windowGroup(), fwc->windowId()))
        mVideo->setWindow(mVideoWindow);
}

void Call::attachPreview(QObject *view)
{
    bb::cascades::ForeignWindowControl *fwc = qobject_cast<bb::cascades::ForeignWindowControl*>(view);
    if (!fwc) return;
    connect(fwc, SIGNAL(windowAttached(screen_window_t,QString,QString)),
            this, SLOT(onPreviewAttached(screen_window_t)),
            static_cast<Qt::ConnectionType>(Qt::DirectConnection | Qt::UniqueConnection));
    mVideoSend->setPreview(fwc->windowGroup(), fwc->windowId());
}

// The camera makes a new window each time it is turned on
void Call::onPreviewAttached(screen_window_t window)
{
    int zorder = -4; // above the other side's video, which has -5, and under the page
    int mirror = 1;  // as people know themselves; the other side gets it the right way around
    int visible = 1; // the camera makes it hidden, for the app to show it once it is in place
    const bool placed = screen_set_window_property_iv(window, SCREEN_PROPERTY_ZORDER, &zorder) == 0;
    const bool mirrored = screen_set_window_property_iv(window, SCREEN_PROPERTY_MIRROR, &mirror) == 0;
    const bool shown = screen_set_window_property_iv(window, SCREEN_PROPERTY_VISIBLE, &visible) == 0;
    screen_context_t context = 0;
    if (screen_get_window_property_pv(window, SCREEN_PROPERTY_CONTEXT, (void **)&context) == 0 && context)
        screen_flush_context(context, 0);
    if (!placed || !mirrored || !shown) emit note("Call: the preview could not be set up");
}

void Call::onVideoBegun()
{
    mVideoBegun = true;
    if (mTheirCameraOff) return; // what was still on its way
    mVideoActive = true;
    emit videoChanged();
}

void Call::onVideoOver()
{
    if (mVideoBegun) mVideoWindow->clear(); // or the next call would begin with this picture
    mVideoBegun = false;
    if (!mVideoActive) return;
    mVideoActive = false;
    emit videoChanged();
}

void Call::showCamera(const QString &camera)
{
    if (camera == mCamera) return;
    mCamera = camera;
    mCameraOn = camera == "on";
    emit cameraChanged();
    if (mRoomCall) return; // the server tells the others, see runShared()
    if (camera == "on") tellCamera(true);
    else if (camera == "stopping" || camera == "failed" || camera == "off") tellCamera(false);
}

// What Element and others say with the event below: for each stream, by its name in the
// description (see a=msid in CallLink), what is muted
static const char *STREAMS     = "sdp_stream_metadata";
static const char *OLD_STREAMS = "org.matrix.msc3077.sdp_stream_metadata";

void Call::tellCamera(bool on)
{
    if (on == mCameraTold || mPhase != "talking") return;
    mCameraTold = on;
    QVariantMap stream, streams, content = event();
    stream["purpose"]     = QString("m.usermedia");
    stream["audio_muted"] = false; // silence is sent then, so there is nothing to tell
    stream["video_muted"] = !on;
    streams["voice"]      = stream;
    content[STREAMS]      = streams;
    content[OLD_STREAMS]  = streams;
    mApi->sendCallEvent(mRoom, "m.call.sdp_stream_metadata_changed", content);
}

void Call::noteTheirCamera(const QVariantMap &content)
{
    const QVariantMap streams = content.value(content.contains(STREAMS) ? STREAMS : OLD_STREAMS).toMap();
    foreach (const QVariant &v, streams) {
        const QVariantMap stream = v.toMap();
        if (stream.value("purpose").toString() != "m.usermedia" || !stream.contains("video_muted")) continue;
        bool off = stream.value("video_muted").toBool();
        if (off == mTheirCameraOff) return;
        showTheirs(!off);
        return;
    }
}

void Call::showTheirs(bool on)
{
    mTheirCameraOff = !on;
    const bool active = mVideoBegun && on;
    // Black at both ends: some pictures can still come in after they turned it off, and
    // the last one would show for a moment when they turn it on again
    if (mVideoBegun) mVideoWindow->clear();
    if (active == mVideoActive) return;
    mVideoActive = active;
    emit videoChanged();
}

// Also when it is someone else's from now on
void Call::onTheirVideo(bool on)
{
    if (mRoomCall && active()) showTheirs(on);
}

// The other side takes video, so the button for the camera can be there
void Call::onVideoWanted()
{
    if (mPhase != "talking" || !mCamera.isEmpty() || mVideoSend->isRunning()) return;
    showCamera("off");
    if (mCameraWished) setCamera(true);
    mCameraWished = false; // once in a call: after that, the button decides
}

// For the phone and not for an account, so next to the list of accounts
void Call::setPlain(bool plain)
{
    if (plain == mPlain) return;
    mPlain = plain;
    emit plainChanged();
}

// For a call of ours. It isn't sent before this is known.
void Call::onRoomEncryption(const QString &roomId)
{
    if (mApi != mMain || (sender() && sender() != mApi)) return; // only the one in use calls
    if (mPhase == "outgoing" && roomId == mRoom && mApi->roomEncryption(roomId) == "plain") setPlain(true);
}

bool Call::allowed() const
{
    return QSettings(APP_ID, "accounts").value("calls", true).toBool();
}

// A call that is going on now isn't ended by it
void Call::setAllowed(bool allow)
{
    if (allow == allowed()) return;
    QSettings(APP_ID, "accounts").setValue("calls", allow);
    emit allowedChanged();
}

bool Call::newWay() const
{
    return QSettings(APP_ID, "accounts").value("callsNewWay", true).toBool();
}

void Call::setNewWay(bool on)
{
    if (on == newWay()) return;
    QSettings(APP_ID, "accounts").setValue("callsNewWay", on);
    emit newWayChanged();
}

bool Call::cameraOnAnswer() const
{
    return QSettings(APP_ID, "accounts").value("cameraOnAnswer", false).toBool();
}

void Call::setCameraOnAnswer(bool on)
{
    if (on == cameraOnAnswer()) return;
    QSettings(APP_ID, "accounts").setValue("cameraOnAnswer", on);
    emit cameraOnAnswerChanged();
}

void Call::setCamera(bool on)
{
    if (on && (mCamera == "off" || mCamera == "failed") && mPhase == "talking" && !mVideoSend->isRunning()) {
        if (mRoomCall && !mVideoOffered) setLoud(true); // a voice call until now, see accept()
        showCamera("starting");
        mVideoSend->begin();
    } else if (!on && (mCamera == "starting" || mCamera == "on")) {
        showCamera("stopping");
        mVideoSend->finish();
    }
}

void Call::onCameraBegun()
{
    if (mCamera != "starting") return;
    showCamera("on");
}

void Call::onCameraClosed()
{
    if (mVideoSend->isRunning()) return; // from the time before
    if (!mCamera.isEmpty()) showCamera(mVideoSend->failed() ? "failed" : "off");
    // A new call can have begun while the camera of the last one was closing
    else if (mPhase == "talking" && mVideoWanted) onVideoWanted();
}

QString Call::name() const
{
    return mName;
}

void Call::setPhase(const QString &phase, const QString &state)
{
    mPhase = phase;
    mState = state;
    mKeys->setActive(active());
    emit phaseChanged();
    emit atEarChanged();
}

void Call::setMuted(bool muted)
{
    if (muted == mMuted) return;
    mMuted = muted;
    emit soundChanged();
}

void Call::setRingerMuted(bool muted)
{
    if (muted == mRingerMuted) return;
    mRingerMuted = muted;
    // Only the incoming ringer is affected; the other side keeps ringing
    if (mPhase == "incoming") emit ringing(!muted);
    emit soundChanged();
}

void Call::setLoud(bool loud)
{
    if (loud == mLoud) return;
    mLoud = loud;
    // While the outgoing call rings, the tone has to follow the changed way out
    if (mPhase == "outgoing") emit ringback(true, mLoud);
    emit soundChanged();
    emit atEarChanged();
}

bool Call::atEar() const
{
    return active() && mPhase != "incoming" && !mLoud && mKeys->near();
}

void Call::onGreen()
{
    if (mPhase == "incoming") accept();
}

// A headset has only one, so it does both
void Call::onButton()
{
    if (mPhase == "incoming") accept();
    else hangUp();
}

// While it rings: be quiet, but leave the choice
void Call::onVolume()
{
    if (mPhase == "incoming") emit ringing(false);
}

void Call::onPhoneInUse(bool inUse)
{
    mHeld = inUse;
    if (inUse) emit ringing(false);
    emit note(inUse ? "Call: on hold during a phone call" : "Call: goes on after the phone call");
    emit soundChanged();
}

// The answer to fetchTurnServer(). Empty strings mean there is no relay.
void Call::onTurnServer(const QString &server, const QString &user, const QString &password)
{
    if (sender() != mApi) return;
    QMutexLocker lock(&mMutex);
    mTurnServer   = server;
    mTurnUser     = user;
    mTurnPassword = password;
    mTurnReady    = true;
}

QVariantMap Call::event() const
{
    QVariantMap content;
    content["call_id"]  = mCallId;
    content["party_id"] = mPartyId;
    content["version"]  = QString("1");
    return content;
}

static QString randomId(const QString &start)
{
    unsigned char random[8];
    if (RAND_bytes(random, sizeof random) != 1) return QString();
    return start + QByteArray(reinterpret_cast<char *>(random), sizeof random).toHex();
}

void Call::start(MatrixApi *api, const QString &roomId, const QString &callId)
{
    mApi = api;
    const QVariantMap room = mApi->roomInfo(roomId);
    mName       = room.value("displayName").toString();
    mFaceUrl    = room.value("avatarUrl").toString();
    mFace       = mFaceUrl.isEmpty() ? QString() : mApi->localMediaUrl(mFaceUrl); // or later, once it is there
    mForAccount = mApi == mMain ? QString() : Pin::shownName(mApi->userId());
    emit whoChanged();
    mRoom    = roomId;
    mCallId  = callId;
    mPartyId = randomId("phone");
    mTheirParty.clear();
    mTheirs.clear();        // run() isn't running
    mCandidates.clear();
    mTurnServer.clear();
    mTurnUser.clear();
    mTurnPassword.clear();
    mTurnReady = false;
    mStop = mTold = mVideoWanted = false;
    mShared = mSpeak = mSoundIn = mSoundOut = mAnswer = mOneToOne = false;
    mServerUrl.clear();
    mServerToken.clear();
    mRoomKeys.clear();
    mRingEvent.clear();
    mPeople.clear();
    mLostTimes = 0;
    mVideoOffered = mCameraWished = false;
    mCameraTold = mVideoBegun = mTheirCameraOff = false;
    setPlain(false);
    mSeconds = 0;
    mMuted = mLoud = mHeld = false;
    mRingerMuted = false;
    emit soundChanged();
    emit secondsChanged();
}

void Call::begin(const QString &roomId, bool video)
{
    if (!allowed() || active() || isRunning()) return;
    if (!mMain->isDirectChat(roomId) || newWay() || !mMain->callMembers(roomId).isEmpty()) {
        beginShared(roomId, video);
        return;
    }
    beginDirect(roomId, video);
}

void Call::beginDirect(const QString &roomId, bool video)
{
    QString id = randomId("pingberry");
    if (id.isEmpty()) return;
    start(mMain, roomId, id);
    mCalled = false;
    mVideoOffered = mCameraWished = video;
    if (video) setLoud(true); // see accept()
    setPhase("outgoing", tr("Preparing..."));
    onRoomEncryption(roomId); // asks the server if it isn't known
    mApi->fetchTurnServer(); // the answer comes to onTurnServer(), run() waits briefly for it
    QThread::start();
}

void Call::accept()
{
    if (mPhase != "incoming" || isRunning()) return;
    mRingTimer.stop();
    emit ringing(false);
    if (mVideoOffered) {
        // The phone is held in front of the face, not at the ear. A headset still goes first.
        setLoud(true);
        mCameraWished = cameraOnAnswer();
    }
    if (!mRingEvent.isEmpty()) {
        joinRoom(QString());
        setPhase("connecting", tr("Connecting..."));
        return;
    }
    mTold = true;
    setPhase("connecting", tr("Connecting..."));
    mApi->fetchTurnServer();
    QThread::start();
}

void Call::decline()
{
    if (mPhase != "incoming") return;
    if (mRingEvent.isEmpty()) {
        mApi->sendCallEvent(mRoom, "m.call.reject", event());
    } else {
        QVariantMap about, content;
        about["rel_type"] = QString("m.reference");
        about["event_id"] = mRingEvent;
        content["m.relates_to"] = about;
        mApi->sendCallEvent(mRoom, "org.matrix.msc4310.rtc.decline", content);
    }
    end(tr("Declined"), false);
}

void Call::hangUp()
{
    if (mPhase == "incoming") decline();
    else if (mPhase == "unanswered") dismiss();
    else if (active()) end(tr("Call ended"), true);
}

void Call::end(const QString &state, bool tell, const QString &reason)
{
    mRingTimer.stop();
    mSecondTimer.stop();
    emit ringing(false);
    emit ringback(false, mLoud);
    mStop = true;
    mVideoWanted = false;
    mVideoSend->finish(); // at once, whatever the connection still does
    showCamera("");
    leaveRoom();
    if (tell && mTold) {
        QVariantMap content = event();
        content["reason"] = reason;
        mApi->sendCallEvent(mRoom, "m.call.hangup", content);
    }
    mTold = false;
    setPhase("ended", state);
}

void Call::onDescribed(const QString &sdp)
{
    if (!active() || mStop) return;
    QVariantMap description, content = event();
    description["type"] = QString(mCalled ? "answer" : "offer");
    description["sdp"]  = sdp;
    content[mCalled ? "answer" : "offer"] = description;
    if (mCalled) {
        mApi->sendCallEvent(mRoom, "m.call.answer", content);
        return;
    }
    content["lifetime"] = RING_MS;
    mTold = true;
    mApi->sendCallEvent(mRoom, "m.call.invite", content);
    mRingTimer.start(RING_MS);
    setPhase("outgoing", tr("Calling..."));
    emit ringback(true, mLoud); // a soft tone while the other side rings
}

void Call::takeCandidates(const QVariantMap &content)
{
    QMutexLocker lock(&mMutex);
    foreach (const QVariant &v, content.value("candidates").toList()) {
        QString candidate = v.toMap().value("candidate").toString();
        if (!candidate.isEmpty() && mCandidates.size() < 40) mCandidates << candidate;
    }
}

void Call::onCallEvent(const QString &roomId, const QString &sender, const QString &type,
                       const QVariantMap &content, double age, bool encrypted)
{
    QString callId = content.value("call_id").toString(), party = content.value("party_id").toString();
    MatrixApi *api = qobject_cast<MatrixApi*>(QObject::sender());
    if (!api) return; // the account was closed meanwhile
    bool own = sender == api->userId();
    if (callId.isEmpty() || (own && party == mPartyId)) return;

    if (type == "m.call.invite") {
        double lifetime = content.contains("lifetime") ? content.value("lifetime").toDouble() : RING_MS;
        double left = lifetime - age;
        QString invitee = content.value("invitee").toString();
        const QVariantMap offer = content.value("offer").toMap();
        if (own || left < NOT_LATE || !api->isDirectChat(roomId) || offer.value("type").toString() != "offer" ||
            (!invitee.isEmpty() && invitee != api->userId())) return;
        // Not declined, as another device of ours may want to take it
        if (!allowed()) {
            emit note("Someone called, but calls are turned off");
            return;
        }
        if (active() || isRunning()) {
            emit note("Someone called during another call");
            return; // it rings on for them, until they give up
        }
        start(api, roomId, callId);
        if (api != mMain) emit note("Call: for account " + QString::number(api->accountNumber()));
        mCalled     = true;
        setPlain(!encrypted);
        mTheirParty = party;
        mTheirs     = offer.value("sdp").toString();
        mVideoOffered = CallLink::offersVideo(mTheirs.toUtf8().constData());
        noteTheirCamera(content);
        setPhase("incoming", tr("is calling"));
        mRingTimer.start(qMin(left, 120000.0));
        if (!CallKeys::phoneInUse()) emit ringing(true); // nobody wants that in their ear
        emit noticed(mApi->accountNumber(), mRoom, name(), mVideoOffered ? tr("Calling you with video") : tr("Calling you"));
        return;
    }
    // The other side can be one of our accounts too, and then the call is seen from both
    if (api != mApi || !active() || callId != mCallId || roomId != mRoom) return;
    if (!encrypted) setPlain(true); // any part of it will do for someone in between

    if (own) {
        // Taken or declined on another of our devices
        if (mPhase == "incoming" && (type == "m.call.answer" || type == "m.call.reject"))
            end(type == "m.call.answer" ? tr("Answered on another device") : tr("Declined on another device"), false);
    } else if (type == "m.call.answer") {
        if (mCalled || mPhase != "outgoing") return;
        mRingTimer.stop();
        emit ringback(false, mLoud);
        mTheirParty = party;
        QVariantMap chosen = event(); // so that their other devices stop ringing
        chosen["selected_party_id"] = party;
        mApi->sendCallEvent(mRoom, "m.call.select_answer", chosen);
        noteTheirCamera(content);
        setPhase("connecting", tr("Connecting..."));
        QMutexLocker lock(&mMutex);
        mTheirs = content.value("answer").toMap().value("sdp").toString();
    } else if (type == "m.call.candidates") {
        if (mTheirParty.isEmpty() || party == mTheirParty) takeCandidates(content);
    } else if (type == "m.call.sdp_stream_metadata_changed" || type == "org.matrix.call.sdp_stream_metadata_changed") {
        if (party == mTheirParty) noteTheirCamera(content);
    } else if (type == "m.call.select_answer") {
        if (mCalled && mPhase != "incoming" && content.value("selected_party_id").toString() != mPartyId)
            end(tr("Answered on another device"), false);
    } else if (type == "m.call.reject") {
        if (mPhase == "outgoing") end(tr("Declined"), false);
    } else if (type == "m.call.hangup") {
        bool missed = mPhase == "incoming";
        end(missed ? tr("Missed call") : tr("Call ended"), false);
        if (missed) emit noticed(mApi->accountNumber(), mRoom, name(), tr("Missed call"));
    }
}

void Call::onEventFailed(const QString &type)
{
    if (sender() != mApi || !active() || (type != "m.call.invite" && type != "m.call.answer")) return;
    mTold = false;
    end(tr("The call could not be sent"), false);
}

void Call::onRingTimeout()
{
    if (mPhase == "incoming") {
        end(tr("Missed call"), false);
        emit noticed(mApi->accountNumber(), mRoom, name(), tr("Missed call"));
    } else if (mPhase == "outgoing" && mRoomCall) {
        leaveRoom();
        mStop = true;
        emit ringback(false, mLoud);
        setPhase("unanswered", tr("No answer"));
    } else if (mPhase == "outgoing") {
        // Nobody picked up. Tell the other side that the call is over, but keep
        // the page open: the caller can leave a voice message or write one.
        if (mTold) {
            QVariantMap content = event();
            content["reason"] = "invite_timeout";
            mApi->sendCallEvent(mRoom, "m.call.hangup", content);
        }
        mTold = false;
        mStop = true; // the connection thread stops; the page stays
        emit ringback(false, mLoud);
        setPhase("unanswered", tr("No answer"));
    }
}

void Call::dismiss()
{
    if (mPhase == "unanswered") end(tr("Call ended"), false);
}

void Call::onConnected()
{
    if (mPhase != "connecting") return;
    setPhase("talking", "");
    mSecondTimer.start();
    emit beep(mLoud); // the call is through
}

void Call::onSecond()
{
    mSeconds++;
    emit secondsChanged();
}

void Call::onBroken(const QString &reason)
{
    if (active()) end(reason, true, "ice_failed");
}

// What the page says when a call ends by itself
static QString endWords(CallLink::Trouble trouble)
{
    switch (trouble) {
    case CallLink::None:          return QCoreApplication::translate("Call", "Call ended");
    case CallLink::Lost:          return QCoreApplication::translate("Call", "The connection was lost");
    case CallLink::Network:       return QCoreApplication::translate("Call", "No internet connection");
    case CallLink::NoWay:         return QCoreApplication::translate("Call", "Could not connect. One of the two networks doesn't let calls through. "
                                         "It may work on another Wi-Fi or on mobile data.");
    case CallLink::NotFinished:   return QCoreApplication::translate("Call", "Could not connect. The other side stopped answering, so try again.");
    case CallLink::NotUnderstood: return QCoreApplication::translate("Call", "Could not connect. The other app makes calls that don't work with Pingberry.");
    case CallLink::NotSecure:     return QCoreApplication::translate("Call", "The call was stopped, as it could not be made secure.");
    default:                      return QCoreApplication::translate("Call", "The call did not work. Try again.");
    }
}

// ---------------------------------------------------------------------------
// Shared calls, as Element Call makes them. Everyone in the chat can join. With two people it
// looks like a normal call: it rings, and it is over when one of them leaves.
// ---------------------------------------------------------------------------

void Call::beginShared(const QString &roomId, bool video)
{
    if (!allowed() || active() || isRunning()) return;
    start(mMain, roomId, randomId("shared"));
    mCalled   = false;
    mOneToOne = mMain->isDirectChat(roomId);
    mVideoOffered = mCameraWished = video;
    if (video) setLoud(true); // see accept()
    joinRoom(mOneToOne ? "ring" : "notification");
    setPhase("outgoing", tr("Preparing..."));
}

void Call::joinRoom(const QString &kind)
{
    mShared = true;
    mRoomCall = new RoomCall(mApi, mRoom, this);
    connect(mRoomCall, SIGNAL(ready(QString,QString,bool)), this, SLOT(onRoomReady(QString,QString,bool)));
    connect(mRoomCall, SIGNAL(key(QString,int,QByteArray)), this, SLOT(onRoomKey(QString,int,QByteArray)));
    connect(mRoomCall, SIGNAL(entered(bool)), this, SLOT(onRoomEntered(bool)));
    connect(mRoomCall, SIGNAL(declined(QString)), this, SLOT(onRoomDeclined(QString)));
    connect(mRoomCall, SIGNAL(failed(QString,bool)), this, SLOT(onRoomFailed(QString,bool)), Qt::QueuedConnection);
    connect(mRoomCall, SIGNAL(note(QString)), this, SLOT(onRoomNote(QString)));
    mRoomCall->join(kind, mVideoOffered);
    emit whoChanged();
}

void Call::leaveRoom()
{
    if (!mRoomCall) return;
    mRoomCall->leave();
    mRoomCall->disconnect(this);
    mRoomCall->deleteLater();
    mRoomCall = 0;
    mTold = false; // so no event of the older way
}

void Call::onRoomNote(const QString &text)
{
    emit note("Call: " + text);
}

void Call::onRoomReady(const QString &url, const QString &token, bool encrypted)
{
    if (sender() != mRoomCall || !active()) return;
    setPlain(!encrypted);
    {
        QMutexLocker lock(&mMutex);
        mServerUrl       = url;
        mServerToken     = token;
        mServerEncrypted = encrypted;
    }
    if (!isRunning()) QThread::start();
}

void Call::onRoomKey(const QString &identity, int index, const QByteArray &key)
{
    if (sender() != mRoomCall) return;
    QMutexLocker lock(&mMutex);
    if (mRoomKeys.size() >= 2000) return;
    RoomKey one = { identity, index, key };
    mRoomKeys << one;
}

void Call::onRoomEntered(bool alone)
{
    if (sender() != mRoomCall || !active()) return;
    mTold = true;
    if (!mOneToOne) {
        mSpeak = true; // whoever comes is heard at once
        setPhase("connecting", tr("Connecting..."));
    } else if (alone && mPhase == "outgoing") {
        mRingTimer.start(RING_MS);
        setPhase("outgoing", tr("Calling..."));
        emit ringback(true, mLoud);
    }
    onCallMembers(mRoom);
}

// Who is in the call has changed, or was asked for
void Call::onCallMembers(const QString &roomId)
{
    if (roomId != mRoom || !active() || (sender() != mApi && sender() != mRoomCall)) return;
    if (!mRoomCall && mRingEvent.isEmpty()) return; // one in the older way
    QStringList others, names;
    bool here = false; // another device of ours
    foreach (const QVariant &v, mApi->callMembers(mRoom)) {
        const QString user = v.toMap().value("userId").toString(), device = v.toMap().value("deviceId").toString();
        if (user == mApi->userId() && device == mApi->deviceId()) continue;
        if (user == mApi->userId()) here = true;
        others << user + " " + device;
        const QString name = mApi->memberName(mRoom, user);
        if (!names.contains(name)) names << name;
    }
    if (mPeople != names.join(", ")) {
        mPeople = names.join(", ");
        emit whoChanged();
    }
    if (mPhase == "incoming") {
        if (here) {
            end(tr("Answered on another device"), false);
        } else if (others.isEmpty()) {
            end(tr("Missed call"), false);
            emit noticed(mApi->accountNumber(), mRoom, name(), tr("Missed call"));
        }
        return;
    }
    if (!mTold || !mOneToOne) return;
    if (!others.isEmpty() && !mAnswer) {
        mAnswer = mSpeak = true;
        mRingTimer.stop();
        emit ringback(false, mLoud);
        if (mPhase == "outgoing") setPhase("connecting", tr("Connecting..."));
    } else if (others.isEmpty() && (mAnswer || mCalled)) {
        end(tr("Call ended"), false);
    }
}

void Call::onRoomDeclined(const QString &userId)
{
    Q_UNUSED(userId);
    if (sender() == mRoomCall && mOneToOne && mPhase == "outgoing") end(tr("Declined"), false);
}

void Call::onRoomFailed(const QString &message, bool noServer)
{
    if (sender() != mRoomCall || !active()) return;
    const QString roomId = mRoom;
    const bool video = mVideoOffered;
    const bool older = noServer && mOneToOne && !mCalled && mPhase == "outgoing" && !isRunning();
    end(message, false);
    if (!older) return;
    emit note("Call: in the older way instead");
    beginDirect(roomId, video);
}

void Call::onRoomCallEvent(const QString &roomId, const QString &sender, const QString &type,
                           const QVariantMap &content, double age, const QString &eventId)
{
    MatrixApi *api = qobject_cast<MatrixApi*>(QObject::sender());
    if (!api) return; // the account was closed meanwhile
    if (type == "org.matrix.msc4310.rtc.decline") {
        // By another device of ours
        if (api == mApi && sender == api->userId() && mPhase == "incoming" && !mRingEvent.isEmpty() &&
            content.value("m.relates_to").toMap().value("event_id").toString() == mRingEvent)
            end(tr("Declined on another device"), false);
        return;
    }
    const double left = qMin(content.value("lifetime", RING_MS).toDouble(), 120000.0) - age;
    if (sender == api->userId() || left < NOT_LATE || eventId.isEmpty()) return;
    if (!allowed()) {
        emit note("Someone called, but calls are turned off");
        return;
    }
    if (active() && api == mApi && roomId == mRoom) return; // we are in it already
    const bool direct = api->isDirectChat(roomId);
    if (content.value("notification_type").toString() != "ring" || !direct) {
        // For whoever wants to. A whole group doesn't make the phone ring.
        emit noticed(api->accountNumber(), roomId, api->roomInfo(roomId).value("displayName").toString(),
                     tr("%1 started a call").arg(api->memberName(roomId, sender)));
        return;
    }
    if (active() || isRunning()) {
        emit note("Someone called during another call");
        return;
    }
    start(api, roomId, randomId("shared"));
    if (api != mMain) emit note("Call: for account " + QString::number(api->accountNumber()));
    mCalled    = true;
    mOneToOne  = true;
    mRingEvent = eventId;
    mVideoOffered = content.value("m.call.intent").toString() == "video";
    setPhase("incoming", tr("is calling"));
    mRingTimer.start((int)left);
    if (!CallKeys::phoneInUse()) emit ringing(true);
    emit noticed(mApi->accountNumber(), mRoom, name(), tr("Calling you"));
    // They may have given up already. onCallMembers() ends it then.
    mApi->fetchCallMembers(mRoom);
}

// The way to the server broke, as when the phone goes from Wi-Fi to mobile data
void Call::onSoundLost()
{
    if (!active() || !mRoomCall) return;
    if (++mLostTimes > 5) {
        onBroken(tr("The connection was lost"));
        return;
    }
    emit note("Call: connecting again");
    mRoomCall->again();
}

// The next ones are called in the thread of run()
void Call::onRoomJoined(const QString &identity)
{
    Q_UNUSED(identity);
    mSoundIn = true;
}

void Call::onRoomLeft(const QString &reason)
{
    if (!reason.isEmpty()) emit note("Call: " + reason);
    mSoundOut = true;
}

void Call::onRoomSound(const QString &identity, int number, const QByteArray &opus)
{
    if (mSpeaker) mSpeaker->add(number, opus, identity);
}

void Call::onRoomPicture(const QByteArray &unit)
{
    mVideo->give(unit);
}

void Call::onRoomVideoFrom(const QString &identity)
{
    QMetaObject::invokeMethod(this, "onTheirVideo", Qt::QueuedConnection, Q_ARG(bool, !identity.isEmpty()));
}

void Call::runShared()
{
    Microphone microphone;
    Speaker speaker;
    mSpeaker = &speaker;
    QEventLoop events;
    QTime talked, waited;
    waited.start();
    int connections = 0;
    while (!mStop) {
        QString url, token;
        bool encrypted;
        {
            QMutexLocker lock(&mMutex);
            url       = mServerUrl;
            token     = mServerToken;
            encrypted = mServerEncrypted;
            mServerUrl.clear();
            mServerToken.clear();
        }
        if (url.isEmpty()) { // after it was lost, until there is a new login
            if (waited.elapsed() > 40000) {
                emit broken(endWords(CallLink::Lost));
                break;
            }
            microphone.take(); // not for later
            msleep(50);
            continue;
        }
        mSoundIn = mSoundOut = false;
        speaker.forget();
        CallRoom room;
        // They have to stay in this thread, and this object belongs to another
        connect(&room, SIGNAL(joined(QString)), this, SLOT(onRoomJoined(QString)), Qt::DirectConnection);
        connect(&room, SIGNAL(left(QString)), this, SLOT(onRoomLeft(QString)), Qt::DirectConnection);
        connect(&room, SIGNAL(sound(QString,int,QByteArray)), this, SLOT(onRoomSound(QString,int,QByteArray)), Qt::DirectConnection);
        connect(&room, SIGNAL(note(QString)), this, SLOT(onRoomNote(QString)), Qt::DirectConnection);
        connect(&room, SIGNAL(picture(QByteArray)), this, SLOT(onRoomPicture(QByteArray)), Qt::DirectConnection);
        connect(&room, SIGNAL(videoFrom(QString)), this, SLOT(onRoomVideoFrom(QString)), Qt::DirectConnection);
        bool camera = false, wasHeld = false;
        bool muted = mMuted || mHeld;
        room.setMuted(muted);
        room.join(url, token, encrypted);
        connections++;
        int keys = 0;
        QTime begun;
        begun.start();
        while (!mStop && !mSoundOut) {
            events.processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents); // CallRoom has a timer of 10 ms
            {
                QMutexLocker lock(&mMutex);
                for (; keys < mRoomKeys.size(); keys++) {
                    const RoomKey &one = mRoomKeys.at(keys);
                    if (one.identity.isEmpty()) room.setOurKey(one.index, one.key);
                    else room.setKey(one.identity, one.index, one.key);
                }
            }
            if (!mSoundIn && begun.elapsed() > 20000) {
                emit note("Call: the server for the sound can't be reached");
                break;
            }
            microphone.muted = muted;
            speaker.silent = mHeld;
            speaker.loud = mLoud;
            if (muted != (mMuted || mHeld)) {
                muted = mMuted || mHeld;
                room.setMuted(muted);
            }
            if (!mSoundIn || !mSpeak) continue;
            if (talked.isNull()) {
                talked.start();
                microphone.start();
                speaker.start();
                mVideo->start();
                emit connected();
                mVideoWanted = true; // the server takes it, whether someone looks or not
                QMetaObject::invokeMethod(this, "onVideoWanted", Qt::QueuedConnection);
            }
            foreach (const QByteArray &piece, microphone.take()) room.send(piece);
            // Our camera. During a phone call the others see it as turned off.
            if (camera != (mCameraOn && !mHeld)) {
                camera = mCameraOn && !mHeld;
                room.setCamera(camera);
            }
            if (room.takeKeyFrameWish() || (wasHeld && !mHeld)) mVideoSend->wantKeyFrame();
            wasHeld = mHeld;
            mVideoSend->setRate(room.videoRate());
            foreach (const VideoSend::Picture &picture, mVideoSend->take())
                if (camera) room.sendPicture(picture.unit, picture.ms);
            if (mVideo->takeTrouble()) room.askKeyFrame();
        }
        room.leave();
        emit note("Call: " + room.aboutSound());
        if (!room.aboutVideo().isEmpty()) emit note("Call: " + room.aboutVideo());
        onRoomVideoFrom(QString()); // until it is connected again
        if (mStop) break;
        waited.start();
        emit soundLost();
    }
    microphone.stop = true;
    speaker.stop = true;
    mVideo->finish();
    microphone.wait();
    speaker.wait();
    mVideo->wait(3000);
    QMetaObject::invokeMethod(this, "onVideoOver", Qt::QueuedConnection); // see run()
    mSpeaker = 0;
    {
        QMutexLocker lock(&mMutex);
        mRoomKeys.clear();
    }
    if (talked.isNull()) return;
    emit note("Call: " + QString::number(talked.elapsed() / 1000) + " s through a server, connected " +
              QString::number(connections) + " times, " + QString::number(speaker.most) + " voices at once");
    noteEnd(microphone, speaker);
}

void Call::run()
{
    if (mShared) {
        runShared();
        return;
    }
    // Wait briefly for the relay's login; without it the call tries to go directly
    for (int i = 0; i < 30; i++) {
        {
            QMutexLocker lock(&mMutex);
            if (mTurnReady) break;
        }
        if (mStop) return;
        msleep(100);
    }
    QString turnServer, turnUser, turnPassword;
    {
        QMutexLocker lock(&mMutex);
        turnServer   = mTurnServer;
        turnUser     = mTurnUser;
        turnPassword = mTurnPassword;
    }
    CallLink link;
    bool open = link.open(ADDRESS_SERVER, turnServer.toUtf8().constData(),
                          turnUser.toUtf8().constData(), turnPassword.toUtf8().constData());
    if (open && !mStop) {
        QString theirs;
        {
            QMutexLocker lock(&mMutex);
            theirs = mTheirs;
        }
        if (!mCalled) emit described(QString::fromLatin1(link.offer(mVideoOffered).c_str()));
        else if (link.setOffer(theirs.toUtf8().constData())) emit described(QString::fromLatin1(link.answer().c_str()));
    }

    Microphone microphone;
    Speaker speaker;
    QTime talked;
    bool wasHeld = false;
    while (open && !mStop) {
        link.step(5);
        std::vector<std::string> notes = link.takeNotes();
        for (size_t i = 0; i < notes.size(); i++) emit note("Call: " + QString::fromUtf8(notes[i].c_str()));
        if (link.state() == CallLink::Failed || link.state() == CallLink::Ended) break;
        {
            QMutexLocker lock(&mMutex);
            if (link.state() == CallLink::Waiting && !mTheirs.isEmpty()) link.setAnswer(mTheirs.toUtf8().constData());
            if (link.state() != CallLink::Waiting) {
                foreach (const QString &candidate, mCandidates) link.addWay(candidate.toLatin1().constData());
                mCandidates.clear();
            }
        }
        if (link.state() != CallLink::Talking) continue;
        microphone.muted = mMuted || mHeld;
        speaker.silent = mHeld;
        speaker.loud = mLoud;
        if (talked.isNull()) {
            emit connected();
            talked.start();
            microphone.start();
            speaker.start();
            if (link.videoPayload() >= 0) mVideo->start(); // phase 1c: H.264 comes in
            mVideoWanted = link.videoWanted();
            if (mVideoWanted) QMetaObject::invokeMethod(this, "onVideoWanted", Qt::QueuedConnection);
        }
        foreach (const QByteArray &piece, microphone.take())
            link.send(std::string(piece.constData(), piece.size()));
        // Our camera. During a phone call the picture stops as the sound does.
        if (link.takeKeyFrameWish() || (wasHeld && !mHeld)) mVideoSend->wantKeyFrame();
        wasHeld = mHeld;
        mVideoSend->setRate(link.videoRate());
        if (mVideo->takeTrouble()) link.askKeyFrame();
        foreach (const VideoSend::Picture &picture, mVideoSend->take())
            if (!mHeld) link.sendVideo(std::string(picture.unit.constData(), picture.unit.size()), picture.ms);
        std::vector<CallLink::Piece> pieces = link.take();
        for (size_t i = 0; i < pieces.size(); i++)
            speaker.add(pieces[i].number, QByteArray(pieces[i].opus.data(), pieces[i].opus.size()));
        std::vector<std::string> units = link.takeVideo();
        for (size_t i = 0; i < units.size(); i++)
            mVideo->give(QByteArray(units[i].data(), (int)units[i].size()));
    }
    microphone.stop = true;
    speaker.stop = true;
    mVideo->finish();
    if (!mStop) emit broken(endWords(link.trouble()));
    link.close();
    microphone.wait();
    speaker.wait();
    mVideo->wait(3000);
    // On the main thread, and after the last picture, which waits there already
    QMetaObject::invokeMethod(this, "onVideoOver", Qt::QueuedConnection);

    std::vector<std::string> notes = link.takeNotes();
    for (size_t i = 0; i < notes.size(); i++) emit note("Call: " + QString::fromUtf8(notes[i].c_str()));
    if (talked.isNull()) return;
    emit note("Call: " + QString::number(talked.elapsed() / 1000) + " s, sent " + QString::number(link.sent()) +
              ", received " + QString::number(link.received()) + ", refused " + QString::number(link.refused()));
    if (link.videoPayload() >= 0)
        emit note("Call: video: " + QString::number(link.videoFrames()) + " pictures in " +
                  QString::number(link.videoPackets()) + " packets, sent " + QString::number(link.videoSent()) +
                  " packets, " + QString::number(link.keyFrameWishes()) + " wishes for a key frame, sent again " + QString::number(link.videoSentAgain()) + "; lost " +
                  QString::number(link.videoLost()) + ", asked " + QString::number(link.keyFramesAsked()) +
                  " times; limits at the end " + QString::number(link.videoRate() / 1000) + " and " +
                  QString::number(link.theirMost() / 1000) + " kbit/s");
    noteEnd(microphone, speaker);
}

void Call::noteEnd(Microphone &microphone, Speaker &speaker)
{
    emit note("Call: microphone: " + microphone.how + ", loudest " + QString::number(microphone.loudest * 100 / 32768) +
              "%, breaks " + QString::number(microphone.breaks));
    emit note("Call: speaker: " + speaker.how + ", played " + QString::number(speaker.played) + ", missing " +
              QString::number(speaker.missing) + ", late " + QString::number(speaker.late) + ", left out " +
              QString::number(speaker.leftOut) + ", ran out " + QString::number(speaker.waits) + ", breaks " +
              QString::number(speaker.breaks));
    if (!speaker.ways.isEmpty()) emit note("Call: way out: " + speaker.ways);
    QString problems = (microphone.problems + speaker.problems).trimmed();
    if (!problems.isEmpty()) emit note("Call: " + problems);
}
