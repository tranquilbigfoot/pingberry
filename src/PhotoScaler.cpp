#include "PhotoScaler.hpp"

#include <stddef.h>

bool PhotoScaler::prepare(const unsigned char *pixels, int width, int height, int bytesPerLine,
                          int orientation, int maxShortSide, Result &result)
{
    if (!pixels || width < 1 || height < 1 || maxShortSide < 1 || bytesPerLine / 4 < width)
        return false;
    if (orientation < 1 || orientation > 8) orientation = 1;

    // Size before turning
    int shortSide = width < height ? width : height;
    int w = width, h = height;
    if (shortSide > maxShortSide) {
        w = (int)((long long)width * maxShortSide / shortSide);
        h = (int)((long long)height * maxShortSide / shortSide);
    }

    bool sideways = orientation >= 5;
    result.width  = sideways ? h : w;
    result.height = sideways ? w : h;
    result.pixels.resize((size_t)w * h * 4);

    double total = 0;
    for (int y = 0; y < h; y++) {
        int y0 = (int)((long long)y * height / h);
        int y1 = (int)((long long)(y + 1) * height / h);
        for (int x = 0; x < w; x++) {
            int x0 = (int)((long long)x * width / w);
            int x1 = (int)((long long)(x + 1) * width / w);

            // Average all the pixels this one stands for
            unsigned int r = 0, g = 0, b = 0, n = 0;
            for (int sy = y0; sy < y1; sy++) {
                const unsigned char *p = pixels + (size_t)sy * bytesPerLine + (size_t)x0 * 4;
                for (int sx = x0; sx < x1; sx++, p += 4, n++) {
                    r += p[0];
                    g += p[1];
                    b += p[2];
                }
            }
            r /= n;
            g /= n;
            b /= n;
            total += 0.299 * r + 0.587 * g + 0.114 * b;

            // Where this pixel goes once the photo is upright
            int dx = x, dy = y;
            switch (orientation) {
            case 2: dx = w - 1 - x;                 break; // mirrored
            case 3: dx = w - 1 - x; dy = h - 1 - y; break; // upside down
            case 4: dy = h - 1 - y;                 break;
            case 5: dx = y;         dy = x;         break;
            case 6: dx = h - 1 - y; dy = x;         break; // turn right
            case 7: dx = h - 1 - y; dy = w - 1 - x; break;
            case 8: dx = y;         dy = w - 1 - x; break; // turn left
            }
            unsigned char *out = &result.pixels[((size_t)dy * result.width + dx) * 4];
            out[0] = (unsigned char)r;
            out[1] = (unsigned char)g;
            out[2] = (unsigned char)b;
            out[3] = 255;
        }
    }
    result.brightness = total / 255.0 / ((double)w * h);
    return true;
}
