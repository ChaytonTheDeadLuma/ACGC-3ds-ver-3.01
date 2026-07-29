#!/bin/sh
/opt/devkitpro/devkitARM/bin/arm-none-eabi-gdb -ex "target remote :24689" ./pc/build3ds/bin/AnimalCrossing.elf
