/* pc_3ds_backend.h - thin libctru-backed services for the 3DS platform layer.
 *
 * IMPORTANT: only pc_3ds_platform.c includes <3ds.h>/<citro3d.h>. Everything
 * else (the game-facing pc_*.c, which also see libultra/dolphin) talks to
 * libctru exclusively through these collision-free wrappers — libctru's
 * u64 osGetTime()/u32 typedefs must never meet the decomp's in one TU.
 */
#ifndef PC_3DS_BACKEND_H
#define PC_3DS_BACKEND_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* --- HID state captured by pc_3ds_main for pc_3ds_pad --- */
extern uint32_t g_hid_keys_held;
extern int16_t  g_hid_circle_x;
extern int16_t  g_hid_circle_y;
extern int16_t  g_hid_cstick_x;
extern int16_t  g_hid_cstick_y;

/* --- Timing (ARM11 system tick + RTC) --- */
uint64_t pc_plat_ticks(void);      /* monotonic tick counter            */
uint64_t pc_plat_tick_freq(void);  /* ticks per second (SYSCLOCK_ARM11) */
void     pc_plat_sleep_ms(int ms);
int64_t  pc_plat_rtc_secs(void);  /* seconds since GC epoch (Jan 1 2000), or 0 on failure */

/* --- Large allocations (linear heap, for the 24 MB GC arena fallback) --- */
void*    pc_plat_linear_alloc(unsigned size);
void     pc_plat_linear_free(void* p);
unsigned pc_plat_linear_free_bytes(void);  /* free linear heap, bytes */
unsigned pc_plat_heap_free_bytes(void);    /* free newlib malloc heap, bytes */

/* --- Disc-image discovery (sdmc directory scan via the FS service) ---
 * newlib opendir() cannot list sdmc:/ (libctru's sdmc devoptab has no directory
 * hooks), so pc_disc.c's find_disc_image() never finds the disc on hardware.
 * Scan the SD for *.iso/.gcm/.ciso with the raw FS service instead. Writes
 * "sdmc:/.../file.iso" into out_path; returns 1 on success. */
int pc_plat_find_disc_image(char* out_path, int out_sz);

/* --- NES ROM discovery (sdmc directory scan via the FS service) ---
 * Same problem as disc discovery: newlib opendir() can't list sdmc:/, so the
 * game's Famicom module (famicom.cpp pc_nes_rom_scan) calls these instead of
 * opendir("nes_roms"). Scans /nes_roms, /3ds/nes_roms, /3ds/acgc/nes_roms and
 * /rom/nes_roms for *.nes (case-insensitive) and returns a heap array of
 * strdup'd filenames (just the file name, no directory prefix). The caller
 * frees each string and the array with pc_plat_nes_rom_free(). */
int  pc_plat_nes_rom_scan(char*** out_names);
void pc_plat_nes_rom_free(char** names, int count);
/* Create sdmc:/save/card_a and sdmc:/save/card_b (ignoring errors) so the
 * Famicom module can persist NES save data there. */
void pc_plat_ensure_nes_save_dir(void);

/* --- Graphics frame (citro3d) --- */
void pc_plat_gfx_init(void);
void pc_plat_gfx_shutdown(void);
void pc_plat_frame_begin(void);    /* begin frame, bind+clear active target, reset vtx ring */
void pc_plat_frame_end(void);      /* present (syncs to vblank) */
void pc_plat_wait_vblank(void);    /* block until next vblank (60 Hz retrace) */
/* Choose which physical 3DS screen the game renders to: 0 = top (400x240),
 * 1 = bottom (320x240). Applies from the next frame_begin onward. */
void pc_plat_set_screen(int use_bottom);
int  pc_plat_screen_is_bottom(void);
/* Manual screen preference (the ZL+ZR / L+R+SELECT debug toggle). The frame
 * begin routing respects this whenever no submenu is routed to the bottom. */
extern int g_pc_3ds_manual_bottom;
/* Widescreen aspect-correction factor for the active screen:
 * gc_aspect / screen_aspect = (640/480) / (screen_w/screen_h).  0.8 on the
 * 5:3 top screen (400x240), 1.0 on the 4:3 bottom screen (320x240).  The GX
 * backend multiplies the projection matrix x scale by this for hor+ FOV. */
float pc_plat_aspect_factor(void);

/* --- Audio (GC AI -> NDSP) --- drive production once per game frame. */
void pc_audio_tick(void);
void pc_plat_set_clear_color(uint32_t rgba);
void pc_plat_draw_test(void);      /* hardcoded test triangle (bring-up) */

/* --- GX lighting state bridge (GX backend → citro3d platform layer) --- */
typedef struct {
    int num_chans;
    int enabled;
    int amb_src;
    int mat_src;
    int light_mask;
    int diff_fn;
    int attn_fn;
    float amb_color[3];
    float mat_color[3];
    int num_lights;
    float light_pos[8][3];
    float light_dir[8][3];
    float light_col[8][3];
    float light_a[8][3];
    float light_k[8][3];
} GxLightState;

extern GxLightState g_gx_light;

/* Per-frame profiling flag: set to 1 on dump frames so tick reads only fire
 * ~1/second instead of every frame. */
extern int g_perf_enabled;

/* --- Captured GX geometry --- */
/* Vertex layout the Picasso shader expects
 * (v0=pos, v3=normal, v1=color, v2=texcoord).
 * Plain floats only — shared between the decomp-side GX backend and the
 * citro3d platform layer without leaking libctru/citro3d types. */
typedef struct {
    float pos[3];
    float normal[3];
    float color[4];
    float uv[2];
} PcPlatVtx;

/* Primitive kinds the platform draw understands (mapped to PICA primitives). */
enum {
    PC_PRIM_TRIANGLES = 0,
    PC_PRIM_TRISTRIP  = 1,
    PC_PRIM_TRIFAN    = 2,
};

/* Depth compare funcs — same order/values as GX_NEVER..GX_ALWAYS. */
enum {
    PC_CMP_NEVER = 0, PC_CMP_LESS, PC_CMP_EQUAL, PC_CMP_LEQUAL,
    PC_CMP_GREATER, PC_CMP_NEQUAL, PC_CMP_GEQUAL, PC_CMP_ALWAYS,
};
/* Cull modes — same order/values as GX_CULL_NONE..GX_CULL_ALL. */
enum { PC_CULL_NONE = 0, PC_CULL_FRONT, PC_CULL_BACK, PC_CULL_ALL };

/* TEV stage-0 combine -> how the texture and vertex colour mix. */
enum {
    PC_CB_MODULATE = 0,   /* texture * vertex colour            */
    PC_CB_REPLACE_TEX,    /* texture only (ignore vertex colour)*/
    PC_CB_REPLACE_COLOR,  /* vertex colour only (untextured)    */
};

/* --- Full GX TEV state (captured from GXSetTev* in pc_3ds_gx.c, translated to
 * PICA fixed-function TEV stages in pc_3ds_platform.c) ---------------------
 *
 * The GameCube TEV stage formula is
 *   out = clamp?( (d  [+/-]  lerp(a, b, c)) * scale + bias )
 * with a,b,c,d each one of GX_CC_* (colour) / GX_CA_* (alpha) sources.  PICA's
 * fixed-function TEV is the same kind of unit (Replace/Modulate/Add/Interpolate/
 * Subtract/Multiply-Add, per-stage scale, one CONSTANT + PREVIOUS + buffer), so
 * each GC stage maps to one or two PICA stages.  We capture the raw GC inputs
 * verbatim and translate; no heuristic "combine mode" classification. */
typedef struct {
    signed char cin[4];    /* colour a,b,c,d : GX_CC_* */
    signed char ain[4];    /* alpha  a,b,c,d : GX_CA_* */
    signed char cop;       /* colour op: 0=GX_TEV_ADD, 1=GX_TEV_SUB */
    signed char aop;       /* alpha  op */
    signed char cscale;    /* colour scale: 0=1x,1=2x,2=4x,3=0.5x (GX_CS_*) */
    signed char ascale;    /* alpha  scale */
    signed char cbias;     /* colour bias: 0=zero,1=+0.5,2=-0.5 (GX_TB_*) */
    signed char abias;     /* alpha  bias */
    signed char tex_coord; /* GX_TEXCOORD0.., or -1 = no texcoord */
    signed char tex_map;   /* GX_TEXMAP0.. , or -1 = no texture this stage */
    signed char kcsel;     /* GX konst colour selection (GX_TEV_KCSEL_*) */
    signed char kasel;     /* GX konst alpha selection */
} PcTevStage;

typedef struct {
    int        nstages;        /* GXSetNumTevStages */
    PcTevStage stage[8];       /* PICA caps the usable count after splitting */
    float      kcolor[4][4];   /* GXSetTevKColor 0..3 (rgba 0..1) */
    float      creg[4][4];     /* TEV regs: prev,c0,c1,c2 (GXSetTevColor) */
} PcTevState;

/* Translate the captured GX TEV state to the PICA TEV stages for upcoming draws.
 * Called from gx_flush before pc_plat_draw_verts; only re-emits on change. */
void pc_plat_set_tev(const PcTevState* tev);

/* Configure PICA hardware lighting from the current GX lighting state
 * (reads the g_gx_light global populated by pc_3ds_gx.c). */
void pc_plat_apply_gx_lights(void);

/* Per-draw render state (the game sets these per material via GXSetZMode /
 * GXSetCullMode / GXSetAlphaCompare). Apply before the next pc_plat_draw_verts. */
void pc_plat_set_depth(int enable, int cmp_func, int write);
void pc_plat_set_write_mask(int color_enable, int alpha_enable);
void pc_plat_set_cull(int cull_mode);
/* Scissor and viewport. GXSetScissor passes (left, top, wd, ht) in GC
 * 640x480 coordinates; the platform layer rotates + scales them for the
 * 3DS 400x240 framebuffer. */
void pc_plat_set_scissor(int left, int top, int wd, int ht);
void pc_plat_set_viewport(int x, int y, int w, int h);
/* Alpha test: discard fragments failing (alpha cmp_func ref). enable=0 -> off.
 * cmp_func uses PC_CMP_* values; ref is 0..255. */
void pc_plat_set_alpha_test(int enable, int cmp_func, int ref);
/* Blend (GXSetBlendMode). type uses GX_BM_* order; factors use GX_BL_* order
 * (ZERO,ONE,SRCCLR,INVSRCCLR,SRCALPHA,INVSRCALPHA,DSTALPHA,INVDSTALPHA). */
void pc_plat_set_blend(int type, int src_factor, int dst_factor, int logic_op);

/* Per-texture-unit 2x4 row-major matrices. Each of the three PICA texture
 * units independently selects either GX texcoord 0 or 1. */
void pc_plat_set_texmtx(const float texmtx_2x4[3][8]);

/* Draw captured geometry into the open frame. 'mtx16' is a row-major 4x4
 * transform applied as clip = mtx * vec4(pos, 1). tex[0..2] are the textures
 * selected by TEV stages 0 through 2 (NULL binds white). Must be called between
 * pc_plat_frame_begin/end. Verts are copied into a per-frame ring. */
void pc_plat_draw_verts(const PcPlatVtx* verts, int count, int prim,
                        const float* mtx16, const void* const tex[3]);

/* Emit any pending merged draw batch. Called automatically when render state
 * changes and at frame end; geometry isn't guaranteed on screen until this. */
void pc_plat_draw_flush(void);

/* --- Free-screen overlay (see pc_3ds_overlay.h) -------------------------
 * The platform half of the modding API. These are called by pc_3ds_overlay.c
 * and by pc_plat_frame_end; they may not be re-entrant. The "free screen" is
 * whichever physical screen the game is not currently rendering to. */
/* Overlay lifecycle + per-frame render (implemented in pc_3ds_overlay.c). */
void pc_ovl_init(void);
void pc_ovl_shutdown(void);
void pc_ovl_render(void);
/* Clear the free screen to 'rgba' (0xRRGGBBAA) before overlay content draws. */
void pc_plat_overlay_clear_frame(unsigned int rgba);
/* Draw overlay geometry: 'verts' is an array of PcPlatVtx in the free screen's
 * pixel space (top-left origin). 'tex' is a cached texture handle or NULL for
 * white (solid colour). A pass-through orthographic projection + a texture*color
 * TEV is applied; game batching is flushed first. */
void pc_plat_overlay_draw(const PcPlatVtx* verts, int count, const void* tex);
/* Enable the overlay scissor to the given half-open pixel rect (top-left
 * origin); pass an empty rect (x1<=x0 || y1<=y0) to disable it. Applies to the
 * free screen's stored framebuffer via the same mapping as the overlay
 * projection. */
void pc_plat_overlay_scissor(int x0, int y0, int x1, int y1);
/* Query the free screen size in pixels (landscape, top-left origin). */
void pc_plat_overlay_screen_size(int* w, int* h);
/* Release a cached texture by handle (used by pc_ovl_tex_release). */
void pc_plat_tex_release(void* handle);
/* Touch panel state (bottom screen, top-left origin, 320x240). */
void pc_plat_touch_read(int* x, int* y, int* held);

/* --- Textures (citro3d C3D_Tex) --- */
/* Look up a cached texture by (key=source ptr, hash=content). NULL if absent. */
void* pc_plat_tex_find(uint32_t key, uint32_t hash);
/* Look up a cached texture by source, metadata, and content identity. */
void* pc_plat_tex_find_ex(uint32_t key, uint32_t hash, int w, int h, uint32_t fmt,
                          int tlut_name, uint32_t tlut_key, uint32_t tlut_hash,
                          int wrap_s, int wrap_t, int filter);
/* Called by the platform cache before a handle is recycled. */
void pc_3ds_texture_handle_evicted(const void* handle);
/* A currently loaded GX texmap remains live even before its first draw. */
int pc_3ds_texture_handle_is_bound(const void* handle);
/* Tile linear RGBA8 (top-left origin) for PICA, build/cache a C3D_Tex, return
 * its handle (NULL on failure). wrap_s/wrap_t/filter use GX enum values. */
void* pc_plat_tex_upload(uint32_t key, uint32_t hash, const unsigned char* rgba,
                         int w, int h, int wrap_s, int wrap_t, int filter);
/* Same, but the entry is pinned (never evicted by the game's texture cache);
 * use for the overlay font and mod-registered textures. */
void* pc_plat_tex_upload_pinned(uint32_t key, uint32_t hash, const unsigned char* rgba,
                                int w, int h, int wrap_s, int wrap_t, int filter);
/* Tile linear RGBA8 (top-left origin) for PICA, build/cache a C3D_Tex, return
 * its handle (NULL on failure). wrap_s/wrap_t/filter use GX enum values. */
void* pc_plat_tex_upload_ex(uint32_t key, uint32_t hash, const unsigned char* rgba,
                            int w, int h, uint32_t fmt, int tlut_name,
                            uint32_t tlut_key, uint32_t tlut_hash,
                            int wrap_s, int wrap_t, int filter);

/* EFB snapshot (GXCopyTex): copy the current top-screen render target into a
 * cached texture keyed by 'dest' (typically &prbuf). GXLoadTexObj checks this
 * before decoding RAM as a GC texture — used for submenu/keyboard backgrounds. */
void   pc_plat_efb_capture_init(void);
void   pc_plat_efb_capture_to(void* dest);
void   pc_plat_efb_capture_finish(void);
void*  pc_plat_efb_capture_find(uint32_t dest_ptr);
void   pc_plat_efb_capture_cleanup(void);

/* Write a trace line into the same sdmc:/ac_debug_log.txt used by AC_LOG. */
void   pc_plat_diag(const char* fmt, ...);

/* --- System keyboard (swkbd) -----------------------------------------------
 * Game-facing TUs (which see the decomp's u8/u64 etc.) call this instead of
 * touching libctru's <3ds.h> directly. Shows the 3DS touchscreen keyboard,
 * prefilled with `prefill` (UTF-8). On confirm, writes the typed UTF-8 into
 * `out` (NUL-terminated, at most out_size-1 bytes) and returns 1; returns 0 if
 * the user cancelled. max_len limits the field size (swkbd caps at 500). */
int    pc_plat_swkbd_input(const char* prefill, int max_len, int multiline,
                           char* out, int out_size);

#ifdef __cplusplus
}
#endif

#endif /* PC_3DS_BACKEND_H */
