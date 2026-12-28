#ifndef LOCKEDPICTURE_HPP
#define LOCKEDPICTURE_HPP

#include "FrameKeys.hpp"

#include <string>

// H.264 pictures, encrypted as LiveKit does it. Everything up to the first two bytes of the
// picture itself stays readable, as the server and the other side need it, but is protected
// against changes. All pictures here have start codes (Annex B). Free of Qt and BB10.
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
    // Whether it can be shown without the ones before
    static bool whole(const std::string &unit);
    // The settings (SPS, without a start code) with a promise that pictures come in their order
    static std::string promise(const std::string &sps);
};

#endif
