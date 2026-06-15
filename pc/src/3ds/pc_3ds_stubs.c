/* pc_3ds_stubs.c - minimal Dolphin symbols referenced by the game (often from
 * C++ global constructors) that normally live in the desktop pc_*.c files
 * excluded from the 3DS build. Filled in / replaced with real 3DS backends as
 * bring-up proceeds (see 3ds/PORTING.md). */
#include "types.h"

/* Controller rumble — no motor wired on 3DS yet. (from pc_pad.c, still excluded) */
void PADControlMotor(s32 chan, u32 command) {
    (void)chan; (void)command;
}
