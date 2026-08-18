#!/bin/bash
# build_3ds.sh - Build the Animal Crossing port for Nintendo 3DS (devkitARM + citro3d)
#
# Prerequisites:
#   sudo dkp-pacman -S 3ds-dev          # devkitARM + libctru + citro3d + citro2d + tools
#   source /etc/profile.d/devkit-env.sh # sets $DEVKITPRO / $DEVKITARM (or open a new shell)
#
# Usage:
#   ./build_3ds.sh
#
# Output (in pc/build3ds/bin): AnimalCrossing.elf, AnimalCrossing.3dsx (Homebrew
# Launcher) and, if makerom + bannertool are available, AnimalCrossing.cia.
#
# The .cia needs two tools devkitPro does not ship. Get prebuilt binaries and
# drop them somewhere on PATH (or into $DEVKITPRO/tools/bin/):
#   makerom    - https://github.com/3DSGuy/Project_CTR/releases
#   bannertool - https://github.com/carstene1ns/3ds-bannertool/releases
# Without them the build succeeds but only produces the .elf + .3dsx.
#
# NOTE: this is bring-up scaffolding. Until the PC_PLATFORM_3DS backend lands
# (see 3ds/PORTING.md, tasks 4-5) configuring/linking will surface the desktop-only
# dependencies (SDL2, dlfcn, sys/mman, POSIX signals) that newlib does not provide.

set -e

# --- Locate devkitPro ---
if [ -z "$DEVKITPRO" ]; then
    # Common default install locations
    if [ -d /opt/devkitpro ]; then
        export DEVKITPRO=/opt/devkitpro
        export DEVKITARM=/opt/devkitpro/devkitARM
    elif [ -d /c/devkitpro ]; then
        # Windows (MSYS2) default path
        export DEVKITPRO=/c/devkitpro
        export DEVKITARM=/c/devkitpro/devkitARM
    elif [ -d "$HOME/devkitpro" ]; then
        export DEVKITPRO="$HOME/devkitpro"
        export DEVKITARM="$HOME/devkitpro/devkitARM"
    else
        echo "Error: \$DEVKITPRO is not set and devkitPro was not found."
        echo "  Linux:   Install:  sudo dkp-pacman -S 3ds-dev"
        echo "  Windows: Install from https://devkitpro.org/wiki/Getting_Started"
        echo "  Then:    source /etc/profile.d/devkit-env.sh   (or open a new shell)"
        exit 1
    fi
fi

TOOLCHAIN="$DEVKITPRO/cmake/3DS.cmake"
if [ ! -f "$TOOLCHAIN" ]; then
    echo "Error: 3DS CMake toolchain not found at $TOOLCHAIN"
    echo "  Make sure the 3ds-dev / devkitpro-cmake packages are installed."
    exit 1
fi

if ! command -v ninja &>/dev/null; then
    echo "Error: ninja not found (install ninja-build)."
    exit 1
fi

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
BUILD_DIR="$SCRIPT_DIR/pc/build3ds"
BIN_DIR="$BUILD_DIR/bin"

mkdir -p "$BUILD_DIR"
cd "$BUILD_DIR"

if [ ! -f build.ninja ]; then
    echo "=== Configuring CMake (Nintendo 3DS / devkitARM) ==="
    cmake .. -G "Ninja" \
        -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" \
        -DPC_PLATFORM_3DS=ON
    # Debug build (per-frame SD logs + -g for gdb.sh) is the default via
    # build_3ds.sh; for the max-speed build (no sdmc logging, no -g) run
    # build_3ds_release.sh instead.
fi

echo "=== Building ==="
ninja

mkdir -p "$BIN_DIR/rom"

echo ""
echo "=== Build complete! ==="
echo "  ELF:  $BIN_DIR/AnimalCrossing.elf"
echo "  3DSX: $BIN_DIR/AnimalCrossing.3dsx   (run in Azahar, or via Homebrew Launcher)"
if command -v makerom &>/dev/null && command -v bannertool &>/dev/null; then
    echo "  CIA:  $BIN_DIR/AnimalCrossing.cia   (installable via FBI/emulator)"
else
    echo "  CIA:  skipped — makerom and/or bannertool not found."
    echo "        (see the header of this script for where to get them)"
fi
echo ""
echo "Disc-image / romfs layout for the game data comes later — see 3ds/PORTING.md."
