// Pingberry's side of tools/test-element.sh: element <user> <room>. pingberry calls, and is
// called. crash goes into a call and disappears.
#include "CallRoom.hpp"
#include "LogFile.hpp"
#include "MatrixApi.hpp"
#include "RoomCall.hpp"
#include <QtCore>
#include <QApplication>
#include <QSettings>
#include <opus/opus.h>
#include <math.h>
#include <stdio.h>
#include <unistd.h>

static const int RATE = 16000, PIECE = 320; // as the phone does it

class Me : public QObject
{
    Q_OBJECT
public:
    Me(const QString &user, const QString &room) : mUser(user), mRoomId(room), mCall(0), mSound(0), mTimes(0), mSent(0)
    {
        mApi = new MatrixApi(this);
        connect(mApi, SIGNAL(roomCallEvent(QString,QString,QString,QVariantMap,double,QString)), this, SLOT(onEvent(QString,QString,QString,QVariantMap,double,QString)));
        connect(&mSpeak, SIGNAL(timeout()), this, SLOT(onSpeak()));
        connect(&mLook, SIGNAL(timeout()), this, SLOT(onLook()));
        mEncoder = opus_encoder_create(RATE, 1, OPUS_APPLICATION_VOIP, 0);
        mApi->login("http://192.168.80.1:8009", user, "password");
        mLook.start(200);
        mClock.start();
    }
    void print(const QString &text) { printf("%s %.1f: %s\n", mUser.toUtf8().constData(), mClock.elapsed() / 1000.0, text.toUtf8().constData()); fflush(stdout); }
private slots:
    void onLook()
    {
        if (mTimes == 0 && mApi->keysReady() && mApi->loadRooms().size() == 1 && mClock.elapsed() > 5000) begin("ring");
        if (mUser == "crash" && mSound && mCall && mClock.elapsed() > 14000) _exit(0);
    }
    void begin(const QString &kind)
    {
        mTimes++;
        mCall = new RoomCall(mApi, mRoomId, this);
        connect(mCall, SIGNAL(ready(QString,QString,bool)), this, SLOT(onReady(QString,QString,bool)));
        connect(mCall, SIGNAL(key(QString,int,QByteArray)), this, SLOT(onKey(QString,int,QByteArray)));
        connect(mCall, SIGNAL(entered(bool)), this, SLOT(onEntered(bool)));
        connect(mCall, SIGNAL(othersChanged()), this, SLOT(onOthers()));
        connect(mCall, SIGNAL(failed(QString,bool)), this, SLOT(onFailed(QString,bool)));
        connect(mCall, SIGNAL(note(QString)), this, SLOT(onNote(QString)));
        mCall->join(kind, true);
    }
    void onReady(const QString &url, const QString &token, bool encrypted)
    {
        mSound = new CallRoom(this);
        connect(mSound, SIGNAL(joined(QString)), this, SLOT(onJoined(QString)));
        connect(mSound, SIGNAL(left(QString)), this, SLOT(onNote(QString)));
        connect(mSound, SIGNAL(note(QString)), this, SLOT(onNote(QString)));
        connect(mSound, SIGNAL(sound(QString,int,QByteArray)), this, SLOT(onSound(QString,int,QByteArray)));
        mSound->join(url, token, encrypted);
    }
    void onKey(const QString &identity, int index, const QByteArray &key)
    {
        if (identity.isEmpty()) { print("our key " + QString::number(index)); mSound->setOurKey(index, key); }
        else mSound->setKey(identity, index, key);
    }
    void onEntered(bool alone) { print(alone ? "in the call, alone" : "in the call"); }
    void onJoined(const QString &) { print("the sound is connected"); mSent = 0; mSpeaking.start(); mSpeak.start(5); }
    void onOthers()
    {
        const QStringList others = mCall ? mCall->others() : QStringList();
        if (others == mOthers) return;
        print("others: " + others.join(", ") + " (" + mApi->callPeople(mRoomId) + ")");
        const bool gone = others.isEmpty();
        mOthers = others;
        if (gone && mTimes == 1) finish("first call");
    }
    void onFailed(const QString &text, bool noServer) { print("FAILED " + text + (noServer ? " (no server)" : "")); exit(1); }
    void onNote(const QString &text) { if (!text.isEmpty()) print("note: " + text); }
    void onEvent(const QString &room, const QString &sender, const QString &type, const QVariantMap &content, double, const QString &)
    {
        if (sender == mApi->userId() || room != mRoomId) return;
        print("they call: " + type + " " + content["notification_type"].toString());
        if (mTimes == 1 && !mCall) { begin(""); QTimer::singleShot(24000, this, SLOT(onEnough())); }
    }
    void onEnough() { finish("second call"); QTimer::singleShot(2500, qApp, SLOT(quit())); }
    void onSound(const QString &who, int, const QByteArray &opus)
    {
        if (!mDecoders.contains(who)) mDecoders[who] = opus_decoder_create(RATE, 1, 0);
        opus_int16 out[5760];
        int size = opus_decode(mDecoders[who], (const unsigned char *)opus.constData(), opus.size(), out, 5760, 0), loud = 0, ups = 0;
        for (int i = 1; i < size; i++) { if (out[i - 1] < 0 && out[i] >= 0) ups++; loud = qMax(loud, abs(out[i])); }
        if (loud > 2000) { mUps[who] += ups; mSize[who] += size; }
    }
    void onSpeak()
    {
        for (; mSent * 20 < mSpeaking.elapsed(); mSent++) {
            opus_int16 in[PIECE];
            for (int i = 0; i < PIECE; i++) in[i] = (opus_int16)(sin(2 * M_PI * 880 * (mSent * PIECE + i) / RATE) * 12000);
            unsigned char out[1000];
            const int size = opus_encode(mEncoder, in, PIECE, out, sizeof out);
            if (mSound) mSound->send(QByteArray((const char *)out, size));
        }
    }
private:
    void finish(const QString &label)
    {
        if (!mCall) return;
        mSpeak.stop();
        mCall->leave();
        mCall->deleteLater();
        mCall = 0;
        if (mSound) { mSound->leave(); mSound->deleteLater(); mSound = 0; }
        foreach (const QString &who, mUps.keys())
            print(QString("%1 heard %2 %3 Hz for %4 s").arg(label).arg(who.startsWith("@") ? who.section(':', 0, 0) : QString("hashed")).arg(qRound(mUps[who] * (double)RATE / mSize[who])).arg(mSize[who] / (double)RATE, 0, 'f', 1));
        mUps.clear(); mSize.clear(); mOthers.clear();
        print(label + " over");
    }
    MatrixApi *mApi;
    QString mUser, mRoomId;
    RoomCall *mCall;
    CallRoom *mSound;
    QTimer mSpeak, mLook;
    QElapsedTimer mClock, mSpeaking;
    OpusEncoder *mEncoder;
    QMap<QString, OpusDecoder *> mDecoders;
    QMap<QString, qint64> mUps, mSize;
    QStringList mOthers;
    int mTimes, mSent;
};

int main(int argc, char **argv)
{
    const QByteArray home = "/tmp/home-" + QByteArray(argv[1]);
    QDir().mkpath(home);
    qputenv("HOME", home);
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, home + "/settings");
    QApplication app(argc, argv, false);
    LogFile::start("1");
    int code;
    { Me me(argv[1], argv[2]); code = app.exec(); }
    fprintf(stderr, "%s", LogFile::read().constData());
    return code;
}

#include "element.moc"
