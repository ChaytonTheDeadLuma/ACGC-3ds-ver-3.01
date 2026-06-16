/* pc_3ds_gx.c - GX -> citro3d backend (starting point).
 *
 * This is "decomp-side": it sees the GX/GC types and talks to citro3d ONLY
 * through the collision-free pc_3ds_backend.h wrappers (never <3ds.h> directly),
 * so libctru's symbols never meet libultra/dolphin in one TU.
 *
 * Step 1-2 (3ds/PORTING.md #2): present the frame and honour the GX copy-clear
 * colour, so the top screen shows the game's real clear colour instead of black.
 * Geometry/TEV come next; until then the screen is a flat cleared frame.
 *
 * NOTE: every function implemented here must be removed from the generated
 * pc_3ds_gx_stubs.c to avoid duplicate definitions.
 */
#include "pc_platform.h"
#include "pc_3ds_backend.h"

/* Matches the dolphin GXColor layout (4-byte struct, passed in r0). */
typedef struct { u8 r, g, b, a; } GXColor;

extern u32 pc_frame_counter;  /* defined in pc_3ds_glue.c */

/* --- Frame present (the game's render loop calls VIWaitForRetrace each frame) --- */
static u32 s_retrace_count = 0;

void GXSetCopyClear(GXColor clear_clr, u32 clear_z) {
    (void)clear_z;
    /* pc_plat_set_clear_color wants 0xRRGGBBAA */
    u32 rgba = ((u32)clear_clr.r << 24) | ((u32)clear_clr.g << 16) |
               ((u32)clear_clr.b << 8)  |  (u32)clear_clr.a;
    pc_plat_set_clear_color(rgba);
}

void VIWaitForRetrace(void) {
    /* Pump input; START requests quit (handled in pc_3ds_main.c). */
    if (!pc_platform_poll_events()) {
        g_pc_running = 0;
        return;
    }

    /* Self-contained frame for now: clear to the GX copy-clear colour and
     * present. Once GXBegin/End vertex submission lands, the frame will be
     * opened at the start of the game frame and geometry drawn in between. */
    pc_plat_frame_begin();
    pc_plat_draw_test();   /* bring-up: prove the vertex pipeline (remove once GX geometry lands) */
    pc_plat_frame_end();

    s_retrace_count++;
    pc_frame_counter++;
}

u32 VIGetRetraceCount(void) { return s_retrace_count; }
