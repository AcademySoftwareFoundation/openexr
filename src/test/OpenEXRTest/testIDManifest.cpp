// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) Contributors to the OpenEXR Project.

#ifdef NDEBUG
#    undef NDEBUG
#endif

#include "testIDManifest.h"

#include <assert.h>
#include <stdlib.h>

#include "random.h"
#include "ImfChannelList.h"
#include "ImfFrameBuffer.h"
#include "ImfHeader.h"
#include "ImfIDManifest.h"
#include "ImfInputFile.h"
#include "ImfOutputFile.h"
#include "ImfStandardAttributes.h"

#include "tmpDir.h"
#include "openexr_compression.h"

namespace IMF = OPENEXR_IMF_NAMESPACE;
using namespace IMF;
using std::cerr;
using std::cout;
using std::endl;
using std::set;
using std::string;
using std::vector;
namespace
{
//
// takes the given header and writes it to an EXR file, followed by a 1x1 pixel data block
// to make the file complete
//
void
writeFile (Header& h, const string& filename)
{
    h.dataWindow ().min.x = 0;
    h.dataWindow ().min.y = 0;
    h.dataWindow ().max.x = 0;
    h.dataWindow ().max.y = 0;
    h.displayWindow ()    = h.dataWindow ();
    ChannelList chans;
    chans.insert ("id", Channel (UINT));
    h.channels () = chans;
    OutputFile   file (filename.c_str (), h);
    FrameBuffer  buf;
    unsigned int value = 1;
    buf.insert ("id", Slice (UINT, (char*) &value, 1, 0));
    file.setFrameBuffer (buf);
    file.writePixels (1);
}

// manifest size, storing fixed size data only
//  - used as a metric for how effective the optimisations are in serialize(), before
// zip compression kicks in to squeeze things further

std::ostream&
operator<< (std::ostream& out, const IDManifest& mfst)
{
    for (size_t i = 0; i < mfst.size (); ++i)
    {

        const IDManifest::ChannelGroupManifest& m     = mfst[i];
        bool                                    first = true;
        out << "chans:";
        for (set<string>::const_iterator s = m.getChannels ().begin ();
             s != m.getChannels ().end ();
             ++s)
        {
            if (!first) { out << ','; }
            else { first = false; }

            out << *s;
        }

        out << "\nhash:" << m.getHashScheme () << endl;
        out << "encoding:" << m.getEncodingScheme () << endl;
        switch (m.getLifetime ())
        {
            case IDManifest::LIFETIME_FRAME: out << "lifetime:frame\n"; break;
            case IDManifest::LIFETIME_SHOT: out << "lifetime:shot\n"; break;
            case IDManifest::LIFETIME_STABLE: out << "lifetime:stable\n"; break;
        }
        out << ' ';
        for (vector<string>::const_iterator c = m.getComponents ().begin ();
             c != m.getComponents ().end ();
             ++c)
        {
            out << ';' << *c;
        }
        out << endl;
        for (IDManifest::ChannelGroupManifest::ConstIterator q = m.begin ();
             q != m.end ();
             ++q)
        {
            out << q.id ();
            for (vector<string>::const_iterator c = q.text ().begin ();
                 c != q.text ().end ();
                 ++c)
            {
                out << ';' << *c;
            }
            out << '\n';
        }
    }
    return out;
}

void
doReadWriteManifest (const IDManifest& mfst, const string& fn, bool dump)
{
    Header h;
    addIDManifest (h, mfst);
    writeFile (h, fn);

    InputFile in (fn.c_str ());

    const CompressedIDManifest& cmpd = idManifest (in.header ());
    cerr << "compression: " << cmpd._uncompressedDataSize << " --> "
         << cmpd._compressedDataSize;
    cerr.flush ();

    IDManifest read = idManifest (in.header ());

    std::ostringstream str;
    str << read;

    cerr << " raw decoded size: " << str.str ().size () << ' ';

#define COMPARE_WITH_SIMPLE_ZIP
#ifdef COMPARE_WITH_SIMPLE_ZIP
    //
    // allocate a buffer which is guaranteed to be big enough for compression
    //
    size_t sourceDataSize     = str.str ().size ();
    size_t compressedDataSize = exr_compress_max_buffer_size (sourceDataSize);
    vector<char> compressed (compressedDataSize);

    exr_compress_buffer (
        nullptr,
        4,
        str.str ().c_str (),
        sourceDataSize,
        compressed.data (),
        compressedDataSize,
        &compressedDataSize);

    cerr << "simple zip size: " << compressedDataSize << ' ';
#endif

    cerr.flush ();
    if (dump) { cout << read; }
    if (read != mfst)
    {
        cerr << "read manifest didn't match written manifest\n";
        assert (read == mfst);
    }
    remove (fn.c_str ());
}

//
// create an example manifest, write it to file, and check it reads back OK
//

void
testReadWriteManifest (const string& tempDir)
{
    const string fn = tempDir + "id_manifest.exr";

    //
    // create a manifest with two separate channel groups
    //
    // the first is for a channel called "id", which encodes two components in the same
    // channel, called model and material
    //
    IDManifest                        mfst;
    IDManifest::ChannelGroupManifest& idGroup = mfst.add ("id");
    vector<string>                    comps (2);
    comps[0] = "model";
    comps[1] = "material";
    idGroup.setComponents (comps);
    idGroup.setHashScheme (IDManifest::NOTHASHED);
    idGroup.setLifetime (IDManifest::LIFETIME_STABLE);

    // use insertion operator to set ID number, then the string for each
    idGroup << 1 << "merino/body"
            << "wool";
    idGroup << 2 << "merino/body"
            << "skin";
    idGroup << 3 << "merino/body"
            << "skin";
    idGroup << 4 << "merino/eye"
            << "eye";

    //
    // the second channel group would be a 64 bit ID spread across two 32 bit channels
    // called instance1 and instance2.
    //
    set<string> chans2;
    chans2.insert ("instance1");
    chans2.insert ("instance2");
    IDManifest::ChannelGroupManifest& idGroup2 = mfst.add (chans2);
    idGroup2.setComponent ("instance");
    idGroup2.setHashScheme (IDManifest::MURMURHASH3_64);
    idGroup2.setEncodingScheme (IDManifest::ID2_SCHEME);

    //
    // insert strings into attribute, and allow the library to compute the IDs for us
    // (in practice, the return value from insert would be used as the value written
    // into the image data)
    //
    idGroup2.insert ("1/2/3/4/5");
    idGroup2.insert ("6/7/8/9/10");
    idGroup2.insert ("11/12/13/14/15");

    //
    // read/write and test the manifest. Although the manifest implies there are
    // three channels (id,instance1 and instance2) those don't actually get written into the file
    // in this test
    //
    doReadWriteManifest (mfst, fn, true);
}

// do things which are supposed to throw exceptions because they are bad.
// it is an error if the code does NOT throw an exception
void
testDoingBadThings ()
{
    for (int i = 0; i <= 8; ++i)
    {
        IDManifest                        mfst;
        IDManifest::ChannelGroupManifest& idGroup = mfst.add ("id");
        vector<string>                    comps (2);
        comps[0] = "model";
        comps[1] = "material";
        idGroup.setComponents (comps);
        try
        {
            switch (i)
            {
                case 0: idGroup << "stringBeforeInt\n"; break;
                case 1:
                    idGroup << 1 << "notEnoughComponentsAdded";
                    idGroup << 2;
                    break;
                case 2:
                    idGroup << 1 << "too "
                            << "many "
                            << "components";
                    break;
                case 3: idGroup.insert (2, "onlyOneComponentInserted"); break;
                case 4: {
                    vector<string> comps (3);
                    comps[0] = "too";
                    comps[1] = "many";
                    comps[2] = "components";
                    idGroup.insert (3, comps);
                    break;
                }
                case 5: {
                    idGroup << 1 << " first "
                            << " entry ";
                    idGroup.setComponent ("changeToJustOne");
                    break;
                }
                case 6: {
                    idGroup.insert ("noHashSchemeSetSoHashMustBeProvided");
                    break;
                }
                case 7: {
                    //
                    // the final entry is left short of components: nothing
                    // starts another entry, so only serialize can catch it
                    //
                    idGroup << 1 << "notEnoughComponentsAdded";
                    vector<char> data;
                    mfst.serialize (data);
                    break;
                }
                case 8: {
                    //
                    // operator[] creates an entry with no components at all
                    //
                    idGroup[1].clear ();
                    vector<char> data;
                    mfst.serialize (data);
                    break;
                }
            }
            std::cerr << "ERROR: bad usage of IDManifest not detected in test "
                      << i << "\n";
            assert (false);
        }
        catch (IEX_NAMESPACE::ArgExc& problem)
        {
            cout << "test " << i << " passed: " << problem.what () << endl;
        }
    }
}

//
// test that reading a damaged manifest throws an exception
//
void
checkDamagedManifest (const vector<char>& data, const string& damage)
{
    try
    {
        IDManifest mfst (data.data (), data.data () + data.size ());
    }
    catch (IEX_NAMESPACE::InputExc&)
    {
        return;
    }
    cerr << "ERROR: damaged IDManifest not detected: " << damage << endl;
    assert (false);
}

void
testDamagedManifests ()
{
    IDManifest mfst;
    mfst.add ("id");
    mfst[0].setComponents ({"model", "material"});
    mfst[0].insert (1, vector<string>{"/scene/chair", "wood"});
    mfst[0].insert (2, vector<string>{"/scene/table", "wood"});
    mfst[0].insert (1llu << 40, vector<string>{"/scene/lamp", "glass"});
    mfst.add ("instanceid");
    mfst[1].setComponent ("name");
    mfst[1].insert (0xffffffffffffffffllu, "last");

    vector<char> data;
    mfst.serialize (data);
    assert (IDManifest (data.data (), data.data () + data.size ()) == mfst);

    for (size_t size = 0; size < data.size (); ++size)
    {
        checkDamagedManifest (
            vector<char> (data.begin (), data.begin () + size),
            "only " + std::to_string (size) + " bytes");
    }

    //
    // one string that is longer than the data. The largest lengths would wrap
    // around if they were added to the address of the string
    //
    for (int bits = 5; bits <= 64; ++bits)
    {
        uint64_t length = 0xffffffffffffffffllu >> (64 - bits);

        // version 0, and a list with one string
        vector<char> longString = {0, 0, 0, 0, 1, 0, 0, 0};
        for (uint64_t rest = length; rest > 0; rest >>= 7)
        {
            longString.push_back (char ((rest & 127) | (rest > 127 ? 128 : 0)));
        }
        longString.resize (longString.size () + 16);
        checkDamagedManifest (
            longString, "string length " + std::to_string (length));
    }
}

//
// generate a string of up to 32 characters that could be something
// found in a manifest, using A-Z,a-z,0-9 only
//
std::string
randomWord (bool alphaNumeric, const std::vector<std::string>& options)
{
    if (options.size () > 0) { return options[random_int (options.size ())]; }
    else
    {
        int         length = random_int (32);
        std::string word (length, ' ');
        for (int l = 0; l < length; ++l)
        {
            if (alphaNumeric)
            {
                int index =
                    random_int (62); // 26 letters*2 for case + 10 digits
                if (index < 26) { word[l] = 'A' + index; }
                else if (index < 52) { word[l] = 'a' + (index - 26); }
                else { word[l] = '0' + (index - 52); }
            }
            else { word[l] = random_int (256); }
        }
        return word;
    }
}

void
testLargeManifest (const string& tempDir)
{
    const string fn = tempDir + "id_manifest.exr";
    random_reseed (1);
    //
    // generate 20 random files, looking for trouble

    for (int pass = 0; pass < 20; ++pass)
    {

        //
        // decide on strategy for word generation
        //
        //
        bool alphaNumeric =
            random_int (2); // only characters in set [A-Za-z0-9], or all bytes
        bool useWordList = random_int (
            2); // each 'word' is from a small list of choices - should improve compression
        vector<string> randomWords;
        if (useWordList)
        {
            int wordListSize = random_int (255) + 1;
            randomWords.resize (wordListSize);
            for (int word = 0; word < wordListSize; ++word)
            {
                randomWords[word] =
                    randomWord (alphaNumeric, std::vector<std::string> ());
            }
        }

        IDManifest mfst;
        //
        // each manifest contains up to 10 channel groups, but can contain none
        //
        int groups = random_int (10);
        cerr << " testing manifest with " << groups
             << " channel groups of size ";
        for (int group = 0; group < groups; group++)
        {
            //
            // insert random number of randomly named channels into this group
            // must be at least one
            //
            int         channelsInGroup = random_int (9) + 1;
            set<string> channelGroup;
            for (int c = 0; c < channelsInGroup; ++c)
            {
                channelGroup.insert (
                    randomWord (alphaNumeric, std::vector<std::string> ()));
            }
            IDManifest::ChannelGroupManifest& m = mfst.add (channelGroup);

            //
            // random header
            //
            m.setLifetime (IDManifest::IdLifetime (random_int (3)));
            m.setEncodingScheme (
                random_int (2) ? IDManifest::ID_SCHEME
                               : IDManifest::ID2_SCHEME);
            m.setHashScheme (
                random_int (2) ? IDManifest::MURMURHASH3_32
                               : IDManifest::MURMURHASH3_64);

            // pick a number of components and generate them as random words
            int            componentsInGroup = random_int (10);
            vector<string> components (componentsInGroup);
            for (int c = 0; c < componentsInGroup; ++c)
            {
                components[c] = randomWord (alphaNumeric, randomWords);
            }
            m.setComponents (components);

            //
            // insert entries - each will have the correct number of components
            //
            int entriesInGroup = random_int (1200 * (pass + 1));

            cerr << entriesInGroup << ' ';
            cerr.flush ();

            for (int e = 0; e < entriesInGroup; ++e)
            {
                for (int c = 0; c < componentsInGroup; ++c)
                {
                    // each component consists of a random number of separated words
                    std::string        s;
                    int                words      = random_int (10);
                    static const char* separators = "/_-=,\\,.;|\t";
                    for (int w = 0; w < words; ++w)
                    {
                        s += randomWord (alphaNumeric, randomWords) +
                             separators[random_int (2)];
                    }
                    components[c] = s;
                }
                // insert the component list into the manifest - hash will be automatically generated for us
                m.insert (components);
            }
        }
        std::cerr << "....";
        cerr.flush ();
        doReadWriteManifest (mfst, fn, false);
        std::cerr << "ok\n";
    }
}

void
testMerge ()
{
    //
    // basic merge tests
    //
    IDManifest m1, m2;

    m1.add ("id");
    m1[0].setComponent ("name");
    m1[0].insert (1, "entryOne");

    {
        // two manifests with non-colliding channels - should append the two
        m2.add ("id2");
        m2[0].setComponent ("name");
        m2[0].setEncodingScheme (
            IDManifest::ID2_SCHEME); // different scheme should not cause issues
        m2[0].insert (2, "entryTwo");

        IDManifest m3;

        bool reply = m3.merge (m1);
        if (reply)
        {
            cerr << "unexpected return value from merge command: m1 into m3";
            assert (reply == false);
        }
        reply = m3.merge (m2);
        if (reply)
        {
            cerr << "unexpected return value from merge command: m2 into m3";
            assert (reply == false);
        }

        if (m3.size () != 2)
        {
            cerr
                << "expected manifest with two ChannelGroupManifests after merge operation";
            assert (m3.size () == 2);
        }

        if (m3[0] != m1[0])
        {
            cerr << "manifest merge of m1 failed\n";
            assert (m3[0] == m1[0]);
        }
        if (m3[1] != m2[0])
        {
            cerr << "manifest merge of m1 failed\n";
            assert (m3[0] == m1[0]);
        }
    }

    // two manifests with the same channel - should combine

    {
        IDManifest m3;
        m3.add ("id");
        //
        // these values should be ignored - merge will succeed
        // but merged manifest m5 should contain values from m1, not m3;
        //
        m3[0].setEncodingScheme (IDManifest::ID2_SCHEME);
        m3[0].setLifetime (IDManifest::LIFETIME_SHOT);
        m3[0].setHashScheme (IDManifest::NOTHASHED);
        m3[0].setComponent ("name");
        m3[0].insert (2, "entryTwo");

        IDManifest m4;
        m4.add ("id");
        m4[0].setComponent ("name");
        m4[0].insert (1, "entryOne");
        m4[0].insert (2, "entryTwo");

        IDManifest m5 = m1;

        bool reply = m5.merge (m3);
        if (reply)
        {
            cerr << "unexpected merge conflict of m3 into m5\n";
            cerr << "m1:\n" << m1 << "m3:\n" << m3 << "m5:\n" << m5;
            assert (reply == false);
        }

        if (m5 != m4)
        {
            cerr << "unexpected result from merge:\ngot " << m5 << "\nexpected "
                 << m4 << std::endl;
            assert (m4 == m5);
        }
    }

    // check expected failure situations

    {
        IDManifest m6;
        m6.add ("id");
        m6[0].setComponent ("notname");

        IDManifest m7    = m1;
        bool       reply = m7.merge (m6);
        if (reply == false)
        {
            cerr
                << "error: merge should have failed: different components in m6 and m7\n";
            assert (reply);
        }

        IDManifest m8;
        m8.add ("id");
        m8[0].setComponent ("name");
        m8[0].insert (1, "a_different_value");
        m8[0].insert (3, "a further value");

        IDManifest m9 = m1;
        reply         = m9.merge (m8);
        if (reply == false)
        {
            cerr
                << "error: merge should have failed: conflicting values of ID 1 in m8 and m9\n";
            assert (reply);
        }
        //
        // what m9 should be
        //
        IDManifest m10;
        m10.add ("id");
        m10[0].setComponent ("name");
        m10[0].insert (1, "entryOne");
        m10[0].insert (3, "a further value");

        if (m10 != m9)
        {
            cerr << "unexpected result from merge:\ngot " << m9 << " expected "
                 << m10 << endl;
            assert (m10 == m9);
        }
    }
}
} // namespace

void
testIDManifest (const std::string& tempDir)
{
    //
    // simple test that the manifest 'round trips' correctly
    //
    testReadWriteManifest (tempDir);

    //
    // test manifest merge operations
    //
    testMerge ();

    // stress test - will randomly generate 'edge cases'
    testLargeManifest (tempDir);

    // test the API prevents creating invalid manifests
    testDoingBadThings ();

    // test that damaged manifests are detected
    testDamagedManifests ();
}
