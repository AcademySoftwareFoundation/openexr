#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# Copyright Contributors to the OpenColorIO Project.

# This script is used by the ci_workflow.yml/ci_steps.yml CI to
# install zstd. This is a part of the process that validates that
# OpenEXR's cmake properly locates the zstd dependency, either
# finding this installation or using the library vendored in the
# source tree.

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

git clone https://github.com/facebook/zstd
pushd zstd

git checkout ${TAG}

# Record the release version this SHA corresponds to, derived from
# the matching git tag rather than hand-maintained separately, for
# the "Validate dependencies" CI step to check against what cmake
# actually found.
if [ -n "${GITHUB_ENV:-}" ]; then
  VERSION=$(git describe --tags --exact-match 2>/dev/null || true)
  if [ -n "$VERSION" ]; then
    echo "ZSTD_VERSION=${VERSION#v}" >> "$GITHUB_ENV"
  fi
fi

# zstd's CMake project lives in build/cmake; build out-of-source.
cmake -S build/cmake -B _build -DCMAKE_BUILD_TYPE=Release
$SUDO "$CMAKE" --build _build \
      --target install \
      --config Release \
      --parallel 2

popd
rm -rf zstd
