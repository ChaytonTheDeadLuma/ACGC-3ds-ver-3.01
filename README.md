# Animal Crossing PC Port (3DS Edition)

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


Save files are stored in `save/` using the standard GCI format, compatible with Dolphin emulator saves. Place a Dolphin GCI export in the save directory to import an existing save.

## License

The Nintendo 3DS port code is licensed under the **GNU GPL v2** (see
[GPL-2.0.txt](GPL-2.0.txt)). The original ac-decomp code is CC0, and the PC
port layer is MIT — see [LICENSE](LICENSE) for full details.

## Credits

This project would not be possible without the work of the [ACreTeam](https://github.com/ACreTeam) decompilation team. Their complete C decompilation of Animal Crossing is the foundation this port is built on.

## AI Notice

AI tools such as Claude were used in this project (PC port code only).

## FAQ

See [FAQ](FAQ.md) for more info.
