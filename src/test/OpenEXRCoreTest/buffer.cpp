// SPDX-License-Identifier: BSD-3-Clause
// Copyright Contributors to the OpenEXR Project.

// Windows specific addition to prevent the indirect import of the redefined min/max macros
#if defined _WIN32 || defined _WIN64
#    ifdef NOMINMAX
#        undef NOMINMAX
#    endif
#    define NOMINMAX
#endif

#include "openexr.h"

#include "test_value.h"
#include <vector>

void
testBufferCompression (const std::string& tempdir)
{
    size_t bc0   = exr_compress_max_buffer_size (0);
    size_t bc128 = exr_compress_max_buffer_size (128);
    if (bc0 < 9) EXRCORE_TEST_FAIL (bc0 < 9);
    if (bc128 < 128 + 9) EXRCORE_TEST_FAIL (bc0 < 9);
    std::cout << "Max Buffer Size (0): " << bc0 << std::endl;
    std::cout << "Max Buffer Size (128): " << bc128 << std::endl;

    std::vector<char> buf, cbuf;
    buf = {'O', 'p', 'e', 'n', 'E', 'X', 'R'};
    cbuf.resize (exr_compress_max_buffer_size (buf.size ()));
    size_t outsz;
    EXRCORE_TEST_RVAL (exr_compress_buffer (
        nullptr, 9, buf.data (), buf.size (), &cbuf[0], cbuf.size (), &outsz));
    std::cout << "compressed size: " << outsz << std::endl;
    EXRCORE_TEST_RVAL (exr_uncompress_buffer (
        nullptr, cbuf.data (), outsz, &buf[0], buf.size (), &outsz));
    std::cout << "uncompressed size: " << outsz << std::endl;
    if (buf[0] != 'O') EXRCORE_TEST_FAIL (buf[0] != 'O');
}

void
testRleBufferCompression (const std::string& tempdir)
{
    //
    // exr_rle_compress_buffer() must not write more than out_bytes_avail
    // bytes, however little room it is given. A sequence with no repeats
    // forces the encoder to emit maximum length literal runs.
    //

    const char        fill  = static_cast<char> (0xAA);
    const size_t      guard = 256;
    std::vector<char> in (256);
    for (size_t i = 0; i < in.size (); ++i)
        in[i] = static_cast<char> (i * 7 + 1);

    const size_t avails[] = {1, 2, 3, 64, 127, 128, 129, 255};
    for (size_t a = 0; a < sizeof (avails) / sizeof (avails[0]); ++a)
    {
        size_t            avail = avails[a];
        std::vector<char> out (avail + guard, fill);

        size_t n = exr_rle_compress_buffer (
            in.size (), in.data (), out.data (), avail);

        if (n > avail) EXRCORE_TEST_FAIL (n > avail);
        for (size_t i = avail; i < out.size (); ++i)
            if (out[i] != fill) EXRCORE_TEST_FAIL (out[i] != fill);
    }

    //
    // With enough room the same data still round trips.
    //

    std::vector<char> out (exr_compress_max_buffer_size (in.size ()), fill);
    size_t            n = exr_rle_compress_buffer (
        in.size (), in.data (), out.data (), out.size ());
    EXRCORE_TEST (n > 0 && n <= out.size ());

    std::vector<char> back (in.size (), 0);
    size_t            un =
        exr_rle_uncompress_buffer (n, back.size (), out.data (), back.data ());
    EXRCORE_TEST (un == in.size ());
    EXRCORE_TEST (back == in);
}
