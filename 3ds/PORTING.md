# Animal Crossing — Nintendo 3DS port

Status: **bring-up / scaffolding**. Branch `3ds-port`, based on `armhf` (the
strictly-32-bit branch — the 3DS is 32-bit ARM, and the decomp casts pointers to
`u32`, so 64-bit bases like `arm64`/`x64` are out).

## Target

- **Primary:** New 3DS / New 2DS (4× ARM11 @ 804 MHz, ~124 MB usable). This is
  where we aim for playable framerates.
- **Stretch:** Old 3DS / 2DS (2× ARM11 @ 268 MHz, ~64 MB usable). Evaluated only
  after we have New-3DS numbers. RAM and the single usable CPU core are the walls.

## Toolchain

devkitPro: devkitARM + libctru + citro3d (+ citro2d for the bottom-screen UI).

```
sudo dkp-pacman -S 3ds-dev
source /etc/profile.d/devkit-env.sh      # sets $DEVKITPRO, $DEVKITARM
```

Build (once devkitPro is installed):

```
./build_3ds.sh
```

This configures CMake with `$DEVKITPRO/cmake/3DS.cmake` and the `PC_PLATFORM_3DS`
define, and produces a `.3dsx` (Homebrew Launcher) / `.cia` for testing.

## Emulator

Use **Azahar** (the maintained Citra successor; Lime3DS merged into it). Set the
system model to **Old 3DS** vs **New 3DS** to sanity-check both. Emulators run on
a fast PC CPU and tell you almost nothing about real framerate — validate
performance on hardware (or at least against the real clock budget).

## Architecture: where the port plugs in

The codebase already has a clean platform seam. We add a `PC_PLATFORM_3DS`
backend behind it; the SDL2/OpenGL path stays the default for desktop.

| Concern        | Desktop (today)            | 3DS backend                          |
|----------------|----------------------------|--------------------------------------|
| Platform hub   | `pc_platform.h` (SDL+GL)   | `#ifdef PC_PLATFORM_3DS` → libctru   |
| Window/flip    | `pc_vi.c`, SDL GL swap     | citro3d framebuffer + `C3D_FrameEnd` |
| Input          | `pc_pad.c` (SDL_GameCtrl)  | libctru `hid` (buttons, circle pad)  |
| Audio          | `pc_audio.c` (SDL audio)   | libctru `ndsp`                       |
| Timing         | `SDL_GetPerformanceCounter`| `svcGetSystemTick` / `osGetTime`     |
| File / disc    | host fopen on disc image   | romfs or SD (`sdmc:/`) disc image    |
| Graphics (GX)  | `pc_gx*.c` → OpenGL 3.3    | `pc_gx_c3d.c` → citro3d / PICA200    |

### The graphics core (the hard part)

The GameCube TEV combiner pipeline maps **naturally** onto the PICA200, which is
itself a fixed-function TEV combiner GPU (unlike GL, which forced us to *generate
GLSL*). Plan:

- Replace runtime GLSL generation (`pc_gx_tev.c`) with direct `C3D_TexEnv`
  configuration: GX TEV stage *i* → PICA200 TexEnv stage *i*.
- **Open question driving this:** PICA200 has **6** TexEnv stages; GX has 16, and
  our GL path already clamps to `PC_GX_MAX_TEV_STAGES = 3` and looks fine. The
  `PC_TEV_AUDIT` instrumentation (see below) measures the *real* requested stage
  count on drawn geometry to confirm 6 is enough. If anything exceeds 6 → a
  multi-pass fallback for those configs.
- Vertex shader: rewrite the single `default.vert` in **Picasso** assembly
  (`.v.pica`). Bounded — it's small.
- Resolution: top screen is 400×240, so the render-scale FBO path effectively
  becomes "render native"; fillrate is not the bottleneck.

### Dual screen opportunity

Top screen = game. Bottom touchscreen (citro2d) = map / inventory / the keyboard
typing UI (`pc_typing.c`, `pc_overlay.c`).

## TEV audit (prerequisite data)

Enabled by `-DPC_TEV_AUDIT` (CMake option `PC_TEV_AUDIT`, or `--tev-audit` to the
host build scripts). Logs the stage-count distribution of *actually drawn*
geometry to stdout. Run the host build, play through varied scenes (town, house,
shop, museum aquarium/bug rooms, beach, menus), and read off the max:

- max ≤ 6 → PICA200 covers AC natively, simple `C3D_TexEnv` backend.
- occasional 7–8 → mostly native + a multi-pass fallback for a few configs.
- frequently > 6 → multi-pass TEV is mandatory (a real Old-3DS perf concern).

## Host-coupling surface (measured)

The desktop-only / newlib-incompatible dependencies are tightly concentrated —
only three files, **no pthreads** (libctru threads + SDL handled it):

| Dependency                    | Files                          | 3DS plan                                          |
|-------------------------------|--------------------------------|---------------------------------------------------|
| `dlfcn` (dladdr / Dl_info)    | `pc_main.c`, `pc_platform.h`   | image range from linker symbols (`__start`/`__end`) |
| `elf.h` (Elf32_*)             | `pc_main.c`, `pc_platform.h`   | same — drop ELF self-scan                          |
| `signal` / VEH crash handler  | `pc_main.c`, `pc_platform.h`   | stub/disable initially (robustness, not function)  |
| `sys/mman` (mmap MAP_FIXED)   | `pc_os.c`, `pc_platform.h`     | 24 MB arena via `linearAlloc`/`malloc` — see below |

The `pc_image_base/end` range (from dladdr/elf) is used for "seg2k0 pointer
disambiguation" — telling EXE pointers apart from N64 segment addresses. The 3DS
linker exposes equivalent start/end symbols, so this is replaceable, not blocking.

`pc_os.c` maps the **24 MB main-RAM arena at a fixed base** (`MAP_FIXED_NOREPLACE`,
NULL fallback). 3DS can't fix arbitrary addresses; use `linearAlloc`. Verify
nothing depends on the exact base — and note 24 MB is a heavy chunk of Old-3DS's
~64 MB budget (comfortable on New 3DS).

## Sequenced task list

1. [x] Install devkitPro `3ds-dev`; confirm `$DEVKITPRO` set.
2. [ ] Collect `PC_TEV_AUDIT` numbers on the host build → decide TEV strategy.
3. [x] `build_3ds.sh` + `PC_PLATFORM_3DS` CMake gating configure, **compile all
       3902 TUs, link, and package a runnable `.3dsx`**. (citro3d/citro2d/ctru
       linked; SDL/GL/glad/version-script excluded.)
4. [x] Platform backend: `pc_platform.h` no longer leaks SDL/GL/libctru into game
       TUs; `src/3ds/pc_3ds_platform.c` wraps libctru (timing + citro3d frame).
       **`pc_3ds_main.c` now drives the real boot: OSInit → disc/assets →
       ac_entry → boot_main.** Whole game + runtime links into a 6.8 MB .3dsx.
5. [~] Runtime folded into 3DS build: pc_os/aram/mtx/misc/stubs/save/disc/dvd/
       assets/card/m_card/settings. GX/VI/PAD/AI + a few pc_* are no-op stubs
       (`pc_3ds_gx_stubs.c`, 138 fns) with typed globals (`pc_3ds_glue.c`) so the
       game boots with rendering/input/audio inert. Newlib fixes: jaudio mutex
       no-op, emu64 `mincore`, `string.h`/`stdarg.h`/`_STRING_H_` guard.
       NOT YET RUN (no emulator here) — expect a crash/hang partway since the
       stubs return nothing real. dlfcn/mman/signal still hollow.
6. [ ] `pc_gx_c3d.c`: replace the GX stubs — clear + one textured triangle, then
       TEV → `C3D_TexEnv`. Wire `VIWaitForRetrace` → present so frames show.
7. [ ] Vertex shader → Picasso; wire vertex submission from `pc_gx_flush_vertices`.
8. [ ] TEV → `C3D_TexEnv` (per audit outcome).
9. [ ] Texture upload path (GX tex formats → PICA200 tiled formats).
10. [ ] Input (hid), audio (ndsp), disc I/O from SD.
11. [ ] Memory budget pass; New-3DS profiling; then evaluate Old 3DS.

## Reality check

Configuring the build is step one of many — newlib lacks a lot of what the
desktop layer assumes (`dlfcn`, `mman`, POSIX signals, the VEH crash handler).
Expect a long "make it link" phase (task 5) before anything renders. The CPU/RAM
budget on Old 3DS may ultimately gate playability regardless of how clean the
graphics port is; New 3DS is the realistic primary target.
