#include "VideoPreview.hpp"
#include "VideoInfo.hpp"

#include <errno.h>
#include <string.h>
#include <sys/stat.h>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QUrl>
#include <bb/ImageData>
#include <bb/cascades/Application>
#include <bb/cascades/ForeignWindowControl>
#include <bb/cascades/Window>
#include <bb/utility/ImageConverter>

using namespace bb::cascades;

static const int LONG_SIDE = 480;
static const int INTERVAL  = 300;
static const int MAX_TRIES = 20;

VideoPreview::VideoPreview(QObject *parent)
    : QObject(parent)
    , mConnection(0)
    , mContext(0)
    , mTries(0)
    , mCount(0)
    , mWidth(0)
    , mHeight(0)
    , mRotation(0)
{
    mTimer.setInterval(INTERVAL);
    connect(&mTimer, SIGNAL(timeout()), this, SLOT(look()));
}

VideoPreview::~VideoPreview()
{
    stopPlayer();
}

void VideoPreview::make(const QString &videoPath, QObject *window, const QString &id)
{
    if (mTimer.isActive()) finish(QString()); // for the one before
    mId      = id;
    mWindow  = qobject_cast<ForeignWindowControl*>(window);
    mTries   = 0;
    mProblem = "the player showed nothing";

    QString path   = videoPath.startsWith("file://") ? videoPath.mid(7) : videoPath;
    VideoInfo info = VideoInfo::read(path);
    mRotation = info.rotation;
    // Before turning it
    bool turned = mRotation == 90 || mRotation == 270;
    int w = turned ? info.height : info.width, h = turned ? info.width : info.height;
    if (w <= 0 || h <= 0) { w = 16; h = 9; }
    mWidth  = qMax(16, (w >= h ? LONG_SIDE : LONG_SIDE * w / h) & ~1);
    mHeight = qMax(16, (w >= h ? LONG_SIDE * h / w : LONG_SIDE) & ~1);

    if (!mWindow || !Application::instance()->mainWindow()) {
        mProblem = "no window";
        finish(QString());
        return;
    }
    // A new name each time, or it might find the last one
    QString group = Application::instance()->mainWindow()->groupId();
    QString name  = "pingberry_preview" + QString::number(++mCount);
    mWindow->setWindowGroup(group);
    mWindow->setWindowId(name);
    if (!startPlayer(QUrl::fromLocalFile(path).toEncoded(), group, name)) {
        finish(QString());
        return;
    }
    mTimer.start();
}

bool VideoPreview::startPlayer(const QString &url, const QString &group, const QString &windowId)
{
    QByteArray name = "pingberry" + QByteArray::number(QCoreApplication::applicationPid()) + "_" +
                      QByteArray::number(mCount);
    mConnection = mmr_connect(0);
    if (!mConnection) {
        mProblem = QString("no player, ") + strerror(errno);
        return false;
    }
    mContext = mmr_context_create(mConnection, name.constData(), 0, S_IRUSR | S_IWUSR);
    if (!mContext) {
        mProblem = QString("no player context, ") + strerror(errno);
        return false;
    }
    // Only the picture: without an output for sound, there is none
    QByteArray output = ("screen:?winid=" + windowId + "&wingrp=" + group).toUtf8();
    if (mmr_output_attach(mContext, output.constData(), "video") < 0 ||
        mmr_input_attach(mContext, url.toUtf8().constData(), "track") != 0 ||
        mmr_play(mContext) != 0) {
        const mmr_error_info_t *error = mmr_error_info(mContext);
        mProblem = "the player refused it, error " + QString::number(error ? error->error_code : -1);
        return false;
    }
    return true;
}

void VideoPreview::stopPlayer()
{
    if (mContext) {
        mmr_stop(mContext);
        mmr_input_detach(mContext);
        mmr_context_destroy(mContext);
        mContext = 0;
    }
    if (mConnection) {
        mmr_disconnect(mConnection);
        mConnection = 0;
    }
}

void VideoPreview::look()
{
    if (++mTries > MAX_TRIES || !mWindow) {
        finish(QString());
        return;
    }
    screen_window_t window = mWindow->windowHandle();
    // The first moments are often black
    if (!window || mTries < 3) return;
    QByteArray jpeg = takePicture(window, mProblem);
    if (jpeg.isEmpty()) return;

    QString path = QDir::tempPath() + "/preview_" + QString::number(mCount) + ".jpg";
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(jpeg) != jpeg.size()) {
        mProblem = "could not save it";
        path.clear();
    }
    file.close();
    finish(path);
}

QByteArray VideoPreview::takePicture(screen_window_t window, QString &problem)
{
    screen_context_t context = 0;
    screen_pixmap_t pixmap = 0;
    screen_buffer_t buffer = 0;
    QByteArray result;

    if (screen_create_context(&context, SCREEN_APPLICATION_CONTEXT) != 0) {
        problem = QString("no screen, ") + strerror(errno);
        return result;
    }
    int usage = SCREEN_USAGE_READ | SCREEN_USAGE_WRITE | SCREEN_USAGE_NATIVE;
    int format = SCREEN_FORMAT_RGBX8888;
    int size[2] = { mWidth, mHeight };
    void *pointer = 0;
    int stride = 0;
    if (screen_create_pixmap(&pixmap, context) != 0 ||
        screen_set_pixmap_property_iv(pixmap, SCREEN_PROPERTY_USAGE, &usage) != 0 ||
        screen_set_pixmap_property_iv(pixmap, SCREEN_PROPERTY_FORMAT, &format) != 0 ||
        screen_set_pixmap_property_iv(pixmap, SCREEN_PROPERTY_BUFFER_SIZE, size) != 0 ||
        screen_create_pixmap_buffer(pixmap) != 0 ||
        screen_get_pixmap_property_pv(pixmap, SCREEN_PROPERTY_RENDER_BUFFERS, (void**)&buffer) != 0 ||
        screen_get_buffer_property_pv(buffer, SCREEN_PROPERTY_POINTER, &pointer) != 0 ||
        screen_get_buffer_property_iv(buffer, SCREEN_PROPERTY_STRIDE, &stride) != 0 || !pointer) {
        problem = QString("no buffer, ") + strerror(errno);
    } else if (screen_read_window(window, buffer, 0, 0, 0) != 0) {
        problem = QString("not allowed to look at the player, ") + strerror(errno);
    } else {
        // Screen has the colors as blue, green, red. Turn the picture on the way.
        bool turned = mRotation == 90 || mRotation == 270;
        int w = turned ? mHeight : mWidth, h = turned ? mWidth : mHeight;
        bb::ImageData image(bb::PixelFormat::RGBX, w, h);
        const unsigned char *in = (const unsigned char*)pointer;
        unsigned char *out = image.pixels();
        int brightest = 0, darkest = 255;
        for (int y = 0; image.isValid() && y < h; y++) {
            for (int x = 0; x < w; x++) {
                int sx = x, sy = y;
                if (mRotation == 90)       { sx = y;              sy = mHeight - 1 - x; }
                else if (mRotation == 180) { sx = mWidth - 1 - x; sy = mHeight - 1 - y; }
                else if (mRotation == 270) { sx = mWidth - 1 - y; sy = x; }
                const unsigned char *from = in + sy * stride + sx * 4;
                unsigned char *to = out + y * image.bytesPerLine() + x * 4;
                to[0] = from[2];
                to[1] = from[1];
                to[2] = from[0];
                to[3] = 255;
                brightest = qMax(brightest, (int)from[1]);
                darkest   = qMin(darkest, (int)from[1]);
            }
        }
        if (!image.isValid() || brightest - darkest < 12)
            problem = "the picture was empty"; // or still fading in, so look again
        else
            result = bb::utility::ImageConverter::encode("image/jpeg", image, 80);
    }
    if (pixmap) screen_destroy_pixmap(pixmap);
    screen_destroy_context(context);
    return result;
}

void VideoPreview::finish(const QString &picture)
{
    mTimer.stop();
    stopPlayer();
    emit message(picture.isEmpty() ? "Video preview: " + mProblem
                                   : "Video preview: made after " + QString::number(mTries) + " tries, turned by " +
                                     QString::number(mRotation));
    QString id = mId;
    mId.clear();
    emit finished(id, picture);
}
