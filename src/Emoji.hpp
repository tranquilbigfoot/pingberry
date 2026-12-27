#ifndef EMOJI_HPP
#define EMOJI_HPP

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
};

#endif
