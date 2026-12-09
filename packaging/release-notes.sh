#!/bin/sh
# Prints the GitHub release text of VERSION: how to run the AppImage and the
# version's section of CHANGELOG.md. Fails when that section is missing.
# Usage: packaging/release-notes.sh 0.1.0
set -eu
VERSION=$1
ROOT=$(cd "$(dirname "$0")/.." && pwd)
SECTION=$(awk -v v="$VERSION" '
    /^## / { if (found) exit; found = ($2 == v) ; next }
    found' "$ROOT/CHANGELOG.md")
[ -n "$(printf '%s' "$SECTION" | tr -d '[:space:]')" ] || { echo "CHANGELOG.md has no section for $VERSION" >&2; exit 1; }
cat <<EOF
Linux oscilloscope application for the Hantek 6254BD (USB 04b5:6cde).

## Run

\`\`\`
chmod +x OpenHantek6xx4-$VERSION-x86_64.AppImage
./OpenHantek6xx4-$VERSION-x86_64.AppImage
\`\`\`

The AppImage runs on Ubuntu 24.04 and newer systems (and other distributions of that age). It brings Qt, FFTW, libusb and, for protocol decoding, libsigrokdecode with its Python and decoders; \`h6xx4-cli\` is inside as well. Without the udev rule for the device, the application offers to install it.

## Changes
EOF
printf '%s\n' "$SECTION"
