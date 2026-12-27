#ifndef PHOTOSCALER_HPP
#define PHOTOSCALER_HPP

#include <vector>

// Prepares a photo for use as a background. Free of Qt so it can be compiled
// and tested on a desktop machine.
namespace PhotoScaler
{
    struct Result
    {
        int width, height;
        std::vector<unsigned char> pixels; // RGBX, width * 4 bytes per line
        double brightness;                 // average, 0 (black) to 1 (white)
    };

    // Shrink a photo (4 bytes per pixel, RGB first) until its shorter side is at
    // most maxShortSide, and turn it upright. orientation is the EXIF value, 1-8.
    // Returns false if the input makes no sense.
    bool prepare(const unsigned char *pixels, int width, int height, int bytesPerLine,
                 int orientation, int maxShortSide, Result &result);
}

#endif
