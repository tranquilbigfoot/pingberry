#ifndef PHOTOCLEANER_HPP
#define PHOTOCLEANER_HPP

#include <vector>

// Takes out of a photo what isn't needed to show it, such as the place, the time and the
// camera. The picture itself is copied as it is. Free of Qt so it can be tested on a
// desktop machine.
namespace PhotoCleaner
{
    typedef std::vector<unsigned char> Bytes;

    enum Result {
        Cleaned,
        NotNeeded,  // a format that has no such data; out stays empty
        Failed      // damaged, or a format we don't know
    };

    // Knows JPEG, PNG and WebP
    Result clean(const Bytes &in, Bytes &out);
}

#endif
