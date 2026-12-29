#ifndef NOTIFIER_HPP
#define NOTIFIER_HPP

#include <QMap>
#include <QObject>
#include <QString>

// Posts BlackBerry notifications while the app isn't in front of the user: sound,
// LED, preview and an entry in the Hub. There is at most one per room.
#include <QTime>
#include <QTimer>
#include <bb/device/VibrationController>
#include <bb/multimedia/MediaPlayer>
#include <bb/platform/NotificationApplicationSettings>
#include <audio/audio_manager_routing.h>

class Notifier : public QObject
{
    Q_OBJECT
public:
    explicit Notifier(QObject *parent = 0);
    virtual ~Notifier();

    // Minimised, covered, or the screen is off
    bool inBackground() const { return mAsleep || !mFullscreen; }
    // How the phone is set for this app, for the log
    QString settings() const;

public slots:
    // account is its number, and always if it should also be shown while the app is
    // on screen
    void show(int account, const QString &roomId, const QString &title, const QString &text, bool always);
    void clear(int account, const QString &roomId);
    void clearAll(int account);
    // Someone wants attention: vibrate, unless the phone is set to be quiet
    void buzz();
    // A call: rings and vibrates until it is turned off, as the phone is set
    void ring(bool on);
    // An outgoing call: a soft tone while the other side rings, as the phone is set.
    // loud: through the loudspeaker, or the earpiece, as the call is set
    void ringback(bool on, bool loud);
    // The call connected: a short beep, through the same way as the call
    void beep(bool loud);
    // The app has its own Hub tab, so keep out of the Notifications tab
    void useOwnHubTab();

signals:
    void backgroundChanged(bool inBackground);

private slots:
    void onFullscreen();
    void onNotFullscreen();
    void onAsleep();
    void onAwake();
    void vibrate();
    void shake();
    void endBeep();

private:
    void setState(bool fullscreen, bool asleep);
    // A handle for call sounds, routed to the earpiece or the loudspeaker
    unsigned int callSoundHandle(unsigned int &handle, bool loud);
    void letGo(bb::multimedia::MediaPlayer *&player, unsigned int &handle);

    bb::platform::NotificationApplicationSettings mSettings; // kept, as it may know them later
    bb::device::VibrationController mVibration;
    QTime mLastBuzz;
    int mBuzzes;            // still to come
    bb::multimedia::MediaPlayer *mRing;
    bb::multimedia::MediaPlayer *mRingback;
    bb::multimedia::MediaPlayer *mBeep;
    unsigned int mRingbackHandle;
    unsigned int mBeepHandle;
    QTimer mBeepEnd;
    bool mRinging;
    bool mRingingBack;
    bool mFullscreen;
    bool mAsleep;
    bool mOwnHubTab;
    QMap<QString, QString> mKeys; // account and room ID -> notification key
};

#endif
