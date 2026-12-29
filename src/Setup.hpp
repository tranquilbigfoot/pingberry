#ifndef SETUP_HPP
#define SETUP_HPP

#include <QString>

class QTranslator;

// What the app and the background program need before anything else
namespace Setup
{
    // Check every server's certificate, against the root certificates shipped with the app
    void certificates();
    // The phone's language, or another one if given
    void translation(QTranslator &translator, const QString &language = QString());
}

#endif
