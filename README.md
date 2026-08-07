# Animal Crossing PC Port (3DS Edition)

A PC port of Animal Crossing (GameCube) with a work-in-progress Nintendo 3DS port.

## How to use it?
- Have a modded 3ds
- Grab the newest release
- Put the .3dsx file into the 3ds folder of your sdcard ( You can also put it into a subfolder if you want)
- Create a rom folder next to it
- Put your Animal Crossing rom file into that folder. It needs to be the US version and cant be a rvz file currently!

## Compiling 
### Nintendo 3DS (Windows/Linux)

**Prerequisites:**
- Install devkitPro from https://devkitpro.org/wiki/Getting_Started
- Install the 3DS development packages: `dkp-pacman -S 3ds-dev`
- Install ninja: `dkp-pacman -S ninja` (or from https://ninja-build.org/)

Side information: Dont use the normal build_3ds.sh/bat for building, its just for development and finding out how to improve performant. If you want to use that then you will have to patch out a lot!!!

**Windows (devkitPro MSYS2 or Command Prompt):**
```
build_release_3ds.bat
```

**Linux (or devkitPro MSYS2):**
```
./build_release_3ds.sh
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
