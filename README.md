# Animal Crossing PC Port (New 3DS Edition)

A PC port of Animal Crossing (GameCube) with a work-in-progress Nintendo 3DS port.

## Quick Start

### PC (Windows/Linux)

**Windows (MSYS2):**
```
pacman -S mingw-w64-i686-gcc mingw-w64-i686-cmake mingw-w64-i686-SDL2
./build_make.sh
```
Place your Animal Crossing disc image (`GAFE01_00.ciso`, `.iso`, or `.gcm`) in `pc/build32/bin/rom/`, then run `pc/build32/bin/AnimalCrossing.exe`.

**Linux:**
```
sudo apt install gcc-multilib g++-multilib cmake libsdl2-dev:i386 ninja-build
./build_ninja.sh
```
Place a disc image in `pc/build32/bin/rom/` and run `./pc/build32/bin/AnimalCrossing`.

### Nintendo 3DS (Windows/Linux)

**Prerequisites:**
- Install devkitPro from https://devkitpro.org/wiki/Getting_Started
- Install the 3DS development packages: `dkp-pacman -S 3ds-dev`
- Install ninja: `dkp-pacman -S ninja` (or from https://ninja-build.org/)

**Windows (devkitPro MSYS2 or Command Prompt):**
```
build_3ds.bat
```

**Linux (or devkitPro MSYS2):**
```
./build_3ds.sh
```

Output: `pc/build3ds/bin/AnimalCrossing.3dsx` — runs in Azahar emulator or on real hardware via Homebrew Launcher.

## Known Issues (3DS Port)
- Terrible performance (work in progress)
- Wrong colors in certain areas
- Broken lighting
- Based on an older version of the original PC port

PRs welcome if you can help fix any of these!

This is a beta project — do not expect a finished product.
AI tools (Claude) were used in this project (PC port code only).
