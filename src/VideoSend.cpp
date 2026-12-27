#include "VideoSend.hpp"

#include <QMutexLocker>
#include <QTime>

#include <camera/camera_encoder.h>

static const unsigned int WIDTH = 640, HEIGHT = 480;
static const double RATE = 15;
static const int BITS = 512000;             // each second, at most
static const int PATIENCE = 5000;           // ms without a picture until we give up

static void onEncoded(camera_handle_t, camera_buffer_t *buffer, void *self)
{
    static_cast<VideoSend *>(self)->encoded(buffer);
}

static void onStatus(camera_handle_t, camera_devstatus_t status, uint16_t extra, void *self)
{
    static_cast<VideoSend *>(self)->status(status, extra);
}

VideoSend::VideoSend(QObject *parent)
    : QThread(parent), mHandle(CAMERA_HANDLE_INVALID), mStop(false), mFailed(false),
      mWished(BITS), mRate(BITS), mChanges(0), mRestarts(false), mCheck(false), mBytesThen(0),
      mWish(false), mGone(false), mCount(0), mKeys(0), mDropped(0), mBytes(0)
{
}

VideoSend::~VideoSend()
{
    finish();
    wait(5000);
}

void VideoSend::begin()
{
    if (isRunning()) return;
    mStop = mFailed = false; // here and not in run(), or a quick finish() would be lost
    mPictures.clear();
    mWish = mGone = false;
    mCount = mKeys = mDropped = mChanges = 0;
    mRestarts = mCheck = false;
    mRate = qMin((int)mWished, BITS);
    mBytes = 0;
    start();
}

void VideoSend::setPreview(const QString &group, const QString &id)
{
    if (isRunning()) return;
    mGroup    = group.toAscii();
    mWindowId = id.toAscii();
}

void VideoSend::finish()
{
    mStop = true;
}

QList<VideoSend::Picture> VideoSend::take()
{
    QMutexLocker lock(&mMutex);
    QList<Picture> pictures = mPictures;
    mPictures.clear();
    return pictures;
}

void VideoSend::wantKeyFrame()
{
    QMutexLocker lock(&mMutex);
    mWish = true;
}

void VideoSend::say(const QString &text)
{
    emit message("Camera: " + text);
}

bool VideoSend::check(const QString &what, camera_error_t error)
{
    if (error != CAMERA_EOK) say(what + " failed, error " + QString::number((int)error));
    return error == CAMERA_EOK;
}

void VideoSend::encoded(camera_buffer_t *buffer)
{
    if (!buffer || !buffer->framebuf || buffer->frametype != CAMERA_FRAMETYPE_COMPRESSEDVIDEO) return;
    // Not framesize, which is only the size of the description
    const uint64_t size = buffer->framedesc.compvid.bufsize;
    if (size == 0 || size > 262144) return;
    bool first = false;
    {
        QMutexLocker lock(&mMutex);
        if (mGone || mStop) return;
        if (mPictures.size() >= 15) { // nobody takes them; go on with a whole one
            mDropped += mPictures.size();
            mPictures.clear();
            mWish = true;
        }
        Picture picture;
        picture.unit = QByteArray(reinterpret_cast<const char *>(buffer->framebuf), (int)size);
        picture.ms   = buffer->frametimestamp / 1000.0;
        mPictures << picture;
        first = mCount++ == 0;
        if (buffer->framedesc.compvid.keyframe) mKeys++;
        mBytes += size;
    }
    if (first) emit begun();
}

void VideoSend::status(camera_devstatus_t status, uint16_t extra)
{
    if (status == CAMERA_STATUS_RESOURCENOTAVAIL || status == CAMERA_STATUS_POWERDOWN ||
        status == CAMERA_STATUS_DISCONNECTED || status == CAMERA_STATUS_MM_ERROR) {
        {
            QMutexLocker lock(&mMutex); // waits until encoded() has its copy
            if (mGone) return;
            mGone = true;
        }
        // The system waits for this before it takes the memory away
        if (status == CAMERA_STATUS_RESOURCENOTAVAIL) camera_deregister_resource(mHandle);
        say(QString("taken away by the system, status %1 (%2)").arg((int)status).arg(extra));
    } else if (status == CAMERA_STATUS_VIDEO_PAUSE) {
        say("paused by the system");
    } else if (status == CAMERA_STATUS_VIDEO_RESUME) {
        wantKeyFrame();
    }
}

bool VideoSend::open()
{
    if (!check("init encoder", camera_init_video_encoder())) return false;
    // Only to read isn't enough: then it refuses all settings
    if (!check("open", camera_open(CAMERA_UNIT_FRONT, CAMERA_MODE_RW, &mHandle))) {
        mHandle = CAMERA_HANDLE_INVALID;
        return false;
    }
    if (!check("register", camera_register_resource(mHandle))) say("goes on without");
    // Width, height and rate only count together
    if (!check("viewfinder mode", camera_set_vf_mode(mHandle, CAMERA_VFMODE_VIDEO)) ||
        !check("viewfinder size", camera_set_vf_property(mHandle, CAMERA_IMGPROP_WIDTH, WIDTH,
               CAMERA_IMGPROP_HEIGHT, HEIGHT, CAMERA_IMGPROP_FRAMERATE, (double)30, CAMERA_IMGPROP_ROTATION, 0u)) ||
        !check("video size", camera_set_video_property(mHandle, CAMERA_IMGPROP_VIDEOCODEC, CAMERA_VIDEOCODEC_H264,
               CAMERA_IMGPROP_WIDTH, WIDTH, CAMERA_IMGPROP_HEIGHT, HEIGHT, CAMERA_IMGPROP_FRAMERATE, RATE,
               CAMERA_IMGPROP_ROTATION, 0u))) return false;
    // The camera draws the preview itself, into a window that it makes. A call without it is
    // better than none.
    if (!mGroup.isEmpty())
        check("preview", camera_set_vf_property(mHandle, CAMERA_IMGPROP_CREATEWINDOW, 1,
              CAMERA_IMGPROP_WIN_GROUPID, mGroup.constData(), CAMERA_IMGPROP_WIN_ID, mWindowId.constData()));
    // Without these it would still work, only with other numbers
    check("rate control", camera_set_videoencoder_parameter(mHandle, CAMERA_H264AVC_RATECONTROL, CAMERA_H264AVC_RATECONTROL_CBR));
    check("bitrate", camera_set_videoencoder_parameter(mHandle, CAMERA_H264AVC_BITRATE, (unsigned int)mRate));
    check("level", camera_set_videoencoder_parameter(mHandle, CAMERA_H264AVC_LEVEL, CAMERA_H264AVC_LEVEL_31));
    check("key frames", camera_set_videoencoder_parameter(mHandle, CAMERA_H264AVC_KEYFRAMEINTERVAL, 15u));
    // But not this one: it is the only kind that was agreed on with the other side
    if (!check("profile", camera_set_videoencoder_parameter(mHandle, CAMERA_H264AVC_PROFILE, CAMERA_H264AVC_PROFILE_CONSTRAINEDBASELINE)))
        return false;
    return check("viewfinder", camera_start_viewfinder(mHandle, 0, &onStatus, this));
}

// No callback for the sound, so that the microphone stays with the call
bool VideoSend::encode()
{
    return check("encoding", camera_start_encode(mHandle, 0, &onEncoded, 0, &onStatus, this));
}

// The SDK only says that the rate can be set before encoding. So it is tried while it runs, and
// if that is refused or changes nothing, encoding starts again with the new one. The camera and
// the preview go on meanwhile. False: it could not be started again.
bool VideoSend::followRate()
{
    const int since = mChanged.elapsed(), wished = qMin((int)mWished, BITS);
    bool restart = false;
    if (mCheck && since > 3000) {
        mCheck = false;
        QMutexLocker lock(&mMutex);
        if ((mBytes - mBytesThen) * 8000 / since > mRate * 1.5) mRestarts = restart = true;
    }
    // Down at once, as something is piling up, and up in larger steps
    const bool down = wished < mRate * 0.85 && since > (mRestarts ? 3000 : 1000);
    const bool up = (wished > mRate * 1.25 || (wished == BITS && mRate < BITS)) && since > (mRestarts ? 8000 : 4000);
    if (!restart && !down && !up) return true;
    mRate = wished;
    mChanges++;
    if (!mRestarts) {
        const camera_error_t error = camera_set_videoencoder_parameter(mHandle, CAMERA_H264AVC_BITRATE, (unsigned int)mRate);
        if (error == CAMERA_EOK) mCheck = down; // less than allowed can also be a quiet picture
        else mRestarts = true;
    }
    bool good = true;
    if (mRestarts) {
        camera_stop_encode(mHandle);
        check("bitrate", camera_set_videoencoder_parameter(mHandle, CAMERA_H264AVC_BITRATE, (unsigned int)mRate));
        good = encode();
        for (int i = 0; !good && i < 3 && !mStop; i++) {
            msleep(200);
            good = encode();
        }
    }
    mChanged.start();
    QMutexLocker lock(&mMutex);
    mBytesThen = mBytes;
    return good;
}

void VideoSend::run()
{
    QTime clock;
    clock.start();
    bool encoding = false;
    if (open() && !mStop) encoding = encode();
    mChanged.start();
    mBytesThen = 0;
    QTime quiet, forced;
    quiet.start();
    int seen = 0;
    while (encoding && !mStop) {
        msleep(20);
        bool wish = false;
        {
            QMutexLocker lock(&mMutex);
            if (mGone) break;
            if (mCount != seen) {
                seen = mCount;
                quiet.restart();
            }
            // Not too often: several can be asked for before the first arrives there
            if (mWish && (forced.isNull() || forced.elapsed() > 500)) {
                wish = true;
                mWish = false;
            }
        }
        if (wish) {
            forced.start();
            camera_force_video_keyframe(mHandle);
        }
        if (!followRate()) {
            encoding = false;
            break;
        }
        if (quiet.elapsed() > PATIENCE) {
            say("no pictures any more");
            break;
        }
    }
    mFailed = !mStop;
    if (mHandle != CAMERA_HANDLE_INVALID) {
        if (encoding) camera_stop_encode(mHandle);
        camera_stop_viewfinder(mHandle);
        camera_close(mHandle);
        mHandle = CAMERA_HANDLE_INVALID;
    }
    QMutexLocker lock(&mMutex);
    mPictures.clear();
    say(QString("off after %1 s: %2 pictures, %3 whole, %4 kB, %5 dropped, %6 changes of the rate%7, %8 kbit/s at the end").arg(clock.elapsed() / 1000)
        .arg(mCount).arg(mKeys).arg((int)(mBytes / 1024)).arg(mDropped).arg(mChanges)
        .arg(mRestarts ? " by starting again" : "").arg(mRate / 1000));
}
