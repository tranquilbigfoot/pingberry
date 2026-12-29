#include <QTextCodec>
#include <QTranslator>
#include <bb/Application>
#include <bb/PackageInfo>
#include "LogFile.hpp"
#include "Service.hpp"
#include "Setup.hpp"
#include "Tls.hpp"

// The background program, see Service. The app starts it, and BB10 keeps it running.
int main(int argc, char **argv)
{
    // It connects to the system's navigator, which ends us if that takes more than 6 seconds
    bb::Application app(argc, argv);
    LogFile::start(bb::PackageInfo().version(), "pingberry-service.log");
    LogFile::write("---- The background program of Pingberry " + bb::PackageInfo().version() + " started");
    Tls::prepare();
    Setup::certificates();
    QTextCodec::setCodecForTr(QTextCodec::codecForName("UTF-8"));
    QTranslator translator;
    Setup::translation(translator);
    Service service;
    int result = bb::Application::exec();
    LogFile::write("---- The background program closes");
    return result;
}
