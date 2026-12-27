#include "VoiceRecorder.hpp"
#include "OpusWriter.hpp"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QUrl>
#include <QtConcurrentRun>
#include <bb/multimedia/AudioRecorder>

using namespace bb::multimedia;

static QString recordingDir()
{
    return QDir::homePath() + "/voice_notes";
}

// Runs in a background thread
static QVariantMap convertToOpus(const QString &wav)
{
    QString target = wav;
    target.replace(QRegExp("\\.wav$"), ".ogg");
    int durationMs = 0;
    std::vector<int> levels;
    std::string error = OpusWriter::wavToOpus(QFile::encodeName(wav).constData(),
                                              QFile::encodeName(target).constData(), durationMs,
                                              levels);
    if (!error.empty()) {
        qWarning() << "VoiceRecorder: conversion failed:" << error.c_str();
        return QVariantMap();
    }
    QVariantList waveform;
    for (size_t i = 0; i < levels.size(); i++)
        waveform << levels[i];
    QVariantMap result;
    result["path"]     = target;
    result["waveform"] = waveform;
    return result;
}

VoiceRecorder::VoiceRecorder(QObject *parent)
    : QObject(parent)
    , mRecorder(new AudioRecorder(this))
    , mTimer(new QTimer(this))
    , mDurationMs(0)
    , mRecording(false)
    , mKeep(false)
    , mUseWav(true)
{
    connect(mTimer, SIGNAL(timeout()), this, SLOT(onTick()));
    connect(&mConverter, SIGNAL(finished()), this, SLOT(onConverted()));

    // Sent recordings are copied to the media cache, so old ones can go
    QDir dir(recordingDir());
    foreach (const QString &name, dir.entryList(QDir::Files))
        dir.remove(name);
    QDir().mkpath(recordingDir());
}

VoiceRecorder::~VoiceRecorder()
{
    mRecorder->reset();
    mConverter.waitForFinished();
}

void VoiceRecorder::start()
{
    if (mRecording) return;
    if (mConverter.isRunning()) {
        emit recordingFailed(tr("Still preparing the last recording. Try again in a moment."));
        return;
    }
    mDurationMs = 0;
    emit durationMsChanged();
    mWaveform.clear();
    emit waveformChanged();

    mPath = recordingDir() + "/voice_" +
            QString::number(QDateTime::currentMSecsSinceEpoch());
    MediaError::Type error = MediaError::None;
    if (mUseWav) {
        mRecorder->setOutputUrl(QUrl::fromLocalFile(mPath + ".wav"));
        error = mRecorder->record();
        if (error != MediaError::None) {
            qWarning() << "VoiceRecorder: can't record WAV, error" << (int)error;
            mRecorder->reset();
            mUseWav = false;
        }
    }
    if (!mUseWav) {
        mRecorder->setOutputUrl(QUrl::fromLocalFile(mPath + ".m4a"));
        error = mRecorder->record();
    }
    mPath += mUseWav ? ".wav" : ".m4a";
    if (error != MediaError::None) {
        qWarning() << "VoiceRecorder: record() failed, error" << (int)error;
        mRecorder->reset();
        emit recordingFailed(tr("Could not start recording. Check that this app is allowed to "
                             "use the microphone in the phone's settings."));
        return;
    }
    mRecording = true;
    mClock.start();
    mTimer->start(200);
}

void VoiceRecorder::stop()
{
    finish(true);
}

void VoiceRecorder::cancel()
{
    finish(false);
}

void VoiceRecorder::finish(bool keep)
{
    if (!mRecording) return;
    onTick();
    mRecording = false;
    mTimer->stop();
    mKeep = keep;

    // reset() ends the recording; give the system a moment to close the file
    mRecorder->reset();
    QTimer::singleShot(400, this, SLOT(onFileReady()));
}

void VoiceRecorder::onTick()
{
    mDurationMs = mClock.elapsed();
    emit durationMsChanged();
}

void VoiceRecorder::onFileReady()
{
    if (!mKeep) {
        QFile::remove(mPath);
        return;
    }
    qint64 size = QFileInfo(mPath).size();
    qDebug() << "VoiceRecorder:" << mPath << size << "bytes," << mDurationMs << "ms";
    if (size < 500 || mDurationMs < 500) {
        QFile::remove(mPath);
        if (mDurationMs >= 500)
            mUseWav = false; // use the other format next time
        emit recordingFailed(mDurationMs < 500 ? tr("That recording was too short.")
                                               : tr("Nothing was recorded. Please try again."));
        return;
    }
    if (mPath.endsWith(".wav"))
        mConverter.setFuture(QtConcurrent::run(convertToOpus, mPath));
    else
        emit recordingFinished(mPath);
}

void VoiceRecorder::onConverted()
{
    QFile::remove(mPath);
    QVariantMap result = mConverter.result();
    QString converted = result["path"].toString();
    if (converted.isEmpty()) {
        mUseWav = false;
        emit recordingFailed(tr("The recording could not be prepared. Please try again."));
        return;
    }
    mWaveform = result["waveform"].toList();
    emit waveformChanged();
    emit recordingFinished(converted);
}
