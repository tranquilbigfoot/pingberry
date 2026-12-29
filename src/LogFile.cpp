#include "LogFile.hpp"

#include <QDir>
#include <QFile>
#include <QMutex>
#include <QMutexLocker>
#include <cstdio>
#include <time.h>
#include <sys/time.h>
#include <unistd.h>

static const long MAX_SIZE = 256 * 1024; // of each of the two files

// Never deleted: other threads may still write while the app closes
static QMutex *sMutex = 0;
static FILE *sFile = 0;
static long sSize = 0;
static QtMsgHandler sBefore = 0;

static QString sName = "pingberry.log";

static QString path()    { return QDir::homePath() + "/" + sName; }
static QString oldPath() { return path() + ".1"; }
static QString versionPath() { return path() + ".version"; }

// The mutex is locked for these two
static void openFile()
{
    sFile = fopen(QFile::encodeName(path()).constData(), "a");
    sSize = sFile ? (long)QFile(path()).size() : 0;
}

static void writeLine(const QByteArray &line)
{
    if (!sFile) return;
    timeval now;
    gettimeofday(&now, 0);
    time_t seconds = now.tv_sec;
    tm local;
    localtime_r(&seconds, &local);
    char stamp[32];
    strftime(stamp, sizeof stamp, "%Y-%m-%d %H:%M:%S", &local);
    int written = fprintf(sFile, "%s.%03d %s\n", stamp, int(now.tv_usec / 1000), line.constData());
    fflush(sFile);
    if (written > 0) sSize += written;
    if (sSize < MAX_SIZE) return;
    fclose(sFile);
    QFile::remove(oldPath());
    QFile::rename(path(), oldPath());
    openFile();
}

static void onMessage(QtMsgType type, const char *text)
{
    {
        QMutexLocker lock(sMutex);
        writeLine((type == QtDebugMsg ? "" : type == QtWarningMsg ? "Warning: " : "Error: ") + QByteArray(text));
    }
    if (sBefore) sBefore(type, text);
    else fprintf(stderr, "%s\n", text);
}

static void keepOnlyFrom(const QByteArray &version)
{
    QFile file(versionPath());
    if (file.open(QIODevice::ReadOnly) && file.readAll() == version) return;
    file.close();
    QFile::remove(oldPath());
    QFile::remove(path());
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) file.write(version);
}

void LogFile::start(const QString &version, const QString &name)
{
    if (sMutex) return;
    sName = name;
    sMutex = new QMutex;
    {
        QMutexLocker lock(sMutex);
        keepOnlyFrom(version.toUtf8());
        openFile();
    }
    sBefore = qInstallMsgHandler(onMessage);
}

void LogFile::write(const QString &line)
{
    if (!sMutex) return;
    QMutexLocker lock(sMutex);
    writeLine(line.toUtf8());
}

QByteArray LogFile::read()
{
    if (!sMutex) return QByteArray();
    QMutexLocker lock(sMutex);
    QByteArray all;
    QFile before(oldPath()), now(path());
    if (before.open(QIODevice::ReadOnly)) all += before.readAll();
    if (now.open(QIODevice::ReadOnly))    all += now.readAll();
    return all;
}

QByteArray LogFile::readOther(const QString &name)
{
    QByteArray all;
    QFile before(QDir::homePath() + "/" + name + ".1"), now(QDir::homePath() + "/" + name);
    if (before.open(QIODevice::ReadOnly)) all += before.readAll();
    if (now.open(QIODevice::ReadOnly))    all += now.readAll();
    return all;
}

void LogFile::clear()
{
    if (!sMutex) return;
    QMutexLocker lock(sMutex);
    if (sFile) fclose(sFile);
    QFile::remove(oldPath());
    QFile::remove(path());
    openFile();
}
