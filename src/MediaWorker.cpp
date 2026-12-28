#include "MediaWorker.hpp"
#include "MediaFile.hpp"

#include <QElapsedTimer>
#include <QtConcurrentRun>

// In the background
static int work(const MediaJob &job)
{
    QElapsedTimer time;
    time.start();
    bool ok = job.kind == MediaJob::Save  ? MediaFile::saveDownload(job.fileInfo, job.data, job.target)
            : job.kind == MediaJob::Round ? MediaFile::makeRound(job.source, job.target)
                                          : MediaFile::makePreview(job.source, job.target, job.side);
    return ok ? (int)time.elapsed() : -1;
}

MediaWorker::MediaWorker(QObject *parent)
    : QObject(parent), mBusy(false), mWanted(false)
{
    connect(&mWatcher, SIGNAL(finished()), this, SLOT(onFinished()));
}

MediaWorker::~MediaWorker()
{
    cancel();
    wait();
}

void MediaWorker::add(const MediaJob &job)
{
    if (mBusy && mWanted && mCurrent.kind == job.kind && mCurrent.mxcUrl == job.mxcUrl) return;
    int at = mQueue.size();
    for (int i = mQueue.size() - 1; i >= 0; i--) {
        if (mQueue.at(i).kind == job.kind && mQueue.at(i).mxcUrl == job.mxcUrl) return;
        if (mQueue.at(i).kind > job.kind || (job.kind == MediaJob::Preview && mQueue.at(i).kind == job.kind)) at = i;
    }
    mQueue.insert(at, job);
    next();
}

void MediaWorker::cancel()
{
    mQueue.clear();
    mWanted = false;
}

void MediaWorker::wait()
{
    mWatcher.waitForFinished();
}

void MediaWorker::next()
{
    if (mBusy || mQueue.isEmpty()) return;
    mCurrent = mQueue.takeFirst();
    mBusy = true;
    mWanted = true;
    mWatcher.setFuture(QtConcurrent::run(work, mCurrent));
    mCurrent.data.clear(); // the worker has it, and frees it when it is done
}

void MediaWorker::onFinished()
{
    int ms = mWatcher.result();
    MediaJob job = mCurrent;
    bool wanted = mWanted;
    mBusy = false;
    next(); // it doesn't have to wait for what is done with this one
    if (wanted) emit done(job.kind, job.mxcUrl, job.target, ms >= 0, ms);
}
