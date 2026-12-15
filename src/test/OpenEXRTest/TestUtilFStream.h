// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) Contributors to the OpenEXR Project.

#pragma once

#ifndef INCLUDE_TestUtilFStream_h_
#    define INCLUDE_TestUtilFStream_h_ 1

#    include <fstream>
#    include <string>

#    ifdef _WIN32
#        ifndef NOMINMAX
#            define NOMINMAX
#        endif
#        define VC_EXTRALEAN
#        include <fcntl.h>
#        include <io.h>
#        include <share.h>
#        include <string.h>
#        include <sys/stat.h>
#        include <sys/types.h>
#        include <windows.h>
#    endif

namespace testutil
{
#    ifdef _WIN32
// Convert UTF-8 filename to wide string for Windows APIs. Test-only; uses
// MultiByteToWideChar to avoid deprecated std::codecvt_utf8.
inline std::wstring
WidenFilename (const char* filename)
{
    if (!filename || !*filename) return std::wstring ();
    int len = MultiByteToWideChar (CP_UTF8, 0, filename, -1, nullptr, 0);
    if (len <= 0) return std::wstring ();
    std::wstring result (static_cast<size_t> (len) - 1, L'\0');
    MultiByteToWideChar (CP_UTF8, 0, filename, -1, &result[0], len);
    return result;
}
#    endif // _WIN32

template <typename StreamType>
inline void
OpenStreamWithUTF8Name (
    StreamType& is, const char* filename, std::ios_base::openmode mode)
{
#    ifdef _WIN32
    std::wstring wfn = WidenFilename (filename);
    is.rdbuf ()->open (wfn.c_str (), mode);
#    else
    is.rdbuf ()->open (filename, mode);
#    endif
}

} // namespace testutil

#endif // INCLUDE_TestUtilFStream_h_
