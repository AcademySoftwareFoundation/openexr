//
// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) Contributors to the OpenEXR Project.
//

#ifdef NDEBUG
#    undef NDEBUG
#endif

#include "testDeepTiledBasic.h"
#include "random.h"

#include <algorithm>
#include <assert.h>
#include <cstdint>
#include <fstream>
#include <string.h>
#include <vector>

#include "ImfDeepTiledInputFile.h"
#include "ImfDeepTiledOutputFile.h"

#include <IlmThreadPool.h>
#include <ImfArray.h>
#include <ImfChannelList.h>
#include <ImfCompression.h>
#include <ImfDeepFrameBuffer.h>
#include <ImfHeader.h>
#include <ImfPartType.h>
#include <ImfTileDescription.h>

#include <stdio.h>
#include <stdlib.h>
#include <vector>

namespace IMF = OPENEXR_IMF_NAMESPACE;
using namespace IMF;
using namespace IMATH_NAMESPACE;
using namespace ILMTHREAD_NAMESPACE;
using namespace std;

namespace
{

const int width  = 273;
const int height = 169;
const int minX   = 10;
const int minY   = 11;
const Box2i
    dataWindow (V2i (minX, minY), V2i (minX + width - 1, minY + height - 1));
const Box2i
    displayWindow (V2i (0, 0), V2i (minX + width * 2, minY + height * 2));

vector<int>                    channelTypes;
Array2D<Array2D<unsigned int>> sampleCountWhole;
Header                         header;

//
// A tile area whose 32-bit product wraps to 0 (65536 x 65536) must be
// rejected when creating the output file, not silently under-allocate.
//
void
deepTiledAreaOverflow (const std::string& tempDir)
{
    cout << "deep tiled area overflow" << endl;

    std::string filename = tempDir + "imf_test_deep_tile_overflow.exr";
    remove (filename.c_str ());

    Header hdr (
        Box2i (V2i (0, 0), V2i (999, 999)),
        Box2i (V2i (0, 0), V2i (999, 999)),
        1,
        V2f (0, 0),
        1,
        INCREASING_Y,
        NO_COMPRESSION);
    hdr.channels ().insert ("f", Channel (IMF::FLOAT));
    hdr.setType (DEEPTILE);
    hdr.setTileDescription (TileDescription (65536, 65536, ONE_LEVEL));

    bool threw = false;
    try
    {
        DeepTiledOutputFile file (filename.c_str (), hdr, 1);
    }
    catch (const IEX_NAMESPACE::ArgExc&)
    {
        threw = true;
    }
    assert (threw);

    remove (filename.c_str ());
}

//
// Deep tiled image with a channel that is in the header but not in the frame
// buffer, so the writer has to fill it with zeroes.  The zero fill is sized
// from the per-line sample count of the tile, which must come out the same as
// the space calculateBytesPerLine() reserved for the channel.
//
void
readWriteMissingChannelDeepTiled (const std::string& tempDir)
{
    const int                    tw = 8;
    const int                    th = 8;
    const int                    w  = 16;
    const int                    h  = 16;
    const IMATH_NAMESPACE::Box2i dataWindow (
        IMATH_NAMESPACE::V2i (0, 0), IMATH_NAMESPACE::V2i (w - 1, h - 1));
    const IMATH_NAMESPACE::Box2i displayWindow (
        IMATH_NAMESPACE::V2i (0, 0),
        IMATH_NAMESPACE::V2i (w * 2 - 1, h * 2 - 1));

    for (int comp = 0; comp < NUM_COMPRESSION_METHODS; ++comp)
    {
        Compression c = static_cast<Compression> (comp);
        if (!isValidDeepCompression (c)) continue;

        string compName;
        getCompressionNameFromId (c, compName);
        cout << "deep tiled channel missing from frame buffer, codec "
             << compName << endl;

        std::string filename = tempDir + "imf_test_deep_missing_tiled.exr";
        remove (filename.c_str ());

        Header hdr (
            displayWindow,
            dataWindow,
            1,
            IMATH_NAMESPACE::V2f (0, 0),
            1,
            INCREASING_Y,
            c);
        hdr.channels ().insert ("f", Channel (IMF::FLOAT));
        hdr.channels ().insert ("h", Channel (IMF::HALF));
        hdr.setType (DEEPTILE);
        hdr.setTileDescription (TileDescription (tw, th, ONE_LEVEL));

        //
        // One to three samples per pixel, so the number of samples in a line
        // of a tile is not the number of pixels in it.
        //

        Array2D<unsigned int> sc;
        sc.resizeErase (h, w);
        Array2D<float*> fdata;
        fdata.resizeErase (h, w);
        vector<vector<float>> fsamples (h * w);

        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
            {
                unsigned int   n = 1 + (x + y) % 3;
                vector<float>& s = fsamples[y * w + x];
                s.resize (n);
                for (unsigned int i = 0; i < n; ++i)
                    s[i] = static_cast<float> (y * w + x + i);
                sc[y][x]    = n;
                fdata[y][x] = &s[0];
            }

        {
            DeepTiledOutputFile file (filename.c_str (), hdr, 1);
            DeepFrameBuffer     fb;
            fb.insertSampleCountSlice (Slice (
                IMF::UINT,
                (char*) (&sc[0][0]),
                sizeof (unsigned int),
                sizeof (unsigned int) * w));
            fb.insert (
                "f",
                DeepSlice (
                    IMF::FLOAT,
                    (char*) (&fdata[0][0]),
                    sizeof (float*),
                    sizeof (float*) * w,
                    sizeof (float)));
            file.setFrameBuffer (fb);
            file.writeTiles (
                0, file.numXTiles () - 1, 0, file.numYTiles () - 1);
        }

        DeepTiledInputFile inFile (filename.c_str (), 1);

        Array2D<unsigned int> readSc;
        readSc.resizeErase (h, w);
        Array2D<float*> readF;
        readF.resizeErase (h, w);
        Array2D<half*> readH;
        readH.resizeErase (h, w);

        DeepFrameBuffer readFb;
        readFb.insertSampleCountSlice (Slice (
            IMF::UINT,
            (char*) (&readSc[0][0]),
            sizeof (unsigned int),
            sizeof (unsigned int) * w));
        readFb.insert (
            "f",
            DeepSlice (
                IMF::FLOAT,
                (char*) (&readF[0][0]),
                sizeof (float*),
                sizeof (float*) * w,
                sizeof (float)));
        readFb.insert (
            "h",
            DeepSlice (
                IMF::HALF,
                (char*) (&readH[0][0]),
                sizeof (half*),
                sizeof (half*) * w,
                sizeof (half)));
        inFile.setFrameBuffer (readFb);
        inFile.readPixelSampleCounts (
            0, inFile.numXTiles (0) - 1, 0, inFile.numYTiles (0) - 1);

        vector<vector<float>> rf (h * w);
        vector<vector<half>>  rh (h * w);

        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
            {
                assert (readSc[y][x] == sc[y][x]);
                rf[y * w + x].resize (readSc[y][x]);
                rh[y * w + x].resize (readSc[y][x]);
                readF[y][x] = &rf[y * w + x][0];
                readH[y][x] = &rh[y * w + x][0];
            }

        inFile.readTiles (
            0, inFile.numXTiles (0) - 1, 0, inFile.numYTiles (0) - 1);

        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                for (unsigned int i = 0; i < sc[y][x]; ++i)
                {
                    assert (rf[y * w + x][i] == fsamples[y * w + x][i]);
                    assert (rh[y * w + x][i] == half (0));
                }

        remove (filename.c_str ());
    }
}

//
// Deep tiled image where every pixel has sampleCount == 0. Must succeed for
// every compression valid for deep data.
//
void
readWriteAllZeroSampleCountsDeepTiled (const std::string& tempDir)
{
    const int            tw = 16;
    const int            th = 16;
    const int            w  = 32;
    const int            h  = 32;
    const IMATH_NAMESPACE::Box2i dataWindow (
        IMATH_NAMESPACE::V2i (0, 0),
        IMATH_NAMESPACE::V2i (w - 1, h - 1));
    const IMATH_NAMESPACE::Box2i displayWindow (
        IMATH_NAMESPACE::V2i (0, 0),
        IMATH_NAMESPACE::V2i (w * 2 - 1, h * 2 - 1));

    for (int comp = 0; comp < NUM_COMPRESSION_METHODS; ++comp)
    {
        Compression c = static_cast<Compression> (comp);
        if (!isValidDeepCompression (c))
            continue;

        string compName;
        getCompressionNameFromId (c, compName);
        cout << "deep tiled all-zero sampleCounts, codec " << compName << endl;

        std::string filename = tempDir + "imf_test_deep_empty_tiled.exr";
        remove (filename.c_str ());

        Header hdr (
            displayWindow,
            dataWindow,
            1,
            IMATH_NAMESPACE::V2f (0, 0),
            1,
            INCREASING_Y,
            c);
        hdr.channels ().insert ("h", Channel (IMF::HALF));
        hdr.setType (DEEPTILE);
        hdr.setTileDescription (TileDescription (tw, th, ONE_LEVEL));

        Array2D<unsigned int> sc;
        sc.resizeErase (h, w);
        Array2D<void*> pdata;
        pdata.resizeErase (h, w);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
            {
                sc[y][x]    = 0;
                pdata[y][x] = nullptr;
            }

        const int memOff = dataWindow.min.x + dataWindow.min.y * w;
        {
            DeepTiledOutputFile file (filename.c_str (), hdr, 1);
            DeepFrameBuffer    fb;
            fb.insertSampleCountSlice (Slice (
                IMF::UINT,
                (char*) (&sc[0][0] - memOff),
                sizeof (unsigned int),
                sizeof (unsigned int) * w));
            fb.insert (
                "h",
                DeepSlice (
                    IMF::HALF,
                    (char*) (&pdata[0][0] - memOff),
                    sizeof (char*),
                    sizeof (char*) * w,
                    sizeof (half)));
            file.setFrameBuffer (fb);

            for (int ly = 0; ly < file.numYLevels (); ++ly)
            {
                for (int lx = 0; lx < file.numXLevels (); ++lx)
                {
                    file.writeTiles (
                        0,
                        file.numXTiles (lx) - 1,
                        0,
                        file.numYTiles (ly) - 1,
                        lx,
                        ly);
                }
            }
        }

        DeepTiledInputFile inFile (filename.c_str (), 1);
        assert (inFile.header ().compression () == c);
        assert (inFile.header ().type () == DEEPTILE);
        assert (inFile.header ().channels () == hdr.channels ());
        assert (inFile.header ().dataWindow () == dataWindow);
        assert (inFile.header ().tileDescription () == hdr.tileDescription ());

        Array2D<unsigned int> readSc;
        readSc.resizeErase (h, w);
        Array2D<void*>      readData;
        readData.resizeErase (h, w);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                readData[y][x] = nullptr;

        DeepFrameBuffer readFb;
        readFb.insertSampleCountSlice (Slice (
            IMF::UINT,
            (char*) (&readSc[0][0] - memOff),
            sizeof (unsigned int),
            sizeof (unsigned int) * w));
        readFb.insert (
            "h",
            DeepSlice (
                IMF::HALF,
                (char*) (&readData[0][0] - memOff),
                sizeof (char*),
                sizeof (char*) * w,
                sizeof (half)));
        inFile.setFrameBuffer (readFb);

        for (int ly = 0; ly < inFile.numYLevels (); ++ly)
        {
            for (int lx = 0; lx < inFile.numXLevels (); ++lx)
            {
                Box2i dataWindowL = inFile.dataWindowForLevel (lx, ly);
                inFile.readPixelSampleCounts (
                    0,
                    inFile.numXTiles (lx) - 1,
                    0,
                    inFile.numYTiles (ly) - 1,
                    lx,
                    ly);
                for (int y = dataWindowL.min.y; y <= dataWindowL.max.y; ++y)
                {
                    for (int x = dataWindowL.min.x; x <= dataWindowL.max.x; ++x)
                    {
                        int dwy = y - dataWindowL.min.y;
                        int dwx = x - dataWindowL.min.x;
                        assert (readSc[dwy][dwx] == 0);
                    }
                }
                inFile.readTiles (
                    0,
                    inFile.numXTiles (lx) - 1,
                    0,
                    inFile.numYTiles (ly) - 1,
                    lx,
                    ly);
                for (int y = dataWindowL.min.y; y <= dataWindowL.max.y; ++y)
                {
                    for (int x = dataWindowL.min.x; x <= dataWindowL.max.x; ++x)
                    {
                        int dwy = y - dataWindowL.min.y;
                        int dwx = x - dataWindowL.min.x;
                        assert (readSc[dwy][dwx] == 0);
                        assert (readData[dwy][dwx] == nullptr);
                    }
                }
            }
        }

        remove (filename.c_str ());
    }
}

void
generateRandomFile (
    int                channelCount,
    Compression        compression,
    bool               bulkWrite,
    bool               relativeCoords,
    const std::string& filename)
{
    if (relativeCoords) assert (bulkWrite == false);

    cout << "generating " << flush;
    header = Header (
        displayWindow,
        dataWindow,
        1,
        IMATH_NAMESPACE::V2f (0, 0),
        1,
        INCREASING_Y,
        compression);
    cout << "compression " << compression << " " << flush;

    //
    // Add channels.
    //

    channelTypes.clear ();

    for (int i = 0; i < channelCount; i++)
    {
        int          type = random_int (3);
        stringstream ss;
        ss << i;
        string str = ss.str ();
        if (type == 0) header.channels ().insert (str, Channel (IMF::UINT));
        if (type == 1) header.channels ().insert (str, Channel (IMF::HALF));
        if (type == 2) header.channels ().insert (str, Channel (IMF::FLOAT));
        channelTypes.push_back (type);
    }

    header.setType (DEEPTILE);
    header.setTileDescription (TileDescription (
        random_int (width) + 1, random_int (height) + 1, RIPMAP_LEVELS));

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

    cout << " tileSizeX " << file.tileXSize () << " tileSizeY "
         << file.tileYSize () << " ";

    sampleCountWhole.resizeErase (file.numYLevels (), file.numXLevels ());
    for (int i = 0; i < sampleCountWhole.height (); i++)
        for (int j = 0; j < sampleCountWhole.width (); j++)
            sampleCountWhole[i][j].resizeErase (height, width);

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

        stringstream ss;
        ss << i;
        string str = ss.str ();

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

    cout << "writing " << flush;

    if (bulkWrite)
        cout << "bulk " << flush;
    else
    {
        if (relativeCoords == false)
            cout << "per-tile " << flush;
        else
            cout << "per-tile with relative coordinates " << flush;
    }

    for (int ly = 0; ly < file.numYLevels (); ly++)
        for (int lx = 0; lx < file.numXLevels (); lx++)
        {
            Box2i dataWindowL = file.dataWindowForLevel (lx, ly);

            if (bulkWrite)
            {
                //
                // Bulk write (without relative coordinates).
                //

                for (int j = 0; j < file.numYTiles (ly); j++)
                {
                    for (int i = 0; i < file.numXTiles (lx); i++)
                    {
                        Box2i box = file.dataWindowForTile (i, j, lx, ly);
                        for (int y = box.min.y; y <= box.max.y; y++)
                            for (int x = box.min.x; x <= box.max.x; x++)
                            {
                                int dwy               = y - dataWindowL.min.y;
                                int dwx               = x - dataWindowL.min.x;
                                sampleCount[dwy][dwx] = random_int (10) + 1;
                                sampleCountWhole[ly][lx][dwy][dwx] =
                                    sampleCount[dwy][dwx];
                                for (int k = 0; k < channelCount; k++)
                                {
                                    if (channelTypes[k] == 0)
                                        data[k][dwy][dwx] =
                                            new unsigned int[sampleCount[dwy]
                                                                        [dwx]];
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
                                            ((unsigned int*)
                                                 data[k][dwy][dwx])[l] =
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
                    0,
                    file.numXTiles (lx) - 1,
                    0,
                    file.numYTiles (ly) - 1,
                    lx,
                    ly);
            }
            else if (bulkWrite == false)
            {
                if (relativeCoords == false)
                {
                    //
                    // Per-tile write without relative coordinates.
                    //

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
                                    sampleCount[dwy][dwx] = random_int (10) + 1;
                                    sampleCountWhole[ly][lx][dwy][dwx] =
                                        sampleCount[dwy][dwx];
                                    for (int k = 0; k < channelCount; k++)
                                    {
                                        if (channelTypes[k] == 0)
                                            data[k][dwy][dwx] = new unsigned int
                                                [sampleCount[dwy][dwx]];
                                        if (channelTypes[k] == 1)
                                            data[k][dwy][dwx] =
                                                new half[sampleCount[dwy][dwx]];
                                        if (channelTypes[k] == 2)
                                            data[k][dwy][dwx] =
                                                new float[sampleCount[dwy]
                                                                     [dwx]];
                                        for (unsigned int l = 0;
                                             l < sampleCount[dwy][dwx];
                                             l++)
                                        {
                                            if (channelTypes[k] == 0)
                                                ((unsigned int*)
                                                     data[k][dwy][dwx])[l] =
                                                    (dwy * width + dwx) % 2049;
                                            if (channelTypes[k] == 1)
                                                ((half*) data[k][dwy][dwx])[l] =
                                                    (dwy * width + dwx) % 2049;
                                            if (channelTypes[k] == 2)
                                                ((float*)
                                                     data[k][dwy][dwx])[l] =
                                                    (dwy * width + dwx) % 2049;
                                        }
                                    }
                                }
                            file.writeTile (i, j, lx, ly);
                        }
                    }
                }
                else if (relativeCoords)
                {
                    //
                    // Per-tile write with relative coordinates.
                    //

                    for (int j = 0; j < file.numYTiles (ly); j++)
                    {
                        for (int i = 0; i < file.numXTiles (lx); i++)
                        {
                            Box2i box = file.dataWindowForTile (i, j, lx, ly);
                            for (int y = box.min.y; y <= box.max.y; y++)
                                for (int x = box.min.x; x <= box.max.x; x++)
                                {
                                    int dwy             = y - dataWindowL.min.y;
                                    int dwx             = x - dataWindowL.min.x;
                                    int ty              = y - box.min.y;
                                    int tx              = x - box.min.x;
                                    sampleCount[ty][tx] = random_int (10) + 1;
                                    sampleCountWhole[ly][lx][dwy][dwx] =
                                        sampleCount[ty][tx];
                                    for (int k = 0; k < channelCount; k++)
                                    {
                                        if (channelTypes[k] == 0)
                                            data[k][ty][tx] = new unsigned int
                                                [sampleCount[ty][tx]];
                                        if (channelTypes[k] == 1)
                                            data[k][ty][tx] =
                                                new half[sampleCount[ty][tx]];
                                        if (channelTypes[k] == 2)
                                            data[k][ty][tx] =
                                                new float[sampleCount[ty][tx]];
                                        for (unsigned int l = 0;
                                             l < sampleCount[ty][tx];
                                             l++)
                                        {
                                            if (channelTypes[k] == 0)
                                                ((unsigned int*)
                                                     data[k][ty][tx])[l] =
                                                    (dwy * width + dwx) % 2049;
                                            if (channelTypes[k] == 1)
                                                ((half*) data[k][ty][tx])[l] =
                                                    (dwy * width + dwx) % 2049;
                                            if (channelTypes[k] == 2)
                                                ((float*) data[k][ty][tx])[l] =
                                                    (dwy * width + dwx) % 2049;
                                        }
                                    }
                                }
                            file.writeTile (i, j, lx, ly);

                            for (int y = box.min.y; y <= box.max.y; y++)
                                for (int x = box.min.x; x <= box.max.x; x++)
                                    for (int k = 0; k < channelCount; k++)
                                    {
                                        int ty = y - box.min.y;
                                        int tx = x - box.min.x;
                                        if (channelTypes[k] == 0)
                                            delete[] (
                                                unsigned int*) data[k][ty][tx];
                                        if (channelTypes[k] == 1)
                                            delete[] (half*) data[k][ty][tx];
                                        if (channelTypes[k] == 2)
                                            delete[] (float*) data[k][ty][tx];
                                    }
                        }
                    }
                }
            }

            if (relativeCoords == false)
            {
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
        }
}

void
checkValue (
    void* sampleRawData, int sampleCount, int channelType, int dwx, int dwy)
{
    for (int l = 0; l < sampleCount; l++)
    {
        if (channelType == 0)
        {
            unsigned int* value = (unsigned int*) (sampleRawData);
            if (value[l] !=
                static_cast<unsigned int> ((dwy * width + dwx) % 2049))
                cout << dwx << ", " << dwy << " error, should be "
                     << (dwy * width + dwx) % 2049 << ", is " << value[l]
                     << endl
                     << flush;
            assert (
                value[l] ==
                static_cast<unsigned int> ((dwy * width + dwx) % 2049));
        }
        if (channelType == 1)
        {
            half* value = (half*) (sampleRawData);
            if (value[l] != (dwy * width + dwx) % 2049)
                cout << dwx << ", " << dwy << " error, should be "
                     << (dwy * width + dwx) % 2049 << ", is " << value[l]
                     << endl
                     << flush;
            assert (value[l] == (dwy * width + dwx) % 2049);
        }
        if (channelType == 2)
        {
            float* value = (float*) (sampleRawData);
            if (value[l] != (dwy * width + dwx) % 2049)
                cout << dwx << ", " << dwy << " error, should be "
                     << (dwy * width + dwx) % 2049 << ", is " << value[l]
                     << endl
                     << flush;
            assert (value[l] == (dwy * width + dwx) % 2049);
        }
    }
}

void
readFile (
    int                channelCount,
    bool               bulkRead,
    bool               relativeCoords,
    bool               randomChannels,
    const std::string& filename)
{
    if (relativeCoords) assert (bulkRead == false);

    cout << "reading " << flush;

    DeepTiledInputFile file (filename.c_str (), 4);

    const Header& fileHeader = file.header ();
    assert (fileHeader.displayWindow () == header.displayWindow ());
    assert (fileHeader.dataWindow () == header.dataWindow ());
    assert (fileHeader.pixelAspectRatio () == header.pixelAspectRatio ());
    assert (fileHeader.screenWindowCenter () == header.screenWindowCenter ());
    assert (fileHeader.screenWindowWidth () == header.screenWindowWidth ());
    assert (fileHeader.lineOrder () == header.lineOrder ());
    assert (fileHeader.compression () == header.compression ());
    assert (fileHeader.channels () == header.channels ());
    assert (fileHeader.type () == header.type ());
    assert (fileHeader.tileDescription () == header.tileDescription ());

    Array2D<unsigned int> localSampleCount;
    localSampleCount.resizeErase (height, width);

    // also test filling channels. Generate up to 2 extra channels
    int fillChannels = random_int (3);

    Array<Array2D<void*>> data (channelCount + fillChannels);
    for (int i = 0; i < channelCount + fillChannels; i++)
        data[i].resizeErase (height, width);

    DeepFrameBuffer frameBuffer;

    int memOffset;
    if (relativeCoords)
        memOffset = 0;
    else
        memOffset = dataWindow.min.x + dataWindow.min.y * width;
    frameBuffer.insertSampleCountSlice (Slice (
        IMF::UINT,
        (char*) (&localSampleCount[0][0] - memOffset),
        sizeof (unsigned int) * 1,
        sizeof (unsigned int) * width,
        1,
        1,
        0,
        relativeCoords,
        relativeCoords));

    vector<int> read_channel (channelCount);
    int         channels_added = 0;
    for (int i = 0; i < channelCount; i++)
    {
        if (randomChannels) { read_channel[i] = random_int (2); }
        if (!randomChannels || read_channel[i] == 1)
        {
            PixelType type = IMF::NUM_PIXELTYPES;
            if (channelTypes[i] == 0) type = IMF::UINT;
            if (channelTypes[i] == 1) type = IMF::HALF;
            if (channelTypes[i] == 2) type = IMF::FLOAT;

            stringstream ss;
            ss << i;
            string str = ss.str ();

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
            channels_added++;
        }
    }
    if (channels_added == 0)
    {
        cout << "skipping " << flush;
        return;
    }
    for (int i = 0; i < fillChannels; ++i)
    {
        PixelType    type        = IMF::FLOAT;
        int          sampleSize  = sizeof (float);
        int          pointerSize = sizeof (char*);
        stringstream ss;
        // generate channel names that aren't in file but (might) interleave with existing file
        ss << i << "fill";
        string str = ss.str ();
        frameBuffer.insert (
            str,
            DeepSlice (
                type,
                (char*) (&data[i + channelCount][0][0] - memOffset),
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

    if (bulkRead)
        cout << "bulk " << flush;
    else
    {
        if (relativeCoords == false)
            cout << "per-tile " << flush;
        else
            cout << "per-tile with relative coordinates " << flush;
    }

    for (int ly = 0; ly < file.numYLevels (); ly++)
        for (int lx = 0; lx < file.numXLevels (); lx++)
        {
            Box2i dataWindowL = file.dataWindowForLevel (lx, ly);

            if (bulkRead)
            {
                //
                // Testing bulk read (without relative coordinates).
                //

                file.readPixelSampleCounts (
                    0,
                    file.numXTiles (lx) - 1,
                    0,
                    file.numYTiles (ly) - 1,
                    lx,
                    ly);

                for (int i = 0; i < file.numYTiles (ly); i++)
                {
                    for (int j = 0; j < file.numXTiles (lx); j++)
                    {
                        Box2i box = file.dataWindowForTile (j, i, lx, ly);
                        for (int y = box.min.y; y <= box.max.y; y++)
                            for (int x = box.min.x; x <= box.max.x; x++)
                            {
                                int dwy = y - dataWindowL.min.y;
                                int dwx = x - dataWindowL.min.x;
                                assert (
                                    localSampleCount[dwy][dwx] ==
                                    sampleCountWhole[ly][lx][dwy][dwx]);

                                for (size_t k = 0; k < channelTypes.size ();
                                     k++)
                                {
                                    if (channelTypes[k] == 0)
                                        data[k][dwy][dwx] = new unsigned int
                                            [localSampleCount[dwy][dwx]];
                                    if (channelTypes[k] == 1)
                                        data[k][dwy][dwx] =
                                            new half[localSampleCount[dwy]
                                                                     [dwx]];
                                    if (channelTypes[k] == 2)
                                        data[k][dwy][dwx] =
                                            new float[localSampleCount[dwy]
                                                                      [dwx]];
                                }

                                for (int f = 0; f < fillChannels; ++f)
                                {
                                    data[f + channelTypes.size ()][dwy][dwx] =
                                        new float[localSampleCount[dwy][dwx]];
                                }
                            }
                    }
                }

                file.readTiles (
                    0,
                    file.numXTiles (lx) - 1,
                    0,
                    file.numYTiles (ly) - 1,
                    lx,
                    ly);
            }
            else if (bulkRead == false)
            {
                if (relativeCoords == false)
                {
                    //
                    // Testing per-tile read without relative coordinates.
                    //

                    for (int i = 0; i < file.numYTiles (ly); i++)
                    {
                        for (int j = 0; j < file.numXTiles (lx); j++)
                        {
                            file.readPixelSampleCount (j, i, lx, ly);

                            Box2i box = file.dataWindowForTile (j, i, lx, ly);
                            for (int y = box.min.y; y <= box.max.y; y++)
                                for (int x = box.min.x; x <= box.max.x; x++)
                                {
                                    int dwy = y - dataWindowL.min.y;
                                    int dwx = x - dataWindowL.min.x;
                                    assert (
                                        localSampleCount[dwy][dwx] ==
                                        sampleCountWhole[ly][lx][dwy][dwx]);

                                    for (size_t k = 0; k < channelTypes.size ();
                                         k++)
                                    {
                                        if (channelTypes[k] == 0)
                                            data[k][dwy][dwx] = new unsigned int
                                                [localSampleCount[dwy][dwx]];
                                        if (channelTypes[k] == 1)
                                            data[k][dwy][dwx] =
                                                new half[localSampleCount[dwy]
                                                                         [dwx]];
                                        if (channelTypes[k] == 2)
                                            data[k][dwy][dwx] = new float
                                                [localSampleCount[dwy][dwx]];
                                    }
                                    for (int f = 0; f < fillChannels; ++f)
                                    {
                                        data[f + channelTypes.size ()][dwy]
                                            [dwx] = new float
                                                [localSampleCount[dwy][dwx]];
                                    }
                                }

                            file.readTile (j, i, lx, ly);
                        }
                    }
                }
                else if (relativeCoords)
                {
                    //
                    // Testing per-tile read with relative coordinates.
                    //

                    for (int i = 0; i < file.numYTiles (ly); i++)
                    {
                        for (int j = 0; j < file.numXTiles (lx); j++)
                        {
                            file.readPixelSampleCount (j, i, lx, ly);

                            Box2i box = file.dataWindowForTile (j, i, lx, ly);
                            for (int y = box.min.y; y <= box.max.y; y++)
                                for (int x = box.min.x; x <= box.max.x; x++)
                                {
                                    int dwy = y - dataWindowL.min.y;
                                    int dwx = x - dataWindowL.min.x;
                                    int ty  = y - box.min.y;
                                    int tx  = x - box.min.x;
                                    assert (
                                        localSampleCount[ty][tx] ==
                                        sampleCountWhole[ly][lx][dwy][dwx]);

                                    for (size_t k = 0; k < channelTypes.size ();
                                         k++)
                                    {
                                        if (!randomChannels ||
                                            read_channel[k] == 1)
                                        {
                                            if (channelTypes[k] == 0)
                                                data[k][ty][tx] =
                                                    new unsigned int
                                                        [localSampleCount[ty]
                                                                         [tx]];
                                            if (channelTypes[k] == 1)
                                                data[k][ty][tx] = new half
                                                    [localSampleCount[ty][tx]];
                                            if (channelTypes[k] == 2)
                                                data[k][ty][tx] = new float
                                                    [localSampleCount[ty][tx]];
                                        }
                                    }
                                    for (int f = 0; f < fillChannels; ++f)
                                    {
                                        data[f + channelTypes.size ()][ty][tx] =
                                            new float[localSampleCount[ty][tx]];
                                    }
                                }

                            file.readTile (j, i, lx, ly);

                            for (int y = box.min.y; y <= box.max.y; y++)
                                for (int x = box.min.x; x <= box.max.x; x++)
                                {
                                    int dwy = y - dataWindowL.min.y;
                                    int dwx = x - dataWindowL.min.x;
                                    int ty  = y - box.min.y;
                                    int tx  = x - box.min.x;

                                    for (size_t k = 0; k < channelTypes.size ();
                                         k++)
                                    {
                                        if (!randomChannels ||
                                            read_channel[k] == 1)
                                        {
                                            checkValue (
                                                data[k][ty][tx],
                                                localSampleCount[ty][tx],
                                                channelTypes[k],
                                                dwx,
                                                dwy);
                                            if (channelTypes[k] == 0)
                                                delete[] (unsigned int*)
                                                    data[k][ty][tx];
                                            if (channelTypes[k] == 1)
                                                delete[] (
                                                    half*) data[k][ty][tx];
                                            if (channelTypes[k] == 2)
                                                delete[] (
                                                    float*) data[k][ty][tx];
                                        }
                                    }
                                    for (int f = 0; f < fillChannels; ++f)
                                    {
                                        delete[] (float*)
                                            data[f + channelTypes.size ()][ty]
                                                [tx];
                                    }
                                }
                        }
                    }
                }
            }

            if (relativeCoords == false)
            {
                for (int i = 0; i < file.levelHeight (ly); i++)
                    for (int j = 0; j < file.levelWidth (lx); j++)
                        for (int k = 0; k < channelCount; k++)
                        {
                            if (!randomChannels || read_channel[k] == 1)
                            {
                                for (unsigned int l = 0;
                                     l < localSampleCount[i][j];
                                     l++)
                                {
                                    if (channelTypes[k] == 0)
                                    {
                                        unsigned int* value =
                                            (unsigned int*) (data[k][i][j]);
                                        if (value[l] !=
                                            static_cast<unsigned int> (
                                                i * width + j) %
                                                2049)
                                            cout << j << ", " << i
                                                 << " error, should be "
                                                 << (i * width + j) % 2049
                                                 << ", is " << value[l] << endl
                                                 << flush;
                                        assert (
                                            value[l] ==
                                            static_cast<unsigned int> (
                                                i * width + j) %
                                                2049);
                                    }
                                    if (channelTypes[k] == 1)
                                    {
                                        half* value = (half*) (data[k][i][j]);
                                        if (value[l] != (i * width + j) % 2049)
                                            cout << j << ", " << i
                                                 << " error, should be "
                                                 << (i * width + j) % 2049
                                                 << ", is " << value[l] << endl
                                                 << flush;
                                        assert (
                                            ((half*) (data[k][i][j]))[l] ==
                                            (i * width + j) % 2049);
                                    }
                                    if (channelTypes[k] == 2)
                                    {
                                        float* value = (float*) (data[k][i][j]);
                                        if (value[l] != (i * width + j) % 2049)
                                            cout << j << ", " << i
                                                 << " error, should be "
                                                 << (i * width + j) % 2049
                                                 << ", is " << value[l] << endl
                                                 << flush;
                                        assert (
                                            ((float*) (data[k][i][j]))[l] ==
                                            (i * width + j) % 2049);
                                    }
                                }
                            }
                        }

                for (int i = 0; i < file.levelHeight (ly); i++)
                    for (int j = 0; j < file.levelWidth (lx); j++)
                    {
                        for (int k = 0; k < channelCount; k++)
                        {
                            if (channelTypes[k] == 0)
                                delete[] (unsigned int*) data[k][i][j];
                            if (channelTypes[k] == 1)
                                delete[] (half*) data[k][i][j];
                            if (channelTypes[k] == 2)
                                delete[] (float*) data[k][i][j];
                        }
                        for (int f = 0; f < fillChannels; ++f)
                        {
                            delete[] (
                                float*) data[f + channelTypes.size ()][i][j];
                        }
                    }
            }
        }
}

void
readWriteTestWithAbsoluateCoordinates (
    int channelCount, int testTimes, const std::string& tempDir)
{
    cout << "Testing files with " << channelCount
         << " channels, using absolute coordinates " << testTimes << " times."
         << endl
         << flush;

    std::string fn = tempDir + "imf_test_deep_tiled_basic.exr";

    for (int i = 0; i < testTimes; i++)
    {
        int         compressionIndex = i % 4;
        Compression compression;
        switch (compressionIndex)
        {
            case 0: compression = NO_COMPRESSION; break;
            case 1: compression = RLE_COMPRESSION; break;
            case 2: compression = ZIPS_COMPRESSION; break;
            case 3: compression = ZSTD_COMPRESSION; break;
        }

        generateRandomFile (channelCount, compression, false, false, fn);
        readFile (channelCount, false, false, false, fn);
        readFile (channelCount, false, false, true, fn);
        remove (fn.c_str ());
        cout << endl << flush;

        generateRandomFile (channelCount, compression, true, false, fn);
        readFile (channelCount, true, false, false, fn);
        readFile (channelCount, true, false, true, fn);

        remove (fn.c_str ());
        cout << endl << flush;

        generateRandomFile (channelCount, compression, false, true, fn);
        readFile (channelCount, false, true, false, fn);
        readFile (channelCount, false, true, true, fn);

        remove (fn.c_str ());
        cout << endl << flush;
    }
}

//
// Deep tiled image whose data window is not a multiple of the tile size, so
// the file contains edge tiles smaller than the base tile.  When the sample
// count table is stored uncompressed, the fallback must store exactly the
// tile's table bytes, never the recycled buffer's full maxSampleCountTableSize
// (whose tail would hold the previous tile's sample counts).
//
void
edgeTileSampleCountTableSize (const std::string& tempDir)
{
    const int tw = 4;
    const int th = 4;
    const int w  = 5; // 2 tiles in x: 4 + 1
    const int h  = 7; // 2 tiles in y: 4 + 3
    const IMATH_NAMESPACE::Box2i dataWindow (
        IMATH_NAMESPACE::V2i (0, 0), IMATH_NAMESPACE::V2i (w - 1, h - 1));
    const IMATH_NAMESPACE::Box2i displayWindow (
        IMATH_NAMESPACE::V2i (0, 0), IMATH_NAMESPACE::V2i (w * 2 - 1, h * 2 - 1));

    const int numXTiles = (w + tw - 1) / tw;
    const int numYTiles = (h + th - 1) / th;

    for (int comp = 0; comp < NUM_COMPRESSION_METHODS; ++comp)
    {
        Compression c = static_cast<Compression> (comp);
        if (!isValidDeepCompression (c)) continue;

        string compName;
        getCompressionNameFromId (c, compName);
        cout << "deep tiled edge tiles, sample count table size, codec "
             << compName << endl;

        std::string filename = tempDir + "imf_test_deep_edge_tiles.exr";
        remove (filename.c_str ());

        Header hdr (
            displayWindow,
            dataWindow,
            1,
            IMATH_NAMESPACE::V2f (0, 0),
            1,
            INCREASING_Y,
            c);
        hdr.channels ().insert ("f", Channel (IMF::FLOAT));
        hdr.setType (DEEPTILE);
        hdr.setTileDescription (TileDescription (tw, th, ONE_LEVEL));

        Array2D<unsigned int> sc;
        sc.resizeErase (h, w);
        Array2D<float*> fdata;
        fdata.resizeErase (h, w);
        vector<vector<float>> fsamples (h * w);

        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
            {
                unsigned int   n = 1 + (unsigned int) (x * 7 + y * 3) % 3;
                vector<float>& s = fsamples[y * w + x];
                s.resize (n);
                for (unsigned int i = 0; i < n; ++i)
                    s[i] =
                        1000.f + (float) (y * w + x) * 10.f + (float) i + 1.f;
                sc[y][x]    = n;
                fdata[y][x] = n > 0 ? &s[0] : nullptr;
            }

        {
            DeepTiledOutputFile file (filename.c_str (), hdr, 1);
            DeepFrameBuffer     fb;
            fb.insertSampleCountSlice (Slice (
                IMF::UINT,
                (char*) (&sc[0][0]),
                sizeof (unsigned int),
                sizeof (unsigned int) * w));
            fb.insert (
                "f",
                DeepSlice (
                    IMF::FLOAT,
                    (char*) (&fdata[0][0]),
                    sizeof (float*),
                    sizeof (float*) * w,
                    sizeof (float)));
            file.setFrameBuffer (fb);
            file.writeTiles (
                0, file.numXTiles () - 1, 0, file.numYTiles () - 1);
        }

        //
        // Round-trip the sample counts and the deep samples.
        //

        {
            DeepTiledInputFile inFile (filename.c_str (), 1);

            Array2D<unsigned int> readSc;
            readSc.resizeErase (h, w);
            Array2D<float*> readF;
            readF.resizeErase (h, w);

            DeepFrameBuffer readFb;
            readFb.insertSampleCountSlice (Slice (
                IMF::UINT,
                (char*) (&readSc[0][0]),
                sizeof (unsigned int),
                sizeof (unsigned int) * w));
            readFb.insert (
                "f",
                DeepSlice (
                    IMF::FLOAT,
                    (char*) (&readF[0][0]),
                    sizeof (float*),
                    sizeof (float*) * w,
                    sizeof (float)));
            inFile.setFrameBuffer (readFb);
            inFile.readPixelSampleCounts (
                0, inFile.numXTiles (0) - 1, 0, inFile.numYTiles (0) - 1);

            vector<vector<float>> rf (h * w);
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                {
                    assert (readSc[y][x] == sc[y][x]);
                    rf[y * w + x].resize (readSc[y][x]);
                    readF[y][x] =
                        readSc[y][x] > 0 ? &rf[y * w + x][0] : nullptr;
                }

            inFile.readTiles (0, numXTiles - 1, 0, numYTiles - 1);

            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                    for (unsigned int i = 0; i < sc[y][x]; ++i)
                        assert (rf[y * w + x][i] == fsamples[y * w + x][i]);
        }

        //
        // Check the chunk headers on disk: the deep tile chunk header is
        // dx, dy, lx, ly (int32 each), then the packed sample count table
        // size, the packed data size and the unpacked data size (uint64
        // each).  For NO_COMPRESSION the table and the data are raw, so all
        // three sizes are known exactly and every tile's header can be
        // matched uniquely.
        //

        std::vector<char> bytes;
        {
            std::ifstream in (
                filename.c_str (), std::ios::binary | std::ios::ate);
            bytes.resize (in.tellg ());
            in.seekg (0);
            in.read (bytes.data (), (std::streamsize) bytes.size ());
        }

        const auto readU64 = [&bytes] (size_t off) -> uint64_t {
            uint64_t v = 0;
            for (int b = 7; b >= 0; --b)
                v = (v << 8) | (unsigned char) bytes[off + (uint64_t) b];
            return v;
        };

        for (int dy = 0; dy < numYTiles; ++dy)
        {
            for (int dx = 0; dx < numXTiles; ++dx)
            {
                const int tileW = std::min (tw, w - dx * tw);
                const int tileH = std::min (th, h - dy * th);
                const uint64_t tableDataSize =
                    (uint64_t) tileW * (uint64_t) tileH * sizeof (int);

                uint64_t expectedDataBytes = 0;
                for (int y = dy * th; y < dy * th + tileH; ++y)
                    for (int x = dx * tw; x < dx * tw + tileW; ++x)
                        expectedDataBytes += sc[y][x];
                expectedDataBytes *= sizeof (float);

                size_t       found = string::npos;
                unsigned int hits   = 0;
                for (size_t p = 0; p + 40 <= bytes.size (); ++p)
                {
                    bool sig = true;
                    for (int k = 0; k < 16; k += 4)
                    {
                        const int want = (k == 0) ? dx : (k == 4) ? dy : 0;
                        int32_t have = 0;
                        for (int b = 3; b >= 0; --b)
                            have = (have << 8) |
                                   (unsigned char) bytes[p + (size_t) k +
                                                         (size_t) b];
                        if (have != want) { sig = false; break; }
                    }
                    if (!sig) continue;

                    const uint64_t tableSize = readU64 (p + 16);
                    const uint64_t dataSize  = readU64 (p + 24);
                    const uint64_t rawSize   = readU64 (p + 32);

                    if (c == NO_COMPRESSION)
                    {
                        if (tableSize == tableDataSize &&
                            dataSize == expectedDataBytes &&
                            rawSize == expectedDataBytes)
                        {
                            found = p;
                            ++hits;
                        }
                    }
                    else
                    {
                        //
                        // Compressed codec: the table is either compressed
                        // or the exact-size raw table, never a padded
                        // maxSampleCountTableSize block for an edge tile.
                        //
                        if (tableSize > 0 && tableSize <= tableDataSize &&
                            dataSize <= rawSize &&
                            rawSize <= expectedDataBytes + 4096)
                        {
                            found = p;
                            ++hits;
                        }
                    }
                }

                //
                // Exactly one matching chunk header per tile, and for
                // NO_COMPRESSION the table must be the exact per-tile size
                // (the pre-fix writer stored maxSampleCountTableSize bytes
                // with the previous tile's counts in the tail).
                //
                assert (hits == 1);
                assert (found != string::npos);
            }
        }

        remove (filename.c_str ());
        cout << "ok\n" << endl;
    }
}

} // namespace

void
testDeepTiledBasic (const std::string& tempDir)
{
    try
    {
        cout << "Testing the DeepTiledInput/OutputFile for basic use" << endl;

        random_reseed (1);

        int numThreads = ThreadPool::globalThreadPool ().numThreads ();
        ThreadPool::globalThreadPool ().setNumThreads (10);

        for (int pass = 0; pass < 4; pass++)
        {
            readWriteTestWithAbsoluateCoordinates (1, 4, tempDir);
            readWriteTestWithAbsoluateCoordinates (3, 4, tempDir); // This seems to be unstable
            readWriteTestWithAbsoluateCoordinates (10, 4, tempDir);
        }

        readWriteAllZeroSampleCountsDeepTiled (tempDir);
        readWriteMissingChannelDeepTiled (tempDir);
        edgeTileSampleCountTableSize (tempDir);
        deepTiledAreaOverflow (tempDir);
        ThreadPool::globalThreadPool ().setNumThreads (numThreads);

        cout << "ok\n" << endl;
    }
    catch (const std::exception& e)
    {
        cerr << "ERROR -- caught exception: " << e.what () << endl;
        assert (false);
    }
}
