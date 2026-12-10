#!/bin/bash
# SPDX-License-Identifier: BSD-3-Clause
# Copyright Contributors to the OpenColorIO Project.

set -ex

HELP2MAN_VERSION="1.49.3"
HELP2MAN_URL="https://mirror.cs.odu.edu/gnu/help2man/help2man-$HELP2MAN_VERSION.tar.xz"
HELP2MAN_DIR="help2man-$HELP2MAN_VERSION"

# Windows runners are already administrators, and Windows 11 ships a
# sudo.exe that is disabled by default, so only use sudo elsewhere.
case "$(uname -s)" in
  MINGW*|MSYS*|CYGWIN*) SUDO="" ;;
  *) SUDO=$(command -v sudo >/dev/null 2>&1 && echo sudo || echo "") ;;
esac

# Download help2man source code
echo "Downloading help2man version $HELP2MAN_VERSION..."
curl -O "$HELP2MAN_URL"

# Extract the downloaded tarball. On ChangeLog is a symlink, which
# Windows doesn't like, so exclude it.
echo "Extracting help2man..."
tar -xf "$HELP2MAN_DIR.tar.xz" --exclude="*/ChangeLog"

# Navigate into the help2man source directory
cd "$HELP2MAN_DIR"

# Configure, build, and install help2man
echo "Configuring help2man..."
./configure 

echo "Building help2man..."
make

echo "Installing help2man..."
$SUDO make install 

echo "help2man installed successfully!"


