#!/usr/bin/env python3

#
# SPDX-License-Identifier: BSD-3-Clause
# Copyright Contributors to the OpenEXR Project.
#

from __future__ import print_function
import sys
import os
import tempfile
import atexit
import unittest
import numpy as np
import fractions
from io import BytesIO

import OpenEXR

test_dir = os.path.dirname(__file__)

outfilenames = []
def mktemp_outfilename():
    fd, outfilename = tempfile.mkstemp(".exr")
    os.close(fd)
    global outfilenames
    outfilenames += outfilename
    return outfilename

def cleanup():
    for outfilename in outfilenames:
        if os.path.isfile(outfilename):
            print(f"deleting {outfilename}")
            os.unlink(outfilename)
atexit.register(cleanup)


def equalWithRelError (x1, x2, e):
    return ((x1 - x2) if (x1 > x2) else (x2 - x1)) <= e * (x1 if (x1 > 0) else -x1)

def compare_files(lhs, rhs):

    if len(lhs.parts) != len(rhs.parts):
        raise Exception(f"#parts differs: {len(lhs.parts)} {len(rhs.parts)}")

    for Plhs, Prhs in zip(lhs.parts,rhs.parts):
        compare_parts(Plhs, Prhs)

def is_default(name, value):

    if name == "screenWindowWidth":
        return value == 1.0

    if name == "type":
        return value == OpenEXR.scanlineimage

    return True

def compare_parts(lhs, rhs):

    attributes = set(lhs.header.keys()).union(set(rhs.header.keys()))

    for a in attributes:
        if a in ["channels"]:
            continue

        if a not in lhs.header:
            if not is_default(a, rhs.header[a]):
                raise Exception(f"attribute {a} not in lhs header")
        elif a not in rhs.header:
            if not is_default(a, lhs.header[a]):
                raise Exception(f"attribute {a} not in rhs header")
        else:
            compare_attributes(a, lhs.header[a], rhs.header[a])

    if len(lhs.channels) != len(rhs.channels):
        raise Exception(f"#channels in {lhs.name} differs: {len(lhs.channels)} {len(rhs.channels)}")

    for c in lhs.channels.keys():
        compare_channels(lhs.channels[c], rhs.channels[c])

def compare_attributes(name, lhs, rhs):

    # convert tuples to array for comparison
    
    if isinstance(lhs, tuple):
        lhs = np.array(lhs)
        
    if isinstance(rhs, tuple):
        rhs = np.array(rhs)
        
    if isinstance(lhs, np.ndarray) and isinstance(rhs, np.ndarray):
        if lhs.shape != rhs.shape:
            raise Exception(f"attribute {name}: array shapes differ: {lhs} {rhs}")
        close = np.isclose(lhs, rhs, 1e-5)
        if not np.all(close):
            raise Exception(f"attribute {name}: arrays differ: {lhs} {rhs}")
    elif isinstance(lhs, float) and isinstance(rhs, float):
        if not equalWithRelError(lhs, rhs, 1e05):
            if math.isfinite(lhs) and math.isfinite(rhs):
                raise Exception(f"attribute {name}: floats differ: {lhs} {rhs}")
    elif lhs != rhs:
        raise Exception(f"attribute {name}: values differ: {lhs} {rhs}")

def compare_channels(lhs, rhs):

    if (lhs.name != rhs.name or
        lhs.type() != rhs.type() or
        lhs.xSampling != rhs.xSampling or
        lhs.ySampling != rhs.ySampling):
        raise Exception(f"channel {lhs.name} differs: {lhs.__repr__()} {rhs.__repr__()}")
    if lhs.pixels.shape != rhs.pixels.shape:
        raise Exception(f"channel {lhs.name}: image size differs: {lhs.pixels.shape} vs. {rhs.pixels.shape}")
        
    close = np.isclose(lhs.pixels, rhs.pixels, 1e-5)
    if not np.all(close):
        for i in np.argwhere(close==False):
            y,x = i
            if math.isfinite(lhs.pixels[y,x]) and math.isfinite(rhs.pixels[y,x]):
                raise Exception(f"channel {lhs.name}: pixels {i} differ: {lhs.pixels[y,x]} {rhs.pixels[y,x]}")


def print_file(f, print_pixels = False):

    print(f"file {f.filename}")
    print(f"parts:")
    parts = f.parts
    for p in parts:
        print(f"  part: {p.name()} {p.type()} {p.compression()} height={p.height()} width={p.width()}")
        h = p.header
        for a in h:
            print(f"    header[{a}] {h[a]}")
        for n,c in p.channels.items():
            print(f"    channel[{c.name}] shape={c.pixels.shape} strides={c.pixels.strides} {c.type()} {c.pixels.dtype}")
            if print_pixels:
                for y in range(0,c.pixels.shape[0]):
                    s = f"      {c.name}[{y}]:"
                    for x in range(0,c.pixels.shape[1]):
                        s += f" {c.pixels[y][x]}"
                    print(s)

def preview_pixels_equal(a, b):

    if a.shape != b.shape:
        return False

    for y in range(0,a.shape[0]):
        for x in range(0,a.shape[1]):
            if len(a[y][x]) != len(b[y][x]):
                for i in range(0,len(a[y][x])):
                    if a[y][x][i] != b[y][x][i]:
                        return False

    return True

class TestUnittest(unittest.TestCase):

    def setUp(self):
        # Print the name of the current test method
        print(f"Running test {self.id().split('.')[-1]}")

    def test_tuple(self):

        width = 5
        height = 10
        size = width * height
        Z = np.array([i for i in range(0,size)], dtype='uint32').reshape((height, width))
        channels = { "Z" : Z }

        header = {}
        header["t2i"] = (0,1)
        header["t2f"] = (2.3,4.5)
        header["t3i"] = (0,1,2)
        header["t3f"] = (3.4,5.6,7.8)

        header["a2f"] = np.array((1.2, 3.4), 'float32')
        header["a2d"] = np.array((1.2, 3.4), 'float64')
        header["a3f"] = np.array((1.2, 3.4, 5.6), 'float32')
        header["a3d"] = np.array((1.2, 3.4, 5.6), 'float64')

        header["a33f"] = np.identity(3, 'float32') 
        header["a33d"] = np.identity(3, 'float64') 
        header["a44f"] = np.identity(4, 'float32') 
        header["a44d"] = np.identity(4, 'float64') 

        outfilename = mktemp_outfilename()
        with OpenEXR.File(header, channels) as outfile:

            outfile.write(outfilename)

            with OpenEXR.File(outfilename) as infile:
                compare_files (infile, outfile)
                
        with self.assertRaises(Exception):
            header["v"] = (0,"x")
            with OpenEXR.File(header, channels) as outfile:
                outfile.write(outfilename)

        # tuple must be either all int or all float
        with self.assertRaises(Exception):
            header["v"] = (1,2.3)
            with OpenEXR.File(header, channels) as outfile:
                outfile.write(outfilename)

        os.remove(outfilename)

    def test_read_write(self):

        #
        # Read a file and write it back out, then read the freshly-written
        # file to validate it's the same.
        #

        infilename = f"{test_dir}/test.exr"
        with OpenEXR.File(infilename) as infile:

            outfilename = mktemp_outfilename()
            infile.write(outfilename)

            with OpenEXR.File(outfilename) as outfile:
                compare_files(outfile, infile)

    def test_read_exr_from_bytesio_matches_disk(self):
        #
        # Read path: same bytes as on disk, opened via BytesIO, must match
        # OpenEXR.File(path). Fails until File() accepts a binary buffer / stream.
        #
        infilename = f"{test_dir}/test.exr"
        with open(infilename, "rb") as f:
            raw = f.read()
        buf = BytesIO(raw)

        with OpenEXR.File(infilename) as from_disk:
            with OpenEXR.File(buf) as from_buffer:
                compare_files(from_buffer, from_disk)

    def test_read_write_exr_bytesio_roundtrip(self):
        #
        # Full in-memory round trip (mirrors test_read_write): read from disk,
        # write EXR bytes into a BytesIO, read back from the buffer.
        # Fails until File.write() accepts a binary writable.
        #
        infilename = f"{test_dir}/test.exr"
        with OpenEXR.File(infilename) as infile:
            buf = BytesIO()
            infile.write(buf)
            buf.seek(0)
            with OpenEXR.File(buf) as reread:
                compare_files(reread, infile)

    def test_keycode(self):

        filmMfcCode = 1
        filmType = 2
        prefix = 3
        count = 4
        perfOffset = 5
        perfsPerFrame = 6
        perfsPerCount = 20

        k = OpenEXR.KeyCode(filmMfcCode, filmType, prefix, count, perfOffset, perfsPerFrame, perfsPerCount)

        assert (k.filmMfcCode == filmMfcCode and
                k.filmType == filmType and
                k.prefix == prefix and
                k.count == count and
                k.perfOffset == perfOffset and
                k.perfsPerFrame == perfsPerFrame and
                k.perfsPerCount == perfsPerCount)

    def test_timecode_packing_enum(self):

        Packing = OpenEXR.TimeCode.Packing
        assert Packing.TV60_PACKING != Packing.TV50_PACKING
        assert Packing.TV50_PACKING != Packing.FILM24_PACKING
        assert Packing.TV60_PACKING != Packing.FILM24_PACKING

    def test_timecode_time_and_flags(self):

        # dropFrame and colorFrame are left off: FILM24 packing drops
        # both and TV50 packing drops dropFrame, so they would not
        # survive a round trip through every packing.
        hours = 12
        minutes = 34
        seconds = 56
        frame = 23
        dropFrame = False
        colorFrame = False
        fieldPhase = True
        bgf0 = True
        bgf1 = False
        bgf2 = True

        t = OpenEXR.TimeCode(hours, minutes, seconds, frame,
                             dropFrame, colorFrame, fieldPhase,
                             bgf0, bgf1, bgf2,
                             1, 2, 3, 4, 5, 6, 7, 8)

        Packing = OpenEXR.TimeCode.Packing
        for packing in (Packing.TV60_PACKING,
                        Packing.TV50_PACKING,
                        Packing.FILM24_PACKING):
            value = t.timeAndFlags(packing)
            u = OpenEXR.TimeCode()
            u.setTimeAndFlags(value, packing)
            assert (u.hours == hours and
                    u.minutes == minutes and
                    u.seconds == seconds and
                    u.frame == frame and
                    u.dropFrame == dropFrame and
                    u.colorFrame == colorFrame and
                    u.fieldPhase == fieldPhase and
                    u.bgf0 == bgf0 and
                    u.bgf1 == bgf1 and
                    u.bgf2 == bgf2), packing

        # The default packing is TV60, as in C++.
        assert t.timeAndFlags() == t.timeAndFlags(Packing.TV60_PACKING)
        u = OpenEXR.TimeCode()
        u.setTimeAndFlags(t.timeAndFlags())
        assert u == OpenEXR.TimeCode(hours, minutes, seconds, frame,
                                     dropFrame, colorFrame, fieldPhase,
                                     bgf0, bgf1, bgf2,
                                     0, 0, 0, 0, 0, 0, 0, 0)

        # Signatures must not leak raw C++ type names.
        assert "::" not in OpenEXR.TimeCode.timeAndFlags.__doc__
        assert "::" not in OpenEXR.TimeCode.setTimeAndFlags.__doc__

    def test_timecode_binary_group(self):

        # Each of the 8 binary groups is 4 bits of userData; group 1 is
        # the least significant nibble.
        t = OpenEXR.TimeCode()
        values = {group: (group * 3) % 16 for group in range(1, 9)}
        for group, value in values.items():
            t.setBinaryGroup(group, value)

        # Read back after all writes, so a group that overwrites its
        # neighbours is caught.
        for group, value in values.items():
            assert t.binaryGroup(group) == value, group

        expected = sum(value << (4 * (group - 1))
                       for group, value in values.items())
        assert t.userData == expected

        # Groups are numbered 1 to 8, as in C++.
        for group in (0, 9):
            with self.assertRaises(Exception):
                t.binaryGroup(group)
            with self.assertRaises(Exception):
                t.setBinaryGroup(group, 1)

    def test_empty_header(self):

        # Construct a file from scratch and write it.

        width = 10
        height = 20
        size = width * height
        Z = np.array([i for i in range(0,size)], dtype='uint32').reshape((height, width))
        channels = { "Z" : OpenEXR.Channel(Z, 1, 1) }

        header = {}

        with OpenEXR.File(header, channels) as outfile:

            outfilename = mktemp_outfilename()
            outfile.write(outfilename)

            with OpenEXR.File(outfilename) as infile:
                compare_files (infile, outfile)

        os.remove(outfilename)
                
    def test_write_uint(self):

        # Construct a file from scratch and write it.

        width = 5
        height = 10
        size = width * height
        R = np.array([i for i in range(0,size)], dtype='uint32').reshape((height, width))
        G = np.array([i*2 for i in range(0,size)], dtype='uint32').reshape((height, width))
        B = np.array([i*3 for i in range(0,size)], dtype='uint32').reshape((height, width))
        A = np.array([i*5 for i in range(0,size)], dtype='uint32').reshape((height, width))
        channels = {
            "R" : OpenEXR.Channel(R, 1, 1),
            "G" : OpenEXR.Channel(G, 1, 1),
            "B" : OpenEXR.Channel(B, 1, 1),
            "A" : OpenEXR.Channel(A, 1, 1), 
        }

        header = {}

        with OpenEXR.File(header, channels) as outfile:

            # confirm that the write assigned names to the channels
            self.assertEqual(outfile.channels()['A'].name, "A")

            outfilename = mktemp_outfilename()
            outfile.write(outfilename)

            # Verify reading it back gives the same data
            with OpenEXR.File(outfilename, separate_channels=True) as infile:

                compare_files(infile, outfile)
        
        os.remove(outfilename)

    def test_write_half(self):

        # Construct a file from scratch and write it.

        width = 10
        height = 20
        size = width * height
        R = np.array([i for i in range(0,size)], dtype='e').reshape((height, width))
        G = np.array([i*10 for i in range(0,size)], dtype='e').reshape((height, width))
        B = np.array([i*100 for i in range(0,size)], dtype='e').reshape((height, width))
        A = np.array([i/size for i in range(0,size)], dtype='e').reshape((height, width))
        channels = {
            "A" : OpenEXR.Channel("A", A, 1, 1), 
            "B" : OpenEXR.Channel("B", B, 1, 1),
            "G" : OpenEXR.Channel("G", G, 1, 1),
            "R" : OpenEXR.Channel("R", R, 1, 1)
        }

        header = {}

        with OpenEXR.File(header, channels) as outfile:

            outfilename = mktemp_outfilename()
            outfile.write(outfilename)

            # Verify reading it back gives the same data
            with OpenEXR.File(outfilename, separate_channels=True) as infile:
                compare_files (infile, outfile)
                if "name" in infile.header():
                   raise Exception(f"name attribute was added to single part half file")

        os.remove(outfilename)

    def test_write_tiles(self):

        # Construct a file from scratch and write it.

        width = 10
        height = 20
        size = width * height
        R = np.array([i for i in range(0,size)], dtype='e').reshape((height, width))
        G = np.array([i*10 for i in range(0,size)], dtype='e').reshape((height, width))
        B = np.array([i*100 for i in range(0,size)], dtype='e').reshape((height, width))
        A = np.array([i/size for i in range(0,size)], dtype='e').reshape((height, width))
        channels = {
            "A" : OpenEXR.Channel("A", A, 1, 1), 
            "B" : OpenEXR.Channel("B", B, 1, 1),
            "G" : OpenEXR.Channel("G", G, 1, 1),
            "R" : OpenEXR.Channel("R", R, 1, 1)
        }

        header = { "type" : OpenEXR.tiledimage,
                   "tiles" : OpenEXR.TileDescription() }

        with OpenEXR.File(header, channels) as outfile:
            outfilename = mktemp_outfilename()
            outfile.write(outfilename)

            # Verify reading it back gives the same data
            with OpenEXR.File(outfilename, separate_channels=True) as infile:
                compare_files(infile, outfile)

        os.remove(outfilename)

    def test_write_subsampled(self):

        # Subsampled channels are written from arrays of the sampled
        # size, the same shape they have when the file is read back.

        width = 10
        height = 20
        size = (width // 2) * (height // 2)
        RY = np.array([i for i in range(0,size)], dtype='f').reshape((height // 2, width // 2))
        BY = np.array([i*10 for i in range(0,size)], dtype='f').reshape((height // 2, width // 2))
        RGB = np.array([i for i in range(0,size*3)], dtype='f').reshape((height // 2, width // 2, 3))

        header = { "dataWindow" : ((0,0), (width-1, height-1)),
                   "displayWindow" : ((0,0), (width-1, height-1)) }

        for channels, separate in [
                ({ "BY" : OpenEXR.Channel("BY", BY, 2, 2),
                   "RY" : OpenEXR.Channel("RY", RY, 2, 2) }, True),
                ({ "RGB" : OpenEXR.Channel("RGB", RGB, 2, 2) }, False)]:

            with OpenEXR.File(header, channels) as outfile:
                outfilename = mktemp_outfilename()
                outfile.write(outfilename)

                # Verify reading it back gives the same data
                with OpenEXR.File(outfilename, separate_channels=separate) as infile:
                    compare_files(infile, outfile)

            os.remove(outfilename)

    def test_write_noncontiguous(self):

        # Transposed, sliced, and reversed numpy views have strides that
        # differ from C order; they must be written as they appear in
        # Python, not read as if they were contiguous.

        buf = np.arange(64, dtype='f').reshape(8, 8)
        Y = buf[:4, :4][::-1]
        RGB = np.arange(48, dtype='f').reshape(4, 4, 3)[:, ::-1]
        Z = buf[:4, :4].T

        M = np.arange(16, dtype='f').reshape(4, 4)[::-1, ::-1]
        V = np.array([1.0, 2.0, 3.0, 4.0, 5.0, 6.0], dtype='f')[::-2]

        dt = np.dtype({
            "names": ["r", "g", "b", "a"],
            "formats": ["u1", "u1", "u1", "u1"],
            "offsets": [0, 1, 2, 3],
        })
        P = np.array([(i,i,i,i) for i in range(0,16)], dtype=dt).reshape((4,4))[::-1]

        header = { "compression" : OpenEXR.NO_COMPRESSION,
                   "m44f" : M,
                   "v3f" : V,
                   "preview" : OpenEXR.PreviewImage(P) }
        channels = { "Y" : Y, "RGB" : RGB, "Z" : Z }

        outfilename = mktemp_outfilename()
        with OpenEXR.File(header, channels) as outfile:
            outfile.write(outfilename)

        with OpenEXR.File(outfilename, separate_channels=False) as infile:
            assert np.array_equal(infile.channels()["Y"].pixels, Y)
            assert np.array_equal(infile.channels()["RGB"].pixels, RGB)
            assert np.array_equal(infile.channels()["Z"].pixels, Z)
            assert np.array_equal(infile.header()["m44f"], M)
            assert np.array_equal(infile.header()["v3f"], V)
            assert preview_pixels_equal(infile.header()["preview"].pixels, P)

        os.remove(outfilename)

        # Deep pixels, and the object array that holds them

        D = np.empty((2, 4), dtype=object)
        for y in range(2):
            for x in range(4):
                D[y, x] = np.arange(4, dtype='f')[::-1] + 10 * (4 * y + x)
        D = D[:, ::2]

        header = { "compression" : OpenEXR.NO_COMPRESSION,
                   "type" : OpenEXR.deepscanline }

        with OpenEXR.File(header, { "Z" : D }) as outfile:
            outfile.write(outfilename)

        with OpenEXR.File(outfilename) as infile:
            Q = infile.channels()["Z"].pixels
            for y in range(2):
                for x in range(2):
                    assert np.array_equal(Q[y, x], D[y, x])

        os.remove(outfilename)

    def test_write_zero_stride(self):

        # A broadcast numpy view has a stride of 0 along the broadcast
        # axis, and the Slice reads a stride of 0 as a request for the
        # default value, so such an array would otherwise be written as
        # if it were contiguous.

        row = np.arange(4, dtype='f')
        plane = np.arange(16, dtype='f').reshape(4, 4)

        arrays = {
            "Y" : np.broadcast_to(row, (4, 4)),                 # yStride is 0
            "Z" : np.broadcast_to(row.reshape(4, 1), (4, 4)),   # xStride is 0
        }

        outfilename = mktemp_outfilename()

        header = { "compression" : OpenEXR.NO_COMPRESSION }
        with OpenEXR.File(header, dict(arrays)) as outfile:
            outfile.write(outfilename)

        with OpenEXR.File(outfilename) as infile:
            for name, pixels in arrays.items():
                np.testing.assert_array_equal(infile.channels()[name].pixels,
                                              pixels, err_msg=name)

        os.remove(outfilename)

        rgb_arrays = {
            # all three components broadcast from one pixel
            "rgb_pixel" : np.broadcast_to(np.array([1.0, 2.0, 3.0], dtype='f'),
                                          (4, 4, 3)),
            # only the channel stride is 0
            "rgb_plane" : np.broadcast_to(plane[:, :, np.newaxis], (4, 4, 3)),
        }

        for name, pixels in rgb_arrays.items():
            header = { "compression" : OpenEXR.NO_COMPRESSION }
            with OpenEXR.File(header, { "RGB" : pixels }) as outfile:
                outfile.write(outfilename)

            with OpenEXR.File(outfilename, separate_channels=False) as infile:
                np.testing.assert_array_equal(infile.channels()["RGB"].pixels,
                                              pixels, err_msg=name)

            os.remove(outfilename)

    def test_modify_in_place(self):

        #
        # Test modifying header attributes in place
        #

        infilename = f"{test_dir}/test.exr"
        with OpenEXR.File(infilename, separate_channels=True) as f:

            # set the value of an existing attribute
            par = 2.3
            f.parts[0].header["pixelAspectRatio"] = par

            # add a new attribute
            f.parts[0].header["foo"] = "bar"

            dt = np.dtype({
                "names": ["r", "g", "b", "a"],
                "formats": ["u4", "u4", "u4", "u4"],
                "offsets": [0, 4, 8, 12],
            })
            pwidth = 3
            pheight = 3
            psize = pwidth * pheight
            P = np.array([ [(0,0,0,0), (1,1,1,1), (2,2,2,2) ],
                           [(3,3,3,3), (4,4,4,4), (5,5,5,5) ],
                           [(6,6,6,6), (7,7,7,7), (8,8,8,8) ] ], dtype=dt).reshape((pwidth,pheight))
            f.parts[0].header["preview"] = OpenEXR.PreviewImage(P)

            # Modify a pixel value
            f.parts[0].channels["R"].pixels[0][1] = 42.0
            f.channels()["G"].pixels[2][3] = 666.0

            # write to a new file
            outfilename = mktemp_outfilename()
            f.write(outfilename)

        # read the new file
        with OpenEXR.File(outfilename, separate_channels=True) as m:

            # validate the values are the same
            eps = 1e-5
            mpar = m.parts[0].header["pixelAspectRatio"]
            assert equalWithRelError(m.parts[0].header["pixelAspectRatio"], par, eps)
            assert m.parts[0].header["foo"] == "bar"

            assert preview_pixels_equal(m.parts[0].header["preview"].pixels, P)

            assert equalWithRelError(m.parts[0].channels["R"].pixels[0][1], 42.0, eps)
            assert equalWithRelError(m.parts[0].channels["G"].pixels[2][3], 666.0, eps)

    def test_header_only_invalid_input(self):
        invalid_data = b"not an EXR file"
        with tempfile.TemporaryDirectory() as tmpdir:
            filename = os.path.join(tmpdir, "invalid.exr")
            with open(filename, "wb") as output:
                output.write(invalid_data)

            for source in (filename, BytesIO(invalid_data)):
                with self.subTest(source=type(source).__name__):
                    with self.assertRaisesRegex(RuntimeError, "Unable to open"):
                        OpenEXR.File(source, header_only=True)

    def test_header_only(self):

        #
        # Test modifying header when reading just the header.
        #

        multipartfilename = f"{test_dir}/multipart.exr"

        height, width = (20, 10)
        Z = np.zeros((height, width), dtype='f')
        P0 = OpenEXR.Part({"compression" : OpenEXR.ZIP_COMPRESSION,
                           "type" : OpenEXR.scanlineimage,
                           "foo" : "foo0",
                           "n" : 9,
                           "d" : 1.0 },
                          {"Z" : Z })

        R = np.random.rand(height, width).astype('f')
        G = np.random.rand(height, width).astype('f')
        B = np.random.rand(height, width).astype('f')
        P1 = OpenEXR.Part({"compression" : OpenEXR.ZIP_COMPRESSION,
                           "type" : OpenEXR.scanlineimage,
                           "foo" : "foo1",
                           "m" : 9,
                           "D" : 1.0 },
                          { "R" : R, "G" : G, "B" : B })

        f = OpenEXR.File([P0, P1])
        f.write(multipartfilename)

        # validate that the file has the proper values
        with OpenEXR.File(multipartfilename) as o:
            assert o.parts[0].name() == "Part0"
            assert o.parts[0].width() == 10
            assert o.parts[0].height() == 20
            assert o.parts[0].header["foo"] == "foo0"
            assert o.parts[0].header["n"] == 9
            assert o.parts[1].name() == "Part1"
            assert o.parts[1].width() == 10
            assert o.parts[1].height() == 20
            assert o.parts[1].header["foo"] == "foo1"
            assert o.parts[1].header["m"] == 9

        with open(multipartfilename, "rb") as source:
            multipart_bytes = source.read()

        with OpenEXR.File(multipartfilename, separate_channels=True, header_only=True) as f:
            with OpenEXR.File(BytesIO(multipart_bytes), separate_channels=True, header_only=True) as stream_file:
                assert len(f.parts) == len(stream_file.parts) == 2
                compare_files(f, stream_file)
                for part in f.parts + stream_file.parts:
                    assert not part.channels

            # change the value of an existing attribute
            f.parts[0].header["foo"] = "foo0!"
            f.parts[0].header["n"] = 99
            f.parts[1].header["foo"] = "foo1!"
            f.parts[1].header["m"] = 42

            # add a new attribute
            f.parts[0].header["bar"] = "bar0"
            f.parts[1].header["bar"] = "bar1"
            
            del f.parts[0].header["d"]
            del f.parts[1].header["D"]
            
            # write to a new file
            outfilename = mktemp_outfilename()
            f.write(outfilename)

        with OpenEXR.File(multipartfilename, separate_channels=True) as f:

            # read the new file
            with OpenEXR.File(outfilename, separate_channels=True) as m:

                # f has the original values
                # m has the modified values
                # Modify f again manually and validate that they match
            
                f.parts[0].header["foo"] = "foo0!"
                f.parts[0].header["n"] = 99
                f.parts[1].header["foo"] = "foo1!"
                f.parts[1].header["m"] = 42
                f.parts[0].header["bar"] = "bar0"
                f.parts[1].header["bar"] = "bar1"
                del f.parts[0].header["d"]
                del f.parts[1].header["D"]

                compare_files(f, m)

    def test_preview_image(self):

        width = 5
        height = 10
        size = width * height
        Z = np.array([i*5 for i in range(0,size)], dtype='uint32').reshape((height, width))
        channels = { "Z" : OpenEXR.Channel("Z", Z, 1, 1) }

        dt = np.dtype({
            "names": ["r", "g", "b", "a"],
            "formats": ["u4", "u4", "u4", "u4"],
            "offsets": [0, 4, 8, 12],
        })
        pwidth = 3
        pheight = 3
        psize = pwidth * pheight
        P = np.array([(i,i,i,i) for i in range(0,psize)], dtype=dt).reshape((pwidth,pheight))

        header = {}
        header["preview"] = OpenEXR.PreviewImage(P)

        with OpenEXR.File(header, channels) as outfile:

            outfilename = mktemp_outfilename()
            outfile.write(outfilename)

            with OpenEXR.File(outfilename) as infile:

                Q = infile.header()["preview"].pixels

                assert preview_pixels_equal(P, Q)

                compare_files (infile, outfile)

        os.remove(outfilename)

    def test_write_float_vector_ndarray(self):

        channels = {
            "Z" : np.zeros((1, 1), dtype='uint32')
        }
        header = {
            "floatvector32" : np.array([0.0, 1.0, 2.0, 3.0], dtype='float32'),
            "singlevalue32" : np.array([0.5], dtype='float32')
        }

        with OpenEXR.File(header, channels) as outfile:

            outfilename = mktemp_outfilename()
            outfile.write(outfilename)

            with OpenEXR.File(outfilename) as infile:
                self.assertEqual(infile.header()["floatvector32"], [0.0, 1.0, 2.0, 3.0])
                self.assertEqual(infile.header()["singlevalue32"], [0.5])

        os.remove(outfilename)

    def test_write_float(self):

        # Construct a file from scratch and write it.

        width = 50
        height = 1
        size = width * height
        R = np.array([i for i in range(0,size)], dtype='f').reshape((height, width))
        G = np.array([i*10 for i in range(0,size)], dtype='f').reshape((height, width))
        B = np.array([i*100 for i in range(0,size)], dtype='f').reshape((height, width))
        A = np.array([i*1000 for i in range(0,size)], dtype='f').reshape((height, width))
        channels = {
            "R" : OpenEXR.Channel("R", R, 1, 1),
            "G" : OpenEXR.Channel("G", G, 1, 1),
            "B" : OpenEXR.Channel("B", B, 1, 1),
            "A" : OpenEXR.Channel("A", A, 1, 1)
        }

        header = {}
        header["floatvector"] = [1.0, 2.0, 3.0]
        header["stringvector"] = ["do", "re", "me"]
        header["chromaticities"] = (1.0,2.0, 3.0,4.0, 5.0,6.0,7.0,8.0)
        header["box2i"] = ((0,1), (2,3))
        header["box2f"] = ((0.0,1.0), (2.0,3.0))
        header["bytes"] = OpenEXR.Bytes(b"\x76\x2f\x31\x01", "guess to win a prize")
        header["bytes0"] = OpenEXR.Bytes(b'')
        header["opaque"] = OpenEXR.OpaqueAttribute(b'',"Hello")
        header["compression"] = OpenEXR.ZIPS_COMPRESSION
        header["double"] = np.array([42000.0], 'float64')
        header["float"] = 4.2
        header["int"] = 42
        header["keycode"] = OpenEXR.KeyCode(0,0,0,0,0,4,64)
        header["lineorder"] = OpenEXR.INCREASING_Y
        header["m33f"] = np.identity(3, 'float32') 
        header["m33d"] = np.identity(3, 'float64') 
        header["m44f"] = np.identity(4, 'float32') 
        header["m44d"] = np.identity(4, 'float64') 
        header["rational"] = fractions.Fraction(1,3)
        header["string"] = "stringy"
        header["timecode"] = OpenEXR.TimeCode(1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18)
        header["v2i"] = (1,2)
        header["v2f"] = (1.2,3.4)
        header["v2d"] = (1.2,3.4)
        header["v3i"] = (1,2,3)
        header["v3f"] = (1.2,3.4,5.6)
        header["v3d"] = (1.2,3.4,5.6)

        with OpenEXR.File(header, channels) as outfile:

            outfilename = mktemp_outfilename()
            outfile.write(outfilename)
                  
            # Verify reading it back gives the same data
            with OpenEXR.File(outfilename, separate_channels=True) as infile:
                compare_files (infile, outfile)

        os.remove(outfilename)

    def test_unfinished_multipart_load(self):

        #
        # Multipart files may list more part headers than have valid
        # pixel data (interrupted write). Loading should return only
        # parts whose pixels read successfully, not fail the entire
        # file open.
        #
        # The test file unfinished_multipart.exr has 4 parts, 2 valid
        # and 2 invalid. The default read should return 2 parts; the
        # header_only read should return all 4 parts.
        #

        path = f"{test_dir}/unfinished_multipart.exr"
        num_parts = 4
        num_good = 2

        with OpenEXR.File(path, separate_channels=True) as f:
            self.assertEqual(len(f.parts), num_good)
            for i in range(num_good):
                self.assertIn('Z', f.parts[i].channels)
                self.assertEqual(f.parts[i].channels['Z'].pixels.shape, (8, 8))
            self.assertEqual(f.parts[0].name(), 'Part0')
            self.assertEqual(f.parts[1].name(), 'Part1')

        with OpenEXR.File(path, separate_channels=True, header_only=True) as f:
            self.assertEqual(len(f.parts), num_parts)

    def test_write_2part(self):

        #
        # Construct a 2-part file by replicating the header and channels
        #

        width = 10
        height = 20
        size = width * height
        R = np.array([i for i in range(0,size)], dtype='f').reshape((height, width))
        G = np.array([i*10 for i in range(0,size)], dtype='f').reshape((height, width))
        B = np.array([i*100 for i in range(0,size)], dtype='f').reshape((height, width))
        A = np.array([i*1000 for i in range(0,size)], dtype='f').reshape((height, width))
        channels = {
            "R" : OpenEXR.Channel("R", R, 1, 1),
            "G" : OpenEXR.Channel("G", G, 1, 1),
            "B" : OpenEXR.Channel("B", B, 1, 1),
            "A" : OpenEXR.Channel("A", A, 1, 1)
        }

        pwidth = 3
        pheight = 3
        psize = pwidth * pheight

        dt = np.dtype({
            "names": ["r", "g", "b", "a"],
            "formats": ["u4", "u4", "u4", "u4"],
            "offsets": [0, 4, 8, 12],
        })
        P = np.array([(i,i,i,i) for i in range(0,psize)], dtype=dt).reshape((pwidth,pheight))

        def make_header():
            header = {}
            header["floatvector"] = [1.0, 2.0, 3.0]
            return header
            header["stringvector"] = ["do", "re", "me"]
            header["chromaticities"] = (1.0,2.0, 3.0,4.0, 5.0,6.0,7.0,8.0)
            header["box2i"] = ((0,1),(2,3))
            header["box2f"] = ((0.0,1.0),(2.0,3.0))
            header["compression"] = OpenEXR.ZIPS_COMPRESSION
            header["double"] = np.array([42000.0], 'float64')
            header["float"] = 4.2
            header["int"] = 42
            header["keycode"] = OpenEXR.KeyCode(0,0,0,0,0,4,64)
            header["lineorder"] = OpenEXR.INCREASING_Y
            header["m33f"] = np.identity(3, 'float32')
            header["m33d"] = np.identity(3, 'float64')
            header["m44f"] = np.identity(4, 'float32')
            header["m44d"] = np.identity(4, 'float64')
            header["preview"] = OpenEXR.PreviewImage(P)
            header["rational"] = fractions.Fraction(1,3)
            header["string"] = "stringy"
            header["timecode"] = OpenEXR.TimeCode(1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18)
            header["v2i"] = (1,2)
            header["v2f"] = (1.2,3.4)
            header["v2d"] = (1.2,3.4)
            header["v3i"] = (1,2,3)
            header["v3f"] = (1.2,3.4,5.6)
            header["v3d"] = (1.2,3.4,5.6)
            return header

        header1 = make_header()
        header2 = make_header()

        P1 = OpenEXR.Part(header1, channels, "Part1")
        P2 = OpenEXR.Part(header2, channels, "Part2")

        parts = [P1, P2]
        with OpenEXR.File(parts) as outfile2:

            outfilename = mktemp_outfilename()
            outfile2.write(outfilename)

            # Verify reading it back gives the same data
            with OpenEXR.File(outfilename, separate_channels=True) as i:
                compare_files (i, outfile2)

    def test_multithread_read(self):

        #
        # There's not a great way to test if multiple threads were
        # actually used, but at least this confirms the API works.
        #

        width = 1000
        height = 1000
        size = width * height
        R = np.random.rand(height, width).astype('f')
        G = np.random.rand(height, width).astype('f')
        B = np.random.rand(height, width).astype('f')
        channels = {
            "R": OpenEXR.Channel("R", R),
            "G": OpenEXR.Channel("G", G),
            "B": OpenEXR.Channel("B", B),
        }

        # Write a file single-threaded, then read it back in

        singlethread_filename = mktemp_outfilename()
        with OpenEXR.File({}, channels) as outfile:
            outfile.write(singlethread_filename)

        with OpenEXR.File(singlethread_filename) as i0:

            # Write the same data as multithreaded, then read it back in, too.
            
            num_threads = 4
            OpenEXR.set_global_thread_count(num_threads)
            
            multithread_filename = mktemp_outfilename()
            with OpenEXR.File({}, channels, num_threads=num_threads) as outfile:
                outfile.write(multithread_filename)

            with OpenEXR.File(multithread_filename, num_threads=num_threads) as i1:
                compare_files(i0, i1)

    def test_max_image_and_tile_size(self):
        image_w, image_h = OpenEXR.getMaxImageSize()
        tile_w, tile_h = OpenEXR.getMaxTileSize()
        infilename = f"{test_dir}/test.exr"
        try:
            OpenEXR.setMaxImageSize(5, 10)
            OpenEXR.setMaxTileSize(512, 1024)
            self.assertEqual(OpenEXR.getMaxImageSize(), (5, 10))
            self.assertEqual(OpenEXR.getMaxTileSize(), (512, 1024))
            with self.assertRaises(Exception):
                OpenEXR.File(infilename)
        finally:
            OpenEXR.setMaxImageSize(image_w, image_h)
            OpenEXR.setMaxTileSize(tile_w, tile_h)

    def test_num_threads_default_uses_global_pool(self):
        #
        # num_threads=-1 (the default) should resolve to global_thread_count()
        # at File construction time.
        #
        width = 64
        height = 64
        R = np.random.rand(height, width).astype('f')
        channels = {"R": OpenEXR.Channel("R", R)}

        OpenEXR.set_global_thread_count(4)

        outfilename = mktemp_outfilename()
        with OpenEXR.File({}, channels) as outfile:
            outfile.write(outfilename)

        with OpenEXR.File(outfilename) as infile:
            self.assertEqual(infile.channels()["R"].pixels.shape, (height, width))

        with OpenEXR.File(outfilename, num_threads=-1) as infile:
            self.assertEqual(infile.channels()["R"].pixels.shape, (height, width))
        
    def test_gil_released_during_io(self):

        #
        # Verify that the GIL is released during I/O operations by checking
        # that a background thread can make progress while OpenEXR performs
        # file operations.
        #

        import threading
        import time

        counter = [0]
        stop_flag = [False]

        def background_worker():
            while not stop_flag[0]:
                counter[0] += 1
                time.sleep(0.001)

        # Create a moderately large image to ensure I/O takes measurable time
        width = 1000
        height = 1000
        size = width * height
        R = np.random.rand(height, width).astype('f')
        G = np.random.rand(height, width).astype('f')
        B = np.random.rand(height, width).astype('f')
        channels = {
            "R": OpenEXR.Channel("R", R),
            "G": OpenEXR.Channel("G", G),
            "B": OpenEXR.Channel("B", B),
        }

        # Start background thread
        thread = threading.Thread(target=background_worker)
        thread.start()

        # Let thread run briefly to establish baseline
        time.sleep(0.05)
        count_before = counter[0]

        # Perform I/O - if GIL is released, background thread will increment counter
        outfilename = mktemp_outfilename()
        with OpenEXR.File({}, channels) as outfile:
            outfile.write(outfilename)

        count_after_write = counter[0]

        # Now test reading
        with OpenEXR.File(outfilename) as infile:
            _ = infile.channels()

        count_after_read = counter[0]

        # Stop background thread
        stop_flag[0] = True
        thread.join()

        # If GIL was released, background thread should have made progress during I/O
        write_progress = count_after_write - count_before
        read_progress = count_after_read - count_after_write

        self.assertGreater(write_progress, 0,
            f"Background thread made no progress during write (GIL not released?)")
        self.assertGreater(read_progress, 0,
            f"Background thread made no progress during read (GIL not released?)")

        os.remove(outfilename)

    def test_box2i_numpy_scalars(self):

        # Verifying that numpy scalar values are also accepted for
        # Box2i type

        mn = np.array((0, 0), dtype=np.int32)
        mx = np.array((15, 15), dtype=np.int32)

        test_cases = [
            # python int
            ((0, 0), (15, 15)),  
            # numpy array
            (mn, mx),        
            # numpy scalar values                
            ((mn[0], mn[1]), (mx[0], mx[1])),    
        ]

        for data_window in test_cases:

            w = data_window[1][0] - data_window[0][0] + 1
            h = data_window[1][1] - data_window[0][1] + 1

            header = {
                "type": OpenEXR.scanlineimage,
                "dataWindow": data_window,
            }

            channels = {"RGB": np.zeros((h, w, 3), dtype=np.float16)}

            part = OpenEXR.Part(header, channels)
            f = OpenEXR.File([part])

            outfilename = mktemp_outfilename()
            f.write(outfilename)

            # Read back and verify the file structure & attributes
            with OpenEXR.File(outfilename, header_only=True) as infile:
                actual_window = infile.parts[0].header["dataWindow"]
                # Since getAttributeObject returns tuples of numpy arrays,
                # we need to convert them to standard python tuples before comparison
                actual_tuple = (
                    (int(actual_window[0][0]), int(actual_window[0][1])),
                    (int(actual_window[1][0]), int(actual_window[1][1]))
                )
                self.assertEqual(actual_tuple, ((0, 0), (15, 15)))

            if os.path.isfile(outfilename):
                os.remove(outfilename)

    def test_v2f_numpy_scalars(self):
        # Verifying that numpy scalar values are also accepted for
        # V2f (float vector) types. 

        # Setup numpy values for testing
        center_np_float32 = np.array((0.5, 0.75), dtype=np.float32)
        
        test_cases = [
            # python float 
            (0.0, 0.0),
            # numpy array
            center_np_float32,
            # numpy float scalars 
            (center_np_float32[0], center_np_float32[1]),
            # numpy float64 scalars 
            (np.float64(0.5), np.float64(0.5)),
        ]

        # Use a fixed data window for the file structure
        data_window = ((0, 0), (15, 15))
        w, h = 16, 16

        for center_value in test_cases:
            header = {
                "type": OpenEXR.scanlineimage,
                "dataWindow": data_window,
                "displayWindow": data_window,
                "screenWindowCenter": center_value,  
            }
            
            channels = {"RGB": np.zeros((h, w, 3), dtype=np.float16)}

            part = OpenEXR.Part(header, channels)
            f = OpenEXR.File([part])
            
            outfilename = mktemp_outfilename()
            f.write(outfilename)

            # Read back and verify the file structure & attributes
            with OpenEXR.File(outfilename, header_only=True) as inf:
                header_to_verify = inf.parts[0].header

                # Since getAttributeObject returns tuples of numpy arrays,
                # we need to convert them to standard python tuples before comparison
                act_dw = header_to_verify["dataWindow"]
                dw_tuple = (
                    (int(act_dw[0][0]), int(act_dw[0][1])),
                    (int(act_dw[1][0]), int(act_dw[1][1]))
                )
                self.assertEqual(dw_tuple, ((0, 0), (15, 15)))
                
                act_disp = header_to_verify["displayWindow"]
                disp_tuple = (
                    (int(act_disp[0][0]), int(act_disp[0][1])),
                    (int(act_disp[1][0]), int(act_disp[1][1]))
                )
                self.assertEqual(disp_tuple, ((0, 0), (15, 15)))
                
                actual_center = header_to_verify["screenWindowCenter"]
                center_tuple = (float(actual_center[0]), float(actual_center[1]))
                
                expected_center = (float(center_value[0]), float(center_value[1]))
                
                # Uses assertAlmostEqual on individual items to compare float values 
                self.assertAlmostEqual(center_tuple[0], expected_center[0], places=5)
                self.assertAlmostEqual(center_tuple[1], expected_center[1], places=5)
            
            if os.path.isfile(outfilename):
                os.remove(outfilename)

    def test_box2i_float_rejection(self):
        # dataWindow requires an integer-based bounding box (Box2i).
        # We test Python floats, NumPy float32, and NumPy float64.
        invalid_floats = [0.0, np.float32(0.0), np.float64(0.0)]
        
        for f in invalid_floats:
            invalid_float_box = ((f, f), (f + 15.0, f + 15.0))
            
            header = {
                "type": OpenEXR.scanlineimage,
                "dataWindow": invalid_float_box, 
            }
            channels = {"RGB": np.zeros((16, 16, 3), dtype=np.float16)}

            part = OpenEXR.Part(header, channels)

            outfilename = mktemp_outfilename()
            with self.assertRaises(Exception):
                with OpenEXR.File([part]) as exr_file:
                    exr_file.write(outfilename)

            if os.path.isfile(outfilename):
                os.remove(outfilename)

    def test_v2f_int_rejection(self):
        # screenWindowCenter requires floating-point coordinates (V2f).
        # We test Python ints, NumPy int32, and NumPy int64.
        invalid_ints = [1, np.int32(1), np.int64(1)]
        
        data_window = ((0, 0), (15, 15))
        
        for i in invalid_ints:
            invalid_int_center = (i, i + 1) 
            
            header = {
                "type": OpenEXR.scanlineimage,
                "dataWindow": data_window,
                "screenWindowCenter": invalid_int_center, 
            }
            channels = {"RGB": np.zeros((16, 16, 3), dtype=np.float16)}

            part = OpenEXR.Part(header, channels)

            outfilename = mktemp_outfilename()
            with self.assertRaises(Exception):
                with OpenEXR.File([part]) as exr_file:
                    exr_file.write(outfilename)

            if os.path.isfile(outfilename):
                os.remove(outfilename)
    
    def test_mixed_standard_and_numpy_scalars(self):

        # Allow mixed types seamlessly to match our convenient API design
        mixed_data_window = ((0, np.int32(0)), (15, np.int64(15)))

        header = {
            "type": OpenEXR.scanlineimage,
            "dataWindow": mixed_data_window,
        }

        channels = {"RGB": np.zeros((16, 16, 3), dtype=np.float16)}

        part = OpenEXR.Part(header, channels)
        f = OpenEXR.File([part])

        outfilename = mktemp_outfilename()

        f.write(outfilename)

        with OpenEXR.File(outfilename, header_only=True) as inf:
            act_dw = inf.parts[0].header["dataWindow"]
            # Since getAttributeObject returns tuples of numpy arrays,
            # we need to convert them to standard python tuples before comparison
            dw_tuple = (
                (int(act_dw[0][0]), int(act_dw[0][1])),
                (int(act_dw[1][0]), int(act_dw[1][1]))
            )
            self.assertEqual(dw_tuple, ((0, 0), (15, 15)))

        if os.path.isfile(outfilename):
            os.remove(outfilename)

    def test_noncontiguous_channels(self):
        # Non-contiguous numpy arrays must be written using their own strides
        # (issue #1929).

        h, w, n = 4, 6, 3
        stack = np.arange(h * w * n, dtype=np.float32).reshape(h, w, n)

        # 2D channels sliced out of the last axis of one array
        channels = {f"chan{i}": stack[:, :, i] for i in range(n)}
        
        # A transposed (Fortran-order) 2D view
        channels["transposed"] = np.asfortranarray(stack[:, :, 0])

        header = {"compression": OpenEXR.RLE_COMPRESSION,
                 "type": OpenEXR.scanlineimage}

        outfilename = mktemp_outfilename()
        try:
            # Copy the given dict because OpenEXR will modify it.
            # The following assertions need the original channels dict.
            with OpenEXR.File(header, dict(channels)) as outfile:
                outfile.write(outfilename)

            with OpenEXR.File(outfilename) as infile:
                for name, pixels in channels.items():
                    np.testing.assert_array_equal(
                        infile.channels()[name].pixels, pixels, err_msg=name
                    )
        finally:
            if os.path.isfile(outfilename):
                os.remove(outfilename)

    def test_noncontiguous_rgb_channels(self):
        # The R, G, B (and A) components of a 3D array are found
        # through the array's channel-axis stride, not the item size.
        h, w = 4, 6
        chw = np.arange(3 * h * w, dtype=np.float32).reshape(3, h, w)
        every_other = np.arange(h * w * 6, dtype=np.float32).reshape(h, w, 6)
        rgba = np.arange(h * w * 4, dtype=np.float32).reshape(h, w, 4)

        arrays = {
            "chw_transposed": chw.transpose(1, 2, 0),   # strides[2] = h*w*4
            "strided_components": every_other[:, :, ::2],  # strides[2] = 8
            "rgb_from_rgba": rgba[:, :, :3],
            "rgba": rgba,
        }

        header = {"compression": OpenEXR.RLE_COMPRESSION,
                "type": OpenEXR.scanlineimage}

        for name, pixels in arrays.items():
            key = "RGBA" if pixels.shape[2] == 4 else "RGB"
            outfilename = mktemp_outfilename()
            try:
                with OpenEXR.File(header, {key: pixels}) as outfile:
                    outfile.write(outfilename)

                with OpenEXR.File(outfilename) as infile:
                    np.testing.assert_array_equal(
                        infile.channels()[key].pixels, pixels, err_msg=name)
            finally:
                if os.path.isfile(outfilename):
                    os.remove(outfilename)

if __name__ == '__main__':
    unittest.main()
