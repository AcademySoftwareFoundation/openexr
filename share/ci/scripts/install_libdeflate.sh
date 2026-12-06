#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# Copyright Contributors to the OpenColorIO Project.

# This script is used by the ci_workflow.yml/ci_steps.yml CI to
# install libdeflate. This is a part of the process that validates that
# OpenEXR's cmake properly locates the libdeflate dependency, either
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

git clone https://github.com/ebiggers/libdeflate
cd libdeflate

git checkout ${TAG}

# Record the release version this SHA corresponds to, derived from
# the matching git tag rather than hand-maintained separately, for
# the "Validate dependencies" CI step to check against what cmake
# actually found.
if [ -n "${GITHUB_ENV:-}" ]; then
  VERSION=$(git describe --tags --exact-match 2>/dev/null || true)
  if [ -n "$VERSION" ]; then
    echo "DEFLATE_VERSION=${VERSION#v}" >> "$GITHUB_ENV"
  fi
fi

mkdir build
cd build
cmake -DCMAKE_BUILD_TYPE=Release ..
$SUDO "$CMAKE" --build . \
      --target install \
      --config Release \
      --parallel 2

cd ../..
rm -rf libdeflate
