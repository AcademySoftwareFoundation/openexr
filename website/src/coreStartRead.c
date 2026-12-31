//
// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) Contributors to the OpenEXR Project.
//

#include <openexr.h>

exr_result_t
coreStartRead (void)
{
    // [begin coreStartRead]
    exr_context_initializer_t ctxtinit = EXR_DEFAULT_CONTEXT_INITIALIZER;
    exr_context_t             myfile;
    exr_result_t rv = exr_start_read (&myfile, "/tmp/foo.exr", &ctxtinit);
    if (rv != EXR_ERR_SUCCESS)
    {
        /* do something about the error */
    }
    // [end coreStartRead]

    if (rv == EXR_ERR_SUCCESS) rv = exr_finish (&myfile);
    return rv;
}
