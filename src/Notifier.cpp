#include "Notifier.hpp"
#include "AppId.hpp"

#include <QDebug>
#include <QTimer>
#include <QUrl>
#include <bb/cascades/Application>
#include <bb/platform/Notification>
#include <bb/platform/NotificationGlobalSettings>
#include <bb/platform/NotificationMode>
#include <bb/platform/NotificationType>
#include <bb/platform/NotificationDefaultApplicationSettings>
#include <bb/system/InvokeRequest>

using namespace bb::platform;

Notifier::Notifier(QObject *parent)
    : QObject(parent)
    , mBuzzes(0)
    , mRing(0)
    , mRingback(0)
    , mBeep(0)
    , mRingbackHandle(0)
    , mBeepHandle(0)
    , mRinging(false)
    , mRingingBack(false)
    , mFullscreen(true)
    , mAsleep(false)
    , mOwnHubTab(false)
{
    mBeepEnd.setSingleShot(true);
    mBeepEnd.setInterval(1500); // the beep takes 0.3 s, and some time to load
    connect(&mBeepEnd, SIGNAL(timeout()), this, SLOT(endBeep()));
    QObject *app = bb::cascades::Application::instance();
    connect(app, SIGNAL(fullscreen()), this, SLOT(onFullscreen()));
    connect(app, SIGNAL(thumbnail()),  this, SLOT(onNotFullscreen()));
    connect(app, SIGNAL(invisible()),  this, SLOT(onNotFullscreen()));
    connect(app, SIGNAL(asleep()),     this, SLOT(onAsleep()));
    connect(app, SIGNAL(awake()),      this, SLOT(onAwake()));

    // Previews and the LED are off unless asked for. This only sets the default: the user's
    // own choice in the phone's settings wins.
    NotificationDefaultApplicationSettings settings;
    settings.setPreview(NotificationPriorityPolicy::Allow);
    settings.setLed(NotificationPolicy::Allow);
    settings.apply();
}

Notifier::~Notifier()
{
    letGo(mRingback, mRingbackHandle);
    letGo(mBeep, mBeepHandle);
}

QString Notifier::settings() const
{
    return "Notifications: alerts " + QString(mSettings.alertsEnabled() ? "on" : "off") +
           ", LED " + QString::number((int)mSettings.led()) + ", sound " + QString::number((int)mSettings.sound()) +
           ", preview " + QString::number((int)mSettings.preview()) +
           ", mode " + QString::number((int)NotificationGlobalSettings().mode());
}

static QString place(int account, const QString &roomId)
{
    return QString::number(account) + " " + roomId;
}

void Notifier::show(int account, const QString &roomId, const QString &title, const QString &text,
                    bool always)
{
    if (!inBackground() && !always) return;
    clear(account, roomId);

    // Tapping it opens the room; see MatrixClient::onInvoked()
    bb::system::InvokeRequest request;
    request.setTarget(APP_ID ".open");
    request.setAction("bb.action.OPEN");
    request.setMimeType("application/x-matrixclient-room");
    request.setData(place(account, roomId).toUtf8());

    Notification notification;
    notification.setTitle(title);
    notification.setBody(text);
    notification.setInvokeRequest(request);
    if (mOwnHubTab)
        notification.setType(NotificationType::HubOff);
    NotificationError::Type error = notification.notify();
    if (error != NotificationError::None) {
        qWarning() << "Notifier: could not notify, error" << (int)error;
        return;
    }
    // It stays in the Hub after the object is gone, and is found by its key
    mKeys[place(account, roomId)] = notification.key();
}

void Notifier::clear(int account, const QString &roomId)
{
    QString key = place(account, roomId);
    if (mKeys.contains(key))
        Notification::deleteFromInbox(mKeys.take(key));
}

void Notifier::clearAll(int account)
{
    foreach (const QString &key, mKeys.keys()) {
        if (key.startsWith(QString::number(account) + " "))
            Notification::deleteFromInbox(mKeys.take(key));
    }
}

void Notifier::buzz()
{
    // Nobody can keep the phone shaking
    if (mLastBuzz.isValid() && mLastBuzz.elapsed() < 5000) return;
    NotificationMode::Type mode = NotificationGlobalSettings().mode();
    if (mode == NotificationMode::Silent || mode == NotificationMode::PhoneOnly ||
        mode == NotificationMode::AlertsOff) return;
    mLastBuzz.start();
    mBuzzes = 3;
    vibrate();
}

void Notifier::vibrate()
{
    if (mBuzzes-- <= 0) return;
    mVibration.start(100, 250);
    QTimer::singleShot(400, this, SLOT(vibrate()));
}

void Notifier::ring(bool on)
{
    if (on == mRinging) return;
    mRinging = on;
    if (!on) {
        if (mRing) mRing->stop();
        mVibration.stop(); // a buzz in progress would otherwise run on without the sound
        return;
    }
    NotificationMode::Type mode = NotificationGlobalSettings().mode();
    if (mode == NotificationMode::Normal || mode == NotificationMode::Unknown) {
        if (!mRing) {
            mRing = new bb::multimedia::MediaPlayer(this);
            mRing->setSourceUrl(QUrl("asset:///sounds/ring.wav"));
            mRing->setRepeatMode(bb::multimedia::RepeatMode::Track);
        }
        mRing->play();
    }
    if (mode != NotificationMode::Silent && mode != NotificationMode::PhoneOnly && mode != NotificationMode::AlertsOff)
        shake();
}

// A handle for a call sound, routed to the earpiece or the loudspeaker. The media
// player alone would use the multimedia path, which is always the loudspeaker.
// It has to be given back with letGo() as soon as the sound is over.
unsigned int Notifier::callSoundHandle(unsigned int &handle, bool loud)
{
    if (!handle) {
        if (audio_manager_get_handle(AUDIO_TYPE_VOICE, 0, false, &handle) < 0) return 0;
    }
    // AUDIO_DEVICE_DEFAULT would mean "whatever is playing now", usually the speaker
    audio_manager_set_handle_type(handle, AUDIO_TYPE_VOICE,
                                  loud ? AUDIO_DEVICE_SPEAKER : AUDIO_DEVICE_HANDSET,
                                  AUDIO_DEVICE_DEFAULT);
    return handle;
}

// Ends a call sound. A handle of the type "voice" decides the way out for the whole app
// as long as it exists, also in silence. When these were kept, the voice in the call
// stayed on the earpiece or loudspeaker that was set when it connected.
void Notifier::letGo(bb::multimedia::MediaPlayer *&player, unsigned int &handle)
{
    if (player) player->stop();
    delete player; // before its handle
    player = 0;
    if (handle) audio_manager_free_handle(handle);
    handle = 0;
}

// While an outgoing call rings: a soft tone, as the phone is set. No vibration; the
// person is looking at the screen or holding the phone to the ear.
void Notifier::ringback(bool on, bool loud)
{
    if (on && mRingingBack) {
        // Already ringing: the way out may have changed. The audio manager does not
        // re-route a stream that is playing, so stop and start it again.
        if (mRingback) {
            mRingback->stop();
            unsigned int handle = callSoundHandle(mRingbackHandle, loud);
            if (handle) mRingback->setAudioManagerHandle(handle);
            mRingback->play();
        }
        return;
    }
    if (on == mRingingBack) return;
    mRingingBack = on;
    if (!on) {
        letGo(mRingback, mRingbackHandle);
        return;
    }
    NotificationMode::Type mode = NotificationGlobalSettings().mode();
    if (mode == NotificationMode::Normal || mode == NotificationMode::Unknown) {
        if (!mRingback) {
            mRingback = new bb::multimedia::MediaPlayer(this);
            mRingback->setSourceUrl(QUrl("asset:///sounds/ringback.wav"));
            mRingback->setRepeatMode(bb::multimedia::RepeatMode::Track);
        }
        unsigned int handle = callSoundHandle(mRingbackHandle, loud);
        if (handle) mRingback->setAudioManagerHandle(handle);
        mRingback->play();
    }
}

// The call connected: a short beep, also when the phone is set to be quiet, as the
// person is actively on the call and expects to hear something.
void Notifier::beep(bool loud)
{
    endBeep();
    mBeep = new bb::multimedia::MediaPlayer(this);
    mBeep->setSourceUrl(QUrl("asset:///sounds/connected.wav"));
    unsigned int handle = callSoundHandle(mBeepHandle, loud);
    if (handle) mBeep->setAudioManagerHandle(handle);
    mBeep->play();
    mBeepEnd.start();
}

void Notifier::endBeep()
{
    mBeepEnd.stop();
    letGo(mBeep, mBeepHandle);
}

void Notifier::shake()
{
    if (!mRinging) return;
    mVibration.start(100, 700);
    QTimer::singleShot(1500, this, SLOT(shake()));
}

void Notifier::useOwnHubTab()
{
    mOwnHubTab = true;
}

void Notifier::setState(bool fullscreen, bool asleep)
{
    bool before = inBackground();
    mFullscreen = fullscreen;
    mAsleep     = asleep;
    if (inBackground() != before)
        emit backgroundChanged(inBackground());
}

void Notifier::onFullscreen()    { setState(true, mAsleep); }
void Notifier::onNotFullscreen() { setState(false, mAsleep); }
void Notifier::onAsleep()        { setState(mFullscreen, true); }
void Notifier::onAwake()         { setState(mFullscreen, false); }
