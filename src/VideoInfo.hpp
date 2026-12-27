#ifndef VIDEOINFO_HPP
#define VIDEOINFO_HPP

#include <QString>

// What other apps want to know about a video before they load it. Read from the
// headers of MP4 and similar files; everything is 0 for others.
struct VideoInfo
{
    int durationMs;
    int width;
    int height;     // as it is shown, after turning it
    int rotation;   // clockwise: 0, 90, 180 or 270

    static VideoInfo read(const QString &path);
};

#endif
