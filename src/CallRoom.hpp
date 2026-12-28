#ifndef CALLROOM_HPP
#define CALLROOM_HPP

#include "CallLink.hpp"
#include "FrameKeys.hpp"

#include <QByteArray>
#include <QMap>
#include <QObject>
#include <QSslError>
#include <QStringList>
#include <QTcpSocket>
#include <QTimer>
#include <QVariantMap>

// A call through a LiveKit server, as Element Call uses it. This joins the server's room over
// a WebSocket and keeps the connection for the sound (CallLink) going. It knows nothing about
// Matrix: who is who, and the keys, come from outside. Sound goes in and out as Opus, and video
// goes out as H.264, and comes in as that or as VP8. Everyone is heard, but only one is seen: who speaks, of those with a camera on.
//
// It has to live in a thread with an event loop, best one of its own, and all functions have
// to be called there. LiveKit's protocol is protobuf, of which only the few messages that are
// needed are written and read here: github.com/livekit/protocol, livekit_rtc.proto.
class CallRoom : public QObject
{
    Q_OBJECT
public:
    explicit CallRoom(QObject *parent = 0);
    ~CallRoom();

public slots:
    // url as "wss://host/path", token from the service that belongs to the server
    void join(const QString &url, const QString &token, bool encrypted);
    void leave();
    // Our own key, and those of others by their identity in the room. From then on, ours is
    // used for what we send.
    void setOurKey(int index, const QByteArray &key);
    void setKey(const QString &identity, int index, const QByteArray &key);
    void setMuted(bool muted); // for the others to see; it doesn't stop send()
    // 20 ms of Opus. Dropped if there should be a key and there is none.
    void send(const QByteArray &opus);
    // Whether our camera is on, and its pictures (with start codes, ms: when it was taken)
    void setCamera(bool on);
    void sendPicture(const QByteArray &unit, double ms);

public:
    // The same as in CallLink
    bool takeKeyFrameWish() { return mLink && mLink->takeKeyFrameWish(); }
    int videoRate() const { return mLink ? mLink->videoRate() : 0; }
    void askKeyFrame() { if (mLink) mLink->askKeyFrame(); }
    // What there was, for the log. Empty without any video.
    QString aboutVideo() const { return mAboutVideo; }
    QString aboutSound() const;

signals:
    void joined(const QString &identity);   // sound can go both ways
    void left(const QString &reason);       // for the log, or empty after leave()
    void sound(const QString &identity, int number, const QByteArray &opus);
    void videoFrom(const QString &identity); // whose video comes now, or empty
    void picture(const QByteArray &unit);
    void peopleChanged(const QStringList &identities); // the others who are connected
    void note(const QString &text);         // for the log

private slots:
    void onConnected();
    void onRead();
    void onSocketError();
    void onSslErrors(const QList<QSslError> &errors);
    void onStep();
    void onPing();

private:
    struct Person {
        QString identity;
        QMap<QString, bool> tracks;         // with sound, and whether we asked for it
        QString camera;                     // the track of it, if it is on and we can show it
    };
    void end(const QString &reason);
    void sendFrame(int kind, const QByteArray &data);
    void sendRequest(int field, const QByteArray &message);
    void handleMessage(const QByteArray &data);
    void readPerson(const QByteArray &data);
    void subscribe();
    void chooseVideo(const QString &speaker = QString());
    void takeVideo();
    void noteVideo();
    void noteLocked(const QString &identity);
    void offer();
    QByteArray offerMessage();

    QTcpSocket *mSocket;
    QByteArray mHost, mPath, mToken, mNonce;
    QByteArray mRead, mMessage;             // not complete yet
    bool mUpgraded, mEncrypted, mTalking, mLeaving, mMuted;
    CallLink *mLink;
    QTimer *mStep, *mPing;
    int mPlaces, mVideoPlaces, mOfferId;
    bool mOffered, mOfferAgain;             // waiting for an answer, and what changed since
    QString mOurSid, mOurIdentity, mOurTrack;
    QMap<QString, Person> mPeople;          // by the server's ID
    QMap<QString, QString> mSpeakers;       // identity by track
    QByteArray mServerSound;                // how sound ends that the server made up
    FrameKeys mOurKeys;
    int mOurIndex;
    QMap<QString, FrameKeys> mKeys;
    int mPieces, mUnnamed, mFilling;        // of sound: all, from nobody we know, and made up by the server
    int mLocked;                            // pieces that could not be opened

    QString mShown, mShownIdentity;         // the track we get video from, and whose it is
    bool mNeedWhole;                        // nothing can be shown before a whole picture
    int mPicturesIn, mPicturesLocked, mPicturesOut;
    bool mCamera, mCameraAsked;             // it is on, and the server was told that there is one
    QString mCameraTrack, mAboutVideo;
    QStringList mNoted;                     // of whom something could not be opened
    QStringList mUnknown;                   // tracks in a format that we noted already
};

#endif
