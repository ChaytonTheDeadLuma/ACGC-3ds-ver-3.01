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

## Controls

Keyboard bindings are customizable via `keybindings.ini` (next to the executable). Mouse buttons (Mouse1/Mouse2/Mouse3) can also be assigned.

### Keyboard (defaults)

| Key | Action |
|-----|--------|
| WASD | Move (left stick) |
| Arrow Keys | Camera (C-stick) |
| Space | A button |
| Left Shift | B button |
| Enter | Start |
| X | X button |
| Y | Y button |
| Q / E | L / R triggers |
| Z | Z trigger |
| I / J / K / L | D-pad (up/left/down/right) |

### Gamepad

SDL2 game controllers are supported with automatic hotplug detection. Button mapping follows the standard GameCube layout.

## Command Line Options

| Flag | Description |
|------|-------------|
| `--verbose` | Enable diagnostic logging |
| `--no-framelimit` | Disable frame limiter (unlocked FPS) |
| `--model-viewer [index]` | Launch debug model viewer (structures, NPCs, fish) |
| `--time HOUR` | Override in-game hour (0-23) |

## Settings

Graphics settings are stored in `settings.ini` and can be edited manually or through the in-game options menu:

- Resolution (up to 4K)
- Fullscreen toggle
- VSync
- MSAA (anti-aliasing)
- Texture Loading/Caching (No need to enable if you aren't using a texture pack)

## Texture Packs

Custom textures can be placed in `texture_pack/`. Dolphin-compatible format (XXHash64, DDS).

I highly recommend the following texture pack from the talented artists of Animal Crossing community.

[HD Texture Pack](https://forums.dolphin-emu.org/Thread-animal-crossing-hd-texture-pack-version-23-feb-22nd-2026)

## Save Data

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
