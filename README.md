# Animal Crossing PC Port (3DS Edition)

A PC port of Animal Crossing (GameCube) with a work-in-progress Nintendo 3DS port.

My Discord Server for this Project: https://discord.gg/MM2wNdFwST

[![ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/O5O61BAUZL)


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
- Optional (for the `.cia`): `makerom` from [Project_CTR releases](https://github.com/3DSGuy/Project_CTR/releases) and `bannertool` from [3ds-bannertool releases](https://github.com/carstene1ns/3ds-bannertool/releases). Drop both on your PATH or into `$DEVKITPRO/tools/bin/`. Without them the build still works but only produces the `.elf` and `.3dsx`.

Side information: Dont use the normal build_3ds.sh/bat for building, its just for development and finding out how to improve performant. If you want to use that then you will have to patch out a lot!!!

**Windows (devkitPro MSYS2 or Command Prompt):**
```
build_release_3ds.bat
```

**Linux (or devkitPro MSYS2):**
```
./build_release_3ds.sh
```

Output: `pc/build3ds/bin/AnimalCrossing.3dsx` — runs in Azahar emulator or on real hardware via Homebrew Launcher. With `makerom`/`bannertool` installed you also get `AnimalCrossing.cia` for installing via FBI.


Save files are stored in `save/` using the standard GCI format, compatible with Dolphin emulator saves. Place a Dolphin GCI export in the save directory to import an existing save.

## License

The Nintendo 3DS port code is licensed under the **GNU GPL v2** (see
[GPL-2.0.txt](GPL-2.0.txt)). The original ac-decomp code is CC0, and the PC
port layer is MIT — see [LICENSE](LICENSE) for full details.

## Credits

This project would not be possible without the work of the [ACreTeam](https://github.com/ACreTeam) decompilation team. Their complete C decompilation of Animal Crossing is the foundation this port is built on.

## AI Notice

AI tools such as Claude, DeepSeek, MiniMax, Kimi and more were used in this project (PC port code only).

## FAQ

See [FAQ](FAQ.md) for more info.
