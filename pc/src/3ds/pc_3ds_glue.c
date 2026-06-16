/* pc_3ds_glue.c - definitions of the platform globals normally provided by the
 * excluded SDL/GL pc_*.c files (pc_main.c, pc_vi.c, pc_gx_texture.c, ...).
 * Types come from the project headers so they stay in sync with every caller.
 * Behavioural defaults are conservative bring-up values; real values arrive when
 * the corresponding backends are ported (see 3ds/PORTING.md). */
#include "pc_platform.h"
#include "pc_typing.h"
#include "types.h"

/* --- window / framebuffer geometry (top screen) --- */
int g_pc_window_w = 400;
int g_pc_window_h = 240;
int g_pc_render_w = 400;
int g_pc_render_h = 240;

/* Window is fixed on 3DS — nothing to recompute. */
void pc_platform_update_window_size(void) {}

/* --- frame pacing / overrides --- */
int g_pc_fps_target      = 20;
int g_pc_frameskip_active = 0;
int g_pc_time_override   = -1;
int g_pc_min_override    = -1;
int g_pc_sec_override    = -1;
int g_pc_verbose         = 0;
int g_pc_model_viewer    = 0;
int g_pc_widescreen_stretch = 0;

/* --- text input state (pc_typing.c excluded on 3DS) --- */
int g_pc_typing_mode   = 0;
int g_pc_editor_active = 0;

/* --- seg2k0 pointer disambiguation range (pc_main.c set these from ELF info).
 * Empty range for now; the emu64 committed-page check covers the rest. --- */
unsigned int pc_image_base = 0;
unsigned int pc_image_end  = 0;

/* --- diagnostics counters (pc_vi.c / emu64) --- */
u32 pc_frame_counter = 0;
int pc_emu64_frame_cmds = 0;
int pc_emu64_frame_crashes = 0;
int pc_emu64_frame_noop_cmds = 0;
int pc_emu64_frame_tri_cmds = 0;
int pc_emu64_frame_vtx_cmds = 0;
int pc_emu64_frame_dl_cmds = 0;
int pc_emu64_frame_cull_visible = 0;
int pc_emu64_frame_cull_rejected = 0;

/* --- TLUT scratch (pc_gx_texture.c excluded) --- */
u16 s_tlut_first_word[16] = {0};
