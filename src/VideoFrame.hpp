#ifndef VIDEOFRAME_HPP
#define VIDEOFRAME_HPP

#include <QByteArray>
#include <string.h>

#include "H264SwDecApi.h"
#include <vpx/vpx_decoder.h>

// Between the decoder and the screen: cutting out the visible part of a decoded picture,
// and the form that a Screen buffer wants. No GUI here.

// Contiguous I420 for one decoded picture, display crop applied, plus w/h.
// False when there is no stream info or the picture is unusable.
static bool videoFrameI420(const H264SwDecInfo &info, bool haveInfo, const unsigned char *yuv,
                           QByteArray &out, int &w, int &h)
{
    if (!haveInfo || !yuv) return false;
    w = info.picWidth;
    h = info.picHeight;
    if (w <= 0 || h <= 0) return false;
    const int sw = w, sh = h;
    int ox = 0, oy = 0;
    if (info.croppingFlag && info.cropParams.cropOutWidth > 0 && info.cropParams.cropOutHeight > 0) {
        w = info.cropParams.cropOutWidth;
        h = info.cropParams.cropOutHeight;
        ox = info.cropParams.cropLeftOffset;
        oy = info.cropParams.cropTopOffset;
        if (ox < 0 || oy < 0 || ox + w > sw || oy + h > sh) {
            w = sw; h = sh; ox = 0; oy = 0;
        }
    }
    const int cw = (sw + 1) / 2;
    const int dcw = (w + 1) / 2, dch = (h + 1) / 2;
    out.resize(w * h + 2 * dcw * dch);
    unsigned char *dst = (unsigned char *)out.data();
    for (int y = 0; y < h; y++)
        memcpy(dst + y * w, yuv + (oy + y) * sw + ox, w);
    const unsigned char *Usrc = yuv + sw * sh;
    const unsigned char *Vsrc = Usrc + cw * ((sh + 1) / 2);
    unsigned char *Uout = dst + w * h;
    unsigned char *Vout = Uout + dcw * dch;
    for (int y = 0; y < dch; y++) {
        memcpy(Uout + y * dcw, Usrc + (oy / 2 + y) * cw + ox / 2, dcw);
        memcpy(Vout + y * dcw, Vsrc + (oy / 2 + y) * cw + ox / 2, dcw);
    }
    return true;
}

// The same for a picture in VP8
static bool videoFrameVp8(const vpx_image_t *image, QByteArray &out, int &w, int &h)
{
    if (!image || image->fmt != VPX_IMG_FMT_I420 || image->d_w == 0 || image->d_h == 0 || image->d_w > 4096 || image->d_h > 4096) return false;
    w = image->d_w;
    h = image->d_h;
    const int cw = (w + 1) / 2, ch = (h + 1) / 2;
    out.resize(w * h + 2 * cw * ch);
    char *dst = out.data();
    for (int plane = 0; plane < 3; plane++) {
        const int width = plane ? cw : w, height = plane ? ch : h;
        for (int y = 0; y < height; y++, dst += width) memcpy(dst, image->planes[plane] + y * image->stride[plane], width);
    }
    return true;
}

// I420 to NV12 (Y plane, then interleaved U,V), for direct screen buffers.
// No colour maths: the compositor does the conversion when it displays.
static void videoI420ToNv12(const unsigned char *yuv, unsigned char *dst, unsigned char *uv, int w, int h, int stride)
{
    const int cw = (w + 1) / 2, ch = (h + 1) / 2;
    const unsigned char *Y = yuv;
    const unsigned char *U = yuv + w * h;
    const unsigned char *V = U + cw * ch;
    for (int y = 0; y < h; y++)
        memcpy(dst + y * stride, Y + y * w, w);
    for (int y = 0; y < ch; y++) {
        unsigned char *row = uv + y * stride;
        const unsigned char *ur = U + y * cw;
        const unsigned char *vr = V + y * cw;
        for (int x = 0; x < cw; x++) {
            row[2 * x]     = ur[x];
            row[2 * x + 1] = vr[x];
        }
    }
}

#endif // VIDEOFRAME_HPP
