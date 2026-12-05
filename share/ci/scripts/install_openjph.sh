#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# Copyright Contributors to the OpenColorIO Project.

# This script is used by the ci_workflow.yml/ci_steps.yml CI to
# install openjph. This is a part of the process that validates that
# OpenEXR's cmake properly locates the openjph dependency, either
# finding this installation or fetching the library from github to
# build internally.

set -ex

TAG="$1"

# The sudo is nececessary since the installation goes to /usr/local.
# Windows runners are already administrators, and Windows 11 ships a
# sudo.exe that is disabled by default, so only use sudo elsewhere.
case "$(uname -s)" in
  MINGW*|MSYS*|CYGWIN*) SUDO="" ;;
  *) SUDO=$(command -v sudo >/dev/null 2>&1 && echo sudo || echo "") ;;
esac

# Resolve cmake's absolute path up front: sudo's secure_path can
# differ from the invoking user's PATH.
CMAKE=$(command -v cmake)

# In an MSYS2 mingw shell, install into $MINGW_PREFIX (e.g. /mingw32)
# instead of the default /usr/local, so find_package()/pkg_check_modules()
# locates it the same way it would find a pacboy-installed package.
PREFIX_ARG=()
if [ -n "$MINGW_PREFIX" ]; then
  PREFIX_ARG=("-DCMAKE_INSTALL_PREFIX=$MINGW_PREFIX")
fi

git clone https://github.com/aous72/OpenJPH.git
cd OpenJPH

git checkout ${TAG}

# Record the release version this SHA corresponds to, derived from
# the matching git tag rather than hand-maintained separately, for
# the "Validate dependencies" CI step to check against what cmake
# actually found.
if [ -n "${GITHUB_ENV:-}" ]; then
  VERSION=$(git describe --tags --exact-match 2>/dev/null || true)
  if [ -n "$VERSION" ]; then
    echo "OPENJPH_VERSION=${VERSION#v}" >> "$GITHUB_ENV"
  fi
fi

cd build
# Force CMAKE_INSTALL_LIBDIR=lib to match the libdir used by any
# OpenJPH already baked into the CI container's base image. Without
# this, GNUInstallDirs may default to lib64 on some distros, causing
# this install to land in a different directory than a pre-existing
# one. Since headers are installed to a single shared include
# directory regardless of libdir, that split leaves stale, mismatched
# headers and libraries installed side by side.
cmake -DOJPH_ENABLE_TIFF_SUPPORT=OFF -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_INSTALL_LIBDIR=lib "${PREFIX_ARG[@]}" ..
$SUDO "$CMAKE" --build . \
      --target install \
      --config Release \
      --parallel 2

cd ../..
rm -rf OpenJPH
