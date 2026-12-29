#!/usr/bin/env python3

#
# SPDX-License-Identifier: BSD-3-Clause
# Copyright Contributors to the OpenEXR Project.
#

from __future__ import print_function
import sys
import os
import math
import random
from array import array

import OpenEXR
import Imath

test_dir = os.path.dirname(__file__)

FLOAT = Imath.PixelType(Imath.PixelType.FLOAT)
UINT = Imath.PixelType(Imath.PixelType.UINT)
HALF = Imath.PixelType(Imath.PixelType.HALF)

testList = []

#
# Write a simple exr file, read it back and confirm the data is the same.
#

def test_write_read():

    width = 100
    height = 100
    size = width * height

    h = OpenEXR.Header(width,height)
    h['b2i'] = Imath.Box2i(Imath.V2i(0, 0), Imath.V2i(10, 10))
    h['b2f'] = Imath.Box2f(Imath.V2f(0.25, 0.5), Imath.V2f(1.75, 2.5))
    h['v2f'] = Imath.V2f(0.0, 1.0)
    h['li'] = Imath.LineOrder(Imath.LineOrder.RANDOM_Y)
    h['chromaticities'] = Imath.Chromaticities(Imath.V2f(0.0,1.0),Imath.V2i(2.0,3.0),Imath.V2f(4.0,5.0),Imath.V2f(6.0,7.0))
    h['channels'] = {'R' : Imath.Channel(FLOAT),
                     'G' : Imath.Channel(FLOAT),
                     'B' : Imath.Channel(FLOAT),
                     'A' : Imath.Channel(FLOAT)} 
    h['tc'] = Imath.TimeCode(0,1,2,3)
    h['kc'] = Imath.KeyCode(1,2,3,4,5)
    h['r'] = Imath.Rational(1,3)
    h['c'] =  Imath.Compression(Imath.Compression.ZIP_COMPRESSION)
    h['td'] = Imath.TileDescription(64,64)
    o = OpenEXR.OutputFile(f"{test_dir}/write.exr", h)
    r = array('f', [n for n in range(size*0,size*1)]).tobytes()
    g = array('f', [n for n in range(size*1,size*2)]).tobytes()
    b = array('f', [n for n in range(size*2,size*3)]).tobytes()
    a = array('f', [n for n in range(size*3,size*4)]).tobytes()
    channels = {'R' : r, 'G' : g, 'B' : b, 'A' : a}
    o.writePixels(channels)
    o.close()

    i = OpenEXR.InputFile(f"{test_dir}/write.exr")
    ih = i.header()
    assert r == i.channel('R')
    assert g == i.channel('G')
    assert b == i.channel('B')
    assert a == i.channel('A')
    assert ih['b2i'] == h['b2i']
    assert isinstance(ih['b2f'], Imath.Box2f)
    assert ih['b2f'] == h['b2f']
    assert ih['v2f'] == h['v2f']
    assert ih['chromaticities'].red == h['chromaticities'].red
    assert ih['chromaticities'].green == h['chromaticities'].green
    assert ih['chromaticities'].blue == h['chromaticities'].blue
    assert ih['chromaticities'].white == h['chromaticities'].white
    assert ih['tc'] == h['tc']
    assert ih['kc'] == h['kc']
    assert ih['r'] == h['r']
    assert ih['c'] == h['c']
    assert ih['td'] == h['td']

testList.append(("test_write_read", test_write_read))

def test_fractional_box2f_and_chromaticities():
    path = f"{test_dir}/write_fractional.exr"
    h = OpenEXR.Header(4, 4)
    h['chromaticities'] = Imath.Chromaticities(
        Imath.V2f(0.64, 0.33),
        Imath.V2f(0.30, 0.60),
        Imath.V2f(0.15, 0.06),
        Imath.V2f(0.3127, 0.3290),
    )
    h['b2f'] = Imath.Box2f(Imath.V2f(-0.25, 0.5), Imath.V2f(1.75, 2.5))
    h['channels'] = {c: Imath.Channel(FLOAT) for c in 'RGB'}
    px = bytes(4 * 4 * 4)
    o = OpenEXR.OutputFile(path, h)
    o.writePixels({'R': px, 'G': px, 'B': px})
    o.close()

    try:
        with OpenEXR.File(path) as exr:
            hdr = exr.header()
            expected_ch = (0.64, 0.33, 0.30, 0.60, 0.15, 0.06, 0.3127, 0.3290)
            for got, want in zip(hdr['chromaticities'], expected_ch):
                assert math.isclose(got, want, rel_tol=1e-6)
            bmin, bmax = hdr['b2f']
            assert (float(bmin[0]), float(bmin[1])) == (-0.25, 0.5)
            assert (float(bmax[0]), float(bmax[1])) == (1.75, 2.5)

        ih = OpenEXR.InputFile(path).header()
        assert isinstance(ih['b2f'], Imath.Box2f)
        assert ih['b2f'] == h['b2f']
        for attr, (wx, wy) in (
            ('red', (0.64, 0.33)),
            ('green', (0.30, 0.60)),
            ('blue', (0.15, 0.06)),
            ('white', (0.3127, 0.3290)),
        ):
            pt = getattr(ih['chromaticities'], attr)
            assert math.isclose(pt.x, wx, rel_tol=1e-6)
            assert math.isclose(pt.y, wy, rel_tol=1e-6)
    finally:
        if os.path.exists(path):
            os.remove(path)

testList.append(("test_fractional_box2f_and_chromaticities", test_fractional_box2f_and_chromaticities))

def test_level_modes():

    assert Imath.LevelMode("ONE_LEVEL").v == Imath.LevelMode(Imath.LevelMode.ONE_LEVEL).v
    assert Imath.LevelMode("MIPMAP_LEVELS").v == Imath.LevelMode(Imath.LevelMode.MIPMAP_LEVELS).v
    assert Imath.LevelMode("RIPMAP_LEVELS").v == Imath.LevelMode(Imath.LevelMode.RIPMAP_LEVELS).v

testList.append(("test_level_modes", test_level_modes))

#
# Write an image as UINT, read as FLOAT, and the reverse.
#
def test_conversion():
    codemap = { 'f': FLOAT, 'I': UINT }
    original = [0, 1, 33, 79218]
    for frm_code,to_code in [ ('f','I'), ('I','f') ]:
        hdr = OpenEXR.Header(len(original), 1)
        hdr['channels'] = {'L': Imath.Channel(codemap[frm_code])}
        x = OpenEXR.OutputFile(f"{test_dir}/out.exr", hdr)
        x.writePixels({'L': array(frm_code, original).tobytes()})
        x.close()

        xin = OpenEXR.InputFile(f"{test_dir}/out.exr")
        assert array(to_code, xin.channel('L', codemap[to_code])).tolist() == original
    os.remove(f"{test_dir}/out.exr")

testList.append(("test_conversion", test_conversion))

#
# Confirm failure on reading from non-exist location
#

def test_invalid_input():
    try:
        OpenEXR.InputFile("/bad/place")
    except:
        pass
    else:
        assert 0

testList.append(("test_invalid_input", test_invalid_input))

#
# Confirm failure on writing to invalid location
#

def test_invalid_output():

    try:
        hdr = OpenEXR.Header(640, 480)
        OpenEXR.OutputFile("/bad/place", hdr)
    except:
        pass
    else:
        assert 0

testList.append(("test_invalid_output", test_invalid_output))

def test_one():
    oexr = OpenEXR.InputFile(f"{test_dir}/write.exr")

    header = oexr.header()

    default_size = len(oexr.channel('R'))
    half_size = len(oexr.channel('R', Imath.PixelType(Imath.PixelType.HALF)))
    float_size = len(oexr.channel('R', Imath.PixelType(Imath.PixelType.FLOAT)))
    uint_size = len(oexr.channel('R', Imath.PixelType(Imath.PixelType.UINT)))

    assert default_size in [ half_size, float_size, uint_size]
    assert float_size == uint_size
    assert (float_size / 2) == half_size

    assert len(oexr.channel('R',
                            pixel_type = FLOAT,
                            scanLine1 = 10,
                            scanLine2 = 10)) == (4 * (header['dataWindow'].max.x + 1))


    data = b" " * (4 * 100 * 100)
    h = OpenEXR.Header(100,100)
    x = OpenEXR.OutputFile(f"{test_dir}/out.exr", h)
    x.writePixels({'R': data, 'G': data, 'B': data})
    x.close()
    os.remove(f"{test_dir}/out.exr")

testList.append(("test_one", test_one))

#
# Check that the channel method and channels method return the same data
#

def test_channel_channels():

    aexr = OpenEXR.InputFile(f"{test_dir}/write.exr")
    acl = sorted(aexr.header()['channels'].keys())
    a = [aexr.channel(c) for c in acl]
    b = aexr.channels(acl)

    assert a == b

testList.append(("test_channel_channels", test_channel_channels))

def test_types():
    for original in [ [0,0,0], list(range(10)), list(range(100,200,3)) ]:
        for code,t in [ ('I', UINT), ('f', FLOAT) ]:
            data = array(code, original).tobytes()
            hdr = OpenEXR.Header(len(original), 1)
            hdr['channels'] = {'L': Imath.Channel(t)}

            x = OpenEXR.OutputFile(f"{test_dir}/out.exr", hdr)
            x.writePixels({'L': data})
            x.close()

            xin = OpenEXR.InputFile(f"{test_dir}/out.exr")
            # Implicit type
            assert array(code, xin.channel('L')).tolist() == original
            # Explicit typen
            assert array(code, xin.channel('L', t)).tolist() == original
            # Explicit type as kwarg
            assert array(code, xin.channel('L', pixel_type = t)).tolist() == original
    os.remove(f"{test_dir}/out.exr")

testList.append(("test_types", test_types))

#
# Read a y-subsampled channel over scan line ranges that don't start or
# end on a multiple of ySampling.
#

def test_channel_subsampled_range():
    width = 8
    height = 12
    ySampling = 3
    rows = height // ySampling
    original = list(range(width * rows))

    hdr = OpenEXR.Header(width, height)
    hdr['channels'] = {'Y': Imath.Channel(FLOAT, 1, ySampling)}
    x = OpenEXR.OutputFile(f"{test_dir}/subsampled.exr", hdr)
    x.writePixels({'Y': array('f', original).tobytes()})
    x.close()

    xin = OpenEXR.InputFile(f"{test_dir}/subsampled.exr")
    for y1, y2 in [(0, 11), (0, 6), (1, 4), (2, 9), (4, 11)]:
        # sampled scan lines y1 <= y <= y2 are stored in rows y / ySampling
        r1 = (y1 + ySampling - 1) // ySampling
        r2 = y2 // ySampling
        data = xin.channel('Y', scanLine1 = y1, scanLine2 = y2)
        assert array('f', data).tolist() == original[r1 * width:(r2 + 1) * width]
    os.remove(f"{test_dir}/subsampled.exr")

testList.append(("test_channel_subsampled_range", test_channel_subsampled_range))

#
# Write an x/y-subsampled channel: the buffer holds width / xSampling
# samples per row.
#

def test_write_subsampled():
    width = 8
    height = 8
    original = list(range((width // 2) * (height // 2)))

    hdr = OpenEXR.Header(width, height)
    hdr['channels'] = {'C': Imath.Channel(FLOAT, 2, 2)}
    x = OpenEXR.OutputFile(f"{test_dir}/subsampled.exr", hdr)
    x.writePixels({'C': array('f', original).tobytes()})
    x.close()

    xin = OpenEXR.InputFile(f"{test_dir}/subsampled.exr")
    assert array('f', xin.channel('C')).tolist() == original
    os.remove(f"{test_dir}/subsampled.exr")

testList.append(("test_write_subsampled", test_write_subsampled))

def test_invalid_pixeltype():
    oexr = OpenEXR.InputFile(f"{test_dir}/write.exr")
    FLOAT = Imath.PixelType.FLOAT
    try:
        f.channel('R',FLOAT)
    except:
        pass
    else:
        assert 0
    os.remove(f"{test_dir}/write.exr")

testList.append(("test_invalid_pixeltype", test_invalid_pixeltype))

#
# Write arbitrarily named channels.
#

def test_write_mchannels():
    hdr = OpenEXR.Header(100, 100)
    for chans in [ set("a"), set(['foo', 'bar']), set("abcdefghijklmnopqstuvwxyz") ]:
        hdr['channels'] = dict([(nm, Imath.Channel(Imath.PixelType(Imath.PixelType.FLOAT))) for nm in chans])
        x = OpenEXR.OutputFile(f"{test_dir}/out0.exr", hdr)
        data = array('f', [0] * (100 * 100)).tobytes()
        x.writePixels(dict([(nm, data) for nm in chans]))
        x.close()
        assert set(OpenEXR.InputFile(f"{test_dir}/out0.exr").header()['channels']) == chans
    os.remove(f"{test_dir}/out0.exr")

testList.append(("test_write_mchannels", test_write_mchannels))

def load_red(filename):
    oexr = OpenEXR.InputFile(filename)
    return oexr.channel('R')

#
# Write the pixels to two images, first as a single call,
# then as multiple calls.  Verify that the images are identical.
#

def test_write_chunk():
    for w,h,step in [(100, 10, 1), (64,48,6), (1, 100, 2), (640, 480, 4)]:
        data = array('f', [ random.random() for x in range(w * h) ]).tobytes()

        hdr = OpenEXR.Header(w,h)
        x = OpenEXR.OutputFile(f"{test_dir}/out0.exr", hdr)
        x.writePixels({'R': data, 'G': data, 'B': data})
        x.close()

        hdr = OpenEXR.Header(w,h)
        x = OpenEXR.OutputFile(f"{test_dir}/out1.exr", hdr)
        for y in range(0, h, step):
            subdata = data[y * w * 4:(y+step) * w * 4]
            x.writePixels({'R': subdata, 'G': subdata, 'B': subdata}, step)
        x.close()

        oexr0 = load_red(f"{test_dir}/out0.exr")
        oexr1 = load_red(f"{test_dir}/out1.exr")
        assert oexr0 == oexr1
    os.remove(f"{test_dir}/out0.exr")
    os.remove(f"{test_dir}/out1.exr")

testList.append(("test_write_chunk", test_write_chunk))

#
# Same as test_write_chunk, for a DECREASING_Y image. The chunks are
# written bottom to top, each holding its lines top to bottom.
#

def test_write_chunk_decreasing():
    for w,h,step in [(100, 10, 1), (64,48,6), (1, 100, 2), (640, 480, 4)]:
        data = array('f', [ random.random() for x in range(w * h) ]).tobytes()

        hdr = OpenEXR.Header(w,h)
        hdr['lineOrder'] = Imath.LineOrder(Imath.LineOrder.DECREASING_Y)
        x = OpenEXR.OutputFile(f"{test_dir}/out0.exr", hdr)
        x.writePixels({'R': data, 'G': data, 'B': data})
        x.close()

        hdr = OpenEXR.Header(w,h)
        hdr['lineOrder'] = Imath.LineOrder(Imath.LineOrder.DECREASING_Y)
        x = OpenEXR.OutputFile(f"{test_dir}/out1.exr", hdr)
        for y in range(h - step, -1, -step):
            subdata = data[y * w * 4:(y+step) * w * 4]
            x.writePixels({'R': subdata, 'G': subdata, 'B': subdata}, step)
        x.close()

        assert load_red(f"{test_dir}/out0.exr") == data
        assert load_red(f"{test_dir}/out1.exr") == data
    os.remove(f"{test_dir}/out0.exr")
    os.remove(f"{test_dir}/out1.exr")

testList.append(("test_write_chunk_decreasing", test_write_chunk_decreasing))

#
# Same as test_write_chunk, for a y-subsampled channel written in chunks
# whose line counts are not multiples of ySampling. Each call's buffer
# holds only the sampled scan lines of its range.
#

def test_write_chunk_subsampled():
    width = 8
    height = 12
    ySampling = 3
    rows = height // ySampling
    data = array('f', [ random.random() for x in range(width * rows) ]).tobytes()

    hdr = OpenEXR.Header(width, height)
    hdr['channels'] = {'Y': Imath.Channel(FLOAT, 1, ySampling)}
    x = OpenEXR.OutputFile(f"{test_dir}/out0.exr", hdr)
    x.writePixels({'Y': data})
    x.close()
    assert OpenEXR.InputFile(f"{test_dir}/out0.exr").channel('Y') == data

    for step in [1, 2, 4, 5]:
        hdr = OpenEXR.Header(width, height)
        hdr['channels'] = {'Y': Imath.Channel(FLOAT, 1, ySampling)}
        x = OpenEXR.OutputFile(f"{test_dir}/out1.exr", hdr)
        for y in range(0, height, step):
            lines = min(step, height - y)
            # sampled scan lines y <= l < y + lines are stored in rows
            # l / ySampling
            r1 = (y + ySampling - 1) // ySampling
            r2 = (y + lines - 1) // ySampling
            subdata = data[r1 * width * 4:(r2 + 1) * width * 4] if r2 >= r1 else b''
            x.writePixels({'Y': subdata}, lines)
        x.close()
        assert OpenEXR.InputFile(f"{test_dir}/out1.exr").channel('Y') == data

    os.remove(f"{test_dir}/out0.exr")
    os.remove(f"{test_dir}/out1.exr")

testList.append(("test_write_chunk_subsampled", test_write_chunk_subsampled))

for test in testList:
    funcName = test[0]
    print(f"calling {funcName}")
    test[1]()

print("ok")
