#ifndef ROOMCALL_HPP
#define ROOMCALL_HPP

#include <QMap>
#include <QObject>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QVariantMap>

class MatrixApi;
class QNetworkReply;

// The Matrix side of a call as Element Call, Element X and Sable make them (MSC4143, with
// memberships as room state, MSC3401): who is in it, the way into the server that passes on
// the sound (MSC4195), and the keys for the sound, which that server never gets. The sound
// itself is in CallRoom.
//
// One for each call: join() once, then leave() once, then delete it.
class RoomCall : public QObject
{
    Q_OBJECT
public:
    RoomCall(MatrixApi *api, const QString &roomId, QObject *parent = 0);

    // ring: tell the others about it, if nobody is in the call yet. With kind "ring" their
    // phones ring, with "notification" they only show it. video: it begins with cameras.
    void join(const QString &kind, bool video);
    void leave();
    // The way into the server is asked for again, after the connection was lost
    void again();
    bool encrypted() const { return mEncrypted; }
    // The others in the call, "userId deviceId"
    QStringList others() const;
    static QStringList identities(const QString &userId, const QString &deviceId, const QString &memberId);

signals:
    // The address and the login of the server for the sound. Also after again().
    void ready(const QString &url, const QString &token, bool encrypted);
    // Of someone in the call, or ours if identity is empty
    void key(const QString &identity, int index, const QByteArray &key);
    // We are in the call, as far as the others can see. alone: they were told about it.
    void entered(bool alone);
    void othersChanged();
    void declined(const QString &userId);
    // Before entered(). noServer: the server has nothing for such calls, or doesn't let us,
    // and nobody knows about our attempt.
    void failed(const QString &message, bool noServer);
    void note(const QString &text);

private slots:
    void onMembers(const QString &roomId);
    void onEncryption(const QString &roomId);
    void onReply();
    void onKey(const QString &sender, const QString &deviceId, const QVariantMap &content);
    void onKeySent(int id, const QStringList &devices);
    void onEvent(const QString &roomId, const QString &sender, const QString &type, const QVariantMap &content, double age, const QString &eventId);
    void onEventSent(const QString &roomId, const QString &type, const QString &eventId);
    void onStay();
    void updateKeys();
    void useKey();

private:
    void request(const QString &step, QNetworkReply *reply);
    void findService();
    void askLogin();
    void enter();
    void tell();
    void sendMembership();
    void fail(const QString &message, bool noServer);
    QString stateKey() const;
    QString statePath(bool later) const;
    QNetworkReply *changeLeave(const QString &action);
    QString device() const; // ours, as in others()

    MatrixApi *mApi;
    QString mRoom, mKind, mService;
    bool mEncrypted, mKnown, mAsked, mEntered, mLeft, mTold, mVideo, mOldServer, mPeopleKnown;
    QString mLeaveId;           // of the event that takes us out if we don't say otherwise
    QString mOurEvent;          // that we are in the call, if nobody else was
    QStringList mPeople;        // whom to call
    QString mNotification;      // the event that told the others
    QTimer mStay;
    double mSince, mRenewed;    // ms, when we entered, and when we last said so

    // Our key, and who has it: device -> since when that device is in the call
    int mKeyIndex, mKeyTries;
    QByteArray mKey;
    double mKeyMade;
    QMap<QString, double> mHaveKey;
    QMap<int, QStringList> mKeyMessages;
    QTimer mKeyTimer, mUseTimer;
};

#endif
