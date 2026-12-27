#ifndef CALLKEYS_HPP
#define CALLKEYS_HPP

#include <QObject>
#include <QTimer>
#include <bb/AbstractBpsEventHandler>
#include <bb/multimedia/MediaKey>
#include <bb/multimedia/MediaKeyWatcher>

// What the phone has for calls, while there is one of ours: the green and red keys (on the
// Q20), the button of a headset, the volume keys, the sensor at the ear, and whether there is
// a normal phone call at the same time.
class CallKeys : public QObject, public bb::AbstractBpsEventHandler
{
    Q_OBJECT

public:
    explicit CallKeys(QObject *parent = 0);
    virtual ~CallKeys();

    // Otherwise the keys do what they always do
    void setActive(bool active);
    bool near() const      { return mNear; }
    // Needs no call of ours
    static bool phoneInUse();

    virtual void event(bps_event_t *event);
    using QObject::event;

signals:
    void green();
    void red();
    void button();          // of a headset
    void volume();
    void nearChanged();
    void phoneInUseChanged(bool inUse);

private slots:
    void onMediaKey(bb::multimedia::MediaKey::Type key);
    void onLook();

private:
    bool mActive, mNear, mInUse;
    QTimer mLook;
    QList<bb::multimedia::MediaKeyWatcher*> mWatchers;
};

#endif
