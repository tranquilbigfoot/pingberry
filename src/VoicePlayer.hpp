#ifndef VOICEPLAYER_HPP
#define VOICEPLAYER_HPP

#include <QObject>
#include <QString>
#include <bb/multimedia/MediaPlayer>

// Plays voice notes and other audio with the system's media player. It can't
// play Opus, the format most Matrix clients use for voice notes, so those are
// converted to a temporary WAV file first.
class VoicePlayer : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool playing   READ playing   NOTIFY playingChanged)
    Q_PROPERTY(int durationMs READ durationMs NOTIFY durationMsChanged)
    Q_PROPERTY(int positionMs READ positionMs NOTIFY positionMsChanged)

public:
    explicit VoicePlayer(QObject *parent = 0);
    virtual ~VoicePlayer();

    bool playing()    const { return mPlaying; }
    int  durationMs() const { return mDurationMs; }
    int  positionMs() const { return mPositionMs; }

public slots:
    void play(const QString &filePath);
    void pause();
    void stop();

signals:
    void playingChanged();
    void durationMsChanged();
    void positionMsChanged();

    // QML bubble connects to these
    void playbackStarted(const QString &filePath);
    void playbackPaused(const QString &filePath);
    void playbackFinished();
    void playbackFailed(const QString &message);

private slots:
    void onPositionChanged(unsigned int position);
    void onDurationChanged(unsigned int duration);
    void onCompleted();
    void onError(bb::multimedia::MediaError::Type error, unsigned int position);

private:
    void fail(const QString &reason);

    bb::multimedia::MediaPlayer *mPlayer;
    bool  mPlaying;
    bool  mPaused;
    int   mDurationMs;
    int   mPositionMs;
    QString mCurrentPath;
};

#endif
