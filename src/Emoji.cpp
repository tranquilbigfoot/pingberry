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
