#!/bin/bash
set -euo pipefail
# Cross-compile a Windows release from Linux and pack it as an NSIS installer.

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=scripts/prereqs.env
source "$ROOT/scripts/prereqs.env"
# shellcheck source=scripts/find-cmake.sh
source "$ROOT/scripts/find-cmake.sh"

export QT_TARGET_PREFIX="$QT_INSTALL_BASE/$QT_VERSION/$QT_WINDOWS_DIRNAME"
export QT_HOST_PATH="$QT_INSTALL_BASE/$QT_VERSION/$QT_HOST_DIRNAME"

if [ ! -f "$QT_TARGET_PREFIX/lib/cmake/Qt6/Qt6Config.cmake" ]; then
    echo "Qt Windows kit not found at $QT_TARGET_PREFIX" >&2
    echo "Run ./install-prereqs.sh --mode windows" >&2
    exit 1
fi

BASE_VERSION="$(sed -n 's/^project(point-collector VERSION \([0-9][0-9.]*\).*/\1/p' "$ROOT/CMakeLists.txt")"
VERSION="${RELEASE_VERSION:-${BASE_VERSION}-$(date -u +%Y.%m%d.%H%M)}"

rm -f "$ROOT/build/windows-mingw-release"/*-win64.exe
"$CMAKE" --preset windows-mingw-release \
    "-DPOINT_COLLECTOR_RELEASE_VERSION=${VERSION}" \
    -DCMAKE_PREFIX_PATH="$QT_TARGET_PREFIX" \
    -DQt6_DIR="$QT_TARGET_PREFIX/lib/cmake/Qt6" \
    -DQT_HOST_PATH="$QT_HOST_PATH" \
    -DQT_TARGET_PREFIX="$QT_TARGET_PREFIX"
"$CMAKE" --build --preset windows-mingw-release --target package

mkdir -p "$ROOT/dist"
WIN_SRC="$ROOT/build/windows-mingw-release/point-collector-${VERSION}-win64.exe"
if [ ! -f "$WIN_SRC" ]; then
    echo "NSIS build finished but ${WIN_SRC##*/} was not produced" >&2
    exit 1
fi
rm -f "$ROOT/dist"/point-collector-*-win64.exe
cp -f "$WIN_SRC" "$ROOT/dist/"
echo "NSIS installer:"
echo "  ${WIN_SRC##*/}"
