#include "PhotoFile.hpp"
#include "PhotoScaler.hpp"

#include <string.h>

#include <QDebug>
#include <QFile>
#include <QUrl>
#include <bb/ImageData>
#include <bb/utility/ImageConverter>
#include <libexif/exif-data.h>

static int exifOrientation(const QString &path)
{
    int orientation = 1;
    ExifData *exif = exif_data_new_from_file(QFile::encodeName(path).constData());
    if (!exif) return orientation;
    ExifEntry *entry = exif_data_get_entry(exif, EXIF_TAG_ORIENTATION);
    if (entry && entry->data && entry->size >= 2)
        orientation = exif_get_short(entry->data, exif_data_get_byte_order(exif));
    exif_data_unref(exif);
    return orientation;
}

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
                              exifOrientation(source), maxShortSide, result))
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
