#ifndef PHOTOFILE_HPP
#define PHOTOFILE_HPP

#include <QString>
#include <QVariantMap>

namespace PhotoFile
{
    // Save a smaller, upright copy of a photo as JPEG, without what the camera wrote into
    // it, such as the place. The shorter side has at most maxShortSide pixels. Of a photo
    // that is longer than maxRatio times its width, or the other way around, only the
    // middle is kept; 1 makes it square.
    // Takes a while, so run it in a background thread. Returns path and brightness, or
    // nothing if it failed.
    QVariantMap prepare(const QString &source, const QString &target, int maxShortSide,
                        double maxRatio);
}

#endif
