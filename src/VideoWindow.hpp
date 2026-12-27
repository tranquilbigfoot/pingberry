#ifndef VIDEOWINDOW_HPP
#define VIDEOWINDOW_HPP

#include <QObject>
#include <QString>
#include <QByteArray>

#include <screen/screen.h>

// Phase 1c, the display half: a direct Screen window for the other side's video,
// embedded on the call page with a ForeignWindowControl. Decoded I420 pictures are
// written into the window's own buffers as NV12 and posted; the compositor turns
// them into colours and scales them, which saves about 20 ms per picture compared
// with an ImageView (measured in build 183).
//
// The pictures may change their size at any time: a browser sends smaller ones when
// it thinks the network is slow.
//
// Everything happens on the GUI thread. Logs go out as "Video window:" lines.
class VideoWindow : public QObject
{
    Q_OBJECT

public:
    explicit VideoWindow(QObject *parent = 0);
    ~VideoWindow();

    // Creates the window in the group of the ForeignWindowControl. Idempotent.
    bool create(const QString &group, const QString &id);
    // The shape it has on the page. Pictures of another shape fill it, and lose something at
    // the sides, or at the top and bottom.
    void setShape(int w, int h);
    // One decoded picture, contiguous I420. Posts it to the screen.
    void writeFrame(const QByteArray &i420, int w, int h);
    // A black picture, so no stale frame stays behind between calls.
    void clear();

signals:
    void message(const QString &text);

private:
    void say(const QString &text);
    void warn(const QString &text);
    bool makeBuffers(int w, int h);
    bool nextBuffer(screen_buffer_t &buffer, unsigned char *&luma, unsigned char *&chroma, int &stride);
    bool post(screen_buffer_t buffer, int w, int h);

    screen_context_t mContext;
    screen_window_t mWindow;
    int mPosted;
    int mBufferWidth, mBufferHeight; // 0 without buffers
    int mWidth, mHeight;             // of the last picture, or 0; the buffers can be larger
    int mShapeWidth, mShapeHeight;
    bool mReady, mWarned;
};

#endif // VIDEOWINDOW_HPP
