// SPDX-License-Identifier: MPL-2.0
// Copies one changed part of the picture to the screen, 4 bytes per pixel. Never writes or reads outside the picture.
#pragma once
static inline unsigned AhloCopyRect(unsigned char *dst, unsigned dstPitch, const unsigned char *src, unsigned srcPitch,
                                    unsigned width, unsigned height, long left, long top, long right, long bottom)
{
    if (left < 0) left = 0;
    if (top < 0) top = 0;
    if (right > (long)width) right = (long)width;
    if (bottom > (long)height) bottom = (long)height;
    if (left >= right || top >= bottom) return 0;
    unsigned bytes = (unsigned)(right - left) * 4;
    dst += (unsigned long long)top * dstPitch + (unsigned)left * 4;
    src += (unsigned long long)top * srcPitch + (unsigned)left * 4;
    for (long y = top; y < bottom; y++, dst += dstPitch, src += srcPitch) memcpy(dst, src, bytes);
    return bytes * (unsigned)(bottom - top);
}
// How many starts without a confirmed picture are allowed before the driver leaves the screen to Windows' own driver
#define AHLO_TRIES 2
static inline int AhloMayStart(unsigned tries) { return tries < AHLO_TRIES; }
// The picture counts as working after 20 seconds with at least 10 drawn parts
static inline int AhloWorks(unsigned drawn, unsigned long long msSinceFirst) { return drawn >= 10 && msSinceFirst >= 20000; }
// The full driver gets one start without a confirmed picture. After that the display-only driver is used
static inline int AhloMayStartFull(unsigned tries) { return tries < 1; }
// Lit: more than one point in 20 is not black. Works: lit for 30 seconds in a row and at least 20 new pictures
static inline int AhloLit(int on, unsigned lit, unsigned points) { return on && points && (unsigned long long)lit * 20 > points; }
static inline int AhloFullWorks(unsigned seconds, unsigned pictures) { return seconds >= 30 && pictures >= 20; }
