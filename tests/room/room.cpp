// Pingberry's side of tools/test-room.sh: room <token> <seconds>. Sends a tone of 880 Hz with
// a key that changes in the middle, and a clip as from the camera, which is off for two seconds.
// Prints which tones it hears and which colors it sees from whom.
#include "CallRoom.hpp"
#include <QtCore>
#include <QSslSocket>
#include <opus/opus.h>
#include <string.h>
#include "LockedPicture.hpp"
#include "VideoFrame.hpp"
#include <vpx/vp8dx.h>
extern "C" {
#include "H264SwDecApi.h"
}
#include <math.h>
#include <stdio.h>

static const int RATE = 48000, PIECE = 960;

class Me : public QObject
{
    Q_OBJECT
public:
    Me(const QString &token, int seconds) : mVideo(0), mFrame(0), mShot(0), mKnown(false), mOn(false), mVp8On(false), mSent(0), mSeconds(seconds), mCode(0)
    {
        mEncoder = opus_encoder_create(RATE, 1, OPUS_APPLICATION_VOIP, 0);
        connect(&mRoom, SIGNAL(joined(QString)), this, SLOT(onJoined(QString)));
        connect(&mRoom, SIGNAL(left(QString)), this, SLOT(onLeft(QString)));
        connect(&mRoom, SIGNAL(sound(QString,int,QByteArray)), this, SLOT(onSound(QString,int,QByteArray)));
        connect(&mRoom, SIGNAL(note(QString)), this, SLOT(onNote(QString)));
        connect(&mRoom, SIGNAL(peopleChanged(QStringList)), this, SLOT(onPeople(QStringList)));
        connect(&mRoom, SIGNAL(videoFrom(QString)), this, SLOT(onVideoFrom(QString)));
        connect(&mRoom, SIGNAL(picture(QByteArray)), this, SLOT(onPicture(QByteArray)));
        H264SwDecInit(&mVideo, 1);
        QFile file("/src/tests/room/clip.h264");
        file.open(QIODevice::ReadOnly);
        const QByteArray clip = file.readAll(), start("\0\0\0\1", 4);
        QByteArray unit; // each ends with its picture
        for (int at = clip.indexOf(start); at >= 0; ) {
            const int next = clip.indexOf(start, at + 4), type = clip.at(at + 4) & 31;
            unit += clip.mid(at, next < 0 ? -1 : next - at);
            if (type == 1 || type == 5) { mClip << unit; unit.clear(); }
            at = next;
        }
        connect(&mTimer, SIGNAL(timeout()), this, SLOT(onTime()));
        mRoom.setOurKey(0, QByteArray(16, 'k'));
        for (int i = 0; i < 9; i++) mRoom.setKey(QString("peer%1").arg(i), 0, QByteArray(16, 'k'));
        // Encrypted as on the phone, see tls.mjs
        QSslSocket::addDefaultCaCertificates("/tls/cert.pem");
        mRoom.join("wss://tls:7443", token, qgetenv("OPEN").isEmpty());
    }
    int code() const { return mCode; }
private slots:
    void onJoined(const QString &identity) { print("joined as " + identity + " after " + QString::number(mClock.elapsed()) + " ms"); mClock.start(); mTimer.start(5); }
    void onNote(const QString &text) { print("note: " + text); }
    void onPeople(const QStringList &people) { print("others: " + people.join(" ")); }
    void onVideoFrom(const QString &who) { print(QString("%1: video from %2").arg(mClock.elapsed() / 1000.0, 0, 'f', 1).arg(who.isEmpty() ? "nobody" : who)); mSeen = who; }
    void onPicture(const QByteArray &unit)
    {
        if (LockedPicture::vp8(std::string(unit.constData(), 4))) {
            if (!mVp8On) vpx_codec_dec_init(&mVp8, vpx_codec_vp8_dx(), 0, 0);
            mVp8On = true;
            if (vpx_codec_decode(&mVp8, (const uchar *)unit.constData(), unit.size(), 0, 0) != VPX_CODEC_OK) { print("a VP8 picture that can't be decoded"); mRoom.askKeyFrame(); }
            vpx_codec_iter_t at = 0;
            QByteArray frame; int w, h;
            while (const vpx_image_t *image = vpx_codec_get_frame(&mVp8, &at))
                if (videoFrameVp8(image, frame, w, h)) saw((const uchar *)frame.constData(), w, h, "VP8");
            return;
        }
        H264SwDecInput in; H264SwDecOutput out;
        const char *at = unit.constData(), *end = at + unit.size();
        for (int guard = 0; at < end && guard < 100; guard++) {
            memset(&in, 0, sizeof in);
            in.pStream = (u8 *)at; in.dataLen = end - at; in.picId = ++mFrame;
            H264SwDecRet ret = H264SwDecDecode(mVideo, &in, &out);
            if (!mKnown || ret == H264SWDEC_HDRS_RDY_BUFF_NOT_EMPTY) mKnown = H264SwDecGetInfo(mVideo, &mInfo) == H264SWDEC_OK;
            if (ret < 0) { print("a picture that can't be decoded: " + QString::number(ret)); mRoom.askKeyFrame(); break; }
            H264SwDecPicture pic;
            while (H264SwDecNextPicture(mVideo, &pic, 0) == H264SWDEC_PIC_RDY) {
                saw((const uchar *)pic.pOutputPicture, mInfo.picWidth, mInfo.picHeight, "H.264");
            }
            if (ret != H264SWDEC_HDRS_RDY_BUFF_NOT_EMPTY && (const char *)out.pStrmCurrPos <= at) break;
            at = (const char *)out.pStrmCurrPos;
        }
    }
    void saw(const uchar *yuv, int w, int h, const QString &how)
    {
        const int y = yuv[w * (h / 2) + w / 2], u = yuv[w * h + w / 2 * (h / 4) + w / 4], v = yuv[w * h * 5 / 4 + w / 2 * (h / 4) + w / 4];
        const QString what = QString("me saw %1 y %2 u %3 v %4").arg(mSeen).arg((y + 4) / 8 * 8).arg((u + 4) / 8 * 8).arg((v + 4) / 8 * 8);
        mColors[what]++; mSizes[what] = QString("%1x%2").arg(w).arg(h) + " in " + how;
    }
    void onLeft(const QString &reason)
    {
        foreach (const QString &what, mColors.keys()) print(what + QString(" for %1 pictures of %2").arg(mColors[what]).arg(mSizes[what]));
        print(mRoom.aboutSound());
        print(mRoom.aboutVideo());
        print("left: " + reason);
        foreach (const QString &who, mUps.keys())
            print(QString("me heard %1 %2 Hz for %3 s").arg(who).arg(qRound(mUps[who] * (double)RATE / mSize[who])).arg(mSize[who] / (double)RATE, 0, 'f', 1));
        mCode = reason.isEmpty() ? 0 : 1;
        qApp->quit();
    }
    void onSound(const QString &who, int number, const QByteArray &opus)
    {
        if (!mDecoders.contains(who)) mDecoders[who] = opus_decoder_create(RATE, 1, 0);
        opus_int16 out[5760];
        int size = opus_decode(mDecoders[who], (const unsigned char *)opus.constData(), opus.size(), out, 5760, 0);
        int loud = 0, ups = 0;
        for (int i = 1; i < size; i++) { if (out[i - 1] < 0 && out[i] >= 0) ups++; loud = qMax(loud, abs(out[i])); }
        if (loud > 2000) { mUps[who] += ups; mSize[who] += size; }
    }
    void onTime()
    {
        for (; mSent * 20 < mClock.elapsed(); mSent++) {
            if (mSent == mSeconds * 25) { mRoom.setOurKey(1, QByteArray(16, 'l')); print("changed our key"); }
            opus_int16 in[PIECE];
            for (int i = 0; i < PIECE; i++) in[i] = (opus_int16)(sin(2 * M_PI * 880 * (mSent * PIECE + i) / RATE) * 12000);
            unsigned char out[1000];
            int size = opus_encode(mEncoder, in, PIECE, out, sizeof out);
            mRoom.send(QByteArray((const char *)out, size));
        }
        // The clip, with 15 pictures a second
        const int now = mClock.elapsed();
        const bool on = now > 2000 && (now < 8000 || now > 10000);
        if (on != mOn) { mRoom.setCamera(mOn = on); print(on ? "camera on" : "camera off"); }
        for (; mShot * 1000 / 15 < now; mShot++) mRoom.sendPicture(mClip.at(mShot % mClip.size()), mShot * 1000.0 / 15);
        if (now > mSeconds * 1000) mRoom.leave();
    }
private:
    void print(const QString &text) { printf("%s\n", text.toUtf8().constData()); fflush(stdout); }
    CallRoom mRoom;
    vpx_codec_ctx_t mVp8;
    bool mVp8On;
    H264SwDecInst mVideo;
    int mFrame, mShot;
    bool mKnown, mOn;
    H264SwDecInfo mInfo;
    QString mSeen;
    QMap<QString, int> mColors;
    QMap<QString, QString> mSizes;
    QList<QByteArray> mClip;
    QTimer mTimer;
    struct Clock : QElapsedTimer { Clock() { start(); } } mClock;
    OpusEncoder *mEncoder;
    QMap<QString, OpusDecoder *> mDecoders;
    QMap<QString, qint64> mUps, mSize;
    int mSent, mSeconds, mCode;
};

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    Me me(argv[1], atoi(argv[2]));
    return app.exec() + me.code();
}

#include "room.moc"
