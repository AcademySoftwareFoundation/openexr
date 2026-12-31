//
// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) Contributors to the OpenEXR Project.
//

#include <openexr.h>

exr_result_t
coreDataWindow (exr_const_context_t myfile)
{
    // [begin coreDataWindow]
    exr_attr_box2i_t datawindow;
    exr_result_t     rv = exr_get_data_window (myfile, 0, &datawindow);
    // [end coreDataWindow]

    return rv;
}
