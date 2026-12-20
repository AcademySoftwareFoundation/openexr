# SPDX-License-Identifier: BSD-3-Clause
# Copyright Contributors to the OpenEXR Project.

message(STATUS "Building OpenEXR python bindings")

if(NOT "${CMAKE_PROJECT_NAME}" STREQUAL "OpenEXR")
  cmake_minimum_required(VERSION 3.17)
  project(PyOpenEXR)
  find_package(OpenEXR)
endif()

find_package(Python3 COMPONENTS Interpreter Development.Module REQUIRED)
find_package(pybind11 CONFIG REQUIRED)

Python3_add_library (PyOpenEXR MODULE WITH_SOABI PyOpenEXR.cpp PyOpenEXR_old.cpp)
target_link_libraries (PyOpenEXR PRIVATE "${Python3_LIBRARIES}" OpenEXR::OpenEXR pybind11::headers)

# pybind11 3.x generates enough template instantiations in PyOpenEXR.cpp to
# exceed MSVC's default object file section limit (error C1128).
if (MSVC)
  target_compile_options (PyOpenEXR PRIVATE /bigobj)
endif ()

# "OpenEXR" is a package directory (for PEP 561 type stubs): the compiled
# extension is "OpenEXR/_OpenEXR.x", re-exported by OpenEXR/__init__.py.
# The build tree mirrors the installed layout so tests can run from it.
# ($<1:...> stops multi-config generators appending a per-config subdirectory.)

set(PYOPENEXR_PACKAGE_FILES
    OpenEXR/__init__.py
    OpenEXR/__init__.pyi
    OpenEXR/_OpenEXR.pyi
    OpenEXR/py.typed
)

set_target_properties (PyOpenEXR PROPERTIES
    OUTPUT_NAME "_OpenEXR"
    DEBUG_POSTFIX ""
    LIBRARY_OUTPUT_DIRECTORY "$<1:${CMAKE_CURRENT_BINARY_DIR}/OpenEXR>"
    POSITION_INDEPENDENT_CODE ON
)

foreach(_file IN LISTS PYOPENEXR_PACKAGE_FILES)
  configure_file(${_file} ${CMAKE_CURRENT_BINARY_DIR}/${_file} COPYONLY)
endforeach()
configure_file(Imath.py ${CMAKE_CURRENT_BINARY_DIR}/Imath.py COPYONLY)

execute_process(
    COMMAND "${Python3_EXECUTABLE}" -Esc
        "import sysconfig, os; print(os.path.relpath(sysconfig.get_path('platlib'), sysconfig.get_path('data')))"
    OUTPUT_VARIABLE PYTHON_INSTALL_DIR
    OUTPUT_STRIP_TRAILING_WHITESPACE
)

if(SKBUILD)
  set(PYTHON_INSTALL_DIR ${SKBUILD_PLATLIB_DIR})
endif()
message(STATUS "Installing Python module to ${CMAKE_INSTALL_PREFIX}/${PYTHON_INSTALL_DIR}")

install(TARGETS PyOpenEXR DESTINATION ${PYTHON_INSTALL_DIR}/OpenEXR COMPONENT python)
install(FILES ${PYOPENEXR_PACKAGE_FILES} DESTINATION ${PYTHON_INSTALL_DIR}/OpenEXR COMPONENT python)
install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/Imath.py DESTINATION ${PYTHON_INSTALL_DIR} COMPONENT python)

if(SKBUILD AND TARGET exrheader)
  install(TARGETS exrheader DESTINATION ${SKBUILD_SCRIPTS_DIR} COMPONENT python)
endif()

if(BUILD_TESTING AND OPENEXR_TEST_PYTHON)

    add_test(
        NAME OpenEXR.PyOpenEXR
        COMMAND ${Python3_EXECUTABLE} -m pytest -v -s ${CMAKE_CURRENT_SOURCE_DIR}/tests)

    set_tests_properties(OpenEXR.PyOpenEXR PROPERTIES
        ENVIRONMENT "PYTHONPATH=${CMAKE_CURRENT_BINARY_DIR}"
    )

endif()
