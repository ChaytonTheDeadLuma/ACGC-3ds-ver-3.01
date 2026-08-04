#!/bin/bash
# 3ds/gdb.sh - attach arm-none-eabi-gdb to the 3DS GDB stub (Luma3DS Rosalina).
#
# On the 3DS (one-time): launch the game, open the Rosalina menu (L+Down+Select),
# go to "Debugger" and set the ARM11 stub to ON. It then listens on TCP port 15454.
#
# Usage:
#   ./3ds/gdb.sh            # interactive: connect, then drive gdb yourself
#   ./3ds/gdb.sh bt         # batch: continue until fault/break, print backtrace
set -e
source /etc/profile.d/devkit-env.sh 2>/dev/null || true
GDB="$DEVKITARM/bin/arm-none-eabi-gdb"
ELF="$(cd "$(dirname "$0")/.." && pwd)/pc/build3ds/bin/AnimalCrossing.elf"
PORT=4003
IP=192.168.178.40
[ -f "$ELF" ] || { echo "ELF not found: $ELF (build first)"; exit 1; }

if [ "$1" = "bt" ]; then
    # Break at OSInit, step over the arena alloc, report where execution sits.
    exec "$GDB" -q "$ELF" \
        -ex "set pagination off" -ex "set confirm off" \
        -ex "target remote $IP:$PORT" \
        -ex "break OSInit" -ex "continue" \
        -ex "echo \n== at OSInit ==\n" -ex "bt" \
        -ex "next 20" -ex "echo \n== arena state ==\n" \
        -ex "print arena_memory" -ex "print pc_arena_base"
else
    exec "$GDB" -q "$ELF" \
        -ex "set pagination off" \
        -ex "target remote $IP:$PORT"
fi
