#include "VideoWindow.hpp"
#include "VideoFrame.hpp"

#include <string.h>

// What a call usually starts with. Larger pictures get larger buffers.
static const int VIDEO_W = 640;
static const int VIDEO_H = 480;
static const int BUFFER_COUNT = 3;

VideoWindow::VideoWindow(QObject *parent)
    : QObject(parent), mContext(0), mWindow(0), mPosted(0), mBufferWidth(0), mBufferHeight(0),
      mWidth(0), mHeight(0), mShapeWidth(4), mShapeHeight(3), mReady(false), mWarned(false)
{
}

VideoWindow::~VideoWindow()
{
    if (mWindow) screen_destroy_window(mWindow);
    if (mContext) screen_destroy_context(mContext);
}

void VideoWindow::say(const QString &text)
{
    emit message("Video window: " + text);
}

// Only the first one, or a problem would fill the log with every picture
void VideoWindow::warn(const QString &text)
{
    if (mWarned) return;
    mWarned = true;
    say(text);
}

bool VideoWindow::create(const QString &group, const QString &id)
{
    if (mReady) return true;
    if (mWindow) return false; // a failed attempt is not retried silently

    if (screen_create_context(&mContext, SCREEN_APPLICATION_CONTEXT) != 0) {
        say("could not create a screen context");
        return false;
    }
    if (screen_create_window_type(&mWindow, mContext, SCREEN_CHILD_WINDOW) != 0) {
        say("could not create the window");
        return false;
    }
    const QByteArray groupArr = group.toAscii();
    const QByteArray idArr = id.toAscii();
    if (screen_join_window_group(mWindow, groupArr.constData()) != 0)
        say("could not join the window group " + group);
    screen_set_window_property_cv(mWindow, SCREEN_PROPERTY_ID_STRING, idArr.length(), idArr.constData());

    int format = SCREEN_FORMAT_NV12;
    int usage = SCREEN_USAGE_WRITE;
    int zorder = -5; // under the Cascades main window, which has z-order 0
    int visible = 1;
    int pos[2] = { 0, 0 };
    if (screen_set_window_property_iv(mWindow, SCREEN_PROPERTY_FORMAT, &format) != 0 ||
        screen_set_window_property_iv(mWindow, SCREEN_PROPERTY_USAGE, &usage) != 0 ||
        screen_set_window_property_iv(mWindow, SCREEN_PROPERTY_SOURCE_POSITION, pos) != 0 ||
        screen_set_window_property_iv(mWindow, SCREEN_PROPERTY_ZORDER, &zorder) != 0 ||
        screen_set_window_property_iv(mWindow, SCREEN_PROPERTY_VISIBLE, &visible) != 0) {
        say("could not set the window properties");
        return false;
    }
    if (!makeBuffers(VIDEO_W, VIDEO_H)) return false;
    mReady = true;
    clear();
    return true;
}

void VideoWindow::setShape(int w, int h)
{
    if (w <= 0 || h <= 0 || (w == mShapeWidth && h == mShapeHeight)) return;
    mShapeWidth  = w;
    mShapeHeight = h;
    mWidth = mHeight = 0; // so that the next picture is fitted again
}

// Also in place of the ones there are
bool VideoWindow::makeBuffers(int w, int h)
{
    if (mBufferWidth) {
        screen_destroy_window_buffers(mWindow);
        mBufferWidth = mBufferHeight = 0;
    }
    int size[2] = { w, h };
    if (screen_set_window_property_iv(mWindow, SCREEN_PROPERTY_BUFFER_SIZE, size) != 0 ||
        screen_set_window_property_iv(mWindow, SCREEN_PROPERTY_SOURCE_SIZE, size) != 0 ||
        screen_create_window_buffers(mWindow, BUFFER_COUNT) != 0) {
        warn(QString("could not create buffers of %1x%2").arg(w).arg(h));
        return false;
    }
    mBufferWidth  = w;
    mBufferHeight = h;
    mWidth = mHeight = 0;
    return true;
}

// The buffer to draw into now. It has to be asked for each time: after a post the
// others change places, and the one on the screen must not be written to.
bool VideoWindow::nextBuffer(screen_buffer_t &buffer, unsigned char *&luma, unsigned char *&chroma, int &stride)
{
    screen_buffer_t buffers[BUFFER_COUNT];
    memset(buffers, 0, sizeof buffers);
    void *pixels = 0;
    int offsets[3] = { 0, 0, 0 };
    if (screen_get_window_property_pv(mWindow, SCREEN_PROPERTY_RENDER_BUFFERS, (void **)buffers) != 0 || !buffers[0] ||
        screen_get_buffer_property_pv(buffers[0], SCREEN_PROPERTY_POINTER, &pixels) != 0 || !pixels ||
        screen_get_buffer_property_iv(buffers[0], SCREEN_PROPERTY_STRIDE, &stride) != 0 ||
        screen_get_buffer_property_iv(buffers[0], SCREEN_PROPERTY_PLANAR_OFFSETS, offsets) != 0 ||
        stride < mBufferWidth || offsets[1] < stride * mBufferHeight) {
        warn(QString("no usable buffer: stride %1, colours at %2").arg(stride).arg(offsets[1]));
        return false;
    }
    buffer = buffers[0];
    luma   = (unsigned char *)pixels + offsets[0];
    chroma = (unsigned char *)pixels + offsets[1];
    return true;
}

bool VideoWindow::post(screen_buffer_t buffer, int w, int h)
{
    const int rect[4] = { 0, 0, w, h };
    if (screen_post_window(mWindow, buffer, 1, rect, 0) != 0) {
        warn("posting a frame failed");
        return false;
    }
    mPosted++;
    return true;
}

void VideoWindow::writeFrame(const QByteArray &i420, int w, int h)
{
    if (!mReady) {
        warn("writeFrame before the window was ready");
        return;
    }
    if (w <= 0 || h <= 0 || i420.size() < w * h + 2 * ((w + 1) / 2) * ((h + 1) / 2)) return;
    if (w != mWidth || h != mHeight) {
        // Even sizes, as the colours are for two pixels each way
        if ((w > mBufferWidth || h > mBufferHeight) &&
            !makeBuffers((qMax(w, mBufferWidth) + 1) & ~1, (qMax(h, mBufferHeight) + 1) & ~1)) return;
        // The window shows the middle of the picture, as much as has its own shape. Smaller
        // pictures only use a part of the buffer, which fills the window all the same.
        int size[2] = { w, h };
        if (w * mShapeHeight > h * mShapeWidth) size[0] = qMax(2, h * mShapeWidth / mShapeHeight & ~1);
        else size[1] = qMax(2, w * mShapeHeight / mShapeWidth & ~1);
        int position[2] = { (w - size[0]) / 2 & ~1, (h - size[1]) / 2 & ~1 };
        if (screen_set_window_property_iv(mWindow, SCREEN_PROPERTY_SOURCE_SIZE, size) != 0 ||
            screen_set_window_property_iv(mWindow, SCREEN_PROPERTY_SOURCE_POSITION, position) != 0) {
            warn("the picture size could not be changed");
            return;
        }
        mWidth  = w;
        mHeight = h;
    }
    screen_buffer_t buffer = 0;
    unsigned char *luma = 0, *chroma = 0;
    int stride = 0;
    if (!nextBuffer(buffer, luma, chroma, stride)) return;
    videoI420ToNv12((const unsigned char *)i420.constData(), luma, chroma, w, h, stride);
    post(buffer, w, h);
}

void VideoWindow::clear()
{
    if (!mReady || !mBufferWidth) return;
    mWarned = false; // each call may report its own problem
    screen_buffer_t buffer = 0;
    unsigned char *luma = 0, *chroma = 0;
    int stride = 0;
    if (!nextBuffer(buffer, luma, chroma, stride)) return;
    // NV12 black: luma 0, both chroma bytes 128
    memset(luma, 0, stride * mBufferHeight);
    memset(chroma, 128, stride * (mBufferHeight / 2));
    post(buffer, mBufferWidth, mBufferHeight);
}
