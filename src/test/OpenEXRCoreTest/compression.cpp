// SPDX-License-Identifier: BSD-3-Clause
// Copyright Contributors to the OpenEXR Project.

// Windows specific addition to prevent the indirect import of the redefined min/max macros
#if defined _WIN32 || defined _WIN64
#    ifdef NOMINMAX
#        undef NOMINMAX
#    endif
#    define NOMINMAX
#endif

#include "write.h"

#include "test_value.h"

#include "openexr.h"

#include "ImfArray.h"
#include "ImfChannelList.h"
#include "ImfCompressor.h"
#include "ImfFrameBuffer.h"
#include "ImfHeader.h"
#include "ImfHuf.h"
#include "ImfInputFile.h"
#include "ImfOutputFile.h"
#include "ImfTiledOutputFile.h"

#include <Imath/ImathRandom.h>
#include <Imath/half.h>

#include <memory.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <iomanip>
#include <iostream>
#include <vector>
#include <cmath>

#include "internal_ht_common.cpp"

#ifdef __linux
#    include <sys/types.h>
#    include <sys/stat.h>
#    include <fcntl.h>
#    include <unistd.h>

static int
compare_files (const char* fn, const char* fn2)
{
    struct stat sb1, sb2;
    int fd1 = -1, fd2 = -1;
    int ret = 0;

    fd1 = open (fn, O_RDONLY);
    fd2 = open (fn2, O_RDONLY);
    if (fd1 >= 0 && fd2 >= 0)
    {
        if (0 == fstat (fd1, &sb1) && 0 == fstat (fd2, &sb2))
        {
            if (sb1.st_size != sb2.st_size)
            {
                std::cerr << "File sizes do not match: '" << fn << "' "
                          << sb1.st_size << " '" << fn2 << "' " << sb2.st_size
                          << std::endl;
                close (fd1);
                close (fd2);
                return 1;
            }

            uint8_t buf1[512], buf2[512];
            size_t  toRead   = sb1.st_size;
            size_t  chunkReq = sizeof (buf1);
            size_t  offset   = 0;
            while (toRead > 0)
            {
                ssize_t nr1 = read (fd1, buf1, chunkReq);
                ssize_t nr2 = read (fd2, buf2, chunkReq);
                if (nr1 < 0 || nr2 < 0)
                {
                    std::cerr << "Unable to read from files " << nr1 << ", "
                              << nr2 << std::endl;
                    ret = -1;
                    break;
                }
                if (nr1 != nr2)
                {
                    std::cerr << "Mismatch in read amounts " << nr1 << ", "
                              << nr2 << std::endl;
                    ret = -1;
                    break;
                }
                if (nr1 > 0)
                {
                    if (memcmp (buf1, buf2, nr1) != 0)
                    {
                        for (ssize_t b = 0; b < nr1; ++b)
                        {
                            if (buf1[b] != buf2[b])
                            {
                                std::cerr << "Files '" << fn << "' and '" << fn2
                                          << "' differ in chunk starting at "
                                          << offset + b << std::endl;
                                break;
                            }
                        }
                        ret = -1;
                        break;
                    }
                }
                offset += nr1;
                toRead -= nr1;
            }
        }
        close (fd1);
        close (fd2);
        return ret;
    }
    else
    {
        std::cerr << "Unable to open '" << fn << "' and '" << fn2 << "'"
                  << std::endl;
    }
    if (fd1 >= 0) close (fd1);
    if (fd2 >= 0) close (fd2);
    return -1;
}
#endif /* linux */

#if defined(OPENEXR_ENABLE_API_VISIBILITY)
#    include "../../lib/OpenEXRCore/internal_huf.c"

void*
internal_exr_alloc (size_t bytes)
{
    return malloc (bytes);
}
void
internal_exr_free (void* p)
{
    if (p) free (p);
}

#else
#    include "../../lib/OpenEXRCore/internal_huf.h"
#endif

#include "../../lib/OpenEXRCore/internal_xdr.h"

using namespace IMATH_NAMESPACE;
namespace IMF = OPENEXR_IMF_NAMESPACE;
using namespace IMF;

#if (IMATH_VERSION_MAJOR < 3) ||                                               \
    (IMATH_VERSION_MAJOR == 3 && IMATH_VERSION_MINOR < 1)
inline float
imath_half_to_float (uint16_t a)
{
    half tmp;
    tmp.setBits (a);
    return static_cast<float> (tmp);
}
#endif

////////////////////////////////////////

inline int
shiftAndRound (int x, int shift)
{
    x <<= 1;
    int a = (1 << shift) - 1;
    shift += 1;
    int b = (x >> shift) & 1;
    return (x + a + b) >> shift;
}

inline bool
withinDWAErrorBounds (const uint16_t a, const uint16_t b)
{
    float a1 = imath_half_to_float (a);
    if (!std::isnan (a1))
    {
        float a2          = imath_half_to_float (b);
        float denominator = std::max (1.f, std::max (fabsf (a2), fabsf (a1)));
        if (fabs (a1 / denominator - a2 / denominator) >= 0.1)
        {
            std::cerr << "DWA"
                      << " B bits " << std::hex << b << std::dec << " (" << a2
                      << ") too different from A1 bits " << std::hex << a
                      << std::dec << " (" << a1 << ")"
                      << " delta " << fabs (a1 / denominator - a2 / denominator)
                      << std::endl;
            return false;
        }
    }
    return true;
}

inline bool
withinB44ErrorBounds (const uint16_t A[4][4], const uint16_t B[4][4])
{
    //
    // Assuming that a 4x4 pixel block, B, was generated by
    // compressing and uncompressing another pixel block, A,
    // using OpenEXR's B44 compression method, check whether
    // the differences between A and B are what we would
    // expect from the compressor.
    //

    //
    // The block may not have been compressed at all if it
    // was part of a very small tile.
    //

    bool equal = true;

    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            if (A[i][j] != B[i][j]) equal = false;

    if (equal) return true;

    //
    // The block was compressed.
    //
    // Perform a "light" version of the B44 compression on A
    // (see the pack() function in ImfB44Compressor.cpp).
    //

    uint16_t t[16];

    for (int i = 0; i < 16; ++i)
    {
        uint16_t Abits = A[i / 4][i % 4];

        if ((Abits & 0x7c00) == 0x7c00)
            t[i] = 0x8000;
        else if (Abits & 0x8000)
            t[i] = ~Abits;
        else
            t[i] = Abits | 0x8000;
    }

    uint16_t tMax = 0;

    for (int i = 0; i < 16; ++i)
        if (tMax < t[i]) tMax = t[i];

    int shift = -1;
    int d[16];
    int r[15];
    int rMin;
    int rMax;

    do
    {
        shift += 1;

        for (int i = 0; i < 16; ++i)
            d[i] = shiftAndRound (tMax - t[i], shift);

        const int bias = 0x20;

        r[0] = d[0] - d[4] + bias;
        r[1] = d[4] - d[8] + bias;
        r[2] = d[8] - d[12] + bias;

        r[3] = d[0] - d[1] + bias;
        r[4] = d[4] - d[5] + bias;
        r[5] = d[8] - d[9] + bias;
        r[6] = d[12] - d[13] + bias;

        r[7]  = d[1] - d[2] + bias;
        r[8]  = d[5] - d[6] + bias;
        r[9]  = d[9] - d[10] + bias;
        r[10] = d[13] - d[14] + bias;

        r[11] = d[2] - d[3] + bias;
        r[12] = d[6] - d[7] + bias;
        r[13] = d[10] - d[11] + bias;
        r[14] = d[14] - d[15] + bias;

        rMin = r[0];
        rMax = r[0];

        for (int i = 1; i < 15; ++i)
        {
            if (rMin > r[i]) rMin = r[i];

            if (rMax < r[i]) rMax = r[i];
        }
    } while (rMin < 0 || rMax > 0x3f);

    t[0] = tMax - (d[0] << shift);

    //
    // Now perform a "light" version of the decompression method.
    // (see the unpack() function in ImfB44Compressor.cpp).
    //

    uint16_t  A1[16];
    const int bias = 0x20 << shift;

    A1[0]  = t[0];
    A1[4]  = A1[0] + (r[0] << shift) - bias;
    A1[8]  = A1[4] + (r[1] << shift) - bias;
    A1[12] = A1[8] + (r[2] << shift) - bias;

    A1[1]  = A1[0] + (r[3] << shift) - bias;
    A1[5]  = A1[4] + (r[4] << shift) - bias;
    A1[9]  = A1[8] + (r[5] << shift) - bias;
    A1[13] = A1[12] + (r[6] << shift) - bias;

    A1[2]  = A1[1] + (r[7] << shift) - bias;
    A1[6]  = A1[5] + (r[8] << shift) - bias;
    A1[10] = A1[9] + (r[9] << shift) - bias;
    A1[14] = A1[13] + (r[10] << shift) - bias;

    A1[3]  = A1[2] + (r[11] << shift) - bias;
    A1[7]  = A1[6] + (r[12] << shift) - bias;
    A1[11] = A1[10] + (r[13] << shift) - bias;
    A1[15] = A1[14] + (r[14] << shift) - bias;

    //
    // Compare the result with B, allowing for an difference
    // of a couple of units in the last place.
    //

    for (int i = 0; i < 16; ++i)
    {
        uint16_t A1bits = A1[i];
        uint16_t Bbits  = B[i / 4][i % 4];
        uint16_t Abits  = A[i / 4][i % 4];

        if (Bbits & 0x8000)
            Bbits = ~Bbits;
        else
            Bbits = Bbits | 0x8000;

        if (Bbits > A1bits + 5 || Bbits < A1bits - 5)
        {
            std::cerr << "B44 idx " << i << ": B bits " << std::hex << Bbits
                      << std::dec << " (" << imath_half_to_float (Bbits)
                      << ") too different from A1 bits " << std::hex << A1bits
                      << std::dec << " (" << imath_half_to_float (A1bits) << ")"
                      << " orig " << std::hex << Abits << std::dec << " ("
                      << imath_half_to_float (Abits) << ")" << std::endl;
            return false;
        }
    }

    return true;
}

////////////////////////////////////////

struct pixels
{
    int _w, _h;
    int _stride_x;

    std::vector<uint32_t> i;
    std::vector<float>    f;
    std::vector<uint16_t> h;
    std::vector<uint16_t> rgba[4];

    pixels (int iw, int ih, int s) : _w (iw), _h (ih), _stride_x (s)
    {
        i.resize (_stride_x * _h, 0);
        f.resize (_stride_x * _h, 0.f);
        h.resize (_stride_x * _h, 0);
        for (int c = 0; c < 4; ++c)
            rgba[c].resize (_stride_x * _h, 0);
    }

    void fillZero ()
    {
        for (int y = 0; y < _h; ++y)
        {
            for (int x = 0; x < _w; ++x)
            {
                size_t idx = y * _stride_x + x;
                i[idx]     = 0;
                f[idx]     = 0.f;
                h[idx]     = 0;
                for (int c = 0; c < 4; ++c)
                    rgba[c][idx] = 0;
            }
        }
    }

    void fillDead ()
    {
        for (int y = 0; y < _h; ++y)
        {
            for (int x = 0; x < _w; ++x)
            {
                size_t idx = y * _stride_x + x;
                i[idx]     = 0xDEADBEEF;
                union
                {
                    uint32_t iv;
                    float    fv;
                } tmp;
                tmp.iv = 0xDEADBEEF;
                f[idx] = tmp.fv;
                h[idx] = 0xDEAD;
                for (int c = 0; c < 4; ++c)
                    rgba[c][idx] = 0xDEAD;
            }
        }
    }

    void fillPattern1 ()
    {
        for (int y = 0; y < _h; ++y)
        {
            for (int x = 0; x < _w; ++x)
            {
                size_t idx = y * _stride_x + x;
                i[idx]     = (x + y) & 1;
                f[idx]     = float (i[idx]);
                h[idx]     = half (f[idx]).bits ();
                for (int c = 0; c < 4; ++c)
                    rgba[c][idx] = h[idx];
            }
        }
    }

    void fillPattern2 ()
    {
        for (int y = 0; y < _h; ++y)
        {
            for (int x = 0; x < _w; ++x)
            {
                size_t idx = y * _stride_x + x;
                i[idx]     = x % 100 + 100 * (y % 100);
                f[idx] =
                    half (sin (double (y)) + sin (double (x) * 0.5)).bits ();
                h[idx] =
                    half (sin (double (x)) + sin (double (y) * 0.5)).bits ();
                for (int c = 0; c < 4; ++c)
                    rgba[c][idx] =
                        half (sin (double (x + c)) + sin (double (y) * 0.5))
                            .bits ();
            }
        }
    }

    void fillRandom ()
    {
        Rand48 rand;

        for (int y = 0; y < _h; ++y)
        {
            for (int x = 0; x < _w; ++x)
            {
                size_t idx = y * _stride_x + x;
                i[idx]     = rand.nexti ();
                h[idx]     = (uint16_t) (rand.nexti ());
                for (int c = 0; c < 4; ++c)
                    rgba[c][idx] = (uint16_t) (rand.nexti ());

                union
                {
                    int   i;
                    float f;
                } u;
                u.i = rand.nexti ();

                f[idx] = u.f;
            }
        }
    }

    static inline void compareExact (
        uint16_t    a,
        uint16_t    b,
        int         x,
        int         y,
        const char* taga,
        const char* tagb,
        const char* chan)
    {
        if (a != b)
        {
            std::cout << chan << " half at " << std::dec << x << ", " << y
                      << " not equal: " << taga << " 0x" << std::hex << a
                      << std::dec << " (" << imath_half_to_float (a) << ") vs "
                      << tagb << " 0x" << std::hex << b << std::hex << " ("
                      << imath_half_to_float (b) << ")" << std::dec
                      << std::endl;
        }
        EXRCORE_TEST (a == b);
    }
    static inline void compareExact (
        uint32_t    a,
        uint32_t    b,
        int         x,
        int         y,
        const char* taga,
        const char* tagb,
        const char* chan)
    {
        if (a != b)
        {
            std::cout << chan << " uint at " << x << ", " << y
                      << " not equal: " << taga << " 0x" << std::hex << a
                      << std::dec << " vs " << tagb << " 0x" << std::hex << b
                      << std::dec << std::endl;
        }
        EXRCORE_TEST (a == b);
    }
    static inline void compareExact (
        float       af,
        float       bf,
        int         x,
        int         y,
        const char* taga,
        const char* tagb,
        const char* chan)
    {
        // On some architectures (Windows 32‑bit x86, i686 with x87 extended
        // precision, aarch64, ppc64le, arm7), the C and C++ codepaths may
        // generate NaN values that are not bitwise identical. Accept these
        // special cases as equal.
        const bool bothNaN = std::isnan(af) && std::isnan(bf);
        if (bothNaN)
            return;

        uint32_t a,b; memcpy(&a,&af,sizeof a); memcpy(&b,&bf,sizeof b);
        if (a != b)
        {
            std::cout << chan << " float at " << x << ", " << y
                      << " not equal: " << taga << " 0x" << std::hex << a
                      << std::dec << " (" << af << ") vs " << tagb << " "
                      << std::hex << b << std::dec << " (" << bf << ")"
                      << std::endl;
        }
        EXRCORE_TEST (a == b);
    }
    void
    compareExact (const pixels& o, const char* otag, const char* selftag) const
    {
        for (int y = 0; y < _h; ++y)
        {
            for (int x = 0; x < _w; ++x)
            {
                size_t idx = y * _stride_x + x;
                compareExact (o.i[idx], i[idx], x, y, otag, selftag, "I");
                compareExact (o.h[idx], h[idx], x, y, otag, selftag, "H");
                compareExact (o.f[idx], f[idx], x, y, otag, selftag, "F");
                compareExact (
                    o.rgba[0][idx], rgba[0][idx], x, y, otag, selftag, "R");
                compareExact (
                    o.rgba[1][idx], rgba[1][idx], x, y, otag, selftag, "G");
                compareExact (
                    o.rgba[2][idx], rgba[2][idx], x, y, otag, selftag, "B");
                compareExact (
                    o.rgba[3][idx], rgba[3][idx], x, y, otag, selftag, "A");
            }
        }
    }

    void compareClose (
        const pixels&     o,
        exr_compression_t comp,
        const char*       otag,
        const char*       selftag) const
    {
        for (int y = 0; y < _h; ++y)
        {
            for (int x = 0; x < _w; ++x)
            {
                size_t idx = y * _stride_x + x;

                compareExact (o.i[idx], i[idx], x, y, otag, selftag, "I");

                if (comp == EXR_COMPRESSION_PXR24)
                {
                    union
                    {
                        uint32_t iv;
                        float    fv;
                    } a, b;
                    a.fv = o.f[idx];
                    b.fv = f[idx];
                    int32_t delta =
                        (int32_t) (a.iv >> 8) - (int32_t) (b.iv >> 8);
                    EXRCORE_TEST_LOCATION (delta < 2 && delta > -2, x, y);
                }
                else
                {
                    // b44 & dwa don't change floats
                    compareExact (o.f[idx], f[idx], x, y, otag, selftag, "F");
                }
            }
        }

        if (comp == EXR_COMPRESSION_B44 || comp == EXR_COMPRESSION_B44A)
        {
            uint16_t orig[4][4], unc[4][4];
            for (int y = 0; y < _h; y += 4)
            {
                for (int x = 0; x < _w; x += 4)
                {
                    for (int y1 = 0; y1 < 4; ++y1)
                    {
                        for (int x1 = 0; x1 < 4; ++x1)
                        {
                            int y2       = std::min (y + y1, _h - 1);
                            int x2       = std::min (x + x1, _w - 1);
                            orig[y1][x1] = o.h[y2 * _stride_x + x2];
                            unc[y1][x1]  = h[y2 * _stride_x + x2];
                        }
                    }
                    EXRCORE_TEST_LOCATION (
                        withinB44ErrorBounds (orig, unc), x, y)
                    for (int c = 0; c < 4; ++c)
                    {

                        for (int y1 = 0; y1 < 4; ++y1)
                        {
                            for (int x1 = 0; x1 < 4; ++x1)
                            {
                                int y2       = std::min (y + y1, _h - 1);
                                int x2       = std::min (x + x1, _w - 1);
                                orig[y1][x1] = o.rgba[c][y2 * _stride_x + x2];
                                unc[y1][x1]  = rgba[c][y2 * _stride_x + x2];
                            }
                        }
                        EXRCORE_TEST_LOCATION (
                            withinB44ErrorBounds (orig, unc), x, y)
                    }
                }
            }
        }
        else if (comp == EXR_COMPRESSION_DWAA || comp == EXR_COMPRESSION_DWAB)
        {
            for (int y = 0; y < _h; ++y)
            {
                for (int x = 0; x < _w; ++x)
                {
                    size_t idx = y * _stride_x + x;
                    compareExact (o.h[idx], h[idx], x, y, otag, selftag, "H");

                    for (int c = 0; c < 4; ++c)
                    {
                        EXRCORE_TEST_LOCATION (
                            withinDWAErrorBounds (o.rgba[c][idx], rgba[c][idx]),
                            x,
                            y)
                    }
                }
            }
        }
        else if (comp == EXR_COMPRESSION_PXR24)
        {
            for (int y = 0; y < _h; ++y)
            {
                for (int x = 0; x < _w; ++x)
                {
                    size_t idx = y * _stride_x + x;
                    compareExact (o.h[idx], h[idx], x, y, otag, selftag, "H");
                    compareExact (
                        o.rgba[0][idx], rgba[0][idx], x, y, otag, selftag, "R");
                    compareExact (
                        o.rgba[1][idx], rgba[1][idx], x, y, otag, selftag, "G");
                    compareExact (
                        o.rgba[2][idx], rgba[2][idx], x, y, otag, selftag, "B");
                    compareExact (
                        o.rgba[3][idx], rgba[3][idx], x, y, otag, selftag, "A");
                }
            }
        }
        else
        {
            for (int y = 0; y < _h; ++y)
            {
                for (int x = 0; x < _w; ++x)
                {
                    size_t idx = y * _stride_x + x;
                    EXRCORE_TEST (o.h[idx] == h[idx]);
                    EXRCORE_TEST (o.rgba[0][idx] == rgba[0][idx]);
                    EXRCORE_TEST (o.rgba[1][idx] == rgba[1][idx]);
                    EXRCORE_TEST (o.rgba[2][idx] == rgba[2][idx]);
                    EXRCORE_TEST (o.rgba[3][idx] == rgba[3][idx]);
                }
            }
        }
    }
};
static const int IMG_WIDTH    = 1371;
static const int IMG_HEIGHT   = 159;
static const int IMG_STRIDE_X = 1376;
static const int IMG_DATA_X   = 17;
static const int IMG_DATA_Y   = 29;

////////////////////////////////////////

static void
fill_pointers (
    pixels&                          p,
    const exr_coding_channel_info_t& curchan,
    int32_t                          idxoffset,
    void**                           ptr,
    int32_t*                         pixelstride,
    int32_t*                         linestride)
{
    if (!strcmp (curchan.channel_name, "A"))
    {
        *ptr         = p.rgba[3].data () + idxoffset;
        *pixelstride = 2;
        *linestride  = 2 * p._stride_x;
    }
    else if (!strcmp (curchan.channel_name, "B"))
    {
        *ptr         = p.rgba[2].data () + idxoffset;
        *pixelstride = 2;
        *linestride  = 2 * p._stride_x;
    }
    else if (!strcmp (curchan.channel_name, "G"))
    {
        *ptr         = p.rgba[1].data () + idxoffset;
        *pixelstride = 2;
        *linestride  = 2 * p._stride_x;
    }
    else if (!strcmp (curchan.channel_name, "R"))
    {
        *ptr         = p.rgba[0].data () + idxoffset;
        *pixelstride = 2;
        *linestride  = 2 * p._stride_x;
    }
    else if (!strcmp (curchan.channel_name, "H"))
    {
        *ptr         = p.h.data () + idxoffset;
        *pixelstride = 2;
        *linestride  = 2 * p._stride_x;
    }
    else if (!strcmp (curchan.channel_name, "F"))
    {
        *ptr         = p.f.data () + idxoffset;
        *pixelstride = 4;
        *linestride  = 4 * p._stride_x;
    }
    else if (!strcmp (curchan.channel_name, "I"))
    {
        *ptr         = p.i.data () + idxoffset;
        *pixelstride = 4;
        *linestride  = 4 * p._stride_x;
    }
    else
    {
        std::cerr << "Unknown channel name '" << curchan.channel_name << "'"
                  << std::endl;
        EXRCORE_TEST (false);
        *ptr         = nullptr;
        *pixelstride = -1;
        *linestride  = -1;
    }
}

////////////////////////////////////////

static void
doEncodeScan (exr_context_t f, pixels& p, int xs, int ys)
{
    int32_t               scansperchunk = 0;
    int                   y, starty, endy;
    exr_chunk_info_t      cinfo;
    exr_encode_pipeline_t encoder;
    bool                  first = true;

    EXRCORE_TEST_RVAL (exr_get_scanlines_per_chunk (f, 0, &scansperchunk));
    starty = IMG_DATA_Y * ys;
    endy   = starty + IMG_HEIGHT * ys;
    for (y = starty; y < endy; y += scansperchunk)
    {
        EXRCORE_TEST_RVAL (exr_write_scanline_chunk_info (f, 0, y, &cinfo));
        if (first)
        {
            EXRCORE_TEST_RVAL (
                exr_encoding_initialize (f, 0, &cinfo, &encoder));
        }
        else
        {
            EXRCORE_TEST_RVAL (exr_encoding_update (f, 0, &cinfo, &encoder));
        }

        int32_t idxoffset = ((y - starty) / ys) * p._stride_x;

        for (int c = 0; c < encoder.channel_count; ++c)
        {
            const exr_coding_channel_info_t& curchan = encoder.channels[c];
            void*                            ptr;
            int32_t                          pixelstride;
            int32_t                          linestride;

            if (curchan.height == 0)
            {
                encoder.channels[c].encode_from_ptr   = NULL;
                encoder.channels[c].user_pixel_stride = 0;
                encoder.channels[c].user_line_stride  = 0;
                continue;
            }

            fill_pointers (
                p, curchan, idxoffset, &ptr, &pixelstride, &linestride);

            // make sure the setup has initialized our bytes for us
            EXRCORE_TEST (curchan.user_bytes_per_element == pixelstride);

            encoder.channels[c].encode_from_ptr   = (const uint8_t*) ptr;
            encoder.channels[c].user_pixel_stride = pixelstride;
            encoder.channels[c].user_line_stride  = linestride;
        }

        if (first)
        {
            EXRCORE_TEST_RVAL (
                exr_encoding_choose_default_routines (f, 0, &encoder));
        }
        EXRCORE_TEST_RVAL (exr_encoding_run (f, 0, &encoder));

        first = false;
    }
    EXRCORE_TEST_RVAL (exr_encoding_destroy (f, &encoder));
}

////////////////////////////////////////

static void
doEncodeTile (exr_context_t f, pixels& p, int xs, int ys)
{
    int32_t               tlevx, tlevy;
    int32_t               tilew, tileh;
    int32_t               tilex, tiley;
    int                   y, endy;
    int                   x, endx;
    exr_chunk_info_t      cinfo;
    exr_encode_pipeline_t encoder;
    bool                  first = true;

    EXRCORE_TEST (xs == 1 && ys == 1);
    EXRCORE_TEST_RVAL (exr_get_tile_levels (f, 0, &tlevx, &tlevy));
    EXRCORE_TEST (tlevx == 1 && tlevy == 1);

    EXRCORE_TEST_RVAL (exr_get_tile_sizes (f, 0, 0, 0, &tilew, &tileh));
    EXRCORE_TEST (tilew == 32 && tileh == 32);

    y     = IMG_DATA_Y * ys;
    endy  = y + IMG_HEIGHT * ys;
    tiley = 0;
    for (; y < endy; y += tileh, ++tiley)
    {
        tilex = 0;

        x    = IMG_DATA_X * xs;
        endx = x + IMG_WIDTH * xs;
        for (; x < endx; x += tilew, ++tilex)
        {
            EXRCORE_TEST_RVAL (
                exr_write_tile_chunk_info (f, 0, tilex, tiley, 0, 0, &cinfo));
            if (first)
            {
                EXRCORE_TEST_RVAL (
                    exr_encoding_initialize (f, 0, &cinfo, &encoder));
            }
            else
            {
                EXRCORE_TEST_RVAL (
                    exr_encoding_update (f, 0, &cinfo, &encoder));
            }

            int32_t idxoffset = tiley * tileh * p._stride_x + tilex * tilew;

            for (int c = 0; c < encoder.channel_count; ++c)
            {
                const exr_coding_channel_info_t& curchan = encoder.channels[c];
                void*                            ptr;
                int32_t                          pixelstride;
                int32_t                          linestride;

                fill_pointers (
                    p, curchan, idxoffset, &ptr, &pixelstride, &linestride);

                // make sure the setup has initialized our bytes for us
                EXRCORE_TEST (curchan.user_bytes_per_element == pixelstride);

                encoder.channels[c].encode_from_ptr   = (const uint8_t*) ptr;
                encoder.channels[c].user_pixel_stride = pixelstride;
                encoder.channels[c].user_line_stride  = linestride;
            }

            if (first)
            {
                EXRCORE_TEST_RVAL (
                    exr_encoding_choose_default_routines (f, 0, &encoder));
            }
            EXRCORE_TEST_RVAL (exr_encoding_run (f, 0, &encoder));
            first = false;
        }
    }
    EXRCORE_TEST_RVAL (exr_encoding_destroy (f, &encoder));
}

////////////////////////////////////////

static void
doDecodeScan (exr_context_t f, pixels& p, int xs, int ys)
{
    exr_chunk_info_t      cinfo;
    exr_decode_pipeline_t decoder = EXR_DECODE_PIPELINE_INITIALIZER;
    int32_t               scansperchunk;
    exr_attr_box2i_t      dw;
    bool                  first = true;

    EXRCORE_TEST_RVAL (exr_get_data_window (f, 0, &dw));
    EXRCORE_TEST (dw.min.x == IMG_DATA_X * xs);
    EXRCORE_TEST (dw.max.x == IMG_DATA_X * xs + IMG_WIDTH * xs - 1);
    EXRCORE_TEST (dw.min.y == IMG_DATA_Y * ys);
    EXRCORE_TEST (dw.max.y == IMG_DATA_Y * ys + IMG_HEIGHT * ys - 1);

    EXRCORE_TEST_RVAL (exr_get_scanlines_per_chunk (f, 0, &scansperchunk));

    exr_storage_t stortype;
    EXRCORE_TEST_RVAL (exr_get_storage (f, 0, &stortype));
    EXRCORE_TEST (stortype == EXR_STORAGE_SCANLINE);

    //const uint8_t* tmp;
    for (int y = dw.min.y; y <= dw.max.y; y += scansperchunk)
    {
        EXRCORE_TEST_RVAL (exr_read_scanline_chunk_info (f, 0, y, &cinfo));
        if (first)
        {
            EXRCORE_TEST_RVAL (
                exr_decoding_initialize (f, 0, &cinfo, &decoder));
        }
        else
        {
            EXRCORE_TEST_RVAL (exr_decoding_update (f, 0, &cinfo, &decoder));
        }
        int32_t idxoffset = ((y - dw.min.y) / ys) * p._stride_x;

        for (int c = 0; c < decoder.channel_count; ++c)
        {
            const exr_coding_channel_info_t& curchan = decoder.channels[c];
            void*                            ptr;
            int32_t                          pixelstride;
            int32_t                          linestride;

            if (curchan.height == 0)
            {
                decoder.channels[c].decode_to_ptr     = NULL;
                decoder.channels[c].user_pixel_stride = 0;
                decoder.channels[c].user_line_stride  = 0;
                continue;
            }

            fill_pointers (
                p, curchan, idxoffset, &ptr, &pixelstride, &linestride);

            // make sure the setup has initialized our bytes for us
            EXRCORE_TEST (curchan.user_bytes_per_element == pixelstride);

            decoder.channels[c].decode_to_ptr     = (uint8_t*) ptr;
            decoder.channels[c].user_pixel_stride = pixelstride;
            decoder.channels[c].user_line_stride  = linestride;
        }

        if (first)
        {
            EXRCORE_TEST_RVAL (
                exr_decoding_choose_default_routines (f, 0, &decoder));
        }
        EXRCORE_TEST_RVAL (exr_decoding_run (f, 0, &decoder));

        first = false;
    }
    EXRCORE_TEST_RVAL (exr_decoding_destroy (f, &decoder));
}

////////////////////////////////////////

static void
doDecodeTile (exr_context_t f, pixels& p, int xs, int ys)
{
    int32_t               tlevx, tlevy;
    int32_t               tilew, tileh;
    int32_t               tilex, tiley;
    int                   y, endy;
    int                   x, endx;
    exr_chunk_info_t      cinfo;
    exr_decode_pipeline_t decoder = EXR_DECODE_PIPELINE_INITIALIZER;
    bool                  first = true;

    EXRCORE_TEST (xs == 1 && ys == 1);
    EXRCORE_TEST_RVAL (exr_get_tile_levels (f, 0, &tlevx, &tlevy));
    EXRCORE_TEST (tlevx == 1 && tlevy == 1);

    EXRCORE_TEST_RVAL (exr_get_tile_sizes (f, 0, 0, 0, &tilew, &tileh));
    EXRCORE_TEST (tilew == 32 && tileh == 32);

    y     = IMG_DATA_Y * ys;
    endy  = y + IMG_HEIGHT * ys;
    tiley = 0;
    for (; y < endy; y += tileh, ++tiley)
    {
        tilex = 0;

        x    = IMG_DATA_X * xs;
        endx = x + IMG_WIDTH * xs;
        for (; x < endx; x += tilew, ++tilex)
        {
            EXRCORE_TEST_RVAL (
                exr_read_tile_chunk_info (f, 0, tilex, tiley, 0, 0, &cinfo));
            if (first)
            {
                EXRCORE_TEST_RVAL (
                    exr_decoding_initialize (f, 0, &cinfo, &decoder));
            }
            else
            {
                EXRCORE_TEST_RVAL (
                    exr_decoding_update (f, 0, &cinfo, &decoder));
            }

            int32_t idxoffset = tiley * tileh * p._stride_x + tilex * tilew;

            for (int c = 0; c < decoder.channel_count; ++c)
            {
                const exr_coding_channel_info_t& curchan = decoder.channels[c];
                void*                            ptr;
                int32_t                          pixelstride;
                int32_t                          linestride;

                fill_pointers (
                    p, curchan, idxoffset, &ptr, &pixelstride, &linestride);

                // make sure the setup has initialized our bytes for us
                EXRCORE_TEST (curchan.user_bytes_per_element == pixelstride);

                decoder.channels[c].decode_to_ptr     = (uint8_t*) ptr;
                decoder.channels[c].user_pixel_stride = pixelstride;
                decoder.channels[c].user_line_stride  = linestride;
            }

            if (first)
            {
                EXRCORE_TEST_RVAL (
                    exr_decoding_choose_default_routines (f, 0, &decoder));
            }
            EXRCORE_TEST_RVAL (exr_decoding_run (f, 0, &decoder));
            first = false;
        }
    }
    EXRCORE_TEST_RVAL (exr_decoding_destroy (f, &decoder));
}

////////////////////////////////////////

static const char* channels[] = {"R", "G", "B", "A", "H"};

static void
saveCPP (
    pixels&            p,
    const std::string& cppfilename,
    bool               tiled,
    int                xs,
    int                ys,
    exr_compression_t  comp,
    int                fw,
    int                fh,
    int                dwx,
    int                dwy)
{
    Header hdr (
        (Box2i (V2i (0, 0), V2i (fw - 1, fh - 1))),
        (Box2i (V2i (dwx, dwy), V2i (dwx + fw - 1, dwy + fh - 1))));

    hdr.compression ()         = (IMF::Compression) ((int) comp);
    hdr.zipCompressionLevel () = 4;
    EXRCORE_TEST (((const Header&) hdr).zipCompressionLevel () == 4);

    hdr.channels ().insert ("I", Channel (IMF::UINT, xs, ys));
    for (int c = 0; c < 5; ++c)
        hdr.channels ().insert (channels[c], Channel (IMF::HALF, xs, ys));
    hdr.channels ().insert ("F", Channel (IMF::FLOAT, xs, ys));
    {
        FrameBuffer fb;
        V2i         origin{dwx, dwy};
        fb.insert (
            "I",
            Slice::Make (
                IMF::UINT,
                p.i.data (),
                origin,
                fw,
                fh,
                0,
                4 * p._stride_x,
                xs,
                ys,
                0.0,
                false,
                false));
        fb.insert (
            "H",
            Slice::Make (
                IMF::HALF,
                p.h.data (),
                origin,
                fw,
                fh,
                0,
                2 * p._stride_x,
                xs,
                ys,
                0.0,
                false,
                false));
        fb.insert (
            "F",
            Slice::Make (
                IMF::FLOAT,
                p.f.data (),
                origin,
                fw,
                fh,
                0,
                4 * p._stride_x,
                xs,
                ys,
                0.0,
                false,
                false));

        for (int c = 0; c < 4; c++)
        {
            fb.insert (
                channels[c],
                Slice::Make (
                    IMF::HALF,
                    p.rgba[c].data (),
                    origin,
                    fw,
                    fh,
                    0,
                    2 * p._stride_x,
                    xs,
                    ys,
                    0.0,
                    false,
                    false));
        }

        if (tiled)
        {
            TileDescription td;
            hdr.setTileDescription (td);
            TiledOutputFile out (cppfilename.c_str (), hdr);
            out.setFrameBuffer (fb);
            out.writeTiles (
                0,
                static_cast<int> (
                    ceil (
                        static_cast<float> (fw) /
                        static_cast<float> (td.xSize)) -
                    1),
                0,
                static_cast<int> (
                    ceil (
                        static_cast<float> (fh) /
                        static_cast<float> (td.ySize)) -
                    1));
        }
        else
        {
            OutputFile out (cppfilename.c_str (), hdr);
            out.setFrameBuffer (fb);
            out.writePixels (fh);
        }
    }
}

////////////////////////////////////////

static void
loadCPP (
    pixels&            p,
    const std::string& filename,
    bool               tiled,
    int                fw,
    int                fh,
    int                dwx,
    int                dwy)
{
    InputFile in (filename.c_str ());
    {
        FrameBuffer fb;
        V2i         origin{dwx, dwy};
        fb.insert (
            "I",
            Slice::Make (
                IMF::UINT,
                p.i.data (),
                origin,
                fw,
                fh,
                0,
                4 * p._stride_x,
                in.header ().channels ()["I"].xSampling,
                in.header ().channels ()["I"].ySampling,
                0.0,
                false,
                false));
        fb.insert (
            "H",
            Slice::Make (
                IMF::HALF,
                p.h.data (),
                origin,
                fw,
                fh,
                0,
                2 * p._stride_x,
                in.header ().channels ()["H"].xSampling,
                in.header ().channels ()["H"].ySampling,
                0.0,
                false,
                false));

        for (int c = 0; c < 4; c++)
        {
            fb.insert (
                channels[c],
                Slice::Make (
                    IMF::HALF,
                    p.rgba[c].data (),
                    origin,
                    fw,
                    fh,
                    0,
                    2 * p._stride_x,
                    in.header ().channels ()[channels[c]].xSampling,
                    in.header ().channels ()[channels[c]].ySampling,
                    0.0,
                    false,
                    false));
        }
        fb.insert (
            "F",
            Slice::Make (
                IMF::FLOAT,
                p.f.data (),
                origin,
                fw,
                fh,
                0,
                4 * p._stride_x,
                in.header ().channels ()["F"].xSampling,
                in.header ().channels ()["F"].ySampling,
                0.0,
                false,
                false));

        in.setFrameBuffer (fb);
        in.readPixels (dwy, dwy + fh - 1);
    }
}

////////////////////////////////////////

static void
doWriteRead (
    pixels&            p,
    const std::string& filename,
    const std::string& cppfilename,
    bool               tiled,
    int                xs,
    int                ys,
    exr_compression_t  comp,
    const char*        pattern)
{
    exr_context_t             f;
    int                       partidx;
    int                       fw    = p._w * xs;
    int                       fh    = p._h * ys;
    int                       dwx   = IMG_DATA_X * xs;
    int                       dwy   = IMG_DATA_Y * ys;
    exr_context_initializer_t cinit = EXR_DEFAULT_CONTEXT_INITIALIZER;
    exr_attr_box2i_t          dataW;

    exr_set_default_zip_compression_level (-1);
    cinit.zip_level = 3;
    cinit.flags |= EXR_CONTEXT_FLAG_WRITE_LEGACY_HEADER;

    dataW.min.x = dwx;
    dataW.min.y = dwy;
    dataW.max.x = dwx + fw - 1;
    dataW.max.y = dwy + fh - 1;

    std::string codec;
    getCompressionNameFromId(Compression(comp), codec);

    std::cout << "  " << std::left << std::setw (9) << pattern
              << " tiled: " << std::setw (3) << (tiled ? "yes" : "no")
              << "  sampling " << xs << ", " << ys << "  comp "
              << codec << " (" << comp << ")" << std::endl;

    EXRCORE_TEST_RVAL (exr_start_write (
        &f, filename.c_str (), EXR_WRITE_FILE_DIRECTLY, &cinit));
    if (tiled)
    {
        EXRCORE_TEST_RVAL (
            exr_add_part (f, "tiled", EXR_STORAGE_TILED, &partidx));
    }
    else
    {
        EXRCORE_TEST_RVAL (
            exr_add_part (f, "scan", EXR_STORAGE_SCANLINE, &partidx));
    }

    EXRCORE_TEST_RVAL (
        exr_initialize_required_attr_simple (f, partidx, fw, fh, comp));
    EXRCORE_TEST_RVAL (exr_set_data_window (f, partidx, &dataW));

    int zlev;
    EXRCORE_TEST_RVAL (exr_get_zip_compression_level (f, partidx, &zlev));
    EXRCORE_TEST (zlev == 3);
    EXRCORE_TEST_RVAL (exr_set_zip_compression_level (f, partidx, 4));
    if (tiled)
    {
        EXRCORE_TEST_RVAL (exr_set_tile_descriptor (
            f, partidx, 32, 32, EXR_TILE_ONE_LEVEL, EXR_TILE_ROUND_DOWN));
    }

    EXRCORE_TEST_RVAL (exr_add_channel (
        f, partidx, "I", EXR_PIXEL_UINT, EXR_PERCEPTUALLY_LOGARITHMIC, xs, ys));

    for (int c = 0; c < 5; ++c)
    {
        EXRCORE_TEST_RVAL (exr_add_channel (
            f,
            partidx,
            channels[c],
            EXR_PIXEL_HALF,
            EXR_PERCEPTUALLY_LOGARITHMIC,
            xs,
            ys));
    }
    EXRCORE_TEST_RVAL (exr_add_channel (
        f,
        partidx,
        "F",
        EXR_PIXEL_FLOAT,
        EXR_PERCEPTUALLY_LOGARITHMIC,
        xs,
        ys));

    EXRCORE_TEST_RVAL (exr_write_header (f));
    if (tiled)
        doEncodeTile (f, p, xs, ys);
    else
        doEncodeScan (f, p, xs, ys);
    EXRCORE_TEST_RVAL (exr_finish (&f));

    try
    {
        saveCPP (p, cppfilename, tiled, xs, ys, comp, fw, fh, dwx, dwy);
    }
    catch (std::exception& e)
    {
        std::cerr << "ERROR saving " << cppfilename << ": " << e.what ()
                  << std::endl;
        EXRCORE_TEST_FAIL (saveCPP);
    }

#ifdef __linux
    if (0 != compare_files (filename.c_str (), cppfilename.c_str ()))
    {
        EXRCORE_TEST_FAIL (compare_files);
    }
#endif
    pixels restore    = p;
    pixels cpprestore = p;
    pixels cpploadc   = p;
    pixels cpploadcpp = p;

    restore.fillDead ();
    cpprestore.fillDead ();
    cpploadc.fillDead ();
    cpploadcpp.fillDead ();

    EXRCORE_TEST_RVAL (exr_start_read (&f, filename.c_str (), &cinit));
    if (tiled)
        doDecodeTile (f, restore, xs, ys);
    else
        doDecodeScan (f, restore, xs, ys);
    EXRCORE_TEST_RVAL (exr_finish (&f));

    EXRCORE_TEST_RVAL (exr_start_read (&f, cppfilename.c_str (), &cinit));
    if (tiled)
        doDecodeTile (f, cpprestore, xs, ys);
    else
        doDecodeScan (f, cpprestore, xs, ys);
    EXRCORE_TEST_RVAL (exr_finish (&f));

    try
    {
        loadCPP (cpploadcpp, cppfilename, tiled, fw, fh, dwx, dwy);
    }
    catch (std::exception& e)
    {
        std::cerr << "ERROR loading " << cppfilename << ": " << e.what ()
                  << std::endl;
        EXRCORE_TEST_FAIL (loadCPP);
    }

    try
    {
        loadCPP (cpploadc, filename, tiled, fw, fh, dwx, dwy);
    }
    catch (std::exception& e)
    {
        std::cerr << "ERROR loading " << filename << ": " << e.what ()
                  << std::endl;
        EXRCORE_TEST_FAIL (loadCPP);
    }

    {
        restore.compareExact (cpprestore, "C loaded C++", "C loaded C");
        cpploadcpp.compareExact (cpploadc, "C++ loaded C", "C++ loaded C++");
        restore.compareExact (cpploadc, "C++ loaded C", "C loaded C");
        restore.compareExact (cpploadcpp, "C++ loaded C++", "C loaded C");
    }

    switch (comp)
    {
        case EXR_COMPRESSION_NONE:
        case EXR_COMPRESSION_RLE:
        case EXR_COMPRESSION_ZIP:
        case EXR_COMPRESSION_ZIPS:
        case EXR_COMPRESSION_ZSTD:
            restore.compareExact (p, "orig", "C loaded C");
            break;
        case EXR_COMPRESSION_PIZ:
        case EXR_COMPRESSION_PXR24:
        case EXR_COMPRESSION_B44:
        case EXR_COMPRESSION_B44A:
        case EXR_COMPRESSION_DWAA:
        case EXR_COMPRESSION_DWAB:
            restore.compareClose (p, comp, "orig", "C loaded C");
            break;
        case EXR_COMPRESSION_LAST_TYPE:
        default:
            std::cerr << "Unknown compression type " << (int) (comp)
                      << std::endl;
            EXRCORE_TEST (false);
            break;
    }
    remove (filename.c_str ());
    remove (cppfilename.c_str ());
}

////////////////////////////////////////

static void
testWriteRead (
    pixels&            p,
    const std::string& tempdir,
    exr_compression_t  comp,
    const char*        pattern)
{
    std::string filename =
        tempdir + pattern + std::string ("_imf_test_comp.exr");
    std::string cppfilename =
        tempdir + pattern + std::string ("_imf_test_comp_cpp.exr");
    const int maxsampling = 2;
    for (int xs = 1; xs <= maxsampling; ++xs)
    {
        for (int ys = 1; ys <= maxsampling; ++ys)
        {
            doWriteRead (
                p, filename, cppfilename, false, xs, ys, comp, pattern);
            if (xs == 1 && ys == 1)
                doWriteRead (
                    p, filename, cppfilename, true, xs, ys, comp, pattern);
        }
    }
}

////////////////////////////////////////

static void
testComp (const std::string& tempdir, exr_compression_t comp)
{
    pixels p{IMG_WIDTH, IMG_HEIGHT, IMG_STRIDE_X};

    p.fillZero ();
    testWriteRead (p, tempdir, comp, "zeroes");
    p.fillPattern1 ();
    testWriteRead (p, tempdir, comp, "pattern1");
    p.fillPattern2 ();
    testWriteRead (p, tempdir, comp, "pattern2");
    p.fillRandom ();
    testWriteRead (p, tempdir, comp, "random");
}

////////////////////////////////////////

void
testHUF (const std::string& tempdir)
{
    uint64_t esize = internal_exr_huf_compress_spare_bytes ();
    uint64_t dsize = internal_exr_huf_decompress_spare_bytes ();
    // decsize 1 << 16 + 1
    // decsize 1 << 14
    EXRCORE_TEST (esize == 65537 * (8 + 8 + sizeof (uint64_t*) + 4));
    const uint64_t hufdecsize =
        (sizeof (uint32_t*) + sizeof (int32_t) + sizeof (uint32_t));
    // sizeof(FastHufDecoder) is bother to manually compute, just assume it's ok
    // if it's returning at least enough for the slow path
    EXRCORE_TEST (dsize >= (65537 * sizeof (uint64_t) + 16383 * hufdecsize));

    std::vector<uint8_t> hspare;

    hspare.resize (std::max (esize, dsize));
    pixels p{IMG_WIDTH, 1, IMG_STRIDE_X};

    p.fillZero ();
    std::vector<uint8_t> encoded;
    encoded.resize (IMG_WIDTH * 2 * 3 + 65536);
    uint64_t ebytes;
    EXRCORE_TEST_RVAL (internal_huf_compress (
        &ebytes,
        encoded.data (),
        encoded.size (),
        p.h.data (),
        IMG_WIDTH,
        hspare.data (),
        esize));
    std::vector<uint8_t> cppencoded;
    cppencoded.resize (IMG_WIDTH * 2 * 3 + 65536);

    uint64_t cppebytes =
        hufCompress (p.h.data (), IMG_WIDTH, (char*) (&cppencoded[0]));
    EXRCORE_TEST (ebytes == cppebytes);
    for (size_t i = 0; i < ebytes; ++i)
    {
        if (encoded[i] != cppencoded[i])
        {
            std::cerr << "Error: byte " << i << " differs between new (0x"
                      << std::hex << (int) encoded[i] << std::dec
                      << ") and old (0x" << std::hex << (int) cppencoded[i]
                      << std::dec << ")" << std::endl;
            EXRCORE_TEST (encoded[i] == cppencoded[i]);
        }
    }

    pixels decode = p;
    EXRCORE_TEST_RVAL (internal_huf_decompress (
        NULL,
        encoded.data (),
        ebytes,
        decode.h.data (),
        IMG_WIDTH,
        hspare.data (),
        dsize));
    for (size_t i = 0; i < IMG_WIDTH; ++i)
    {
        EXRCORE_TEST (decode.h[i] == p.h[i]);
    }

    p.fillPattern1 ();
    EXRCORE_TEST_RVAL (internal_huf_compress (
        &ebytes,
        encoded.data (),
        encoded.size (),
        p.h.data (),
        IMG_WIDTH,
        hspare.data (),
        esize));
    cppebytes = hufCompress (p.h.data (), IMG_WIDTH, (char*) (&cppencoded[0]));
    EXRCORE_TEST (ebytes == cppebytes);
    for (size_t i = 0; i < ebytes; ++i)
    {
        if (encoded[i] != cppencoded[i])
        {
            std::cerr << "Error: byte " << i << " differs between new (0x"
                      << std::hex << (int) encoded[i] << std::dec
                      << ") and old (0x" << std::hex << (int) cppencoded[i]
                      << std::dec << ")" << std::endl;
            EXRCORE_TEST (encoded[i] == cppencoded[i]);
        }
    }
    EXRCORE_TEST_RVAL (internal_huf_decompress (
        NULL,
        encoded.data (),
        ebytes,
        decode.h.data (),
        IMG_WIDTH,
        hspare.data (),
        dsize));
    for (size_t i = 0; i < IMG_WIDTH; ++i)
    {
        EXRCORE_TEST (decode.h[i] == p.h[i]);
    }

    p.fillRandom ();
    EXRCORE_TEST_RVAL (internal_huf_compress (
        &ebytes,
        encoded.data (),
        encoded.size (),
        p.h.data (),
        IMG_WIDTH,
        hspare.data (),
        esize));
    cppebytes = hufCompress (p.h.data (), IMG_WIDTH, (char*) (&cppencoded[0]));
    EXRCORE_TEST (ebytes == cppebytes);
    for (size_t i = 0; i < ebytes; ++i)
    {
        if (encoded[i] != cppencoded[i])
        {
            std::cerr << "Error: byte " << i << " differs between new (0x"
                      << std::hex << (int) encoded[i] << std::dec
                      << ") and old (0x" << std::hex << (int) cppencoded[i]
                      << std::dec << ")" << std::endl;
            EXRCORE_TEST (encoded[i] == cppencoded[i]);
        }
    }
    EXRCORE_TEST_RVAL (internal_huf_decompress (
        NULL,
        encoded.data (),
        ebytes,
        decode.h.data (),
        IMG_WIDTH,
        hspare.data (),
        dsize));
    for (size_t i = 0; i < IMG_WIDTH; ++i)
    {
        EXRCORE_TEST (decode.h[i] == p.h[i]);
    }

    //
    // A corrupt encoding table must be rejected while it is parsed, not
    // fed to the decode table half-initialized: hufUnpackEncTable() exits
    // early (before canonicalizing the table or updating the input
    // pointer / bit count) on a truncated table and on a zero-run that
    // overshoots [im, iM], so those results have to be checked.
    //
    {
        // truncated table: the first symbol claims length 1, then the
        // input ends mid-symbol
        std::vector<uint8_t> bad (22, 0);
        uint32_t              iM = one_from_native32 (100);
        uint32_t              nBits = one_from_native32 (16);
        std::memcpy (bad.data () + 4, &iM, 4);
        std::memcpy (bad.data () + 12, &nBits, 4);
        bad[20] = 0x04; // first 6 bits: raw code length 1
        EXRCORE_TEST_RVAL_FAIL (
            EXR_ERR_OUT_OF_MEMORY,
            internal_huf_decompress (
                NULL,
                bad.data (),
                bad.size (),
                decode.h.data (),
                4,
                hspare.data (),
                dsize));

        // zero-run overshooting the symbol range
        std::vector<uint8_t> bad2 (23, 0);
        iM    = one_from_native32 (10);
        nBits = one_from_native32 (16);
        std::memcpy (bad2.data () + 4, &iM, 4);
        std::memcpy (bad2.data () + 12, &nBits, 4);
        bad2[20] = 0xFC; // first 6 bits: LONG_ZEROCODE_RUN
        bad2[21] = 0xFF; // 8-bit run length 63 -> zerun 69 > iM + 1
        EXRCORE_TEST_RVAL_FAIL (
            EXR_ERR_CORRUPT_CHUNK,
            internal_huf_decompress (
                NULL,
                bad2.data (),
                bad2.size (),
                decode.h.data (),
                8,
                hspare.data (),
                dsize));
    }
}

////////////////////////////////////////

void
testNoCompression (const std::string& tempdir)
{
    testComp (tempdir, EXR_COMPRESSION_NONE);
}

void
testRLECompression (const std::string& tempdir)
{
    testComp (tempdir, EXR_COMPRESSION_RLE);
}

void
testZIPCompression (const std::string& tempdir)
{
    testComp (tempdir, EXR_COMPRESSION_ZIP);
}

void
testZIPSCompression (const std::string& tempdir)
{
    testComp (tempdir, EXR_COMPRESSION_ZIPS);
}

void
testPIZCompression (const std::string& tempdir)
{
    testComp (tempdir, EXR_COMPRESSION_PIZ);
}

void
testPXR24Compression (const std::string& tempdir)
{
    testComp (tempdir, EXR_COMPRESSION_PXR24);
}

// B44 stores UINT channels as-is, so a chunk with only UINT channels
// compresses to exactly its raw size. The reader then treats the chunk
// as uncompressed, so the encoder must store the original interleaved
// bytes rather than its per-channel scratch layout.
static void
testB44UintRoundTrip (const std::string& tempdir, exr_compression_t comp)
{
    const uint32_t a[2] = {1, 2}, b[2] = {3, 4};
    uint32_t       ar[2] = {0, 0}, br[2] = {0, 0};
    std::string    fn = tempdir + "b44_uint.exr";
    exr_context_t  f;
    int            partidx;
    int32_t        step;

    EXRCORE_TEST_RVAL (
        exr_start_write (&f, fn.c_str (), EXR_WRITE_FILE_DIRECTLY, NULL));
    EXRCORE_TEST_RVAL (
        exr_add_part (f, "scan", EXR_STORAGE_SCANLINE, &partidx));
    EXRCORE_TEST_RVAL (
        exr_initialize_required_attr_simple (f, partidx, 1, 2, comp));
    EXRCORE_TEST_RVAL (exr_add_channel (
        f, partidx, "A", EXR_PIXEL_UINT, EXR_PERCEPTUALLY_LOGARITHMIC, 1, 1));
    EXRCORE_TEST_RVAL (exr_add_channel (
        f, partidx, "B", EXR_PIXEL_UINT, EXR_PERCEPTUALLY_LOGARITHMIC, 1, 1));
    EXRCORE_TEST_RVAL (exr_write_header (f));
    EXRCORE_TEST_RVAL (exr_get_scanlines_per_chunk (f, partidx, &step));

    for (int y = 0; y < 2; y += step)
    {
        exr_chunk_info_t      cinfo;
        exr_encode_pipeline_t encoder = EXR_ENCODE_PIPELINE_INITIALIZER;

        EXRCORE_TEST_RVAL (
            exr_write_scanline_chunk_info (f, partidx, y, &cinfo));
        EXRCORE_TEST_RVAL (
            exr_encoding_initialize (f, partidx, &cinfo, &encoder));
        for (int c = 0; c < encoder.channel_count; ++c)
        {
            const uint32_t* src =
                (encoder.channels[c].channel_name[0] == 'A' ? a : b) + y;
            encoder.channels[c].encode_from_ptr   = (const uint8_t*) src;
            encoder.channels[c].user_pixel_stride = 4;
            encoder.channels[c].user_line_stride  = 4;
        }
        EXRCORE_TEST_RVAL (
            exr_encoding_choose_default_routines (f, partidx, &encoder));
        EXRCORE_TEST_RVAL (exr_encoding_run (f, partidx, &encoder));
        EXRCORE_TEST_RVAL (exr_encoding_destroy (f, &encoder));
    }
    EXRCORE_TEST_RVAL (exr_finish (&f));

    EXRCORE_TEST_RVAL (exr_start_read (&f, fn.c_str (), NULL));
    for (int y = 0; y < 2; y += step)
    {
        exr_chunk_info_t      cinfo;
        exr_decode_pipeline_t decoder = EXR_DECODE_PIPELINE_INITIALIZER;

        EXRCORE_TEST_RVAL (exr_read_scanline_chunk_info (f, 0, y, &cinfo));
        EXRCORE_TEST_RVAL (exr_decoding_initialize (f, 0, &cinfo, &decoder));
        for (int c = 0; c < decoder.channel_count; ++c)
        {
            uint32_t* dst =
                (decoder.channels[c].channel_name[0] == 'A' ? ar : br) + y;
            decoder.channels[c].decode_to_ptr     = (uint8_t*) dst;
            decoder.channels[c].user_pixel_stride = 4;
            decoder.channels[c].user_line_stride  = 4;
        }
        EXRCORE_TEST_RVAL (
            exr_decoding_choose_default_routines (f, 0, &decoder));
        EXRCORE_TEST_RVAL (exr_decoding_run (f, 0, &decoder));
        EXRCORE_TEST_RVAL (exr_decoding_destroy (f, &decoder));
    }
    EXRCORE_TEST_RVAL (exr_finish (&f));
    remove (fn.c_str ());

    EXRCORE_TEST (ar[0] == 1 && ar[1] == 2);
    EXRCORE_TEST (br[0] == 3 && br[1] == 4);
}

// A single tile that is 1 pixel wide and tall enough that the per-tile
// compressed buffer's allocation (sized off the whole, tiny, packed
// buffer) can be exceeded by the worst case 14-bytes-per-4x4-block B44
// encoding of a HALF channel before the uncompressed fallback has a
// chance to kick in. Regression test for a heap-buffer-overflow WRITE in
// compress_b44_impl() when encoding such a narrow, tall tile.
static void
testB44NarrowTallTile (const std::string& tempdir, exr_compression_t comp)
{
    const int   H  = 1835036;
    std::string fn = tempdir + "b44_narrow_tall.exr";

    exr_context_t f;
    int           partidx;

    std::vector<uint16_t> half_a (H), half_b (H), half_d (H);
    std::vector<uint32_t> uint_c (H);
    for (int i = 0; i < H; ++i)
    {
        // Non-flat, varying values so pack() emits 14-byte blocks
        // instead of taking the 3-byte flat-field shortcut.
        half_a[i] = (uint16_t) (0x3c00 + (i % 37));
        half_b[i] = (uint16_t) (0x3800 + (i % 53));
        uint_c[i] = (uint32_t) i;
        half_d[i] = (uint16_t) (0x3400 + (i % 29));
    }

    EXRCORE_TEST_RVAL (
        exr_start_write (&f, fn.c_str (), EXR_WRITE_FILE_DIRECTLY, NULL));
    EXRCORE_TEST_RVAL (
        exr_add_part (f, "tiled", EXR_STORAGE_TILED, &partidx));
    EXRCORE_TEST_RVAL (
        exr_initialize_required_attr_simple (f, partidx, 1, H, comp));
    EXRCORE_TEST_RVAL (exr_set_tile_descriptor (
        f, partidx, 1, H, EXR_TILE_ONE_LEVEL, EXR_TILE_ROUND_DOWN));
    EXRCORE_TEST_RVAL (exr_add_channel (
        f, partidx, "A", EXR_PIXEL_HALF, EXR_PERCEPTUALLY_LOGARITHMIC, 1, 1));
    EXRCORE_TEST_RVAL (exr_add_channel (
        f, partidx, "B", EXR_PIXEL_HALF, EXR_PERCEPTUALLY_LOGARITHMIC, 1, 1));
    EXRCORE_TEST_RVAL (exr_add_channel (
        f, partidx, "C", EXR_PIXEL_UINT, EXR_PERCEPTUALLY_LOGARITHMIC, 1, 1));
    EXRCORE_TEST_RVAL (exr_add_channel (
        f, partidx, "D", EXR_PIXEL_HALF, EXR_PERCEPTUALLY_LOGARITHMIC, 1, 1));
    EXRCORE_TEST_RVAL (exr_write_header (f));

    {
        exr_chunk_info_t      cinfo;
        exr_encode_pipeline_t encoder = EXR_ENCODE_PIPELINE_INITIALIZER;

        EXRCORE_TEST_RVAL (
            exr_write_tile_chunk_info (f, partidx, 0, 0, 0, 0, &cinfo));
        EXRCORE_TEST_RVAL (
            exr_encoding_initialize (f, partidx, &cinfo, &encoder));
        for (int c = 0; c < encoder.channel_count; ++c)
        {
            exr_coding_channel_info_t* ch  = encoder.channels + c;
            const uint8_t*              src = nullptr;

            switch (ch->channel_name[0])
            {
                case 'A': src = (const uint8_t*) half_a.data (); break;
                case 'B': src = (const uint8_t*) half_b.data (); break;
                case 'C': src = (const uint8_t*) uint_c.data (); break;
                default: src = (const uint8_t*) half_d.data (); break;
            }
            ch->encode_from_ptr   = src;
            ch->user_pixel_stride = ch->bytes_per_element;
            ch->user_line_stride  = ch->bytes_per_element;
        }
        EXRCORE_TEST_RVAL (
            exr_encoding_choose_default_routines (f, partidx, &encoder));
        EXRCORE_TEST_RVAL (exr_encoding_run (f, partidx, &encoder));
        EXRCORE_TEST_RVAL (exr_encoding_destroy (f, &encoder));
    }
    EXRCORE_TEST_RVAL (exr_finish (&f));

    std::vector<uint32_t> uint_c_r (H, 0);
    EXRCORE_TEST_RVAL (exr_start_read (&f, fn.c_str (), NULL));
    {
        exr_chunk_info_t      cinfo;
        exr_decode_pipeline_t decoder = EXR_DECODE_PIPELINE_INITIALIZER;

        EXRCORE_TEST_RVAL (
            exr_read_tile_chunk_info (f, 0, 0, 0, 0, 0, &cinfo));
        EXRCORE_TEST_RVAL (
            exr_decoding_initialize (f, 0, &cinfo, &decoder));
        for (int c = 0; c < decoder.channel_count; ++c)
        {
            exr_coding_channel_info_t* ch = decoder.channels + c;
            if (ch->channel_name[0] != 'C') continue;

            ch->decode_to_ptr     = (uint8_t*) uint_c_r.data ();
            ch->user_pixel_stride = ch->bytes_per_element;
            ch->user_line_stride  = ch->bytes_per_element;
        }
        EXRCORE_TEST_RVAL (
            exr_decoding_choose_default_routines (f, 0, &decoder));
        EXRCORE_TEST_RVAL (exr_decoding_run (f, 0, &decoder));
        EXRCORE_TEST_RVAL (exr_decoding_destroy (f, &decoder));
    }
    EXRCORE_TEST_RVAL (exr_finish (&f));
    remove (fn.c_str ());

    // The UINT channel is stored verbatim by B44, so it must round-trip
    // exactly whether or not the HALF channels ended up compressed or
    // fell back to the uncompressed path.
    EXRCORE_TEST (uint_c_r == uint_c);
}

void
testB44Compression (const std::string& tempdir)
{
    testB44UintRoundTrip (tempdir, EXR_COMPRESSION_B44);
    testB44NarrowTallTile (tempdir, EXR_COMPRESSION_B44);
    testComp (tempdir, EXR_COMPRESSION_B44);
}

void
testB44ACompression (const std::string& tempdir)
{
    testB44UintRoundTrip (tempdir, EXR_COMPRESSION_B44A);
    testB44NarrowTallTile (tempdir, EXR_COMPRESSION_B44A);
    testComp (tempdir, EXR_COMPRESSION_B44A);
}

void
testDWAACompression (const std::string& tempdir)
{
    testComp (tempdir, EXR_COMPRESSION_DWAA);
}

void
testDWABCompression (const std::string& tempdir)
{
    // Regression test for #2925: pre-compressed 8x8 RGB DWAB chunk must decode
    // to identical half bit patterns across AVX, SSE2, and scalar/arm64 paths.
    {
        static const uint8_t payload[73] = {
            0x78, 0xda, 0x5b, 0xb2, 0xd7, 0xdd, 0xfe, 0xb9, 0x33, 0xcb, 0xbe, 0xed, 0x07, 0x84, 0xad, 0x96, 0xec, 0xba, 0xb2, 0xce, 0xe8, 0x7f, 0x82, 0x29, 0xc3,
            0xff, 0x9d, 0x2b, 0xf5, 0x76, 0xee, 0x70, 0xea, 0x38, 0xf0, 0x51, 0x87, 0xe1, 0xff, 0x04, 0xf3, 0x85, 0xa6, 0xe1, 0xe6, 0x3e, 0xda, 0x05, 0xd6, 0x0c,
            0xff, 0x01, 0x25, 0xef, 0x16, 0x30, 0x78, 0xda, 0x01, 0x06, 0x00, 0xf9, 0xff, 0xfd, 0xc8, 0x25, 0xc2, 0x8c, 0x82, 0x0e, 0x50, 0x03, 0xbb};
        uint8_t chunk[88 + sizeof (payload)] = {0};
        chunk[0] = 1; chunk[24] = 56; chunk[32] = 17; chunk[64] = 23; chunk[72] = 3; chunk[80] = 1;
        memcpy (chunk + 88, payload, sizeof (payload));
        std::string   fn = tempdir + "dwab_parity.exr";
        exr_context_t f; int part;
        EXRCORE_TEST_RVAL (exr_start_write (&f, fn.c_str (), EXR_WRITE_FILE_DIRECTLY, NULL));
        EXRCORE_TEST_RVAL (exr_add_part (f, "scan", EXR_STORAGE_SCANLINE, &part));
        EXRCORE_TEST_RVAL (exr_initialize_required_attr_simple (f, part, 8, 8, EXR_COMPRESSION_DWAB));
        for (const char* ch : {"R", "G", "B"})
            EXRCORE_TEST_RVAL (exr_add_channel (f, part, ch, EXR_PIXEL_HALF, EXR_PERCEPTUALLY_LOGARITHMIC, 1, 1));
        EXRCORE_TEST_RVAL (exr_write_header (f));
        EXRCORE_TEST_RVAL (exr_write_scanline_chunk (f, part, 0, chunk, sizeof (chunk)));
        EXRCORE_TEST_RVAL (exr_finish (&f));
        uint16_t px[192] = {0}; exr_chunk_info_t ci;
        exr_decode_pipeline_t dec = EXR_DECODE_PIPELINE_INITIALIZER;
        EXRCORE_TEST_RVAL (exr_start_read (&f, fn.c_str (), NULL));
        EXRCORE_TEST_RVAL (exr_read_scanline_chunk_info (f, 0, 0, &ci));
        EXRCORE_TEST_RVAL (exr_decoding_initialize (f, 0, &ci, &dec));
        for (int c = 0; c < 3; ++c) {
            dec.channels[c].decode_to_ptr = (uint8_t*) (px + c * 64);
            dec.channels[c].user_pixel_stride = 2; dec.channels[c].user_line_stride = 16;
        }
        EXRCORE_TEST_RVAL (exr_decoding_choose_default_routines (f, 0, &dec));
        EXRCORE_TEST_RVAL (exr_decoding_run (f, 0, &dec));
        EXRCORE_TEST_RVAL (exr_decoding_destroy (f, &dec));
        EXRCORE_TEST_RVAL (exr_finish (&f));
        remove (fn.c_str ());
        uint64_t h = 14695981039346656037ULL;
        for (uint16_t v : px) h = (h ^ v) * 1099511628211ULL;
        EXRCORE_TEST (h == 0x78e0db1b6579df8eULL);
    }
    testComp (tempdir, EXR_COMPRESSION_DWAB);
}

struct ht_channel_map_tests {
    exr_coding_channel_info_t   channels[6];
    int                         channel_count;
    bool                        pass;
    int                         rgb_index[3];
};

void
testHTChannelMap (const std::string& tempdir)
{
    std::vector<CodestreamChannelInfo> cs_to_file_ch;
    ht_channel_map_tests               tests[] = {
        {{{"R"}, {"G"}, {"B"}}, 3, true, {0, 1, 2}},
        {{{"r"}, {"G"}, {"b"}}, 3, true, {0, 1, 2}},
        {{{"B"}, {"G"}, {"R"}}, 3, true, {2, 1, 0}},
        {{{"red"}, {"green"}, {"blue"}}, 3, true, {0, 1, 2}},
        {{{"Red"}, {"Green"}, {"Blue"}, {"alpha"}}, 4, true, {0, 1, 2}},
        {{{"hello.R"}, {"hello.G"}, {"hello.B"}}, 3, true, {0, 1, 2}},
        {{{"hello.R"}, {"bye.R"}, {"hello.G"}, {"bye.R"}, {"hello.B"}, {"bye.B"}}, 6, true, {0, 2, 4}},
        {{{"red"}, {"green"}, {"blue"}}, 3, true, {0, 1, 2}},
        /* the following are expected to fail */
        {{{"redqueen"}, {"greens"}, {"blueberry"}}, 3, false, {0, 1, 2}},
        {{{"hello.R"}, {"bye.G"}, {"hello.B"}}, 3, false, {0, 2, 4}},
    };
    size_t test_count = sizeof(tests) / sizeof(ht_channel_map_tests);

    for (size_t i = 0; i < test_count; i++)
    {
        EXRCORE_TEST (
            make_channel_map (
                tests[i].channel_count, tests[i].channels, cs_to_file_ch) ==
            tests[i].pass);
        if (tests[i].pass)
        {
            for (size_t j = 0; j < 3; j++)
            {
                EXRCORE_TEST (
                    tests[i].rgb_index[j] == cs_to_file_ch[j].file_index);
            }
        }
    }

    exr_coding_channel_info_t channels_1[] = {
        { "R" }, { "G" }, { "B" }
    };

    exr_coding_channel_info_t channels_2[] = {
        { "R" }, { "G" }, { "1.B" }
    };

    EXRCORE_TEST (make_channel_map (3, channels_1, cs_to_file_ch));
    EXRCORE_TEST (! make_channel_map (3, channels_2, cs_to_file_ch));
}

static bool
read_header_throws (void* buffer, size_t max_sz)
{
    std::vector<CodestreamChannelInfo> map;
    HeaderMagic                        magic;
    try
    {
        read_header (buffer, max_sz, map, magic);
        return false;
    }
    catch (...)
    {
        return true;
    }
}

static bool
write_header_throws_range (
    uint8_t* buffer, size_t max_sz, const std::vector<CodestreamChannelInfo>& map)
{
    try
    {
        write_header (buffer, max_sz, map, HeaderMagic::V1);
        return false;
    }
    catch (const std::range_error&)
    {
        return true;
    }
}

static void
testHTSmallChunkUncompressed (
    const std::string& tempdir, exr_compression_t comp, exr_pixel_type_t type)
{
    /* a 1x1 image with one HALF or FLOAT channel is smaller than the
     * HTJ2K chunk header, so the chunk is stored uncompressed */
    uint8_t               src[4] = {1, 2, 3, 4};
    std::string           fn     = tempdir + "ht_small_chunk.exr";
    exr_context_t         f;
    int                   partidx;
    exr_chunk_info_t      cinfo;
    exr_encode_pipeline_t encoder = EXR_ENCODE_PIPELINE_INITIALIZER;

    EXRCORE_TEST_RVAL (
        exr_start_write (&f, fn.c_str (), EXR_WRITE_FILE_DIRECTLY, NULL));
    EXRCORE_TEST_RVAL (
        exr_add_part (f, "scan", EXR_STORAGE_SCANLINE, &partidx));
    EXRCORE_TEST_RVAL (
        exr_initialize_required_attr_simple (f, partidx, 1, 1, comp));
    EXRCORE_TEST_RVAL (exr_add_channel (
        f, partidx, "Y", type, EXR_PERCEPTUALLY_LOGARITHMIC, 1, 1));
    EXRCORE_TEST_RVAL (exr_write_header (f));
    EXRCORE_TEST_RVAL (exr_write_scanline_chunk_info (f, partidx, 0, &cinfo));
    EXRCORE_TEST_RVAL (exr_encoding_initialize (f, partidx, &cinfo, &encoder));
    encoder.channels[0].encode_from_ptr   = src;
    encoder.channels[0].user_pixel_stride = type == EXR_PIXEL_HALF ? 2 : 4;
    encoder.channels[0].user_line_stride  = type == EXR_PIXEL_HALF ? 2 : 4;
    EXRCORE_TEST_RVAL (
        exr_encoding_choose_default_routines (f, partidx, &encoder));
    EXRCORE_TEST_RVAL (exr_encoding_run (f, partidx, &encoder));

    EXRCORE_TEST (encoder.compressed_bytes == encoder.packed_bytes);

    EXRCORE_TEST_RVAL (exr_encoding_destroy (f, &encoder));
    EXRCORE_TEST_RVAL (exr_finish (&f));
    remove (fn.c_str ());
}

void
testHTHeaderBounds (const std::string& tempdir)
{

    exr_coding_channel_info_t channels[] = {
        { "R" }, { "G" }, { "B" }
    };
    std::vector<CodestreamChannelInfo> cs_to_file_ch;
    EXRCORE_TEST (make_channel_map (3, channels, cs_to_file_ch));

    uint8_t buf[64];
    const size_t hdr_sz =
        write_header (buf, sizeof (buf), cs_to_file_ch, HeaderMagic::V1);
    EXRCORE_TEST (hdr_sz > HEADER_SZ);

    std::vector<CodestreamChannelInfo> read_map;
    HeaderMagic                        read_magic = HeaderMagic::V2;
    EXRCORE_TEST (read_header (buf, hdr_sz, read_map, read_magic) == hdr_sz);
    EXRCORE_TEST (read_map.size () == 3);
    EXRCORE_TEST (read_magic == HeaderMagic::V1);

    /* HeaderMagic::V2 round-trips */
    uint8_t buf_v2[64];
    EXRCORE_TEST (
        write_header (buf_v2, sizeof (buf_v2), cs_to_file_ch, HeaderMagic::V2) ==
        hdr_sz);
    std::vector<CodestreamChannelInfo> read_map_v2;
    EXRCORE_TEST (
        read_header (buf_v2, hdr_sz, read_map_v2, read_magic) == hdr_sz);
    EXRCORE_TEST (read_magic == HeaderMagic::V2);

    /* unknown magic numbers are rejected */
    uint8_t bad_magic[64];
    memcpy (bad_magic, buf, hdr_sz);
    bad_magic[1] = 'X';
    EXRCORE_TEST (read_header_throws (bad_magic, hdr_sz));

    EXRCORE_TEST (read_header_throws (buf, hdr_sz - 1));

    uint8_t bad_plen[64];
    memcpy (bad_plen, buf, hdr_sz);
    bad_plen[2] = 0xff;
    bad_plen[3] = 0xff;
    bad_plen[4] = 0xff;
    bad_plen[5] = 0xf0;
    EXRCORE_TEST (read_header_throws (bad_plen, sizeof (bad_plen)));

    uint8_t bad_nch[64];
    memcpy (bad_nch, buf, hdr_sz);
    bad_nch[HEADER_SZ]     = 0;
    bad_nch[HEADER_SZ + 1] = 32;
    EXRCORE_TEST (read_header_throws (bad_nch, hdr_sz));

    /* channel maps with an out of range file_index are rejected */
    uint8_t bad_index[64];
    memcpy (bad_index, buf, hdr_sz);
    bad_index[HEADER_SZ + 4] = 0xff;
    bad_index[HEADER_SZ + 5] = 0xff;
    EXRCORE_TEST (read_header_throws (bad_index, hdr_sz));

    /* chunks smaller than the header (e.g. a single HALF or FLOAT
     * sample) must be rejected, so the encoder falls back to storing
     * the chunk uncompressed */
    for (size_t sz = 0; sz < hdr_sz; sz++)
        EXRCORE_TEST (write_header_throws_range (buf, sz, cs_to_file_ch));

    /* and end to end, the encoder stores such chunks uncompressed */
    testHTSmallChunkUncompressed (
        tempdir, EXR_COMPRESSION_HTJ2K256, EXR_PIXEL_HALF);
    testHTSmallChunkUncompressed (
        tempdir, EXR_COMPRESSION_HTJ2K256, EXR_PIXEL_FLOAT);
    testHTSmallChunkUncompressed (
        tempdir, EXR_COMPRESSION_HTJ2K32, EXR_PIXEL_HALF);
    testHTSmallChunkUncompressed (
        tempdir, EXR_COMPRESSION_HTJ2K32, EXR_PIXEL_FLOAT);
}

void
testZstdCompression (const std::string& tempdir)
{
    testComp (tempdir, EXR_COMPRESSION_ZSTD);
}

void
testDeepNoCompression (const std::string& tempdir)
{}

void
testDeepZIPCompression (const std::string& tempdir)
{}

void
testDeepZIPSCompression (const std::string& tempdir)
{}

void
testDeepZstdCompression (const std::string& tempdir)
{}
