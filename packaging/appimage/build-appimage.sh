#!/bin/sh
# Builds dist/OpenHantek6xx4-<version>-x86_64.AppImage in a podman container
# (Ubuntu 24.04: the AppImage runs on that and on newer systems).
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
IMAGE=openhantek6xx4-appimage
podman build --network=host -t "$IMAGE" -f "$ROOT/packaging/appimage/Containerfile" "$ROOT/packaging/appimage"
mkdir -p "$ROOT/dist"
podman run --rm --network=host -v "$ROOT:/src:ro,Z" -v "$ROOT/dist:/out:Z" "$IMAGE" sh /src/packaging/appimage/inside.sh
