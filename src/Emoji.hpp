#ifndef EMOJI_HPP
#define EMOJI_HPP

#include <QHash>
#include <QObject>
#include <QStringList>

// The emoji to choose from. EmojiStyle.qml and EmojiTwemoji.qml have the fonts
// that show them, and tools/make-emoji.js makes the files for both.
class Emoji : public QObject
{
    Q_OBJECT

public:
    explicit Emoji(QObject *parent = 0);

    // The emoji in a group of Unicode's list, such as "Food & Drink", that a font can show.
    // font is as for ChatBackground::emojiFont().
    Q_INVOKABLE QStringList group(const QString &name, const QString &font);

    // A reaction in the form that is in the list, only for showing it. Other apps leave out U+FE0F,
    // which asks for a picture instead of text, or put it after emoji that don't need it. The
    // phone shows its own old emoji then, as our fonts don't have that combination.
    Q_INVOKABLE QString shown(const QString &key);

private:
    QHash<QString, QString> mForms; // the emoji in the list, by the same without U+FE0F
};

#endif
