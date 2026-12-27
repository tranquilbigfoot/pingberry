#ifndef CHATBACKGROUND_HPP
#define CHATBACKGROUND_HPP

#include <QFutureWatcher>
#include <QObject>
#include <QSettings>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include "AccountFiles.hpp"

// What is shown behind the messages, in every chat: the theme's own colour, one
// of the colours defined in main.qml, or a photo. Also the colour of our bubbles,
// the buttons and the tabs. Both are chosen per account.
class ChatBackground : public QObject
{
    Q_OBJECT
    // Name of a colour in main.qml, "photo", or empty for the default
    Q_PROPERTY(QString choice READ choice NOTIFY changed)
    // file:// URL of our copy of the photo, empty unless choice is "photo"
    Q_PROPERTY(QString photo READ photo NOTIFY changed)
    // Average brightness of the photo, 0 to 1, for deciding how much to dim it
    Q_PROPERTY(double brightness READ brightness NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    // One of themes(). Its images are in assets/images/themes.
    Q_PROPERTY(QString theme READ theme NOTIFY themeChanged)
    Q_PROPERTY(QString accent READ accent NOTIFY themeChanged)
    // For small text in our own bubbles, on bright and dark
    Q_PROPERTY(QString metaLight READ metaLight NOTIFY themeChanged)
    Q_PROPERTY(QString metaDark READ metaDark NOTIFY themeChanged)
    // Messages in bubbles, instead of on cards (the Native style)
    Q_PROPERTY(bool modern READ modern NOTIFY themeChanged)
    // How emoji look: "noto" (Google) or "twemoji"
    Q_PROPERTY(QString emojiFont READ emojiFont NOTIFY emojiFontChanged)

public:
    explicit ChatBackground(QObject *parent = 0);
    virtual ~ChatBackground();

    QString choice() const    { return mChoice; }
    QString photo() const;
    double brightness() const { return mBrightness; }
    bool busy() const         { return mWorker.isRunning(); }
    QString theme() const;
    QString accent() const;
    QString metaLight() const;
    QString metaDark() const;
    bool modern() const       { return mModern; }
    QString emojiFont() const { return mEmojiFont; }
    // name and accent of each
    Q_INVOKABLE QVariantList themes() const;

public slots:
    void setColor(const QString &name);
    void setTheme(const QString &name);
    void setModern(bool modern);
    void setEmojiFont(const QString &name);
    void setPhoto(const QString &filePath);
    // Back to the default
    void reset();
    // Another account is in use now
    void reload();

signals:
    void changed();
    void busyChanged();
    void themeChanged();
    void emojiFontChanged();
    void failed(const QString &message);

private slots:
    void onPhotoReady();

private:
    // Use the files of this account
    void openStorage(const AccountFiles &files);
    void apply(const QString &choice, const QString &photoPath, double brightness);

    QSettings *mSettings;   // of the account in use, see AccountFiles
    // Tell Cascades, for the parts that it draws itself
    void applyTheme();

    int mTheme;             // in CHAT_THEMES
    bool mModern;
    QString mEmojiFont;
    QString mPhotoDir;
    QString mChoice;
    QString mPhotoPath;
    double mBrightness;
    bool mDiscard;  // something else was chosen while a photo was being prepared
    QFutureWatcher<QVariantMap> mWorker;
};

#endif
