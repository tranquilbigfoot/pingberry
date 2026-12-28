#include "CallRoom.hpp"
#include "LockedPicture.hpp"

#include <QCryptographicHash>
#include <QDateTime>
#include <QScriptEngine>
#include <QScriptValue>
#include <QSslSocket>
#include <QUrl>

#include <openssl/rand.h>

static const int MOST = 1024 * 1024;    // bytes of one message
static const int PLACES = 3, PLACES_MOST = 40;
static const int WIDTH = 640, HEIGHT = 480, BITS = 512000; // of our camera, see VideoSend
static const int THEIR_WIDTH = 640, THEIR_HEIGHT = 360;    // what we ask for, if there is a choice
enum { TEXT = 1, BINARY = 2, CLOSE = 8, PING = 9, PONG = 10 };

// ---------------------------------------------------------------------------
// Protobuf: a field is its number with a kind (0 a number, 2 bytes with their size before)
// ---------------------------------------------------------------------------

static QByteArray varint(quint64 value)
{
    QByteArray out;
    for (; value > 127; value >>= 7) out += (char)(value & 127 | 128);
    return out + (char)value;
}

static QByteArray field(int number, quint64 value)            { return varint(number << 3) + varint(value); }
static QByteArray field(int number, const QByteArray &value)  { return varint(number << 3 | 2) + varint(value.size()) + value; }

struct Field
{
    int number;
    quint64 value;
    QByteArray bytes;
};

static bool readVarint(const QByteArray &data, int &at, quint64 &value)
{
    value = 0;
    for (int shift = 0; shift < 64 && at < data.size(); shift += 7) {
        uchar byte = data.at(at++);
        value |= (quint64)(byte & 127) << shift;
        if (byte < 128) return true;
    }
    return false;
}

// Up to where it makes sense
static QList<Field> fields(const QByteArray &data)
{
    QList<Field> found;
    for (int at = 0; at < data.size(); ) {
        quint64 head, size;
        if (!readVarint(data, at, head)) break;
        Field f;
        f.number = (int)(head >> 3);
        f.value = 0;
        if ((head & 7) == 0) {
            if (!readVarint(data, at, f.value)) break;
        } else {
            if ((head & 7) == 1) size = 8;
            else if ((head & 7) == 5) size = 4;
            else if ((head & 7) != 2 || !readVarint(data, at, size)) break;
            if (size > (quint64)(data.size() - at)) break;
            f.bytes = data.mid(at, (int)size);
            at += (int)size;
        }
        found << f;
    }
    return found;
}

static QByteArray randomBytes(int size)
{
    QByteArray out(size, 0);
    if (RAND_bytes(reinterpret_cast<unsigned char *>(out.data()), size) != 1) out.clear();
    return out;
}

static std::string text(const QByteArray &data) { return std::string(data.constData(), data.size()); }
static QByteArray data(const std::string &text) { return QByteArray(text.data(), (int)text.size()); }

// ---------------------------------------------------------------------------

CallRoom::CallRoom(QObject *parent)
    : QObject(parent), mSocket(0), mUpgraded(false), mEncrypted(true), mTalking(false), mLeaving(false),
      mMuted(false), mLink(0), mStep(new QTimer(this)), mPing(new QTimer(this)), mPlaces(PLACES), mVideoPlaces(0), mOfferId(0),
      mOffered(false), mOfferAgain(false), mOurIndex(-1), mPieces(0), mUnnamed(0), mFilling(0), mLocked(0),
      mNeedWhole(true), mPicturesIn(0), mPicturesLocked(0), mPicturesOut(0), mCamera(false), mCameraAsked(false)
{
    mStep->setInterval(10);
    connect(mStep, SIGNAL(timeout()), this, SLOT(onStep()));
    connect(mPing, SIGNAL(timeout()), this, SLOT(onPing()));
}

CallRoom::~CallRoom()
{
    delete mLink;
}

void CallRoom::join(const QString &url, const QString &token, bool encrypted)
{
    if (mSocket || mLink) return; // each is for one call
    const QUrl address(url);
    bool open = address.scheme() == "ws";
#ifndef PINGBERRY_DRIVER
    if (open) {
        end("the server's address is not secure");
        return;
    }
#endif
    if ((!open && address.scheme() != "wss") || address.host().isEmpty() || token.contains('\n') || token.contains('\r')) {
        end("the server's address makes no sense");
        return;
    }
    const int port = address.port(open ? 80 : 443);
    mEncrypted = encrypted;
    mToken = token.toLatin1();
    mHost  = QUrl::toAce(address.host());
    if (address.port() > 0) mHost += ":" + QByteArray::number(port);
    mPath  = address.encodedPath();
    while (mPath.endsWith('/')) mPath.chop(1);

    mLink = new CallLink;
    if (!mLink->openRoom(QUrl::toAce(address.host()).constData() + std::string(":") + QByteArray::number(port).constData())) {
        end(QString::fromStdString(mLink->about()));
        return;
    }
    QSslSocket *socket = new QSslSocket(this);
    mSocket = socket;
    connect(socket, SIGNAL(readyRead()), this, SLOT(onRead()));
    connect(socket, SIGNAL(error(QAbstractSocket::SocketError)), this, SLOT(onSocketError()));
    connect(socket, SIGNAL(sslErrors(QList<QSslError>)), this, SLOT(onSslErrors(QList<QSslError>)));
    connect(socket, open ? SIGNAL(connected()) : SIGNAL(encrypted()), this, SLOT(onConnected()));
    if (open) socket->connectToHost(address.host(), port);
    else socket->connectToHostEncrypted(address.host(), port);
    mStep->start();
}

// A SessionDescription
QByteArray CallRoom::offerMessage()
{
    mOffered = true;
    mOfferAgain = false;
    return field(1, QByteArray("offer")) + field(2, data(mLink->roomOffer(mPlaces, mVideoPlaces, !mCameraTrack.isEmpty()))) + field(3, ++mOfferId);
}

void CallRoom::onConnected()
{
    // A JoinRequest. The track has the ID that CallLink gives it in the offer.
    const QByteArray client = field(1, 10) + field(2, QByteArray("1")) + field(3, 16) + field(4, QByteArray("BlackBerry 10"));
    const QByteArray track = field(1, QByteArray("voice0")) + field(2, QByteArray("microphone")) + field(6, mMuted ? 1 : 0) +
                             field(8, 2) + field(13, 1) + field(14, mEncrypted ? 1 : 0);
    const QByteArray request = field(1, client) + field(2, field(1, quint64(0))) + field(5, track) + field(6, offerMessage());
    QByteArray wrapped = field(2, request).toBase64().replace('+', '-').replace('/', '_').replace("=", "%3D");

    mNonce = randomBytes(16).toBase64();
    // The token is not in the address, as servers write that into their logs
    mSocket->write("GET " + mPath + "/rtc/v1?join_request=" + wrapped + " HTTP/1.1\r\nHost: " + mHost +
                   "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: " + mNonce +
                   "\r\nAuthorization: Bearer " + mToken + "\r\n\r\n");
}

void CallRoom::onRead()
{
    if (!mSocket) return;
    mRead += mSocket->readAll();
    if (!mUpgraded) {
        int end = mRead.indexOf("\r\n\r\n");
        if (end < 0) {
            if (mRead.size() > 32768) this->end("the server's answer makes no sense");
            return;
        }
        const QByteArray head = mRead.left(end + 2);
        mRead = mRead.mid(end + 4);
        const QByteArray proof = QCryptographicHash::hash(mNonce + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11",
                                                          QCryptographicHash::Sha1).toBase64();
        const QByteArray status = head.left(head.indexOf("\r\n")).split(' ').value(1);
        if (status != "101" || !head.contains(proof)) {
            this->end("the server did not let us in: HTTP " + QString::fromLatin1(status.left(3)));
            return;
        }
        mUpgraded = true;
    }
    while (mSocket && mRead.size() >= 2) {
        const int first = (uchar)mRead.at(0);
        quint64 size = (uchar)mRead.at(1) & 127;
        int at = 2, more = size == 126 ? 2 : size == 127 ? 8 : 0;
        if ((uchar)mRead.at(1) & 128 || mRead.size() < at + more) { // servers don't mask
            if ((uchar)mRead.at(1) & 128) end("the server's message makes no sense");
            return;
        }
        if (more) size = 0;
        for (int i = 0; i < more; i++) size = size << 8 | (uchar)mRead.at(at++);
        if (size + mMessage.size() > MOST) {
            end("the server's message is too large");
            return;
        }
        if ((quint64)(mRead.size() - at) < size) return;
        const QByteArray part = mRead.mid(at, (int)size);
        mRead.remove(0, at + (int)size);
        const int kind = first & 15;
        if (kind == PING) sendFrame(PONG, part);
        else if (kind == CLOSE) end("the server closed the connection");
        else if (kind < 3) {
            mMessage += part;
            if (first & 128) {
                const QByteArray message = mMessage;
                mMessage.clear();
                handleMessage(message);
            }
        }
    }
}

void CallRoom::sendFrame(int kind, const QByteArray &data)
{
    if (!mSocket || !mUpgraded) return;
    QByteArray out(1, (char)(128 | kind));
    if (data.size() < 126) out += (char)(128 | data.size());
    else {
        const bool large = data.size() > 0xFFFF;
        out += (char)(128 | (large ? 127 : 126));
        for (int i = large ? 7 : 1; i >= 0; i--) out += (char)((quint64)data.size() >> (8 * i));
    }
    const QByteArray mask = randomBytes(4);
    if (mask.isEmpty()) return;
    out += mask;
    for (int i = 0; i < data.size(); i++) out += (char)(data.at(i) ^ mask.at(i & 3));
    mSocket->write(out);
}

// A SignalRequest, which has one of its fields
void CallRoom::sendRequest(int number, const QByteArray &message)
{
    sendFrame(BINARY, field(number, message));
}

// A SignalResponse
void CallRoom::handleMessage(const QByteArray &data)
{
    foreach (const Field &f, fields(data)) {
        if (!mLink) return;
        if (f.number == 1) { // join
            int interval = 0;
            foreach (const Field &j, fields(f.bytes)) {
                if (j.number == 2) {
                    foreach (const Field &p, fields(j.bytes)) {
                        if (p.number == 1) mOurSid = QString::fromUtf8(p.bytes);
                        if (p.number == 2) mOurIdentity = QString::fromUtf8(p.bytes);
                    }
                }
                if (j.number == 11) interval = (int)j.value;
                if (j.number == 13) mServerSound = j.bytes;
                if (j.number == 12) {
                    foreach (const Field &v, fields(j.bytes))
                        if (v.number == 2) emit note("The server is LiveKit " + QString::fromUtf8(v.bytes).left(20));
                }
            }
            mPing->start(qBound(2, interval ? interval : 10, 60) * 1000);
            foreach (const Field &j, fields(f.bytes))
                if (j.number == 3) readPerson(j.bytes);
            subscribe();
        } else if (f.number == 2) { // the answer to our offer
            foreach (const Field &a, fields(f.bytes)) {
                if (a.number == 2 && !mLink->setRoomAnswer(text(a.bytes))) {
                    end(QString::fromStdString(mLink->about()));
                    return;
                }
            }
            mOffered = false;
            if (mOfferAgain) offer();
        } else if (f.number == 4) { // where the server can be reached
            foreach (const Field &t, fields(f.bytes)) {
                if (t.number != 1) continue;
                QScriptEngine engine;
                engine.globalObject().setProperty("given", QString::fromUtf8(t.bytes));
                mLink->addWay(engine.evaluate("JSON.parse(given)").property("candidate").toString().toStdString());
            }
        } else if (f.number == 5) { // someone came, left, or changed
            foreach (const Field &p, fields(f.bytes))
                if (p.number == 1) readPerson(p.bytes);
            subscribe();
        } else if (f.number == 6) { // our own track is known
            QByteArray which;
            QString track;
            foreach (const Field &t, fields(f.bytes)) {
                if (t.number == 1) which = t.bytes;
                if (t.number != 2) continue;
                foreach (const Field &i, fields(t.bytes))
                    if (i.number == 1) track = QString::fromUtf8(i.bytes);
            }
            if (which == "video0") {
                mCameraTrack = track;
                offer();
                setCamera(mCamera); // it can be off again by now
            } else {
                mOurTrack = track;
                setMuted(mMuted);
            }
        } else if (f.number == 10) { // who speaks now
            QString speaker;
            foreach (const Field &s, fields(f.bytes)) {
                QString sid;
                bool active = false;
                foreach (const Field &i, fields(s.bytes)) {
                    if (i.number == 1) sid = QString::fromUtf8(i.bytes);
                    if (i.number == 3) active = i.value != 0;
                }
                if (!active || mPeople.value(sid).camera.isEmpty()) continue;
                // Several at once: no changing to and fro
                if (speaker.isEmpty() || mPeople.value(sid).camera == mShown) speaker = sid;
            }
            if (!speaker.isEmpty()) chooseVideo(speaker);
        } else if (f.number == 8) {
            int reason = 0;
            foreach (const Field &l, fields(f.bytes)) if (l.number == 2) reason = (int)l.value;
            end("the server ended it, reason " + QString::number(reason));
        } else if (f.number == 25) { // sound or video that needs another offer, also if there are places left
            foreach (const Field &m, fields(f.bytes)) {
                const int more = (int)qMin(m.value, (quint64)PLACES_MOST);
                if (m.number == 1) mPlaces = qMin(mPlaces + more, PLACES_MOST);
                if (m.number == 2) mVideoPlaces = qMin(mVideoPlaces + more, PLACES_MOST);
            }
            offer();
        }
    }
}

void CallRoom::offer()
{
    if (mOffered) mOfferAgain = true; // one after the other
    else sendRequest(1, offerMessage());
}

// A ParticipantInfo
static bool canShow(const QByteArray &format)
{
    return format.toLower() == "video/h264" || format.toLower() == "video/vp8";
}

void CallRoom::readPerson(const QByteArray &data)
{
    QString sid;
    Person person;
    int state = 0;
    QMap<QString, bool> tracks;
    foreach (const Field &f, fields(data)) {
        if (f.number == 1) sid = QString::fromUtf8(f.bytes);
        if (f.number == 2) person.identity = QString::fromUtf8(f.bytes);
        if (f.number == 3) state = (int)f.value;
        if (f.number != 4) continue;
        QString track;
        QByteArray format;
        int type = 0, source = 0;
        bool muted = false, readable = false;
        foreach (const Field &t, fields(f.bytes)) {
            if (t.number == 1) track = QString::fromUtf8(t.bytes);
            if (t.number == 2) type = (int)t.value;
            if (t.number == 4) muted = t.value != 0;
            if (t.number == 9) source = (int)t.value;
            if (t.number == 11) format = t.bytes.toLower();
            if (t.number != 13) continue;
            foreach (const Field &c, fields(t.bytes)) // it can come in two formats
                if (c.number == 1 && canShow(c.bytes)) readable = true;
        }
        if (type == 0 && !track.isEmpty()) tracks[track] = false;
        if (type != 1 || source != 1 || muted || track.isEmpty()) continue;
        if (readable || canShow(format)) {
            person.camera = track;
        } else if (!format.isEmpty() && !mUnknown.contains(track)) {
            mUnknown << track;
            emit note("Someone's camera sends " + QString::fromLatin1(format).left(20) + ", which can't be shown");
        }
    }
    if (sid.isEmpty() || sid == mOurSid) return;
    const Person before = mPeople.value(sid);
    foreach (const QString &track, before.tracks.keys()) {
        if (state != 3 && tracks.contains(track)) tracks[track] = before.tracks.value(track);
        else mSpeakers.remove(track);
    }
    if (state == 3) {
        mPeople.remove(sid);
        return;
    }
    person.tracks = tracks;
    foreach (const QString &track, tracks.keys()) mSpeakers[track] = person.identity;
    mPeople[sid] = person;
}

// Only ask for what we take, as the server would send everyone's video too
void CallRoom::subscribe()
{
    QByteArray wanted;
    QStringList identities;
    QMutableMapIterator<QString, Person> it(mPeople);
    while (it.hasNext()) {
        Person &person = it.next().value();
        if (!identities.contains(person.identity)) identities << person.identity;
        foreach (const QString &track, person.tracks.keys()) {
            if (person.tracks.value(track)) continue;
            person.tracks[track] = true;
            wanted += field(1, track.toUtf8());
        }
    }
    if (!wanted.isEmpty()) sendRequest(6, wanted + field(2, 1));
    chooseVideo();
    emit peopleChanged(identities);
}

// speaker: who speaks now, and has a camera on. Otherwise it stays as it is, as long as it can.
void CallRoom::chooseVideo(const QString &speaker)
{
    if (!mLink) return;
    QString track, identity;
    foreach (const QString &sid, mPeople.keys()) {
        const Person &person = mPeople[sid];
        if (person.camera.isEmpty()) continue;
        const bool better = speaker.isEmpty() ? person.camera == mShown : sid == speaker;
        if (!track.isEmpty() && !better) continue;
        track    = person.camera;
        identity = person.identity;
        if (better) break;
    }
    if (track == mShown) return;
    if (!mShown.isEmpty()) sendRequest(6, field(1, mShown.toUtf8()) + field(2, quint64(0)));
    mShown = track;
    mShownIdentity = identity;
    mNeedWhole = true;
    mLink->setVideoFrom(track.toStdString());
    if (!track.isEmpty()) {
        sendRequest(6, field(1, track.toUtf8()) + field(2, 1));
        sendRequest(7, field(1, track.toUtf8()) + field(5, THEIR_WIDTH) + field(6, THEIR_HEIGHT));
    }
    emit note(track.isEmpty() ? "Nobody's camera is on" : "Someone's camera is on");
    emit videoFrom(identity);
}

void CallRoom::takeVideo()
{
    const std::vector<std::string> units = mLink->takeVideo();
    for (size_t i = 0; i < units.size(); i++) {
        const std::string unit = mEncrypted ? LockedPicture::open(mKeys.value(mShownIdentity), units[i]) : units[i];
        if (unit.empty()) {
            mPicturesLocked++;
            noteLocked(mShownIdentity);
            mNeedWhole = true; // the next ones would build on it
        } else if (!mNeedWhole || LockedPicture::whole(unit)) {
            mNeedWhole = false;
            mPicturesIn++;
            emit picture(data(unit));
        }
        if (mNeedWhole) mLink->askKeyFrame();
    }
}

void CallRoom::onPing()
{
    sendRequest(16, field(1, (quint64)QDateTime::currentMSecsSinceEpoch()));
}

void CallRoom::onStep()
{
    if (!mLink) return;
    mLink->step(0);
    std::vector<std::string> notes = mLink->takeNotes();
    for (size_t i = 0; i < notes.size(); i++) emit note(QString::fromStdString(notes[i]));
    if (mLink->state() == CallLink::Failed || mLink->state() == CallLink::Ended) {
        end(QString::fromStdString(mLink->about()));
        return;
    }
    if (!mTalking && mLink->state() == CallLink::Talking) {
        mTalking = true;
        if (mCamera) setCamera(true);
        emit joined(mOurIdentity);
    }
    const std::vector<CallLink::Piece> pieces = mLink->take();
    for (size_t i = 0; i < pieces.size(); i++) {
        const QString identity = mSpeakers.value(QString::fromStdString(mLink->trackOf(pieces[i].source)));
        mPieces++;
        if (identity.isEmpty()) {
            mUnnamed++;
            continue;
        }
        QByteArray opus = data(pieces[i].opus);
        if (mEncrypted) {
            if (!mServerSound.isEmpty() && opus.endsWith(mServerSound)) { // silence, to fill a gap
                mFilling++;
                continue;
            }
            opus = data(mKeys.value(identity).open(pieces[i].opus));
            if (opus.isEmpty()) {
                noteLocked(identity);
                if (++mLocked == 1 || mLocked % 500 == 0)
                    emit note("Sound that could not be opened: " + QString::number(mLocked) + " pieces");
                continue;
            }
        }
        emit sound(identity, pieces[i].number, opus);
    }
    takeVideo();
}

void CallRoom::setOurKey(int index, const QByteArray &key)
{
    if (mOurKeys.set(index, text(key))) mOurIndex = index;
}

void CallRoom::setKey(const QString &identity, int index, const QByteArray &key)
{
    mKeys[identity].set(index, text(key));
}

void CallRoom::setMuted(bool muted)
{
    mMuted = muted;
    if (!mOurTrack.isEmpty()) sendRequest(5, field(1, mOurTrack.toUtf8()) + field(2, muted ? 1 : 0));
}

void CallRoom::send(const QByteArray &opus)
{
    if (!mLink) return;
    // Also without a piece, as the time goes on
    mLink->send(mEncrypted ? mOurKeys.lock(text(opus), mOurIndex) : text(opus));
}

void CallRoom::setCamera(bool on)
{
    mCamera = on;
    if (!mCameraTrack.isEmpty()) {
        sendRequest(5, field(1, mCameraTrack.toUtf8()) + field(2, on ? 0 : 1));
    } else if (on && !mCameraAsked && mTalking) {
        // An AddTrackRequest. The rest follows when the server has answered.
        mCameraAsked = true;
        const QByteArray layer = field(1, 2) + field(2, WIDTH) + field(3, HEIGHT) + field(4, BITS);
        sendRequest(4, field(1, QByteArray("video0")) + field(2, QByteArray("camera")) + field(3, 1) + field(4, WIDTH) + field(5, HEIGHT) +
                       field(8, 1) + field(9, layer) + field(10, field(1, QByteArray("h264")) + field(2, QByteArray("video0")) + field(4, layer)) +
                       field(14, mEncrypted ? 1 : 0));
    }
}

void CallRoom::sendPicture(const QByteArray &unit, double ms)
{
    if (!mLink || !mCamera || !mLink->videoWanted()) return;
    std::string out = LockedPicture::tidy(text(unit));
    if (mEncrypted) out = LockedPicture::lock(mOurKeys, out, mOurIndex);
    if (out.empty()) return;
    mPicturesOut++;
    mLink->sendVideo(out, ms, true);
}

// Some at the start are normal, until the key has come
void CallRoom::noteLocked(const QString &identity)
{
    const QString what = mKeys.contains(identity) ? "Someone's key doesn't fit" : "There is no key yet for someone";
    if (mNoted.contains(identity + what)) return;
    mNoted << identity + what;
    emit note(what + (identity.startsWith("@") ? ", who has a plain name" : ", who has a hashed name"));
}

QString CallRoom::aboutSound() const
{
    return QString("sound: %1 pieces came, %2 of them from nobody known, %3 only to fill a gap, %4 could not be opened")
        .arg(mPieces).arg(mUnnamed).arg(mFilling).arg(mLocked);
}

void CallRoom::noteVideo()
{
    if (!mLink || (mPicturesIn + mPicturesLocked + mPicturesOut == 0 && !mLink->videoPackets())) return;
    mAboutVideo = QString("video: %1 pictures in %2 packets, %3 could not be opened, %4 packets lost, %5 times asked for a whole one; "
                          "sent %6 in %7 packets, %8 again, %9 whole ones wished, %10 kbit/s at the end")
        .arg(mPicturesIn).arg(mLink->videoPackets()).arg(mPicturesLocked).arg(mLink->videoLost()).arg(mLink->keyFramesAsked())
        .arg(mPicturesOut).arg(mLink->videoSent()).arg(mLink->videoSentAgain()).arg(mLink->keyFrameWishes()).arg(mLink->videoRate() / 1000);
}

void CallRoom::leave()
{
    if (!mLink) return;
    sendRequest(8, field(2, 1)); // the user wanted it
    end(QString());
}

void CallRoom::onSocketError()
{
    if (mSocket) end("the connection to the server: " + mSocket->errorString());
}

// They are never ignored, so the connection ends with an error
void CallRoom::onSslErrors(const QList<QSslError> &errors)
{
    foreach (const QSslError &error, errors) emit note("The server's certificate: " + error.errorString());
}

void CallRoom::end(const QString &reason)
{
    if (mLeaving) return;
    mLeaving = true;
    mStep->stop();
    mPing->stop();
    noteVideo();
    QTcpSocket *socket = mSocket;
    if (socket) {
        sendFrame(CLOSE, QByteArray());
        socket->flush();
        mSocket = 0;
        socket->disconnect(this);
        connect(socket, SIGNAL(disconnected()), socket, SLOT(deleteLater()));
        socket->disconnectFromHost(); // after everything was written
    }
    if (mLink) mLink->close();
    delete mLink;
    mLink = 0;
    // Writing needs time, and after leave() this thread doesn't come back to it. Without our
    // goodbye the server keeps us, and the others go on seeing our last picture.
    if (socket && reason.isEmpty() && socket->state() != QAbstractSocket::UnconnectedState) socket->waitForDisconnected(1500);
    emit left(reason);
}
