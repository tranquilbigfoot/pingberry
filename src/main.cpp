#include <bb/cascades/Application>
#include <bb/PackageInfo>
#include <QTranslator>
#include <QTextCodec>
#include "KeyStore.hpp"
#include "LogFile.hpp"
#include "MatrixClient.hpp"
#include "Setup.hpp"
#include "Tls.hpp"
#include <QDateTime>
#include "Turn.hpp"
#include "Driver.hpp" // empty in builds for the phone

using namespace bb::cascades;

Q_DECL_EXPORT int main(int argc, char **argv)
{
    Application app(argc, argv);

    LogFile::start(bb::PackageInfo().version());
    LogFile::write("---- Pingberry " + bb::PackageInfo().version() + " started");
    // From start/start.c until here: loading the libraries and connecting to the system
    const qint64 began = qgetenv("PINGBERRY_BEGAN").toLongLong();
    if (began > 0) LogFile::write("Timing: loaded in " + QString::number(QDateTime::currentMSecsSinceEpoch() - began) + " ms");

    // Before anything is read: the background program may have the accounts open
    if (Turn::waitFor(30000) == Turn::Taken) {
        LogFile::write("---- Pingberry closes, as the accounts are still in use");
        return 1;
    }
    Tls::prepare();
    KeyStore::prepare(); // while everything else starts
    Setup::certificates();

    // Source strings in C++ tr() calls are UTF-8
    QTextCodec::setCodecForTr(QTextCodec::codecForName("UTF-8"));

    QTranslator translator;
    QString language;
#if defined(PINGBERRY_DRIVER) && !defined(__arm__)
    language = driverLanguage();
#endif
    Setup::translation(translator, language);

    MatrixClient client;
    int result = Application::exec();
    // Without this line, it crashed or the phone ended it
    LogFile::write("---- Pingberry closes");
    return result;
}
