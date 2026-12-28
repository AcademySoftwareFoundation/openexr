//
// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) Contributors to the OpenEXR Project.
//

#ifdef NDEBUG
#    undef NDEBUG
#endif

#include "testCheckFile.h"

#include "ImfChannelList.h"
#include "ImfCheckFile.h"
#include "ImfDeepFrameBuffer.h"
#include "ImfDeepScanLineOutputPart.h"
#include "ImfDeepImage.h"
#include "ImfDeepImageIO.h"
#include "ImfFrameBuffer.h"
#include "ImfHeader.h"
#include "ImfMultiPartOutputFile.h"
#include "ImfOutputPart.h"
#include "ImfPartType.h"

#include <cassert>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using namespace OPENEXR_IMF_NAMESPACE;
using namespace IMATH_NAMESPACE;
using namespace std;

namespace
{

void
writeDeepScanLineImage (
    const string& fileName, bool withZ, bool withA, bool withR)
{
    Box2i     dw (V2i (0, 0), V2i (7, 7));
    DeepImage img (dw, ONE_LEVEL, ROUND_DOWN);

    if (withZ) img.insertChannel ("Z", FLOAT);
    if (withA) img.insertChannel ("A", HALF);
    if (withR) img.insertChannel ("R", HALF);

    DeepImageLevel&     level = img.level ();
    SampleCountChannel& scc   = level.sampleCounts ();

    for (int y = dw.min.y; y <= dw.max.y; ++y)
    {
        for (int x = dw.min.x; x <= dw.max.x; ++x)
        {
            unsigned int n = static_cast<unsigned int> ((x + y) % 3);
            scc.set (x, y, n);
            if (withZ)
            {
                auto& ch = level.typedChannel<float> ("Z");
                for (unsigned int s = 0; s < n; ++s)
                    ch.at (x, y)[s] = 1.0f + static_cast<float> (s);
            }
            if (withA)
            {
                auto& ch = level.typedChannel<half> ("A");
                for (unsigned int s = 0; s < n; ++s)
                    ch.at (x, y)[s] = half (0.5f);
            }
            if (withR)
            {
                auto& ch = level.typedChannel<half> ("R");
                for (unsigned int s = 0; s < n; ++s)
                    ch.at (x, y)[s] = half (0.25f * static_cast<float> (s + 1));
            }
        }
    }

    saveDeepImage (fileName, img);
}

void
testDeepScanLineMissingZA (const string& tempDir)
{
    const string fileName = tempDir + "check_deep_scanline.exr";

    // Valid deep scanline images with (Z, A, R), (Z, R), (A, R), and (R) only
    // must all pass checkOpenEXRFile in both C++ API and Core modes.
    const bool combos[][3] = {
        {true, true, true},
        {true, false, true},
        {false, true, true},
        {false, false, true},
    };

    for (const auto& c: combos)
    {
        writeDeepScanLineImage (fileName, c[0], c[1], c[2]);

        assert (!checkOpenEXRFile (fileName.c_str (), false, false, false));
        assert (!checkOpenEXRFile (fileName.c_str (), true, true, false));
        assert (!checkOpenEXRFile (fileName.c_str (), false, false, true));
    }

    // Truncating a deep scanline file lacking Z and A must still be caught as
    // corrupt by both C++ API (DeepScanLineInputPart/File) and Core modes.
    writeDeepScanLineImage (fileName, false, false, true);
    {
        ifstream in (fileName, ios::binary);
        assert (in.good ());
        vector<char> bytes (
            (istreambuf_iterator<char> (in)), istreambuf_iterator<char> ());
        assert (bytes.size () > 32);
        bytes.resize (bytes.size () - 16);

        assert (checkOpenEXRFile (
            bytes.data (), bytes.size (), false, false, false));
        assert (checkOpenEXRFile (
            bytes.data (), bytes.size (), false, false, true));
    }

    remove (fileName.c_str ());
}

void
testMultiPartDeepScanLineMissingZA (const string& tempDir, bool deepFirst)
{
    const string fileName = tempDir + "check_multipart_deep.exr";
    const int    w        = 8;
    const int    h        = 8;
    const Box2i  dw (V2i (0, 0), V2i (w - 1, h - 1));

    Header deepHdr (dw, dw);
    deepHdr.setType (DEEPSCANLINE);
    deepHdr.setName ("deep_id");
    deepHdr.compression () = ZIPS_COMPRESSION;
    deepHdr.channels ().insert ("R", Channel (HALF));

    Header flatHdr (dw, dw);
    flatHdr.setType (SCANLINEIMAGE);
    flatHdr.setName ("flat_rgb");
    flatHdr.compression () = ZIP_COMPRESSION;
    flatHdr.channels ().insert ("R", Channel (HALF));

    vector<Header> headers;
    if (deepFirst)
    {
        headers.push_back (deepHdr);
        headers.push_back (flatHdr);
    }
    else
    {
        headers.push_back (flatHdr);
        headers.push_back (deepHdr);
    }

    {
        MultiPartOutputFile out (
            fileName.c_str (),
            headers.data (),
            static_cast<int> (headers.size ()));

        const int deepPartIdx = deepFirst ? 0 : 1;
        const int flatPartIdx = deepFirst ? 1 : 0;

        {
            DeepScanLineOutputPart deepPart (out, deepPartIdx);
            vector<unsigned int>   counts (w * h, 1);
            vector<half>           samples (w * h, half (0.5f));
            vector<half*>          ptrs (w * h);
            for (int i = 0; i < w * h; ++i)
                ptrs[i] = &samples[i];

            DeepFrameBuffer fb;
            fb.insertSampleCountSlice (Slice (
                UINT,
                reinterpret_cast<char*> (counts.data ()),
                sizeof (unsigned int),
                sizeof (unsigned int) * w));
            fb.insert (
                "R",
                DeepSlice (
                    HALF,
                    reinterpret_cast<char*> (ptrs.data ()),
                    sizeof (half*),
                    sizeof (half*) * w,
                    sizeof (half)));
            deepPart.setFrameBuffer (fb);
            deepPart.writePixels (h);
        }

        {
            OutputPart   flatPart (out, flatPartIdx);
            vector<half> pixels (w * h, half (1.0f));
            FrameBuffer  fb;
            fb.insert (
                "R",
                Slice (
                    HALF,
                    reinterpret_cast<char*> (pixels.data ()),
                    sizeof (half),
                    sizeof (half) * w));
            flatPart.setFrameBuffer (fb);
            flatPart.writePixels (h);
        }
    }

    assert (!checkOpenEXRFile (fileName.c_str (), false, false, false));
    assert (!checkOpenEXRFile (fileName.c_str (), false, false, true));

    remove (fileName.c_str ());
}

} // namespace

void
testCheckFile (const string& tempDir)
{
    try
    {
        cout << "Testing checkOpenEXRFile on deep scanline files without Z or A"
             << endl;

        testDeepScanLineMissingZA (tempDir);
        testMultiPartDeepScanLineMissingZA (tempDir, true);
        testMultiPartDeepScanLineMissingZA (tempDir, false);

        cout << "ok\n" << endl;
    }
    catch (const std::exception& e)
    {
        cerr << "ERROR -- caught exception: " << e.what () << endl;
        assert (false);
    }
}
