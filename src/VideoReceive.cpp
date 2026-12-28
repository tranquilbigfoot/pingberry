#include "VideoReceive.hpp"
#include "LockedPicture.hpp"
#include "VideoFrame.hpp"
#include "VideoWindow.hpp"

#include <vpx/vp8dx.h>

#include <string.h>

VideoReceive::VideoReceive(QObject *parent)
    : QThread(parent), mFinish(false), mDropped(0), mWaiting(true), mWindow(0), mRendered(0),
      mPending(0), mSkipped(0),
      mCount(0), mFrames(0), mErrMBs(0), mBytes(0), mRefused(0), mHaveInfo(false), mVp8Ready(false), mVp8Frames(0)
{
    memset(&mInfo, 0, sizeof mInfo);
    // Emitted from the decoding thread, received here on the GUI thread
    connect(this, SIGNAL(frameReady(QByteArray,int,int)), this, SLOT(onFrame(QByteArray,int,int)));
}

VideoReceive::~VideoReceive()
{
    finish();
    wait(3000);
}

void VideoReceive::give(const QByteArray &unit)
{
    QMutexLocker lock(&mMutex);
    if (mQueue.size() >= 45) {
        // The decoder is slower than the network. Go on with a new picture, as what waits here
        // would be shown later and later.
        mDropped += mQueue.size();
        mQueue.clear();
        mWaiting = true;
    }
    if (mWaiting && !LockedPicture::whole(std::string(unit.constData(), unit.size()))) {
        mTrouble.fetchAndStoreRelaxed(1);
        mDropped++;
        return;
    }
    mWaiting = false;
    mQueue.push_back(unit);
}

void VideoReceive::finish()
{
    QMutexLocker lock(&mMutex);
    mFinish = true;
}

void VideoReceive::setWindow(VideoWindow *window)
{
    mWindow = window;
}

void VideoReceive::say(const QString &text)
{
    emit message("Video: " + text);
}

void VideoReceive::onFrame(const QByteArray &i420, int w, int h)
{
    mPending.deref();
    if (mWindow)
        mWindow->writeFrame(i420, w, h);
    mRendered++;
}

void VideoReceive::collect(H264SwDecInst inst, bool endOfStream)
{
    H264SwDecPicture pic;
    while (H264SwDecNextPicture(inst, &pic, endOfStream ? 1 : 0) == H264SWDEC_PIC_RDY) {
        mFrames++;
        mErrMBs += pic.nbrOfErrMBs;
        if (mPending.fetchAndAddRelaxed(0) > 2) {
            mSkipped++; // the screen is behind; drop instead of piling up
        } else {
            QByteArray frame;
            int w = 0, h = 0;
            if (videoFrameI420(mInfo, mHaveInfo, (const unsigned char *)pic.pOutputPicture, frame, w, h)) {
                mPending.ref();
                emit frameReady(frame, w, h);
            }
        }
        if (mFrames == 1) emit begun();
    }
}

// Its decoder is only made for those who need it
void VideoReceive::decodeVp8(const QByteArray &unit)
{
    if (!mVp8Ready) {
        if (vpx_codec_dec_init(&mVp8, vpx_codec_vp8_dx(), 0, 0) != VPX_CODEC_OK) {
            if (mRefused++ == 0) say("the VP8 decoder could not start");
            return;
        }
        mVp8Ready = true;
    }
    if (vpx_codec_decode(&mVp8, (const unsigned char *)unit.constData(), unit.size(), 0, 0) != VPX_CODEC_OK) {
        mRefused++;
        mTrouble.fetchAndStoreRelaxed(1);
    }
    vpx_codec_iter_t at = 0;
    while (const vpx_image_t *image = vpx_codec_get_frame(&mVp8, &at)) {
        mFrames++;
        mVp8Frames++;
        QByteArray frame;
        int w = 0, h = 0;
        if (mPending.fetchAndAddRelaxed(0) > 2) {
            mSkipped++; // see collect()
        } else if (videoFrameVp8(image, frame, w, h)) {
            mPending.ref();
            emit frameReady(frame, w, h);
        }
        if (mFrames == 1) emit begun();
    }
}

void VideoReceive::run()
{
    {
        QMutexLocker lock(&mMutex);
        mFinish = false; // the same object serves the next call
        mQueue.clear();
        mDropped = 0;
        mWaiting = true;
    }
    mCount = mFrames = mErrMBs = mBytes = mRefused = 0;
    mHaveInfo = false;
    mVp8Frames = 0;
    mRendered = 0;
    mSkipped = 0;
    mPending.fetchAndStoreRelaxed(0);
    mTrouble.fetchAndStoreRelaxed(0);
    H264SwDecInst inst = 0;
    if (H264SwDecInit(&inst, 1) != H264SWDEC_OK || !inst) { // no reordering: I/P only
        say("the decoder could not start");
        return;
    }
    mClock.start();
    for (;;) {
        QByteArray unit;
        {
            QMutexLocker lock(&mMutex);
            if (!mQueue.isEmpty()) unit = mQueue.takeFirst();
            else if (mFinish) break;
        }
        if (unit.isEmpty()) {
            msleep(5);
            continue;
        }
        mCount++;
        mBytes += unit.size();
        if (LockedPicture::vp8(std::string(unit.constData(), qMin(unit.size(), 4)))) {
            decodeVp8(unit);
            continue;
        }
        // One access unit can take more than one pass
        const u8 *pos = (const u8 *)unit.constData();
        u32 left = (u32)unit.size();
        int guard = 0;
        while (left > 0 && guard++ < 100) {
            H264SwDecInput in;
            H264SwDecOutput out;
            memset(&in, 0, sizeof in);
            memset(&out, 0, sizeof out);
            in.pStream = (u8 *)pos;
            in.dataLen = left;
            in.picId = (u32)mCount;
            in.intraConcealmentMethod = 0;
            const H264SwDecRet ret = H264SwDecDecode(inst, &in, &out);
            // Each time there are new headers, not only at first: a browser changes the
            // size during a call. With the old, larger size the pictures were read past
            // their end, which crashed builds 185 to 191 after some 40 pictures. Pictures
            // from before the change come out before this is reported.
            if ((!mHaveInfo || ret == H264SWDEC_HDRS_RDY_BUFF_NOT_EMPTY) &&
                H264SwDecGetInfo(inst, &mInfo) == H264SWDEC_OK) {
                mHaveInfo = true;
            }
            if (ret != H264SWDEC_OK && ret != H264SWDEC_STRM_PROCESSED &&
                ret != H264SWDEC_PIC_RDY && ret != H264SWDEC_PIC_RDY_BUFF_NOT_EMPTY &&
                ret != H264SWDEC_HDRS_RDY_BUFF_NOT_EMPTY) {
                mRefused++;
                mTrouble.fetchAndStoreRelaxed(1);
                break;
            }
            collect(inst, false);
            const u32 used = (u32)((const u8 *)out.pStrmCurrPos - pos);
            // New headers can be reported without anything being read; the picture follows
            if (used > left || (used == 0 && ret != H264SWDEC_HDRS_RDY_BUFF_NOT_EMPTY &&
                                ret != H264SWDEC_PIC_RDY_BUFF_NOT_EMPTY)) break;
            pos += used;
            left -= used;
        }
    }
    collect(inst, true); // the pictures still in the buffer
    const int elapsed = mClock.elapsed();
    say(QString("done: %1 pictures from %2 units, %3 bytes, in %4 ms = %5 fps, %6 concealed macroblocks, %7 shown, %8 units refused%9")
        .arg(mFrames).arg(mCount).arg(mBytes).arg(elapsed)
        .arg(elapsed > 0 ? mFrames * 1000.0 / elapsed : 0.0, 0, 'f', 1).arg(mErrMBs).arg(mRendered).arg(mRefused)
        .arg(mDropped || mSkipped ? QString(", %1 units dropped, %2 frames skipped").arg(mDropped).arg(mSkipped)
                                  : QString()) + (mVp8Frames ? QString(", %1 in VP8").arg(mVp8Frames) : QString()));
    H264SwDecRelease(inst);
    if (mVp8Ready) vpx_codec_destroy(&mVp8);
    mVp8Ready = false;
}
