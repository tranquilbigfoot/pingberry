#include "AccountFiles.hpp"
#include "AppId.hpp"

#include <QDir>
#include <QFile>
#include <QRegExp>
#include <QSettings>
#include <QStringList>

static const char *COMPANY = APP_ID;
static const char *LIST    = "accounts";

AccountFiles::AccountFiles(int number)
    : mNumber(qMax(number, 1))
{
}

AccountFiles AccountFiles::current()
{
    return AccountFiles(QSettings(COMPANY, LIST).value("current", 1).toInt());
}

void AccountFiles::setCurrent(int number)
{
    QSettings(COMPANY, LIST).setValue("current", number);
}

QList<int> AccountFiles::numbers()
{
    QList<int> numbers;
    foreach (const QString &n, QSettings(COMPANY, LIST).value("numbers").toStringList()) {
        if (n.toInt() > 0) numbers << n.toInt();
    }
    if (numbers.isEmpty()) numbers << 1;
    return numbers;
}

static void saveNumbers(const QList<int> &numbers)
{
    QStringList list;
    foreach (int n, numbers)
        list << QString::number(n);
    QSettings(COMPANY, LIST).setValue("numbers", list);
}

QList<int> AccountFiles::loggedIn()
{
    QList<int> result;
    foreach (int n, numbers()) {
        if (!AccountFiles(n).userId().isEmpty()) result << n;
    }
    return result;
}

int AccountFiles::add()
{
    QSettings settings(COMPANY, LIST);
    QList<int> all = numbers();
    // Never the number of an earlier account, in case some of its files are left
    int number = settings.value("last", 1).toInt();
    foreach (int n, all)
        number = qMax(number, n);
    number++;
    settings.setValue("last", number);
    settings.sync();
    saveNumbers(all << number);
    return number;
}

static void removeFolder(const QString &path)
{
    QDir dir(path);
    foreach (const QString &file, dir.entryList(QDir::Files | QDir::Hidden))
        dir.remove(file);
    QDir().rmdir(path);
}

void AccountFiles::remove() const
{
    QList<int> all = numbers();
    all.removeAll(mNumber);
    saveNumbers(all);

    foreach (const QString &ending, QStringList() << "" << "-wal" << "-shm" << "-journal")
        QFile::remove(database() + ending);
    removeFolder(mediaCache());
    removeFolder(backgroundPhotos());
    foreach (const QString &name, QStringList() << sessionSettings() << backgroundSettings()) {
        QSettings settings(COMPANY, name);
        settings.clear();
        settings.sync();
        QFile::remove(settings.fileName());
    }
    QSettings(COMPANY, LIST).remove("hub_" + QString::number(mNumber));
    QSettings(COMPANY, LIST).remove("nohub_" + QString::number(mNumber));
}

QString AccountFiles::userId() const
{
    QSettings settings(COMPANY, sessionSettings());
    return settings.contains("accessToken") ? settings.value("userId").toString() : QString();
}

qint64 AccountFiles::hubAccount() const
{
    return QSettings(COMPANY, LIST).value("hub_" + QString::number(mNumber)).toLongLong();
}

void AccountFiles::setHubAccount(qint64 id) const
{
    QSettings(COMPANY, LIST).setValue("hub_" + QString::number(mNumber), id);
}

bool AccountFiles::hubExcluded() const
{
    return QSettings(COMPANY, LIST).value("nohub_" + QString::number(mNumber), false).toBool();
}

void AccountFiles::setHubExcluded(bool excluded) const
{
    QSettings(COMPANY, LIST).setValue("nohub_" + QString::number(mNumber), excluded);
}

QString AccountFiles::mark() const
{
    return "matrix-account-" + QString::number(mNumber);
}

int AccountFiles::findIn(const QString &text)
{
    QList<int> all = loggedIn();
    QRegExp mark("matrix-account-(\\d+)");
    if (mark.indexIn(text) >= 0 && all.contains(mark.cap(1).toInt()))
        return mark.cap(1).toInt();
    foreach (int n, all) {
        qint64 id = AccountFiles(n).hubAccount();
        if (id > 0 && QRegExp("(^|\\D)" + QString::number(id) + "(\\D|$)").indexIn(text) >= 0)
            return n;
    }
    return 0;
}

QString AccountFiles::name(const QString &base, const QString &ending) const
{
    return mNumber == 1 ? base + ending : base + "_" + QString::number(mNumber) + ending;
}

QString AccountFiles::database() const
{
    return QDir::homePath() + "/" + name("matrixclient", ".db");
}

QString AccountFiles::mediaCache() const
{
    return QDir::homePath() + "/" + name("media_cache");
}

QString AccountFiles::backgroundPhotos() const
{
    return QDir::homePath() + "/" + name("chat_background");
}

QString AccountFiles::sessionSettings() const
{
    return name("session");
}

QString AccountFiles::backgroundSettings() const
{
    return name("background");
}
