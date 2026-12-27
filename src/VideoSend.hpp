#ifndef VIDEOSEND_HPP
#define VIDEOSEND_HPP

#include <QByteArray>
#include <QList>
#include <QMutex>
#include <QThread>
#include <QTime>

#include <camera/camera_api.h>

// The phone's front camera in a call: its hardware encoder makes H.264 of 640x480, and
// take() hands out the pictures for CallLink::sendVideo(). The settings are those that
// worked on a Q20. The sound isn't touched: that is the Microphone in Call.cpp.
//
// Works on a thread of its own, as opening the camera can take seconds. Nothing is stored.
class VideoSend : public QThread
{
    Q_OBJECT

public:
    struct Picture {
        QByteArray unit;    // with Annex-B start codes; a key frame has its SPS and PPS
        double ms;          // when it was taken
    };

    explicit VideoSend(QObject *parent = 0);
    ~VideoSend();

    // Where the camera shows our own picture: the names of a ForeignWindowControl. Before begin().
    void setPreview(const QString &group, const QString &id);
    // Turn the camera on. Only when the thread isn't running.
    void begin();
    // Turn it off. finished() comes once the camera is closed.
    void finish();
    // Whether the last run ended by itself, because of a problem
    bool failed() const { return mFailed; }

    // From any thread
    QList<Picture> take();
    void wantKeyFrame();
    // How many bits the pictures may take each second. Follows after a moment.
    void setRate(int bits) { mWished = bits; }

    // Called on the threads of the camera library
    void encoded(camera_buffer_t *buffer);
    void status(camera_devstatus_t status, uint16_t extra);

signals:
    void message(const QString &text);
    void begun();   // the first picture is there

protected:
    void run();

private:
    void say(const QString &text);
    bool check(const QString &what, camera_error_t error);
    bool open();
    bool encode();
    bool followRate();

    camera_handle_t mHandle;
    QByteArray mGroup, mWindowId;
    volatile bool mStop;
    bool mFailed;

    // The rate. Only touched from run(), but for mWished.
    volatile int mWished;
    int mRate, mChanges;
    bool mRestarts;         // the encoder only takes a new rate when it starts
    bool mCheck;            // look whether it really took the last one
    QTime mChanged;
    double mBytesThen;

    QMutex mMutex;          // for everything below
    QList<Picture> mPictures;
    bool mWish;             // a key frame is wanted
    bool mGone;             // the camera was taken away: its buffers must not be read any more
    int mCount, mKeys, mDropped;
    double mBytes;
};

#endif // VIDEOSEND_HPP
