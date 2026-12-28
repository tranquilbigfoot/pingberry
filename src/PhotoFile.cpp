#include "PhotoFile.hpp"
#include "MediaFile.hpp"
#include "PhotoScaler.hpp"

#include <string.h>

#include <QDebug>
#include <QFile>
#include <QUrl>
#include <bb/ImageData>
#include <bb/utility/ImageConverter>

QVariantMap PhotoFile::prepare(const QString &source, const QString &target, int maxShortSide,
                               double maxRatio)
{
    bb::ImageData image = bb::utility::ImageConverter::decode(QUrl::fromLocalFile(source),
                                                              bb::PixelFormat::RGBX);
    if (!image.isValid()) {
        qWarning() << "PhotoFile: could not decode" << source;
        return QVariantMap();
    }

    int width = image.width(), height = image.height();
    const unsigned char *pixels = image.constPixels();
    int maxLong = qMax(1, (int)(maxRatio * qMin(width, height)));
    if (width > maxLong) {
        pixels += (width - maxLong) / 2 * 4;
        width = maxLong;
    } else if (height > maxLong) {
        pixels += (height - maxLong) / 2 * image.bytesPerLine();
        height = maxLong;
    }

    PhotoScaler::Result result;
    // bytesPerLine still describes the full rows, so cropping needs nothing else
    if (!PhotoScaler::prepare(pixels, width, height, image.bytesPerLine(),
                              MediaFile::exifOrientation(source), maxShortSide, result))
        return QVariantMap();
    image = bb::ImageData(); // free the full-size photo

    bb::ImageData scaled(bb::PixelFormat::RGBX, result.width, result.height);
    if (!scaled.isValid()) return QVariantMap();
    for (int y = 0; y < result.height; y++)
        memcpy(scaled.pixels() + y * scaled.bytesPerLine(),
               &result.pixels[(size_t)y * result.width * 4], result.width * 4);

    if (!bb::utility::ImageConverter::encode(QUrl::fromLocalFile(target), scaled, 85)) {
        qWarning() << "PhotoFile: could not save" << target;
        QFile::remove(target);
        return QVariantMap();
    }

    QVariantMap map;
    map["path"]       = target;
    map["brightness"] = result.brightness;
    return map;
}
