#include "CallKeys.hpp"

#include <audio/audio_manager_voice_service.h>
#include <bps/navigator.h>
#include <bps/sensor.h>

using namespace bb::multimedia;

CallKeys::CallKeys(QObject *parent)
    : QObject(parent)
    , mActive(false)
    , mNear(false)
    , mInUse(false)
{
    subscribe(navigator_get_domain());
    subscribe(sensor_get_domain());
    mLook.setInterval(1000);
    connect(&mLook, SIGNAL(timeout()), this, SLOT(onLook()));
}

CallKeys::~CallKeys()
{
    setActive(false);
}

bool CallKeys::phoneInUse()
{
    audio_manager_voice_service_status_t status = AUDIO_VOICE_OFF;
    return audio_manager_get_voice_service_status(AUDIO_VOICE_CELLULAR, &status) >= 0 && status == AUDIO_VOICE_ON;
}

void CallKeys::setActive(bool active)
{
    if (active == mActive) return;
    mActive = active;
    bool sensor = sensor_is_supported(SENSOR_TYPE_PROXIMITY);
    if (active) {
        if (sensor) sensor_request_events(SENSOR_TYPE_PROXIMITY);
        MediaKey::Type keys[] = { MediaKey::VolumeUp, MediaKey::VolumeDown, MediaKey::PlayPause };
        for (int i = 0; i < 3; i++) {
            MediaKeyWatcher *watcher = new MediaKeyWatcher(keys[i], this);
            connect(watcher, SIGNAL(shortPress(bb::multimedia::MediaKey::Type)),
                    this, SLOT(onMediaKey(bb::multimedia::MediaKey::Type)));
            mWatchers << watcher;
        }
        mInUse = false;
        mLook.start();
        return;
    }
    if (sensor) sensor_stop_events(SENSOR_TYPE_PROXIMITY);
    mLook.stop();
    // One of them may have led here
    foreach (MediaKeyWatcher *watcher, mWatchers) watcher->deleteLater();
    mWatchers.clear();
    if (mNear) {
        mNear = false;
        emit nearChanged();
    }
}

void CallKeys::event(bps_event_t *event)
{
    if (!mActive) return;
    int domain = bps_event_get_domain(event);
    if (domain == sensor_get_domain() && bps_event_get_code(event) == SENSOR_PROXIMITY_READING) {
        bool near = sensor_event_get_proximity(event) < 0.5f;
        if (near == mNear) return;
        mNear = near;
        emit nearChanged();
    } else if (domain == navigator_get_domain() && bps_event_get_code(event) == NAVIGATOR_SYSKEY_PRESS) {
        int key = navigator_event_get_syskey_key(event);
        const char *id = navigator_event_get_syskey_id(event);
        if (!id || (key != NAVIGATOR_SYSKEY_SEND && key != NAVIGATOR_SYSKEY_END)) return;
        navigator_syskey_press_response(id, true); // or it would open the phone, or close the app
        if (key == NAVIGATOR_SYSKEY_SEND) emit green();
        else emit red();
    }
}

void CallKeys::onMediaKey(MediaKey::Type key)
{
    if (key == MediaKey::PlayPause) emit button();
    else emit volume();
}

void CallKeys::onLook()
{
    bool inUse = phoneInUse();
    if (inUse == mInUse) return;
    mInUse = inUse;
    emit phoneInUseChanged(inUse);
}
