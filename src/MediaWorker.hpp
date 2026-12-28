#ifndef MEDIAWORKER_HPP
#define MEDIAWORKER_HPP

#include <QByteArray>
#include <QFutureWatcher>
#include <QList>
#include <QObject>
#include <QString>
#include <QVariantMap>

struct MediaJob
{
    enum Kind { Save, Round, Preview }; // the most urgent first
    MediaJob() : kind(Save), side(0) {}

    Kind kind;
    QString mxcUrl;
    QString source;       // Round and Preview: the picture
    QString target;       // the file to write
    int side;             // Preview: see MediaFile::makePreview()
    QByteArray data;      // Save: what was downloaded
    QVariantMap fileInfo; // Save: how to decrypt it, if it is encrypted
};

// Does slow work on photos and files in the background, one after the other, so that
// the other core of the phone stays free for what is on screen. Of the previews, the one
// that was asked for last comes first: a chat is filled from top to bottom, and opens at
// its end.
class MediaWorker : public QObject
{
    Q_OBJECT
public:
    explicit MediaWorker(QObject *parent = 0);
    ~MediaWorker();

    void add(const MediaJob &job); // nothing happens if the same is already waiting
    // Forget everything. What is being written at the moment is finished, but not reported.
    void cancel();
    void wait(); // until that is written

signals:
    void done(int kind, const QString &mxcUrl, const QString &target, bool ok, int ms);

private slots:
    void onFinished();

private:
    void next();

    QList<MediaJob> mQueue;
    MediaJob mCurrent;
    bool mBusy;
    bool mWanted;
    QFutureWatcher<int> mWatcher; // the time it took in ms, or -1 if it failed
};

#endif
