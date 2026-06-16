#!/bin/bash
# download_sdl2.sh — fetch SDL2 2.28.5 source and set up Android files
#
# What this does:
#   1. Downloads SDL2 2.28.5 source tarball
#   2. Extracts native source to android/sdl2/ (used by CMake add_subdirectory)
#   3. Copies Java files to app/src/main/java/org/libsdl/app/
#
# Only needs to run once. Re-run to update SDL2 version.

set -e
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
cd "$SCRIPT_DIR"

SDL2_VERSION="2.28.5"
SDL2_URL="https://github.com/libsdl-org/SDL/releases/download/release-${SDL2_VERSION}/SDL2-${SDL2_VERSION}.tar.gz"
SDL2_TAR="/tmp/SDL2-${SDL2_VERSION}.tar.gz"
SDL2_SRC="/tmp/SDL2-${SDL2_VERSION}"

echo "=== Downloading SDL2 ${SDL2_VERSION} ==="
if [ ! -f "$SDL2_TAR" ]; then
    wget -q --show-progress "$SDL2_URL" -O "$SDL2_TAR"
else
    echo "  (cached at $SDL2_TAR)"
fi

echo "=== Extracting ==="
rm -rf "$SDL2_SRC"
tar -xf "$SDL2_TAR" -C /tmp

echo "=== Copying native source → android/sdl2/ ==="
rm -rf "$SCRIPT_DIR/sdl2"
cp -r "$SDL2_SRC" "$SCRIPT_DIR/sdl2"

echo "=== Copying Java files → app/src/main/java/org/libsdl/app/ ==="
JAVA_DST="$SCRIPT_DIR/app/src/main/java/org/libsdl/app"
mkdir -p "$JAVA_DST"
cp "$SDL2_SRC"/android-project/app/src/main/java/org/libsdl/app/*.java "$JAVA_DST/"

echo ""
echo "SDL2 ${SDL2_VERSION} ready."
echo "  Native source : android/sdl2/"
echo "  Java classes  : app/src/main/java/org/libsdl/app/"
echo ""
echo "Now build with: ./gradlew assembleDebug"
