cmake_minimum_required(VERSION 3.16)
project(ac_pc C CXX)

# C standard is set per-source via COMPILE_OPTIONS (not CMAKE_C_STANDARD)
# because CMake appends the standard flag AFTER compile options, preventing
# decomp sources from overriding to gnu89. See "Per-source warning settings".
set(CMAKE_CXX_STANDARD 17)

# Decomp code relies on undefined behavior that GCC may exploit at -O1+.
# We use -O2 for performance but add flags to prevent UB-based miscompilation:
#   -fno-strict-aliasing  (already global) — type-punning through pointer casts
#   -fwrapv               (already global) — signed integer overflow wraps
#   -fno-delete-null-pointer-checks        — keep null checks after UB deref
#   -fno-lifetime-dse                      — don't optimize dead stores to dying objects
#   -fno-aggressive-loop-optimizations     — don't assume no UB in loop bounds
#   -fno-strict-overflow                   — pointer arithmetic overflow is defined
# If crashes occur, first try -O1, then -Og, then remove these lines for -O0.
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Release" CACHE STRING "Build type" FORCE)
endif()
set(CMAKE_C_FLAGS_RELEASE "-O2 -DNDEBUG -fno-delete-null-pointer-checks -fno-lifetime-dse -fno-aggressive-loop-optimizations -fno-strict-overflow")
set(CMAKE_CXX_FLAGS_RELEASE "-O2 -DNDEBUG -fno-delete-null-pointer-checks -fno-lifetime-dse -fno-aggressive-loop-optimizations -fno-strict-overflow")

# Options
option(PC_CONSOLE "Show console window (disables -mwindows, useful for debugging)" OFF)
option(PC_USE_GLES "Use OpenGL ES 3.2 instead of OpenGL 3.3" OFF)
option(PC_3DS_NO_DEBUG_TEXT "Disable debug text on 3DS bottom screen and perf.txt output (3DS only)" OFF)
option(PC_3DS_DEBUG_INFO "Build 3DS target with -g for gdb (Azahar stub) source-level debugging (3DS only). Game code still compiles at PC_3DS_GAME_OPT (default -O1)." OFF)
option(PC_TEV_AUDIT "Log TEV stage-count distribution on drawn geometry (3DS/PICA200 port feasibility)" OFF)
option(PC_PLATFORM_3DS "Build for Nintendo 3DS (devkitARM + citro3d) instead of SDL2/OpenGL" OFF)
option(PC_3DS_CIA "Package an installable .cia alongside the .3dsx (requires makerom + bannertool on PATH or in \$DEVKITPRO/tools/bin)" ON)

# Optimization level for the game/decomp sources on 3DS only. These are
# K&R-era sources relying on UB (see note above on -fno-* flags); -O1 is the
# known-good default. Raise to -O2 for more speed after hardware testing —
# GCC may exploit the UB differently at -O2 and crash on real hardware.
set(PC_3DS_GAME_OPT "-O1" CACHE STRING "Optimization for game/decomp sources on the 3DS target (default -O1).")

# =============================================================================
# 32-bit enforcement (required: JSystem casts pointers to u32)
# =============================================================================
if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR
        "This project MUST be built as 32-bit (pointer-to-u32 casts in JSystem).\n"
        "  Windows/MSYS2: Use the MINGW32 shell (not MINGW64)\n"
        "  Linux: Use a 32-bit toolchain, e.g.:\n"
        "    cmake .. -DCMAKE_C_COMPILER=i686-linux-gnu-gcc -DCMAKE_CXX_COMPILER=i686-linux-gnu-g++\n"
        "    OR: cmake .. -DCMAKE_TOOLCHAIN_FILE=../cmake/Toolchain-linux32.cmake")
endif()

# Allow mixed C/C++ linkage
set(CMAKE_C_EXTENSIONS ON)
set(CMAKE_CXX_EXTENSIONS ON)

# =============================================================================
# Compiler definitions
# =============================================================================
add_compile_definitions(
    TARGET_PC
    VERSION=0
    F3DEX_GBI_2
    NDEBUG
    BUGFIXES        # Fix OOB reads in letter scoring tables (m_mail_check_ovl.c).
    _LANGUAGE_C    # Required for N64 GBI/ultratypes headers
    PC_ENHANCEMENTS   # Optional visual improvements (MSAA, etc). Remove to get pure PC port.
    KEYBOARD_TYPING   # Physical keyboard typing in text editor. Remove for platforms without keyboards.
)

if(PC_TEV_AUDIT)
    add_compile_definitions(PC_TEV_AUDIT)
    message(STATUS "PC_TEV_AUDIT enabled: TEV stage-count histogram will print to stdout")
endif()

if(PC_PLATFORM_3DS)
    add_compile_definitions(PC_PLATFORM_3DS)
    # Touchscreen acts as the mouse pointer for menu/design interfaces.
    add_compile_definitions(MOUSE_INPUT)
    message(STATUS "PC_PLATFORM_3DS enabled: targeting Nintendo 3DS (libctru/citro3d). "
                   "SDL2/OpenGL backend disabled. (Port in progress — see 3ds/PORTING.md.)")
    if(PC_3DS_DEBUG_INFO)
        # Full debug info so gdb (Azahar stub) can use file:line breakpoints and
        # read variables in the game + port code. Bigger ELF, slower load.
        # (Optimization comes from PC_3DS_GAME_OPT for game sources, -O3 for PC code.)
        add_compile_options(-g)
    endif()
endif()

if(PC_PLATFORM_3DS AND PC_3DS_NO_DEBUG_TEXT)
    add_compile_definitions(PC_3DS_NO_DEBUG_TEXT)
    message(STATUS "PC_3DS_NO_DEBUG_TEXT enabled: bottom screen debug text and perf.txt suppressed.")
endif()

# _GNU_SOURCE: required only for pc_main.c (dladdr/Dl_info for image range detection).
# Do NOT define globally — it causes glibc to expose fsqrt(double) which conflicts
# with the game's f32 fsqrt(f32) declaration in libc64/math64.h.
if(UNIX AND NOT APPLE)
    set_source_files_properties(
        "${CMAKE_CURRENT_SOURCE_DIR}/src/pc_main.c"
        PROPERTIES COMPILE_DEFINITIONS "_GNU_SOURCE"
    )
endif()

# Common compiler flags (applied to all sources)
if(MSVC)
    add_compile_options(/W0)
else()
    add_compile_options(
        -fno-strict-aliasing
        -fwrapv
    )
    # On 32-bit x86 Linux, GCC defaults to x87 FPU which uses 80-bit extended
    # precision for ALL float ops. This causes angle interpolation to overshoot
    # (characters spin endlessly) because intermediate results don't match the
    # 32-bit precision the GameCube code expects. Force SSE2 math (proper 32/64-bit).
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "i[3-6]86" OR
       (CMAKE_SIZEOF_VOID_P EQUAL 4 AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86|X86"))
        add_compile_options(-msse2 -mfpmath=sse)
    endif()
endif()

# =============================================================================
# Include paths
# =============================================================================
set(DECOMP_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/..")

include_directories(
    ${DECOMP_ROOT}/include
    # NOTE: Do NOT add ${DECOMP_ROOT}/include/libc here!
    # Having both include/ and include/libc/ in the path breaks #include_next
    # chains in the decomp's shadow headers (e.g. libc/string.h). Without it,
    # #include "string.h" etc. resolve directly to system headers on PC.
    ${DECOMP_ROOT}/src
    # Project root needed for includes like "src/actor/npc/event/file.c_inc"
    ${DECOMP_ROOT}
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/lib/glad/include
    ${CMAKE_CURRENT_SOURCE_DIR}/lib/fixnes
    # .inc assets are loaded at runtime from disc image (no build/GAFE01_00 needed)
)

# =============================================================================
# Find SDL2  (desktop only — the 3DS backend uses libctru, no SDL/GL)
# =============================================================================
if(NOT PC_PLATFORM_3DS)
# Try system SDL2 first, then fall back to platform-specific locations
if(WIN32)
    set(SDL2_DIR "${CMAKE_CURRENT_SOURCE_DIR}/lib/SDL2/cmake" CACHE PATH "SDL2 cmake dir")
endif()
find_package(SDL2 QUIET)
if(NOT SDL2_FOUND)
    # Try pkg-config (works on both Linux and MSYS2)
    find_package(PkgConfig QUIET)
    if(PKG_CONFIG_FOUND)
        pkg_check_modules(SDL2 QUIET sdl2)
    endif()
endif()
if(NOT SDL2_FOUND)
    if(WIN32)
        # Windows-specific fallback paths
        # MSYS2 32-bit location
        set(SDL2_MSYS2_DIR "C:/msys64/mingw32")
        if(EXISTS "${SDL2_MSYS2_DIR}/include/SDL2/SDL.h")
            set(SDL2_FOUND TRUE)
            set(SDL2_INCLUDE_DIRS "${SDL2_MSYS2_DIR}/include/SDL2")
            set(SDL2_LIBRARIES "${SDL2_MSYS2_DIR}/lib/libSDL2.a")
        else()
            # Downloaded SDL2 MinGW dev package (32-bit)
            set(SDL2_DOWNLOAD_DIR "${DECOMP_ROOT}/../SDL2-2.30.10/i686-w64-mingw32")
            if(EXISTS "${SDL2_DOWNLOAD_DIR}/include/SDL2/SDL.h")
                set(SDL2_FOUND TRUE)
                set(SDL2_INCLUDE_DIRS "${SDL2_DOWNLOAD_DIR}/include/SDL2")
                set(SDL2_LIBRARIES "${SDL2_DOWNLOAD_DIR}/lib/libSDL2.a")
            else()
                # Last resort: vendored SDL2 in lib/
                set(SDL2_LOCAL_DIR "${CMAKE_CURRENT_SOURCE_DIR}/lib/SDL2")
                if(EXISTS "${SDL2_LOCAL_DIR}/include/SDL.h")
                    set(SDL2_FOUND TRUE)
                    set(SDL2_INCLUDE_DIRS "${SDL2_LOCAL_DIR}/include")
                    set(SDL2_LIBRARIES "${SDL2_LOCAL_DIR}/lib/libSDL2.a")
                endif()
            endif()
        endif()
    else()
        # Linux manual fallback: search 32-bit multiarch paths directly.
        # Needed when pkg-config returns the host (64-bit) SDL2 instead of the
        # 32-bit one, or when pkg-config is not installed.
        find_library(SDL2_MANUAL_LIB
            NAMES SDL2
            PATHS
                /usr/lib/i386-linux-gnu    # Debian/Ubuntu multiarch i386
                /usr/lib32                  # Fedora/Arch lib32
                /usr/lib/arm-linux-gnueabihf  # Debian/Ubuntu multiarch armhf
            NO_DEFAULT_PATH
        )
        if(SDL2_MANUAL_LIB)
            set(SDL2_FOUND TRUE)
            set(SDL2_LIBRARIES "${SDL2_MANUAL_LIB}")
            # Headers are architecture-independent; SDL2 always installs to /usr/include/SDL2
            set(SDL2_INCLUDE_DIRS "/usr/include/SDL2")
        endif()
        unset(SDL2_MANUAL_LIB CACHE)
    endif()

    if(NOT SDL2_FOUND)
        message(FATAL_ERROR
            "SDL2 not found!\n"
            "  Linux (x86):   sudo apt install libsdl2-dev:i386  (Debian/Ubuntu)\n"
            "                 sudo dnf install SDL2-devel.i686   (Fedora)\n"
            "  Linux (armhf): sudo apt install libsdl2-dev:armhf (Debian/Ubuntu)\n"
            "  Windows/MSYS2: pacman -S mingw-w64-i686-SDL2\n"
            "  Or download SDL2 development libraries to ${CMAKE_CURRENT_SOURCE_DIR}/lib/SDL2")
    endif()
endif()
include_directories(${SDL2_INCLUDE_DIRS})
message(STATUS "SDL2 include: ${SDL2_INCLUDE_DIRS}")
message(STATUS "SDL2 libraries: ${SDL2_LIBRARIES}")

# =============================================================================
# GLAD (OpenGL loader - generated by glad2)
# =============================================================================
if(PC_USE_GLES)
    add_library(glad STATIC
        ${CMAKE_CURRENT_SOURCE_DIR}/lib/glad/src/gles2.c
    )
    target_compile_definitions(glad PUBLIC PC_USE_GLES)
else()
    add_library(glad STATIC
        ${CMAKE_CURRENT_SOURCE_DIR}/lib/glad/src/gl.c
    )
endif()
target_include_directories(glad PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/lib/glad/include
)
endif() # NOT PC_PLATFORM_3DS (SDL2 + GLAD)

# =============================================================================
# Collect game source files
# =============================================================================
file(GLOB_RECURSE GAME_C_SOURCES CONFIGURE_DEPENDS
    "${DECOMP_ROOT}/src/*.c"
)
file(GLOB_RECURSE GAME_CXX_SOURCES CONFIGURE_DEPENDS
    "${DECOMP_ROOT}/src/*.cpp"
)

# Exclude files that conflict with PC port or are platform-specific
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/AUS/.*")  # AUS-specific versions

# Exclude all Dolphin SDK hardware abstraction (we replace with pc_*.c stubs)
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/dolphin/gx/.*")
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/dolphin/os/.*")
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/dolphin/vi/.*")
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/dolphin/pad/.*")
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/dolphin/card/.*")
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/dolphin/dvd/.*")
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/dolphin/ai/.*")
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/dolphin/ar/.*")
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/dolphin/dsp/.*")
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/dolphin/exi/.*")
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/dolphin/si/.*")
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/dolphin/db/.*")
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/dolphin/mtx/.*")
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/dolphin/base/.*")
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/dolphin/gba/.*")
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/dolphin/amcstubs/.*")
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/dolphin/OdemuExi2/.*")
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/dolphin/odenotstub/.*")

# Exclude PPC-specific runtime/compiler support (Metrowerks CodeWarrior)
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/TRK_MINNOW_DOLPHIN/.*")
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/Runtime\\.PPCEABI\\.H/.*")
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/MSL_C\\.PPCEABI\\.bare\\.H/.*")

# Bootdata: Include window/logo model display lists (gam_win1.c, gam_win2.c, gam_win3.c, logo_nin.c)
# These provide Gfx[] arrays used by initial_menu.c for UI windows and Nintendo logo.

# Include ALL data files now that .inc assets are extracted from ROM
# (build/GAFE01_00/include/ is in the include path)
file(GLOB_RECURSE DATA_C_SOURCES CONFIGURE_DEPENDS "${DECOMP_ROOT}/src/data/*.c")
list(APPEND GAME_C_SOURCES ${DATA_C_SOURCES})

# f_furniture.c #includes all 696 src/furniture/*.c files as a single TU (like GC build).
# Exclude the individual files to avoid duplicate symbol definitions.
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/src/furniture/.*")

# Exclude duplicate data files (subdirectory verbose versions conflict with top-level)
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/src/data/model/obj_e_boat/.*")

# Exclude template/include .c files that are #included from other files
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/ac_npc_shop_common\\.c$")
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/ac_animal_logo_misc\\.c$")
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/m_item_debug\\.c$")

# Exclude NPC anime data fragments (no headers, #included from other NPC files)
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/actor/npc/.*_anime\\.c$")

# Exclude Dolphin OS sources that conflict with PC stubs
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/osreport\\.c$")
# audio.c now included (jaudio_NES provides Na_* functions)

# Exclude Famicom/NES emulator (contains PPC inline assembly)
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/Famicom/.*")

# Exclude MSL_C library sources (using system libc on PC)
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/MSL_C/.*")

# jaudio_NES: Include audio engine, exclude GBA-specific files
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/jaudio_NES/internal/dsp_cardunlock\\.c$")
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/jaudio_NES/internal/dsp_GBAKey\\.c$")

# libc64: Include most files (qrand, math64, sleep, etc.)
# Exclude malloc.c (redefines system malloc/free which crashes CRT on PC)
# Keep __osMalloc.c (game code uses __osMalloc* directly via m_malloc.c)
# Exclude sprintf.c/aprintf.c (they need _Printf from libultra xprintf)
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/libc64/malloc\\.c$")
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/libc64/sprintf\\.c$")
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/libc64/aprintf\\.c$")

# libultra: Exclude most (we have pc_os.c replacements), but keep xprintf for libc64
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/libultra/.*")

# Exclude PPC-specific files
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/ReconfigBATs\\.c$")

# Exclude GC-specific entry point (PC has its own main)
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/executor\\.c$")

# ROM asset .inc files now available in build/GAFE01_00/include/assets/
# All previously-excluded files are now compiled with real data.

# Exclude ef_effect_lib.c (has no #includes, pure function definitions without type context)
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/ef_effect_lib\\.c$")

# Exclude m_card.c (needs Dolphin CARD system headers with non-standard include paths)
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/m_card\\.c$")

# Also filter C++ sources
list(FILTER GAME_CXX_SOURCES EXCLUDE REGEX ".*/AUS/.*")
list(FILTER GAME_CXX_SOURCES EXCLUDE REGEX ".*/dolphin/.*")
list(FILTER GAME_CXX_SOURCES EXCLUDE REGEX ".*/TRK_MINNOW_DOLPHIN/.*")
list(FILTER GAME_CXX_SOURCES EXCLUDE REGEX ".*/Runtime\\.PPCEABI\\.H/.*")
list(FILTER GAME_CXX_SOURCES EXCLUDE REGEX ".*/MSL_C\\.PPCEABI\\.bare\\.H/.*")
list(FILTER GAME_CXX_SOURCES EXCLUDE REGEX ".*/Famicom/.*")

# Re-include Famicom files (PPC asm guarded out with #ifndef TARGET_PC).
# Both platforms use the in-game NES emulator: ks_nes provides the game-side
# state/high-score structures and fixNES (pc/src/pc_nes_fixnes.c) does the
# actual emulation on desktop AND the 3DS port.
list(APPEND GAME_CXX_SOURCES
    ${DECOMP_ROOT}/src/static/Famicom/famicom.cpp
    ${DECOMP_ROOT}/src/static/Famicom/famicom_nesinfo.cpp
    ${DECOMP_ROOT}/src/static/Famicom/ks_nes_core.cpp
    ${DECOMP_ROOT}/src/static/Famicom/ks_nes_draw.cpp
)

# Exclude emu64_print.cpp (it's #included directly from emu64.c, not a standalone file)
list(FILTER GAME_CXX_SOURCES EXCLUDE REGEX ".*/emu64_print\\.cpp$")

# libjsys: jsyswrapper_ext.cpp and jsyswrapper_main.cpp are #included from jsyswrapper.cpp
# so exclude them from standalone compilation (just like emu64_utility.c)
list(FILTER GAME_CXX_SOURCES EXCLUDE REGEX ".*/jsyswrapper_ext\\.cpp$")
list(FILTER GAME_CXX_SOURCES EXCLUDE REGEX ".*/jsyswrapper_main\\.cpp$")

# =============================================================================
# PC port source files
# =============================================================================
if(PC_PLATFORM_3DS)
# 3DS backend (bring-up). The SDL/GL platform files (pc_main, pc_gx*, pc_vi,
# pc_audio, pc_pad, pc_overlay, pc_os, pc_keybindings, pc_model_viewer) are
# replaced by libctru/citro3d implementations under src/3ds/. Platform-neutral
# pc files are folded back in incrementally as they compile. See 3ds/PORTING.md.
set(PC_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/src/3ds/pc_3ds_main.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/3ds/pc_3ds_platform.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/3ds/pc_3ds_overlay.c   # free-screen mod API
    ${CMAKE_CURRENT_SOURCE_DIR}/src/3ds/pc_3ds_ui.c        # immediate-mode UI toolkit
    ${CMAKE_CURRENT_SOURCE_DIR}/src/3ds/pc_3ds_inventory.c # game inventory -> plain-C bridge
    ${CMAKE_CURRENT_SOURCE_DIR}/src/3ds/pc_3ds_submenu.c   # game submenu state -> render routing bridge
    ${CMAKE_CURRENT_SOURCE_DIR}/src/3ds/pc_3ds_keyboard.c  # 3DS system keyboard (swkbd)
    ${CMAKE_CURRENT_SOURCE_DIR}/src/3ds/pc_3ds_stubs.c
    # Platform-neutral pc_*.c folded back in as they're ported (see 3ds/PORTING.md):
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_os.c          # Dolphin OS: memory arena, timing
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_aram.c        # ARAM emulation
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_mtx.c         # matrix math
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_misc.c        # misc OS globals (__OSBusClock, ...)
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_stubs.c       # misc C stubs
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_stubs_cpp.cpp # misc C++ stubs
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_save_bswap.c  # save byteswap
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_mouse.c       # touchscreen == mouse (submenu/design UI)
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_disc.c        # disc image access
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_dvd.c         # DVD/file I/O
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_assets.c      # baked assets
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_card.c        # memory card
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_m_card.c      # memory card (game side)
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_settings.c    # settings (SDL apply-block gated out)
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_menu_util.c   # title/pause/settings menu helpers
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_text_draw.c   # text rendering for menus
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_settings_menu.c # in-game settings overlay
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_pause_menu.c  # pause overlay
    # 3DS bring-up glue: typed platform globals + no-op GX/VI/PAD/AI stubs so the
    # game links and boots with rendering/audio/input inert (replaced incrementally).
    ${CMAKE_CURRENT_SOURCE_DIR}/src/3ds/pc_3ds_glue.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/3ds/pc_3ds_glue_cpp.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/3ds/pc_3ds_gx.c        # GX->citro3d (geometry + matrices)
    ${CMAKE_CURRENT_SOURCE_DIR}/src/3ds/pc_3ds_tex.c       # GX textures -> C3D_Tex
    ${CMAKE_CURRENT_SOURCE_DIR}/src/3ds/pc_3ds_gx_stubs.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/3ds/pc_3ds_pad.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/3ds/pc_3ds_audio.c     # GC AI -> 3DS NDSP
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_nes_fixnes.c        # fixNES wrapper (GL gated out on 3DS)
)
else()
set(PC_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_main.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_gx.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_gx_tev.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_gx_texture.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_os.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_dvd.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_pad.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_typing.c
    ${DECOMP_ROOT}/src/static/dolphin/pad/Padclamp.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_card.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_vi.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_audio.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_aram.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_misc.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_mtx.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_m_card.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_save_bswap.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_model_viewer.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_texture_pack.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_settings.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_pause_menu.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_settings_menu.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_menu_util.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_text_draw.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_keybindings.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_overlay.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_nes_fixnes.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_stubs.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_stubs_cpp.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_assets.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/pc_disc.c
)
endif()

# =============================================================================
# fixNES — vendored NES emulator (MIT License, by FIX94)
# =============================================================================
set(FIXNES_DIR ${CMAKE_CURRENT_SOURCE_DIR}/lib/fixnes)
file(GLOB FIXNES_MAPPER_SOURCES ${FIXNES_DIR}/mapper/*.c)
set(FIXNES_SOURCES
    ${FIXNES_DIR}/cpu.c
    ${FIXNES_DIR}/ppu.c
    ${FIXNES_DIR}/apu.c
    ${FIXNES_DIR}/mem.c
    ${FIXNES_DIR}/input.c
    ${FIXNES_DIR}/mapper.c
    ${FIXNES_DIR}/mapperList.c
    ${FIXNES_DIR}/vrc_irq.c
    ${FIXNES_DIR}/audio.c
    ${FIXNES_DIR}/fm2play.c
    ${FIXNES_DIR}/audio_fds.c
    ${FIXNES_DIR}/audio_mmc5.c
    ${FIXNES_DIR}/audio_vrc6.c
    ${FIXNES_DIR}/audio_vrc7.c
    ${FIXNES_DIR}/audio_n163.c
    ${FIXNES_DIR}/audio_s5b.c
    ${FIXNES_MAPPER_SOURCES}
)
# fixNES compile flags: optimize for performance (third-party code, no decomp UB),
# enable inlining (critical for cycle-by-cycle emulation), lower APU frequency
set_source_files_properties(${FIXNES_SOURCES}
    PROPERTIES
    COMPILE_OPTIONS "-w;-O2"
    COMPILE_DEFINITIONS "COL_TEX_BSWAP;COL_GL_BSWAP;DO_INLINE_ATTRIBS=1"
)
# Also optimize the fixNES wrapper (frame loop is hot)
# Note: DO NOT set DO_INLINE_ATTRIBS here — the always_inline functions (cpuCycle etc)
# are in separate TUs and can't be inlined across files. They'll be inlined within
# their own .c files where -O2 + DO_INLINE_ATTRIBS is set.
set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/src/pc_nes_fixnes.c
    PROPERTIES
    COMPILE_OPTIONS "-Wall;-Wextra;-O2;-Wno-unused-parameter"
    COMPILE_DEFINITIONS ""
)

# Rename game's main() to ac_entry() to avoid conflict with PC main() and game_main(GAME*)
set_source_files_properties(
    "${DECOMP_ROOT}/src/main.c"
    PROPERTIES COMPILE_DEFINITIONS "main=ac_entry"
)

# Rename boot.c's main() to avoid conflict with PC main()
set_source_files_properties(
    "${DECOMP_ROOT}/src/static/boot.c"
    PROPERTIES COMPILE_DEFINITIONS "main=boot_main"
)

# Exclude emu64_utility.c (it's #included from emu64.c, not a standalone file)
list(FILTER GAME_C_SOURCES EXCLUDE REGEX ".*/emu64_utility\\.c$")

# jaudio_NES C files use nullptr: define it as NULL for C compilation on PC.
# Generator expression ensures this only applies to C files (C++ has nullptr natively).
add_compile_options($<$<COMPILE_LANGUAGE:C>:-Dnullptr=NULL>)

# =============================================================================
# Per-source warning settings & GCC compatibility
# =============================================================================
# Decomp code uses K&R-style empty parameter lists: void f() {} with prototype
# void f(int, int). In C99/C11 () means "no args" → type conflict. In gnu89
# () means "unspecified args" → compatible. Use gnu89 for all decomp C sources.
# -fpermissive: on GCC 12+ also downgrades unnamed-param errors to warnings;
# on GCC <12 it's silently ignored for C (unnamed params fixed in source).
if(PC_PLATFORM_3DS)
    set(DECOMP_C_WARN_FLAGS "-w;-std=gnu89;-fpermissive;${PC_3DS_GAME_OPT}")
    set(DECOMP_CXX_WARN_FLAGS "-w;-fpermissive;${PC_3DS_GAME_OPT}")
else()
    set(DECOMP_C_WARN_FLAGS "-w;-std=gnu89;-fpermissive")
    set(DECOMP_CXX_WARN_FLAGS "-w;-fpermissive")
endif()
set_source_files_properties(${GAME_C_SOURCES}
    PROPERTIES COMPILE_OPTIONS "${DECOMP_C_WARN_FLAGS}"
)

# These .c files contain C++ code (classes, namespaces, ::) — compile as C++.
# Must override COMPILE_OPTIONS to use CXX flags (no -std=gnu89).
set_source_files_properties(
    "${DECOMP_ROOT}/src/static/libforest/emu64/emu64.c"
    "${DECOMP_ROOT}/src/static/jaudio_NES/internal/ja_calc.c"
    "${DECOMP_ROOT}/src/static/jaudio_NES/internal/jammain_2.c"
    "${DECOMP_ROOT}/src/static/jaudio_NES/game/game64.c"
    PROPERTIES LANGUAGE CXX COMPILE_OPTIONS "${DECOMP_CXX_WARN_FLAGS}"
)

# jaudio_NES and libforest decomp files contain PC-port additions using C99/C11
# features (for-loop declarations, declarations after labels). Override all of them
# to gnu11. Files already set to LANGUAGE CXX above are unaffected (CXX wins).
if(PC_PLATFORM_3DS)
    set(DECOMP_C11_WARN_FLAGS "-w;-std=gnu11;-fpermissive;${PC_3DS_GAME_OPT}")
else()
    set(DECOMP_C11_WARN_FLAGS "-w;-std=gnu11;-fpermissive")
endif()
file(GLOB _JAUDIO_C_FILES
    "${DECOMP_ROOT}/src/static/jaudio_NES/game/*.c"
    "${DECOMP_ROOT}/src/static/jaudio_NES/internal/*.c"
    "${DECOMP_ROOT}/src/static/libforest/emu64/*.c"
)
set_source_files_properties(${_JAUDIO_C_FILES}
    PROPERTIES COMPILE_OPTIONS "${DECOMP_C11_WARN_FLAGS}"
)

# Other decomp .c files with PC-port additions that use C99/C11 features
# (for-loop declarations etc). gnu89 rejects these, so override to gnu11.
set(DECOMP_C11_EXTRA_FILES
    "${DECOMP_ROOT}/src/actor/ac_animal_logo.c"
    "${DECOMP_ROOT}/src/famicom_emu.c"
)
set_source_files_properties(${DECOMP_C11_EXTRA_FILES}
    PROPERTIES COMPILE_OPTIONS "${DECOMP_C11_WARN_FLAGS}"
)

set_source_files_properties(${GAME_CXX_SOURCES}
    PROPERTIES COMPILE_OPTIONS "${DECOMP_CXX_WARN_FLAGS}"
)

# emu64.c is the RSP/GX microcode interpreter — the single hottest CPU path on
# the 3DS (game logic + geometry transform). Desktop builds it at -O2 with the
# same GCC; keep that here. (LANGUAGE CXX is set above; re-setting
# COMPILE_OPTIONS also drops the -std=gnu11-as-C++ warning from the jaudio glob.)
if(PC_PLATFORM_3DS)
    set_source_files_properties(
        "${DECOMP_ROOT}/src/static/libforest/emu64/emu64.c"
        PROPERTIES COMPILE_OPTIONS "-O2;-w;-fpermissive"
    )
endif()

# PC port code: enable warnings to catch bugs in code we control
set(PC_C_SOURCES ${PC_SOURCES})
list(FILTER PC_C_SOURCES EXCLUDE REGEX "\\.cpp$")
set(PC_CXX_SOURCES ${PC_SOURCES})
list(FILTER PC_CXX_SOURCES INCLUDE REGEX "\\.cpp$")
# Note: -Wno-comment/-Wno-unused-function/-Wno-builtin-declaration-mismatch suppress
# warnings from decomp headers (types.h, gfxprint.h, OSRtc.h, libultra.h) that we can't modify.
set(PC_WARN_SUPPRESS "-Wno-unused-parameter;-Wno-sign-compare;-Wno-comment;-Wno-unused-function;-Wno-builtin-declaration-mismatch")
set_source_files_properties(${PC_C_SOURCES}
    PROPERTIES COMPILE_OPTIONS "-O3;-std=gnu11;-Wall;-Wextra;${PC_WARN_SUPPRESS}"
)
set_source_files_properties(${PC_CXX_SOURCES}
    PROPERTIES COMPILE_OPTIONS "-O3;-Wall;-Wextra;${PC_WARN_SUPPRESS};-fpermissive"
)

# 3DS GX backend (geometry capture + transform + frustum culling): the per-frame
# hot path on the 3DS just as pc_gx.c is on desktop. Keep -O3 for tight vertex
# loops (strip/fan conversion, per-vertex colour resolve, matrix multiply).
if(PC_PLATFORM_3DS)
    set_source_files_properties(
        ${CMAKE_CURRENT_SOURCE_DIR}/src/3ds/pc_3ds_gx.c
        PROPERTIES COMPILE_OPTIONS "-O3;-std=gnu11;-Wall;-Wextra;${PC_WARN_SUPPRESS}"
    )
    # 3DS texture upload + PICA tiling: equivalent of pc_gx_texture.c on desktop.
    # The tile_rgba inner loop is the hottest code path on new-area loads.
    set_source_files_properties(
        ${CMAKE_CURRENT_SOURCE_DIR}/src/3ds/pc_3ds_tex.c
        PROPERTIES COMPILE_OPTIONS "-O3;-std=gnu11;-Wall;-Wextra;${PC_WARN_SUPPRESS}"
    )
    # 3DS platform layer: draw dispatch, ring-buffer memcpy, batch merging.
    set_source_files_properties(
        ${CMAKE_CURRENT_SOURCE_DIR}/src/3ds/pc_3ds_platform.c
        PROPERTIES COMPILE_OPTIONS "-O3;-std=gnu11;-Wall;-Wextra;${PC_WARN_SUPPRESS}"
    )
endif()

# =============================================================================
# Windows resource file (sets process name in Task Manager)
# =============================================================================
if(WIN32)
    set(RC_FILE "${CMAKE_CURRENT_SOURCE_DIR}/res/app.rc")
endif()

# =============================================================================
# Build executable
# =============================================================================
add_executable(ac_pc
    ${PC_SOURCES}
    ${FIXNES_SOURCES}
    ${GAME_C_SOURCES}
    ${GAME_CXX_SOURCES}
    ${RC_FILE}
)

if(PC_PLATFORM_3DS)
    # libctru/citro3d stack (citro2d → citro3d → ctru ordering matters)
    target_link_libraries(ac_pc citro2d citro3d ctru m)

    # Compile the Picasso vertex shader and embed it (exposes vshader_shbin[] +
    # vshader_shbin_size via a generated vshader_shbin.h).
    enable_language(ASM)
    ctr_add_shader_library(vshader ${CMAKE_CURRENT_SOURCE_DIR}/src/3ds/vshader.v.pica)
    dkp_add_embedded_binary_library(vshader_shbin vshader)
    target_link_libraries(ac_pc vshader_shbin)
else()
# Link SDL2 without SDL2main (we define SDL_MAIN_HANDLED)
if(TARGET SDL2::SDL2)
    target_link_libraries(ac_pc glad SDL2::SDL2)
else()
    list(FILTER SDL2_LIBRARIES EXCLUDE REGEX "SDL2main")
    target_link_libraries(ac_pc glad ${SDL2_LIBRARIES})
endif()

if(WIN32)
    target_link_libraries(ac_pc opengl32 winmm imm32 version setupapi)
elseif(PC_USE_GLES)
    target_link_libraries(ac_pc dl pthread m)
    find_library(GLESV2_LIB GLESv2)
    if(GLESV2_LIB)
        target_link_libraries(ac_pc ${GLESV2_LIB})
    endif()
else()
    find_package(OpenGL REQUIRED)
    target_link_libraries(ac_pc OpenGL::GL dl pthread m)
endif()
endif()

if(NOT WIN32 AND NOT PC_PLATFORM_3DS)
    # Hide game's operator new/delete from shared libraries. On Linux, ELF symbol
    # interposition causes SDL/Mesa/ALSA threads to use JKRHeap's allocator which
    # isn't thread-safe and crashes. This version script keeps them binary-local.
    # (3DS is a static ELF with no shared libs — not needed.)
    target_link_options(ac_pc PRIVATE
        "LINKER:--version-script=${CMAKE_CURRENT_SOURCE_DIR}/version_script.lds"
    )
endif()

# Decomp headers define functions as bare `inline` (not `static inline`). In gnu89
# mode each TU may emit an out-of-line copy → multiple definition errors on older ld.
# GCC 13/x86 ld is lenient; GCC 10/ARM ld is strict. Allow duplicates like x86 does.
target_link_options(ac_pc PRIVATE "LINKER:--allow-multiple-definition")

set_target_properties(ac_pc PROPERTIES
    OUTPUT_NAME "AnimalCrossing"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

# 3DS: turn the linked ELF into a Homebrew Launcher .3dsx (runnable in Azahar / on
# hardware) and, when makerom + bannertool are available, an installable .cia.
# The .3dsx / .cia get an SMDH metadata header (icon + title/description/author)
# built from 3ds/Logov2.png so they show a logo in Homebrew Launcher / Azahar.
# The .cia banner (top-screen image in the Home menu) uses 3ds/banner.png, which
# is the normal logo scaled for the 256x128 banner slot.
if(PC_PLATFORM_3DS)
    add_custom_command(TARGET ac_pc POST_BUILD
        COMMAND "$ENV{DEVKITPRO}/tools/bin/smdhtool"
                --create
                "Animal Crossing GC"
                "Animal Crossing Port from the Gamecube to the 3ds"
                "Dia <3"
                "${CMAKE_CURRENT_SOURCE_DIR}/../3ds/Logov2.png"
                "${CMAKE_BINARY_DIR}/bin/AnimalCrossing.smdh"
        COMMAND "$ENV{DEVKITPRO}/tools/bin/3dsxtool"
                --smdh=${CMAKE_BINARY_DIR}/bin/AnimalCrossing.smdh
                "$<TARGET_FILE:ac_pc>"
                "${CMAKE_BINARY_DIR}/bin/AnimalCrossing.3dsx"
        COMMENT "Creating AnimalCrossing.smdh + AnimalCrossing.3dsx"
        VERBATIM
    )

    # makerom / bannertool are not shipped by devkitPro — look for them on PATH
    # or in $DEVKITPRO/tools/bin (drop prebuilt binaries there).
    if(PC_3DS_CIA)
        set(_ctr_paths "$ENV{DEVKITPRO}/tools/bin")
        find_program(PC_3DS_BANNERTOOL bannertool PATHS "${_ctr_paths}")
        find_program(PC_3DS_MAKEROM makerom PATHS "${_ctr_paths}")

        if(PC_3DS_BANNERTOOL AND PC_3DS_MAKEROM)
            add_custom_command(TARGET ac_pc POST_BUILD
                COMMAND "${PC_3DS_BANNERTOOL}" makebanner
                        -i "${CMAKE_CURRENT_SOURCE_DIR}/../3ds/banner.png"
                        -a "${CMAKE_CURRENT_SOURCE_DIR}/../3ds/banner.wav"
                        -o "${CMAKE_BINARY_DIR}/bin/AnimalCrossing.bnr"
                COMMAND "${PC_3DS_MAKEROM}" -f cia
                        -o "${CMAKE_BINARY_DIR}/bin/AnimalCrossing.cia"
                        -rsf "${CMAKE_CURRENT_SOURCE_DIR}/../3ds/AnimalCrossing.rsf"
                        -target t
                        -exefslogo
                        -elf "$<TARGET_FILE:ac_pc>"
                        -icon "${CMAKE_BINARY_DIR}/bin/AnimalCrossing.smdh"
                        -banner "${CMAKE_BINARY_DIR}/bin/AnimalCrossing.bnr"
                COMMENT "Creating AnimalCrossing.cia"
                VERBATIM
            )
        else()
            set(_cia_missing "")
            if(NOT PC_3DS_MAKEROM)
                string(APPEND _cia_missing "makerom")
            endif()
            if(NOT PC_3DS_BANNERTOOL)
                if(_cia_missing)
                    string(APPEND _cia_missing " and ")
                endif()
                string(APPEND _cia_missing "bannertool")
            endif()
            message(WARNING
                "PC_3DS_CIA is ON but ${_cia_missing} could not be found. Skipping "
                "the .cia (the .3dsx is still built).\n"
                "  Get makerom and bannertool from the Project_CTR / bannertool "
                "releases and either add them to PATH or copy them into "
                "$ENV{DEVKITPRO}/tools/bin/.")
            unset(_cia_missing)
        endif()
    endif()
endif()

# Copy shader files to output directory (loaded at runtime, with embedded fallback)
# Desktop only — 3DS uses a Picasso-compiled .pica vertex shader (added later).
if(NOT PC_PLATFORM_3DS)
add_custom_command(TARGET ac_pc POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/bin/shaders"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/shaders/default.vert"
        "${CMAKE_CURRENT_SOURCE_DIR}/shaders/default.frag"
        "${CMAKE_BINARY_DIR}/bin/shaders/"
    COMMENT "Copying shader files to bin/shaders/"
)
endif()

# Copy SDL2.dll next to executable so users don't need it on PATH
if(WIN32)
    find_file(SDL2_DLL_PATH SDL2.dll PATHS
        "${SDL2_MSYS2_DIR}/bin"
        "${SDL2_DOWNLOAD_DIR}/bin"
        "${SDL2_LOCAL_DIR}/bin"
        "$ENV{MINGW_PREFIX}/bin"
    )
    if(SDL2_DLL_PATH)
        add_custom_command(TARGET ac_pc POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${SDL2_DLL_PATH}" "${CMAKE_BINARY_DIR}/bin/"
            COMMENT "Copying SDL2.dll to bin/"
        )
    endif()
endif()

# Static link MinGW runtime (no libgcc_s_dw2-1.dll, libstdc++-6.dll, libwinpthread-1.dll)
# Strip version.o from winpthread to prevent its version resource from overriding app.rc
if(MINGW)
    find_file(WINPTHREAD_LIB libwinpthread.a PATHS ${CMAKE_C_IMPLICIT_LINK_DIRECTORIES} /mingw32/lib NO_DEFAULT_PATH)
    if(NOT WINPTHREAD_LIB)
        find_file(WINPTHREAD_LIB libwinpthread.a)
    endif()
    set(WINPTHREAD_STRIPPED "${CMAKE_CURRENT_BINARY_DIR}/libwinpthread_stripped.a")
    if(WINPTHREAD_LIB AND NOT EXISTS "${WINPTHREAD_STRIPPED}")
        file(COPY_FILE ${WINPTHREAD_LIB} ${WINPTHREAD_STRIPPED})
        execute_process(COMMAND ${CMAKE_AR} d "${WINPTHREAD_STRIPPED}" version.o)
        message(STATUS "Stripped version.o from winpthread: ${WINPTHREAD_STRIPPED}")
    endif()
    target_link_options(ac_pc PRIVATE -static-libgcc -static-libstdc++ -Wl,-Bstatic,--whole-archive "${WINPTHREAD_STRIPPED}" -Wl,-Bdynamic,--no-whole-archive)
endif()

# Hide console window on Windows (GUI subsystem)
# Use -DPC_CONSOLE=ON to keep the console visible for debugging
if(WIN32 AND NOT PC_CONSOLE)
    target_link_options(ac_pc PRIVATE -mwindows)
endif()

# =============================================================================
# Install rules (cmake --install . --prefix <dest>)
# =============================================================================
install(TARGETS ac_pc RUNTIME DESTINATION bin)
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/shaders/"
    DESTINATION bin/shaders
    FILES_MATCHING PATTERN "*.vert" PATTERN "*.frag"
)
