#!/bin/bash
export SDL_AUDIODRIVER=dummy
export QT_QPA_PLATFORM=xcb
ROM=/home/dia/github/ACGC-PC-Port/pc/build3ds/bin/AnimalCrossing.3dsx
./azahar.AppImage --appimage-extract-and-run "$ROM" >/tmp/azahar_run.log 2>&1 &
echo "shot: $(ls -la /tmp/azahar_shot.png 2>/dev/null)"
