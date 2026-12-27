#include <bb/cascades/Application>
#include <QLocale>
#include <QTranslator>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QSslSocket>
#include "MatrixClient.hpp"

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

Q_DECL_EXPORT int main(int argc, char **argv)
{
    Application app(argc, argv);

    setUpCertificateChecking();

    MatrixClient client;
    return Application::exec();
}
