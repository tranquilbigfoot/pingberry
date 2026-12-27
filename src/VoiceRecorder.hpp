#ifndef VOICERECORDER_HPP
#define VOICERECORDER_HPP

#include <QFutureWatcher>
#include <QObject>
#include <QString>
#include <QTime>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

namespace bb { namespace multimedia { class AudioRecorder; } }

// Records voice notes with the system's own recorder, as WAV, and converts them
// to Ogg Opus, the format Matrix clients use. If the phone won't record WAV,
// they are recorded and sent as .m4a instead.
class VoiceRecorder : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int durationMs READ durationMs NOTIFY durationMsChanged)
    // Loudness of the finished recording, 0 to 1024. Empty for .m4a.
    Q_PROPERTY(QVariantList waveform READ waveform NOTIFY waveformChanged)

public:
    explicit VoiceRecorder(QObject *parent = 0);
    virtual ~VoiceRecorder();

    int durationMs() const { return mDurationMs; }
    QVariantList waveform() const { return mWaveform; }

public slots:
    void start();
    // Finish and emit recordingFinished() or recordingFailed()
    void stop();
    // Finish and throw the recording away
    void cancel();

signals:
    void durationMsChanged();
    void waveformChanged();
    void recordingFinished(const QString &filePath);
    void recordingFailed(const QString &message);

private slots:
    void onTick();
    void onFileReady();
    void onConverted();

private:
    void finish(bool keep);

    bb::multimedia::AudioRecorder *mRecorder;
    QString mPath;
    QTimer *mTimer;
    QTime mClock;
    int mDurationMs;
    bool mRecording;
    bool mKeep;
    bool mUseWav;
    QVariantList mWaveform;
    QFutureWatcher<QVariantMap> mConverter; // result: path and waveform, empty on failure
};

#endif
