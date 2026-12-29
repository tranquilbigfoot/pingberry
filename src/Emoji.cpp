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

QString Emoji::shown(const QString &key)
{
    if (mForms.isEmpty()) {
        QFile file(QDir::currentPath() + "/app/native/assets/emoji/list.txt");
        if (!file.open(QIODevice::ReadOnly)) return key;
        while (!file.atEnd()) {
            const QString line = QString::fromUtf8(file.readLine()).trimmed();
            if (!line.isEmpty() && !line.startsWith("# ")) mForms.insert(QString(line).remove(QChar(0xFE0F)), line);
        }
    }
    const QString plain = QString(key).remove(QChar(0xFE0F));
    if (mForms.contains(plain)) return mForms.value(plain);

    // Skin tones are not in the list. They say themselves that it is a picture.
    QString result = key;
    for (int tone = 0xDFFB; tone <= 0xDFFF; tone++) {
        const QString color = QString(QChar(0xD83C)) + QChar(tone);
        result.replace(color + QChar(0xFE0F), color);
        result.replace(QChar(0xFE0F) + color, color);
    }
    return result;
}
