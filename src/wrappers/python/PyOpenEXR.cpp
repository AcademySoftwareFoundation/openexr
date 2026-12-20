//
// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) Contributors to the OpenEXR Project.
//

//#define DEBUG_VERBOSE 1

#define PYBIND11_DETAILED_ERROR_MESSAGES 1

#include <pybind11/pybind11.h>
#include <pybind11/stl.h>
#include <pybind11/numpy.h>
#include <pybind11/eval.h>
#include <pybind11/pytypes.h>
#include <pybind11/stl_bind.h>
#include <pybind11/operators.h>

#include "openexr.h"

#include "ImfHeader.h"
#include "ImfMultiPartInputFile.h"
#include "ImfMultiPartOutputFile.h"
#include "ImfInputPart.h"
#include "ImfOutputPart.h"
#include "ImfTiledInputPart.h"
#include "ImfTiledOutputPart.h"
#include "ImfTiledOutputPart.h"
#include "ImfDeepScanLineOutputPart.h"
#include "ImfDeepScanLineInputPart.h"
#include "ImfDeepTiledOutputPart.h"
#include "ImfDeepTiledInputPart.h"
#include "ImfDeepFrameBuffer.h"
#include "ImfPartType.h"
#include "ImfStandardAttributes.h"
#include "ImfColorMetadata.h"
#include "ImfThreading.h"
#include "ImfArray.h"

#include <cstring>
#include <limits>
#include <new>

#include "ImfBoxAttribute.h"
#include "ImfBytesAttribute.h"
#include "ImfChannelListAttribute.h"
#include "ImfChromaticities.h"
#include "ImfChromaticitiesAttribute.h"
#include "ImfCompressionAttribute.h"
#include "ImfDeepImageStateAttribute.h"
#include "ImfDoubleAttribute.h"
#include "ImfEnvmapAttribute.h"
#include "ImfFloatAttribute.h"
#include "ImfIntAttribute.h"
#include "ImfKeyCodeAttribute.h"
#include "ImfLineOrderAttribute.h"
#include "ImfMatrixAttribute.h"
#include "ImfOpaqueAttribute.h"
#include "ImfPreviewImageAttribute.h"
#include "ImfRationalAttribute.h"
#include "ImfStringAttribute.h"
#include "ImfStringVectorAttribute.h"
#include "ImfFloatVectorAttribute.h"
#include "ImfTileDescriptionAttribute.h"
#include "ImfTimeCodeAttribute.h"
#include "ImfVecAttribute.h"
#include "ImfIDManifestAttribute.h"

#include <algorithm>
#include <typeinfo>
#include <sys/types.h>

namespace py = pybind11;
using namespace py::literals;

using namespace OPENEXR_IMF_NAMESPACE;
using namespace IMATH_NAMESPACE;

extern bool init_OpenEXR_old(PyObject* module);

namespace pybind11 {
namespace detail {

    // From https://github.com/AcademySoftwareFoundation/OpenImageIO/blob/master/src/python/py_oiio.h
    //
    // This half casting support for numpy was all derived from discussions
    // here: https://github.com/pybind/pybind11/issues/1776

    // Similar to enums in `pybind11/numpy.h`. Determined by doing:
    // python3 -c 'import numpy as np; print(np.dtype(np.float16).num)'
    constexpr int NPY_FLOAT16 = 23;

    template<> struct npy_format_descriptor<half> {
        static pybind11::dtype dtype()
        {
            handle ptr = npy_api::get().PyArray_DescrFromType_(NPY_FLOAT16);
            return reinterpret_borrow<pybind11::dtype>(ptr);
        }
        static std::string format()
        {
            // following: https://docs.python.org/3/library/struct.html#format-characters
            return "e";
        }
        static constexpr auto name = _("float16");
    };

}  // namespace detail
}  // namespace pybind11

namespace {

#include "PyOpenEXR.h"

// tell() is on the hot path for IStream reads; avoid py::cast<uint64_t> overhead.
uint64_t
pyObjectToUint64(const py::object& o)
{
    PyObject* p = o.ptr();
    unsigned long long v = PyLong_AsUnsignedLongLong(p);
    if (v == static_cast<unsigned long long>(-1) && PyErr_Occurred())
    {
        PyErr_Clear();
        throw std::runtime_error("expected non-negative integer from tell()");
    }
    return static_cast<uint64_t>(v);
}

py::object
pyLongFromSsize(Py_ssize_t v)
{
    PyObject* o = PyLong_FromSsize_t(v);
    if (!o)
    {
        PyErr_Clear();
        throw std::runtime_error("failed to allocate int for stream I/O");
    }
    return py::reinterpret_steal<py::object>(o);
}

py::object
pyLongFromLong(long v)
{
    PyObject* o = PyLong_FromLong(v);
    if (!o)
    {
        PyErr_Clear();
        throw std::runtime_error("failed to allocate int for stream I/O");
    }
    return py::reinterpret_steal<py::object>(o);
}

py::object
pyLongFromUint64(uint64_t v)
{
    PyObject* o = PyLong_FromUnsignedLongLong(
        static_cast<unsigned long long>(v));
    if (!o)
    {
        PyErr_Clear();
        throw std::runtime_error("failed to allocate int for stream I/O");
    }
    return py::reinterpret_steal<py::object>(o);
}

PythonBinaryIStream::PythonBinaryIStream(py::object fo)
    : IStream ("<python_buffer>"), _fo(std::move(fo)), _streamSize(-1)
{
    py::gil_scoped_acquire gil;
    if (!py::hasattr(_fo, "read") || 
        !py::hasattr(_fo, "tell") ||
        !py::hasattr(_fo, "seek"))
    {
        throw std::invalid_argument(
            "binary stream must provide read(), tell(), and seek()");
    }
    try
    {
        uint64_t saved = pyObjectToUint64(_fo.attr("tell")());
        _fo.attr("seek")(pyLongFromUint64(0), pyLongFromLong(2));

        uint64_t end = pyObjectToUint64(_fo.attr("tell")());
        _fo.attr("seek")(pyLongFromUint64(saved), pyLongFromLong(0));

        if (end <= static_cast<uint64_t>(std::numeric_limits<int64_t>::max()))
            _streamSize = static_cast<int64_t>(end);
    }
    catch (const std::bad_alloc&)
    {
        throw;
    }
    catch (const py::error_already_set&)
    {
        PyErr_Clear();
        _streamSize = -1;
    }
    catch (const std::exception&)
    {
        _streamSize = -1;
    }
}

bool
PythonBinaryIStream::read(char c[], int n)
{
    py::gil_scoped_acquire gil;
    py::object chunk =
        _fo.attr("read")(pyLongFromSsize(static_cast<Py_ssize_t>(n)));
    PyObject* p = chunk.ptr();
    if (!PyBytes_Check(p))
        throw std::runtime_error("stream.read() did not return bytes");

    char* buf = nullptr;
    Py_ssize_t len = 0;
    if (PyBytes_AsStringAndSize(p, &buf, &len) == -1)
        throw std::runtime_error("stream.read() did not return bytes");

    if (len != static_cast<Py_ssize_t>(n))
    {
        throw std::runtime_error(
            "Early end of file: read " + std::to_string(len) + " of " +
            std::to_string(n) + " bytes");
    }

    if (n > 0 && buf != nullptr)
        std::memcpy(c, buf, static_cast<size_t>(n));

    if (_streamSize < 0)
        return true;

    const uint64_t pos = pyObjectToUint64(_fo.attr("tell")());
    return pos < static_cast<uint64_t>(_streamSize);
}

uint64_t
PythonBinaryIStream::tellg()
{
    py::gil_scoped_acquire gil;
    return pyObjectToUint64(_fo.attr("tell")());
}

void
PythonBinaryIStream::seekg(uint64_t pos)
{
    py::gil_scoped_acquire gil;
    _fo.attr("seek")(pyLongFromUint64(pos), pyLongFromLong(0));
}

void
PythonBinaryIStream::clear()
{}

int64_t
PythonBinaryIStream::size()
{
    return _streamSize;
}

PythonBinaryOStream::PythonBinaryOStream(py::object fo)
    : OStream ("<python_buffer>"), _fo(std::move(fo))
{
    py::gil_scoped_acquire gil;
    if (!py::hasattr(_fo, "write") || 
        !py::hasattr(_fo, "tell")  ||
        !py::hasattr(_fo, "seek"))
    {
        throw std::invalid_argument(
            "binary stream must provide write(), tell(), and seek()");
    }
}

void
PythonBinaryOStream::write(const char c[], int n)
{
    if (n == 0)
        return;

    py::gil_scoped_acquire gil;
    PyObject* b =
        PyBytes_FromStringAndSize(c, static_cast<Py_ssize_t>(n));
    if (!b)
    {
        PyErr_Clear();
        throw std::runtime_error("failed to allocate bytes for write()");
    }
    py::bytes data = py::reinterpret_steal<py::bytes>(b);
    _fo.attr("write")(data);
}

uint64_t
PythonBinaryOStream::tellp()
{
    py::gil_scoped_acquire gil;
    return pyObjectToUint64(_fo.attr("tell")());
}

void
PythonBinaryOStream::seekp(uint64_t pos)
{
    py::gil_scoped_acquire gil;
    _fo.attr("seek")(pyLongFromUint64(pos), pyLongFromLong(0));
}

PyFile::PyFile(int num_threads)
    : _header_only(false),
      _num_threads(num_threads < 0 ? globalThreadCount() : num_threads)
{
}

    
//
// Create a PyFile out of a list of parts (i.e. a multi-part file)
//

PyFile::PyFile(const py::list& parts, int num_threads)
    : parts(parts),
      _header_only(false),
      _num_threads(num_threads < 0 ? globalThreadCount() : num_threads)
{
    int part_index = 0;
    for (auto p : this->parts)
    {
        if (!py::isinstance<PyPart>(p))
            throw std::invalid_argument("must be a list of OpenEXR.Part() objects");

        PyPart& P = p.cast<PyPart&>();
        P.part_index = part_index++;
    }
}

//
// Create a PyFile out of a single part: header, channels,
// type, and compression (i.e. a single-part file)
//

PyFile::PyFile(const py::dict& header, const py::dict& channels,
               int num_threads)
    : _header_only(false),
      _num_threads(num_threads < 0 ? globalThreadCount() : num_threads)
{
    parts.append(py::cast<PyPart>(PyPart(header, channels, "")));
}

//
// Read a PyFile from the given filename.
//
// Create a 'Part' for each part in the file, even single-part files. The API
// has convenience methods for accessing the first part's header and
// channels, which for single-part files appears as the file's data.
//
// By default, read each channel into a numpy array of the appropriate pixel
// type: uint32, half, or float.
//
// If 'separate_channels' is false, gather 'R', 'G', 'B', and 'A' channels and interleave
// them into  a 3- or 4- (if 'A' is present) element numpy array. In the case
// of raw 'R', 'G', 'B', and 'A' channels, the corresponding key in the
// channels dict is "RGB" or "RGBA".  For channels with a prefix,
// e.g. "left.R", "left.G", etc, the channel key is the prefix.
//

PyFile::PyFile(const std::string& filename, bool separate_channels,
               bool header_only, int num_threads)
    : filename(filename),
      _header_only(header_only),
      _num_threads(num_threads < 0 ? globalThreadCount() : num_threads)
{
    {
        py::gil_scoped_release release;
        _inputFile = std::make_unique<MultiPartInputFile>(filename.c_str(), _num_threads);
    }
    readPartsFromOpenInput(separate_channels);
}

PyFile::PyFile(py::object binary_stream, bool separate_channels, 
               bool header_only, int num_threads)
    : filename("<buffer>"),
      _header_only(header_only),
      _num_threads(num_threads < 0 ? globalThreadCount() : num_threads)
{
    if (py::isinstance<py::str>(binary_stream))
    {
        throw std::invalid_argument(
            "pass a filesystem path as str to OpenEXR.File(); use a binary "
            "stream object for in-memory input");
    }

    _readStream = std::make_unique<PythonBinaryIStream>(std::move(binary_stream));
    {
        py::gil_scoped_release release;
        _inputFile = std::make_unique<MultiPartInputFile>(*_readStream, _num_threads);
    }
    readPartsFromOpenInput(separate_channels);
}

void
PyFile::readPartsFromOpenInput(bool separate_channels)
{
    for (int part_index = 0; part_index < _inputFile->parts(); part_index++)
    {
        const Header& header = _inputFile->header(part_index);

        PyPart P;

        P.part_index = part_index;
        
        const Box2i& dw = header.dataWindow();
        auto width = static_cast<size_t>(dw.max.x - dw.min.x + 1);
        auto height = static_cast<size_t>(dw.max.y - dw.min.y + 1);

        //
        // Fill the header dict with attributes from the input file header
        //
        
        for (auto a = header.begin(); a != header.end(); a++)
        {
            std::string name = a.name();
            const Attribute& attribute = a.attribute();
            P.header[py::str(name)] = getAttributeObject(name, &attribute);
        }

        //
        // If we're only reading the header, we're done.
        //
        
        if (!_header_only && _inputFile)
        {
            //
            // If we're gathering RGB channels, identify which channels to gather
            // by examining common prefixes.
            //
        
            std::set<std::string> rgbaChannels;
            if (!separate_channels)
            {
                for (auto c = header.channels().begin(); c != header.channels().end(); c++)
                {
                    std::string py_channel_name;
                    char channel_name;
                    if (P.channelNameToRGBA(header.channels(), c.name(), py_channel_name, channel_name) > 0)
                        rgbaChannels.insert(c.name());
                }
            }
        
            std::vector<size_t> shape ({height, width});

            if (!separate_channels)
                P.validateCoalescedChannels (header.channels (), rgbaChannels);

            //
            // Read the channel data, different for image vs. deep
            //
        
            auto type = header.type();
            try
            {
                if (type == SCANLINEIMAGE || type == TILEDIMAGE)
                {
                    P.readPixels(*_inputFile, header.channels(), shape, rgbaChannels, dw, separate_channels);
                }
                else if (type == DEEPSCANLINE || type == DEEPTILE)
                {
                    P.readDeepPixels(*_inputFile, type, header.channels(), shape, rgbaChannels, dw, separate_channels);
                }
                parts.append(py::cast<PyPart>(PyPart(P)));
            }
            catch (const std::invalid_argument&)
            {
                throw;
            }
            catch (const std::exception& e)
            {
                // Log the error and skip appending this part
                py::print("Warning: Exception raised reading pixel data for part", part_index, "-", e.what());
            }
        }
        else
        {
            // If only reading the header, always append this part
            parts.append(py::cast<PyPart>(PyPart(P)));
        }
    } // for parts
}

void
PyPart::readPixels(MultiPartInputFile& infile, const ChannelList& channel_list,
                   const std::vector<size_t>& shape, const std::set<std::string>& rgbaChannels,
                   const Box2i& dw, bool separate_channels)
{
    if (!separate_channels)
        validateCoalescedChannels (channel_list, rgbaChannels);

    FrameBuffer frameBuffer;

    for (auto c = channel_list.begin(); c != channel_list.end(); c++)
    {
        std::string py_channel_name = c.name();
        char channel_name; 
        int nrgba = 0;
        if (!separate_channels)
            nrgba = channelNameToRGBA(channel_list, c.name(), py_channel_name, channel_name);
            
        auto py_channel_name_str = py::str(py_channel_name);
            
        if (!channels.contains(py_channel_name_str))
        {
            //
            // We haven't add a PyChannel yet, so add one now.
            //
            
            PyChannel C;

            C.name = py_channel_name;
            C.xSampling = c.channel().xSampling;
            C.ySampling = c.channel().ySampling;
            C.pLinear = c.channel().pLinear;
                
            const auto style = py::array::c_style | py::array::forcecast;

            std::vector<size_t> c_shape = shape;

            //
            // For subsampled channels, shrink the allocated array to
            // the actual sampled dimensions so no stale rows/columns
            // are returned to Python.
            //
            if (C.xSampling > 1)
                c_shape[1] = (shape[1] - 1) / C.xSampling + 1;
            if (C.ySampling > 1)
                c_shape[0] = (shape[0] - 1) / C.ySampling + 1;

            //
            // If this channel belongs to one of the rgba's, give
            // the PyChannel the extra dimension and the proper shape.
            // nrgba is 3 for RGB and 4 for RGBA.
            //

            if (rgbaChannels.find(c.name()) != rgbaChannels.end())
                c_shape.push_back(nrgba);

            switch (c.channel().type)
            {
              case UINT:
                  C.pixels = py::array_t<uint32_t,style>(c_shape);
                  break;
              case HALF:
                  C.pixels = py::array_t<half,style>(c_shape);
                  break;
              case FLOAT:
                  C.pixels = py::array_t<float,style>(c_shape);
                  break;
              default:
                  throw std::runtime_error("invalid pixel type");
            } // switch c->type

            channels[py_channel_name.c_str()] = C;
        }

        //
        // Add a slice to the framebuffer
        //
        
        auto v = channels[py_channel_name.c_str()];
        auto C = v.cast<PyChannel&>();

        py::buffer_info buf = C.pixels.request();
        auto basePtr = static_cast<uint8_t*>(buf.ptr);

        //
        // Offset the pointer for the channel
        //
        
        py::dtype dt = C.pixels.dtype();
        size_t xStride = dt.itemsize();
        if (nrgba > 0)
        {
            xStride *= nrgba;
            switch (channel_name)
            {
              case 'R':
                  break;
              case 'G':
                  basePtr += dt.itemsize();
                  break;
              case 'B':
                  basePtr += 2 * dt.itemsize();
                  break;
              case 'A':
                  basePtr += 3 * dt.itemsize();
                  break;
              default:
                  break;
            }
        }

        size_t sampledWidth = (C.xSampling > 1)
            ? (shape[1] - 1) / C.xSampling + 1
            : shape[1];
        size_t yStride = xStride * sampledWidth;

        frameBuffer.insert (c.name(),
                            Slice::Make (c.channel().type,
                                         (void*) basePtr,
                                         dw, xStride, yStride,
                                         C.xSampling,
                                         C.ySampling));
    } // for header.channels()


    //
    // Read the pixels
    //
    
    InputPart part (infile, part_index);

    part.setFrameBuffer (frameBuffer);
    {
        py::gil_scoped_release release;
        part.readPixels (dw.min.y, dw.max.y);
    }
}

void
PyChannel::createDeepPixelArrays(size_t height, size_t width, const Array2D<unsigned int>& sampleCount)
{
    //
    // Create the py::array of the appropriate type and shape to hold the
    // samples for each pixel
    //
    
    std::vector<size_t> shape;
    shape.push_back(0);
    if (_nrgba > 0)
        shape.push_back(_nrgba); // shape=(count,3) for RGB; shape=(count,4) for RGBA

    py::object* pixel_objects = static_cast<py::object*>(pixels.mutable_data());

    for (size_t y=0; y<height; y++)
        for (size_t x=0; x<width; x++)
        {
            auto i = y * width + x;

            if (sampleCount[y][x] == 0)
            {
                //
                // No samples, no array.
                //
                
                pixel_objects[i] = py::none();
            }
            else
            {
                shape[0] = sampleCount[y][x];

                switch (_type)
                {
                  case UINT:
                      pixel_objects[i] = py::array_t<uint32_t>(shape);
                      break;
                  case HALF:
                      pixel_objects[i] = py::array_t<half>(shape);
                      break;
                  case FLOAT:
                      pixel_objects[i] = py::array_t<float>(shape);
                      break;
                  default:
                      throw std::runtime_error("invalid pixel type");
                } // switch _type
            }
        }
}

void
PyPart::setDeepSliceData(const ChannelList& channel_list, size_t height, size_t width,
                         SliceDataMap& sliceDataMap,
                         std::map<std::string,PyChannel*>& rgbaChannelMap,
                         const Array2D<unsigned int>& sampleCount)
{
    
    //
    // Now that we know the sample counts, create the sample array for
    // each pixel.  For RGB images, the sample arrays are of shape
    // (count, 3), or (count,4) if there's an A channel. For separate
    // channels, the arrays are 1D. The arrays are None for pixels with
    // no samples.
    //

    for (auto c : channels)
    {
        auto C = py::cast<PyChannel&>(c.second);
        C.createDeepPixelArrays(height, width, sampleCount);
    }
        
    for (auto c = channel_list.begin(); c != channel_list.end(); c++)
    {
        //
        // Set the slice data pointers to point into the pixel sample
        // arrays, with the proper offset/stride when coalescing channels
        // into RGB/RGBA.
        //
            
        auto &sliceData = *sliceDataMap[c.name()];

        PyChannel& C = *rgbaChannelMap[c.name()];
        py::object* pixel_objects = static_cast<py::object*>(C.pixels.mutable_data());

        size_t channel_offset = 0;
        if (C._nrgba > 0)
        {
            char last = c.name()[strlen(c.name()) - 1];
            if (last == 'G')
                channel_offset = 1;
            else if (last == 'B')
                channel_offset = 2;
            else if (last == 'A')
                channel_offset = 3;
        }

        for (size_t y=0; y<height; y++)
            for (size_t x=0; x<width; x++)
                if (sampleCount[y][x] == 0)
                    sliceData[y][x] = nullptr;
                else
                {
                    auto i = y * width + x;
                    auto a = py::cast<py::array>(pixel_objects[i]);
                    switch (C._type)
                    {
                    case UINT:
                        {
                            auto d = static_cast<uint32_t*>(a.request().ptr);
                            sliceData[y][x] = static_cast<void*>(&d[channel_offset]);
                        }
                        break;
                    case HALF:
                        {
                            auto d = static_cast<half*>(a.request().ptr);
                            sliceData[y][x] = static_cast<void*>(&d[channel_offset]);
                        }
                        break;
                    case FLOAT:
                        {
                            auto d = static_cast<float*>(a.request().ptr);
                            sliceData[y][x] = static_cast<void*>(&d[channel_offset]);
                        }
                        break;
                    case NUM_PIXELTYPES:
                        break;
                    }
                }
    }        
}

void
PyPart::readDeepPixels(MultiPartInputFile& infile, const std::string& type, const ChannelList& channel_list,
                       const std::vector<size_t>& shape, const std::set<std::string>& rgbaChannels,
                       const Box2i& dw, bool separate_channels)
{
    if (!separate_channels)
        validateCoalescedChannels (channel_list, rgbaChannels);

    size_t width  = dw.max.x - dw.min.x + 1;
    size_t height = dw.max.y - dw.min.y + 1;
    auto dw_offset = dw.min.y * width + dw.min.x;

    Array2D<unsigned int> sampleCount (height, width);

    DeepFrameBuffer frameBuffer;

    frameBuffer.insertSampleCountSlice (Slice (UINT,
                                               (char*) (&sampleCount[0][0] - dw_offset),
                                               sizeof (unsigned int) * 1,       // xStride
                                               sizeof (unsigned int) * width)); // yStride

    //
    // Map from channel name to 2D array of pointers to sample arrays for
    // each slice.
    
    SliceDataMap sliceDataMap;
    
    //
    // The channel_list argument is the Imf::Header's list of channels.
    //
    // When building a py::dict of channels that coalesces "R", "G", "B", and
    // 'A' channels into "RGBA", the PyPart's channels py::dict has a single
    // entry for all 4 (or 3 if no alpha). rgbaChannelMap maps the
    // channel_list names (e.g. "R") to the PyChannel name (e.g. "RGBA").
    //
    //
    
    std::map<std::string,PyChannel*> rgbaChannelMap;

    for (auto c = channel_list.begin(); c != channel_list.end(); c++)
    {
        std::string py_channel_name = c.name();
        char channel_name; 
        int nrgba = 0;
        if (!separate_channels)
            nrgba = channelNameToRGBA(channel_list, c.name(), py_channel_name, channel_name);
        
        auto py_channel_name_str = py::str(py_channel_name);
            
        if (!channels.contains(py_channel_name_str))
        {
            // We haven't add a PyChannel yet, so add one now.
                
            channels[py_channel_name.c_str()] = PyChannel();
            PyChannel& C = channels[py_channel_name.c_str()].cast<PyChannel&>();
            C.name = py_channel_name;
            C.xSampling = c.channel().xSampling;
            C.ySampling = c.channel().ySampling;
            C.pLinear = c.channel().pLinear;

            C.pixels = py::array(py::dtype("O"), {height,width});

            C._type = c.channel().type;
            C._nrgba = nrgba;
        }

        auto v = channels[py_channel_name.c_str()];
        rgbaChannelMap[c.name()] = v.cast<PyChannel*>();
            
        size_t xStride = sizeof(void*);
        size_t yStride = xStride * shape[1];
        size_t sampleStride;
        switch (c.channel().type)
        {
        case UINT:
            sampleStride = sizeof(uint32_t);
            break;
        case HALF:
            sampleStride = sizeof(half);
            break;
        case FLOAT:
            sampleStride = sizeof(float);
            break;
        default:
            sampleStride = 0;
            break;
        }

        //
        // If coalescing RGBA, the sampleStride strides all of RGBA.
        //
        
        if (nrgba > 0)
            sampleStride *= nrgba;

        sliceDataMap[c.name()] = std::unique_ptr<Array2DVoidPtr>(new Array2DVoidPtr(height, width));
        Array2DVoidPtr* sliceData = sliceDataMap[c.name()].get();
        
        auto base = &(*sliceData)[0][0] - dw_offset;
        frameBuffer.insert (c.name(),
                            DeepSlice (c.channel().type,
                                       (char*) base,
                                       xStride,
                                       yStride,
                                       sampleStride,
                                       c.channel().xSampling,
                                       c.channel().ySampling));
    } // for header.channels()

    if (type == DEEPSCANLINE)
    {
        DeepScanLineInputPart part (infile, part_index);
        part.setFrameBuffer (frameBuffer);
        {
            py::gil_scoped_release release;
            part.readPixelSampleCounts (dw.min.y, dw.max.y);
        }

        setDeepSliceData(channel_list, height, width, sliceDataMap, rgbaChannelMap, sampleCount);

        {
            py::gil_scoped_release release;
            part.readPixels (dw.min.y, dw.max.y);
        }
    }
    else if (type == DEEPTILE)
    {
        DeepTiledInputPart part (infile, part_index);
        part.setFrameBuffer (frameBuffer);

        int numXTiles = part.numXTiles (0);
        int numYTiles = part.numYTiles (0);

        {
            py::gil_scoped_release release;
            part.readPixelSampleCounts (0, numXTiles - 1, 0, numYTiles - 1);
        }

        setDeepSliceData(channel_list, height, width, sliceDataMap, rgbaChannelMap, sampleCount);

        {
            py::gil_scoped_release release;
            part.readTiles (0, numXTiles - 1, 0, numYTiles - 1);
        }
    }
}

//
// Copy an array to C order, so that it can be addressed through a raw
// pointer with C-order strides. Returns the array itself if it already
// is in C order.
//

py::array
cContiguousArray(const py::handle& h)
{
    auto a = py::array::ensure(h, py::array::c_style);
    if (!a)
        throw std::runtime_error("unable to make a C-contiguous copy of the pixel array");
    return a;
}

//
// The Slice strides are a size_t, so a negative numpy stride, which a
// reversed view like a[::-1] has, would wrap, and the Slice treats a
// stride of 0, which a broadcast view has, as a request for the
// default value, so such an array would be read as if it were
// contiguous. Neither can be expressed as a Slice stride; the array
// has to be copied instead.
//

bool
stridesAreSliceable(const py::buffer_info& buf)
{
    for (auto stride : buf.strides)
        if (stride <= 0)
            return false;

    return true;
}

void
PyPart::writePixels(MultiPartOutputFile& outfile, const Box2i& dw) const
{
    FrameBuffer frameBuffer;

    // Keeps any copies alive until the pixels are written.
    std::vector<py::array> pixelArrays;

    for (auto c : channels)
    {
        auto C = c.second.cast<const PyChannel&>();

        auto pixelType = C.pixelType();
        py::buffer_info buf = C.pixels.request();
        if (!stridesAreSliceable(buf))
        {
            C.pixels = cContiguousArray(C.pixels);
            pixelArrays.push_back(C.pixels);
            buf = C.pixels.request();
        }

        auto basePtr = static_cast<uint8_t*>(buf.ptr);
        size_t yStride = static_cast<size_t>(buf.strides[0]);
        size_t xStride = static_cast<size_t>(buf.strides[1]);
            
        if (C.pixels.ndim() == 3)
        {
            //
            // The py::dict has RGB or RGBA channels, but the
            // framebuffer needs a slice per dimension
            //
            size_t cStride = static_cast<size_t>(buf.strides[2]);
                    
            std::string name_prefix;
            if (C.name == "RGB" || C.name == "RGBA")
                name_prefix = "";
            else
                name_prefix = C.name + ".";
        
            int nrgba = C.pixels.shape(2);
                
            auto rPtr = basePtr;
            frameBuffer.insert (name_prefix + "R",
                                Slice::Make (pixelType,
                                             static_cast<void*>(rPtr),
                                             dw, xStride, yStride,
                                             C.xSampling,
                                             C.ySampling));

            auto gPtr = &basePtr[cStride];
            frameBuffer.insert (name_prefix + "G",
                                Slice::Make (pixelType,
                                             static_cast<void*>(gPtr),
                                             dw, xStride, yStride,
                                             C.xSampling,
                                             C.ySampling));

            auto bPtr = &basePtr[2*cStride];
            frameBuffer.insert (name_prefix + "B",
                                Slice::Make (pixelType,
                                             static_cast<void*>(bPtr),
                                             dw, xStride, yStride,
                                             C.xSampling,
                                             C.ySampling));

            if (nrgba == 4)
            {
                auto aPtr = &basePtr[3*cStride];
                frameBuffer.insert (name_prefix + "A",
                                    Slice::Make (pixelType,
                                                 static_cast<void*>(aPtr),
                                                 dw, xStride, yStride,
                                                 C.xSampling,
                                                 C.ySampling));
            }
        }
        else
        {
            frameBuffer.insert (C.name,
                                Slice::Make (pixelType,
                                             basePtr,
                                             dw,
                                             xStride, yStride,
                                             C.xSampling,
                                             C.ySampling));
        }
    }
                
    if (type() == EXR_STORAGE_SCANLINE)
    {
        OutputPart part(outfile, part_index);
        part.setFrameBuffer (frameBuffer);
        const int numScanLines = dw.max.y - dw.min.y + 1;
        {
            py::gil_scoped_release release;
            part.writePixels (numScanLines);
        }
    }
    else
    {
        TiledOutputPart part(outfile, part_index);
        part.setFrameBuffer (frameBuffer);
        {
            py::gil_scoped_release release;
            part.writeTiles (0, part.numXTiles() - 1, 0, part.numYTiles() - 1);
        }
    }
}

template<class T>
void
PyChannel::setSliceDataPtr(Array2DVoidPtr& sliceData,const py::array& a, size_t y, size_t x,
                              int channel_offset, PixelType type) const
{
    auto s = py::cast<const py::array_t<T>>(a);
    auto d = static_cast<const T*>(s.request().ptr);    
    const void* v = static_cast<const void*>(&d[channel_offset]);
    sliceData[y][x] = const_cast<void*>(v);

    if (_type == NUM_PIXELTYPES)
        _type = type;
    else if (_type != type)
    {
        std::stringstream err;
        err << "invalid deep pixel array at " << y << "," << x
            << ": all pixels must have same type of samples";
        throw std::invalid_argument(err.str());
    }
}

//
// Collect a deep channel's sample arrays in C order, copying the ones
// that aren't already. Unlike the flat channels, the deep writes have
// no stride to pass through: the object array is indexed as
// y * width + x through its raw data pointer, and the samples are read
// with a single sampleStride for every pixel, so any layout other than
// C order has to be copied here. The copies are kept alive in
// pixelArrays until the pixels are written, and this runs once per
// channel, so the R, G, B and A slices share them.
//

std::vector<py::object>
deepPixelObjects(const py::array& pixels, std::vector<py::array>& pixelArrays)
{
    auto objects = cContiguousArray(pixels);
    auto pixel_objects = static_cast<const py::object*>(objects.data());

    size_t count = static_cast<size_t>(objects.size());

    std::vector<py::object> deep_pixels;
    deep_pixels.reserve(count);

    for (size_t i = 0; i<count; i++)
    {
        py::object object = pixel_objects[i];

        if (py::isinstance<py::array>(object))
        {
            auto a = cContiguousArray(object);
            if (!a.is(object))
            {
                pixelArrays.push_back(a);
                object = a;
            }
        }

        deep_pixels.push_back(object);
    }

    return deep_pixels;
}

int
get_deep_nrgba(const py::object* pixel_objects, size_t count)
{
    for (size_t i = 0; i<count; i++)
        if (py::isinstance<py::array>(pixel_objects[i]))
        {
            auto a = py::cast<const py::array>(pixel_objects[i]);
            if (a.ndim() == 2)
                return a.shape(1);
            return 0;
        }

    return 0;
}

int
get_deep_nrgba(const py::array& pixels)
{
    //
    // The object array is indexed through its raw data pointer, so it
    // has to be in C order; cContiguousArray() returns the array
    // itself if it already is.
    //

    auto objects = cContiguousArray(pixels);
    return get_deep_nrgba(static_cast<const py::object*>(objects.data()),
                          static_cast<size_t>(objects.size()));
}
    
void
PyChannel::insertDeepSlice(DeepFrameBuffer& frameBuffer, const std::string& slice_name,
                           size_t height, size_t width, int nrgba, int dw_offset, int channel_offset,
                           Array2D<unsigned int>& sampleCount,
                           std::vector<std::shared_ptr<Array2DVoidPtr>>& sliceDatas,
                           const std::vector<py::object>& pixel_objects) const
{
    Array2DVoidPtr* sliceDataPtr = new Array2DVoidPtr(height, width);
    Array2DVoidPtr& sliceData(*sliceDataPtr);
    sliceDatas.push_back(std::shared_ptr<Array2DVoidPtr>(sliceDataPtr));

    for (size_t y=0; y<height; y++)
        for (size_t x=0; x<width; x++)
        {
            int i = y * width + x;
                
            auto& object = pixel_objects[i];
            if (object.is(py::none()))
                continue;
            
            if (py::isinstance<py::array>(object))
            {
                auto a = object.cast<py::array>();
                if (sampleCount[y][x] == 0)
                    sampleCount[y][x] = a.shape(0);
                else if (sampleCount[y][x] != a.shape(0))
                {
                    std::stringstream err;
                    err << "invalid sample count at pixel " << y << "," << x
                        << ": all channels must have the same number of samples";
                    throw std::invalid_argument(err.str());
                }
                
                //
                // The slice reads nrgba components per sample, so every
                // pixel's array must have that layout, not just the first.
                //

                if (a.ndim() != (nrgba > 0 ? 2 : 1) ||
                    (nrgba > 0 && a.shape(1) != nrgba))
                {
                    std::stringstream err;
                    err << "invalid deep pixel array at " << y << "," << x
                        << ": all pixels must have the same number of components";
                    throw std::invalid_argument(err.str());
                }

                if (py::isinstance<py::array_t<uint32_t>>(a))
                    setSliceDataPtr<uint32_t>(sliceData, a, y, x, channel_offset, UINT);
                else if (py::isinstance<py::array_t<half>>(a))
                    setSliceDataPtr<half>(sliceData, a, y, x, channel_offset, HALF);
                else if (py::isinstance<py::array_t<float>>(a))
                    setSliceDataPtr<float>(sliceData, a, y, x, channel_offset, FLOAT);
                else
                {
                    std::stringstream err;
                    err << "invalid deep pixel array at " << y << "," << x
                        << ": unrecognized array type";
                    throw std::invalid_argument(err.str());
                }
            }
            else
            {
                std::stringstream err;
                err << "invalid deep pixel array at " << y << "," << x
                    << ": unrecognized object type";
                throw std::invalid_argument(err.str());
            }
        }

    size_t xStride = sizeof(void*);
    size_t yStride = xStride * width;
    size_t sampleStride;
    switch (_type)
    {
    case UINT:
        sampleStride = sizeof(uint32_t);
        break;
    case HALF:
        sampleStride = sizeof(half);
        break;
    case FLOAT:
        sampleStride = sizeof(float);
        break;
    default:
        sampleStride = 0;
        break;
    }
    if (nrgba > 0)
        sampleStride *= nrgba;

    void* base_ptr = &sliceData[0][0] - dw_offset;
    frameBuffer.insert (slice_name,
                        DeepSlice (_type,
                                   static_cast<char*>(base_ptr),
                                   xStride,
                                   yStride,
                                   sampleStride,
                                   xSampling,
                                   ySampling));
}

void
PyPart::writeDeepPixels(MultiPartOutputFile& outfile, const Box2i& dw) const
{
    size_t width  = dw.max.x - dw.min.x + 1;
    size_t height = dw.max.y - dw.min.y + 1;

    auto dw_offset = dw.min.y * width + dw.min.x;

    DeepFrameBuffer frameBuffer;
        
    Array2D<unsigned int> sampleCount (height, width);
    for (size_t y=0; y<height; y++)
        for (size_t x=0; x<width; x++)
            sampleCount[y][x] = 0;

    frameBuffer.insertSampleCountSlice (Slice (UINT,
                                               (char*) (&sampleCount[0][0] - dw_offset),
                                               sizeof (unsigned int) * 1,       // xStride
                                               sizeof (unsigned int) * width)); // yStride

    std::vector<std::shared_ptr<Array2DVoidPtr>> sliceDatas;
    std::vector<py::array> pixelArrays;

    for (auto c : channels)
    {
        const PyChannel& C = c.second.cast<const PyChannel&>();

        if (C.pixels.dtype().kind() != 'O')
            throw std::runtime_error("Expected deep pixel array with dtype 'O'");

        C._type = NUM_PIXELTYPES;

        auto pixel_objects = deepPixelObjects(C.pixels, pixelArrays);

        int nrgba = get_deep_nrgba(pixel_objects.data(), pixel_objects.size());
        if (nrgba == 0)
            C.insertDeepSlice(frameBuffer, C.name, height, width, nrgba, dw_offset, 0, sampleCount, sliceDatas, pixel_objects);
        else
        {
            std::string name_prefix = "";
            if (C.name != "RGB" && C.name != "RGBA")
                name_prefix = C.name + ".";

            C.insertDeepSlice(frameBuffer, name_prefix+"R", height, width, nrgba, dw_offset, 0, sampleCount, sliceDatas, pixel_objects);
            C.insertDeepSlice(frameBuffer, name_prefix+"G", height, width, nrgba, dw_offset, 1, sampleCount, sliceDatas, pixel_objects);
            C.insertDeepSlice(frameBuffer, name_prefix+"B", height, width, nrgba, dw_offset, 2, sampleCount, sliceDatas, pixel_objects);
            if (nrgba == 4)
                C.insertDeepSlice(frameBuffer, name_prefix+"A", height, width, nrgba, dw_offset, 3, sampleCount, sliceDatas, pixel_objects);
        }
    }

    if (type() == EXR_STORAGE_DEEP_SCANLINE)
    {
        DeepScanLineOutputPart part(outfile, part_index);
        part.setFrameBuffer (frameBuffer);
        {
            py::gil_scoped_release release;
            part.writePixels (height);
        }
    }
    else 
    {
        DeepTiledOutputPart part(outfile, part_index);
        part.setFrameBuffer (frameBuffer);

        {
            py::gil_scoped_release release;
            for (int y = 0; y < part.numYTiles (0); y++)
                for (int x = 0; x < part.numXTiles (0); x++)
                    part.writeTile (x, y, 0);
        }
    }
}

//
// Return whether "name" corresponds to one of the 'R', 'G', 'B', or 'A'
// channels in a "RGBA" tuple of channels. Return 4 if there's an 'A'
// channel, 3 if it's just RGB, and 0 otherwise.
//
// py_channel_name is returned as either the prefix, e.g. "left" for
// "left.R", "left.G", "left.B", or "RGBA" if the channel names are just 'R',
// 'G', and 'B'.
//
// This means:
//
//     channels["left"] = np.array((height,width,3))
// or:
//     channels["RGB"] = np.array((height,width,3))
//
// channel_name is returned as the single character name of the channel
//

namespace
{

const char*
pixelTypeName (PixelType type)
{
    switch (type)
    {
        case UINT: return "UINT";
        case HALF: return "HALF";
        case FLOAT: return "FLOAT";
        default: return "unknown";
    }
}

} // namespace

//
// Only combine RGB(A) channels into a single numpy array when coalescing is
// unambiguous: all channels in a group must share the same pixel type, and no
// literal channel name may collide with a coalesced group key (for example,
// literal "left" plus "left.R", "left.G", "left.B", each of which would
// attempt to add a channel dictionary entry with key "left"). 
//
// Note that attempting to coalesce invalid channel layouts causes a failure of
// the entire file read, whereas other read errors simply skip the offending
// part. This is reasonable behavior since the condition is not a defect in
// the data itself, but simply an inability to return the data in the format
// the user requested.

void
PyPart::validateCoalescedChannels (
    const ChannelList&           channel_list,
    const std::set<std::string>& rgbaChannels) const
{
    if (rgbaChannels.empty ())
        return;

    std::map<std::string, PixelType>   groupType;
    std::map<std::string, std::string> groupPrefix;
    std::set<std::string>              coalescedKeys;

    for (auto c = channel_list.begin (); c != channel_list.end (); ++c)
    {
        if (rgbaChannels.find (c.name ()) == rgbaChannels.end ())
            continue;

        // py_channel_name is the name of the combined channel, i.e. if the
        // file has left.R, left.G, left.B, then py_channel_name is "left".
        // It's allowable to have "left" be FLOAT and "right" be HALF, but
        // all RGB channels within "left" and "right" must have the same
        // type.

        std::string py_channel_name;
        char        channel_name;
        if (channelNameToRGBA (channel_list, c.name (), py_channel_name, channel_name) <= 0)
            continue;

        // Distinct channel groups ("R,G,B" and "RGB.R,RGB.G,RGB.B,RGB.A")
        // can map to the same key, but with different component counts, so
        // they cannot share one array.

        const std::string fullName (c.name ());
        const std::string prefix = fullName.substr (0, fullName.size () - 1);
        auto              pit    = groupPrefix.find (py_channel_name);
        if (pit == groupPrefix.end ())
            groupPrefix[py_channel_name] = prefix;
        else if (pit->second != prefix)
        {
            std::stringstream err;
            err << "cannot coalesce channels into \"" << py_channel_name
                << "\": channel groups \"" << pit->second << "\" and \""
                << prefix << "\" map to the same name"
                << "; use separate_channels=True";
            throw std::invalid_argument (err.str ());
        }

        coalescedKeys.insert (py_channel_name);

        const PixelType channelType = c.channel ().type;
        auto            it          = groupType.find (py_channel_name);
        if (it == groupType.end ())
            groupType[py_channel_name] = channelType;
        else if (it->second != channelType)
        {
            std::stringstream err;
            err << "cannot coalesce channels into \"" << py_channel_name
                << "\": channel \"" << c.name () << "\" has pixel type "
                << pixelTypeName (channelType) << " but other channels in the group "
                << "have pixel type " << pixelTypeName (it->second)
                << "; use separate_channels=True";
            throw std::invalid_argument (err.str ());
        }
    }

    for (auto c = channel_list.begin (); c != channel_list.end (); ++c)
    {
        if (rgbaChannels.find (c.name ()) != rgbaChannels.end ())
            continue;

        if (coalescedKeys.find (c.name ()) != coalescedKeys.end ())
        {
            std::stringstream err;
            err << "cannot coalesce channels into \"" << c.name ()
                << "\": channel \"" << c.name ()
                << "\" collides with a coalesced RGB/RGBA group key"
                << "; use separate_channels=True";
            throw std::invalid_argument (err.str ());
        }
    }
}

int
PyPart::channelNameToRGBA(const ChannelList& channel_list, const std::string& name,
                          std::string& py_channel_name, char& channel_name) const
{
    py_channel_name = name;
    channel_name = py_channel_name.back();
    if (channel_name == 'R' ||
        channel_name == 'G' ||
        channel_name == 'B' ||
        channel_name == 'A')
    {
        // It has the right final character. The preceding character is either a
        // '.' (in the case of "right.R", or empty (in the case of a channel
        // called "R")
        //
        
        py_channel_name.pop_back();
        if (py_channel_name.empty() || py_channel_name.back() == '.')
        {
            //
            // It matches the pattern, but are the other channels also
            // present? It's ony "RGBA" if it has all three of 'R', 'G', and
            // 'B'.
            //
            
            if (channel_list.findChannel(py_channel_name + "R") &&
                channel_list.findChannel(py_channel_name + "G") &&
                channel_list.findChannel(py_channel_name + "B"))
            {
                auto A = py_channel_name + "A";
                if (!py_channel_name.empty())
                    py_channel_name.pop_back();
                if (py_channel_name.empty())
                {
                    py_channel_name = "RGB";
                    if (channel_list.findChannel(A))
                        py_channel_name += "A";
                }

                if (channel_list.findChannel(A))
                    return 4;
                return 3;
            }
        }
        py_channel_name = name;
    }

    return 0;
}

py::object
PyFile::__enter__()
{
    return py::cast(this);
}

void
PyFile::__exit__(py::args args)
{
    //
    // Only clear part dicts when this File was populated by reading from
    // disk. Constructors that take caller-owned header/channels dicts or
    // a list of PyPart objects alias those Python objects; clearing here
    // would mutate or empty the caller's dicts (see PyPart ctor).
    //
    if (_inputFile)
    {
        for (auto p : parts)
        {
            PyPart& P = p.cast<PyPart&>();
            P.header.clear();

            for (auto c : P.channels)
            {
                auto C = py::cast<PyChannel&>(c.second);
                C.pixels = py::none();
            }
            P.channels.clear();
        }
    }
    parts = py::list();
}

void
validate_part_index(int part_index, size_t num_parts)
{
    if (part_index < 0)
    {
        std::stringstream s;
        s << "Invalid negative part index '" << part_index << "'";
        throw std::invalid_argument(s.str());
    }
    
    if (static_cast<size_t>(part_index) >= num_parts)
    {
        std::stringstream s;
        s << "Invalid part index '" << part_index
          << "': file has " << num_parts
          << " part";
        if (num_parts != 1)
            s << "s";
        s << ".";
        throw std::invalid_argument(s.str());
    }
}
    
py::dict&
PyFile::header(int part_index)
{
    validate_part_index(part_index, parts.size());
    return parts[part_index].cast<PyPart&>().header;
}

py::dict&
PyFile::channels(int part_index)
{
    validate_part_index(part_index, parts.size());
    return parts[part_index].cast<PyPart&>().channels;
}

std::vector<Header>
PyFile::buildOutputHeaders()
{
    std::vector<Header> headers;

    for (size_t part_index = 0; part_index < parts.size(); part_index++)
    {
        const PyPart& P = parts[part_index].cast<const PyPart&>();
        
        Header header;

        if (!P.name().empty())
            header.setName (P.name());
	else if (parts.size() > 1)
        {
            std::stringstream n;
            n << "Part" << part_index;
            header.setName (n.str());
        }

        //
        // Add attributes from the py::dict to the output header
        //
        
        for (auto a : P.header)
        {
            auto name = py::str(a.first);
            py::object second = py::cast<py::object>(a.second);
            insertAttribute(header, name, second);
        }
        
        //
        // Add required attributes to the header
        //
        
        header.setType(P.typeString());

        if (!P.header.contains("dataWindow"))
        {
            auto shape = P.shape();
            header.dataWindow().max = V2i(shape[1]-1,shape[0]-1);
        }

        if (!P.header.contains("displayWindow"))
        {
            auto shape = P.shape();
            header.displayWindow().max = V2i(shape[1]-1,shape[0]-1);
        }

        if (P.type() == EXR_STORAGE_TILED || P.type() == EXR_STORAGE_DEEP_TILED)
        {
            if (P.header.contains("tiles"))
            {       
                auto td = P.header["tiles"].cast<const TileDescription&>();
                header.setTileDescription (td);
            }
        }

        if (P.header.contains("lineOrder"))
        {
            auto lo = P.header["lineOrder"].cast<LineOrder&>();
            header.lineOrder() = static_cast<LineOrder>(lo);
        }

        header.compression() = P.compression();
        
        //
        // Add channels to the output header
        //
        
        if (_header_only && _inputFile)
        {
            // copy channel list from _inputFile, since the channels
            // did not get filled in during the read.
            auto h = _inputFile->header(part_index);
            header.insert("channels", h["channels"]);
        }
        else
        {
            for (auto c : P.channels)
            {
                auto C = py::cast<PyChannel&>(c.second);
                auto pixelType = C.pixelType();

                int nrgba;
                if (C.pixels.dtype().kind() == 'O')
                    nrgba = get_deep_nrgba(C.pixels);
                else if (C.pixels.ndim() == 2)
                    nrgba = 0;
                else
                    nrgba = C.pixels.shape(2);

                //
                // The R, G, B (and A) slices index the components of
                // each pixel, so an array with fewer components would
                // be read past its end.
                //

                if (nrgba != 0 && nrgba != 3 && nrgba != 4)
                {
                    std::stringstream err;
                    err << "invalid pixel array for channel \"" << C.name
                        << "\": RGB/RGBA arrays must have 3 or 4 components, got "
                        << nrgba;
                    throw std::invalid_argument(err.str());
                }

                if (nrgba > 0)
                {
                    //
                    // The py::dict has a single "RGB" or "RGBA" numpy
                    // array, but the output file gets separate
                    // channels
                    //
                
                    std::string name_prefix;
                    if (C.name == "RGB" || C.name == "RGBA")
                        name_prefix = "";
                    else
                        name_prefix = C.name + ".";

                    header.channels ().insert(name_prefix + "R",
                                              Channel (pixelType,
                                                       C.xSampling,
                                                       C.ySampling,
                                                       C.pLinear));
                    header.channels ().insert(name_prefix + "G",
                                              Channel (pixelType,
                                                       C.xSampling,
                                                       C.ySampling,
                                                       C.pLinear));
                    header.channels ().insert(name_prefix + "B",
                                              Channel (pixelType,
                                                       C.xSampling,
                                                       C.ySampling,
                                                       C.pLinear));
                    if (nrgba > 3)
                        header.channels ().insert(name_prefix + "A",
                                                  Channel (pixelType,
                                                           C.xSampling,
                                                           C.ySampling,
                                                           C.pLinear));
                }
                else
                    header.channels ().insert(C.name, Channel (pixelType,
                                                               C.xSampling,
                                                               C.ySampling,
                                                               C.pLinear));
            }
        }

        //
        // When writing from numpy channel buffers, each channel's pixel
        // array must match the dataWindow size divided by that channel's
        // sampling (shape[0] = height, shape[1] = width), which is the
        // shape a subsampled channel has when the file is read. Otherwise
        // Slice setup disagrees with the buffer and native code reads past
        // it. Skip when copying pixels from an input file or when there are
        // no channel buffers.
        //
        if (!(_header_only && _inputFile) && !P.channels.empty())
        {
            const Box2i& dw = header.dataWindow();
            const int dwW  = dw.max.x - dw.min.x + 1;
            const int dwH = dw.max.y - dw.min.y + 1;

            for (auto c : P.channels)
            {
                const auto& C = c.second.cast<const PyChannel&>();

                if (C.xSampling < 1 || C.ySampling < 1)
                {
                    std::stringstream err;
                    err << "invalid sampling (" << C.xSampling << ", "
                        << C.ySampling << ") for channel \"" << C.name << "\"";
                    throw std::invalid_argument(err.str());
                }

                if (C.pixels.ndim() < 2 || C.pixels.ndim() > 3)
                    throw std::invalid_argument("error: channel must have a 2D or 3D array");

                const int64_t w = (int64_t (dwW) - 1) / C.xSampling + 1;
                const int64_t h = (int64_t (dwH) - 1) / C.ySampling + 1;

                if (C.pixels.shape(0) != h || C.pixels.shape(1) != w)
                {
                    std::stringstream err;
                    err << "dataWindow size (" << dwW << " x " << dwH
                        << ") does not match pixel array size ("
                        << C.pixels.shape(1) << " x " << C.pixels.shape(0)
                        << ")";
                    if (C.xSampling != 1 || C.ySampling != 1)
                        err << " for channel \"" << C.name << "\" with sampling ("
                            << C.xSampling << ", " << C.ySampling
                            << "), expected " << w << " x " << h;
                    throw std::invalid_argument(err.str());
                }
            }
        }

        headers.push_back (header);
    }

    return headers;
}

void
PyFile::runMultiPartOutput(MultiPartOutputFile& outfile, const std::vector<Header>& headers)
{
    if (_header_only && _inputFile)
    {
        int numParts = _inputFile->parts();
        
        for (int p = 0; p < numParts; ++p)
        {
            const Header& h    = _inputFile->header (p);
            const string& type = h.type ();

            if (type == SCANLINEIMAGE)
            {
                InputPart  inPart (*_inputFile, p);
                OutputPart outPart (outfile, p);
                {
                    py::gil_scoped_release release;
                    outPart.copyPixels (inPart);
                }
            }
            else if (type == TILEDIMAGE)
            {
                TiledInputPart  inPart (*_inputFile, p);
                TiledOutputPart outPart (outfile, p);
                {
                    py::gil_scoped_release release;
                    outPart.copyPixels (inPart);
                }
            }
            else if (type == DEEPSCANLINE)
            {
                DeepScanLineInputPart  inPart (*_inputFile, p);
                DeepScanLineOutputPart outPart (outfile, p);
                {
                    py::gil_scoped_release release;
                    outPart.copyPixels (inPart);
                }
            }
            else if (type == DEEPTILE)
            {
                DeepTiledInputPart  inPart (*_inputFile, p);
                DeepTiledOutputPart outPart (outfile, p);
                {
                    py::gil_scoped_release release;
                    outPart.copyPixels (inPart);
                }
            }
        }
    }
    else
    {
        //
        // Write the channel data: add slices to the framebuffer and write.
        //
    
        for (size_t part_index = 0; part_index < parts.size(); part_index++)
        {
            const PyPart& P = parts[part_index].cast<const PyPart&>();

            auto header = headers[part_index];
            const Box2i& dw = header.dataWindow();

            if (P.type() == EXR_STORAGE_SCANLINE ||
                P.type() == EXR_STORAGE_TILED)
            {
                P.writePixels(outfile, dw);
            }
            else if (P.type() == EXR_STORAGE_DEEP_SCANLINE ||
                     P.type() == EXR_STORAGE_DEEP_TILED)
            {
                P.writeDeepPixels(outfile, dw);
            }
            else
                throw std::runtime_error("invalid type");
        }
    }
}

//
// Write the PyFile to the given filename
//

void
PyFile::write(const char* outfilename)
{
    std::vector<Header> headers = buildOutputHeaders();
    MultiPartOutputFile outfile (
        outfilename, headers.data (), headers.size (), false, _num_threads);
    runMultiPartOutput(outfile, headers);
    filename = outfilename;
}

void
PyFile::write(py::object binary_stream)
{
    if (py::isinstance<py::str>(binary_stream))
    {
        throw std::invalid_argument(
            "use write(path: str) for filesystem output; pass e.g. io.BytesIO "
            "for in-memory output");
    }
    
    std::vector<Header> headers = buildOutputHeaders();
    PythonBinaryOStream pstream(std::move(binary_stream));
    MultiPartOutputFile outfile (
        pstream, headers.data (), headers.size (), false, _num_threads);
    runMultiPartOutput(outfile, headers);

    filename = "<buffer>";
}

//
// Helper routine to cast an objec to a type only if it's actually that type,
// since py::cast throws an runtime_error on unexpected type.
//

template <class T>
const T*
py_cast(const py::object& object)
{
    if (py::isinstance<T>(object))
        return py::cast<T*>(object);

    return nullptr;
}

//
// Helper routine to cast an objec to a type only if it's actually that type,
// since py::cast throws an runtime_error on unexpected type. This further cast
// the resulting pointer to a second type.
//

template <class T, class S>
const T*
py_cast(const py::object& object)
{
    if (py::isinstance<S>(object))
    {
        auto o = py::cast<S*>(object);
        return reinterpret_cast<const T*>(o);
    }

    return nullptr;
}

template <>
const double*
py_cast(const py::object& object)
{
    //
    // Recognize a 1-element array of double as a DoubleAttribute
    //
    
    if (py::isinstance<py::array_t<double>>(object))
    {
        auto a = object.cast<py::array_t<double>>();
        if (a.size() == 1)
        {
            py::buffer_info buf = a.request();
            return static_cast<const double*>(buf.ptr);
        }
    }
    return nullptr;
}

template <class T>
py::array
make_v2(const Vec2<T>& v)
{
    std::vector<size_t> shape ({2});
    const auto style = py::array::c_style | py::array::forcecast;
    auto npa = py::array_t<T,style>(shape);
    auto d = static_cast<T*>(npa.request().ptr);
    d[0] = v[0];
    d[1] = v[1];
    return npa;
}

template <class T>
py::array
make_v3(const Vec3<T>& v)
{
    std::vector<size_t> shape ({3});
    const auto style = py::array::c_style | py::array::forcecast;
    auto npa = py::array_t<T,style>(shape);
    auto d = static_cast<T*>(npa.request().ptr);
    d[0] = v[0];
    d[1] = v[1];
    d[2] = v[2];
    return npa;
}

py::object
PyFile::getAttributeObject(const std::string& name, const Attribute* a)
{
    if (auto v = dynamic_cast<const Box2iAttribute*> (a))
    {
        auto min = make_v2<int>(v->value().min);
        auto max = make_v2<int>(v->value().max);
        return py::make_tuple(min, max);
    }

    if (auto v = dynamic_cast<const Box2fAttribute*> (a))
    {
        auto min = make_v2<float>(v->value().min);
        auto max = make_v2<float>(v->value().max);
        return py::make_tuple(min, max);
    }

    if (auto v = dynamic_cast<const BytesAttribute*> (a))
    {
        return py::cast(*v);
    }

 
    if (auto v = dynamic_cast<const OpaqueAttribute*> (a))
    {
        return py::cast(*v);
    }

   if (auto v = dynamic_cast<const ChannelListAttribute*> (a))
    {
        auto L = v->value();
        auto l = py::list();
        for (auto c = L.begin (); c != L.end (); ++c)
        {
            auto C = c.channel();
            l.append(py::cast(PyChannel(c.name(),
                                        C.xSampling,
                                        C.ySampling,
                                        C.pLinear)));
        }
        return l;
    }
    
    if (auto v = dynamic_cast<const ChromaticitiesAttribute*> (a))
    {
        auto c = v->value();
        return py::make_tuple(c.red.x, c.red.y,
                              c.green.x, c.green.y, 
                              c.blue.x, c.blue.y, 
                              c.white.x, c.white.y);
    }

    if (auto v = dynamic_cast<const CompressionAttribute*> (a))
        return py::cast(v->value());

    if (auto v = dynamic_cast<const DeepImageStateAttribute*> (a))
        return py::cast(v->value());

    //
    // Convert Double attribute to a single-element numpy array, so
    // its type is preserved.
    //
    
    if (auto v = dynamic_cast<const DoubleAttribute*> (a))
        return py::array_t<double>(1, &v->value());

    if (auto v = dynamic_cast<const EnvmapAttribute*> (a))
        return py::cast(v->value());

    if (auto v = dynamic_cast<const FloatAttribute*> (a))
        return py::float_(v->value());

    if (auto v = dynamic_cast<const IntAttribute*> (a))
        return py::int_(v->value());

    if (auto v = dynamic_cast<const KeyCodeAttribute*> (a))
        return py::cast(v->value());

    if (auto v = dynamic_cast<const LineOrderAttribute*> (a))
        return py::cast(v->value());

    if (auto v = dynamic_cast<const M33fAttribute*> (a))
    {
        std::vector<size_t> shape ({3,3});
        const auto style = py::array::c_style | py::array::forcecast;
        auto npa = py::array_t<float,style>(shape);
        auto m = static_cast<float*>(npa.request().ptr);
        m[0] = v->value()[0][0];
        m[1] = v->value()[0][1];
        m[2] = v->value()[0][2];
        m[3] = v->value()[1][0];
        m[4] = v->value()[1][1];
        m[5] = v->value()[1][2];
        m[6] = v->value()[2][0];
        m[7] = v->value()[2][1];
        m[8] = v->value()[2][2];
        return npa;
    }
    
    if (auto v = dynamic_cast<const M33dAttribute*> (a))
    {
        std::vector<size_t> shape ({3,3});
        const auto style = py::array::c_style | py::array::forcecast;
        auto npa = py::array_t<double,style>(shape);
        auto m = static_cast<double*>(npa.request().ptr);
        m[0] = v->value()[0][0];
        m[1] = v->value()[0][1];
        m[2] = v->value()[0][2];
        m[3] = v->value()[1][0];
        m[4] = v->value()[1][1];
        m[5] = v->value()[1][2];
        m[6] = v->value()[2][0];
        m[7] = v->value()[2][1];
        m[8] = v->value()[2][2];
        return npa;
    }

    if (auto v = dynamic_cast<const M44fAttribute*> (a))
    {
        std::vector<size_t> shape ({4,4});
        const auto style = py::array::c_style | py::array::forcecast;
        auto npa = py::array_t<float,style>(shape);
        auto m = static_cast<float*>(npa.request().ptr);
        m[0] = v->value()[0][0];
        m[1] = v->value()[0][1];
        m[2] = v->value()[0][2];
        m[3] = v->value()[0][3];
        m[4] = v->value()[1][0];
        m[5] = v->value()[1][1];
        m[6] = v->value()[1][2];
        m[7] = v->value()[1][3];
        m[8] = v->value()[2][0];
        m[9] = v->value()[2][1];
        m[10] = v->value()[2][2];
        m[11] = v->value()[2][3];
        m[12] = v->value()[3][0];
        m[13] = v->value()[3][1];
        m[14] = v->value()[3][2];
        m[15] = v->value()[3][3];
        return npa;
    }
    
    if (auto v = dynamic_cast<const M44dAttribute*> (a))
    {
        std::vector<size_t> shape ({4,4});
        const auto style = py::array::c_style | py::array::forcecast;
        auto npa = py::array_t<double,style>(shape);
        auto m = static_cast<double*>(npa.request().ptr);
        m[0] = v->value()[0][0];
        m[1] = v->value()[0][1];
        m[2] = v->value()[0][2];
        m[3] = v->value()[0][3];
        m[4] = v->value()[1][0];
        m[5] = v->value()[1][1];
        m[6] = v->value()[1][2];
        m[7] = v->value()[1][3];
        m[8] = v->value()[2][0];
        m[9] = v->value()[2][1];
        m[10] = v->value()[2][2];
        m[11] = v->value()[2][3];
        m[12] = v->value()[3][0];
        m[13] = v->value()[3][1];
        m[14] = v->value()[3][2];
        m[15] = v->value()[3][3];
        return npa;
    }
    
    if (auto v = dynamic_cast<const PreviewImageAttribute*> (a))
    {
        auto I = v->value();
        return py::cast(PyPreviewImage(I.width(), I.height(), I.pixels()));
    }

    if (auto v = dynamic_cast<const StringAttribute*> (a))
    {
        if (name == "type")
        {
            //
            // The "type" attribute comes through as a string,
            // but we want it to be the OpenEXR.Storage enum.
            //
                  
            exr_storage_t t = EXR_STORAGE_LAST_TYPE;
            if (v->value() == SCANLINEIMAGE) // "scanlineimage")
                t = EXR_STORAGE_SCANLINE;
            else if (v->value() == TILEDIMAGE) // "tiledimage")
                t = EXR_STORAGE_TILED;
            else if (v->value() == DEEPSCANLINE) // "deepscanline")
                t = EXR_STORAGE_DEEP_SCANLINE;
            else if (v->value() == DEEPTILE) // "deeptile") 
                t = EXR_STORAGE_DEEP_TILED;
            else
                throw std::invalid_argument("unrecognized image 'type' attribute");
            return py::cast(t);
        }
        return py::str(v->value());
    }

    if (auto v = dynamic_cast<const StringVectorAttribute*> (a))
    {
        auto l = py::list();
        for (auto i = v->value().begin (); i != v->value().end(); i++)
            l.append(py::str(*i));
        return l;
    }

    if (auto v = dynamic_cast<const FloatVectorAttribute*> (a))
    {
        auto l = py::list();
        for (auto i = v->value().begin(); i != v->value().end(); i++)
            l.append(py::float_(*i));
        return l;
    }

    if (auto v = dynamic_cast<const RationalAttribute*> (a))
    {
        py::module fractions = py::module::import("fractions");
        py::object Fraction = fractions.attr("Fraction");
        return Fraction(v->value().n, v->value().d);
    }

    if (auto v = dynamic_cast<const TileDescriptionAttribute*> (a))
        return py::cast(v->value());

    if (auto v = dynamic_cast<const TimeCodeAttribute*> (a))
        return py::cast(v->value());

    if (auto v = dynamic_cast<const V2iAttribute*> (a))
        return make_v2(v->value());

    if (auto v = dynamic_cast<const V2fAttribute*> (a))
        return make_v2(v->value());

    if (auto v = dynamic_cast<const V2dAttribute*> (a))
        return make_v2(v->value());

    if (auto v = dynamic_cast<const V3iAttribute*> (a))
        return make_v3(v->value());
    
    if (auto v = dynamic_cast<const V3fAttribute*> (a))
        return make_v3(v->value());
    
    if (auto v = dynamic_cast<const V3dAttribute*> (a))
        return make_v3(v->value());
    
    if (auto v = dynamic_cast<const IDManifestAttribute*> (a))
    {
        const CompressedIDManifest& cmpd = v->value();
        IDManifest decoded = IDManifest(cmpd);
        return py::cast(decoded);
    }

    std::stringstream err;
    err << "unsupported attribute type: " << a->typeName();
    throw std::runtime_error(err.str());
    
    return py::none();
}

// Static helper functions to cache NumPy types and avoid repeated imports
py::object
numpy_integer ()
{
    static py::object type = py::module::import ("numpy").attr ("integer");
    return type;
}

py::object
numpy_floating ()
{
    static py::object type = py::module::import ("numpy").attr ("floating");
    return type;
}

template <class P, class T>
bool
objectToV2(const py::object& object, Vec2<T>& v)
{
    if (py::isinstance<py::tuple>(object))
    {
        auto tup = object.cast<py::tuple>();
        if (tup.size() == 2)
        {
            // 1. Standard Python types only
            if (py::isinstance<P> (tup[0]) && py::isinstance<P> (tup[1]))
            {
                v.x = P (tup[0]);
                v.y = P (tup[1]);
                return true;
            }

            // 2. Numpy scalar types included

            // Assigning numpy equivalent to Python type P passed from the calling function
            // objectToV2 is currently instantiated only with py::int_ and py::float_, so the ternary
            // maps directly to numpy.integer / numpy.floating.
            py::object target_type = std::is_same_v<P, py::int_>
                                         ? numpy_integer ()
                                         : numpy_floating ();

            // Allowing tuples that contain numpy scalars
            if ((py::isinstance<P> (tup[0]) ||
                 py::isinstance (tup[0], target_type)) &&
                (py::isinstance<P> (tup[1]) ||
                 py::isinstance (tup[1], target_type)))
            {
                try
                {
                    v.x = py::cast<T> (tup[0]);
                    v.y = py::cast<T> (tup[1]);
                    return true;
                }
                catch (const py::cast_error&)
                {
                    return false;
                }
            }
        }
    }
    else if (py::isinstance<py::array_t<T>>(object))
    {
        auto a = object.cast<py::array_t<T, py::array::c_style | py::array::forcecast>>();
        if (a.ndim() == 1 && a.size() == 2)
        {
            auto p = static_cast<T*>(a.request().ptr);
            v.x = p[0];
            v.y = p[1];
            return true;
        }
    }

    return false;
}

bool
objectToV2i(const py::object& object, V2i& v)
{
    return objectToV2<py::int_, int>(object, v);
}

bool
objectToV2f(const py::object& object, V2f& v)
{
    return objectToV2<py::float_, float>(object, v);
}

bool
objectToV2d(const py::object& object, V2d& v)
{
    if (py::isinstance<py::array_t<double>>(object))
    {
        auto a = object.cast<py::array_t<double, py::array::c_style | py::array::forcecast>>();
        if (a.ndim() == 1 && a.size() == 2)
        {
            auto p = static_cast<double*>(a.request().ptr);
            v.x = p[0];
            v.y = p[1];
            return true;
        }
    }
    return false;
}

template <class P, class T>
bool
objectToV3(const py::object& object, Vec3<T>& v)
{
    if (py::isinstance<py::tuple>(object))
    {
        auto tup = object.cast<py::tuple>();
        if (tup.size() == 3 &&
            py::isinstance<P>(tup[0]) &&
            py::isinstance<P>(tup[1]) &&
            py::isinstance<P>(tup[2]))
        {       
            v.x = P(tup[0]);
            v.y = P(tup[1]);
            v.z = P(tup[2]);
            return true;
        }
    }
    else if (py::isinstance<py::array_t<T>>(object))
    {
        auto a = object.cast<py::array_t<T, py::array::c_style | py::array::forcecast>>();
        if (a.ndim() == 1 && a.size() == 3)
        {
            auto p = static_cast<T*>(a.request().ptr);
            v.x = p[0];
            v.y = p[1];
            v.z = p[2];
            return true;
        }
    }

    return false;
}

bool
objectToV3i(const py::object& object, V3i& v)
{
    return objectToV3<py::int_, int>(object, v);
}

bool
objectToV3f(const py::object& object, V3f& v)
{
    return objectToV3<py::float_, float>(object, v);
}

bool
objectToV3d(const py::object& object, V3d& v)
{
    if (py::isinstance<py::array_t<double>>(object))
    {
        auto a = object.cast<py::array_t<double, py::array::c_style | py::array::forcecast>>();
        if (a.ndim() == 1 && a.size() == 3)
        {
            auto p = static_cast<double*>(a.request().ptr);
            v.x = p[0];
            v.y = p[1];
            v.z = p[2];
            return true;
        }
    }
    return false;
}

template <class T>
bool
objectToM33(const py::object& object, Matrix33<T>& m)
{
    if (py::isinstance<py::array_t<T>>(object))
    {
        auto a = object.cast<py::array_t<T, py::array::c_style | py::array::forcecast>>();
        if (a.ndim() == 2 && a.shape(0) == 3 && a.shape(1) == 3)
        {
            py::buffer_info buf = a.request();
            auto v = static_cast<const T*>(buf.ptr);
            m = Matrix33<T>(v[0], v[1], v[2],
                            v[3], v[4], v[5],
                            v[6], v[7], v[8]);
            return true;
        }
    }
    return false;
}

template <class T>
bool
objectToM44(const py::object& object, Matrix44<T>& m)
{
    if (py::isinstance<py::array_t<T>>(object))
    {
        auto a = object.cast<py::array_t<T, py::array::c_style | py::array::forcecast>>();
        if (a.ndim() == 2 && a.shape(0) == 4 && a.shape(1) == 4)
        {
            py::buffer_info buf = a.request();
            auto v = static_cast<const T*>(buf.ptr);
            m = Matrix44<T>(v[0], v[1], v[2], v[3],
                            v[4], v[5], v[6], v[7],
                            v[8], v[9], v[10], v[11],
                            v[12], v[13], v[14], v[15]);
            return true;
        }
    }
    return false;
}

    
bool
objectToBox2i(const py::object& object, Box2i& b)
{
    if (py::isinstance<py::tuple>(object))
    {
        auto tup = object.cast<py::tuple>();
        if (tup.size() == 2)
            if (objectToV2i(tup[0], b.min) && objectToV2i(tup[1], b.max))
                return true;
    }

    return false;
}
         
bool
objectToBox2f(const py::object& object, Box2f& b)
{
    if (py::isinstance<py::tuple>(object))
    {
        auto tup = object.cast<py::tuple>();
        if (tup.size() == 2)
            if (objectToV2f(tup[0], b.min) && objectToV2f(tup[1], b.max))
                return true;
    }

    return false;
}
         
bool
objectToChromaticities(const py::object& object, Chromaticities& v)
{
    if (py::isinstance<py::tuple>(object))
    {
        auto tup = object.cast<py::tuple>();
        if (tup.size() == 8 && 
            py::isinstance<py::float_>(tup[0]) &&
            py::isinstance<py::float_>(tup[1]) &&
            py::isinstance<py::float_>(tup[2]) &&
            py::isinstance<py::float_>(tup[3]) &&
            py::isinstance<py::float_>(tup[4]) &&
            py::isinstance<py::float_>(tup[5]) &&
            py::isinstance<py::float_>(tup[6]) &&
            py::isinstance<py::float_>(tup[7]))
        {       
            v.red.x = py::float_(tup[0]);
            v.red.y = py::float_(tup[1]);
            v.green.x = py::float_(tup[2]);
            v.green.y = py::float_(tup[3]);
            v.blue.x = py::float_(tup[4]);
            v.blue.y = py::float_(tup[5]);
            v.white.x = py::float_(tup[6]);
            v.white.y = py::float_(tup[7]);
            return true;
        }
    }    
    return false;
}

template <class T>
bool
objectToFloatVectorArray(const py::object& object, std::vector<float>& v)
{
    if (!py::isinstance<py::array_t<T>>(object))
        return false;

    auto a = object.cast<py::array_t<T>>();
    if (a.ndim() != 1 || a.size() == 0)
        return false;

    py::buffer_info buf = a.request();
    auto data = static_cast<const char*>(buf.ptr);

    v.reserve(a.size());
    for (Py_ssize_t i = 0; i < a.size(); ++i)
    {
        auto value = reinterpret_cast<const T*>(data + i * buf.strides[0]);
        v.push_back(static_cast<float>(*value));
    }

    return true;
}

bool
objectToFloatVector(const py::object& object, std::vector<float>& v)
{
    return objectToFloatVectorArray<float>(object, v);
}

void
PyFile::insertAttribute(Header& header, const std::string& name, const py::object& object)
{
    std::stringstream err;
    
    //
    // If the attribute is standard/required, its type is fixed, so
    // cast the rhs to the appropriate type if possible, or reject it
    // as an error if not.
    //
        
    if (name == "dataWindow" ||
        name == "displayWindow" ||
        name == "originalDataWindow" ||
        name == "sensorAcquisitionRectangle")
    {
        Box2i b;
        if (objectToBox2i(object, b))
        {
            header.insert(name, Box2iAttribute(b));
            return;
        }
        err << "invalid value for attribute '" << name << "': expected a box2i tuple, got " << py::str(object);
        throw std::invalid_argument(err.str());
    }

    // Required to be V2f?
        
    if (name == "screenWindowCenter" ||
        name == "sensorCenterOffset" ||
        name == "sensorOverallDimensions" ||
        name == "cameraColorBalance" ||
        name == "adoptedNeutral")
    {
        V2f v;
        if (objectToV2f(object, v))
        {
            header.insert(name, V2fAttribute(v));
            return;
        }
        err << "invalid value for attribute '" << name << "': expected a v2f, got " << py::str(object);
        throw std::invalid_argument(err.str());
    }

    // Required to be chromaticities?

    if (name == "chromaticities")
    {
        Chromaticities c;
        if (objectToChromaticities(object, c))
        {
            header.insert(name, ChromaticitiesAttribute(c));
            return;
        }
        err << "invalid value for attribute '" << name << "': expected a 6-tuple, got " << py::str(object);
        throw std::invalid_argument(err.str());
    }
    
    //
    // Recognize tuples and arrays as V2/V3 i/f/d or M33/M44 f/d
    //
    
    V2i v2i;
    if (objectToV2i(object, v2i))
    {       
        header.insert(name, V2iAttribute(v2i));
        return;
    }

    V2f v2f;
    if (objectToV2f(object, v2f))
    {       
        header.insert(name, V2fAttribute(v2f));
        return;
    }

    V2d v2d;
    if (objectToV2d(object, v2d))
    {       
        header.insert(name, V2dAttribute(v2d));
        return;
    }

    V3i v3i;
    if (objectToV3i(object, v3i))
    {       
        header.insert(name, V3iAttribute(v3i));
        return;
    }

    V3f v3f;
    if (objectToV3f(object, v3f))
    {       
        header.insert(name, V3fAttribute(v3f));
        return;
    }

    V3d v3d;
    if (objectToV3d(object, v3d))
    {       
        header.insert(name, V3dAttribute(v3d));
        return;
    }

    M33f m33f;
    if (objectToM33(object, m33f))
    {       
        header.insert(name, M33fAttribute(m33f));
        return;
    }

    M33d m33d;
    if (objectToM33(object, m33d))
    {       
        header.insert(name, M33dAttribute(m33d));
        return;
    }

    M44f m44f;
    if (objectToM44(object, m44f))
    {       
        header.insert(name, M44fAttribute(m44f));
        return;
    }

    M44d m44d;
    if (objectToM44(object, m44d))
    {       
        header.insert(name, M44dAttribute(m44d));
        return;
    }

    //
    // Recognize 2-tuples of 2-vectors as boxes
    //
    
    Box2i box2i;
    if (objectToBox2i(object, box2i))
    {       
        header.insert(name, Box2iAttribute(box2i));
        return;
    }

    Box2f box2f;
    if (objectToBox2f(object, box2f))
    {       
        header.insert(name, Box2fAttribute(box2f));
        return;
    }

    //
    // Recognize an 8-tuple as chromaticities
    //
    
    Chromaticities c;
    if (objectToChromaticities(object, c))
    {
        header.insert(name, ChromaticitiesAttribute(c));
        return;
    }

    std::vector<float> floatVector;
    if (objectToFloatVector(object, floatVector))
    {
        header.insert(name, FloatVectorAttribute(floatVector));
        return;
    }

    //
    // Inspect the rhs type
    //
    
    py::module fractions = py::module::import("fractions");
    py::object Fraction = fractions.attr("Fraction");

    if (py::isinstance<py::list>(object))
    {
        auto list = py::cast<py::list>(object);
        auto size = list.size();
        if (size == 0)
            throw std::runtime_error("invalid empty list is header: can't deduce attribute type");

        if (py::isinstance<py::float_>(list[0]))
        {
            // float vector
            std::vector<float> v = list.cast<std::vector<float>>();
            header.insert(name, FloatVectorAttribute(v));
        }
        else if (py::isinstance<py::str>(list[0]))
        {
            // string vector
            std::vector<std::string> v = list.cast<std::vector<std::string>>();
            header.insert(name, StringVectorAttribute(v));
        }
        else if (py::isinstance<PyChannel>(list[0]))
        {
            //
            // Channel list: don't create an explicit chlist attribute here,
            // since the channels get created elswhere.
        }
    }
    else if (py::isinstance<Imf::BytesAttribute>(object))
    {
        header.insert(name, py::cast<Imf::BytesAttribute>(object));
    }
    else if (py::isinstance<Imf::OpaqueAttribute>(object))
    {
        header.insert(name, py::cast<Imf::OpaqueAttribute>(object));
    }
    else if (auto v = py_cast<Compression>(object))
        header.insert(name, CompressionAttribute(static_cast<Compression>(*v)));
    else if (auto v = py_cast<DeepImageState>(object))
        header.insert(name, DeepImageStateAttribute(static_cast<DeepImageState>(*v)));
    else if (auto v = py_cast<Envmap>(object))
        header.insert(name, EnvmapAttribute(static_cast<Envmap>(*v)));
    else if (py::isinstance<py::int_>(object))
        header.insert(name, IntAttribute(py::cast<py::int_>(object)));
    else if (py::isinstance<py::float_>(object))
        header.insert(name, FloatAttribute(py::cast<py::float_>(object)));
    else if (auto v = py_cast<double>(object))
        header.insert(name, DoubleAttribute(*v));
    else if (auto v = py_cast<KeyCode>(object))
        header.insert(name, KeyCodeAttribute(*v));
    else if (auto v = py_cast<LineOrder>(object))
        header.insert(name, LineOrderAttribute(static_cast<LineOrder>(*v)));
    else if (auto v = py_cast<PyPreviewImage>(object))
    {
        py::buffer_info buf = v->pixels.request();
        auto pixels = static_cast<PreviewRgba*>(buf.ptr);
        auto height = v->pixels.shape(0);
        auto width = v->pixels.shape(1);
        PreviewImage p(width, height, pixels);
        header.insert(name, PreviewImageAttribute(p));
    }
    else if (auto v = py_cast<TileDescription>(object))
        header.insert(name, TileDescriptionAttribute(*v));
    else if (auto v = py_cast<TimeCode>(object))
        header.insert(name, TimeCodeAttribute(*v));
    else if (auto v = py_cast<exr_storage_t>(object))
    {
        std::string type;
        switch (*v)
        {
        case EXR_STORAGE_SCANLINE:
            type = SCANLINEIMAGE;
            break;
        case EXR_STORAGE_TILED:
            type = TILEDIMAGE;
            break;
        case EXR_STORAGE_DEEP_SCANLINE:
            type = DEEPSCANLINE;
            break;
        case EXR_STORAGE_DEEP_TILED:
            type = DEEPTILE;
            break;
        case EXR_STORAGE_LAST_TYPE:
        default:
            throw std::runtime_error("unknown storage type");
            break;
        }
        header.setType(type);
    }
    else if (py::isinstance<py::str>(object))
        header.insert(name, StringAttribute(py::str(object)));
    else if (py::isinstance(object, Fraction))
    {
        int n = py::int_(object.attr("numerator"));
        int d = py::int_(object.attr("denominator"));
        Rational r(n, d);
        header.insert(name, RationalAttribute(r));
    }
    else if (py::isinstance<IDManifest>(object))
    {
        const IDManifest& m = object.cast<IDManifest>();
        header.insert(name, IDManifestAttribute(CompressedIDManifest(m)));
    }
    else
    {
        auto t = py::str(object.attr("__class__").attr("__name__"));
        err << "unrecognized type of attribute '" << name << "': type=" << t << " value=" << py::str(object);
        if (py::isinstance<py::array>(object))
        {
            auto a = object.cast<py::array>();
            err << " dtype=" << py::str(a.dtype());
        }
        throw std::runtime_error(err.str());
    }
}

//
// Construct a part from explicit header and channel data.
// 
// Used to construct a file for writing.
//

PyPart::PyPart(const py::dict& header, const py::dict& channels, const std::string& name)
    : header(header), channels(channels), part_index(0)
{
    if (name != "")
        header[py::str("name")] = py::str(name);
    
    for (auto a : header)
    {
        if (!py::isinstance<py::str>(a.first))
            throw std::invalid_argument("header key must be string (attribute name)");
        
        // TODO: confirm it's a valid attribute value
        py::object second = py::cast<py::object>(a.second);
    }
    
    //
    // Validate that all channel dict keys are strings, and initialize the
    // channel name field.
    //
    
    for (auto c : channels)
    {
        if (!py::isinstance<py::str>(c.first))
            throw std::invalid_argument("channels key must be string (channel name)");

        //
        // Accept a py::array as the py::dict value, but replace it with a PyChannel object.
        //
        
        if (py::isinstance<py::array>(c.second))
        {
            std::string channel_name = py::str(c.first);
            py::array a = c.second.cast<py::array>();
            channels[channel_name.c_str()] = PyChannel(channel_name.c_str(), a);
        }
        else if (py::isinstance<PyChannel>(c.second))
        {
            c.second.cast<PyChannel&>().name = py::str(c.first);
        }
        else
            throw std::invalid_argument("Channel value must be a Channel() object or a numpy pixel array");
    }

    auto s = shape();

    if (!header.contains("dataWindow"))
    {
        auto min = make_v2<int>(V2i(0, 0));
        auto max = make_v2<int>(V2i(s[1]-1,s[0]-1));
        header["dataWindow"] =  py::make_tuple(min, max);
    }

    if (!header.contains("displayWindow"))
    {
        auto min = make_v2<int>(V2i(0, 0));
        auto max = make_v2<int>(V2i(s[1]-1,s[0]-1));
        header["displayWindow"] = py::make_tuple(min, max);
    }
}

void
PyChannel::validatePixelArray()
{
    if (pixels.ndim() < 2 ||  pixels.ndim() > 3)
        throw std::invalid_argument("invalid pixel array: must be 2D or 3D numpy array");

    if (pixels.dtype().kind() == 'O')
    {
        auto height = pixels.shape(0);
        auto width = pixels.shape(1);

        auto objects = cContiguousArray(pixels);
        auto pixel_objects = static_cast<const py::object*>(objects.data());

        for (decltype(height) y=0; y<height; y++)
            for (decltype(width) x=0; x<width; x++)
            {
                auto i = y * width + x;
                if (!(py::isinstance<py::array_t<uint32_t>>(pixel_objects[i]) || 
                      py::isinstance<py::array_t<half>>(pixel_objects[i]) ||
                      py::isinstance<py::array_t<float>>(pixel_objects[i]) ||
                      pixel_objects[i].is(py::none())))
                {
                    std::stringstream err;
                    if (py::isinstance<py::array>(pixel_objects[i]))
                        err << "invalid deep pixel array: entry at " << y << "," << x << " is array of unsupported type '" << py::str(pixel_objects[i].cast<py::array>().dtype()) << "'";
                    else
                        err << "invalid deep pixel array: entry at " << y << "," << x << " is of unsupported type '" << py::str(pixel_objects[i].attr("__class__").attr("__name__")) << "'";
                    throw std::invalid_argument(err.str());
                }
            }
    }
    else
    {
        if (!(py::isinstance<py::array_t<uint32_t>>(pixels) ||
              py::isinstance<py::array_t<half>>(pixels) ||
              py::isinstance<py::array_t<float>>(pixels)))
        {
            std::stringstream err;
            err << "invalid pixel array: unsupported type " << py::str(pixels.attr("__class__").attr("__name__"));
            throw std::invalid_argument(err.str());
        }
    }
}
        
V2i
PyPart::shape() const
{
    V2i S(0, 0);
        
    std::string channel_name; // first channel name

    for (auto c : channels)
    {
        auto C = py::cast<PyChannel&>(c.second);

        if (C.pixels.ndim() < 2 ||  C.pixels.ndim() > 3)
            throw std::invalid_argument("error: channel must have a 2D or 3D array");

        V2i c_S(C.pixels.shape(0), C.pixels.shape(1));
            
        if (S == V2i(0, 0))
        {
            S = c_S;
            channel_name = C.name;
        }
        
        if (S != c_S)
        {
            std::stringstream s;
            s << "channel shapes differ: " << channel_name
              << "=" << S
              << ", " << C.name
              << "=" << c_S;
            throw std::invalid_argument(s.str());
        }
    }                

    return S;
}

size_t
PyPart::width() const
{
    return shape()[1];
}

size_t
PyPart::height() const
{
    return shape()[0];
}

std::string
PyPart::name() const
{
    if (header.contains("name"))
        return py::str(header["name"]);
    return "";
}

Compression
PyPart::compression() const
{
    if (header.contains("compression"))
        return header["compression"].cast<Compression>();
    return ZIP_COMPRESSION;
}

exr_storage_t
PyPart::type() const
{
    if (header.contains("type"))
        return header[py::str("type")].cast<exr_storage_t>();
    return EXR_STORAGE_SCANLINE;
}

std::string
PyPart::typeString() const
{
    switch (type())
    {
      case EXR_STORAGE_SCANLINE:
          return SCANLINEIMAGE;
      case EXR_STORAGE_TILED:
          return TILEDIMAGE;
      case EXR_STORAGE_DEEP_SCANLINE:
          return DEEPSCANLINE;
      case EXR_STORAGE_DEEP_TILED:
          return DEEPTILE;
      default:
          throw std::runtime_error("invalid type");
    }       
    return SCANLINEIMAGE;
}

PixelType
PyChannel::pixelType() const
{
    auto buf = py::array::ensure(pixels);
    if (buf)
    {
        if (py::isinstance<py::array_t<uint32_t>>(buf))
            return UINT;
        if (py::isinstance<py::array_t<half>>(buf))
            return HALF;      
        if (py::isinstance<py::array_t<float>>(buf))
            return FLOAT;

        if (py::isinstance<py::dtype>(pixels.dtype())) 
        {
            auto height = pixels.shape(0);
            auto width = pixels.shape(1);

            auto object_array = pixels.unchecked<py::object,2>();

            for (decltype(height) y=0; y<height; y++)
                for (decltype(width) x=0; x<width; x++)
                    if (auto object = object_array.data(y,x))
                    {
                        if (py::isinstance<py::array_t<uint32_t>>(*object))
                            return UINT;
                        if (py::isinstance<py::array_t<half>>(*object))
                            return HALF;      
                        if (py::isinstance<py::array_t<float>>(*object))
                            return FLOAT;
                    }
        }
    }

    return NUM_PIXELTYPES;
}

template <class T>
std::string
repr(const T& v)
{
    std::stringstream s;
    s << v;
    return s.str();
}
} // namespace

OPENEXR_IMF_INTERNAL_NAMESPACE_HEADER_ENTER
inline bool
operator==(const Imf::OpaqueAttribute& a,const Imf::OpaqueAttribute& b)
{
 return(string(a.typeName()) == string(b.typeName()) && a.dataSize()==b.dataSize()
		&& (a.dataSize()==0 || memcmp(&a.data()[0],&b.data()[0],a.dataSize())==0));
}
OPENEXR_IMF_INTERNAL_NAMESPACE_HEADER_EXIT

namespace
{
    // Python iteration glue: C++ uses separate begin/end ConstIterators, not operator*.
    struct ChannelGroupIterator
    {
        const IDManifest::ChannelGroupManifest* group;
        IDManifest::ChannelGroupManifest::ConstIterator cur, end;

        ChannelGroupIterator (const IDManifest::ChannelGroupManifest& g)
            : group (&g), cur (g.begin ()), end (g.end ())
        {}
    };

    // Build a temporary Header from a header attribute dict, e.g. as
    // returned by File.header(), for functions like checkColorMetadata()
    // that only examine attributes and don't need a full part.
    Header
    headerFromDict (const py::dict& d)
    {
        Header header;
        for (auto item : d)
        {
            auto name = py::str (item.first);
            py::object value = py::cast<py::object> (item.second);
            PyFile::insertAttribute (header, name, value);
        }
        return header;
    }

}

PYBIND11_MODULE(_OpenEXR, m)
{
    using namespace py::literals;
    using ConstIterator = IDManifest::ChannelGroupManifest::ConstIterator; 
    using Iterator = IDManifest::ChannelGroupManifest::Iterator;

    m.doc() = "Read and write EXR high-dynamic range image files";
    
    m.attr("__version__") = OPENEXR_VERSION_STRING;
    m.attr("OPENEXR_VERSION") = OPENEXR_VERSION_STRING;

    m.def(
        "set_global_thread_count",
        &setGlobalThreadCount,
        py::arg("count"),
        "Set the number of worker threads in OpenEXR's **process-wide** "
        "thread pool used for parallel I/O and compression/decompression.\n\n"
        "``count`` may be any non-negative integer; ``0`` selects single-threaded "
        "operation. For parallel decode when opening files "
        "with ``num_threads`` > 1, the global pool must typically be non-zero. "
        "This setting is shared by all OpenEXR I/O in the process. "
        "Call this once at startup before reading/writing large images.\n\n");

    m.def(
        "global_thread_count",
        &globalThreadCount,
        "Return the current number of worker threads in OpenEXR's global pool.\n\n");

    m.def(
        "setMaxImageSize",
        &Header::setMaxImageSize,
        py::arg("max_width"),
        py::arg("max_height"),
        "Set the maximum allowed image width and height for subsequent OpenEXR reads "
        "and writes in this process.\n\n"
        "Pass ``0`` for either dimension to mean no limit for that dimension. "
        "Maps to ``Imf::Header::setMaxImageSize()``.\n\n");

    m.def(
        "getMaxImageSize",
        [](){
            int w = 0;
            int h = 0;
            Header::getMaxImageSize (w, h);
            return py::make_tuple (w, h);
        },
        "Return ``(max_width, max_height)`` for the current image dimension limits.\n\n"
        "Maps to ``Imf::Header::getMaxImageSize()``.\n\n");

    m.def(
        "setMaxTileSize",
        &Header::setMaxTileSize,
        py::arg("max_width"),
        py::arg("max_height"),
        "Set the maximum allowed tile width and height for subsequent OpenEXR reads "
        "and writes in this process.\n\n"
        "Pass ``0`` for either dimension to mean no limit for that dimension. "
        "Maps to ``Imf::Header::setMaxTileSize()``.\n\n");

    m.def(
        "getMaxTileSize",
        [](){
            int w = 0;
            int h = 0;
            Header::getMaxTileSize (w, h);
            return py::make_tuple (w, h);
        },
        "Return ``(max_width, max_height)`` for the current tile dimension limits.\n\n"
        "Maps to ``Imf::Header::getMaxTileSize()``.\n\n");

    m.def(
        "colorInteropIDToChromaticities",
        [](const std::string& id) -> py::object {
            Chromaticities c;
            if (!colorInteropIDToChromaticities (id, c))
                return py::none();
            return py::make_tuple(c.red.x, c.red.y,
                                  c.green.x, c.green.y,
                                  c.blue.x, c.blue.y,
                                  c.white.x, c.white.y);
        },
        py::arg("id"),
        "Return the chromaticities for a color interop ID, in the same 8-tuple "
        "form as the ``chromaticities`` header attribute: ``(red.x, red.y, "
        "green.x, green.y, blue.x, blue.y, white.x, white.y)``.\n\n"
        "Only the six IDs that denote linear, scene-referred RGB color spaces "
        "have a defined mapping: ``lin_rec709_scene``, ``lin_ap0_scene``, "
        "``lin_ap1_scene``, ``lin_p3d65_scene``, ``lin_rec2020_scene`` and "
        "``lin_adobergb_scene``. Returns ``None`` for any other value, "
        "including ``unknown`` and ``data``.\n\n"
        "Note that the Color Interop Forum recommends against setting the "
        "``chromaticities`` attribute when setting ``colorInteropID``, other "
        "than for ST 2065-4 compliance. This is intended for feeding legacy "
        "consumers that understand only chromaticities.\n\n"
        "Maps to ``Imf::colorInteropIDToChromaticities()``.\n\n");

    m.def(
        "chromaticitiesToColorInteropID",
        [](const py::object& chromaticities, float tolerance) -> py::object {
            Chromaticities c;
            if (!objectToChromaticities (chromaticities, c))
            {
                std::stringstream err;
                err << "invalid chromaticities: expected a tuple of 8 floats, got "
                    << py::str(chromaticities);
                throw std::invalid_argument(err.str());
            }

            std::string id;
            if (!chromaticitiesToColorInteropID (c, id, tolerance))
                return py::none();
            return py::cast(id);
        },
        py::arg("chromaticities"),
        py::arg("tolerance") = 0.001f,
        "Return the color interop ID for a set of chromaticities, given in the "
        "same 8-tuple form as the ``chromaticities`` header attribute: "
        "``(red.x, red.y, green.x, green.y, blue.x, blue.y, white.x, "
        "white.y)``.\n\n"
        "The chromaticities are matched against the six IDs that denote "
        "linear, scene-referred RGB color spaces, comparing all four "
        "coordinates within ``tolerance`` in x and y. Returns ``None`` if none "
        "of them match. The six are mutually distinct by at least 0.005, so a "
        "``tolerance`` above roughly 0.0025 may match more than one, in which "
        "case the first is returned.\n\n"
        "Maps to ``Imf::chromaticitiesToColorInteropID()``.\n\n");

    m.def(
        "checkColorMetadata",
        [](const py::dict& header, const py::object& first_part_header) -> unsigned int {
            Header h = headerFromDict (header);

            if (first_part_header.is_none())
                return checkColorMetadata (h);

            Header h0 = headerFromDict (first_part_header.cast<py::dict>());
            return checkColorMetadata (h, h0);
        },
        py::arg("header"),
        py::arg("first_part_header") = py::none(),
        "Check a header's ``colorInteropID``, ``chromaticities``, "
        "``whiteLuminance``, ``adoptedNeutral`` and "
        "``acesImageContainerFlag`` attributes for combinations that leave "
        "the part's color space ambiguous or self-contradictory.\n\n"
        "``header`` is a header attribute dict, as returned by "
        "``File.header()``. Pass the first part's header dict as "
        "``first_part_header`` when checking a part after the first in a "
        "multipart file; this additionally checks the shared attribute "
        "rules and may report "
        "``ColorMetadataWarning.INTEROP_ID_NOT_SHARED``.\n\n"
        "Returns zero or more ``ColorMetadataWarning`` flags OR'd "
        "together, or ``ColorMetadataWarning.OK`` if nothing was found. A "
        "header with neither ``colorInteropID`` nor "
        "``acesImageContainerFlag`` makes no claim about its color space, "
        "and so never produces a warning.\n\n"
        "None of these make a file malformed or unsafe to read, which is "
        "why this is separate from file validation: they are warnings "
        "about the meaning of the metadata, not errors.\n\n"
        "Maps to ``Imf::checkColorMetadata()``.\n\n");

    m.def(
        "colorMetadataWarningToString",
        [](unsigned int warning) {
            return colorMetadataWarningToString (
                static_cast<ColorMetadataWarning> (warning));
        },
        py::arg("warning"),
        "Return a human-readable description of a single "
        "``ColorMetadataWarning`` flag returned by ``checkColorMetadata()``. "
        "Describes one flag, so callers reporting a set of warnings should "
        "test each flag in turn rather than passing the combined value.\n\n"
        "Maps to ``Imf::colorMetadataWarningToString()``.\n\n");

    //
    // Add symbols from the legacy implementation of the bindings for
    // backwards compatibility
    //
    
    init_OpenEXR_old(m.ptr());

    //
    // Enums
    //
    
    py::enum_<LevelRoundingMode>(m, "LevelRoundingMode", "Rounding mode for tiled images")
        .value("ROUND_UP", ROUND_UP)
        .value("ROUND_DOWN", ROUND_DOWN)
        .value("NUM_ROUNDING_MODES", NUM_ROUNDINGMODES)
        .export_values();

    py::enum_<LevelMode>(m, "LevelMode", "Level mode for tiled images")
        .value("ONE_LEVEL", ONE_LEVEL)
        .value("MIPMAP_LEVELS", MIPMAP_LEVELS)
        .value("RIPMAP_LEVELS", RIPMAP_LEVELS)
        .value("NUM_LEVEL_MODES", NUM_LEVELMODES)
        .export_values();

    py::enum_<LineOrder>(m, "LineOrder", "Line order for scanline images")
        .value("INCREASING_Y", INCREASING_Y)
        .value("DECREASING_Y", DECREASING_Y)
        .value("RANDOM_Y", RANDOM_Y)
        .value("NUM_LINE_ORDERS", NUM_LINEORDERS)
        .export_values();

    py::enum_<PixelType>(m, "PixelType", "Data type for pixel arrays")
        .value("UINT", UINT, "32-bit integer")
        .value("HALF", HALF)
        .value("FLOAT", FLOAT)
        .value("NUM_PIXELTYPES", NUM_PIXELTYPES)
        .export_values();

    py::enum_<Compression>(m, "Compression", "Compression method")
        .value("NO_COMPRESSION", NO_COMPRESSION)
        .value("RLE_COMPRESSION", RLE_COMPRESSION)
        .value("ZIPS_COMPRESSION", ZIPS_COMPRESSION)
        .value("ZIP_COMPRESSION", ZIP_COMPRESSION)
        .value("PIZ_COMPRESSION", PIZ_COMPRESSION)
        .value("PXR24_COMPRESSION", PXR24_COMPRESSION)
        .value("B44_COMPRESSION", B44_COMPRESSION)
        .value("B44A_COMPRESSION", B44A_COMPRESSION)
        .value("DWAA_COMPRESSION", DWAA_COMPRESSION)
        .value("DWAB_COMPRESSION", DWAB_COMPRESSION)
        .value("HTJ2K256_COMPRESSION", HTJ2K256_COMPRESSION)
        .value("HTJ2K32_COMPRESSION", HTJ2K32_COMPRESSION)
        .value("LJ2K_COMPRESSION", LJ2K_COMPRESSION)
        .value("ZSTD_COMPRESSION", ZSTD_COMPRESSION)
        .value("NUM_COMPRESSION_METHODS", NUM_COMPRESSION_METHODS)
        .export_values();
    
    py::enum_<Envmap>(m, "Envmap", "Environment map type")
        .value("ENVMAP_LATLONG", ENVMAP_LATLONG)
        .value("ENVMAP_CUBE", ENVMAP_CUBE)    
        .value("NUM_ENVMAPTYPES", NUM_ENVMAPTYPES)
        .export_values();

    py::enum_<DeepImageState>(m, "DeepImageState", "How orderly the samples of a deep image are")
        .value("DIS_MESSY", DIS_MESSY)
        .value("DIS_SORTED", DIS_SORTED)
        .value("DIS_NON_OVERLAPPING", DIS_NON_OVERLAPPING)
        .value("DIS_TIDY", DIS_TIDY)
        .value("DIS_NUMSTATES", DIS_NUMSTATES)
        .export_values();

    py::enum_<exr_storage_t>(m, "Storage", "Image storage format")
        .value("scanlineimage", EXR_STORAGE_SCANLINE)
        .value("tiledimage", EXR_STORAGE_TILED)
        .value("deepscanline", EXR_STORAGE_DEEP_SCANLINE)
        .value("deeptile", EXR_STORAGE_DEEP_TILED)
        .value("NUM_STORAGE_TYPES", EXR_STORAGE_LAST_TYPE)
        .export_values();

    py::enum_<ColorMetadataWarning>(m, "ColorMetadataWarning", py::arithmetic(),
        "Individual color-metadata inconsistencies reported by "
        "checkColorMetadata(); flags are OR'd together in its return value")
        .value("OK", COLOR_METADATA_OK)
        .value("EMPTY_INTEROP_ID", COLOR_METADATA_EMPTY_INTEROP_ID)
        .value("CHROMATICITIES_DIFFER", COLOR_METADATA_CHROMATICITIES_DIFFER)
        .value("DATA_HAS_CHROMATICITIES", COLOR_METADATA_DATA_HAS_CHROMATICITIES)
        .value("DATA_HAS_WHITE_LUMINANCE", COLOR_METADATA_DATA_HAS_WHITE_LUMINANCE)
        .value("DATA_HAS_ADOPTED_NEUTRAL", COLOR_METADATA_DATA_HAS_ADOPTED_NEUTRAL)
        .value("INTEROP_ID_NOT_SHARED", COLOR_METADATA_INTEROP_ID_NOT_SHARED)
        .value("ACES_FLAG_NOT_ONE", COLOR_METADATA_ACES_FLAG_NOT_ONE)
        .value("ACES_FLAG_INTEROP_ID_NOT_AP0", COLOR_METADATA_ACES_FLAG_INTEROP_ID_NOT_AP0)
        .value("ACES_FLAG_NO_CHROMATICITIES", COLOR_METADATA_ACES_FLAG_NO_CHROMATICITIES)
        .value("ACES_FLAG_CHROMATICITIES_NOT_AP0", COLOR_METADATA_ACES_FLAG_CHROMATICITIES_NOT_AP0)
        .export_values();

    //
    // Classes for attribute types
    //
    
    py::class_<BytesAttribute>(m, "Bytes")
        .def(py::init([](py::bytes data, std::string type_hint) {
            std::string_view data_view(data);

            return std::make_unique<Imf::BytesAttribute>(
                data_view.size(),
                reinterpret_cast<const unsigned char*>(data_view.data()),
                type_hint
            );
        }), py::arg("data"), py::arg("type_hint") = "")
        .def_property("data",
            [](const BytesAttribute& self) {
            const auto& data = self.data();
            const auto& size = self.size();
            const char* ptr = (size == 0) ?
                nullptr : reinterpret_cast<const char*>(&data[0]);
            return py::bytes(ptr, size);
            },
            [](BytesAttribute& self, py::bytes value) {
                std::string_view new_data(value);
                self.setData(
                    reinterpret_cast<const unsigned char*>(new_data.data()),
                    new_data.size()
                );
            })
        .def_readwrite("type_hint", &BytesAttribute::typeHint)
        .def(py::self == py::self)
        .def("__repr__", [](const BytesAttribute& self) {
            return (
                "<Bytes data=b'...' ("
                + std::to_string(self.size()) + " bytes), "
                + "type_hint='" + self.typeHint + "'>");
        });
 
    py::class_<OpaqueAttribute>(m, "OpaqueAttribute")
        .def(py::init([](py::bytes data, std::string typeName) {
            std::string_view data_view(data);

            return std::make_unique<Imf::OpaqueAttribute>(
	        typeName.c_str(),
                data_view.size(),
                reinterpret_cast<const unsigned char*>(data_view.data())
            );
        }), py::arg("data"), py::arg("typeName") = "")
        .def_property_readonly("data",
            [](const OpaqueAttribute& self) {
            const auto& data = self.data();
            const auto& size = self.dataSize();
            const char* ptr = (size == 0) ?
                nullptr : reinterpret_cast<const char*>(&data[0]);
            return py::bytes(ptr, size);
            })
        .def_property_readonly("typeName",
	    [](const OpaqueAttribute& self) {
   	    return self.typeName();
	     })
        .def(py::self == py::self)
        .def("__repr__", [](const OpaqueAttribute& self) {
            return (
                "<OpaqueAttribute type="+string(self.typeName())+", data=b'...' ("
                + std::to_string(self.dataSize()) + " bytes)>");
        });


    py::class_<TileDescription>(m, "TileDescription", "Tile description for tiled images")
        .def(py::init())
        .def("__repr__", [](TileDescription& v) { return repr(v); })
        .def(py::self == py::self)
        .def_readwrite("xSize", &TileDescription::xSize)
        .def_readwrite("ySize", &TileDescription::ySize)
        .def_readwrite("mode", &TileDescription::mode)
        .def_readwrite("roundingMode", &TileDescription::roundingMode)
        ;       

    py::class_<Rational>(m, "Rational", "A number expressed as a ratio, n/d")
        .def(py::init())
        .def(py::init<int,unsigned int>())
        .def("__repr__", [](const Rational& v) { return repr(v); })
        .def(py::self == py::self)
        .def_readwrite("n", &Rational::n)
        .def_readwrite("d", &Rational::d)
        ;
    
    py::class_<KeyCode>(m, "KeyCode", "Motion picture film characteristics")
        .def(py::init())
        .def(py::init<int,int,int,int,int,int,int>())
        .def(py::self == py::self)
        .def("__repr__", [](const KeyCode& v) { return repr(v); })
        .def_property("filmMfcCode", &KeyCode::filmMfcCode, &KeyCode::setFilmMfcCode)
        .def_property("filmType", &KeyCode::filmType, &KeyCode::setFilmType)
        .def_property("prefix", &KeyCode::prefix, &KeyCode::setPrefix)
        .def_property("count", &KeyCode::count, &KeyCode::setCount)
        .def_property("perfOffset", &KeyCode::perfOffset, &KeyCode::setPerfOffset)
        .def_property("perfsPerFrame", &KeyCode::perfsPerFrame, &KeyCode::setPerfsPerFrame) 
        .def_property("perfsPerCount", &KeyCode::perfsPerCount, &KeyCode::setPerfsPerCount)
        ; 

    py::class_<TimeCode> timeCode(m, "TimeCode", "Time and control code");

    // Register the nested enum before the methods that take it, so
    // their signatures name TimeCode.Packing rather than the C++ type.
    py::enum_<TimeCode::Packing>(timeCode, "Packing", "Bit packing variant for timeAndFlags()")
        .value("TV60_PACKING", TimeCode::TV60_PACKING)
        .value("TV50_PACKING", TimeCode::TV50_PACKING)
        .value("FILM24_PACKING", TimeCode::FILM24_PACKING)
        .export_values();

    timeCode
        .def(py::init())
        .def(py::init<int,int,int,int,int,int,int,int,int,int,int,int,int,int,int,int,int,int>())
        .def("__repr__", [](const TimeCode& v) { return repr(v); })
        .def(py::self == py::self)
        .def_property("hours", &TimeCode::hours, &TimeCode::setHours)
        .def_property("minutes", &TimeCode::minutes, &TimeCode::setMinutes)
        .def_property("seconds", &TimeCode::seconds, &TimeCode::setSeconds)
        .def_property("frame", &TimeCode::frame, &TimeCode::setFrame)
        .def_property("dropFrame", &TimeCode::dropFrame, &TimeCode::setDropFrame)
        .def_property("colorFrame", &TimeCode::colorFrame, &TimeCode::setColorFrame)
        .def_property("fieldPhase", &TimeCode::fieldPhase, &TimeCode::setFieldPhase)
        .def_property("bgf0", &TimeCode::bgf0, &TimeCode::setBgf0)
        .def_property("bgf1", &TimeCode::bgf1, &TimeCode::setBgf1)
        .def_property("bgf2", &TimeCode::bgf2, &TimeCode::setBgf2)
        .def("binaryGroup", &TimeCode::binaryGroup, py::arg("group"))
        .def("setBinaryGroup", &TimeCode::setBinaryGroup,
             py::arg("group"), py::arg("value"))
        .def_property("userData", &TimeCode::userData, &TimeCode::setUserData)
        .def("timeAndFlags", &TimeCode::timeAndFlags,
             py::arg_v("packing", TimeCode::TV60_PACKING, "TimeCode.Packing.TV60_PACKING"))
        .def("setTimeAndFlags", &TimeCode::setTimeAndFlags,
             py::arg("value"), py::arg_v("packing", TimeCode::TV60_PACKING, "TimeCode.Packing.TV60_PACKING"))
        ;

    py::class_<PreviewRgba>(m, "PreviewRgba", "Pixel type for the preview image")
        .def(py::init())
        .def(py::init<unsigned char,unsigned char,unsigned char,unsigned char>())
        .def(py::self == py::self)
        .def_readwrite("r", &PreviewRgba::r)
        .def_readwrite("g", &PreviewRgba::g)
        .def_readwrite("b", &PreviewRgba::b)
        .def_readwrite("a", &PreviewRgba::a)
        ;
    
    PYBIND11_NUMPY_DTYPE(PreviewRgba, r, g, b, a);
    
    py::class_<PyPreviewImage>(m, "PreviewImage", "Thumbnail version of the image")
        .def(py::init())
        .def(py::init<int,int>())
        .def(py::init<py::array_t<PreviewRgba>>())
        .def("__repr__", [](const PyPreviewImage& v) { return repr(v); })
        .def(py::self == py::self)
        .def_readwrite("pixels", &PyPreviewImage::pixels)
        ;
    
    py::class_<ConstIterator>(m, "ChannelGroupManifestEntry")
        .def("id", &ConstIterator::id, py::return_value_policy::copy)
        .def("text", &ConstIterator::text, py::return_value_policy::copy);

    py::class_<ChannelGroupIterator> (m, "ChannelGroupIterator", py::module_local ())
        .def ("__iter__",
              [] (ChannelGroupIterator& self) -> ChannelGroupIterator& { return self; })
        .def ("__next__",
              [] (ChannelGroupIterator& self) -> ConstIterator {
                  if (self.cur == self.end)
                    throw py::stop_iteration ();
                  ConstIterator out = self.cur; 
                  ++self.cur; 
                  return out;
              });

    py::enum_<IDManifest::IdLifetime> (m, "IdLifetime")
        .value ("LIFETIME_FRAME", IDManifest::LIFETIME_FRAME)
        .value ("LIFETIME_SHOT", IDManifest::LIFETIME_SHOT)
        .value ("LIFETIME_STABLE", IDManifest::LIFETIME_STABLE)
        .export_values ();

    m.attr ("ID_MANIFEST_NOTHASHED")     = IDManifest::NOTHASHED;
    m.attr ("ID_MANIFEST_ID_SCHEME")     = IDManifest::ID_SCHEME;
    m.attr ("ID_MANIFEST_ID2_SCHEME")    = IDManifest::ID2_SCHEME;
    m.attr ("ID_MANIFEST_MURMURHASH3_32") = IDManifest::MURMURHASH3_32;
    m.attr ("ID_MANIFEST_MURMURHASH3_64") = IDManifest::MURMURHASH3_64;

    py::class_<Iterator> (m, "ChannelGroupManifestEntryIterator", py::module_local ())
        .def ("id", &Iterator::id, py::return_value_policy::copy)
        .def ("text", &Iterator::text, py::return_value_policy::copy);

    py::class_<IDManifest::ChannelGroupManifest> (
        m, "ChannelGroupManifest", "Channel group manifest for the image")
        .def (py::init ())
        .def ("getHashScheme", &IDManifest::ChannelGroupManifest::getHashScheme)
        .def (
            "getChannels",
            [] (const IDManifest::ChannelGroupManifest& g) {
                return g.getChannels ();
            })
        .def ("getEncodingScheme", &IDManifest::ChannelGroupManifest::getEncodingScheme)
        .def ("getComponents", &IDManifest::ChannelGroupManifest::getComponents)
        .def ("getLifetime", &IDManifest::ChannelGroupManifest::getLifetime)
        .def ("setHashScheme", &IDManifest::ChannelGroupManifest::setHashScheme)
        .def ("setEncodingScheme", &IDManifest::ChannelGroupManifest::setEncodingScheme)
        .def ("setComponents", &IDManifest::ChannelGroupManifest::setComponents)
        .def ("setComponent", &IDManifest::ChannelGroupManifest::setComponent)
        .def ("setChannel", &IDManifest::ChannelGroupManifest::setChannel)
        .def (
            "setChannels",
            [] (IDManifest::ChannelGroupManifest& g, py::iterable channels) {
                std::set<std::string> s;
                for (const py::handle item : channels)
                    s.insert (item.cast<std::string> ());
                g.setChannels (s);
            })
        .def (
            "setLifetime",
            py::overload_cast<const IDManifest::IdLifetime&> (
                &IDManifest::ChannelGroupManifest::setLifetime))
        .def (
            "setLifetime",
            [] (IDManifest::ChannelGroupManifest& g, int lifetime) {
                if (lifetime < 0 || lifetime > 2)
                    throw std::invalid_argument (
                        "lifetime must be 0 (frame), 1 (shot), or 2 (stable)");
                g.setLifetime (static_cast<IDManifest::IdLifetime> (lifetime));
            })
        .def (
            "insert",
            py::overload_cast<const std::string&> (
                &IDManifest::ChannelGroupManifest::insert))
        .def (
            "insert",
            py::overload_cast<const std::vector<std::string>&> (
                &IDManifest::ChannelGroupManifest::insert))
        .def (
            "insert",
            py::overload_cast<uint64_t, const std::string&> (
                &IDManifest::ChannelGroupManifest::insert))
        .def (
            "insert",
            py::overload_cast<uint64_t, const std::vector<std::string>&> (
                &IDManifest::ChannelGroupManifest::insert))
        .def (
            "find",
            py::overload_cast<uint64_t> (
                &IDManifest::ChannelGroupManifest::find))
        .def ("erase", &IDManifest::ChannelGroupManifest::erase)
        .def ("size", &IDManifest::ChannelGroupManifest::size)
        .def (
            "__lshift__",
            [] (IDManifest::ChannelGroupManifest& g, uint64_t id)
                -> IDManifest::ChannelGroupManifest& {
                g << id;
                return g;
            },
            py::return_value_policy::reference_internal)
        .def (
            "__lshift__",
            [] (IDManifest::ChannelGroupManifest& g, const std::string& text)
                -> IDManifest::ChannelGroupManifest& {
                g << text;
                return g;
            },
            py::return_value_policy::reference_internal)
        .def (
            "__iter__",
            [] (const IDManifest::ChannelGroupManifest& g) {
                return ChannelGroupIterator (g);
            },
            py::keep_alive<0, 1> ());

    py::class_<IDManifest> (m, "IDManifest", "ID manifest for the image")
        .def (py::init<> ())
        .def ("size", &IDManifest::size)
        .def (
            "__getitem__",
            [] (IDManifest& self, size_t index)
                -> IDManifest::ChannelGroupManifest& { return self[index]; },
            py::return_value_policy::reference_internal)
        .def (
            "add",
            [] (IDManifest& m, const IDManifest::ChannelGroupManifest& cgm)
                -> IDManifest::ChannelGroupManifest& { return m.add (cgm); },
            py::return_value_policy::reference_internal)
        .def (
            "add",
            [] (IDManifest& m, const std::set<std::string>& group)
                -> IDManifest::ChannelGroupManifest& { return m.add (group); },
            py::return_value_policy::reference_internal)
        .def (
            "add",
            [] (IDManifest& m, const std::string& ch)
                -> IDManifest::ChannelGroupManifest& { return m.add (ch); },
            py::return_value_policy::reference_internal)
        .def ("find", &IDManifest::find)
        .def ("merge", &IDManifest::merge);
    //
    // The File API: Channel, Part, and File
    //
    
    py::class_<PyChannel>(m, "Channel", "The class object representing a channel in an EXR image file.\n"
                                        "Example\n"
                                        "-------  \n"
                                        ">>> import OpenEXR\n"
                                        ">>> f = OpenEXR.File(\"image.exr\")\n"
                                        ">>> f.channels()['A']\n"
                                        "Channel(\"A\", xSampling=1, ySampling=1)")
        .def(py::init(),
             "Construct an empty Channel object.")
        .def(py::init<int,int,bool>(),
             py::arg("xSampling"),
             py::arg("ySampling"),
             py::arg("pLinear")=false,
             "Construct Channel object with the given parameters.\n"
             "\n"
             "Parameters:\n"
             "    int : xSampling\n"
             "        The x subsampling value\n"
             "    int : ySampling\n"
             "        The y subsampling value\n"
             "    int : pLinear\n"
             "        The pLinear value")
        .def(py::init<py::array>(),
             py::arg("pixels"),
             "Construct Channel object with the given pixel array\n"
             "\n"
             "Parameters:\n"
             "    np.array : pixels\n"
             "        The numpy array of pixels. Supported types are uin32, float16, float32")
        .def(py::init<py::array,int,int,bool>(),
             py::arg("pixels"),
             py::arg("xSampling"),
             py::arg("ySampling"),
             py::arg("pLinear")=false,
             "Construct Channel object with the given parameters.\n"
             "\n"
             "Parameters:\n"
             "-----------\n"
             "np.array : pixels\n"
             "    The numpy array of pixels. Supported types are uin32, float16, float32\n"
             "int : xSampling\n"
             "    The x subsampling value\n"
             "int : ySampling\n"
             "    The y subsampling value\n"
             "int : pLinear\n"
             "    The pLinear value")
        .def(py::init<const char*>(),
             py::arg("name"),
             "Construct Channel object with the given name.\n"
             "\n"
             "Parameters:\n"
             "-----------\n"
             "str : name\n"
             "    The name of the channel.")
        .def(py::init<const char*,int,int,bool>(),
             py::arg("name"),
             py::arg("xSampling"),
             py::arg("ySampling"),
             py::arg("pLinear")=false,
             "Construct Channel object with the given parameters.\n"
             "\n"
             "Parameters:\n"
             "-----------\n"
             "str : name\n"
             "    The name of the channel.\n"
             "int : xSampling\n"
             "    The x subsampling value\n"
             "int : ySampling\n"
             "    The y subsampling value\n"
             "int : pLinear\n"
             "    The pLinear value")
        .def(py::init<const char*,py::array>(),
             py::arg("name"),
             py::arg("pixels"),
             "Construct Channel object with the given parameters.\n"
             "\n"
             "Parameters:\n"
             "-----------\n"
             "str : name\n"
             "    The name of the channel.\n"
             "np.array : pixels\n"
             "    The numpy array of pixels. Supported types are uin32, float16, float32")
        .def(py::init<const char*,py::array,int,int,bool>(),
             py::arg("name"),
             py::arg("pixels"),
             py::arg("xSampling"),
             py::arg("ySampling"),
             py::arg("pLinear")=false,
             "Construct Channel object with the given parameters.\n"
             "\n"
             "Parameters:\n"
             "-----------\n"
             "str : name\n"
             "    The name of the channel.\n"
             "np.array : pixels\n"
             "    The numpy array of pixels. Supported types are uin32, float16, float32\n"
             "int : xSampling\n"
             "    The x subsampling value\n"
             "int : ySampling\n"
             "    The y subsampling value\n"
             "int : pLinear\n"
             "    The pLinear value")
        .def("__repr__", [](const PyChannel& c) { return repr(c); })
        .def_readwrite("name", &PyChannel::name,
             "str : The channel name.")
        .def("type", &PyChannel::pixelType,
             "OpenEXR.PixelType : The pixel type (UINT, HALF, FLOAT)")
        .def_readwrite("xSampling", &PyChannel::xSampling,
             "int : The x subsampling value")
        .def_readwrite("ySampling", &PyChannel::ySampling,
             "int : The y subsampling value")
        .def_readwrite("pLinear", &PyChannel::pLinear,
             "bool : The pLinear value, used for DWA compression.")
        .def_readwrite("pixels", &PyChannel::pixels,
             "np.array : The channel pixel array.")
        .def_readonly("channel_index", &PyChannel::channel_index,
             "int : The index of the channel.")
        ;
    
    py::class_<PyPart>(m, "Part", "The class object representing a part in a EXR image file.\n"
                                  "\n"
                                  "Example\n"
                                  "-------  \n"
                                  ">>> import OpenEXR\n"
                                  ">>> Z = np.zeros((200,100), dtype='f')\n"
                                  ">>> P = OpenEXR.Part({}, {\"Z\" : Z })\n"
                                  ">>> f = OpenEXR.File([P])\n"
                                  ">>> f.parts()\n"
                                  "[Part(\"Part0\", Compression.ZIPS_COMPRESSION, width=100, height=200)] ")
        .def(py::init(),
             "Create an empty Part object")
        .def(py::init<py::dict,py::dict,std::string>(),
             py::arg("header"),
             py::arg("channels"),
             py::arg("name")="",
             "Create a Part object from dicts for the header and channels.\n"
             "\n"
             "Parameters\n"
             "----------\n"
             "header : dict\n"
             "    Dict of header metadata, with attribute name as key.\n"
             "channels : list\n"
             "    List of `Channel` objects, which hold pixel numpy arrays.\n"
             "name : str\n"
             "    The name of the part\n"
             "\n"
             "Example\n"
             "-------\n"
             ">>> Z = np.zeros((200,100), dtype='f')\n"
             ">>> P = OpenEXR.Part({}, {\"Z\" : Z }, \"left\")")
        .def("__repr__", [](const PyPart& p) { return repr(p); })
        .def("name", &PyPart::name,
             "str : The part name.")
        .def("type", &PyPart::type,
             "OpenEXR.Storage : The type of the part: scanlineimage, tiledimage, deepscanline, deeptile")
        .def("width", &PyPart::width,
             "int : The width of the image, in pixels.")
        .def("height", &PyPart::height,
             "int : The height of the image, in pixels.")
        .def("compression", &PyPart::compression,
             "OpenEXR.Compression : The compression method:\n"
             "    NO_COMPRESSION\n"
             "    RLE_COMPRESSION\n"
             "    ZIPS_COMPRESSION\n"
             "    ZIP_COMPRESSION\n"
             "    PIZ_COMPRESSION\n"
             "    PXR24_COMPRESSION\n"
             "    B44_COMPRESSION\n"
             "    B44A_COMPRESSION\n"
             "    DWAA_COMPRESSION\n"
             "    DWAB_COMPRESSION\n"
             "    HTJ2K256_COMPRESSION\n"
             "    HTJ2K32_COMPRESSION\n"
             "    LJ2K_COMPRESSION\n"
             "    ZSTD_COMPRESSION")
        .def_readwrite("header", &PyPart::header,
             "dict : The header metadata.")
        .def_readwrite("channels", &PyPart::channels,
             "dict : The channels.")
        .def_readonly("part_index", &PyPart::part_index,
             "int : The index of the part.")
        ;

    py::class_<PyFile>(m, "File", "The class object representing an EXR image file.\n"
                                  "\n"
                                  "This class is the interface for reading and writing image\n"
                                  "header and pixel data.\n"
                                  "\n"
                                  "Example\n"
                                  "-------  \n"
                                  ">>> import OpenEXR\n"
                                  ">>> f = OpenEXR.File(\"image.exr\")\n"
                                  ">>> f.header()[\"comment\"] = \"Hello, image.\"\n"
                                  ">>> f.write(\"out.exr\")")
        .def(py::init<int>(),
             py::arg("num_threads")=-1,
             "Initialize an empy File.\n"
             "\n"
             "Parameters\n"
             "----------\n"
             "    Number of threads for multithreaded I/O and encode/decode of the File.\n"
             "\n"
             )
        .def(py::init<std::string,bool,bool,int>(),
             py::arg("filename"),
             py::arg("separate_channels")=false,
             py::arg("header_only")=false,
             py::arg("num_threads")=-1,
             "Initialize a File by reading the image from the given filename.\n"
             "\n"
             "Parameters\n"
             "----------\n"
             "filename : str\n"
             "    The path to the image file on disk.\n"
             "separate_channels : bool\n"
             "    If True, read each channel into a separate 2D numpy array\n"
             "    if False (default), read pixel data into a single \"RGB\" or \"RGBA\" numpy array of dimension (height,width,3) or (height,width,4);\n"
             "header_only : bool\n"
             "    If True, read only the header metadata, not the image pixel data.\n"
             "num_threads : int\n"
             "    Number of threads for multithreaded I/O and encode/decode of the File.\n"
             "\n"
             "Example\n"
             "-------  \n"
             ">>> f = OpenEXR.File(\"image.exr\", separate_channels=False, header_only=False)")
        //
        // Single-arg py::object (binary stream) matches any Python object, so
        // register list-of-parts BEFORE stream so File([Part, ...]) is not
        // mistaken for File(BytesIO(...)).
        //
        .def(py::init<py::list,int>(),
             py::arg("parts"),
             py::arg("num_threads")=-1,
             "Initialize a File with a list of Part objects.\n"
             "\n"
             "Parameters\n"
             "----------\n"
             "parts : list\n"
             "    List of Part objects\n"
             "num_threads : int\n"
             "    Number of threads for multithreaded I/O and encode/decode for this File.\n"
             "\n"
             "Example\n"
             "-------\n"
             ">>> height, width = (20, 10)\n"
             ">>> Z0 = np.zeros((height, width), dtype='f')\n"
             ">>> Z1 = np.ones((height, width), dtype='f')\n"
             ">>> P0 = OpenEXR.Part({}, {\"Z\" : Z0 })\n"
             ">>> P1 = OpenEXR.Part({}, {\"Z\" : Z1 })\n"
             ">>> f = OpenEXR.File([P0, P1])")
        .def(py::init<py::object, bool, bool, int>(),
             py::arg("stream"),
             py::arg("separate_channels") = false,
             py::arg("header_only") = false,
             py::arg("num_threads")=-1,
             "Initialize a File by reading from a binary stream.\n"
             "\n"
             "The stream must implement read(), tell(), and seek() and contain a\n"
             "valid OpenEXR image. Pass a str path to read from the filesystem,\n"
             "or use ``File([Part, ...])`` for an in-memory multi-part description.\n"
             "\n"
             "Parameters\n"
             "----------\n"
             "stream : io.BufferedIOBase\n"
             "    Binary stream positioned at the start of the EXR data.\n"
             "separate_channels : bool\n"
             "    Same as for the filename constructor.\n"
             "header_only : bool\n"
             "    Same as for the filename constructor.\n"
             "num_threads : int\n"
             "    Number of threads for multithreaded I/O and encode/decode for this File.\n")
        .def(py::init<py::dict,py::dict,int>(),
             py::arg("header"),
             py::arg("channels"),
             py::arg("num_threads")=-1,
             "Initialize a File with metadata and pixels. Creates a single-part EXR file.\n"
             "\n"
             "Parameters\n"
             "----------\n"
             "header : dict\n"
             "    Dict of header metadata, with attribute name as key.\n"
             "channels : list\n"
             "    List of `Channel` objects, which hold pixel numpy arrays.\n"
             "num_threads : int\n"
             "    Number of threads for multithreaded I/O and encode/decode for this File.\n"
             "\n"
             "Example\n"
             "-------\n"
             ">>> height, width = (20, 10)\n"
             ">>> R = np.random.rand(height, width).astype('f')\n"
             ">>> G = np.random.rand(height, width).astype('f')\n"
             ">>> B = np.random.rand(height, width).astype('f')\n"
             ">>> channels = { \"R\" : R, \"G\" : G, \"B\" : B }\n"
             ">>> header = { \"compression\" : OpenEXR.ZIP_COMPRESSION,\n"
             "               \"type\" : OpenEXR.scanlineimage }\n"
             ">>> f = OpenEXR.File(header, channels)")
        .def("__enter__", &PyFile::__enter__)
        .def("__exit__", &PyFile::__exit__)
        .def_readwrite("filename", &PyFile::filename,
             "str : The filename the File was read from.\n"
             "\n"
             "Example\n"
             "-------\n"
             ">>> f = OpenEXR.File(\"image.exr\")\n"
             ">>> f.filename\n"
             "'image.exr'")
        .def_readwrite("parts", &PyFile::parts,
             "list : The image parts. The list has a single element for single-part files.\n"
             "Example\n"
             "-------\n"
             ">>> f = OpenEXR.File(\"image.exr\")\n"
             ">>>> f.parts\n"
             "[Part(\"Part0\", Compression.ZIPS_COMPRESSION, width=10, height=20)]         ")
        .def("header", &PyFile::header, py::arg("part_index") = 0,
             "dict : The header metadata for the given part if specified, or for the first part if not.\n"
             "\n"
             "Parameters\n"
             "----------\n"
             "part_index : int\n"
             "    The index of the part. Defaults to 0.\n"
             "\n"
             "Example\n"
             "-------\n"
             ">>> f = OpenEXR.File(\"image.exr\")\n"
             ">>> f.header()\n"
             "{'dataWindow': (array([0, 0], dtype=int32), array([100, 100], dtype=int32)), 'displayWindow': (array([0, 0], dtype=int32), array([100, 100], dtype=int32))}")
        .def("channels", &PyFile::channels, py::arg("part_index") = 0,
             "Return a dict of channels given part if specified, or for the first part if not. The dict key is the channel name.\n"
             "\n"
             "Parameters\n"
             "----------\n"
             "part_index : int\n"
             "    The index of the part. Defaults to 0.\n"
             "\n"
             "Example\n"
             "-------\n"
             ">>> f = OpenEXR.File(\"image.exr\")\n"
             ">>> f.channels(0)\n"
             "{'A': Channel(\"A\", xSampling=1, ySampling=1), 'B': Channel(\"B\", xSampling=1, ySampling=1), 'G': Channel(\"G\", xSampling=1, ySampling=1), 'R': Channel(\"R\", xSampling=1, ySampling=1)}")
        .def("write",
             (void (PyFile::*)(const char*)) &PyFile::write,
             py::arg("filename"),
             "Write the File to the give file name.\n"
             "\n"
             "Parameters\n"
             "----------\n"
             "filename : str\n"
             "    The output path name.\n"
             "\n"
             "Example\n"
             "-------\n"
             ">>> f = OpenEXR.File(\"image.exr\")\n"
             ">>> f.write(\"out.exr\")")
        .def("write",
             (void (PyFile::*)(py::object)) &PyFile::write,
             py::arg("stream"),
             "Write the File to a binary stream.\n"
             "\n"
             "The stream must implement write(), tell(), and seek(). The object\n"
             "is written from the current seek position; callers typically pass\n"
             "an empty BytesIO or seek to the end of existing data first.\n")
        ;
}
