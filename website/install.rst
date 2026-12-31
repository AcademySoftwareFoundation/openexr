..
  SPDX-License-Identifier: BSD-3-Clause
  Copyright Contributors to the OpenEXR Project.

.. _Install:

Install
#######

.. toctree::
   :caption: Install

Linux
=====

The OpenEXR library is available for download and installation in
binary form via package managers on many Linux distributions.

Beware that some distributions are out of date and only provide
distributions of outdated releases OpenEXR. We recommend against using
OpenEXR v2, and we *strongly* recommend against using OpenEXR v1.

Refer to the current version of OpenEXR on various major Linux distros at
`repology.org <https://repology.org/project/openexr/versions>`_:

.. image:: https://repology.org/badge/vertical-allrepos/openexr.svg?exclude_unsupported=1&columns=4&header=OpenEXR%20Packaging%20Status&minversion=3.0
   :target: https://repology.org/project/openexr/versions

To install via ``yum`` on RHEL/CentOS:

.. code-block::

    % sudo yum makecache
    % sudo yum install OpenEXR

To install via ``apt-get`` on Ubuntu:

.. code-block::

    % sudo apt-get update
    % sudo apt-get install openexr

To install via ``zypper`` on SLES/openSUSE:

.. code-block::

    % sudo zypper refresh
    % sudo zypper install openexr

macOS
=====

On macOS, install via `Homebrew <https://formulae.brew.sh/formula/openexr>`_:

.. code-block::

   % brew install openexr

Alternatively, you can install on macOS via `MacPorts
<https://ports.macports.org/port/openexr>`_:

.. code-block::

   % port install openexr

Windows
=======

Install via `vcpkg <https://vcpkg.io/en/packages>`_:

.. code-block::

   % .\vcpkg install openexr


.. _build-from-source:

Build from Source
=================

OpenEXR builds on Linux, macOS, Microsoft Windows via CMake, and is
cross-compilable on other systems.

Download the source from the `GitHub releases page
<https://github.com/AcademySoftwareFoundation/openexr/releases>`_
page, or clone the `repo <https://github.com/AcademySoftwareFoundation/openexr>`_.

If cloning the repo, check out the ``release`` branch:

.. code-block::

   % git checkout release

The ``release`` branch of the repo always points to the most advanced stable
release. Other branches may contain compatible updates to older releases.

The default ``main`` branch may contain experimental features which could change in future
versions. It should only be used for testing, or for developers contributing to
the OpenEXR project.


Prerequisites
-------------

Make sure these are installed on your system before building OpenEXR:

* OpenEXR requires CMake version 3.14 or newer
* C++ compiler that supports C++17
* ``Imath`` (auto-fetched by CMake if not found) (https://github.com/AcademySoftwareFoundation/Imath)
* ``libdeflate`` (internal copy used by CMake if not found for
  v3.4+; auto-fetched in v3.3 and before) (https://github.com/ebiggers/libdeflate)
* ``openjph`` (minimum version 0.32.0; internal vendored copy used by CMake if not found; new
  in v3.4; auto-fetched in 3.4.5 and before) (https://github.com/aous72/OpenJPH)
* ``zstd`` (internal vendored copy used by CMake if a suitable external
  install is not found; new in v3.5) (https://github.com/facebook/zstd)
* (optional) Intel's Thread Building Blocks library (TBB)

The instructions that follow describe building OpenEXR with CMake.

Note that as of OpenEXR 3, the Gnu autoconf bootstrap/configure build
system is no longer supported.

Headers and ``#include`` Policy
-------------------------------

Public headers are installed under ``${CMAKE_INSTALL_INCLUDEDIR}`` in
a dedicated subdirectory, by default ``OpenEXR/`` (the CMake cache
variable ``OPENEXR_OUTPUT_SUBDIR`` controls the name). For a typical
prefix, paths look like ``$prefix/include/OpenEXR/ImfRgbaFile.h``.

Application code may use **either** of these include styles:

* ``#include <ImfRgbaFile.h>`` (historical, flat filename)
* ``#include <OpenEXR/ImfRgbaFile.h>`` (namespaced path under the parent
  include directory)

Both are supported **by design**. The exported CMake targets
(``OpenEXR::OpenEXR``, ``OpenEXR::OpenEXRUtil``, ``OpenEXR::OpenEXRCore``,
``OpenEXR::Iex``, ``OpenEXR::IlmThread``, and related ``OpenEXR::*Config``
interface targets) propagate two install-interface include directories:
``$prefix/include`` **and** ``$prefix/include/OpenEXR``. Linking against
those targets after ``find_package(OpenEXR)`` is the recommended way to
obtain correct flags; you should not need to add ``-I`` paths by hand.
The same dual-path behavior is reflected in the ``pkg-config`` file
(``Cflags`` lists both roots) for non-CMake builds.

**Recommended usage:** Prefer ``find_package(OpenEXR …)`` and
``target_link_libraries(… OpenEXR::…)`` in CMake, or ``pkg-config`` for
other build systems, and keep either include spelling consistent within
your project.

If you are not using cmake or pkg-config and must set compiler flags
yourself, mirror both include directories above and include
``-I$prefix/include`` and ``-I$prefix/include/OpenEXR``; a single
``-I$prefix/include`` without the ``OpenEXR`` subdirectory is **not**
sufficient for flat ``#include <Imf*.h>`` lines.

This layout preserves long-standing flat includes in existing code and
documentation while keeping headers grouped under ``OpenEXR/`` on
disk. There is no plan to remove either style in current release
lines.

Headers in the OpenEXR Source Tree
----------------------------------

When inspecting the OpenEXR source code or investigating issues
building the library, note that within the OpenEXR source tree, all
local headers are included with quotes, i.e. ``#include
"ImfHeader.h"``, not angle brackets ``<>``, since for an internal
build the headers come from the same library tree. Also note that
since headers are stored alongside source files in each internal
library directory (``OpenEXR``, ``OpenEXRCore``, ``OpenEXRUtil``,
``Iex``, ``IlmThread``), not in a single common ``OpenEXR`` folder,
they are included internally as bare files, without a ``OpenEXR/``
subdirectory. This intentionally differs from the installed layout.

OpenEXR/Imath Version Compatibility
-----------------------------------

In most circumstances, follow this best practice:

* When building OpenEXR v3.4+, use Imath v3.2
* When building OpenEXR v3.3 or before, use Imath v3.1.

OpenEXR v3.X is *functionally* compatible with any v3.Y release of
Imath. Therefore, if you have control over how OpenEXR and Imath are
built in your application or facility, any combination of OpenEXR v3.X
and Imath v3.Y can be built successfully from source.

However, an OpenEXR v3.X distibution (i.e. compiled ``libOpenEXR``
library) built against a specific v3.Y minor release of Imath
*requires that minor Imath release as both a build-time and run-time
dependency*. Furthermore, application code compilation units that use
a specific OpenEXR v3.X distibution must be built using the associated
Imath release.

OpenEXR uses Imath symbols in its public API, and both Imath and
OpenEXR use suffixed namespaces that embed the minor release
version. For example, the ``V3fAttribute`` class in a distribution of
OpenEXR v3.4 built against Imath v3.2 is a template instantiation of
``Imf_3_4::TypedAttribute<Imath_3_2::Vec3<float>>``, while the
corresponding class for a distribution of OpenEXR v3.4 built against
Imath v3.1 will be
``Imf_3_4::TypedAttribute<Imath_3_1::Vec3<float>>``, a different
symbol.

This means that *it is insufficient to identify a distribution of
OpenEXR by its ``major.minor`` release numbers alone*. You *must*
further identify the distribution of Imath that it was built against,
e.g. "OpenEXR v3.4 w/Imath v3.2".

It is problematic for a single application to use, for example,
OpenEXR v3.4 compiled against Imath v3.2, while simultaneously using a
distribution of OpenEXR v3.4 built against Imath v3.1. Both sets of
OpenEXR symbols would reside in a single namespace
(i.e. ``Imf_3_4::``), but the Imath types would differ between the two
(i.e. ``Imath_3_2::`` vs ``Imath_3_1::``). It is also problematic for
application compilation units to use Imath classes directly,
independent of OpenEXR, if they also include OpenEXR headers from a
distribution built with a different Imath version.

.. _embedded-core-label:

Linking Multiple OpenEXR Versions in the Executable
---------------------------------------------------

It is sometimes necessary to link two different versions of the
OpenEXR library in the same executable. An example is a DCC such as
Nuke or Katana which ships with one version of OpenEXR but must load a
custom plugin that links against a different version.

The ``namespace`` options described below provide a mechanism to handle
this: the custom plugin links against a custom build of OpenEXR
configured with a unique namespace, so the symbols do not clash
against the other version.

However, the ``OpenEXRCore`` library is implemented in C, without a
namespace option. To address this, build the custom ``OpenEXR`` library
with the CMake option ``-DOPENEXR_FORCE_EMBEDDED_CORE=ON``, which links
against a staticly-built ``OpenEXRCore`` library with symbols
hidden. This prevents the ``OpenEXRCore`` library symbols in the plugin
from clashing with the ones in the main executable. In this case, the
installation includes no ``libOpenEXRCore.so``.

This works if your plugin uses the ``OpenEXR`` C++ API. Should your
plugin require direct access to the C API from ``OpenEXRCore``, this
solution does not work, and you'll have resort to other symbol-hidding
mechanisms.

Linux/macOS
-----------

To build via CMake, you need to first identify three directories:

1. The source directory, i.e. the top-level directory of the
   downloaded source archive or cloned repo, referred to below as ``$srcdir``
2. A temporary directory to hold the build artifacts, referred to below as
   ``$builddir``
3. A destination directory into which to install the
   libraries and headers, referred to below as ``$installdir``.

To build:

.. code-block::

    % cd $builddir
    % cmake $srcdir --install-prefix $installdir
    % cmake --build $builddir --target install --config Release

Note that the CMake configuration prefers to apply an out-of-tree
build process, since there may be multiple build configurations
(i.e. debug and release), one per folder, all pointing at once source
tree, hence the ``$builddir`` noted above, referred to in CMake
parlance as the *build directory*. You can place this directory
wherever you like.

See the CMake Configuration Options section below for the most common
configuration options especially the install directory. Note that with
no arguments, as above, ``make install`` installs the header files in
``/usr/local/include``, the object libraries in ``/usr/local/lib``, and the
executable programs in ``/usr/local/bin``.

Windows
-------

Under Windows, if you are using a command line-based setup, such as
cygwin, you can of course follow the above. For Visual Studio, cmake
generators are "multiple configuration", so you don't even have to set
the build type, although you will most likely need to specify the
install location.  Install Directory By default, ``make install``
installs the headers, libraries, and programs into ``/usr/local``, but you
can specify a local install directory to cmake via the
``CMAKE_INSTALL_PREFIX`` variable:

.. code-block::

    % cmake .. -DCMAKE_INSTALL_PREFIX=$openexr_install_directory

Library Names
=============

By default, libraries are installed with the following names/symlinks:

.. code-block::

    libOpenEXR.so -> libOpenEXR.so.31
    libOpenEXR.so.$SOVERSION -> libOpenEXR.so.$SOVERSION.$RELEASE
    libOpenEXR.so.$SOVERSION.$RELEASE (the shared object file)

The ``SOVERSION`` number identifies the ABI version. Each OpenEXR
release that changes the ABI in backwards-incompatible ways increases
this number. By policy, this changes only for major and minor
releases, never for patch releases. ``RELEASE`` is the
``MAJOR.MINOR.PATCH`` release name. For example, the resulting shared
library filename is ``libOpenEXR.so.31.3.2.0`` for OpenEXR release
v3.2.0. This naming scheme reinforces the correspondence between the
real filename of the ``.so`` and the release it corresponds to.

Library Suffix
--------------

The ``OPENEXR_LIB_SUFFIX`` CMake option designates a suffix for the
library and appears between the library base name and the
``.so``. This defaults to encode the major and minor version, as in
``-3_1``:

.. code-block::

    libOpenEXR.so -> libOpenEXR-3_1.so
    libOpenEXR-3_1.so -> libOpenEXR-3_1.so.30
    libOpenEXR-3_1.so.30 -> libOpenEXR-3_1.so.30.3.2.0
    libOpenEXR-3_1.so.30.3.2.0 (the shared object file)

Imath Dependency
================

OpenEXR depends on `Imath
<https://github.com/AcademySoftwareFoundation/Imath>`_. If a suitable
installation of Imath cannot be found, CMake will automatically
download it at configuration time. To link against an existing
installation of Imath, add the Imath directory to the
``CMAKE_PREFIX_PATH`` setting:

.. code-block::

    % mkdir $build_directory
    % cd $build_directory
    % cmake -DCMAKE_PREFIX_PATH=$imath_install_directory \
            -DCMAKE_INSTALL_PREFIX=$openexr_install_destination \
            $openexr_source_directory
    % cmake --build . --target install --config Release

Alternatively, you can specify the ``Imath_DIR`` variable:

.. code-block::

    % mkdir $build_directory
    % cd $build_directory
    % cmake -DImath_DIR=$imath_config_directory \
            -DCMAKE_INSTALL_PREFIX=$openexr_install_destination \
            $openexr_source_directory
    % cmake --build . --target install --config Release

Note that ``Imath_DIR`` should point to the directory that includes
the ``ImathConfig.cmake`` file, which is typically the
``lib/cmake/Imath`` folder of the root install directory where Imath
is installed.

See below for other customization options.

Imath Header Includes (``#include <Imath/...>``)
------------------------------------------------

OpenEXR source and public headers use the conventional Imath include
form with an ``Imath/`` directory prefix, for example:

.. code-block:: c++

   #include <Imath/ImathVec.h>

**Application code:** If you include OpenEXR headers (or copy patterns
from them), use the same ``<Imath/...>`` style. That matches how Imath
installs headers under ``include/Imath/`` and is preferred over flat
includes such as ``<ImathVec.h>``.

**CMake:** OpenEXR's package configuration calls ``find_dependency(Imath)``
(see ``cmake/OpenEXRConfig.cmake.in``), and the imported targets
(``OpenEXR::OpenEXR``, ``OpenEXR::OpenEXRUtil``, etc.) propagate usage
requirements from Imath. For an Imath install in a non-standard
location, point CMake at that prefix before configuring OpenEXR or
your application—for example set ``CMAKE_PREFIX_PATH`` to the Imath
install root, or set ``Imath_DIR`` to the directory that contains
``ImathConfig.cmake``. You should not need extra ``target_include_directories``
for Imath when linking against the OpenEXR imported targets, as long as
CMake can find Imath the same way OpenEXR did.

**pkg-config:** ``cmake/OpenEXR.pc.in`` lists ``Requires: Imath``. A
working ``pkg-config --cflags OpenEXR`` invocation therefore merges
flags from both ``OpenEXR.pc`` and ``Imath.pc``. If either library is
installed outside default search paths, set ``PKG_CONFIG_PATH`` to
the ``lib/pkgconfig`` directories that contain those ``.pc`` files.

**Other build systems:** If you are not using CMake or pkg-config, add
the Imath *parent* include directory to your compiler's include path:
the directory whose immediate child is the ``Imath`` folder (typically
``<imath-prefix>/include``), not ``<imath-prefix>/include/Imath`` by
itself. OpenEXR's own ``-I`` flags from a manual build are analogous:
you need both OpenEXR's include layout and Imath's, consistent with
the installed layout.

**Also of note:** When OpenEXR auto-fetches Imath inside its build tree,
OpenEXR's CMake adds a small compatibility layer so ``<Imath/...>``
still resolves (see ``cmake/OpenEXRSetup.cmake``); that is internal to
the OpenEXR build and does not change how a normal installed Imath is
consumed.

Python Module (Building with Custom Python)
===========================================

OpenEXR can optionally build its Python module
(``OPENEXR_BUILD_PYTHON=ON``), which requires a Python development
install and the ``pybind11`` package.

If you need to build against a non-default Python installation, you
must point CMake at a Python **development** environment (not just an
interpreter). In particular, the build requires ``Python.h`` and a
linkable Python library.

OpenEXR uses CMake's ``find_package(Python3 ...)`` and
``find_package(pybind11 ...)``.  To build against a custom Python, use
the corresponding ``Python3_*`` variables, for example:

.. code-block::

    % cmake -S $srcdir -B $builddir \
        -DOPENEXR_BUILD_PYTHON=ON \
        -DPython3_EXECUTABLE=/path/to/python \
        -DPython3_INCLUDE_DIR=/path/to/python/include \
        -DPython3_LIBRARY=/path/to/python/lib/libpythonX.Y.so

Notes:

* Embedded Python distributions (for example, some DCC application bundles)
  may ship a Python interpreter but omit the full development headers and
  libraries required to compile extension modules.
* Avoid legacy variables such as ``PYTHON_INCLUDE_DIR`` (all-caps): those are
  from older CMake modules and may be ignored.

Porting Applications from OpenEXR v2 to v3
==========================================

See the :doc:`PortingGuide` for details about differences from previous
releases and how to address them. Also refer to the porting guide for
details about changes to Imath.

Building the Website
====================

The `https://openexr.com <https://openexr.com>`_ website is generated
via `Sphinx <https://www.sphinx-doc.org>`_ with the `Breathe
<https://breathe.readthedocs.io>`_ extension, using the `PyData Sphinx
Theme <https://pydata-sphinx-theme.readthedocs.io>`_, and is hosted by
`readthedocs <https://readthedocs.org/projects/openexr>`_. The website
source is in `restructured text
<https://www.sphinx-doc.org/en/master/usage/restructuredtext/basics.html>`_
in the ``website`` directory.

To build the website locally from the source ``.rst`` files, set the
CMake option ``BUILD_WEBSITE=ON``. This adds the ``website`` CMake
target. Generation is off by default.

Building the website requires ``doxygen`` and the Python packages
listed in the `requirements.txt
<https://github.com/AcademySoftwareFoundation/openexr/blob/main/website/requirements.txt>`_
file, which include ``sphinx``, ``breathe``, ``pydata-sphinx-theme``,
``sphinx-design``, and ``sphinx-copybutton``.

On Debian/Ubuntu Linux:

.. code-block::

    % apt-get install doxygen
    % pip3 install -r website/requirements.txt

    % mkdir _build
    % cd _build
    % cmake .. -DBUILD_WEBSITE=ON
    % cmake --build . --target website

On openSUSE Linux:

.. code-block::

    % zypper install doxygen python313-Sphinx
    % pip3 install breathe
    % pip3 install sphinx_press_theme

    % mkdir _build
    % cd _build
    % cmake .. -DBUILD_WEBSITE=ON
    % cmake --build . --target website

CMake Build-time Configuration Options
======================================

The default CMake configuration options are stored in
``cmake/OpenEXRSetup.cmake``. To see a complete set of option
variables, run:

.. code-block::

    % cmake -LAH $openexr_source_directory

You can customize these options three ways:

1. Modify the ``.cmake`` files in place.
2. Use the UI ``cmake-gui`` or ``ccmake``.
3. Specify them as command-line arguments when you invoke cmake.

Uninstall
---------

If you did a binary install of OpenEXR via a package manager
(`apt-get`, `yum`, `port`, `brew`, etc), use the package manager to
uninstall.

If you have installed from source, *and you still have the build
tree from which you installed*, you can uninstall via:

.. code-block::

    % cmake --build $builddir --target uninstall

or if using ``make``:

.. code-block::

    % make uninstall

The `uninstall` relies on CMake's `install_manifest.txt` for the record
of what was installed.

Library Naming Options
----------------------

* ``OPENEXR_LIB_SUFFIX``

  Append the given string to the end of all the OpenEXR
  libraries. Default is ``-<major>_<minor>`` version string. Please
  see the section on library names

Imath Dependency
----------------

* ``CMAKE_PREFIX_PATH``

  The standard CMake path in which to search for dependencies, Imath
  in particular.  A comma-separated path. Add the root directory where
  Imath is installed.

* ``Imath_DIR``

  The config directory where Imath is installed. An alternative to
  using ``CMAKE_PREFIX_PATH``.  Note that ``Imath_DIR`` should
  be set to the directory that includes the ``ImathConfig.cmake``
  file, which is typically the ``lib/cmake/Imath`` folder of the root
  install directory.

* ``OPENEXR_IMATH_REPO`` and ``OPENEXR_IMATH_TAG``

  The github Imath repo to auto-fetch if an installed library cannot
  be found, and the tag to sync it to.  The default repo is
  ``https://github.com/AcademySoftwareFoundation/Imath.git`` and the
  tag is specific to the OpenEXR release. The internal build is
  configured as a CMake subproject.

* ``OPENEXR_FORCE_INTERNAL_IMATH``

  If set to ``ON``, force auto-fetching and internal building of Imath
  using ``OPENEXR_IMATH_REPO`` and ``OPENEXR_IMATH_TAG``. This means
  do *not* use any existing installation of Imath.

``libdeflate`` Dependency
-------------------------

As of OpenEXR release v3.2, OpenEXR depends on
`libdeflate <https://github.com/ebiggers/libdeflate>`_ for
DEFLATE-based compression. Previous OpenEXR releases relied on `zlib
<https://www.zlib.net>`_.

As of OpenEXR release v3.4, OpenEXR ships with an internal "vendored"
copy of the ``libdeflate`` compression code. At configuration time, if
CMake finds an external installation of ``libdeflate``, it will use
it. If it fails to find an installation, it will use the internal
copy. To force use of the internal copy, configure with
``-DOPENEXR_USE_INTERNAL_DEFLATE=ON``.

OpenEXR release v3.2 and v3.3 auto-fetch the ``libdeflate`` source and
build it internally if cmake does not find an external
installation. 

``OpenJPH`` Dependency
-------------------------

As of OpenEXR release v3.4, OpenEXR depends on
`OpenJPH <https://github.com/aous72/OpenJPH>`_ for
HTJ2K compression. 

A minimum version of 0.32.0 is required.

As of OpenEXR release v3.4.6, OpenEXR ships with an internal "vendored"
copy of the ``OpenJPH`` library. At configuration time, if
CMake finds an external installation of ``OpenJPH``, it will use
it. If it fails to find an acceptable installation, it will use the internal
copy. To force use of the internal copy, configure with
``-DOPENEXR_FORCE_INTERNAL_OPENJPH=ON``.

OpenEXR releases v3.4.0-v3.4.5 auto-fetch the ``OpenJPH`` source and
build it internally if cmake does not find an external
installation. 

``zstd`` Dependency
-------------------

As of OpenEXR release v3.5, OpenEXR depends on
`zstd <https://github.com/facebook/zstd>`_ for
ZSTD lossless compression.

As of OpenEXR release v3.5, OpenEXR ships with an internal "vendored"
copy of the ``zstd`` library. At configuration time, if
CMake finds an external installation of ``zstd`` (minimum version
1.5.0), it will use it. If it fails to find an installation, it will use
the internal copy. To force use of the internal copy, configure with
``-DOPENEXR_FORCE_INTERNAL_ZSTD=ON``.

TBB Dependency
--------------

OpenEXR can optionally use the TBB library as the default global
thread pool as a thread provider. This allows applications which also
use TBB for other purposes to lower the number of active threads. With
high core count machines more prevalent, this can significantly lower
the number of active threads and so the improve available resources
especially when compiling with a static library and using plugins
which use OpenEXR.

This is disabled by default, but when turned on, assumes the OneAPI
version of TBB which provides cmake modules. This ONLY changes the
global thread pool as otherwise this can cause mutex deadlocks if you
create other ThreadPools thinking that they are separate threads (i.e.
the previous use case), but TBB shares actual threads and uses an
arena to control thread usage.

To enable this, set the flag during config:

.. code-block::

    cmake -DOPENEXR_USE_TBB=ON ...

Namespace Options
-----------------

* ``OPENEXR_IMF_NAMESPACE``

  Public namespace alias for OpenEXR. Default is ``Imf``.

* ``OPENEXR_INTERNAL_IMF_NAMESPACE``

  Real namespace for OpenEXR that will end up in compiled
  symbols. Default is ``Imf_<major>_<minor>``.

* ``OPENEXR_NAMESPACE_CUSTOM``

  Whether the namespace has been customized (so external users know)

* ``IEX_NAMESPACE``

  Public namespace alias for Iex. Default is ``Iex``.

* ``IEX_INTERNAL_NAMESPACE``

  Real namespace for Iex that will end up in compiled symbols. Default
  is ``Iex_<major>_<minor>``.

* ``IEX_NAMESPACE_CUSTOM``

  Whether the namespace has been customized (so external users know)

* ``ILMTHREAD_NAMESPACE``

  Public namespace alias for IlmThread. Default is ``IlmThread``.

* ``ILMTHREAD_INTERNAL_NAMESPACE``

  Real namespace for IlmThread that will end up in compiled
  symbols. Default is ``IlmThread_<major>_<minor>``.

* ``ILMTHREAD_NAMESPACE_CUSTOM``

  Whether the namespace has been customized (so external users know)

Component Options
-----------------

* ``OPENEXR_FORCE_EMBEDDED_CORE``

  Option to build the ``OpenEXR`` library against a staticly-built
  ``OpenEXRCore`` library with symbols hidden. This allows the ``OpenEXR``
  library to be linked into an executable that already links against
  another version of OpenEXR.  See :ref:`embedded-core-label` for more details.
  
* ``BUILD_TESTING``

  Build the testing tree. Default is ``ON``.  Note that
  this causes the test suite to be compiled, but it is not
  executed. To execute the suite, run "make test".

* ``OPENEXR_RUN_FUZZ_TESTS``

  Controls whether to include the fuzz tests (very slow). Default is ``OFF``.

* ``OPENEXR_BUILD_TOOLS``

  Build the binary programs (exrheader, exrinfo,
  exrmakepreview, etc). Default is ``ON``.

* ``OPENEXR_ENABLE_THREADING``

  Enable threaded processing of requests. Default is ``ON``.  If
  ``OFF``, the thread pool and tasks are still used but are processed
  immediately, and the OpenEXR library may not be thread-safe, so it
  should only be used by a single thread.

* ``OPENEXR_HARDENING``

  Use the checks that the C++ standard library provides, for example
  for the index in ``std::vector`` and ``std::string``, in the
  libraries, the binary programs and the python module. A failed
  check stops the program, instead of reading or writing other
  memory. This has no effect on the API or the ABI. Default is ``0``.

  - ``0``: no checks
  - ``1``: the checks that matter for security and cost little
  - ``2``: more checks for wrong use of the library, which cost a
    bit more

  Only libc++ has different checks for the levels 1 and 2. With
  libstdc++ and the MSVC standard library they are the same.

  The checks don't guarantee that there are no accesses to other
  memory. OpenEXR works with raw pointers in many places, and only
  accesses through the types of the standard library are checked.

* ``OPENEXR_INSTALL_TOOLS``

  Install the binary programs (exrheader, exrinfo,
  exrmakepreview, etc). Default is ``ON``.

* ``OPENEXR_INSTALL_DEVELOPER_TOOLS``

  Install the binary programs useful for developing
  and/or debugging OpenEXR itself (e.g. exrcheck).
  Default is ``OFF``.

* ``OPENEXR_BUILD_EXAMPLES``

  Build the example code. Default is ``ON``.

Additional CMake Options
------------------------

See the CMake documentation for more information (https://cmake.org/cmake/help/v3.12/).

* ``CMAKE_BUILD_TYPE``

  For builds when not using a multi-configuration generator. Available
  values: ``Debug``, ``Release``, ``RelWithDebInfo``, ``MinSizeRel``

* ``BUILD_SHARED_LIBS``

  This is the primary control whether to build static libraries or
  shared libraries / dlls (side note: technically a convention, hence
  not an official ``CMAKE_`` variable, it is defined within cmake and
  used everywhere to control this static / shared behavior)

* ``OPENEXR_CXX_STANDARD``

  C++ standard to compile against. This obeys the global
  ``CMAKE_CXX_STANDARD`` but doesn’t force the global setting to
  enable sub-project inclusion. Default is ``17``.

* ``CMAKE_CXX_COMPILER``

  The C++ compiler.

* ``CMAKE_C_COMPILER``

  The C compiler.

* ``CMAKE_INSTALL_RPATH``

  For non-standard install locations where you don’t want to have to
  set ``LD_LIBRARY_PATH`` to use them

* ``CMAKE_EXPORT_COMPILE_COMMANDS``

  Enable/Disable output of compile commands during generation. Default
  is ``OFF``.

* ``CMAKE_VERBOSE_MAKEFILE``

  Echo all compile commands during make. Default is ``OFF``.

Reproducible Builds
===================

OpenEXR's C and C++ libraries, headers, and command-line tools build
`reproducibly <https://reproducible-builds.org>`_ on Linux: independent builds of
the same source, with the same compiler and dependencies, produce
bit-for-bit identical results, regardless of the directory they are
built in, the date, the user, and other aspects of the build
environment. Two workflows support this:

* ``Reproducible Build`` (``.github/workflows/reproducible_build.yml``)
  runs weekly. It builds twice, for both shared and static libraries,
  under `reprotest <https://salsa.debian.org/reproducible-builds/reprotest>`_,
  which varies the build path, time, timezone, locale, user, umask,
  file ordering, CPU count, and more between the two builds, and
  compares every installed file, to keep non-deterministic behavior
  out of the build. It builds against externally installed Imath,
  libdeflate, zstd, and OpenJPH, not the vendored copies.

* ``Sign Release`` (``.github/workflows/release-sign.yml``) runs when
  a release is published. It builds the release tag and attaches a
  manifest of the sha256 checksum of every installed file,
  ``openexr-<version>.sha256``, to the release, signed with
  `Sigstore <https://docs.sigstore.dev>`_ like the source tarball
  (``openexr-<version>.sha256.sigstore.json``).

The build script, ``share/ci/scripts/linux/check_reproducible_build.sh``,
passes the compiler options that make this possible. In particular,
``-ffile-prefix-map`` strips the source and build directories from
anything the compiler embeds (``__FILE__``, assertion messages, debug
information), the build RPATH is relative (``CMAKE_BUILD_RPATH_USE_ORIGIN``),
and archives are created deterministically. Anyone building OpenEXR
reproducibly, such as a distribution, has to pass equivalent options
for their own toolchain. Run the script without arguments, with
reprotest installed, to check this build.

To reproduce a release and compare it to the published manifest:

1. Verify the manifest's signature, using the same ``sigstore verify
   github`` command and certificate identity as for the source
   tarball (see ``release-sign.yml``), with the manifest in place of
   the tarball.

2. Use the pinned build environment. It is the ASWF container image
   recorded by its cryptographic digest, which fully identifies the
   compiler, CMake, and other tools::

       aswf/ci-openexr:2026@sha256:490239732e1a2472228938ec0f33565365815381f1f0225c02b368933bbb4d4a

3. Check out the release tag and download ``openexr-<version>.sha256``
   from the release page. The build script builds against the
   dependencies installed in the container (the 2026 image lacks
   zstd, so install v1.5.7 first with
   ``share/ci/scripts/install_zstd.sh``; see ``release-sign.yml``), sets
   ``SOURCE_DATE_EPOCH`` to the date of the tag's commit, and
   compares the result to the manifest::

       % docker run --rm -v $PWD:/src -w /src \
           -e SOURCE_DATE_EPOCH=$(git log -1 --pretty=%ct) \
           aswf/ci-openexr:2026@sha256:490239732e1a2472228938ec0f33565365815381f1f0225c02b368933bbb4d4a \
           bash -c 'share/ci/scripts/install_zstd.sh \
               f8745da6ff1ad1e7bab384bd1f9d742439278e99 &&
               share/ci/scripts/linux/check_reproducible_build.sh \
               --verify openexr-<version>.sha256 /src'

   The published manifest covers the shared-library build of the C and
   C++ libraries and tools. The Python module and wheels are not
   covered.

Cross Compiling / Specifying Specific Compilers
===============================================

When trying to either cross-compile for a different platform, or for
tasks such as specifying a compiler set to match the `VFX reference
platform <https://vfxplatform.com>`_, cmake provides the idea of a
toolchain which may be useful instead of having to remember a chain of
configuration options. It also means that platform-specific compiler
names and options are out of the main cmake file, providing better
isolation.

A toolchain file is simply just a cmake script that sets all the
compiler and related flags and is run very early in the configuration
step to be able to set all the compiler options and such for the
discovery that cmake performs automatically. These options can be set
on the command line still if that is clearer, but a theoretical
toolchain file for compiling for VFX Platform 2015 is provided in the
source tree at ``cmake/Toolchain-Linux-VFX_Platform15.cmake`` which
will hopefully provide a guide how this might work.

For cross-compiling for additional platforms, there is also an
included sample script in ``cmake/Toolchain-mingw.cmake`` which shows
how cross compiling from Linux for Windows may work. The compiler
names and paths may need to be changed for your environment.

More documentation:

* Toolchains: https://cmake.org/cmake/help/v3.12/manual/cmake-toolchains.7.html
* Cross compiling: https://gitlab.kitware.com/cmake/community/wikis/doc/cmake/

Ninja
=====

If you have `Ninja <https://ninja-build.org>`_ installed, it is faster
than make. You can generate ninja files using cmake when doing the
initial generation:

.. code-block::

    % cmake -G “Ninja” ..

Bazel
=====

OpenEXR can also be built via `Bazel <https://bazel.build>`_:

.. code-block:: bash

    bazel build //:OpenEXR

Run a tool with ``bazel run``. Put ``--`` before the tool's arguments, for example:

.. code-block:: bash

    bazel run //:exrheader -- image.exr
    bazel run //:exrinfo -- image.exr

Replace the target name with another tool, such as ``exrmaketiled``,
``exrmetrics``, ``exrmakepreview``, ``exrmultiview``, ``exrmultipart``,
``exrcheck``, ``exrmanifest``, ``exr2aces``, ``exrenvmap``, or
``exrstdattr``.

Build the website documentation with:

.. code-block:: bash

    bazel build //website:docs

To serve the generated documentation locally, run:

.. code-block:: bash

    bazel run //website:docs.serve
