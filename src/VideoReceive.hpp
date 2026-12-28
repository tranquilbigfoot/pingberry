#ifndef VIDEORECEIVE_HPP
#define VIDEORECEIVE_HPP

#include <QByteArray>
#include <QList>
#include <QMutex>
#include <QThread>
#include <QTime>
#include <QAtomicInt>

#include "H264SwDecApi.h"
#include <vpx/vpx_decoder.h>

class VideoWindow;

// Phase 1c for video calls: decodes the H.264 access units, or VP8, that CallLink brings out
// of a call, on a thread of its own so that the sound never waits for it, and hands
// the pictures to a VideoWindow, which shows them on a direct Screen window.
// Everything also goes to the debug log with a "Video:" prefix.
//
// The object lives on the GUI thread (its parent is the Call); only run() works on
// the decoding thread. frameReady is delivered to onFrame as a queued call, so the
// Screen calls all happen on the GUI thread.
class VideoReceive : public QThread
{
    Q_OBJECT

public:
    explicit VideoReceive(QObject *parent = 0);
    ~VideoReceive();

    // One access unit, with Annex-B start codes, or a picture in VP8. Safe from any thread.
    void give(const QByteArray &unit);
    // Whether the decoder lost its way since the last time, so that it needs a whole picture
    bool takeTrouble() { return mTrouble.fetchAndStoreRelaxed(0) != 0; }
    // No more will come; the thread ends once the queue is empty
    void finish();
    // The window frames are written to. Called on the GUI thread.
    void setWindow(VideoWindow *window);

signals:
    void message(const QString &text);
    void frameReady(const QByteArray &i420, int w, int h);
    void begun(); // the first picture of this run was decoded

private slots:
    void onFrame(const QByteArray &i420, int w, int h);

protected:
    void run();

private:
    void say(const QString &text);
    void collect(H264SwDecInst inst, bool endOfStream);
    void decodeVp8(const QByteArray &unit);

    QMutex mMutex;
    QList<QByteArray> mQueue;
    bool mFinish;
    int mDropped;
    bool mWaiting;              // for a whole picture; what comes before can't be shown

    // GUI thread only
    VideoWindow *mWindow;
    int mRendered;

    // Frames sent but not yet shown, so that a busy screen drops instead of piling up
    QAtomicInt mPending;
    QAtomicInt mTrouble;
    int mSkipped;

    // Only touched from run()
    int mCount, mFrames, mErrMBs, mBytes, mRefused;
    bool mHaveInfo;
    H264SwDecInfo mInfo;
    vpx_codec_ctx_t mVp8;
    bool mVp8Ready;
    int mVp8Frames;
    QTime mClock;
};

#endif // VIDEORECEIVE_HPP
