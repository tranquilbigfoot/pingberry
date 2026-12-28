#include "MediaFile.hpp"

#include <QFile>
#include <QtGui/QImage>
#include <QtGui/QImageReader>
#include <QtGui/QTransform>
#include <libexif/exif-data.h>
#include <math.h>
#include <stdio.h> // ::rename
#include <string.h>
// libolm crypto primitives (exported from libolm for unit tests, but usable)
#include <olm/crypto.h>

// ---------------------------------------------------------------------------
// AES-256-CTR helpers built on libolm's AES-256-CBC.
// CTR mode: keystream = AES-ECB(counter_block), ciphertext = plaintext XOR keystream.
// We use CBC-encrypt with zero IV on a single 16-byte block == ECB encrypt.
// PKCS#7 padding appends a second block which we simply ignore.
// ---------------------------------------------------------------------------

void MediaFile::aes256CtrCrypt(const QByteArray &key, const QByteArray &iv,
                           const QByteArray &input, QByteArray &output)
{
    output = QByteArray(input.size(), 0);
    _olm_aes256_key aesKey;
    memcpy(aesKey.key, key.constData(), 32);

    // Counter block: iv (16 bytes), big-endian counter starting at 1.
    // Matrix spec uses the IV as the initial counter block, incrementing per block.
    unsigned char counter[16];
    memcpy(counter, iv.constData(), 16);

    for (int offset = 0; offset < input.size(); offset += 16) {
        // Encrypt counter block via CBC with zero IV (== ECB for one block)
        _olm_aes256_iv zeroIv;
        memset(zeroIv.iv, 0, 16);
        unsigned char encrypted[32]; // 16 data + 16 padding block
        _olm_crypto_aes_encrypt_cbc(&aesKey, &zeroIv, counter, 16, encrypted);

        int blockLen = qMin(16, input.size() - offset);
        for (int i = 0; i < blockLen; i++)
            output[offset + i] = input[offset + i] ^ encrypted[i];

        // Increment counter (big-endian, last byte fastest)
        for (int i = 15; i >= 0; i--) {
            if (++counter[i] != 0) break;
        }
    }
}

QByteArray MediaFile::sha256Hash(const QByteArray &data)
{
    QByteArray out(32, 0);
    _olm_crypto_sha256((const uint8_t*)data.constData(), data.size(),
                       (uint8_t*)out.data());
    return out;
}

// Accepts either alphabet. Qt 4 silently skips the URL-safe characters.
static QByteArray fromAnyBase64(const QString &b64)
{
    QByteArray in = b64.toLatin1();
    in.replace('-', '+').replace('_', '/');
    return QByteArray::fromBase64(in);
}

// Rename a finished temporary file into place. rename() replaces the target in
// one step; QFile::rename() refuses to. On failure the temporary file is removed.
bool MediaFile::publishPart(const QString &part, const QString &path)
{
    const bool ok = ::rename(QFile::encodeName(part).constData(),
                             QFile::encodeName(path).constData()) == 0;
    if (!ok)
        QFile::remove(part);
    return ok;
}

// Write a whole file beside its final name, then rename it into place. A kill
// or a full disk during the write leaves only the .part file, which is never
// mistaken for a finished download: openStorage() removes leftover .part files
// and clearableMedia() ignores them, so the download simply runs again.
bool MediaFile::saveWhole(const QString &path, const QByteArray &data)
{
    const QString part = path + ".part";
    QFile file(part);
    bool ok = file.open(QIODevice::WriteOnly | QIODevice::Truncate)
              && file.write(data) == data.size() && file.flush();
    file.close();
    ok = ok && publishPart(part, path);
    if (!ok)
        QFile::remove(part);
    return ok;
}

bool MediaFile::saveDownload(const QVariantMap &fileInfo, const QByteArray &data, const QString &path)
{
    if (fileInfo.isEmpty()) return saveWhole(path, data);

    QVariantMap keyObj = fileInfo["key"].toMap();
    QString b64Key = keyObj["k"].toString();
    QString b64Iv  = fileInfo["iv"].toString();
    QString b64Hash = fileInfo["hashes"].toMap()["sha256"].toString();

    if (b64Key.isEmpty() || b64Iv.isEmpty() || b64Hash.isEmpty())
        return false;

    QByteArray key = fromAnyBase64(b64Key);
    QByteArray iv  = fromAnyBase64(b64Iv);
    QByteArray expectedHash = fromAnyBase64(b64Hash);

    if (key.size() != 32 || iv.size() != 16)
        return false;

    // Verify ciphertext hash
    QByteArray actualHash = sha256Hash(data);
    if (actualHash != expectedHash)
        return false;

    // Decrypt
    QByteArray plaintext;
    aes256CtrCrypt(key, iv, data, plaintext);

    return saveWhole(path, plaintext);
}

static bool saveImage(const QImage &image, const char *format, const QString &path)
{
    const QString part = path + ".part";
    if (image.save(part, format, format[0] == 'J' ? 85 : -1) && MediaFile::publishPart(part, path)) return true;
    QFile::remove(part);
    return false;
}

bool MediaFile::makeRound(const QString &source, const QString &target)
{
    // Cascades can't cut a picture, so this makes one with clear corners
    const int SIZE = 72;
    QFile file(source);
    if (!file.open(QIODevice::ReadOnly)) return false;
    QImage face = QImage::fromData(file.readAll());
    if (face.isNull()) return false;
    face = face.scaled(SIZE, SIZE, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    face = face.copy((face.width() - SIZE) / 2, (face.height() - SIZE) / 2, SIZE, SIZE)
               .convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < SIZE; y++) {
        QRgb *line = reinterpret_cast<QRgb *>(face.scanLine(y));
        for (int x = 0; x < SIZE; x++) {
            double dx = x + 0.5 - SIZE / 2.0, dy = y + 0.5 - SIZE / 2.0;
            // Half clear at the edge, so that it looks smooth
            double cover = qBound(0.0, SIZE / 2.0 - sqrt(dx * dx + dy * dy) + 0.5, 1.0);
            line[x] = qRgba(qRed(line[x]), qGreen(line[x]), qBlue(line[x]), (int)(qAlpha(line[x]) * cover));
        }
    }
    return saveImage(face, "PNG", target);
}

int MediaFile::exifOrientation(const QString &path)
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

static QImage upright(const QImage &image, int orientation)
{
    if (orientation < 2 || orientation > 8) return image;
    // Some are mirrored too. That comes first here, and then the turn to the right.
    static const bool MIRRORED[] = { false, false, true, false, true, true, false, true, false };
    static const int TURN[]      = { 0, 0, 0, 180, 180, 270, 90, 90, 270 };
    QImage out = MIRRORED[orientation] ? image.mirrored(true, false) : image;
    int turn = TURN[orientation];
    return turn ? out.transformed(QTransform().rotate(turn)) : out;
}

bool MediaFile::makePreview(const QString &source, const QString &target, int side)
{
    QImageReader reader(source);
    QSize size = reader.size();
    const QByteArray format = reader.format();
    if (size.isEmpty() || format == "gif") return false;
    // Only JPEG can be read smaller than it is. Others would need too much memory here.
    if (format != "jpeg" && (qint64)size.width() * size.height() > 24000000) return false;
    int shorter = qMin(size.width(), size.height());
    if (shorter <= side * 5 / 4 && qMax(size.width(), size.height()) <= side * 3) return false;

    if (shorter > side) size.scale(side, side, Qt::KeepAspectRatioByExpanding);
    reader.setScaledSize(size);
    // No box in a chat is longer than twice its height
    QSize middle(qMin(size.width(), 2 * size.height()), qMin(size.height(), 2 * size.width()));
    if (middle != size)
        reader.setScaledClipRect(QRect(QPoint((size.width() - middle.width()) / 2,
                                              (size.height() - middle.height()) / 2), middle));
    QImage image = reader.read();
    if (image.isNull()) return false;
    if (format == "jpeg") image = upright(image, exifOrientation(source));
    return saveImage(image, image.hasAlphaChannel() ? "PNG" : "JPEG", target);
}

// Digits of base 83, or -1
static int decode83(const QByteArray &text)
{
    static const char DIGITS[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz#$%*+,-.:;=?@[]^_{|}~";
    int value = 0;
    for (int i = 0; i < text.size(); i++) {
        const char *digit = text.at(i) ? strchr(DIGITS, text.at(i)) : 0;
        if (!digit) return -1;
        value = value * 83 + int(digit - DIGITS);
    }
    return value;
}

static double toLinear(int value)
{
    double v = value / 255.0;
    return v <= 0.04045 ? v / 12.92 : pow((v + 0.055) / 1.055, 2.4);
}

static int fromLinear(double value)
{
    double v = qBound(0.0, value, 1.0);
    return int((v <= 0.0031308 ? v * 12.92 : 1.055 * pow(v, 1 / 2.4) - 0.055) * 255 + 0.5);
}

static double toFactor(int digit, double most) // 0 to 18, 9 is nothing
{
    double v = (digit - 9) / 9.0;
    return (v < 0 ? -v * v : v * v) * most;
}

bool MediaFile::makeBlur(const QString &hash, int width, int height, const QString &target)
{
    const QByteArray text = hash.toLatin1();
    if (text.size() < 6) return false;
    int counts = decode83(text.left(1));
    if (counts < 0 || counts > 80) return false;
    const int across = counts % 9 + 1, down = counts / 9 + 1;
    if (text.size() != 4 + 2 * across * down ) return false;
    for (int i = 0; i < text.size(); i++)
        if (decode83(text.mid(i, 1)) < 0) return false;

    double factors[81][3];
    int average = decode83(text.mid(2, 4));
    if (average > 0xFFFFFF) return false;
    factors[0][0] = toLinear(average >> 16);
    factors[0][1] = toLinear((average >> 8) & 255);
    factors[0][2] = toLinear(average & 255);
    double most = (decode83(text.mid(1, 1)) + 1) / 166.0;
    for (int i = 1; i < across * down; i++) {
        int value = decode83(text.mid(4 + i * 2, 2));
        if (value >= 19 * 19 * 19) return false;
        factors[i][0] = toFactor(value / (19 * 19), most);
        factors[i][1] = toFactor(value / 19 % 19, most);
        factors[i][2] = toFactor(value % 19, most);
    }

    // The shape matters, as chats only show the middle of a photo. The phone smooths the rest.
    double ratio = width > 0 && height > 0 ? qBound(0.33, double(width) / height, 3.0) : 4 / 3.0;
    const int LONG_SIDE = 32;
    const int w = ratio >= 1 ? LONG_SIDE : int(LONG_SIDE * ratio), h = ratio >= 1 ? int(LONG_SIDE / ratio) : LONG_SIDE;
    double cosX[9][LONG_SIDE], cosY[9][LONG_SIDE];
    for (int i = 0; i < 9; i++) {
        for (int x = 0; x < w; x++) cosX[i][x] = cos(M_PI * i * x / w);
        for (int y = 0; y < h; y++) cosY[i][y] = cos(M_PI * i * y / h);
    }
    QImage image(w, h, QImage::Format_RGB32);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            double sum[3] = { 0, 0, 0 };
            for (int i = 0; i < across * down; i++) {
                double basis = cosX[i % across][x] * cosY[i / across][y];
                for (int c = 0; c < 3; c++) sum[c] += factors[i][c] * basis;
            }
            image.setPixel(x, y, qRgb(fromLinear(sum[0]), fromLinear(sum[1]), fromLinear(sum[2])));
        }
    }
    return saveImage(image, "PNG", target);
}
