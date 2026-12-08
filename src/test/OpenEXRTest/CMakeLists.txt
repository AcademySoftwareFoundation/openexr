# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) Contributors to the OpenEXR Project.

add_executable(OpenEXRTest
  TestUtilFStream.h
  bswap_32.h
  compareB44.cpp
  compareB44.h
  compareDwa.cpp
  compareDwa.h
  compareLJ2K.cpp
  compareLJ2K.h
  compareFloat.cpp
  compareFloat.h
  main.cpp
  random.cpp
  random.h
  testAttributes.cpp
  testAttributes.h
  testBackwardCompatibility.cpp
  testBackwardCompatibility.h
  testBadTypeAttributes.cpp
  testBadTypeAttributes.h
  testChannels.cpp
  testChannels.h
  testCompositeDeepScanLine.cpp
  testCompositeDeepScanLine.h
  testCompressionApi.cpp
  testCompressionApi.h
  testCompression.cpp
  testCompression.h
  testConversion.cpp
  testConversion.h
  testCopyDeepScanLine.cpp
  testCopyDeepScanLine.h
  testCopyDeepTiled.cpp
  testCopyDeepTiled.h
  testCopyMultiPartFile.cpp
  testCopyMultiPartFile.h
  testCopyPixels.cpp
  testCopyPixels.h
  testCpuId.cpp
  testCpuId.h
  testCustomAttributes.cpp
  testCustomAttributes.h
  testDeepScanLineBasic.cpp
  testDeepScanLineBasic.h
  testDeepScanLineHuge.cpp
  testDeepScanLineHuge.h
  testDeepScanLineMultipleRead.cpp
  testDeepScanLineMultipleRead.h
  testDeepTiledBasic.cpp
  testDeepTiledBasic.h
  testExistingStreams.cpp
  testExistingStreams.h
  testFutureProofing.cpp
  testFutureProofing.h
  testHeader.cpp
  testHeader.h
  testHuf.cpp
  testHuf.h
  testIDManifest.cpp
  testIDManifest.h
  testImageDir.h
  testInputPart.cpp
  testInputPart.h
  testIsComplete.cpp
  testIsComplete.h
  testLargeDataWindowOffsets.cpp
  testLargeDataWindowOffsets.h
  testLineOrder.cpp
  testLineOrder.h
  testLut.cpp
  testLut.h
  testMagic.cpp
  testMagic.h
  testMalformedImages.cpp
  testMalformedImages.h
  testMultiPartApi.cpp
  testMultiPartApi.h
  testMultiPartFileMixingBasic.cpp
  testMultiPartFileMixingBasic.h
  testMultiPartSharedAttributes.cpp
  testMultiPartSharedAttributes.h
  testMultiPartThreading.cpp
  testMultiPartThreading.h
  testMultiScanlinePartThreading.cpp
  testMultiScanlinePartThreading.h
  testMultiTiledPartThreading.cpp
  testMultiTiledPartThreading.h
  testMultiView.cpp
  testMultiView.h
  testNativeFormat.cpp
  testNativeFormat.h
  testOptimizedInterleavePatterns.cpp
  testOptimizedInterleavePatterns.h
  testPartHelper.cpp
  testPartHelper.h
  testPreviewImage.cpp
  testPreviewImage.h
  testRgba.cpp
  testRgba.h
  testCRgba.cpp
  testCRgba.h
  testRgbaThreading.cpp
  testRgbaThreading.h
  testRle.cpp
  testRle.h
  testSampleImages.cpp
  testSampleImages.h
  testScanLineApi.cpp
  testScanLineApi.h
  testSharedFrameBuffer.cpp
  testSharedFrameBuffer.h
  testStandardAttributes.cpp
  testStandardAttributes.h
  testTiledCompression.cpp
  testTiledCompression.h
  testLJ2KBoundary.cpp
  testLJ2KBoundary.h
  testTiledCopyPixels.cpp
  testTiledCopyPixels.h
  testTiledLineOrder.cpp
  testTiledLineOrder.h
  testTiledRgba.cpp
  testTiledRgba.h
  testTiledYa.cpp
  testTiledYa.h
  testWav.cpp
  testWav.h
  testXdr.cpp
  testXdr.h
  testYca.cpp
  testYca.h
  tmpDir.h
)
target_compile_definitions(OpenEXRTest PRIVATE ILM_IMF_TEST_IMAGEDIR="${CMAKE_CURRENT_SOURCE_DIR}/")
target_link_libraries(OpenEXRTest OpenEXR::OpenEXR)
set_target_properties(OpenEXRTest PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
  CXX_STANDARD_REQUIRED ON
  CXX_EXTENSIONS OFF
)
if(WIN32 AND BUILD_SHARED_LIBS)
  target_compile_definitions(OpenEXRTest PRIVATE OPENEXR_DLL)
endif()
target_compile_features(OpenEXRTest
    PRIVATE cxx_std_${OPENEXR_CXX_STANDARD}
)

function(DEFINE_OPENEXR_TESTS)
  foreach(curtest IN LISTS ARGN)
    # CMAKE_CROSSCOMPILING_EMULATOR is necessary to support cross-compiling (ex: to win32 from mingw and running tests with wine)
    add_test(NAME OpenEXR.${curtest} COMMAND ${CMAKE_CROSSCOMPILING_EMULATOR} $<TARGET_FILE:OpenEXRTest> ${curtest})
    set_tests_properties(OpenEXR.${curtest} PROPERTIES LABELS "OpenEXR")
  endforeach()
endfunction()

define_openexr_tests(
 testAttributes
 testBackwardCompatibility
 testBadTypeAttributes
 testChannels
 testCompositeDeepScanLine
 testCompressionApi
 testCompression
 testConversion
 testCopyDeepScanLine
 testCopyDeepTiled
 testCopyMultiPartFile
 testCopyPixels
 testCpuId
 testCustomAttributes
 testDeepScanLineBasic
 testDeepScanLineMultipleRead
 testDeepTiledBasic
 testDwaLookups
 testExistingStreams
 testExistingStreamsUTF8
 testFutureProofing
 testHeader
 testHuf
 testInputPart
 testIsComplete
 testLargeDataWindowOffsets
 testLineOrder
 testLut
 testMagic
 testMultiPartApi
 testMultiPartFileMixingBasic
 testMultiPartSharedAttributes
 testMultiPartThreading
 testMultiScanlinePartThreading
 testMultiTiledPartThreading
 testMultiView
 testNativeFormat
 testOptimizedInterleavePatterns
 testPartHelper
 testPreviewImage
 testRgba
 testCRgba
 testRgbaThreading
 testRle
 testSampleImages
 testScanLineApi
 testSharedFrameBuffer
 testStandardAttributes
 testTiledCompression
 testLJ2KBoundary
 testTiledCopyPixels
 testTiledLineOrder
 testTiledRgba
 testTiledYa
 testWav
 testXdr
 testYca
 testIDManifest
)

# Cover the OPENEXR_TEST_IMAGEDIR override. The copy is separate from the
# compiled-in source directory and the environment value has no trailing
# separator, so both the override and the separator handling are exercised.
set(OPENEXR_TEST_IMAGE_DIR_COPY
    "${CMAKE_CURRENT_BINARY_DIR}/test_image_dir_copy")
set(OPENEXR_TEST_IMAGE_DIR_EMPTY
    "${CMAKE_CURRENT_BINARY_DIR}/test_image_dir_empty")
file(REMOVE_RECURSE
     "${OPENEXR_TEST_IMAGE_DIR_COPY}"
     "${OPENEXR_TEST_IMAGE_DIR_EMPTY}")
file(MAKE_DIRECTORY
     "${OPENEXR_TEST_IMAGE_DIR_COPY}"
     "${OPENEXR_TEST_IMAGE_DIR_EMPTY}")
# Images read by testMagic; add new ones here if testMagic grows.
file(COPY
     "${CMAKE_CURRENT_SOURCE_DIR}/comp_none.exr"
     "${CMAKE_CURRENT_SOURCE_DIR}/invalid.exr"
     "${CMAKE_CURRENT_SOURCE_DIR}/tiled.exr"
     DESTINATION "${OPENEXR_TEST_IMAGE_DIR_COPY}")

add_test(NAME OpenEXR.testMagic.imagedir_env
         COMMAND ${CMAKE_CROSSCOMPILING_EMULATOR}
                 $<TARGET_FILE:OpenEXRTest> testMagic)
set_tests_properties(OpenEXR.testMagic.imagedir_env PROPERTIES
    LABELS "OpenEXR"
    ENVIRONMENT "OPENEXR_TEST_IMAGEDIR=${OPENEXR_TEST_IMAGE_DIR_COPY}")

# An empty override must fail with the clear message, not pass. The binary
# exits non-zero; PASS_REGULAR_EXPRESSION checks the message.
add_test(NAME OpenEXR.testMagic.imagedir_env_missing
         COMMAND ${CMAKE_CROSSCOMPILING_EMULATOR}
                 $<TARGET_FILE:OpenEXRTest> testMagic)
set_tests_properties(OpenEXR.testMagic.imagedir_env_missing PROPERTIES
    LABELS "OpenEXR"
    ENVIRONMENT "OPENEXR_TEST_IMAGEDIR=${OPENEXR_TEST_IMAGE_DIR_EMPTY}"
    PASS_REGULAR_EXPRESSION "does not contain comp_none.exr")

# "portability" tests: an abbreviated subset of the test suite run by
# specialty CI jobs (alternate OS/build-variant jobs) to test the
# behaviors most likely to differ across OS/toolchain/libc.
# Primary Linux/macOS/Windows jobs run the complete test suite.
set_tests_properties(
  OpenEXR.testCpuId
  OpenEXR.testNativeFormat
  OpenEXR.testExistingStreams
  OpenEXR.testExistingStreamsUTF8
  OpenEXR.testMagic
  OpenEXR.testBackwardCompatibility
  OpenEXR.testPreviewImage
  OpenEXR.testIsComplete
  OpenEXR.testRgba
  OpenEXR.testMultiPartThreading
  OpenEXR.testMultiScanlinePartThreading
  OpenEXR.testRgbaThreading
  OpenEXR.testSharedFrameBuffer
  PROPERTIES LABELS "OpenEXR;portability"
)

# These tests configure their own dedicated ThreadPool(s) (in addition to,
# or instead of, the library's default global pool) and so can use many
# more OS threads than a typical test. Tell ctest's --parallel scheduler
# how many "slots" each test needs so it won't pack additional tests onto
# the same cores and cause CPU oversubscription/noisy timing; with no
# --parallel (serial ctest), PROCESSORS has no effect and these tests run
# exactly as before.
set_tests_properties (OpenEXR.testMultiPartThreading PROPERTIES PROCESSORS 32)
set_tests_properties (
  OpenEXR.testMultiScanlinePartThreading
  OpenEXR.testMultiTiledPartThreading
  PROPERTIES PROCESSORS 2
)

# COST hints (measured wall time in seconds from a local full-suite run)
# for the longest-running tests. CTest's --parallel scheduler prefers to
# start the highest-COST tests first so they don't become a tail-latency
# bottleneck at the end of a run; without this, a freshly checked-out CI
# runner has no CTestCostData.txt history to learn from and schedules
# tests close to arbitrarily on the first (and, on ephemeral runners,
# every) run.
set_tests_properties (OpenEXR.testMultiTiledPartThreading       PROPERTIES COST 55)
set_tests_properties (OpenEXR.testHuf                           PROPERTIES COST 49)
set_tests_properties (OpenEXR.testDeepTiledBasic                PROPERTIES COST 41)
set_tests_properties (OpenEXR.testOptimizedInterleavePatterns   PROPERTIES COST 30)
set_tests_properties (OpenEXR.testIDManifest                    PROPERTIES COST 28)
set_tests_properties (OpenEXR.testScanLineApi                   PROPERTIES COST 27)
set_tests_properties (OpenEXR.testTiledLineOrder                PROPERTIES COST 25)
set_tests_properties (OpenEXR.testDeepScanLineBasic             PROPERTIES COST 19)
set_tests_properties (OpenEXR.testMultiPartFileMixingBasic      PROPERTIES COST 14)
set_tests_properties (OpenEXR.testLargeDataWindowOffsets        PROPERTIES COST 13)
set_tests_properties (OpenEXR.testCopyDeepScanLine              PROPERTIES COST 13)
set_tests_properties (OpenEXR.testCompression                   PROPERTIES COST 12)

