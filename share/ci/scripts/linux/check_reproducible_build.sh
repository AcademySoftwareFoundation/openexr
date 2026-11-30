#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) Contributors to the OpenEXR Project.
#
# Build and install OpenEXR against externally installed dependencies,
# and check the result. There are four modes:
#
#   (default)          Check that the build is reproducible by running it
#                      under reprotest, which builds twice with as many of
#                      the environment variations as it can (build path,
#                      time, timezone, locale, user, umask, file order,
#                      CPU count, ...) and compares the results.
#                      https://salsa.debian.org/reproducible-builds/reprotest
#   --install-to DIR   Build once and install into DIR. This is the
#                      build that reprotest runs.
#   --manifest FILE    Build once and write the sha256 of every installed
#                      file to FILE. The release workflow publishes this.
#   --verify FILE      Build once and compare against a manifest, i.e.
#                      reproduce a published release.
#
# The result does not depend on the source or build directory: the
# compiler is told to strip them from anything it embeds
# (-ffile-prefix-map), and the build RPATH is relative ($ORIGIN). Other
# inputs, such as the compiler and the dependencies, have to be the same
# to get the same result, which is why the manifest is generated and
# verified in a pinned container; see "Reproducible Builds" in
# website/install.rst.
#
# Imath, libdeflate, zstd, and OpenJPH must already be installed, as
# they are in the ASWF container (share/ci/scripts/install_*.sh installs
# them elsewhere). The build fails rather than silently falling back
# to the vendored copies or fetching Imath, which would make the result
# depend on their sources and, for the fetch, on the network.
#
# Usage: check_reproducible_build.sh [--install-to DIR | --manifest FILE | --verify FILE] [source-dir]
#
# Environment:
#   BUILD_DIR   Build directory (default: a temporary directory)
#   BUILD_SHARED_LIBS  ON (default) for shared libraries, OFF for static
#   REPROTEST_ARGS     Extra arguments for reprotest in the default mode,
#                      e.g. "--variations=-time"

set -euo pipefail

MODE=reprotest
ARG=
case "${1:-}" in
--install-to|--manifest|--verify)
    MODE=${1#--}
    ARG=${2:?$1 requires an argument}
    [[ "$ARG" = /* ]] || ARG=$PWD/$ARG
    shift 2
    ;;
esac
SRC=$(cd "${1:-.}" && pwd)
BUILD_SHARED_LIBS=${BUILD_SHARED_LIBS:-ON}

# Fix timestamps embedded by tools to the date of the last commit.
if [[ -z "${SOURCE_DATE_EPOCH:-}" ]]; then
    SOURCE_DATE_EPOCH=$(git -C "$SRC" log -1 --pretty=%ct)
fi
export SOURCE_DATE_EPOCH

if command -v sha256sum >/dev/null; then SUM="sha256sum"; else SUM="shasum -a 256"; fi

# GNU ar records member timestamps and owners unless told otherwise,
# which makes static archives differ between builds (-D = deterministic).
AR_FLAGS=()
if [[ "$(uname -s)" == "Linux" ]]; then
    for lang in C CXX; do
        AR_FLAGS+=("-DCMAKE_${lang}_ARCHIVE_CREATE=<CMAKE_AR> qcD <TARGET> <LINK_FLAGS> <OBJECTS>"
                   "-DCMAKE_${lang}_ARCHIVE_APPEND=<CMAKE_AR> qD <TARGET> <LINK_FLAGS> <OBJECTS>"
                   "-DCMAKE_${lang}_ARCHIVE_FINISH=<CMAKE_RANLIB> -D <TARGET>")
    done
fi

# Build in BUILD_DIR and install into $1.
build_once() {
    local dest=$1
    local build=${BUILD_DIR:-}
    local temp_build=
    if [[ -z "$build" ]]; then
        build=$(mktemp -d)
        temp_build=$build
    fi
    rm -rf "$build"
    mkdir -p "$build"

    # Keep the source and build directories out of the binaries, via
    # __FILE__, assert messages, and debug info. Later maps take
    # precedence, so the build directory (which may be inside the source
    # directory) is listed last.
    local prefix_map="-ffile-prefix-map=$SRC=/src -ffile-prefix-map=$build=/build"

    local log=$build/configure.log
    cmake -S "$SRC" -B "$build" \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX=/usr/local \
        "-DCMAKE_C_FLAGS=${CFLAGS:-} $prefix_map" \
        "-DCMAKE_CXX_FLAGS=${CXXFLAGS:-} $prefix_map" \
        -DCMAKE_BUILD_RPATH_USE_ORIGIN=ON \
        ${AR_FLAGS[@]+"${AR_FLAGS[@]}"} \
        -DBUILD_SHARED_LIBS="$BUILD_SHARED_LIBS" \
        -DBUILD_TESTING=OFF \
        -DOPENEXR_BUILD_EXAMPLES=OFF \
        -DFETCHCONTENT_FULLY_DISCONNECTED=ON 2>&1 | tee "$log"
    if grep -E "was not found, (using vendored|fetching)" "$log" >&2; then
        echo "ERROR: a dependency is not installed; see the messages above" >&2
        exit 1
    fi
    cmake --build "$build" --parallel
    DESTDIR="$dest" cmake --install "$build"
    [[ -z "$temp_build" ]] || rm -rf "$temp_build"
}

# Print "checksum  path" for every installed file, in a stable order.
manifest_of() {
    (cd "$1" && find . -type f -print0 | LC_ALL=C sort -z | xargs -0 $SUM)
}

case "$MODE" in
install-to)
    rm -rf "$ARG"
    build_once "$ARG"
    ;;
manifest)
    out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
    build_once "$out"
    manifest_of "$out" > "$ARG"
    echo "Wrote $ARG ($(wc -l < "$ARG") files)"
    ;;
verify)
    out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
    build_once "$out"
    manifest_of "$out" > "$out.sha256"
    if diff -u "$ARG" "$out.sha256"; then
        echo "OK: this build matches $ARG ($(wc -l < "$ARG") files)"
    else
        echo "FAIL: this build differs from $ARG" >&2
        exit 1
    fi
    ;;
reprotest)
    command -v reprotest >/dev/null || {
        echo "reprotest is required: https://salsa.debian.org/reproducible-builds/reprotest" >&2
        exit 1
    }
    # reprotest copies the source tree to a different build directory for
    # each of two builds, varying the environment, and compares the files
    # matching the artifact pattern (the installed tree).
    cd "$SRC"
    rm -rf _reprotest_install
    # shellcheck disable=SC2086
    reprotest ${REPROTEST_ARGS:-} \
        "share/ci/scripts/linux/check_reproducible_build.sh --install-to _reprotest_install ." \
        "_reprotest_install"
    ;;
esac
