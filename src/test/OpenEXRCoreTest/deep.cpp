// SPDX-License-Identifier: BSD-3-Clause
// Copyright Contributors to the OpenEXR Project.

#include "read.h"

#include "test_value.h"

#include "openexr.h"

#include "ImfArray.h"
#include "ImfChannelList.h"
#include "ImfDeepFrameBuffer.h"
#include "ImfDeepScanLineInputFile.h"
#include "ImfDeepScanLineOutputFile.h"
#include "ImfDeepTiledInputFile.h"
#include "ImfDeepTiledOutputFile.h"
#include "ImfPartType.h"
#include "../../lib/OpenEXRCore/internal_xdr.h"
#include <cstring>
#include <fstream>
#include <random>
#include <vector>

namespace IMF = OPENEXR_IMF_NAMESPACE;
using namespace IMF;
using namespace IMATH_NAMESPACE;

namespace
{

static void
err_cb (exr_const_context_t f, int code, const char* msg)
{
    std::cerr << "err_cb ERROR " << code << ": " << msg << std::endl;
}

//
// Error handler that records (code, message) pairs into the vector pointed
// to by the context's user data, so tests can assert which layer reported a
// corruption.
//
static void
recording_err_cb (exr_const_context_t ctxt, int code, const char* msg)
{
    void* ud = NULL;
    if (exr_get_user_data (ctxt, &ud) == EXR_ERR_SUCCESS && ud)
    {
        auto* log =
            static_cast<std::vector<std::pair<int, std::string>>*> (ud);
        log->push_back (std::make_pair (code, std::string (msg)));
    }
}

const int width  = 273;
const int height = 169;
const int minX   = 10;
const int minY   = 11;
const Box2i
    dataWindow (V2i (minX, minY), V2i (minX + width - 1, minY + height - 1));
const Box2i
    displayWindow (V2i (0, 0), V2i (minX + width * 2, minY + height * 2));

std::vector<int>               channelTypes;
Array2D<unsigned int>          sampleCountScans;
Array2D<Array2D<unsigned int>> sampleCountTiles;
Header                         header;

void
generateRandomScanFile (
    const std::string& filename, int channelCount, Compression compression)
{
    std::cout << "  generating deep scanline file '" << filename
              << "' compression " << compression << std::endl;
    header = Header (
        displayWindow,
        dataWindow,
        1,
        IMATH_NAMESPACE::V2f (0, 0),
        1,
        INCREASING_Y,
        compression);

    std::default_random_engine generator;
    auto                       generate_random_int = [&] (int range) -> int {
        std::uniform_int_distribution<int> distribution (0, range - 1);
        return distribution (generator);
    };
    //
    // Add channels.
    //

    channelTypes.clear ();

    for (int i = 0; i < channelCount; i++)
    {
        int               type = generate_random_int (3);
        std::stringstream ss;
        ss << i;
        std::string str = ss.str ();
        if (type == 0) header.channels ().insert (str, Channel (IMF::UINT));
        if (type == 1) header.channels ().insert (str, Channel (IMF::HALF));
        if (type == 2) header.channels ().insert (str, Channel (IMF::FLOAT));
        channelTypes.push_back (type);
    }

    header.setType (DEEPSCANLINE);

    Array<Array2D<void*>> data (channelCount);
    for (int i = 0; i < channelCount; i++)
        data[i].resizeErase (height, width);

    sampleCountScans.resizeErase (height, width);

    remove (filename.c_str ());
    DeepScanLineOutputFile file (filename.c_str (), header, 8);

    DeepFrameBuffer frameBuffer;

    frameBuffer.insertSampleCountSlice (Slice (
        IMF::UINT, // type // 7
        (char*) (&sampleCountScans[0][0] - dataWindow.min.x -
                 dataWindow.min.y * width), // base
        sizeof (unsigned int) * 1,          // xStride
        sizeof (unsigned int) * width));    // yStride

    for (int i = 0; i < channelCount; i++)
    {
        PixelType type = NUM_PIXELTYPES;
        if (channelTypes[i] == 0) type = IMF::UINT;
        if (channelTypes[i] == 1) type = IMF::HALF;
        if (channelTypes[i] == 2) type = IMF::FLOAT;

        std::stringstream ss;
        ss << i;
        std::string str = ss.str ();

        int sampleSize = 0;
        if (channelTypes[i] == 0) sampleSize = sizeof (unsigned int);
        if (channelTypes[i] == 1) sampleSize = sizeof (half);
        if (channelTypes[i] == 2) sampleSize = sizeof (float);

        int pointerSize = sizeof (char*);

        frameBuffer.insert (
            str, // name // 6
            DeepSlice (
                type, // type // 7
                (char*) (&data[i][0][0] - dataWindow.min.x -
                         dataWindow.min.y * width), // base // 8
                pointerSize * 1,                    // xStride// 9
                pointerSize * width,                // yStride// 10
                sampleSize));                       // sampleStride
    }

    file.setFrameBuffer (frameBuffer);

    for (int i = 0; i < height; i++)
    {
        //
        // Fill in data at the last minute.
        //

        for (int j = 0; j < width; j++)
        {
            sampleCountScans[i][j] = generate_random_int (10) + 1;
            for (int k = 0; k < channelCount; k++)
            {
                if (channelTypes[k] == 0)
                    data[k][i][j] = new unsigned int[sampleCountScans[i][j]];
                if (channelTypes[k] == 1)
                    data[k][i][j] = new half[sampleCountScans[i][j]];
                if (channelTypes[k] == 2)
                    data[k][i][j] = new float[sampleCountScans[i][j]];
                for (unsigned int l = 0; l < sampleCountScans[i][j]; l++)
                {
                    if (channelTypes[k] == 0)
                        ((unsigned int*) data[k][i][j])[l] =
                            (i * width + j) % 2049;
                    if (channelTypes[k] == 1)
                        ((half*) data[k][i][j])[l] = (i * width + j) % 2049;
                    if (channelTypes[k] == 2)
                        ((float*) data[k][i][j])[l] = (i * width + j) % 2049;
                }
            }
        }
    }

    file.writePixels (height);

    for (int i = 0; i < height; i++)
        for (int j = 0; j < width; j++)
            for (int k = 0; k < channelCount; k++)
            {
                if (channelTypes[k] == 0)
                    delete[] (unsigned int*) data[k][i][j];
                if (channelTypes[k] == 1) delete[] (half*) data[k][i][j];
                if (channelTypes[k] == 2) delete[] (float*) data[k][i][j];
            }

    std::cout << "  --> done" << std::endl;
}

void
generateRandomTileFile (
    const std::string& filename, int channelCount, Compression compression)
{
    std::cout << "  generating deep tiled file '" << filename
              << "' compression " << compression << std::endl;
    header = Header (
        displayWindow,
        dataWindow,
        1,
        IMATH_NAMESPACE::V2f (0, 0),
        1,
        INCREASING_Y,
        compression);

    constexpr bool             relativeCoords = false;
    std::default_random_engine generator;
    auto                       generate_random_int = [&] (int range) -> int {
        std::uniform_int_distribution<int> distribution (0, range - 1);
        return distribution (generator);
    };
    //
    // Add channels.
    //

    channelTypes.clear ();

    for (int i = 0; i < channelCount; i++)
    {
        int               type = generate_random_int (3);
        std::stringstream ss;
        ss << i;
        std::string str = ss.str ();
        if (type == 0) header.channels ().insert (str, Channel (IMF::UINT));
        if (type == 1) header.channels ().insert (str, Channel (IMF::HALF));
        if (type == 2) header.channels ().insert (str, Channel (IMF::FLOAT));
        channelTypes.push_back (type);
    }

    header.setType (DEEPTILE);
    header.setTileDescription (TileDescription (
        generate_random_int (width) + 1,
        generate_random_int (height) + 1,
        RIPMAP_LEVELS));

    //
    // Set up the output file
    //
    remove (filename.c_str ());
    DeepTiledOutputFile file (filename.c_str (), header, 8);

    DeepFrameBuffer frameBuffer;

    Array<Array2D<void*>> data (channelCount);
    for (int i = 0; i < channelCount; i++)
        data[i].resizeErase (height, width);

    Array2D<unsigned int> sampleCount;
    sampleCount.resizeErase (height, width);

    std::cout << "   tileSizeX " << file.tileXSize () << "   tileSizeY "
              << file.tileYSize () << std::endl;

    sampleCountTiles.resizeErase (file.numYLevels (), file.numXLevels ());
    for (int i = 0; i < sampleCountTiles.height (); i++)
        for (int j = 0; j < sampleCountTiles.width (); j++)
            sampleCountTiles[i][j].resizeErase (height, width);

    int memOffset;
    if (relativeCoords)
        memOffset = 0;
    else
        memOffset = dataWindow.min.x + dataWindow.min.y * width;

    frameBuffer.insertSampleCountSlice (Slice (
        IMF::UINT,
        (char*) (&sampleCount[0][0] - memOffset),
        sizeof (unsigned int) * 1,
        sizeof (unsigned int) * width,
        1,
        1,
        0,
        relativeCoords,
        relativeCoords));

    for (int i = 0; i < channelCount; i++)
    {
        PixelType type = NUM_PIXELTYPES;
        if (channelTypes[i] == 0) type = IMF::UINT;
        if (channelTypes[i] == 1) type = IMF::HALF;
        if (channelTypes[i] == 2) type = IMF::FLOAT;

        std::stringstream ss;
        ss << i;
        std::string str = ss.str ();

        int sampleSize = 0;
        if (channelTypes[i] == 0) sampleSize = sizeof (unsigned int);
        if (channelTypes[i] == 1) sampleSize = sizeof (half);
        if (channelTypes[i] == 2) sampleSize = sizeof (float);

        int pointerSize = sizeof (char*);

        frameBuffer.insert (
            str,
            DeepSlice (
                type,
                (char*) (&data[i][0][0] - memOffset),
                pointerSize * 1,
                pointerSize * width,
                sampleSize,
                1,
                1,
                0,
                relativeCoords,
                relativeCoords));
    }

    file.setFrameBuffer (frameBuffer);

    for (int ly = 0; ly < file.numYLevels (); ly++)
        for (int lx = 0; lx < file.numXLevels (); lx++)
        {
            Box2i dataWindowL = file.dataWindowForLevel (lx, ly);

            for (int j = 0; j < file.numYTiles (ly); j++)
            {
                for (int i = 0; i < file.numXTiles (lx); i++)
                {
                    Box2i box = file.dataWindowForTile (i, j, lx, ly);
                    for (int y = box.min.y; y <= box.max.y; y++)
                        for (int x = box.min.x; x <= box.max.x; x++)
                        {
                            int dwy = y - dataWindowL.min.y;
                            int dwx = x - dataWindowL.min.x;
                            sampleCount[dwy][dwx] =
                                generate_random_int (10) + 1;
                            sampleCountTiles[ly][lx][dwy][dwx] =
                                sampleCount[dwy][dwx];
                            for (int k = 0; k < channelCount; k++)
                            {
                                if (channelTypes[k] == 0)
                                    data[k][dwy][dwx] =
                                        new unsigned int[sampleCount[dwy][dwx]];
                                if (channelTypes[k] == 1)
                                    data[k][dwy][dwx] =
                                        new half[sampleCount[dwy][dwx]];
                                if (channelTypes[k] == 2)
                                    data[k][dwy][dwx] =
                                        new float[sampleCount[dwy][dwx]];
                                for (unsigned int l = 0;
                                     l < sampleCount[dwy][dwx];
                                     l++)
                                {
                                    if (channelTypes[k] == 0)
                                        ((unsigned int*) data[k][dwy][dwx])[l] =
                                            (dwy * width + dwx) % 2049;
                                    if (channelTypes[k] == 1)
                                        ((half*) data[k][dwy][dwx])[l] =
                                            (dwy * width + dwx) % 2049;
                                    if (channelTypes[k] == 2)
                                        ((float*) data[k][dwy][dwx])[l] =
                                            (dwy * width + dwx) % 2049;
                                }
                            }
                        }
                }
            }

            file.writeTiles (
                0, file.numXTiles (lx) - 1, 0, file.numYTiles (ly) - 1, lx, ly);

            for (int i = 0; i < file.levelHeight (ly); i++)
                for (int j = 0; j < file.levelWidth (lx); j++)
                    for (int k = 0; k < channelCount; k++)
                    {
                        if (channelTypes[k] == 0)
                            delete[] (unsigned int*) data[k][i][j];
                        if (channelTypes[k] == 1)
                            delete[] (half*) data[k][i][j];
                        if (channelTypes[k] == 2)
                            delete[] (float*) data[k][i][j];
                    }
        }
    std::cout << "   --> done" << std::endl;
}

} // namespace

void
testOpenDeep (const std::string& tempdir)
{
    std::string fn = tempdir;

    exr_context_t             f;
    exr_context_initializer_t cinit = EXR_DEFAULT_CONTEXT_INITIALIZER;
    cinit.error_handler_fn          = &err_cb;

    fn += "randomtempdeep.exr";

    int         chancounts[] = {1, 3, 10, 0};
    Compression comps[] = {NO_COMPRESSION, RLE_COMPRESSION, ZIPS_COMPRESSION};
    for (int c = 0; chancounts[c] > 0; ++c)
    {
        for (int cp = 0; cp < 3; ++cp)
        {
            generateRandomScanFile (fn, chancounts[c], comps[cp]);
            try
            {
                DeepScanLineInputFile file (fn.c_str (), 8);
            }
            catch (std::exception& e)
            {
                std::cerr << "ERROR: c++ unable to open generated deep scane"
                          << e.what () << std::endl;
            }

            EXRCORE_TEST_RVAL (exr_start_read (&f, fn.c_str (), &cinit));
            exr_finish (&f);
            generateRandomTileFile (fn, chancounts[c], comps[cp]);
            EXRCORE_TEST_RVAL (exr_start_read (&f, fn.c_str (), &cinit));
            exr_finish (&f);
        }
    }
    remove (fn.c_str ());
}

void
testReadDeep (const std::string& tempdir)
{
    std::string fn = tempdir;

    exr_context_t             f;
    exr_context_initializer_t cinit = EXR_DEFAULT_CONTEXT_INITIALIZER;
    cinit.error_handler_fn          = &err_cb;

    fn += "randomtempdeep.exr";

    int         chancounts[] = {1, 3, 10, 0};
    Compression comps[] = {NO_COMPRESSION, RLE_COMPRESSION, ZIPS_COMPRESSION};
    std::vector<uint8_t> packed;
    std::vector<uint8_t> sampdata;
    exr_chunk_info_t     cinfo;

    for (int c = 0; chancounts[c] > 0; ++c)
    {
        for (int cp = 0; cp < 3; ++cp)
        {
            generateRandomScanFile (fn, chancounts[c], comps[cp]);
            try
            {
                DeepScanLineInputFile file (fn.c_str (), 8);
            }
            catch (std::exception& e)
            {
                std::cerr << "ERROR: c++ unable to open generated deep scane"
                          << e.what () << std::endl;
            }

            EXRCORE_TEST_RVAL (exr_start_read (&f, fn.c_str (), &cinit));

            EXRCORE_TEST_RVAL (
                exr_read_scanline_chunk_info (f, 0, minY + height / 2, &cinfo));
            packed.resize (cinfo.packed_size);
            sampdata.resize (cinfo.sample_count_table_size);
            EXRCORE_TEST_RVAL (
                exr_read_deep_chunk (f, 0, &cinfo, &packed[0], &sampdata[0]));
            if (comps[cp] == NO_COMPRESSION)
            {
                // The table is returned as stored in the file, i.e.
                // little-endian, so decode it explicitly rather than
                // reinterpreting it as host-order integers.
                size_t   N    = sampdata.size () / sizeof (uint32_t);
                auto     le32 = [&] (size_t i) -> uint32_t {
                    const uint8_t* b = sampdata.data () + i * 4;
                    return uint32_t (b[0]) | (uint32_t (b[1]) << 8) |
                           (uint32_t (b[2]) << 16) | (uint32_t (b[3]) << 24);
                };
                EXRCORE_TEST (N == width);
                size_t bps = 0;
                for (auto& c: channelTypes)
                {
                    if (c == 0) bps += sizeof (uint32_t);
                    if (c == 1) bps += sizeof (uint16_t);
                    if (c == 2) bps += sizeof (float);
                }
                EXRCORE_TEST (packed.size () == le32 (N - 1) * bps);
            }

            EXRCORE_TEST_RVAL (
                exr_read_scanline_chunk_info (f, 0, minY + height / 4, &cinfo));
            packed.resize (cinfo.packed_size);
            sampdata.resize (cinfo.sample_count_table_size);
            // we support reading the two bits separately
            EXRCORE_TEST_RVAL (
                exr_read_deep_chunk (f, 0, &cinfo, &packed[0], NULL));
            EXRCORE_TEST_RVAL (
                exr_read_deep_chunk (f, 0, &cinfo, NULL, &sampdata[0]));

            exr_finish (&f);

            generateRandomTileFile (fn, chancounts[c], comps[cp]);
            EXRCORE_TEST_RVAL (exr_start_read (&f, fn.c_str (), &cinit));

            EXRCORE_TEST_RVAL (
                exr_read_tile_chunk_info (f, 0, 0, 1, 0, 0, &cinfo));
            packed.resize (cinfo.packed_size);
            sampdata.resize (cinfo.sample_count_table_size);
            EXRCORE_TEST_RVAL (
                exr_read_deep_chunk (f, 0, &cinfo, &packed[0], &sampdata[0]));

            exr_finish (&f);
        }
    }
    remove (fn.c_str ());
}

//
// Pack the deep sample data of a single-scanline chunk: for each channel,
// for each pixel, copy that pixel's samples (counts come from the
// cumulative sample count table, which is still in native order while the
// pack routine runs) from the user's deep-slice layout (user_pixel_stride
// between the per-pixel sample bases) into the packed buffer. This is the
// packing the C++ API's deep writers perform; the core has no default
// deep pack routine.
//
static exr_result_t
packDeepScanline (exr_encode_pipeline_t* encode)
{
    uint8_t*       dst    = static_cast<uint8_t*> (encode->packed_buffer);
    const int32_t* counts = encode->sample_count_table;
    size_t         packed = 0;

    for (int c = 0; c < encode->channel_count; ++c)
    {
        const exr_coding_channel_info_t* chan = encode->channels + c;
        const uint8_t*                   src  = chan->encode_from_ptr;
        int32_t                          prev = 0;

        for (int x = 0; x < encode->chunk.width; ++x)
        {
            int32_t nsamples = counts[x] - prev;
            size_t  bytes =
                (size_t) nsamples * (size_t) chan->bytes_per_element;

            prev = counts[x];
            // the packed stream is little-endian; the user samples are native
            for (int32_t s = 0; s < nsamples; ++s)
            {
                if (chan->bytes_per_element == 2)
                {
                    uint16_t v;
                    memcpy (&v, src + 2 * (size_t) s, 2);
                    v = one_from_native16 (v);
                    memcpy (dst + 2 * (size_t) s, &v, 2);
                }
                else
                {
                    uint32_t v;
                    memcpy (&v, src + 4 * (size_t) s, 4);
                    v = one_from_native32 (v);
                    memcpy (dst + 4 * (size_t) s, &v, 4);
                }
            }
            dst += bytes;
            src += chan->user_pixel_stride;
            packed += bytes;
        }
    }
    encode->packed_bytes = packed;
    return EXR_ERR_SUCCESS;
}

//
// Write a deep scanline file through the core write path
// (exr_encoding_run -> exr_write_deep_scanline_chunk), then read it back
// through the decode pipeline and verify the sample counts and sample
// values round-trip. No other test writes deep data through the C API
// (the C++ library has its own deep writers), which is how the deep
// scanline chunk header endianness bug went unnoticed, so also check the
// on-disk layout of the three 64-bit sizes directly: they must be
// little-endian regardless of the host byte order.
//
void
testWriteDeep (const std::string& tempdir)
{
    exr_context_t f;
    std::string   fn = tempdir + "testwritedeep.exr";
    int           partidx;

    const int W = 16; // dataWindow (0, 0) - (W-1, H-1)
    const int H = 4;  // NO_COMPRESSION -> one scanline per chunk

    // Per-pixel sample counts: even columns carry 2 samples, odd columns
    // none, so a line holds W samples == exactly the flat size the encode
    // pipeline pre-allocates for one line of A (half) + B (float). Sample
    // s of pixel x, line y is 10*y + 2*x + s in A and the same +0.5f in
    // B, so a stale line or a mis-order write is detectable.
    std::vector<int32_t> lineCounts (W);
    std::vector<half>    adata (W * 2);
    std::vector<float>   bdata (W * 2);

    exr_context_initializer_t cinit = EXR_DEFAULT_CONTEXT_INITIALIZER;
    cinit.error_handler_fn          = &err_cb;

    EXRCORE_TEST_RVAL (
        exr_start_write (&f, fn.c_str (), EXR_WRITE_FILE_DIRECTLY, &cinit));
    EXRCORE_TEST_RVAL (
        exr_add_part (f, "deep", EXR_STORAGE_DEEP_SCANLINE, &partidx));
    EXRCORE_TEST_RVAL (exr_initialize_required_attr_simple (
        f, partidx, W, H, EXR_COMPRESSION_NONE));
    EXRCORE_TEST_RVAL (exr_add_channel (
        f, partidx, "A", EXR_PIXEL_HALF, EXR_PERCEPTUALLY_LOGARITHMIC, 1, 1));
    EXRCORE_TEST_RVAL (exr_add_channel (
        f, partidx, "B", EXR_PIXEL_FLOAT, EXR_PERCEPTUALLY_LOGARITHMIC, 1, 1));
    EXRCORE_TEST_RVAL (exr_write_header (f));

    {
        exr_encode_pipeline_t encoder;
        bool                   first = true;
        for (int y = 0; y < H; ++y)
        {
            exr_chunk_info_t cinfo;
            EXRCORE_TEST_RVAL (
                exr_write_scanline_chunk_info (f, partidx, y, &cinfo));
            EXRCORE_TEST (cinfo.type == EXR_STORAGE_DEEP_SCANLINE);
            EXRCORE_TEST (cinfo.width == W && cinfo.height == 1);

            if (first)
            {
                EXRCORE_TEST_RVAL (
                    exr_encoding_initialize (f, partidx, &cinfo, &encoder));
            }
            else
            {
                EXRCORE_TEST_RVAL (
                    exr_encoding_update (f, partidx, &cinfo, &encoder));
            }

            int32_t total = 0;
            for (int x = 0; x < W; ++x)
            {
                adata[2 * x + 0] = (half) (10 * y + 2 * x);
                adata[2 * x + 1] = (half) (10 * y + 2 * x + 1);
                bdata[2 * x + 0] = float (10 * y + 2 * x) + 0.5f;
                bdata[2 * x + 1] = float (10 * y + 2 * x + 1) + 0.5f;
                total += (x % 2 == 0) ? 2 : 0;
                lineCounts[x] = total; // cumulative, as stored in the file
            }

            encoder.sample_count_table       = lineCounts.data ();
            encoder.sample_count_alloc_size  = (size_t) W * sizeof (int32_t);

            for (int c = 0; c < encoder.channel_count; ++c)
            {
                exr_coding_channel_info_t* chan = encoder.channels + c;
                if (0 == strcmp (chan->channel_name, "A"))
                {
                    chan->encode_from_ptr  = (const uint8_t*) adata.data ();
                    chan->user_pixel_stride = 2 * (int32_t) sizeof (half);
                    chan->user_line_stride  = 2 * (int32_t) sizeof (half) * W;
                }
                else
                {
                    chan->encode_from_ptr  = (const uint8_t*) bdata.data ();
                    chan->user_pixel_stride = 2 * (int32_t) sizeof (float);
                    chan->user_line_stride  = 2 * (int32_t) sizeof (float) * W;
                }
            }

            if (first)
                EXRCORE_TEST_RVAL (
                    exr_encoding_choose_default_routines (f, partidx, &encoder));
            // the default deep pack routine is a placeholder, so provide
            // the deep packing ourselves
            encoder.convert_and_pack_fn = &packDeepScanline;

            EXRCORE_TEST_RVAL (exr_encoding_run (f, partidx, &encoder));
            first = false;
        }
        EXRCORE_TEST_RVAL (exr_encoding_destroy (f, &encoder));
    }
    EXRCORE_TEST_RVAL (exr_finish (&f));

    // check the written file: chunk leader layout + a full decode
    EXRCORE_TEST_RVAL (exr_start_read (&f, fn.c_str (), &cinit));
    {
        std::ifstream raw (fn.c_str (), std::ios::binary);
        EXRCORE_TEST (raw.good ());
        for (int y = 0; y < H; ++y)
        {
            exr_chunk_info_t cinfo;
            EXRCORE_TEST_RVAL (
                exr_read_scanline_chunk_info (f, partidx, y, &cinfo));
            EXRCORE_TEST (cinfo.width == W && cinfo.height == 1);
            EXRCORE_TEST (
                cinfo.sample_count_table_size == (uint64_t) W * sizeof (int32_t));
            EXRCORE_TEST (cinfo.packed_size == (uint64_t) W * 6);
            EXRCORE_TEST (cinfo.unpacked_size == (uint64_t) W * 6);

            // the deep chunk header is y, then the sample table size,
            // packed size and unpacked size as three 64-bit values in
            // little-endian order on all hosts
            uint8_t hdr[3 * 8];
            raw.seekg (
                (std::streamoff) (cinfo.sample_count_data_offset - 3 * 8));
            raw.read ((char*) hdr, sizeof (hdr));
            EXRCORE_TEST (raw.good ());
            auto le64 = [&hdr] (int i) -> uint64_t {
                uint64_t v = 0;
                for (int b = 7; b >= 0; --b)
                    v = (v << 8) | uint64_t (hdr[i * 8 + b]);
                return v;
            };
            EXRCORE_TEST (le64 (0) == cinfo.sample_count_table_size);
            EXRCORE_TEST (le64 (1) == cinfo.packed_size);
            EXRCORE_TEST (le64 (2) == cinfo.unpacked_size);
        }
    }

    {
        // decode each chunk with per-pixel output pointers, like the C++
        // deep readers do
        std::vector<half>  abuf (W * 2);
        std::vector<float> bbuf (W * 2);
        std::vector<void*> aptrs (W), bptrs (W);
        for (int x = 0; x < W; ++x)
        {
            aptrs[x] = &abuf[2 * x];
            bptrs[x] = &bbuf[2 * x];
        }

        exr_decode_pipeline_t decoder = EXR_DECODE_PIPELINE_INITIALIZER;
        bool                   first  = true;
        for (int y = 0; y < H; ++y)
        {
            exr_chunk_info_t cinfo;
            EXRCORE_TEST_RVAL (
                exr_read_scanline_chunk_info (f, partidx, y, &cinfo));
            if (first)
            {
                EXRCORE_TEST_RVAL (
                    exr_decoding_initialize (f, partidx, &cinfo, &decoder));
                decoder.decode_flags |= EXR_DECODE_NON_IMAGE_DATA_AS_POINTERS;
                decoder.decode_flags |= EXR_DECODE_SAMPLE_COUNTS_AS_INDIVIDUAL;

                decoder.channels[0].decode_to_ptr = (uint8_t*) aptrs.data ();
                decoder.channels[0].user_pixel_stride = (int32_t) sizeof (void*);
                decoder.channels[0].user_line_stride  = (int32_t) (sizeof (void*) * W);
                decoder.channels[0].user_bytes_per_element = 2;
                decoder.channels[0].user_data_type = EXR_PIXEL_HALF;

                decoder.channels[1].decode_to_ptr = (uint8_t*) bptrs.data ();
                decoder.channels[1].user_pixel_stride = (int32_t) sizeof (void*);
                decoder.channels[1].user_line_stride  = (int32_t) (sizeof (void*) * W);
                decoder.channels[1].user_bytes_per_element = 4;
                decoder.channels[1].user_data_type = EXR_PIXEL_FLOAT;

                EXRCORE_TEST_RVAL (
                    exr_decoding_choose_default_routines (f, partidx, &decoder));
            }
            else
                EXRCORE_TEST_RVAL (
                    exr_decoding_update (f, partidx, &cinfo, &decoder));

            EXRCORE_TEST_RVAL (exr_decoding_run (f, partidx, &decoder));

            for (int x = 0; x < W; ++x)
            {
                const int32_t nsamples = decoder.sample_count_table[x];
                EXRCORE_TEST (nsamples == ((x % 2 == 0) ? 2 : 0));
                if (nsamples == 0) continue;
                const half*  a = (const half*) aptrs[x];
                const float* b = (const float*) bptrs[x];
                EXRCORE_TEST ((int) a[0] == 10 * y + 2 * x);
                EXRCORE_TEST ((int) a[1] == 10 * y + 2 * x + 1);
                EXRCORE_TEST (b[0] == float (10 * y + 2 * x) + 0.5f);
                EXRCORE_TEST (b[1] == float (10 * y + 2 * x + 1) + 0.5f);
            }
            first = false;
        }
        EXRCORE_TEST_RVAL (exr_decoding_destroy (f, &decoder));
    }

    exr_finish (&f);
    remove (fn.c_str ());
}

//
// Write deep data through the core write path with a compressed part while
// leaving skip_sample_count_table_compression at its default of 0, i.e.
// asking the library to compress the sample count table, then read the file
// back and verify the counts and sample values round-trip.
//
// exr_compress_chunk() compresses the table by pointing the codec helpers
// (which compress from packed_buffer into compressed_buffer) at the table
// data and at the packed sample count table. Before that source/destination
// wiring was in place, the codec read the freshly-allocated, never-written
// packed_sample_count_table (uninitialized memory), the compressed result
// was left in compressed_buffer where the subsequent pixel compression
// overwrote it, and packed_sample_count_bytes stayed 0, so
// default_write_chunk() rejected every chunk with EXR_ERR_INVALID_ARGUMENT
// and no compressed deep file could be written through the C API at all.
//
static void
testWriteDeepCompressedOne (
    const std::string& tempdir, exr_compression_t comp, const char* suffix)
{
    exr_context_t f;
    std::string   fn =
        tempdir + "testwritedeepcomp_" + std::string (suffix) + ".exr";
    int partidx;

    const int W = 16; // dataWindow (0, 0) - (W-1, H-1)
    const int H = 4;  // one scanline per chunk for every deep codec

    // Per-pixel sample counts: even columns carry 2 samples, odd columns
    // none, so a line holds W samples == exactly the flat size the encode
    // pipeline pre-allocates for one line of A (half) + B (float). Sample
    // s of pixel x, line y is 10*y + 2*x + s in A and the same +0.5f in B.
    std::vector<int32_t> lineCounts (W);
    std::vector<half>    adata (W * 2);
    std::vector<float>   bdata (W * 2);

    exr_context_initializer_t cinit = EXR_DEFAULT_CONTEXT_INITIALIZER;
    cinit.error_handler_fn          = &err_cb;

    EXRCORE_TEST_RVAL (
        exr_start_write (&f, fn.c_str (), EXR_WRITE_FILE_DIRECTLY, &cinit));
    EXRCORE_TEST_RVAL (
        exr_add_part (f, "deep", EXR_STORAGE_DEEP_SCANLINE, &partidx));
    EXRCORE_TEST_RVAL (
        exr_initialize_required_attr_simple (f, partidx, W, H, comp));
    EXRCORE_TEST_RVAL (exr_add_channel (
        f, partidx, "A", EXR_PIXEL_HALF, EXR_PERCEPTUALLY_LOGARITHMIC, 1, 1));
    EXRCORE_TEST_RVAL (exr_add_channel (
        f, partidx, "B", EXR_PIXEL_FLOAT, EXR_PERCEPTUALLY_LOGARITHMIC, 1, 1));
    EXRCORE_TEST_RVAL (exr_write_header (f));

    {
        exr_encode_pipeline_t encoder;
        bool                   first = true;
        for (int y = 0; y < H; ++y)
        {
            exr_chunk_info_t cinfo;
            EXRCORE_TEST_RVAL (
                exr_write_scanline_chunk_info (f, partidx, y, &cinfo));
            EXRCORE_TEST (cinfo.type == EXR_STORAGE_DEEP_SCANLINE);
            EXRCORE_TEST (cinfo.width == W && cinfo.height == 1);

            if (first)
            {
                EXRCORE_TEST_RVAL (
                    exr_encoding_initialize (f, partidx, &cinfo, &encoder));
            }
            else
            {
                EXRCORE_TEST_RVAL (
                    exr_encoding_update (f, partidx, &cinfo, &encoder));
            }

            int32_t total = 0;
            for (int x = 0; x < W; ++x)
            {
                adata[2 * x + 0] = (half) (10 * y + 2 * x);
                adata[2 * x + 1] = (half) (10 * y + 2 * x + 1);
                bdata[2 * x + 0] = float (10 * y + 2 * x) + 0.5f;
                bdata[2 * x + 1] = float (10 * y + 2 * x + 1) + 0.5f;
                total += (x % 2 == 0) ? 2 : 0;
                lineCounts[x] = total; // cumulative, as stored in the file
            }

            // the library is asked to compress the sample count table:
            // skip_sample_count_table_compression keeps its default of 0
            encoder.sample_count_table      = lineCounts.data ();
            encoder.sample_count_alloc_size = (size_t) W * sizeof (int32_t);

            for (int c = 0; c < encoder.channel_count; ++c)
            {
                exr_coding_channel_info_t* chan = encoder.channels + c;
                if (0 == strcmp (chan->channel_name, "A"))
                {
                    chan->encode_from_ptr  = (const uint8_t*) adata.data ();
                    chan->user_pixel_stride = 2 * (int32_t) sizeof (half);
                    chan->user_line_stride  = 2 * (int32_t) sizeof (half) * W;
                }
                else
                {
                    chan->encode_from_ptr  = (const uint8_t*) bdata.data ();
                    chan->user_pixel_stride = 2 * (int32_t) sizeof (float);
                    chan->user_line_stride  = 2 * (int32_t) sizeof (float) * W;
                }
            }

            if (first)
                EXRCORE_TEST_RVAL (
                    exr_encoding_choose_default_routines (f, partidx, &encoder));
            // the default deep pack routine is a placeholder, so provide
            // the deep packing ourselves
            encoder.convert_and_pack_fn = &packDeepScanline;

            EXRCORE_TEST_RVAL (exr_encoding_run (f, partidx, &encoder));
            first = false;
        }
        EXRCORE_TEST_RVAL (exr_encoding_destroy (f, &encoder));
    }
    EXRCORE_TEST_RVAL (exr_finish (&f));

    // check the written file: chunk leader layout + a full decode
    EXRCORE_TEST_RVAL (exr_start_read (&f, fn.c_str (), &cinit));
    {
        std::ifstream raw (fn.c_str (), std::ios::binary);
        EXRCORE_TEST (raw.good ());
        for (int y = 0; y < H; ++y)
        {
            exr_chunk_info_t cinfo;
            EXRCORE_TEST_RVAL (
                exr_read_scanline_chunk_info (f, partidx, y, &cinfo));
            EXRCORE_TEST (cinfo.width == W && cinfo.height == 1);
            // the table is the compressed (or raw-stored) form of the
            // W int32 counts, never larger than the raw table
            EXRCORE_TEST (cinfo.sample_count_table_size > 0);
            EXRCORE_TEST (
                cinfo.sample_count_table_size <=
                (uint64_t) W * sizeof (int32_t));
            EXRCORE_TEST (cinfo.packed_size <= (uint64_t) W * 6);
            EXRCORE_TEST (cinfo.unpacked_size == (uint64_t) W * 6);

            // the deep chunk header is y, then the sample table size,
            // packed size and unpacked size as three 64-bit values in
            // little-endian order on all hosts
            uint8_t hdr[3 * 8];
            raw.seekg (
                (std::streamoff) (cinfo.sample_count_data_offset - 3 * 8));
            raw.read ((char*) hdr, sizeof (hdr));
            EXRCORE_TEST (raw.good ());
            auto le64 = [&hdr] (int i) -> uint64_t {
                uint64_t v = 0;
                for (int b = 7; b >= 0; --b)
                    v = (v << 8) | uint64_t (hdr[i * 8 + b]);
                return v;
            };
            EXRCORE_TEST (le64 (0) == cinfo.sample_count_table_size);
            EXRCORE_TEST (le64 (1) == cinfo.packed_size);
            EXRCORE_TEST (le64 (2) == cinfo.unpacked_size);
        }
    }

    {
        // decode each chunk with per-pixel output pointers, like the C++
        // deep readers do
        std::vector<half>  abuf (W * 2);
        std::vector<float> bbuf (W * 2);
        std::vector<void*> aptrs (W), bptrs (W);
        for (int x = 0; x < W; ++x)
        {
            aptrs[x] = &abuf[2 * x];
            bptrs[x] = &bbuf[2 * x];
        }

        exr_decode_pipeline_t decoder = EXR_DECODE_PIPELINE_INITIALIZER;
        bool                   first  = true;
        for (int y = 0; y < H; ++y)
        {
            exr_chunk_info_t cinfo;
            EXRCORE_TEST_RVAL (
                exr_read_scanline_chunk_info (f, partidx, y, &cinfo));
            if (first)
            {
                EXRCORE_TEST_RVAL (
                    exr_decoding_initialize (f, partidx, &cinfo, &decoder));
                decoder.decode_flags |= EXR_DECODE_NON_IMAGE_DATA_AS_POINTERS;
                decoder.decode_flags |= EXR_DECODE_SAMPLE_COUNTS_AS_INDIVIDUAL;

                decoder.channels[0].decode_to_ptr = (uint8_t*) aptrs.data ();
                decoder.channels[0].user_pixel_stride = (int32_t) sizeof (void*);
                decoder.channels[0].user_line_stride  = (int32_t) (sizeof (void*) * W);
                decoder.channels[0].user_bytes_per_element = 2;
                decoder.channels[0].user_data_type = EXR_PIXEL_HALF;

                decoder.channels[1].decode_to_ptr = (uint8_t*) bptrs.data ();
                decoder.channels[1].user_pixel_stride = (int32_t) sizeof (void*);
                decoder.channels[1].user_line_stride  = (int32_t) (sizeof (void*) * W);
                decoder.channels[1].user_bytes_per_element = 4;
                decoder.channels[1].user_data_type = EXR_PIXEL_FLOAT;

                EXRCORE_TEST_RVAL (
                    exr_decoding_choose_default_routines (f, partidx, &decoder));
            }
            else
                EXRCORE_TEST_RVAL (
                    exr_decoding_update (f, partidx, &cinfo, &decoder));

            EXRCORE_TEST_RVAL (exr_decoding_run (f, partidx, &decoder));

            for (int x = 0; x < W; ++x)
            {
                const int32_t nsamples = decoder.sample_count_table[x];
                EXRCORE_TEST (nsamples == ((x % 2 == 0) ? 2 : 0));
                if (nsamples == 0) continue;
                const half*  a = (const half*) aptrs[x];
                const float* b = (const float*) bptrs[x];
                EXRCORE_TEST ((int) a[0] == 10 * y + 2 * x);
                EXRCORE_TEST ((int) a[1] == 10 * y + 2 * x + 1);
                EXRCORE_TEST (b[0] == float (10 * y + 2 * x) + 0.5f);
                EXRCORE_TEST (b[1] == float (10 * y + 2 * x + 1) + 0.5f);
            }
            first = false;
        }
        EXRCORE_TEST_RVAL (exr_decoding_destroy (f, &decoder));
    }

    exr_finish (&f);
    remove (fn.c_str ());
}

void
testWriteDeepCompressed (const std::string& tempdir)
{
    testWriteDeepCompressedOne (tempdir, EXR_COMPRESSION_ZIPS, "zips");
    testWriteDeepCompressedOne (tempdir, EXR_COMPRESSION_RLE, "rle");
    testWriteDeepCompressedOne (tempdir, EXR_COMPRESSION_ZSTD, "zstd");
}

//
// Writes a deep tiled ZSTD fixture with its sample count table replaced by
// counts, decodes the tile with the given extra decode flags, and returns the
// result of exr_decoding_run.
//
static exr_result_t
decodeDeepZstdTile (
    const std::string& tempdir,
    const int32_t      counts[3],
    uint16_t           decode_flags,
    int32_t            user_line_begin_skip = 0,
    int32_t            user_line_end_ignore = 0,
    half*              abuf                 = NULL,
    float*             bbuf                 = NULL)
{
    //
    // A single 1x3 deep tile (channels A half, B float), ZSTD compressed. The
    // 12-byte sample count table (100, 10, -10) is stored uncompressed and
    // directly precedes the 52-byte ZSTD payload at the end of the file. The
    // payload unpacks to 200 half + 400 float bytes, so any non-negative counts
    // summing to 100 describe a valid chunk.
    //
    // Because the table is stored uncompressed, default decode flags make the
    // decoder use it in place (sample_count_table == packed_sample_count_table),
    // while EXR_DECODE_SAMPLE_COUNTS_AS_INDIVIDUAL makes it decode to a separate
    // copy.
    //
    static const uint8_t deepZstdTileData[] = {
        0x76, 0x2f, 0x31, 0x01, 0x02, 0x08, 0x00, 0x00, 0x63, 0x68, 0x61, 0x6e,
        0x6e, 0x65, 0x6c, 0x73, 0x00, 0x63, 0x68, 0x6c, 0x69, 0x73, 0x74, 0x00,
        0x25, 0x00, 0x00, 0x00, 0x41, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x42, 0x00,
        0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
        0x01, 0x00, 0x00, 0x00, 0x00, 0x63, 0x68, 0x75, 0x6e, 0x6b, 0x43, 0x6f,
        0x75, 0x6e, 0x74, 0x00, 0x69, 0x6e, 0x74, 0x00, 0x04, 0x00, 0x00, 0x00,
        0x01, 0x00, 0x00, 0x00, 0x63, 0x6f, 0x6d, 0x70, 0x72, 0x65, 0x73, 0x73,
        0x69, 0x6f, 0x6e, 0x00, 0x63, 0x6f, 0x6d, 0x70, 0x72, 0x65, 0x73, 0x73,
        0x69, 0x6f, 0x6e, 0x00, 0x01, 0x00, 0x00, 0x00, 0x0d, 0x64, 0x61, 0x74,
        0x61, 0x57, 0x69, 0x6e, 0x64, 0x6f, 0x77, 0x00, 0x62, 0x6f, 0x78, 0x32,
        0x69, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x64, 0x69,
        0x73, 0x70, 0x6c, 0x61, 0x79, 0x57, 0x69, 0x6e, 0x64, 0x6f, 0x77, 0x00,
        0x62, 0x6f, 0x78, 0x32, 0x69, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00,
        0x00, 0x00, 0x6c, 0x69, 0x6e, 0x65, 0x4f, 0x72, 0x64, 0x65, 0x72, 0x00,
        0x6c, 0x69, 0x6e, 0x65, 0x4f, 0x72, 0x64, 0x65, 0x72, 0x00, 0x01, 0x00,
        0x00, 0x00, 0x00, 0x70, 0x69, 0x78, 0x65, 0x6c, 0x41, 0x73, 0x70, 0x65,
        0x63, 0x74, 0x52, 0x61, 0x74, 0x69, 0x6f, 0x00, 0x66, 0x6c, 0x6f, 0x61,
        0x74, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x3f, 0x73, 0x63,
        0x72, 0x65, 0x65, 0x6e, 0x57, 0x69, 0x6e, 0x64, 0x6f, 0x77, 0x43, 0x65,
        0x6e, 0x74, 0x65, 0x72, 0x00, 0x76, 0x32, 0x66, 0x00, 0x08, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x73, 0x63, 0x72,
        0x65, 0x65, 0x6e, 0x57, 0x69, 0x6e, 0x64, 0x6f, 0x77, 0x57, 0x69, 0x64,
        0x74, 0x68, 0x00, 0x66, 0x6c, 0x6f, 0x61, 0x74, 0x00, 0x04, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x80, 0x3f, 0x74, 0x69, 0x6c, 0x65, 0x73, 0x00, 0x74,
        0x69, 0x6c, 0x65, 0x64, 0x65, 0x73, 0x63, 0x00, 0x09, 0x00, 0x00, 0x00,
        0x01, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x00, 0x74, 0x79, 0x70,
        0x65, 0x00, 0x73, 0x74, 0x72, 0x69, 0x6e, 0x67, 0x00, 0x08, 0x00, 0x00,
        0x00, 0x64, 0x65, 0x65, 0x70, 0x74, 0x69, 0x6c, 0x65, 0x76, 0x65, 0x72,
        0x73, 0x69, 0x6f, 0x6e, 0x00, 0x69, 0x6e, 0x74, 0x00, 0x04, 0x00, 0x00,
        0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x8e, 0x01, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0c, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x34, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x58, 0x02,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x64, 0x00, 0x00, 0x00, 0x0a, 0x00,
        0x00, 0x00, 0xf6, 0xff, 0xff, 0xff, 0x7a, 0x73, 0x74, 0x64, 0x2d, 0x65,
        0x78, 0x72, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1c, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x28, 0xb5, 0x2f, 0xfd, 0x00, 0x58,
        0x9d, 0x00, 0x00, 0x38, 0xc8, 0x00, 0x41, 0x90, 0x01, 0x00, 0x42, 0x04,
        0x10, 0x00, 0x8c, 0x4a, 0x08, 0x43, 0xa4, 0x77, 0xc0, 0x02};

    std::vector<uint8_t> data (
        deepZstdTileData, deepZstdTileData + sizeof (deepZstdTileData));
    uint8_t* tbl = data.data () + data.size () - 64;
    EXRCORE_TEST (tbl[0] == 0x64 && tbl[8] == 0xf6);
    for (int i = 0; i < 3; ++i)
    {
        tbl[i * 4 + 0] = (uint8_t) (counts[i] & 0xff);
        tbl[i * 4 + 1] = (uint8_t) ((counts[i] >> 8) & 0xff);
        tbl[i * 4 + 2] = (uint8_t) ((counts[i] >> 16) & 0xff);
        tbl[i * 4 + 3] = (uint8_t) ((counts[i] >> 24) & 0xff);
    }

    std::string fn = tempdir + "deepzstdsamplecounts.exr";
    FILE*       fp = fopen (fn.c_str (), "wb");
    EXRCORE_TEST (fp != NULL);
    EXRCORE_TEST (fwrite (data.data (), 1, data.size (), fp) == data.size ());
    fclose (fp);

    exr_context_t             f;
    exr_context_initializer_t cinit = EXR_DEFAULT_CONTEXT_INITIALIZER;
    cinit.error_handler_fn          = &err_cb;

    EXRCORE_TEST_RVAL (exr_start_read (&f, fn.c_str (), &cinit));

    exr_chunk_info_t      cinfo;
    exr_decode_pipeline_t decoder = EXR_DECODE_PIPELINE_INITIALIZER;
    EXRCORE_TEST_RVAL (exr_read_tile_chunk_info (f, 0, 0, 0, 0, 0, &cinfo));
    EXRCORE_TEST_RVAL (exr_decoding_initialize (f, 0, &cinfo, &decoder));
    decoder.decode_flags |= decode_flags;
    EXRCORE_TEST_RVAL (exr_decoding_choose_default_routines (f, 0, &decoder));
    // contiguous (non-pointer) deep output when the caller provides buffers
    if (abuf)
    {
        decoder.channels[0].decode_to_ptr          = (uint8_t*) abuf;
        decoder.channels[0].user_data_type         = EXR_PIXEL_HALF;
        decoder.channels[0].user_bytes_per_element = 2;
    }
    if (bbuf)
    {
        decoder.channels[1].decode_to_ptr          = (uint8_t*) bbuf;
        decoder.channels[1].user_data_type         = EXR_PIXEL_FLOAT;
        decoder.channels[1].user_bytes_per_element = 4;
    }
    decoder.user_line_begin_skip = user_line_begin_skip;
    decoder.user_line_end_ignore = user_line_end_ignore;
    exr_result_t rv              = exr_decoding_run (f, 0, &decoder);
    exr_decoding_destroy (f, &decoder);
    exr_finish (&f);

    remove (fn.c_str ());
    return rv;
}

//
// Negative sample counts must be rejected before the pixel data is unsorted,
// otherwise the inverse sort writes past the unpacked buffer.
//
void
testDeepZstdNegativeSampleCounts (const std::string& tempdir)
{
    const int32_t counts[3] = {100, 10, -10};

    EXRCORE_TEST (
        decodeDeepZstdTile (tempdir, counts, 0) ==
        EXR_ERR_INVALID_SAMPLE_DATA);
    EXRCORE_TEST (
        decodeDeepZstdTile (
            tempdir, counts, EXR_DECODE_SAMPLE_COUNTS_AS_INDIVIDUAL) ==
        EXR_ERR_INVALID_SAMPLE_DATA);
}

//
// A valid chunk whose sample count table is stored uncompressed must decode.
//
void
testDeepZstdValidSampleCounts (const std::string& tempdir)
{
    const int32_t counts[3] = {50, 25, 25};

    EXRCORE_TEST (
        decodeDeepZstdTile (tempdir, counts, 0) == EXR_ERR_SUCCESS);
    EXRCORE_TEST (
        decodeDeepZstdTile (
            tempdir, counts, EXR_DECODE_SAMPLE_COUNTS_AS_INDIVIDUAL) ==
        EXR_ERR_SUCCESS);
}

//
// generic_unpack_deep() must treat the lines before user_line_begin_skip like
// generic_unpack_deep_pointers() does: they advance the source pointer but
// must not be unpacked into the caller's contiguous output buffer. Without
// that, a skipped line carrying many samples is written straight into the
// caller's buffer, past the space for the requested lines.
//
void
testDeepTiledLineSkipContiguous (const std::string& tempdir)
{
    // 98 + 1 + 1 samples: line 0 is far larger than the two requested lines
    const int32_t counts[3] = {98, 1, 1};
    uint32_t      bbits     = 0x42424242u;
    float         bexp;
    memcpy (&bexp, &bbits, sizeof (bexp));

    // the fixture payload is a constant stream: half 0x4141, float 0x42424242.
    // Each run decodes into buffers with spare room, to detect writes past
    // the requested lines; the first nwritten samples must be filled and the
    // rest left untouched.
    struct Run
    {
        int32_t  skip, ignore;
        uint16_t flags;
        int      nwritten;
    };
    const Run runs[] = {
        {1, 0, 0, 2},
        {1, 0, EXR_DECODE_SAMPLE_COUNTS_AS_INDIVIDUAL, 2},
        {1, 1, 0, 1}, // only the middle line
        {2, 0, 0, 1},
        {3, 0, 0, 0}, // everything skipped: valid, writes nothing
        {0, 3, 0, 0}, // everything ignored: valid, writes nothing
    };

    for (const Run& r: runs)
    {
        std::vector<half>  abuf (4, (half) 0.f);
        std::vector<float> bbuf (4, 0.f);

        EXRCORE_TEST (
            decodeDeepZstdTile (
                tempdir,
                counts,
                r.flags,
                r.skip,
                r.ignore,
                abuf.data (),
                bbuf.data ()) == EXR_ERR_SUCCESS);
        for (int i = 0; i < 4; ++i)
        {
            if (i < r.nwritten)
            {
                EXRCORE_TEST (abuf[i].bits () == 0x4141);
                EXRCORE_TEST (bbuf[i] == bexp);
            }
            else
            {
                EXRCORE_TEST (abuf[i].bits () == 0);
                EXRCORE_TEST (bbuf[i] == 0.f);
            }
        }
    }

    // negative or oversized skip / ignore values must be rejected instead of
    // shifting the source pointer out of the chunk
    const int32_t bad[][2] = {
        {-1, 0}, // negative skip
        {4, 0},  // skip larger than the chunk
        {0, -1}, // negative ignore
        {1, -1},
        {0, 4},  // ignore larger than the chunk
        {2, 2},  // each valid alone, but the sum exceeds the chunk height
    };
    for (const auto& b: bad)
    {
        std::vector<half>  abuf (2, (half) 0.f);
        std::vector<float> bbuf (2, 0.f);

        EXRCORE_TEST (
            decodeDeepZstdTile (
                tempdir, counts, 0, b[0], b[1], abuf.data (), bbuf.data ()) ==
            EXR_ERR_INVALID_ARGUMENT);
    }
}

//
// A compressed deep *scanline* chunk must not declare a zero-length sample
// count table (ddata[0] == 0) together with a non-zero packed/unpacked size.
// The tiled leader (exr_read_tile_chunk_info) already rejects this; the
// scanline leader must too. Without the check, a reused decode pipeline keeps
// the previous chunk's packed_sample_count_table pointer, so the absent table
// is unpacked from stale counts and readPixelSampleCounts()/readPixels()
// disagree -- a heap overflow in caller-allocated deep sample buffers.
//
void
testDeepScanlineZeroSampleCountLeader (const std::string& tempdir)
{
    std::string fn = tempdir + "deepscanzerotable.exr";
    generateRandomScanFile (fn, 3, ZIPS_COMPRESSION);

    exr_context_initializer_t cinit = EXR_DEFAULT_CONTEXT_INITIALIZER;
    cinit.error_handler_fn          = &err_cb;

    // Every generated scanline carries at least one sample per pixel, so the
    // middle chunk's leader has non-zero sample-count-table / packed /
    // unpacked sizes. Record the file position of its ddata[0] field, which
    // the leader stores as the first of three int64 values immediately before
    // sample_count_data_offset.
    const int        targetY = minY + height / 2;
    exr_context_t    f;
    exr_chunk_info_t cinfo;
    EXRCORE_TEST_RVAL (exr_start_read (&f, fn.c_str (), &cinit));
    EXRCORE_TEST_RVAL (exr_read_scanline_chunk_info (f, 0, targetY, &cinfo));
    EXRCORE_TEST (cinfo.sample_count_table_size > 0);
    EXRCORE_TEST (cinfo.unpacked_size > 0);
    uint64_t leaderPos =
        cinfo.sample_count_data_offset - 3 * (uint64_t) sizeof (int64_t);
    exr_finish (&f);

    // Overwrite ddata[0] with zero, leaving the packed/unpacked sizes intact.
    FILE* fp = fopen (fn.c_str (), "r+b");
    EXRCORE_TEST (fp != NULL);
    EXRCORE_TEST (fseek (fp, (long) leaderPos, SEEK_SET) == 0);
    const uint8_t zero[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    EXRCORE_TEST (fwrite (zero, 1, sizeof (zero), fp) == sizeof (zero));
    fclose (fp);

    // The corrupt leader must be rejected at parse time.
    EXRCORE_TEST_RVAL (exr_start_read (&f, fn.c_str (), &cinit));
    exr_result_t rv = exr_read_scanline_chunk_info (f, 0, targetY, &cinfo);
    exr_finish (&f);
    remove (fn.c_str ());

    EXRCORE_TEST (rv == EXR_ERR_BAD_CHUNK_LEADER);
}

//
// A deep leader encountered while reconstructing a broken chunk table must
// bound the sample-count-table size (deep_data[0]) by the file size, the way
// exr_read_scanline_chunk_info and exr_read_tile_chunk_info bound ddata[0].
// Without the bound, packed_size = table_size + data_size points far beyond
// EOF and the reconstruction walk then attempts to read leaders at the
// garbage offset for every remaining chunk instead of rejecting the leader.
//
void
testReconstructDeepLeaderSampleCountBound (const std::string& tempdir)
{
    std::string fn = tempdir + "deepscanreconstruct.exr";
    generateRandomScanFile (fn, 3, ZIPS_COMPRESSION);

    std::vector<std::pair<int, std::string>> recordedErrors;

    exr_context_initializer_t cinit = EXR_DEFAULT_CONTEXT_INITIALIZER;
    cinit.error_handler_fn = &recording_err_cb;
    cinit.user_data        = &recordedErrors;

    const int        targetY = minY + height / 2;
    exr_context_t    f;
    exr_chunk_info_t cinfo;
    uint64_t         leaderPos = 0, tablePos = 0;
    int              chunkCount = 0;

    EXRCORE_TEST_RVAL (exr_start_read (&f, fn.c_str (), &cinit));
    EXRCORE_TEST_RVAL (exr_read_scanline_chunk_info (f, 0, targetY, &cinfo));
    EXRCORE_TEST (cinfo.sample_count_table_size > 0);
    leaderPos =
        cinfo.sample_count_data_offset - 3 * (uint64_t) sizeof (int64_t);
    EXRCORE_TEST_RVAL (exr_get_chunk_table_offset (f, 0, &tablePos));
    EXRCORE_TEST_RVAL (exr_get_chunk_count (f, 0, &chunkCount));
    EXRCORE_TEST (chunkCount > 0);
    exr_finish (&f);

    //
    // Trash every chunk table entry so chunk reads fall back to
    // reconstructing the table from the leaders, then claim a
    // sample-count-table size of INT64_MAX in the target chunk's leader.
    //
    FILE* fp = fopen (fn.c_str (), "r+b");
    EXRCORE_TEST (fp != NULL);
    EXRCORE_TEST (fseek (fp, (long) tablePos, SEEK_SET) == 0);
    for (int i = 0; i < chunkCount; ++i)
    {
        const uint8_t garbage[8] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
        EXRCORE_TEST (fwrite (garbage, 1, sizeof (garbage), fp) == sizeof (garbage));
    }
    EXRCORE_TEST (fseek (fp, (long) leaderPos, SEEK_SET) == 0);
    const uint8_t hugeSize[8] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x7f};
    EXRCORE_TEST (fwrite (hugeSize, 1, sizeof (hugeSize), fp) == sizeof (hugeSize));
    fclose (fp);

    //
    // The out-of-range table size must be rejected while validating the
    // leader during reconstruction (the error the bound in
    // extract_chunk_leader reports), not by chasing the bogus packed size
    // past the end of the file for the rest of the walk.
    //
    recordedErrors.clear ();
    exr_result_t rv = exr_start_read (&f, fn.c_str (), &cinit);
    EXRCORE_TEST_RVAL (rv);
    rv = exr_read_scanline_chunk_info (f, 0, targetY, &cinfo);
    exr_finish (&f);
    remove (fn.c_str ());

    EXRCORE_TEST (rv == EXR_ERR_BAD_CHUNK_LEADER);
    bool rejectedAtLeader = false;
    for (const auto& e : recordedErrors)
    {
        if (e.first == EXR_ERR_BAD_CHUNK_LEADER &&
            e.second.find ("out of range sample count") != std::string::npos)
            rejectedAtLeader = true;
    }
    EXRCORE_TEST (rejectedAtLeader);
}
