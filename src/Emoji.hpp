#ifndef EMOJI_HPP
#define EMOJI_HPP

#include <QHash>
#include <QList>
#include <QPair>
#include <QObject>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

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

    // Text as our fonts can draw it, only for showing. In an emoji made of several joined by
    // U+200D, such as the nodding face (face, joiner, up-down arrow), the fonts have the sequence
    // without U+FE0F, but apps send it with: the phone then draws the parts one by one.
    Q_INVOKABLE QString joined(const QString &text) const;
    // The opposite, for sending: joined emoji written as the list has them, with U+FE0F, as other
    // apps expect. Emoji that are not in the list stay as they are.
    Q_INVOKABLE QString qualified(const QString &text);

    // Backspace takes one code point off the end of a joined emoji and leaves its parts, such as
    // a face and a cloud. Given the text before and after a deletion, this gives the text with
    // the whole emoji gone and where the cursor goes: a map with "text" and "cursor", or an
    // empty one when the deletion was not the end of a joined emoji.
    Q_INVOKABLE QVariantMap wholeRemoved(const QString &before, const QString &after) const;

    // Emoji made of several, such as the nodding face, are split into their parts by the phone's
    // text drawing, so they are shown as pictures (Twemoji, in assets/emoji/pictures/). This
    // cuts the text into pieces for that: maps with "text", or with "picture", which is the
    // path of an image. Empty if there is nothing to show as a picture.
    Q_INVOKABLE QVariantList pieces(const QString &text);
    // The picture of one emoji, empty if there is none
    Q_INVOKABLE QString picture(const QString &key);

private:
    void load();
    QString pictureOf(const QString &sequence);
    QHash<QString, QString> mPictures; // sequence -> path, or empty if there is none
    QHash<QString, QString> mForms; // the emoji in the list, by the same without U+FE0F
    QList<QPair<QString, QString> > mJoinedForms; // joined ones that have U+FE0F, as "without, with", longest first
};

#endif
