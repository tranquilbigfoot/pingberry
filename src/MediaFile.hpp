#ifndef MEDIAFILE_HPP
#define MEDIAFILE_HPP

#include <QByteArray>
#include <QString>
#include <QVariantMap>

// Work on downloaded photos and files. Everything here can run in any thread, and only
// writes whole files: beside the final name first, as "<name>.part", and then renamed.
namespace MediaFile
{
    void aes256CtrCrypt(const QByteArray &key, const QByteArray &iv, const QByteArray &input, QByteArray &output);
    QByteArray sha256Hash(const QByteArray &data);

    bool publishPart(const QString &part, const QString &path);
    bool saveWhole(const QString &path, const QByteArray &data);
    // fileInfo is the "file" object of an encrypted attachment, or empty for one that isn't
    bool saveDownload(const QVariantMap &fileInfo, const QByteArray &data, const QString &path);

    // A picture of someone as a small circle with clear corners, as PNG
    bool makeRound(const QString &source, const QString &target);
    // A smaller, upright copy of a photo, for a box that is side pixels wide and not higher.
    // Of very long photos only the middle, which is all that such a box shows. False if the
    // photo is best shown as it is: small, animated, or not readable.
    bool makePreview(const QString &source, const QString &target, int side);

    // How the camera was held, 1 to 8. 1 is upright.
    int exifOrientation(const QString &path);
}

#endif
