//
// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) Contributors to the OpenEXR Project.
//

#pragma once

#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <string>

// The CMake build sets ILM_IMF_TEST_IMAGEDIR to the source image directory.
// Builds that do not set it read the images from the current directory.
// OPENEXR_TEST_IMAGEDIR overrides both at run time, for example to point at
// an installed copy from a distribution test package.
#ifndef ILM_IMF_TEST_IMAGEDIR
#    define ILM_IMF_TEST_IMAGEDIR ""
#endif

// Directory holding the bundled test images, with a trailing separator, or
// empty for the current directory. A wrong directory throws so that a
// missing file cannot be mistaken for a passing test. std::runtime_error,
// not an Iex exception, so negative tests that catch Iex types miss it.
inline const std::string&
testImageDir ()
{
    static const std::string dir = [] () {
        const char* env = std::getenv ("OPENEXR_TEST_IMAGEDIR");
        std::string d   = (env && *env) ? env : ILM_IMF_TEST_IMAGEDIR;
        if (!d.empty () && d.back () != '/'
#ifdef _WIN32
            && d.back () != '\\'
#endif
        )
        {
            d += '/';
        }
        std::ifstream probe (d + "comp_none.exr", std::ios::binary);
        if (!probe)
        {
            throw std::runtime_error (
                "test image directory '" + d +
                "' does not contain comp_none.exr");
        }
        return d;
    }();
    return dir;
}

// Path to a bundled test image. Each requested image is checked so that a
// missing file cannot be mistaken for a passing negative test.
inline std::string
testImagePath (const char* name)
{
    std::string   path = testImageDir () + name;
    std::ifstream probe (path, std::ios::binary);
    if (!probe)
    {
        throw std::runtime_error ("test image " + path + " not found");
    }
    return path;
}
