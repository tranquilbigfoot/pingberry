#include "ChatBackground.hpp"
#include "AppId.hpp"
#include "ChatThemes.hpp"
#include "PhotoFile.hpp"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QtConcurrentRun>
#include <QUrl>
#include <bb/cascades/Application>
#include <bb/cascades/Color>
#include <bb/cascades/ThemeSupport>

// Enough for every BB10 screen; the Passport's is 1440 x 1440
static const int MAX_SHORT_SIDE = 1080;

// Only the middle of a panorama would be visible anyway
static const double MAX_RATIO = 2.5;

static QString knownEmojiFont(const QString &name)
{
    return name == "twemoji" ? name : QString("noto");
}

ChatBackground::ChatBackground(QObject *parent)
    : QObject(parent)
    , mSettings(0)
    , mTheme(0)
    , mModern(false)
    , mBrightness(0.5)
    , mDiscard(false)
{
    connect(&mWorker, SIGNAL(finished()), this, SLOT(onPhotoReady()));
    openStorage(AccountFiles::current());
}

void ChatBackground::openStorage(const AccountFiles &files)
{
    delete mSettings;
    mSettings = new QSettings(APP_ID, files.backgroundSettings(), this);
    mPhotoDir = files.backgroundPhotos();

    mTheme = 0;
    QString theme = mSettings->value("theme").toString();
    for (int i = 0; i < CHAT_THEME_COUNT; i++) {
        if (theme == CHAT_THEMES[i].name) mTheme = i;
    }
    applyTheme();
    mModern = mSettings->value("messageStyle").toString() == "modern";
    mEmojiFont = knownEmojiFont(mSettings->value("emojiFont").toString());

    mChoice     = mSettings->value("choice").toString();
    mPhotoPath  = mSettings->value("photo").toString();
    mBrightness = mSettings->value("brightness", 0.5).toDouble();
    if (mChoice == "photo" && !QFile::exists(mPhotoPath))
        mChoice.clear();
}

QString ChatBackground::theme() const     { return CHAT_THEMES[mTheme].name; }
QString ChatBackground::accent() const    { return CHAT_THEMES[mTheme].accent; }
QString ChatBackground::metaLight() const { return CHAT_THEMES[mTheme].metaLight; }
QString ChatBackground::metaDark() const  { return CHAT_THEMES[mTheme].metaDark; }

QVariantList ChatBackground::themes() const
{
    QVariantList list;
    for (int i = 0; i < CHAT_THEME_COUNT; i++) {
        QVariantMap theme;
        theme["name"]   = QString(CHAT_THEMES[i].name);
        theme["accent"] = QString(CHAT_THEMES[i].accent);
        list.append(theme);
    }
    return list;
}

void ChatBackground::setTheme(const QString &name)
{
    for (int i = 0; i < CHAT_THEME_COUNT; i++) {
        if (name != CHAT_THEMES[i].name || i == mTheme) continue;
        mTheme = i;
        mSettings->setValue("theme", name);
        mSettings->sync();
        applyTheme();
        emit themeChanged();
        return;
    }
}

void ChatBackground::setModern(bool modern)
{
    if (modern == mModern) return;
    mModern = modern;
    mSettings->setValue("messageStyle", modern ? "modern" : "native");
    mSettings->sync();
    emit themeChanged();
}

void ChatBackground::setEmojiFont(const QString &name)
{
    if (knownEmojiFont(name) == mEmojiFont) return;
    mEmojiFont = knownEmojiFont(name);
    mSettings->setValue("emojiFont", mEmojiFont);
    mSettings->sync();
    emit emojiFontChanged();
}

void ChatBackground::applyTheme()
{
    // Changing it is slow, so not when it stays the same
    static int applied = -1;
    if (applied == mTheme) return;
    applied = mTheme;
    unsigned int rgb = accent().mid(1).toUInt(0, 16);
    bb::cascades::Application::instance()->themeSupport()->setPrimaryColor(
        bb::cascades::Color::fromARGB(0xFF000000 | rgb));
}

ChatBackground::~ChatBackground()
{
    mWorker.waitForFinished();
}

QString ChatBackground::photo() const
{
    return mChoice == "photo" ? "file://" + mPhotoPath : QString();
}

void ChatBackground::setColor(const QString &name)
{
    mDiscard = true;
    apply(name, QString(), 0.5);
}

void ChatBackground::reset()
{
    mDiscard = true;
    apply(QString(), QString(), 0.5);
}

void ChatBackground::reload()
{
    mDiscard = true; // a photo that is being prepared was for the other account
    QString emojiFont = mEmojiFont;
    openStorage(AccountFiles::current());
    emit changed();
    emit themeChanged();
    if (mEmojiFont != emojiFont) emit emojiFontChanged(); // every text changes with it
}

void ChatBackground::setPhoto(const QString &filePath)
{
    if (mWorker.isRunning()) return;
    QString source = filePath;
    if (source.startsWith("file://")) source = source.mid(7);

    // A new name each time, so the UI doesn't show the previous photo from its cache
    QDir().mkpath(mPhotoDir);
    QString target = mPhotoDir + "/photo_" +
                     QString::number(QDateTime::currentMSecsSinceEpoch()) + ".jpg";
    mDiscard = false;
    mWorker.setFuture(QtConcurrent::run(PhotoFile::prepare, source, target, MAX_SHORT_SIDE, MAX_RATIO));
    emit busyChanged();
}

void ChatBackground::onPhotoReady()
{
    QVariantMap result = mWorker.result();
    emit busyChanged();
    if (mDiscard) {
        QFile::remove(result["path"].toString());
        return;
    }
    if (result.isEmpty()) {
        emit failed(tr("This photo could not be used. Please try another one."));
        return;
    }
    apply("photo", result["path"].toString(), result["brightness"].toDouble());
}

void ChatBackground::apply(const QString &choice, const QString &photoPath, double brightness)
{
    QString oldPhoto = mPhotoPath;
    mChoice     = choice;
    mPhotoPath  = photoPath;
    mBrightness = brightness;
    mSettings->setValue("choice", mChoice);
    mSettings->setValue("photo", mPhotoPath);
    mSettings->setValue("brightness", mBrightness);
    mSettings->sync();
    emit changed();

    if (!oldPhoto.isEmpty() && oldPhoto != mPhotoPath)
        QFile::remove(oldPhoto);
}
