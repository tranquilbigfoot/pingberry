#include "Emoji.hpp"

#include <QDir>
#include <QFile>

Emoji::Emoji(QObject *parent)
    : QObject(parent)
{
    // Builds 50 and 51 kept pictures here
    foreach (const QString &name, QStringList() << "emoji17" << "emoji17-rgba") {
        QDir old(QDir::homePath() + "/" + name);
        if (!old.exists()) continue;
        foreach (const QString &file, old.entryList(QDir::Files))
            old.remove(file);
        QDir::home().rmdir(name);
    }
}

QStringList Emoji::group(const QString &name, const QString &font)
{
    QStringList result;
    QString list = font == "twemoji" ? font : QString("list");
    QFile file(QDir::currentPath() + "/app/native/assets/emoji/" + list + ".txt");
    if (!file.open(QIODevice::ReadOnly)) return result;
    bool inGroup = false;
    while (!file.atEnd()) {
        QString line = QString::fromUtf8(file.readLine()).trimmed();
        // "#" is also the start of the keycap emoji
        if (line.startsWith("# ")) inGroup = line.mid(2) == name;
        else if (inGroup && !line.isEmpty()) result << line;
    }
    return result;
}

QString Emoji::joined(const QString &text) const
{
    const QChar joiner(0x200D), selector(0xFE0F);
    if (!text.contains(joiner) || !text.contains(selector)) return text;
    QString result;
    result.reserve(text.size());
    for (int i = 0; i < text.size(); i++) {
        if (text.at(i) == selector) {
            // Right before a joiner, or after what a joiner has just joined, such as "joiner, arrow"
            // or "joiner, surrogate pair"
            bool beforeJoiner = i + 1 < text.size() && text.at(i + 1) == joiner;
            int last = result.size() - 1;
            int start = last > 0 && result.at(last).isLowSurrogate() ? last - 1 : last;
            bool afterJoiner = start > 0 && result.at(start - 1) == joiner;
            if (beforeJoiner || afterJoiner) continue;
        }
        result += text.at(i);
    }
    return result;
}

static bool longerPlain(const QPair<QString, QString> &a, const QPair<QString, QString> &b)
{
    return a.first.size() > b.first.size();
}

void Emoji::load()
{
    if (!mForms.isEmpty()) return;
    QFile file(QDir::currentPath() + "/app/native/assets/emoji/list.txt");
    if (!file.open(QIODevice::ReadOnly)) return;
    while (!file.atEnd()) {
        const QString line = QString::fromUtf8(file.readLine()).trimmed();
        if (line.isEmpty() || line.startsWith("# ")) continue;
        const QString plain = QString(line).remove(QChar(0xFE0F));
        mForms.insert(plain, line);
        if (plain != line && line.contains(QChar(0x200D)))
            mJoinedForms << qMakePair(plain, line);
    }
    qSort(mJoinedForms.begin(), mJoinedForms.end(), longerPlain);
}

QString Emoji::qualified(const QString &text)
{
    if (!text.contains(QChar(0x200D))) return text;
    load();
    QString result = text;
    for (int i = 0; i < mJoinedForms.size(); i++) {
        const QString &plain = mJoinedForms.at(i).first;
        const QString &full = mJoinedForms.at(i).second;
        int at = 0;
        while ((at = result.indexOf(plain, at)) >= 0) {
            const int end = at + plain.size();
            // Not where it is already written in full, or is the start of a longer one
            if (end < result.size() && result.at(end) == QChar(0xFE0F)) {
                at = end;
                continue;
            }
            result.replace(at, plain.size(), full);
            at += full.size();
        }
    }
    return result;
}

QVariantMap Emoji::wholeRemoved(const QString &before, const QString &after) const
{
    QVariantMap none;
    const int gone = before.size() - after.size();
    if (gone < 1 || gone > 2 || !before.contains(QChar(0x200D))) return none;
    int p = 0;
    while (p < after.size() && after.at(p) == before.at(p)) p++;
    if (after.mid(p) != before.mid(p + gone)) return none;
    // Walk the emoji of the text: a base, its selector or skin tone, and what a joiner adds
    int i = 0;
    while (i < before.size()) {
        const int start = i;
        bool joinedOne = false;
        for (;;) {
            if (i < before.size() && before.at(i).isHighSurrogate() && i + 1 < before.size()) i += 2;
            else if (i < before.size()) i++;
            while (i < before.size()) {
                const ushort c = before.at(i).unicode();
                if (c == 0xFE0F) i++;
                else if (c == 0xD83C && i + 1 < before.size() && before.at(i + 1).unicode() >= 0xDFFB
                         && before.at(i + 1).unicode() <= 0xDFFF) i += 2;
                else break;
            }
            if (i < before.size() && before.at(i) == QChar(0x200D)) {
                i++;
                joinedOne = true;
                continue;
            }
            break;
        }
        // The deletion was the tail of this one, and it is not all of it
        if (joinedOne && p + gone == i && p > start) {
            QVariantMap result;
            result.insert("text", before.left(start) + before.mid(i));
            result.insert("cursor", start);
            return result;
        }
        if (i > p) break;
    }
    return none;
}

static QString hexName(const QString &sequence)
{
    QStringList parts;
    for (int i = 0; i < sequence.size(); i++) {
        uint code = sequence.at(i).unicode();
        if (QChar::isHighSurrogate(code) && i + 1 < sequence.size()) {
            code = QChar::surrogateToUcs4(sequence.at(i), sequence.at(i + 1));
            i++;
        }
        parts << QString::number(code, 16);
    }
    return parts.join("-");
}

// Twemoji names its files after the emoji in full, with U+FE0F where Unicode has it
QString Emoji::pictureOf(const QString &sequence)
{
    if (mPictures.contains(sequence)) return mPictures.value(sequence);
    QStringList tries;
    tries << sequence << qualified(QString(sequence).remove(QChar(0xFE0F))) << QString(sequence).remove(QChar(0xFE0F));
    QString found;
    foreach (const QString &form, tries) {
        const QString name = hexName(form) + ".png";
        if (QFile::exists(QDir::currentPath() + "/app/native/assets/emoji/pictures/" + name)) {
            found = "asset:///emoji/pictures/" + name;
            break;
        }
    }
    mPictures.insert(sequence, found);
    return found;
}

QString Emoji::picture(const QString &key)
{
    return key.contains(QChar(0x200D)) ? pictureOf(key) : QString();
}

// What can follow the first character of an emoji: U+FE0F and the skin tones (U+1F3FB to U+1F3FF)
static int modifierLength(const QString &text, int at)
{
    if (at >= text.size()) return 0;
    if (text.at(at) == QChar(0xFE0F)) return 1;
    if (at + 1 < text.size() && text.at(at).unicode() == 0xD83C && text.at(at + 1).unicode() >= 0xDFFB &&
        text.at(at + 1).unicode() <= 0xDFFF) return 2;
    return 0;
}

// One emoji, of the length that it has in the text: a character (or two, as a surrogate pair)
// and what goes with it. 0 if it isn't one.
static int unitLength(const QString &text, int at)
{
    if (at >= text.size()) return 0;
    const ushort first = text.at(at).unicode();
    int length = 1;
    if (QChar::isHighSurrogate(first)) {
        if (at + 1 >= text.size()) return 0;
        length = 2;
    } else if (first < 0xA9 || first == 0x200D || first == 0xFE0F) {
        return 0; // letters, digits, space and the joiner itself
    }
    int extra;
    while ((extra = modifierLength(text, at + length)) > 0) length += extra;
    return length;
}

QVariantList Emoji::pieces(const QString &text)
{
    QVariantList result;
    if (!text.contains(QChar(0x200D))) return result;
    QString plain;
    bool any = false;
    int i = 0;
    while (i < text.size()) {
        int length = unitLength(text, i);
        int end = i + length;
        bool joined = false;
        // Each joiner with an emoji after it belongs to the same one
        while (length > 0 && end < text.size() && text.at(end) == QChar(0x200D)) {
            const int next = unitLength(text, end + 1);
            if (next == 0) break;
            end += 1 + next;
            joined = true;
        }
        const QString sequence = text.mid(i, end - i);
        const QString file = joined ? pictureOf(sequence) : QString();
        if (!file.isEmpty()) {
            if (!plain.isEmpty()) {
                QVariantMap piece;
                piece["text"] = plain;
                result << piece;
                plain.clear();
            }
            QVariantMap piece;
            piece["picture"] = file;
            result << piece;
            any = true;
            i = end;
        } else {
            const int step = length > 0 ? length : 1; // a whole emoji, not half of a surrogate pair
            plain += text.mid(i, step);
            i += step;
        }
    }
    if (!any) return QVariantList();
    if (!plain.isEmpty()) {
        QVariantMap piece;
        piece["text"] = plain;
        result << piece;
    }
    return result;
}

QString Emoji::shown(const QString &key)
{
    load();
    const QString plain = QString(key).remove(QChar(0xFE0F));
    if (mForms.contains(plain)) return joined(mForms.value(plain));

    // Skin tones are not in the list. They say themselves that it is a picture.
    QString result = key;
    for (int tone = 0xDFFB; tone <= 0xDFFF; tone++) {
        const QString color = QString(QChar(0xD83C)) + QChar(tone);
        result.replace(color + QChar(0xFE0F), color);
        result.replace(QChar(0xFE0F) + color, color);
    }
    return joined(result);
}
