#include "Setup.hpp"

#include <bb/system/LocaleHandler>
#include <bb/system/LocaleType>
#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QLocale>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QSslSocket>
#include <QStringList>
#include <QTranslator>

// Check every server's certificate, against the root certificates shipped with
// the app: BB10's own list is too old for many of today's servers.
void Setup::certificates()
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
void Setup::translation(QTranslator &translator, const QString &wanted)
{
    const QString dir = QDir::currentPath() + "/app/native/assets/translations";
    // QLocale::system() is the phone's region, for dates and numbers, which is a setting of its own
    QString locale = bb::system::LocaleHandler(bb::system::LocaleType::Messages).locale().name(); // e.g. "es_MX"
    if (!wanted.isEmpty()) locale = wanted;
    const QString language = locale.section('_', 0, 0);  // e.g. "es"

    QStringList candidates;
    candidates << locale << language;
    if (language == "es") candidates << "es_MX";
    if (language == "pt") candidates << "pt_BR";

    for (int i = 0; i < candidates.size(); i++) {
        if (translator.load("MatrixClient_" + candidates.at(i), dir)) {
            QCoreApplication::installTranslator(&translator);
            return;
        }
    }
}
