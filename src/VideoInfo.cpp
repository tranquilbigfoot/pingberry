#include "VideoInfo.hpp"

#include <QByteArray>
#include <QFile>
#include <QtEndian>

// These files are made of boxes: 4 bytes of size, 4 of type, and then the content,
// which can be more boxes. The size includes these 8 bytes.
struct Box
{
    QByteArray type;
    qint64 start;   // of the content
    qint64 end;
};

static quint32 number(const QByteArray &data, int at)
{
    return at + 4 <= data.size() ? qFromBigEndian<quint32>((const uchar*)data.constData() + at) : 0;
}

static quint64 longNumber(const QByteArray &data, int at)
{
    return ((quint64)number(data, at) << 32) | number(data, at + 4);
}

static bool readBox(QFile &file, qint64 at, qint64 end, Box &box)
{
    if (at + 8 > end || !file.seek(at)) return false;
    QByteArray head = file.read(16);
    if (head.size() < 8) return false;
    quint64 size = number(head, 0);
    int headSize = 8;
    if (size == 1) { // too large for 4 bytes
        if (head.size() < 16) return false;
        size = longNumber(head, 8);
        headSize = 16;
    } else if (size == 0) { // up to the end
        size = end - at;
    }
    if (size < (quint64)headSize || size > (quint64)(end - at)) return false;
    box.type  = head.mid(4, 4);
    box.start = at + headSize;
    box.end   = at + (qint64)size;
    return true;
}

static QByteArray content(QFile &file, const Box &box)
{
    return file.seek(box.start) ? file.read(qMin(box.end - box.start, (qint64)128)) : QByteArray();
}

VideoInfo VideoInfo::read(const QString &path)
{
    VideoInfo info = { 0, 0, 0, 0 };
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return info;

    Box movie, part, header;
    qint64 at = 0;
    while (readBox(file, at, file.size(), movie) && movie.type != "moov")
        at = movie.end;
    if (movie.type != "moov") return info;

    for (at = movie.start; readBox(file, at, movie.end, part); at = part.end) {
        if (part.type == "mvhd") {
            QByteArray d = content(file, part);
            bool large     = !d.isEmpty() && d.at(0) == 1; // times have 8 bytes
            quint64 scale  = number(d, large ? 20 : 12);
            quint64 length = large ? longNumber(d, 24) : number(d, 16);
            if (scale > 0 && length / scale < 24 * 3600)
                info.durationMs = (int)(length * 1000 / scale);
        } else if (part.type == "trak" && info.width == 0) {
            for (qint64 in = part.start; readBox(file, in, part.end, header); in = header.end) {
                if (header.type != "tkhd") continue;
                QByteArray d = content(file, header);
                int matrix = !d.isEmpty() && d.at(0) == 1 ? 52 : 40;
                // Sound has no size. The numbers have 16 bits after the point.
                int width  = number(d, matrix + 36) >> 16;
                int height = number(d, matrix + 40) >> 16;
                // Held upright, phones save the picture lying down and say how to turn it
                bool turned = number(d, matrix) == 0 && number(d, matrix + 4) != 0;
                info.width  = turned ? height : width;
                info.height = turned ? width : height;
                bool negative = (qint32)number(d, turned ? matrix + 4 : matrix) < 0;
                info.rotation = turned ? (negative ? 270 : 90) : (negative ? 180 : 0);
                break;
            }
        }
    }
    return info;
}
