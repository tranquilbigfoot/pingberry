#ifndef SASVERIFICATION_HPP
#define SASVERIFICATION_HPP

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

struct OlmSAS;

// Verifying this device with another one of the same account, by comparing emoji
// (m.sas.v1). This is only the conversation between the two; MatrixApi sends the
// messages and looks up the devices.
//
//   request ->  <- ready     either side may ask
//   start   ->  <- accept    accept has a hash of the key that follows
//   key     ->  <- key       both now show the same emoji, unless someone is in
//   mac    <->  mac          between. After the user agrees, both confirm their
//   done   <->  done         real keys.
class SasVerification : public QObject
{
    Q_OBJECT
    // "idle", "working", "incoming" (accept() or decline()), "compare" (confirm()
    // or mismatch()), "done" or "failed"
    Q_PROPERTY(QString state READ state NOTIFY changed)
    // What to tell the user
    Q_PROPERTY(QString message READ message NOTIFY changed)
    // To compare: seven of emoji and name, or numbers if the other device has none
    Q_PROPERTY(QVariantList emoji READ emoji NOTIFY changed)
    Q_PROPERTY(QString numbers READ numbers NOTIFY changed)

public:
    struct Device {
        QString id;
        QString name;
        QString ed25519;
        QString curve25519;
    };

    explicit SasVerification(QObject *parent = 0);
    virtual ~SasVerification();

    QString state() const        { return mState; }
    QString message() const      { return mMessage; }
    QVariantList emoji() const   { return mEmoji; }
    QString numbers() const      { return mNumbers; }
    bool busy() const            { return mStep != Idle && mStep != Finished; }

    // Our own keys. Needed before anything else.
    void setIdentity(const QString &userId, const QString &deviceId, const QString &ed25519);
    // Ask the other devices. Emits lookUpDevices().
    void start();
    // The answer to lookUpDevices(): the account's other devices, with keys that
    // were checked to be signed by themselves
    void setDevices(const QList<Device> &devices, const QString &masterKey);
    // type is the part after "m.key.verification."
    void handle(const QString &type, const QString &sender, const QVariantMap &content);
    // Give up without telling the other device
    void fail(const QString &message);
    // Change the message once it is done
    void setResult(const QString &message);
    void reset();

public slots:
    void accept();
    void decline();
    void confirm();
    void mismatch();
    void cancel();

signals:
    void changed();
    void lookUpDevices();
    // contents: by device ID. These have to arrive in this order.
    void send(const QString &type, const QVariantMap &contents);
    // The user agreed, and the other device proved that these are its keys. masterKey
    // is the account's, or empty if the other device didn't confirm it.
    void verified(const QString &deviceId, const QString &ed25519, const QString &curve25519,
                  const QString &masterKey);

private slots:
    void onTimeout();

private:
    enum Step { Idle, LookingUp, Requested, Incoming, Started, Accepted, KeySent,
                Compare, Confirmed, Finished };

    void show(const QString &state, const QString &message);
    void clear();
    void sendTo(const QString &type, const QVariantMap &content);
    void sendCancel(const QString &code, const QString &reason);
    void abort(const QString &code, const QString &reason, const QString &message);
    bool createKeys();
    void sendStart();
    void onReady(const QVariantMap &content);
    void onStart(const QVariantMap &content);
    void onAccept(const QVariantMap &content);
    void onKey(const QVariantMap &content);
    void onMac(const QVariantMap &content);
    void onCancel(const QVariantMap &content);
    QString commitment(const QString &key) const;
    bool showComparison();
    QString mac(const QString &text, bool ours, const QString &keyId);
    void finish();

    Step mStep;
    QString mState;
    QString mMessage;
    QVariantList mEmoji;
    QString mNumbers;
    QTimer mTimeout;

    QString mUserId;
    QString mDeviceId;
    QString mEd25519;

    QList<Device> mDevices;
    QString mMasterKey;
    Device mOther;
    QString mTransaction;
    bool mIncoming;             // the other device asked
    bool mWeStarted;            // ours is the start message that counts
    QVariantMap mStart;         // its content
    QString mCommitment;
    QString mMacMethod;
    QStringList mSasTypes;
    bool mTheirMacOk;
    bool mMasterConfirmed;      // by the other device, and not just sent by the server

    OlmSAS *mSas;
    QString mOurKey;
    QString mTheirKey;
};

#endif
