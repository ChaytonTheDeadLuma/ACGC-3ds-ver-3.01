@echo off
REM build_3ds.bat - Build the Animal Crossing port for Nintendo 3DS (Windows)
REM
REM Prerequisites:
REM   1. Install devkitPro from https://devkitpro.org/wiki/Getting_Started
REM   2. Open "devkitPro MSYS2" shell OR a Command Prompt with devkitPro in PATH
REM   3. Run: build_3ds.bat
REM
REM Output (in pc\build3ds\bin): AnimalCrossing.elf and AnimalCrossing.3dsx

setlocal enabledelayedexpansion

REM --- Locate devkitPro ---
if "%DEVKITPRO%"=="" (
    if exist "C:\devkitpro" (
        set DEVKITPRO=C:\devkitpro
    ) else (
        echo Error: DEVKITPRO is not set and C:\devkitpro was not found.
        echo   Install devkitPro from: https://devkitpro.org/wiki/Getting_Started
        echo   Make sure to install the 3ds-dev package using (in devkitPro MSYS2):
        echo     dkp-pacman -S 3ds-dev
        pause
        exit /b 1
    )
)

set TOOLCHAIN=%DEVKITPRO%\cmake\3DS.cmake
if not exist "%TOOLCHAIN%" (
    echo Error: 3DS CMake toolchain not found at %TOOLCHAIN%
    echo   Make sure the 3ds-dev / devkitpro-cmake packages are installed.
    pause
    exit /b 1
)

REM Check for ninja
where ninja >nul 2>&1
if errorlevel 1 (
    echo Error: ninja not found. Install it from: https://ninja-build.org/
    echo   Or use the devkitPro MSYS2 shell and run: dkp-pacman -S ninja
    pause
    exit /b 1
)

set SCRIPT_DIR=%~dp0
set BUILD_DIR=%SCRIPT_DIR%pc\build3ds
set BIN_DIR=%BUILD_DIR%\bin

if not exist "%BUILD_DIR%" mkdir "%BUILD_DIR%"

echo === Configuring CMake (Nintendo 3DS / devkitARM) ===
cmake -S "%SCRIPT_DIR%pc" -B "%BUILD_DIR%" -G "Ninja" -DCMAKE_TOOLCHAIN_FILE="%TOOLCHAIN%" -DPC_PLATFORM_3DS=ON

echo === Building ===
ninja -C "%BUILD_DIR%"

if not exist "%BIN_DIR%\rom" mkdir "%BIN_DIR%\rom"

echo.
echo === Build complete! ===
echo   ELF:  %BIN_DIR%\AnimalCrossing.elf
echo   3DSX: %BIN_DIR%\AnimalCrossing.3dsx
echo.
echo Run in Azahar emulator or on real hardware via Homebrew Launcher.
echo.
pause
