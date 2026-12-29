#include <bb/cascades/Application>
#include <bb/PackageInfo>
#include <bb/system/LocaleHandler>
#include <bb/system/LocaleType>
#include <QLocale>
#include <QTranslator>
#include <QTextCodec>
#include <QStringList>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QSslSocket>
#include "KeyStore.hpp"
#include "LogFile.hpp"
#include "MatrixClient.hpp"
#include "Driver.hpp" // empty in builds for the phone

using namespace bb::cascades;

// Check every server's certificate, against the root certificates shipped with
// the app: BB10's own list is too old for many of today's servers.
static void setUpCertificateChecking()
{
    QSslConfiguration sslConfig = QSslConfiguration::defaultConfiguration();
    sslConfig.setPeerVerifyMode(QSslSocket::VerifyPeer);

    QList<QSslCertificate> roots;
    QFile file(QDir::currentPath() + "/app/native/assets/ca/cacert.pem");
    if (file.open(QIODevice::ReadOnly))
        roots = QSslCertificate::fromDevice(&file, QSsl::Pem);
    if (!roots.isEmpty())
        sslConfig.setCaCertificates(roots);
    else
        qWarning() << "Could not load root certificates, using the system's:" << file.fileName();

    QSslConfiguration::setDefaultConfiguration(sslConfig);
}

// Load the translation for the phone's language, if the app has one. Tries the
// exact locale (es_MX), then the language alone (de), then the regional file
// shipped for that language (es -> es_MX, pt -> pt_BR). Without a match the
// app stays in its source language, English. The phone's language is changed
// in its Settings; the app picks up the new language when it next starts.
static void setUpTranslation(Application &app, QTranslator &translator)
{
    const QString dir = QDir::currentPath() + "/app/native/assets/translations";
    // QLocale::system() is the phone's region, for dates and numbers, which is a setting of its own
    QString locale = bb::system::LocaleHandler(bb::system::LocaleType::Messages).locale().name(); // e.g. "es_MX"
#if defined(PINGBERRY_DRIVER) && !defined(__arm__)
    if (!driverLanguage().isEmpty()) locale = driverLanguage();
#endif
    const QString language = locale.section('_', 0, 0);  // e.g. "es"

    QStringList candidates;
    candidates << locale << language;
    if (language == "es") candidates << "es_MX";
    if (language == "pt") candidates << "pt_BR";

    for (int i = 0; i < candidates.size(); i++) {
        if (translator.load("MatrixClient_" + candidates.at(i), dir)) {
            app.installTranslator(&translator);
            return;
        }
    }
}

Q_DECL_EXPORT int main(int argc, char **argv)
{
    Application app(argc, argv);

    LogFile::start(bb::PackageInfo().version());
    LogFile::write("---- Pingberry " + bb::PackageInfo().version() + " started");

    KeyStore::prepare(); // while everything else starts
    setUpCertificateChecking();

    // Source strings in C++ tr() calls are UTF-8
    QTextCodec::setCodecForTr(QTextCodec::codecForName("UTF-8"));

    QTranslator translator;
    setUpTranslation(app, translator);

    MatrixClient client;
    int result = Application::exec();
    // Without this line, it crashed or the phone ended it
    LogFile::write("---- Pingberry closes");
    return result;
}
