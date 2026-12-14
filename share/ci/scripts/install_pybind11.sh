#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# Copyright Contributors to the OpenColorIO Project.

set -ex

PYBIND11_VERSION="$1"

# Windows runners are already administrators, and Windows 11 ships a
# sudo.exe that is disabled by default, so only use sudo elsewhere.
case "$(uname -s)" in
  MINGW*|MSYS*|CYGWIN*) SUDO="" ;;
  *) SUDO=$(command -v sudo >/dev/null 2>&1 && echo sudo || echo "") ;;
esac

# Resolve cmake's absolute path up front: sudo's secure_path can
# differ from the invoking user's PATH.
CMAKE=$(command -v cmake)

git clone https://github.com/pybind/pybind11.git
cd pybind11

if [ "$PYBIND11_VERSION" == "latest" ]; then
    LATEST_TAG=$(git describe --abbrev=0 --tags)
    git checkout tags/${LATEST_TAG} -b ${LATEST_TAG}
else
    git checkout tags/v${PYBIND11_VERSION} -b v${PYBIND11_VERSION}
fi

mkdir build
cd build
cmake -DCMAKE_BUILD_TYPE=Release \
      -DPYBIND11_INSTALL=ON \
      -DPYBIND11_TEST=OFF \
      ../.
$SUDO "$CMAKE" --build . \
      --target install \
      --config Release \
      --parallel 2

cd ../..
rm -rf pybind11
