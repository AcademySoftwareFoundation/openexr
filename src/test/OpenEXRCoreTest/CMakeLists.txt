# SPDX-License-Identifier: BSD-3-Clause
# Copyright Contributors to the OpenEXR Project.

add_executable(OpenEXRCoreTest
  base_units.cpp
  base_units.h
  buffer.cpp
  buffer.h
  color_metadata.cpp
  color_metadata.h
  compression.cpp
  compressionTables.cpp
  compression.h
  deep.cpp
  deep.h
  general_attr.cpp
  general_attr.h
  initializer_compat.cpp
  initializer_compat.h
  main.cpp
  read.cpp
  read.h
  test_value.h
  write.cpp
  write.h
  )
target_include_directories(OpenEXRCoreTest
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../OpenEXRTest)
target_compile_definitions(OpenEXRCoreTest PRIVATE ILM_IMF_TEST_IMAGEDIR="${CMAKE_CURRENT_SOURCE_DIR}/../OpenEXRTest/")
# TODO: remove exr once we are happy everything is identical
#target_link_libraries(OpenEXRCoreTest OpenEXR::OpenEXRCore)
target_link_libraries(OpenEXRCoreTest OpenEXR::OpenEXRCore OpenEXR::OpenEXR)
target_compile_definitions(OpenEXRCoreTest PRIVATE
  COMP_MAJ=${OpenEXR_VERSION_MAJOR}
  COMP_MIN=${OpenEXR_VERSION_MINOR}
  COMP_PATCH=${OpenEXR_VERSION_PATCH}
  COMP_EXTRA="${OPENEXR_VERSION_RELEASE_TYPE}"
)
set_target_properties(OpenEXRCoreTest PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
  CXX_STANDARD_REQUIRED ON
  CXX_EXTENSIONS OFF
)
target_compile_features(OpenEXRCoreTest
    PRIVATE cxx_std_${OPENEXR_CXX_STANDARD}
)

target_link_libraries(OpenEXRCoreTest Imath::Imath)

if(WIN32 AND (BUILD_SHARED_LIBS OR OPENEXR_BUILD_BOTH_STATIC_SHARED))
  target_compile_definitions(OpenEXRCoreTest PRIVATE OPENEXR_DLL)
endif()

add_executable(CorePerfTest
  performance.cpp)
target_link_libraries(CorePerfTest OpenEXR::OpenEXRCore OpenEXR::OpenEXR)
set_target_properties(CorePerfTest PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)
if(WIN32 AND (BUILD_SHARED_LIBS OR OPENEXR_BUILD_BOTH_STATIC_SHARED))
  target_compile_definitions(CorePerfTest PRIVATE OPENEXR_DLL)
endif()

function(DEFINE_OPENEXRCORE_TESTS)
  foreach(curtest IN LISTS ARGN)
    # CMAKE_CROSSCOMPILING_EMULATOR is necessary to support cross-compiling (ex: to win32 from mingw and running tests with wine)
    add_test(NAME OpenEXRCore.${curtest} COMMAND ${CMAKE_CROSSCOMPILING_EMULATOR} $<TARGET_FILE:OpenEXRCoreTest> ${curtest})
    set_tests_properties(OpenEXRCore.${curtest} PROPERTIES LABELS "OpenEXRCore")
  endforeach()
endfunction()

define_openexrcore_tests(
 testBase
 testBaseErrors
 testBaseLimits
 testBaseDebug
 testCPUIdent
 testHalf
 testXDR
 testBufferCompression
 testTempContext
 testInitializerCompat

 testAttrSizes
 testAttrStrings
 testAttrStringVectors
 testAttrFloatVectors
 testAttrBytes
 testAttrChlists
 testAttrPreview
 testAttrOpaque
 testAttrHandler
 testAttrLists

 testColorInteropChromaticities
 testColorMetadataValues
 testColorMetadataFile

 testReadBadArgs
 testReadBadFiles
 testOpenScans
 testOpenTiles
 testOpenMultiPart
 testOpenDeep
 testReadMeta
 testReadScans
 testReadTiles
 testReadMultiPart
 testReadDeep
 testDeepZstdNegativeSampleCounts
 testDeepZstdValidSampleCounts
 testDeepTiledLineSkipContiguous
 testReadUnpack
 testSamplingCalcs

 testWriteBadArgs
 testWriteBadFiles
 testUpdateMeta
 testWriteBaseHeader
 testStartWriteScan
 testStartWriteDeepScan
 testStartWriteTile
 testStartWriteDeepTile
 testStartWriteUTF8
 testWriteAttrs
 testWriteScans
 testWriteTiles
 testWriteMultiPart
 testWriteDeep

 testHUF
 testDWAQuantize
 testDWATable
 testB44Table
 testNoCompression
 testRLECompression
 testZIPCompression
 testZIPSCompression
 testPIZCompression
 testPXR24Compression
 testB44Compression
 testB44ACompression
 testDWAACompression
 testDWABCompression
 testZstdCompression
 testHTChannelMap
 testHTHeaderBounds
 testDeepNoCompression
 testDeepZIPCompression
 testDeepZIPSCompression
 testDeepZstdCompression
)

# "portability" tests: an abbreviated subset of the test suite run by
# specialty CI jobs (alternate OS/build-variant jobs) to test the
# behaviors most likely to differ across OS/toolchain/libc.
# Primary Linux/macOS/Windows jobs run the complete test suite.
set_tests_properties(
  OpenEXRCore.testBase
  OpenEXRCore.testCPUIdent
  OpenEXRCore.testHalf
  OpenEXRCore.testXDR
  OpenEXRCore.testTempContext
  OpenEXRCore.testStartWriteUTF8
  PROPERTIES LABELS "OpenEXRCore;portability"
)

# COST hint (measured wall time in seconds from a local full-suite run) so
# ctest's --parallel scheduler starts this long-running test early. See
# the longer explanation in OpenEXRTest/CMakeLists.txt.
set_tests_properties (OpenEXRCore.testDWATable PROPERTIES COST 10)

# A static OpenEXRCore with the vendored OpenJPH must not define its
# symbols under their own names (see check_vendored_symbols.cmake). Labeled
# "portability" so the static, vendored-dependency CI jobs, which run only
# that subset, include it.
get_target_property(_openexrcore_type OpenEXRCore TYPE)
if (_openexrcore_type STREQUAL "STATIC_LIBRARY" AND OPENEXR_USE_INTERNAL_OPENJPH
    AND CMAKE_NM AND NOT MSVC)
  add_test(NAME OpenEXRCore.vendoredSymbols
    COMMAND ${CMAKE_COMMAND} -DNM=${CMAKE_NM} -DLIB=$<TARGET_FILE:OpenEXRCore>
            -P ${CMAKE_CURRENT_SOURCE_DIR}/check_vendored_symbols.cmake)
  set_tests_properties(OpenEXRCore.vendoredSymbols
    PROPERTIES LABELS "OpenEXRCore;portability")
endif()
unset(_openexrcore_type)
