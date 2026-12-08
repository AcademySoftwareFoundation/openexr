//
// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) Contributors to the OpenEXR Project.
//

#pragma once

#ifndef INCLUDE_TestImageDir_h_
#    define INCLUDE_TestImageDir_h_ 1

#    include <cstdio>
#    include <cstdlib>
#    include <fstream>
#    include <string>

// The build sets ILM_IMF_TEST_IMAGEDIR to the source image directory.
// OPENEXR_TEST_IMAGEDIR overrides it at run time, for example to point at an
// installed copy from a distribution test package.
#    ifndef ILM_IMF_TEST_IMAGEDIR
#        error "ILM_IMF_TEST_IMAGEDIR must be defined by the build"
#    endif

// Directory holding the bundled test images, with a trailing separator.
// The directory is checked once. A wrong directory exits unsuccessfully
// instead of letting a missing file be mistaken for a passing test.
inline const std::string&
testImageDir ()
{
    static const std::string dir = [] () {
        const char* env = std::getenv ("OPENEXR_TEST_IMAGEDIR");
        std::string d   = (env && *env) ? env : ILM_IMF_TEST_IMAGEDIR;
        if (!d.empty () && d.back () != '/'
#    ifdef _WIN32
            && d.back () != '\\'
#    endif
        )
        {
            d += '/';
        }
        std::ifstream probe (d + "comp_none.exr", std::ios::binary);
        if (!probe)
        {
            std::fprintf (
                stderr,
                "test image directory %s does not contain comp_none.exr\n",
                d.c_str ());
            std::exit (EXIT_FAILURE);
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
        std::fprintf (stderr, "test image %s not found\n", path.c_str ());
        std::exit (EXIT_FAILURE);
    }
    return path;
}

#endif
