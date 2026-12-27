#ifndef VIDEOPREVIEW_HPP
#define VIDEOPREVIEW_HPP

#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>

#include <mm/renderer.h>
#include <screen/screen.h>

namespace bb { namespace cascades { class ForeignWindowControl; } }

// Makes a small picture of a video, for sending along with it. BB10 has no function
// for that, so this lets the phone's player play it for a moment, without sound, in
// a window on the page, and takes a picture of that window.
class VideoPreview : public QObject
{
    Q_OBJECT
public:
    VideoPreview(QObject *parent = 0);
    virtual ~VideoPreview();

    // window is a ForeignWindowControl that is on screen. finished() always follows.
    Q_INVOKABLE void make(const QString &videoPath, QObject *window, const QString &id);

signals:
    // picture is a JPEG file, or empty if it didn't work. id is that from make().
    void finished(const QString &id, const QString &picture);
    void message(const QString &text);

private slots:
    void look();

private:
    bool startPlayer(const QString &url, const QString &group, const QString &windowId);
    void stopPlayer();
    // Empty if there is nothing to see yet
    QByteArray takePicture(screen_window_t window, QString &problem);
    void finish(const QString &picture);

    QPointer<bb::cascades::ForeignWindowControl> mWindow;
    mmr_connection_t *mConnection;
    mmr_context_t *mContext;
    QTimer mTimer;
    int mTries;
    int mCount;
    int mWidth, mHeight, mRotation;
    QString mId;
    QString mProblem;
};

#endif
