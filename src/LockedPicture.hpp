#ifndef LOCKEDPICTURE_HPP
#define LOCKEDPICTURE_HPP

#include "FrameKeys.hpp"

#include <string>

// Pictures of a video, encrypted as LiveKit does it. In H.264 everything up to the first two
// bytes of the picture itself stays readable, as the server and the other side need it, but is
// protected against changes. H.264 has start codes of four bytes here (Annex B).
// VP8 is only opened, not made; its first 3 bytes are readable, or 10 of a whole picture.
// Free of Qt and BB10.
class LockedPicture
{
public:
    // The way it arrives at the other side: with start codes of four bytes, and the settings
    // (SPS) such that nobody has to change them on the way. Apps built on WebRTC add to them
    // what is missing, and could then not open the picture.
    static std::string tidy(const std::string &unit);
    // Of a tidy one. Empty if there is no key, or no picture in it.
    static std::string lock(FrameKeys &keys, const std::string &unit, int index);
    static std::string open(const FrameKeys &keys, const std::string &unit);
    // Which of the two it is
    static bool vp8(const std::string &unit);
    // Whether it can be shown without the ones before
    static bool whole(const std::string &unit);
    // The settings (SPS, without a start code) with a promise that pictures come in their order
    static std::string promise(const std::string &sps);
};

#endif
