#!/bin/sh
/opt/devkitpro/devkitARM/bin/arm-none-eabi-gdb -ex "target remote :4001" ./pc/build3ds/bin/AnimalCrossing.elf
