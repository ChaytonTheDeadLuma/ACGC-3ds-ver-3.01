/* pc_3ds_platform.c - the one 3DS TU that talks to libctru/citro3d directly.
 * Exposes collision-free wrappers (pc_3ds_backend.h) so the rest of the port
 * never pulls libctru symbols into translation units that also see the decomp. */
#include <3ds.h>
#include <citro3d.h>
#include "pc_3ds_backend.h"

/* --- Timing --- */
uint64_t pc_plat_ticks(void)     { return svcGetSystemTick(); }
uint64_t pc_plat_tick_freq(void) { return SYSCLOCK_ARM11; }   /* ~268 MHz, fixed */
void     pc_plat_sleep_ms(int ms){ svcSleepThread((int64_t)ms * 1000000LL); }

/* --- Large allocations (linear heap fallback for the 24 MB GC arena) --- */
void*    pc_plat_linear_alloc(unsigned size) { return linearAlloc(size); }
void     pc_plat_linear_free(void* p)        { linearFree(p); }
unsigned pc_plat_linear_free_bytes(void)     { return (unsigned)linearSpaceFree(); }

/* --- Graphics --- */
#define TOP_W 400
#define TOP_H 240
#define DISPLAY_TRANSFER_FLAGS \
    (GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) | \
     GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) | \
     GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO))

static C3D_RenderTarget* s_top = NULL;
static uint32_t          s_clear = 0x5BA33CFF;  /* AC grass green */

void pc_plat_gfx_init(void) {
    gfxInitDefault();
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    s_top = C3D_RenderTargetCreate(TOP_H, TOP_W, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
    C3D_RenderTargetSetOutput(s_top, GFX_TOP, GFX_LEFT, DISPLAY_TRANSFER_FLAGS);
}

void pc_plat_gfx_shutdown(void) {
    if (s_top) { C3D_RenderTargetDelete(s_top); s_top = NULL; }
    C3D_Fini();
    gfxExit();
}

void pc_plat_set_clear_color(uint32_t rgba) { s_clear = rgba; }

void pc_plat_frame_begin(void) {
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    C3D_RenderTargetClear(s_top, C3D_CLEAR_ALL, s_clear, 0);
    C3D_FrameDrawOn(s_top);
}

void pc_plat_frame_end(void) {
    C3D_FrameEnd(0);
}
