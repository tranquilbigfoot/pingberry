#ifndef LOGFILE_HPP
#define LOGFILE_HPP

#include <QByteArray>
#include <QString>

// The debug log as a file in the app's own folder, so that it is still there after a crash,
// a freeze, or when the phone closed the app. Every line is handed to the system at once.
// What Qt, QML and qDebug() report goes there too. It must never get message text, keys or
// tokens. Can be used from every thread.
class LogFile
{
public:
    // After the Application was created, which has a message handler of its own
    // The log only has runs of one build: with another version than last time, it starts
    // anew. The same version installed again goes on with it.
    // The background program has one of its own, with another name.
    static void start(const QString &version, const QString &name = "pingberry.log");
    static void write(const QString &line);
    // Everything there is, the oldest first
    static QByteArray read();
    // That of the other program
    static QByteArray readOther(const QString &name);
    static void clear();
};

#endif
