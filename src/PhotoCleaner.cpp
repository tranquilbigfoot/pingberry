#include "PhotoCleaner.hpp"

#include <stddef.h>

namespace PhotoCleaner
{

static unsigned int big16(const Bytes &in, size_t at)
{
    return in[at] * 256u + in[at + 1];
}

static unsigned int big32(const Bytes &in, size_t at)
{
    return big16(in, at) * 65536u + big16(in, at + 2);
}

static unsigned int little16(const Bytes &in, size_t at)
{
    return in[at + 1] * 256u + in[at];
}

static unsigned int little32(const Bytes &in, size_t at)
{
    return little16(in, at + 2) * 65536u + little16(in, at);
}

static bool hasText(const Bytes &in, size_t at, const char *text, size_t length)
{
    if (at + length > in.size()) return false;
    for (size_t i = 0; i < length; i++) {
        if (in[at + i] != (unsigned char)text[i]) return false;
    }
    return true;
}

static void copyPart(const Bytes &in, size_t from, size_t to, Bytes &out)
{
    out.insert(out.end(), in.begin() + from, in.begin() + to);
}

// Which way up the photo is, 1 to 8, from the EXIF data between at and end. 1 if it isn't there.
static int exifOrientation(const Bytes &in, size_t at, size_t end)
{
    if (at + 14 > end || !hasText(in, at, "Exif\0\0", 6)) return 1;
    size_t base = at + 6;
    bool little = in[base] == 0x49;
    size_t offset = little ? little32(in, base + 4) : big32(in, base + 4);
    if (offset > end - base || base + offset + 2 > end) return 1;
    size_t entry = base + offset + 2;
    size_t count = little ? little16(in, entry - 2) : big16(in, entry - 2);
    for (size_t i = 0; i < count && entry + 12 <= end; i++) {
        unsigned int tag = little ? little16(in, entry) : big16(in, entry);
        unsigned int value = little ? little16(in, entry + 8) : big16(in, entry + 8);
        if (tag == 0x0112) return value >= 1 && value <= 8 ? (int)value : 1;
        entry += 12;
    }
    return 1;
}

// EXIF data with nothing but the orientation
static void writeOrientation(int orientation, Bytes &out)
{
    const unsigned char exif[36] = {
        0xFF, 0xE1, 0x00, 0x22, 0x45, 0x78, 0x69, 0x66, 0x00, 0x00, 0x4D, 0x4D,
        0x00, 0x2A, 0x00, 0x00, 0x00, 0x08, 0x00, 0x01, 0x01, 0x12, 0x00, 0x03,
        0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
    };
    size_t start = out.size();
    for (size_t i = 0; i < 36; i++) out.push_back(exif[i]);
    out[start + 29] = (unsigned char)orientation;
}

static Result cleanJpeg(const Bytes &in, Bytes &out)
{
    size_t size = in.size();
    int orientation = 1;
    bool started = false; // the first part after the JFIF header was written
    size_t at = 2;
    copyPart(in, 0, 2, out);
    // Look ahead, as the orientation has its place near the beginning
    size_t look = 2;
    while (look + 4 <= size && in[look] == 0xFF && in[look + 1] != 0xDA && in[look + 1] != 0xD9) {
        if (in[look + 1] == 0xFF) {
            look++;
            continue;
        }
        size_t next = look + 2 + big16(in, look + 2);
        if (next > size) return Failed;
        if (in[look + 1] == 0xE1 && orientation == 1)
            orientation = exifOrientation(in, look + 4, next);
        look = next;
    }

    while (at + 2 <= size) {
        if (in[at] != 0xFF) return Failed;
        int marker = in[at + 1];
        if (marker == 0xFF) {
            at++; // padding
            continue;
        }
        if (marker == 0xD9) {
            // What comes after the end isn't part of the picture
            copyPart(in, at, at + 2, out);
            return started ? Cleaned : Failed;
        }
        if (marker == 0x01 || (marker >= 0xD0 && marker <= 0xD8)) return Failed;
        if (at + 4 > size) return Failed;
        size_t length = big16(in, at + 2);
        size_t end = at + 2 + length;
        if (length < 2 || end > size) return Failed;

        // Of the parts for other programs, only those that say how to read the colors stay
        bool keep = true;
        if (marker >= 0xE0 && marker <= 0xEF) {
            keep = (marker == 0xE0 && hasText(in, at + 4, "JFIF", 4)) ||
                   (marker == 0xE2 && hasText(in, at + 4, "ICC_PROFILE", 11)) ||
                   (marker == 0xEE && hasText(in, at + 4, "Adobe", 5));
        } else if (marker == 0xFE) {
            keep = false; // a comment
        }
        if (keep) {
            if (marker != 0xE0 && !started) {
                started = true;
                if (orientation > 1) writeOrientation(orientation, out);
            }
            copyPart(in, at, end, out);
        }
        at = end;

        if (marker == 0xDA) {
            // The picture data goes on until the next marker
            while (at < size) {
                if (in[at] == 0xFF && at + 1 < size && in[at + 1] != 0x00 && in[at + 1] != 0xFF &&
                    !(in[at + 1] >= 0xD0 && in[at + 1] <= 0xD7)) break;
                at++;
            }
            copyPart(in, end, at, out);
            if (at >= size) return Cleaned; // cut off, which can still be shown
        }
    }
    return Failed;
}

static Result cleanPng(const Bytes &in, Bytes &out)
{
    const char *extras = "tRNSgAMAcHRMsRGBiCCPsBITbKGDpHYshISTsPLTacTLfcTLfdAT";
    size_t size = in.size();
    size_t at = 8;
    copyPart(in, 0, 8, out);
    while (at + 12 <= size) {
        size_t length = big32(in, at);
        if (length > size - at - 12) return Failed;
        size_t end = at + 12 + length;
        // A capital letter first: needed to show the picture
        bool keep = in[at + 4] >= 0x41 && in[at + 4] <= 0x5A;
        for (size_t i = 0; i < 52 && !keep; i += 4) {
            keep = in[at + 4] == (unsigned char)extras[i] && in[at + 5] == (unsigned char)extras[i + 1] &&
                   in[at + 6] == (unsigned char)extras[i + 2] && in[at + 7] == (unsigned char)extras[i + 3];
        }
        if (keep) copyPart(in, at, end, out);
        if (hasText(in, at + 4, "IEND", 4)) return Cleaned;
        at = end;
    }
    return Failed;
}

static Result cleanWebp(const Bytes &in, Bytes &out)
{
    size_t size = in.size();
    size_t at = 12;
    copyPart(in, 0, 12, out);
    while (at + 8 <= size) {
        size_t length = little32(in, at + 4);
        if (length > size - at - 8) return Failed;
        size_t end = at + 8 + length + (length % 2);
        if (end > size) end = size;
        if (!hasText(in, at, "EXIF", 4) && !hasText(in, at, "XMP ", 4)) {
            size_t start = out.size();
            copyPart(in, at, end, out);
            // It says which other parts there are
            if (hasText(in, at, "VP8X", 4) && length >= 1)
                out[start + 8] = (unsigned char)(out[start + 8] & 0xF3);
        }
        at = end;
    }
    size_t total = out.size() - 8;
    out[4] = (unsigned char)(total & 0xFF);
    out[5] = (unsigned char)((total >> 8) & 0xFF);
    out[6] = (unsigned char)((total >> 16) & 0xFF);
    out[7] = (unsigned char)((total >> 24) & 0xFF);
    return out.size() > 12 ? Cleaned : Failed;
}

Result clean(const Bytes &in, Bytes &out)
{
    out.clear();
    if (in.size() < 16) return Failed;
    if (hasText(in, 0, "GIF8", 4) || hasText(in, 0, "BM", 2)) return NotNeeded;
    Result result = Failed;
    if (in[0] == 0xFF && in[1] == 0xD8) result = cleanJpeg(in, out);
    else if (in[0] == 0x89 && hasText(in, 1, "PNG", 3)) result = cleanPng(in, out);
    else if (hasText(in, 0, "RIFF", 4) && hasText(in, 8, "WEBP", 4)) result = cleanWebp(in, out);
    if (result != Cleaned) out.clear();
    return result;
}

}
