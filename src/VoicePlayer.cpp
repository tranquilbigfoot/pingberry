#include "VoicePlayer.hpp"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QUrl>
#include <opusfile.h>

using namespace bb::multimedia;

static const int OPUS_RATE = 48000;             // opusfile always decodes to this
static const int MAX_DECODE_SECONDS = 15 * 60;  // about 86 MB as mono WAV

static void appendLe(QByteArray &out, quint32 value, int bytes)
{
    for (int i = 0; i < bytes; i++)
        out.append((char)((value >> (8 * i)) & 0xFF));
}

static QByteArray wavHeader(int channels, quint32 dataBytes)
{
    QByteArray h("RIFF");
    appendLe(h, 36 + dataBytes, 4);
    h.append("WAVEfmt ");
    appendLe(h, 16, 4);
    appendLe(h, 1, 2); // PCM
    appendLe(h, channels, 2);
    appendLe(h, OPUS_RATE, 4);
    appendLe(h, OPUS_RATE * channels * 2, 4);
    appendLe(h, channels * 2, 2);
    appendLe(h, 16, 2);
    h.append("data");
    appendLe(h, dataBytes, 4);
    return h;
}

// Returns false if source is not Opus or can't be converted
static bool opusToWav(const QString &source, const QString &target)
{
    int error = 0;
    OggOpusFile *opus = op_open_file(QFile::encodeName(source).constData(), &error);
    if (!opus) {
        qWarning() << "VoicePlayer: not a readable Opus file, error" << error;
        return false;
    }

    QFile out(target);
    bool ok = out.open(QIODevice::WriteOnly | QIODevice::Truncate);
    bool mono = op_link_count(opus) == 1 && op_channel_count(opus, -1) == 1;
    int channels = mono ? 1 : 2;
    quint32 maxBytes = (quint32)MAX_DECODE_SECONDS * OPUS_RATE * channels * 2;
    quint32 total = 0;

    if (ok) ok = out.write(wavHeader(channels, 0)) == 44;
    QByteArray buf(5760 * 2 * 2, 0); // 120 ms of stereo, the longest Opus packet
    opus_int16 *pcm = reinterpret_cast<opus_int16 *>(buf.data());
    while (ok && total < maxBytes) {
        int samples = mono ? op_read(opus, pcm, 5760, NULL)
                           : op_read_stereo(opus, pcm, 5760 * 2);
        if (samples == OP_HOLE) continue; // damaged section, carry on after it
        if (samples <= 0) break;
        int bytes = samples * channels * 2; // already little-endian on ARM and x86
        ok = out.write(buf.constData(), bytes) == bytes;
        total += bytes;
    }
    op_free(opus);

    if (ok && total > 0)
        ok = out.seek(0) && out.write(wavHeader(channels, total)) == 44;
    out.close();
    return ok && total > 0;
}

// Cached media has no file extension, and the media player may rely on it
static QString extensionFor(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return QString();
    QByteArray head = f.read(12);
    if (head.startsWith("OggS"))      return "ogg";
    if (head.mid(4, 4) == "ftyp")     return "m4a";
    if (head.startsWith("RIFF"))      return "wav";
    if (head.startsWith("#!AMR"))     return "amr";
    if (head.startsWith("fLaC"))      return "flac";
    if (head.startsWith("ID3") ||
        (head.size() > 1 && (uchar)head[0] == 0xFF && ((uchar)head[1] & 0xE0) == 0xE0))
        return ((uchar)head[1] & 0xF6) == 0xF0 ? "aac" : "mp3";
    return QString();
}

VoicePlayer::VoicePlayer(QObject *parent)
    : QObject(parent)
    , mPlayer(new MediaPlayer(this))
    , mPlaying(false)
    , mPaused(false)
    , mDurationMs(0)
    , mPositionMs(0)
{
    mPlayer->setStatusInterval(200);
    connect(mPlayer, SIGNAL(positionChanged(unsigned int)),
            this, SLOT(onPositionChanged(unsigned int)));
    connect(mPlayer, SIGNAL(durationChanged(unsigned int)),
            this, SLOT(onDurationChanged(unsigned int)));
    connect(mPlayer, SIGNAL(playbackCompleted()), this, SLOT(onCompleted()));
    connect(mPlayer, SIGNAL(error(bb::multimedia::MediaError::Type, unsigned int)),
            this, SLOT(onError(bb::multimedia::MediaError::Type, unsigned int)));
}

VoicePlayer::~VoicePlayer()
{
    mPlayer->reset();
}

void VoicePlayer::play(const QString &filePath)
{
    // Resume if paused on the same file
    if (mPaused && filePath == mCurrentPath) {
        if (mPlayer->play() != MediaError::None) {
            fail("could not resume");
            return;
        }
        mPlaying = true;
        mPaused = false;
        emit playingChanged();
        emit playbackStarted(mCurrentPath);
        return;
    }

    stop();

    QString path = filePath;
    if (path.startsWith("file://")) path = path.mid(7);

    QString ext = extensionFor(path);
    if (ext.isEmpty()) {
        fail("unknown or missing file " + path);
        return;
    }

    QString dir = QDir::homePath() + "/voice_playback";
    QDir().mkpath(dir);
    foreach (const QString &old, QDir(dir).entryList(QDir::Files))
        QFile::remove(dir + "/" + old);

    QString source = dir + "/playback.wav";
    if (ext != "ogg" || !opusToWav(path, source)) {
        source = dir + "/playback." + ext;
        QFile::remove(source);
        if (!QFile::copy(path, source)) {
            fail("could not copy " + path);
            return;
        }
    }

    MediaError::Type error = mPlayer->setSourceUrl(QUrl::fromLocalFile(source));
    if (error == MediaError::None)
        error = mPlayer->play();
    if (error != MediaError::None) {
        fail("media player error " + QString::number((int)error));
        return;
    }

    mCurrentPath = filePath;
    mPlaying = true;
    mPaused = false;
    emit playingChanged();
    emit playbackStarted(mCurrentPath);
}

void VoicePlayer::pause()
{
    if (!mPlaying) return;
    mPlayer->pause();
    mPlaying = false;
    mPaused = true;
    emit playingChanged();
    emit playbackPaused(mCurrentPath);
}

void VoicePlayer::stop()
{
    bool wasActive = mPlaying || mPaused;
    mPlaying = false;
    mPaused  = false;
    if (wasActive)
        mPlayer->reset();
    mPositionMs = 0;
    emit positionMsChanged();
    if (wasActive) {
        emit playingChanged();
        emit playbackFinished();
    }
}

void VoicePlayer::fail(const QString &reason)
{
    qWarning() << "VoicePlayer:" << reason;
    stop();
    emit playbackFailed(tr("This audio could not be played."));
}

void VoicePlayer::onPositionChanged(unsigned int position)
{
    if (!mPlaying) return;
    mPositionMs = (int)position;
    emit positionMsChanged();
}

void VoicePlayer::onDurationChanged(unsigned int duration)
{
    mDurationMs = (int)duration;
    emit durationMsChanged();
}

void VoicePlayer::onCompleted()
{
    stop();
}

void VoicePlayer::onError(MediaError::Type error, unsigned int)
{
    if (mPlaying)
        fail("media player error " + QString::number((int)error));
}
