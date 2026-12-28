#include "VideoReceive.hpp"
#include "LockedPicture.hpp"
#include "VideoFrame.hpp"
#include "VideoWindow.hpp"

#include <string.h>

VideoReceive::VideoReceive(QObject *parent)
    : QThread(parent), mFinish(false), mDropped(0), mWaiting(true), mWindow(0), mRendered(0),
      mPending(0), mSkipped(0),
      mCount(0), mFrames(0), mErrMBs(0), mBytes(0), mRefused(0), mHaveInfo(false)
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
                                  : QString()));
    H264SwDecRelease(inst);
}
