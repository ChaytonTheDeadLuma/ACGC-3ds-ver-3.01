/* pc_3ds_platform.c - the one 3DS TU that talks to libctru/citro3d directly.
 * Exposes collision-free wrappers (pc_3ds_backend.h) so the rest of the port
 * never pulls libctru symbols into translation units that also see the decomp. */
#include <3ds.h>
#include <citro3d.h>
#include <string.h>
#include <strings.h>
#include <stdio.h>
#include <stdarg.h>
#include <math.h>
#include <malloc.h>          /* mallinfo() for pc_plat_heap_free_bytes */
#include "pc_3ds_backend.h"
#include "pc_3ds_overlay.h"
#include "pc_3ds_submenu.h"
#include "vshader_shbin.h"   /* generated: vshader_shbin[] + vshader_shbin_size */

#define AC_LOG_PATH "sdmc:/ac_debug_log.txt"
static FILE* s_log = NULL;
static int s_log_frame = 0;
int s_frame_had_ci8 = 0;   /* TEMP-DIAG: set when a CI8 texture uploads this frame */
#define AC_LOG(...) do { if (s_log) { fprintf(s_log, __VA_ARGS__); fflush(s_log); } } while(0)

/* Exported diag writer so other 3DS TUs (pc_3ds_gx.c, pc_3ds_tex.c) and
 * TARGET_PC game code can trace into the same sdmc log. */
void pc_plat_diag(const char* fmt, ...) {
    if (!s_log) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(s_log, fmt, ap);
    va_end(ap);
    fflush(s_log);
}

/* Profiling counters defined in pc_3ds_gx.c. */
extern uint64_t g_perf_draw_ticks, g_perf_fb_ticks, g_perf_fe_ticks;
extern uint64_t g_perf_drawcall_ticks;
extern int      g_perf_draw_calls;
extern int      pc_gx_merged_batches;

/* GX lighting state (populated by pc_3ds_gx.c, consumed by pc_plat_apply_gx_lights). */
GxLightState g_gx_light = {0};

/* --- Timing --- */
uint64_t pc_plat_ticks(void)     { return svcGetSystemTick(); }
static uint64_t s_tick_freq = 0;
uint64_t pc_plat_tick_freq(void) {
    if (__builtin_expect(s_tick_freq == 0, 0)) {
        uint64_t t0 = svcGetSystemTick();
        svcSleepThread(10000000LL);
        uint64_t t1 = svcGetSystemTick();
        s_tick_freq = (t1 - t0) * 100;
    }
    return s_tick_freq;
}
void     pc_plat_sleep_ms(int ms){ svcSleepThread((int64_t)ms * 1000000LL); }
int64_t  pc_plat_rtc_secs(void) {
    /* Read the RTC via libctru's osGetTimeRef() (the PTM-published shared time
     * ref: ms since 1900 + reference tick + tick rate). This is the same code
     * path the working standalone test uses; newlib's time(NULL) cannot be used
     * here because pc_os.c's osGetTime() (GC-tick clock) shadows libctru's, so
     * __syscall_gettod_r would bind to the GC-tick version and return ~0. */
    osTimeRef_s ref = osGetTimeRef();
    if (ref.sysclock_hz <= 0) return 0;
    u64 now  = svcGetSystemTick();
    u64 delta = now - ref.value_tick;
    u64 ms   = ref.value_ms + delta * 1000ULL / (u64)ref.sysclock_hz;
    s64 unix_secs = (s64)(ms / 1000) - 2208988800LL;  /* 1900 -> 1970 epoch */
    return unix_secs - 946684800LL;                    /* 1970 -> GC 2000 epoch */
}

/* --- Large allocations (linear heap) --- */
void*    pc_plat_linear_alloc(unsigned size) { return linearAlloc(size); }
void     pc_plat_linear_free(void* p)        { linearFree(p); }
unsigned pc_plat_linear_free_bytes(void)     { return (unsigned)linearSpaceFree(); }

/* Free space in the newlib malloc heap (the game's MEM1 arena, ARAM and JKR
 * heaps all draw from it). newlib exposes mallinfo()/mallinfo2() via <malloc.h>
 * on ARM (arm-none-eabi). */
unsigned pc_plat_heap_free_bytes(void) {
    struct mallinfo mi = mallinfo();
    return (unsigned)mi.fordblks;
}

/* --- Disc-image discovery (sdmc directory scan via the FS service) --- */
static int path_has_image_ext(const char* name) {
    size_t len = strlen(name);
    const char* low = name + len;   /* compare case-insensitively from the end */
    static const char* kExt[] = { ".iso", ".gcm", ".ciso" };
    int i;
    for (i = 0; i < 3; i++) {
        size_t el = strlen(kExt[i]);
        if (len >= el && strcasecmp(low - el, kExt[i]) == 0)
            return 1;
    }
    return 0;
}

int pc_plat_find_disc_image(char* out_path, int out_sz) {
    static const char* kDirs[] = {
        "/3ds/rom", "/3ds/acgc/rom", "/rom", "/3ds", "/", NULL
    };
    FS_Archive sdmc = 0;
    int d;

    if (R_FAILED(FSUSER_OpenArchive(&sdmc, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, ""))))
        return 0;

    for (d = 0; kDirs[d]; d++) {
        Handle dir = 0;
        u16 path16[128];
        int i;

        for (i = 0; kDirs[d][i] && i < 127; i++)
            path16[i] = (u16)(unsigned char)kDirs[d][i];
        path16[i] = 0;

        if (R_FAILED(FSUSER_OpenDirectory(&dir, sdmc, fsMakePath(PATH_UTF16, path16))))
            continue;

        for (;;) {
            u32 nread = 0;
            FS_DirectoryEntry ent[8];
            int e;
            if (R_FAILED(FSDIR_Read(dir, &nread, 8, ent)) || nread == 0)
                break;
            for (e = 0; e < (int)nread; e++) {
                char name[256];
                if (ent[e].attributes & FS_ATTRIBUTE_DIRECTORY)
                    continue;
                utf16_to_utf8((u8*)name, ent[e].name, sizeof(name) - 1);
                name[sizeof(name) - 1] = '\0';
                if (path_has_image_ext(name)) {
                    snprintf(out_path, out_sz, "sdmc:%s/%s", kDirs[d], name);
                    FSDIR_Close(dir);
                    FSUSER_CloseArchive(sdmc);
                    return 1;
                }
            }
        }
        FSDIR_Close(dir);
    }
    FSUSER_CloseArchive(sdmc);
    return 0;
}

/* --- NES ROM discovery (sdmc scan via the FS service) ---
 * newlib opendir() can't list sdmc:/ (see pc_3ds_backend.h), so the Famicom
 * module's nes_roms/ folder scan goes through the raw FS service instead.
 * Returns a heap array of strdup'd *.nes filenames (no directory prefix). */
static int nes_rom_is_nes(const char* name) {
    size_t len = strlen(name);
    return len >= 5 && strcasecmp(name + len - 4, ".nes") == 0;
}

int pc_plat_nes_rom_scan(char*** out_names) {
    static const char* kDirs[] = {
        "/nes_roms", "/3ds/nes_roms", "/3ds/acgc/nes_roms", "/rom/nes_roms", NULL
    };
    char** names = NULL;
    int count = 0, cap = 0;
    FS_Archive sdmc = 0;
    int d;

    *out_names = NULL;
    if (R_FAILED(FSUSER_OpenArchive(&sdmc, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, ""))))
        return 0;

    for (d = 0; kDirs[d]; d++) {
        Handle dir = 0;
        u16 path16[128];
        int i;

        for (i = 0; kDirs[d][i] && i < 127; i++)
            path16[i] = (u16)(unsigned char)kDirs[d][i];
        path16[i] = 0;

        if (R_FAILED(FSUSER_OpenDirectory(&dir, sdmc, fsMakePath(PATH_UTF16, path16))))
            continue;

        for (;;) {
            u32 nread = 0;
            FS_DirectoryEntry ent[8];
            int e;
            if (R_FAILED(FSDIR_Read(dir, &nread, 8, ent)) || nread == 0)
                break;
            for (e = 0; e < (int)nread; e++) {
                char name[256];
                if (ent[e].attributes & FS_ATTRIBUTE_DIRECTORY)
                    continue;
                utf16_to_utf8((u8*)name, ent[e].name, sizeof(name) - 1);
                name[sizeof(name) - 1] = '\0';
                if (nes_rom_is_nes(name)) {
                    if (count == cap) {
                        cap = cap ? cap * 2 : 8;
                        names = (char**)realloc(names, cap * sizeof(char*));
                    }
                    names[count++] = strdup(name);
                }
            }
        }
        FSDIR_Close(dir);
    }
    FSUSER_CloseArchive(sdmc);

    *out_names = names;
    return count;
}

void pc_plat_nes_rom_free(char** names, int count) {
    int i;
    for (i = 0; i < count; i++) free(names[i]);
    free(names);
}

void pc_plat_ensure_nes_save_dir(void) {
    static const char* kDirs[] = { "/save", "/save/card_a", "/save/card_b" };
    FS_Archive sdmc = 0;
    int d;

    if (R_FAILED(FSUSER_OpenArchive(&sdmc, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, ""))))
        return;
    for (d = 0; d < 3; d++) {
        u16 path16[64];
        int i;
        for (i = 0; kDirs[d][i] && i < 63; i++)
            path16[i] = (u16)(unsigned char)kDirs[d][i];
        path16[i] = 0;
        FSUSER_CreateDirectory(sdmc, fsMakePath(PATH_UTF16, path16), 0);  /* fails if exists — fine */
    }
    FSUSER_CloseArchive(sdmc);
}

/* --- Graphics --- */
#define TOP_W 400
#define TOP_H 240
#define BOT_W 320
#define BOT_H 240
#define DISPLAY_TRANSFER_FLAGS \
    (GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) | \
     GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) | \
     GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO))

static C3D_RenderTarget* s_top    = NULL;  /* 240x400, GFX_TOP    */
static C3D_RenderTarget* s_bottom = NULL;  /* 240x320, GFX_BOTTOM */
static C3D_RenderTarget* s_rt     = NULL;  /* active render target */
static C3D_RenderTarget* s_old_rt = NULL;  /* just-left target; clear it once */
static uint32_t          s_clear = 0x000000FF;  /* black */

/* --- Submenu routing ------------------------------------------------------
 * When the real game-rendered Inventory/Map submenu is open, the whole game
 * frame (which is the submenu) is routed to the bottom (touch) screen. */
static int  s_submenu_active = 0;  /* pc_3ds_submenu_on_bottom() at last frame_begin */
static int  s_submenu_was    = 0;  /* previous frame's value — for the open rising edge */
int  g_pc_3ds_manual_bottom = 0;   /* debug toggle preference, respected when idle */

/* AC grass background for the bottom (touch) screen while a submenu is routed
 * there. 128x128 pow2 tile, repeated behind the submenu UI. Rebuilt every
 * frame from grass_tile_build() with a slow sway so the field breathes gently
 * instead of sitting static, like a light breeze moving the grass blades.
 * PTN_U/V are the repeat counts across the 320x240 bottom screen; each tile
 * spans 160px, so tiles stay square (1 texel = 1.25 screen px) and the field
 * only repeats ~2x across the width -- no visible tile grid. */
#define PTN_PW 128
#define PTN_PH 128
#define PTN_U  2.0f   /* 320-wide screen / 160px tiles */
#define PTN_V  1.5f   /* 240-tall screen / 160px tiles */
static bool       s_pattern_ok = false;
static u8*        s_ptn_land   = NULL;   /* 128x128 landscape RGBA */
static u8*        s_ptn_tiled  = NULL;   /* 128x128 tiled ABGR */
static u8         s_ptn_real_base[PTN_PW * PTN_PH * 4];  /* 128x128 RGBA */
static int        s_ptn_real_done = 0;   /* 1 once real grass decoded */

/* --- Shader / vertex pipeline --- */
static DVLB_s*        s_vshader_dvlb = NULL;
static shaderProgram_s s_program;
static int            s_uLoc_projView = -1;
static int            s_uLoc_uvscale[3] = { -1, -1, -1 };
static int            s_uLoc_texmtx[3]  = { -1, -1, -1 };

/* Vertex layout the Picasso shader expects (v0=pos, v3=normal, v1=color, v2=texcoord). */
typedef struct { float x, y, z; float nx, ny, nz; float r, g, b, a; float u, v; } PlatVtx;

/* Hardcoded test triangle (clip space, identity transform). */
static const PlatVtx s_tri[3] = {
    { -0.5f, -0.5f, 0.0f,  0.f, 0.f, 1.f,  1.f, 0.f, 0.f, 1.f,  0.f, 0.f },
    {  0.5f, -0.5f, 0.0f,  0.f, 0.f, 1.f,  0.f, 1.f, 0.f, 1.f,  1.f, 0.f },
    {  0.0f,  0.5f, 0.0f,  0.f, 0.f, 1.f,  0.f, 0.f, 1.f, 1.f,  0.5f, 1.f },
};
static PlatVtx* s_vbo = NULL;

/* Cached TEXEL0/TEXEL1 matrices (two 2x4 row-major matrices). */
static float s_st_texmtx[3][8];
static int   s_st_texmtx_dirty = 1;

/* Cached projView uniform — unchanged across all draws within a single
 * gx_flush, so skip re-uploading until the next frame. */
static C3D_Mtx s_st_projView_mtx;
static int     s_st_projView_dirty = 1;

void pc_plat_set_texmtx(const float m[3][8]) {
    if (!s_st_texmtx_dirty && memcmp(m, s_st_texmtx, sizeof(s_st_texmtx)) == 0)
        return;
    pc_plat_draw_flush();
    memcpy(s_st_texmtx, m, sizeof(s_st_texmtx));
    s_st_texmtx_dirty = 0;
    for (int unit = 0; unit < 3; unit++) {
        int loc = s_uLoc_texmtx[unit];
        if (loc < 0) continue;
        C3D_FVUnifSet(GPU_VERTEX_SHADER, loc,   m[unit][0], m[unit][1], m[unit][2], m[unit][3]);
        C3D_FVUnifSet(GPU_VERTEX_SHADER, loc+1, m[unit][4], m[unit][5], m[unit][6], m[unit][7]);
    }
}

/* Apply the GX lighting state snapshot (g_gx_light) to the PICA hardware
 * lighting unit.  Called from gx_flush before each draw. */
void pc_plat_apply_gx_lights(void) {
    /* No-op: PICA fixed-function lighting is intentionally left unbound (see
     * the C3D_LightEnvBind(NULL) in init). The GameCube channel colour is
     * matC * clamp(ambient + Σlights) with matC = the per-vertex colour, which
     * the fixed-function unit cannot reproduce (it can't take the vertex colour
     * as its material). Animal Crossing's emu64 path bakes its shading into the
     * vertex colours with an effectively pass-through channel (white ambient),
     * so feeding the vertex colour straight to the TEV as the primary colour is
     * the correct result — and avoids the all-black collapse that hardware
     * lighting produced. (If true dynamic lighting is needed later it must be
     * computed per-vertex in vshader.v.pica, the way the desktop shader does.) */
}

/* Per-frame streaming vertex ring for captured GX geometry. citro3d defers
 * all draws to C3D_FrameEnd, so each draw within a frame needs its own region;
 * the ring bump-allocates per draw and resets at frame_begin. Lives in linear
 * (GPU-visible) memory (0x20000000+ range, via linearAlloc). Layout matches
 * PcPlatVtx == PlatVtx (9 floats). */
#define VTX_RING_CAP 65536          /* verts/frame; ~2.3 MB at 36 B/vert */
static PlatVtx* s_vring = NULL;
static int      s_vring_used = 0;
int g_perf_vring_overflow = 0;

/* TEMP: vertex-colour range diagnostic (reset per frame in frame_begin). */
float g_dbg_vcmin = 1.0f, g_dbg_vcmax = 0.0f; int g_dbg_vc_n = 0;

/* Per-draw state cache — only re-emit GPU commands when state actually changes,
 * to keep libctru's command buffer from overflowing on draw-heavy scenes.
 * Reset each frame_begin since citro3d state is re-established per frame. */
static const void* s_st_tex[3]   = { NULL, NULL, NULL };
static C3D_Tex     s_white_tex;           /* 1x1 white fallback for untextured draws */
static int         s_st_dep_en = -1, s_st_dep_cmp = -1, s_st_dep_wr = -1;
static int         s_st_color_wr = -1, s_st_alpha_wr = -1;
static int         s_st_cull   = -1;
static int         s_st_at_en = -1, s_st_at_cmp = -1, s_st_at_ref = -1;
static int         s_st_bl_type = -1, s_st_bl_src = -1, s_st_bl_dst = -1, s_st_bl_op = -1;

/* Draw-call batching: consecutive same-state GX_TRIANGLES batches are contiguous
 * in the ring, so merge them into one C3D_DrawArrays. Any state change flushes
 * the pending batch first (so it draws with the correct prior state). */
static int             s_batch_active = 0;
static int             s_batch_first = 0, s_batch_count = 0;
static GPU_Primitive_t s_batch_gp = GPU_TRIANGLES;

void pc_plat_draw_flush(void) {
    if (s_batch_active) {
        C3D_DrawArrays(s_batch_gp, s_batch_first, s_batch_count);
        s_batch_active = 0;
        g_perf_draw_calls++;
    }
}

/* Cached texture: C3D_Tex plus the uv scale for pow2 padding (1.0 if the
 * source was already power-of-two). The draw handle points at one of these. */
typedef struct {
    uint32_t key, hash;
    int w, h;
    uint32_t fmt;
    int tlut_name;
    uint32_t tlut_key, tlut_hash;
    int wrap_s, wrap_t, filter;
    C3D_Tex tex;
    float uvs, uvt;
    int last_used_frame;
    int used;
    int pinned;   /* overlay/mod textures: never evicted (only released explicitly) */
} PcTexEntry;

/* Submenu background dot-grid texture (persistent, pinned; declared after
 * PcTexEntry). Tiled across the bottom screen while a submenu is open. */
static PcTexEntry s_pattern_tex;

/* Frozen world backdrop for the top (non-touch) screen while a submenu is
 * routed to the bottom: the world is captured once on the submenu-open rising
 * edge (one readback per open, not per frame) into a pinned texture, then
 * redrawn full-screen on the top each submenu frame. */
#define WB_FW  240                      /* portrait framebuffer dims (top screen) */
#define WB_FH  400
#define WB_RW  (WB_FW / 2)              /* downscaled landscape image: 120x200 */
#define WB_RH  (WB_FH / 2)
#define WB_PW  256                      /* pow2 texture: 256x128 */
#define WB_PH  128
static PcTexEntry s_world_tex;
static bool       s_world_ok  = false;
static bool       s_world_has = false;  /* a capture has completed at least once */
static u8*        s_wb_linear = NULL;   /* full-res readback (240x400 RGBA8) */
static u8*        s_wb_land   = NULL;   /* transposed+downsampled landscape (WB_RH*WB_RW) */
static u8*        s_wb_tiled  = NULL;   /* pow2 tiled upload (WB_PW*WB_PH) */

static void tile_rgba(const u8* lin, u8* out, int w, int h, int pw, int ph, int linear_filter);

/* Deterministic pseudo-random value in [0,1) from a position seed, so the
 * tile stays fixed (blades only sway; the field does not swim). */
static float ptn_hash01(int x, int y, int salt) {
    unsigned h = (unsigned)(x * 374761393 + y * 668265263 + salt * 1442695041);
    h = (h ^ (h >> 13)) * 1274126177u;
    h = (h ^ (h >> 16)) & 0xFFFFFFu;
    return (float)h / (float)0xFFFFFFu;
}

/* A single blade's fixed layout: base, height, lean and sway phase. */
#define PTN_BLADES 70
typedef struct {
    int bx, by;     /* base pixel in the tile */
    int bh;         /* height in px (grows downward from the base row) */
    float phase;    /* sway phase offset, 0..2pi */
} PtnBlade;

/* Seamless value noise on a 16x16 lattice: lattice indices wrap so the field
 * is periodic over the tile and never shows a hard edge at the tiling seam. */
static float ptn_noise_wrap(float u, float v) {
    int x0 = (int)floorf(u), y0 = (int)floorf(v);
    float fx = u - (float)x0, fy = v - (float)y0;
    static const int L = 16;
    int xa = x0 % L, ya = y0 % L;
    if (xa < 0) xa += L;
    if (ya < 0) ya += L;
    int xb = (xa + 1) % L, yb = (ya + 1) % L;
    float n00 = ptn_hash01(xa, ya, 9);
    float n10 = ptn_hash01(xb, ya, 9);
    float n01 = ptn_hash01(xa, yb, 9);
    float n11 = ptn_hash01(xb, yb, 9);
    float sx = fx * fx * (3.0f - 2.0f * fx);
    float sy = fy * fy * (3.0f - 2.0f * fy);
    float a = n00 + (n10 - n00) * sx;
    float b = n01 + (n11 - n01) * sx;
    return a + (b - a) * sy;   /* 0..1 */
}

/* Game symbols for the field ground textures. On PC they are BSS stubs filled
 * at runtime: grass_tex_dummy[] (CI4 32x32, 512B) receives the real grass tile
 * from mFM_LoadBGCommonTex(), and earth_pal_dummy[] (16 RGB5A3 entries) is the
 * monthly field palette copied by mFM_LoadBGCommonMonthlyPal(). These carry
 * the genuine AC grass look (season-dependent), so the backdrop uses them
 * whenever the field data is in memory; the procedural tile is only the fallback
 * for the very first frames before the assets load. */
extern u8 grass_tex_dummy[];
extern u8 earth_pal_dummy[];

static void grass_real_decode(void) {
    int i;
    u8 pal[16][4];
    int scale = 4;                       /* PTN_PW/32 */

    /* Decode RGB5A3 palette (native LE u16 after do_swap). The field loads
     * earth_pal_dummy with GX_TL_RGB5A3 (see emu64 gsDPLoadTLUT_Dolphin). */
    for (i = 0; i < 16; i++) {
        u16 val = ((u16*)earth_pal_dummy)[i];
        if (val & 0x8000) {
            pal[i][0] = (u8)((val >> 10 & 0x1F) * 255 / 31);
            pal[i][1] = (u8)((val >>  5 & 0x1F) * 255 / 31);
            pal[i][2] = (u8)((val       & 0x1F) * 255 / 31);
            pal[i][3] = 0xFF;
        } else {
            pal[i][3] = (u8)((val >> 12 & 0x07) * 255 / 7);
            pal[i][0] = (u8)((val >>  8 & 0x0F) * 255 / 15);
            pal[i][1] = (u8)((val >>  4 & 0x0F) * 255 / 15);
            pal[i][2] = (u8)((val       & 0x0F) * 255 / 15);
        }
    }

    /* CI4 32x32, tiled in 8x8 blocks (Dolphin C4 layout) -> RGBA8, then
     * nearest-neighbor upscale to the PTN tile for the backdrop. */
    {
        int by;
        const u8* src = grass_tex_dummy;
        for (by = 0; by < 4; by++) {
            int bx;
            for (bx = 0; bx < 4; bx++) {
                int yy;
                for (yy = 0; yy < 8; yy++) {
                    int xx;
                    for (xx = 0; xx < 8; xx += 2) {
                        u8 v = *src++;
                        u8 ci0 = (v >> 4) & 0xF, ci1 = v & 0xF;
                        int sx0 = bx*8 + xx, sy = by*8 + yy;
                        int sx1 = sx0 + 1;
                        int k;
                        for (k = 0; k < 2; k++) {
                            int sx = (k == 0) ? sx0 : sx1;
                            u8 ci = (k == 0) ? ci0 : ci1;
                            int dy, dx;
                            for (dy = 0; dy < scale; dy++) {
                                int py = sy*scale + dy;
                                if (py >= PTN_PH) continue;
                                for (dx = 0; dx < scale; dx++) {
                                    int px = sx*scale + dx;
                                    if (px >= PTN_PW) continue;
                                    u8* q = s_ptn_real_base + (py*PTN_PW + px)*4;
                                    q[0] = pal[ci][0]; q[1] = pal[ci][1];
                                    q[2] = pal[ci][2]; q[3] = pal[ci][3];
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    s_ptn_real_done = 1;
}

/* Rebuild the grass field for the given time t (seconds). Prefers the genuine
 * AC grass texture decoded from the field data (grass_tex_dummy + seasonal
 * earth palette); a slow brightness breath gives the "little animation". Falls
 * back to a procedural tufted field for the first frames before assets load. */
static void grass_tile_build(float t) {
    int pw = PTN_PW, ph = PTN_PH;

    /* Try to latch the real field grass texture once it is in memory. The BSS
     * stub grass_tex_dummy is zeroed until mFM_LoadBGCommonTex() has run (and
     * earth_pal_dummy until LoadBGCommonMonthlyPal), so keep re-checking. */
    if (!s_ptn_real_done) {
        int probe;
        u32 nonzero = 0;
        for (probe = 0; probe < 512; probe++) {
            if (grass_tex_dummy[probe]) { nonzero = 1; break; }
        }
        for (probe = 0; probe < 32 && nonzero; probe++) {
            if (((const u8*)earth_pal_dummy)[probe]) { break; }
            if (probe == 31) nonzero = 0;
        }
        if (nonzero) grass_real_decode();
    }

    if (s_ptn_real_done) {
        /* Slow breath: +-2% luma at ~0.3Hz from the cached real tile. Also
         * darken at night using the game's own time-of-day curve, so the
         * backdrop matches the field outside. */
        float daynight = pc_3ds_day_night_brightness();
        float breathe = (1.0f + 0.02f * sinf(t * 0.30f * 6.28319f)) * daynight;
        int idx;
        for (idx = 0; idx < pw * ph; idx++) {
            u8* p = s_ptn_land + idx*4;
            p[0] = (u8)(s_ptn_real_base[idx*4+0] * breathe);
            p[1] = (u8)(s_ptn_real_base[idx*4+1] * breathe);
            p[2] = (u8)(s_ptn_real_base[idx*4+2] * breathe);
            p[3] = 0xFF;
        }
        tile_rgba(s_ptn_land, s_ptn_tiled, pw, ph, pw, ph, 0);
        C3D_TexUpload(&s_pattern_tex.tex, s_ptn_tiled);
        return;
    }

    static PtnBlade blades[PTN_BLADES];
    static int inited = 0;
    int i;

    if (!inited) {
        for (i = 0; i < PTN_BLADES; i++) {
            blades[i].bx = 0 + (int)(ptn_hash01(i, 0, 1) * pw);
            blades[i].by = 0 + (int)(ptn_hash01(i, 0, 2) * ph);
            blades[i].bh = 24 + (int)(ptn_hash01(i, 0, 3) * 32);   /* 24..55 px tall */
            blades[i].phase = ptn_hash01(i, 0, 4) * 6.2832f;
        }
        inited = 1;
    }

    /* Slow sway shared by all blades: +-1.5px at ~0.4Hz. */
    float sway = sinf(t * 0.35f) * 1.5f;

    /* Base: seamless mottle from wrapped value noise over a 16x16 lattice
     * (big soft patches, no checkerboard, no hard tile edge). */
    for (int y = 0; y < ph; y++) {
        for (int x = 0; x < pw; x++) {
            float m = ptn_noise_wrap((float)x * 16.0f / (float)pw, (float)y * 16.0f / (float)ph);
            float luma = 0.88f + 0.12f * m;
            u8* p = s_ptn_land + ((unsigned)(y * pw + x)) * 4;
            p[0] = (u8)(0x84 * luma);
            p[1] = (u8)(0xBE * luma);
            p[2] = (u8)(0x4C * luma);
            p[3] = 0xFF;
        }
    }

    /* Stamp blades directly into the tile with wrapped coordinates, so blades
     * that cross the tile edge continue on the far side (seamless tiling). */
    for (i = 0; i < PTN_BLADES; i++) {
        int bx = blades[i].bx + (int)(sway * sinf(blades[i].phase));
        int by = blades[i].by;
        int hgt = blades[i].bh;
        for (int yy = 1; yy <= hgt; yy++) {
            int lean = (int)(0.5f + ((float)yy / hgt) * 2.0f);
            for (int xx = -lean; xx <= lean; xx++) {
                int px = bx + xx;
                int py = by + yy;
                px = ((px % pw) + pw) % pw;
                py = ((py % ph) + ph) % ph;
                u8* q = s_ptn_land + ((unsigned)(py * pw + px)) * 4;
                if (xx == 0) {
                    if (yy <= 2)            { q[0] = 0x38; q[1] = 0x5B; q[2] = 0x24; q[3] = 0xFF; }
                    else if (yy >= hgt - 1) { q[0] = 0x7F; q[1] = 0xA6; q[2] = 0x3E; q[3] = 0xFF; }
                    else                    { q[0] = 0x55; q[1] = 0x72; q[2] = 0x2E; q[3] = 0xFF; }
                } else {
                    if (yy >= hgt - 2)      { q[0] = 0x68; q[1] = 0x8C; q[2] = 0x36; q[3] = 0xFF; }
                    else                    { q[0] = 0x47; q[1] = 0x64; q[2] = 0x2A; q[3] = 0xFF; }
                }
            }
        }
    }

    tile_rgba(s_ptn_land, s_ptn_tiled, pw, ph, pw, ph, 0);
    C3D_TexUpload(&s_pattern_tex.tex, s_ptn_tiled);
}


void pc_plat_gfx_init(void) {
    gfxInitDefault();
    /* Release (PC_3DS_NO_DEBUG_TEXT): keep s_log closed so every AC_LOG /
     * pc_plat_diag call in the hot render/logic path early-outs instead of
     * doing synchronous fprintf+fflush to sdmc every frame (SD I/O is the
     * single biggest hidden per-frame cost on real hardware). */
#ifndef PC_3DS_NO_DEBUG_TEXT
    s_log = fopen(AC_LOG_PATH, "w");
    if (s_log) { fprintf(s_log, "=== AC 3DS debug log ===\n"); fflush(s_log); }
#endif
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE * 2);
    s_top = C3D_RenderTargetCreate(TOP_H, TOP_W, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
    C3D_RenderTargetSetOutput(s_top, GFX_TOP, GFX_LEFT, DISPLAY_TRANSFER_FLAGS);
    s_bottom = C3D_RenderTargetCreate(BOT_H, BOT_W, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
    C3D_RenderTargetSetOutput(s_bottom, GFX_BOTTOM, GFX_LEFT, DISPLAY_TRANSFER_FLAGS);
    s_rt = s_top;
    pc_plat_efb_capture_init();

    /* Submenu background pattern: a small pow2 tile repeated across the bottom
     * screen while a submenu is routed there. A soft grass-green field with
     * swaying grass blades; rebuilt each frame by grass_tile_build() so the
     * breeze animation runs while the backdrop is visible. */
    {
        s_ptn_land  = (u8*)linearAlloc(PTN_PW * PTN_PH * 4);
        s_ptn_tiled = (u8*)linearAlloc(PTN_PW * PTN_PH * 4);
        if (s_ptn_land && s_ptn_tiled && C3D_TexInit(&s_pattern_tex.tex, PTN_PW, PTN_PH, GPU_RGBA8)) {
            grass_tile_build(0.0f);
            C3D_TexSetFilter(&s_pattern_tex.tex, GPU_LINEAR, GPU_LINEAR);
            C3D_TexSetWrap(&s_pattern_tex.tex, GPU_REPEAT, GPU_REPEAT);
            s_pattern_tex.used = 1; s_pattern_tex.pinned = 1;
            s_pattern_tex.w = PTN_PW; s_pattern_tex.h = PTN_PH;
            s_pattern_tex.fmt = 0;
            s_pattern_tex.uvs = 1.0f; s_pattern_tex.uvt = 1.0f;
            s_pattern_tex.key = 0; s_pattern_tex.hash = 0;
            s_pattern_tex.last_used_frame = -1;
            s_pattern_ok = true;
        }
    }

    /* Frozen world backdrop (top screen) while a submenu is open: same
     * dedicated pinned texture + staging buffers, allocated at boot while the
     * linear heap is free. */
    {
        s_wb_linear = (u8*)linearAlloc(WB_FW * WB_FH * 4);
        s_wb_land   = (u8*)linearAlloc(WB_RH * WB_RW * 4);
        s_wb_tiled  = (u8*)linearAlloc(WB_PW * WB_PH * 4);
        if (s_wb_linear && s_wb_land && s_wb_tiled &&
            C3D_TexInit(&s_world_tex.tex, WB_PW, WB_PH, GPU_RGBA8)) {
            C3D_TexSetFilter(&s_world_tex.tex, GPU_LINEAR, GPU_LINEAR);
            C3D_TexSetWrap(&s_world_tex.tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
            s_world_tex.used = 1; s_world_tex.pinned = 1;
            s_world_tex.w = WB_RH; s_world_tex.h = WB_RW;
            s_world_tex.fmt = 0;
            s_world_tex.uvs = 1.0f; s_world_tex.uvt = 1.0f;
            s_world_tex.key = 0; s_world_tex.hash = 0;
            s_world_tex.last_used_frame = -1;
            s_world_ok = true;
            pc_plat_diag("world_bg: frozen top ready (linear free %u KiB)\n",
                         (unsigned)(linearSpaceFree() / 1024));
        }
    }

    /* Shader program */
    s_vshader_dvlb = DVLB_ParseFile((u32*)vshader_shbin, vshader_shbin_size);
    shaderProgramInit(&s_program);
    shaderProgramSetVsh(&s_program, &s_vshader_dvlb->DVLE[0]);
    C3D_BindProgram(&s_program);
    s_uLoc_projView = shaderInstanceGetUniformLocation(s_program.vertexShader, "projView");
    s_uLoc_uvscale[0] = shaderInstanceGetUniformLocation(s_program.vertexShader, "uvscale");
    s_uLoc_uvscale[1] = shaderInstanceGetUniformLocation(s_program.vertexShader, "uvscale1");
    s_uLoc_uvscale[2] = shaderInstanceGetUniformLocation(s_program.vertexShader, "uvscale2");
    s_uLoc_texmtx[0]  = shaderInstanceGetUniformLocation(s_program.vertexShader, "texmtx");
    s_uLoc_texmtx[1]  = shaderInstanceGetUniformLocation(s_program.vertexShader, "texmtx1");
    s_uLoc_texmtx[2]  = shaderInstanceGetUniformLocation(s_program.vertexShader, "texmtx2");
    /* Initialise texmtx to identity. */
    for (int unit = 0; unit < 3; unit++) {
        if (s_uLoc_texmtx[unit] < 0) continue;
        C3D_FVUnifSet(GPU_VERTEX_SHADER, s_uLoc_texmtx[unit],   1.0f, 0.0f, 0.0f, 0.0f);
        C3D_FVUnifSet(GPU_VERTEX_SHADER, s_uLoc_texmtx[unit]+1, 0.0f, 1.0f, 0.0f, 0.0f);
    }

    /* Attribute layout: v0 pos(3f), v3 normal(3f), v1 color(4f), v2 texcoord(2f) */
    C3D_AttrInfo* attr = C3D_GetAttrInfo();
    AttrInfo_Init(attr);
    AttrInfo_AddLoader(attr, 0, GPU_FLOAT, 3);
    AttrInfo_AddLoader(attr, 3, GPU_FLOAT, 3);
    AttrInfo_AddLoader(attr, 1, GPU_FLOAT, 4);
    AttrInfo_AddLoader(attr, 2, GPU_FLOAT, 2);

    /* Default TEV: pass the rasterized vertex colour through. Per-draw, the real
     * TEV stages are configured by pc_plat_set_tev() from the captured GX state. */
    C3D_TexEnv* env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    C3D_TexEnvSrc(env, C3D_Both, GPU_PRIMARY_COLOR, 0, 0);
    C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);

    /* 1x1 white fallback texture: bound for untextured draws so a TEV stage that
     * samples GPU_TEXTURE0 reads white (texture*ras == ras). */
    C3D_TexInit(&s_white_tex, 8, 8, GPU_RGBA8);
    {
        u32* px = (u32*)s_white_tex.data;
        if (px) for (int i = 0; i < 8*8; i++) px[i] = 0xFFFFFFFF;
    }
    C3D_TexSetFilter(&s_white_tex, GPU_NEAREST, GPU_NEAREST);

    /* No PICA hardware-lighting unit: the GC colour channel (matC * clamp(amb +
     * lights)) is resolved per-vertex on the CPU in pc_3ds_gx.c and arrives as
     * the vertex colour, which the shader passes to GPU_PRIMARY_COLOR. */
    C3D_LightEnvBind(NULL);

    /* Bring-up: no culling, no depth test — render whatever we submit. */
    C3D_CullFace(GPU_CULL_NONE);
    C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_ALL);

    /* Standard alpha blending so textured geometry with alpha composites. */
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD,
                   GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA,
                   GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA);

    /* Upload the test triangle into a linear VBO once. */
    s_vbo = (PlatVtx*)linearAlloc(sizeof(s_tri));
    memcpy(s_vbo, s_tri, sizeof(s_tri));

    /* Streaming ring for captured GX geometry. */
    s_vring = (PlatVtx*)linearAlloc(VTX_RING_CAP * sizeof(PlatVtx));

    /* Free-screen overlay (font + mod draw callbacks). */
    pc_ovl_init();
}

void pc_plat_gfx_shutdown(void) {
    pc_ovl_shutdown();
    pc_plat_efb_capture_cleanup();
    if (s_pattern_ok) {
        C3D_TexDelete(&s_pattern_tex.tex);
        if (s_ptn_land)  { linearFree(s_ptn_land);  s_ptn_land = NULL; }
        if (s_ptn_tiled) { linearFree(s_ptn_tiled); s_ptn_tiled = NULL; }
        s_pattern_ok = false;
    }
    if (s_world_ok) {
        C3D_TexDelete(&s_world_tex.tex);
        if (s_wb_linear) { linearFree(s_wb_linear); s_wb_linear = NULL; }
        if (s_wb_land)   { linearFree(s_wb_land);   s_wb_land = NULL; }
        if (s_wb_tiled)  { linearFree(s_wb_tiled);  s_wb_tiled = NULL; }
        s_world_ok = false;
    }
    s_world_has = false;
    if (s_log) { fclose(s_log); s_log = NULL; }
    if (s_vring) { linearFree(s_vring); s_vring = NULL; }
    if (s_vbo) { linearFree(s_vbo); s_vbo = NULL; }
    shaderProgramFree(&s_program);
    if (s_vshader_dvlb) { DVLB_Free(s_vshader_dvlb); s_vshader_dvlb = NULL; }
    if (s_top) { C3D_RenderTargetDelete(s_top); s_top = NULL; }
    if (s_bottom) { C3D_RenderTargetDelete(s_bottom); s_bottom = NULL; }
    s_rt = NULL;
    C3D_Fini();
    gfxExit();
}

void pc_plat_set_screen(int use_bottom) {
    C3D_RenderTarget* new_rt = use_bottom ? s_bottom : s_top;
    if (new_rt != s_rt)
        s_old_rt = s_rt;   /* cleared + presented once on the next frame */
    s_rt = new_rt;
}

int pc_plat_screen_is_bottom(void) {
    return s_rt == s_bottom;
}

int pc_plat_swkbd_input(const char* prefill, int max_len, int multiline, char* out, int out_size) {
    SwkbdState sw;

    if (out_size <= 0) return 0;
    if (max_len < 1) max_len = 1;
    if (max_len > 500) max_len = 500; /* libctru cap */

    swkbdInit(&sw, SWKBD_TYPE_WESTERN, 2, max_len);
    swkbdSetValidation(&sw, SWKBD_ANYTHING, 0, 0);
    if (multiline) {
        swkbdSetFeatures(&sw, SWKBD_MULTILINE | SWKBD_FIXED_WIDTH);
    } else {
        swkbdSetFeatures(&sw, 0);
    }
    swkbdSetHintText(&sw, "Enter text, then press OK.");
    swkbdSetButton(&sw, SWKBD_BUTTON_LEFT,  "Cancel", false);
    swkbdSetButton(&sw, SWKBD_BUTTON_RIGHT, "OK",     true);
    if (prefill != NULL && prefill[0] != '\0') {
        swkbdSetInitialText(&sw, prefill);
    }

    if (swkbdInputText(&sw, out, (size_t)out_size) != SWKBD_BUTTON_RIGHT) {
        return 0; /* cancelled */
    }
    out[out_size - 1] = '\0';
    return 1;
}

float pc_plat_aspect_factor(void) {
    float gc_aspect  = 640.0f / 480.0f;   /* GameCube 4:3 */
    float win_aspect = (float)(pc_plat_screen_is_bottom() ? BOT_W : TOP_W) / (float)TOP_H;
    if (win_aspect > gc_aspect + 0.01f)
        return gc_aspect / win_aspect;
    return 1.0f;
}

/* Draw the hardcoded test triangle (identity transform) — proves the vertex
 * pipeline (shader + attributes + TEV) before real GX geometry is wired in. */
void pc_plat_draw_test(void) {
    C3D_Mtx projView;
    Mtx_Identity(&projView);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, s_uLoc_projView, &projView);

    C3D_BufInfo* buf = C3D_GetBufInfo();
    BufInfo_Init(buf);
        BufInfo_Add(buf, s_vbo, sizeof(PlatVtx), 4, 0x3210); /* attribs 0,1,2,3 */

    C3D_DrawArrays(GPU_TRIANGLES, 0, 3);
}

/* ================= GX TEV -> PICA TEV translation ====================== */
/* The GameCube TEV stage is  out = (d [+/-] lerp(a,b,c)) * scale  with each of
 * a,b,c,d a GX_CC or GX_CA source. PICA's fixed-function TEV is the same kind
 * of unit, so we reduce each GC stage to one PICA combine func + args. */

#define GXZ_C 15   /* GX_CC_ZERO */
#define GXO_C 12   /* GX_CC_ONE  */
#define GXZ_A 7    /* GX_CA_ZERO */

/* Resolve a GX konst selection (GX_TEV_KCSEL_*) to an RGBA constant. */
static void konst_rgba(const PcTevState* t, int sel, float out[4]) {
    if (sel >= 12 && sel <= 15) { memcpy(out, t->kcolor[sel-12], sizeof(float)*4); return; }
    if (sel >= 0 && sel <= 7)   { float v = (8 - sel) / 8.0f; out[0]=out[1]=out[2]=out[3]=v; return; }
    if (sel >= 16 && sel <= 31) {
        int ki = (sel - 16) & 3;
        int channel = (sel - 16) >> 2;
        float v = t->kcolor[ki][channel];
        out[0]=out[1]=out[2]=out[3]=v;
        return;
    }
    out[0]=out[1]=out[2]=out[3]=1.0f;
}

/* Map a GX colour source -> (PICA src, RGB operand). Returns 1 and fills cval if
 * the source needs the stage CONSTANT colour. */
static int csrc(int s, const PcTevState* t, int kcsel, int tex_src,
                int* src, int* op, float cval[4]) {
    *op = GPU_TEVOP_RGB_SRC_COLOR;
    switch (s) {
        case 0:  *src = GPU_PREVIOUS; return 0;                                   /* CPREV */
        case 1:  *src = GPU_PREVIOUS; *op = GPU_TEVOP_RGB_SRC_ALPHA; return 0;    /* APREV */
        case 2:  *src = GPU_CONSTANT; memcpy(cval,t->creg[1],16); return 1;       /* C0 */
        case 4:  *src = GPU_CONSTANT; memcpy(cval,t->creg[2],16); return 1;       /* C1 */
        case 6:  *src = GPU_CONSTANT; memcpy(cval,t->creg[3],16); return 1;       /* C2 */
        case 3:  *src = GPU_CONSTANT; *op = GPU_TEVOP_RGB_SRC_ALPHA; memcpy(cval,t->creg[1],16); return 1; /* A0 */
        case 5:  *src = GPU_CONSTANT; *op = GPU_TEVOP_RGB_SRC_ALPHA; memcpy(cval,t->creg[2],16); return 1; /* A1 */
        case 7:  *src = GPU_CONSTANT; *op = GPU_TEVOP_RGB_SRC_ALPHA; memcpy(cval,t->creg[3],16); return 1; /* A2 */
        case 8:  *src = tex_src; return 0;                                        /* TEXC */
        case 9:  *src = tex_src; *op = GPU_TEVOP_RGB_SRC_ALPHA; return 0;         /* TEXA */
        case 10: *src = GPU_PRIMARY_COLOR; return 0;                              /* RASC */
        case 11: *src = GPU_PRIMARY_COLOR; *op = GPU_TEVOP_RGB_SRC_ALPHA; return 0;/* RASA */
        case 13: *src = GPU_CONSTANT; cval[0]=cval[1]=cval[2]=cval[3]=0.5f; return 1; /* HALF */
        case 14: *src = GPU_CONSTANT; konst_rgba(t,kcsel,cval); return 1;         /* KONST */
        case 12: default: *src = GPU_CONSTANT; cval[0]=cval[1]=cval[2]=cval[3]=1.0f; return 1; /* ONE */
    }
}

/* Map a GX alpha source -> (PICA src, alpha operand). */
static int asrc(int s, const PcTevState* t, int kasel, int tex_src,
                int* src, int* op, float cval[4]) {
    *op = GPU_TEVOP_A_SRC_ALPHA;
    switch (s) {
        case 0:  *src = GPU_PREVIOUS; return 0;                              /* APREV */
        case 1:  *src = GPU_CONSTANT; memcpy(cval,t->creg[1],16); return 1;  /* A0 */
        case 2:  *src = GPU_CONSTANT; memcpy(cval,t->creg[2],16); return 1;  /* A1 */
        case 3:  *src = GPU_CONSTANT; memcpy(cval,t->creg[3],16); return 1;  /* A2 */
        case 4:  *src = tex_src; return 0;                                   /* TEXA */
        case 5:  *src = GPU_PRIMARY_COLOR; return 0;                         /* RASA */
        case 6:  *src = GPU_CONSTANT; konst_rgba(t,kasel,cval); return 1;    /* KONST */
        case 7:  default: *src = GPU_CONSTANT; cval[0]=cval[1]=cval[2]=cval[3]=0.0f; return 1; /* ZERO */
    }
}

/* PICA encodes every source operand and its inverse as adjacent enum values. */
static int inverse_rgb_op(int op) { return op ^ 1; }
static int inverse_alpha_op(int op) { return op ^ 1; }

/* Reduce GC stage colour (a,b,c,d, op) to a PICA combine func + up to 3 srcs.
 * Fills src[3]/op[3]; returns the GPU_COMBINEFUNC. ZERO inputs select the form.
 * 'need_const'/'cval' carry the (single) per-stage CONSTANT if any arg uses it. */
static int reduce_color(const PcTevState* t, const PcTevStage* st,
                        int tex_src, int src[3], int op[3], int* need_const, float cval[4]) {
    int a=st->cin[0], b=st->cin[1], c=st->cin[2], d=st->cin[3];
    int za=(a==GXZ_C), zb=(b==GXZ_C), zc=(c==GXZ_C), zd=(d==GXZ_C), c1=(c==GXO_C);
    int kc = st->kcsel;
    *need_const = 0;
    float cv[4];
    /* A PICA stage has one RGBA constant, but a GX stage may read one constant
     * as RGB (e.g. PRIMITIVE) and another only as ALPHA (e.g. the lerp factor).
     * Keep the two apart and pack them into the single register: RGB from the
     * colour-read constant, A from the alpha-read constant. */
    float ccol[4] = {1,1,1,1}, ccal[4] = {1,1,1,1};
    int nccol = 0, nccal = 0;
    #define EMIT_IMPL(slot, s, inv) do{ int sc,o2; \
        if(csrc((s),t,kc,tex_src,&sc,&o2,cv)){ \
            o2 = (inv) ? inverse_rgb_op(o2) : o2; \
            *need_const = 1; \
            if (o2 == GPU_TEVOP_RGB_SRC_ALPHA || o2 == GPU_TEVOP_RGB_ONE_MINUS_SRC_ALPHA) { if (!nccal) memcpy(ccal, cv, 16); nccal++; } \
            else { if (!nccol) memcpy(ccol, cv, 16); nccol++; } \
            src[slot]=sc; op[slot]=o2; \
        } else { src[slot]=sc; op[slot]=(inv)?inverse_rgb_op(o2):o2; } \
    }while(0)
    #define EMIT(slot, s) EMIT_IMPL(slot, s, 0)
    #define EMIT_INV(slot, s) EMIT_IMPL(slot, s, 1)
    src[0]=src[1]=src[2]=GPU_PREVIOUS; op[0]=op[1]=op[2]=GPU_TEVOP_RGB_SRC_COLOR;

    int cfunc;
    if (za && zb && zc)      { EMIT(0,d); cfunc = GPU_REPLACE; }      /* out = d */
    else if (zd) {
        if (zc)      { EMIT(0,a); cfunc = GPU_REPLACE; }              /* lerp(a,b,0)=a */
        else if (c1) { EMIT(0,b); cfunc = GPU_REPLACE; }              /* lerp(a,b,1)=b */
        else if (za) { EMIT(0,b); EMIT(1,c); cfunc = GPU_MODULATE; }  /* b*c */
        else if (zb) { EMIT(0,a); EMIT_INV(1,c); cfunc = GPU_MODULATE; } /* a*(1-c) */
        else         { EMIT(0,a); EMIT(1,b); EMIT(2,c); cfunc = GPU_INTERPOLATE; } /* lerp(a,b,c) = a*(1-c)+b*c; PICA source3 is the factor (Azahar: mix(src2,src1,src3)) */
    }
    /* d != 0 */
    else if (za && zb)       { EMIT(0,d); cfunc = GPU_REPLACE; }
    else if (za)             { EMIT(0,b); EMIT(1,c); EMIT(2,d);      /* d + b*c */
                               cfunc = (st->cop==1) ? GPU_MODULATE : GPU_MULTIPLY_ADD; }
    else if (zb)             { EMIT(0,a); EMIT_INV(1,c); EMIT(2,d);  /* d + a*(1-c) */
                               cfunc = (st->cop==1) ? GPU_MODULATE : GPU_MULTIPLY_ADD; }
    else if (zc)             { if (st->cop==1){ EMIT(0,d); EMIT(1,a); cfunc = GPU_SUBTRACT; }
                               else { EMIT(0,a); EMIT(1,d); cfunc = GPU_ADD; } } /* d + a */
    else if (c1)             { if (st->cop==1){ EMIT(0,d); EMIT(1,b); cfunc = GPU_SUBTRACT; }
                               else { EMIT(0,b); EMIT(1,d); cfunc = GPU_ADD; } } /* d + b */
    else                     { EMIT(0,a); EMIT(1,b); EMIT(2,c); cfunc = GPU_INTERPOLATE; } /* approx: drop d */

    if (nccol && nccal) { memcpy(cval, ccol, 12); cval[3] = ccal[3]; }
    else if (nccol)     { memcpy(cval, ccol, 16); }
    else if (nccal)     { memcpy(cval, ccal, 16); }
    #undef EMIT_IMPL
    #undef EMIT
    #undef EMIT_INV
    return cfunc;
}

/* Reduce GC stage alpha. Mirrors reduce_color with alpha sources. */
static int reduce_alpha(const PcTevState* t, const PcTevStage* st,
                        int tex_src, int src[3], int op[3], int* need_const, float cval[4]) {
    int a=st->ain[0], b=st->ain[1], c=st->ain[2], d=st->ain[3];
    int za=(a==GXZ_A), zb=(b==GXZ_A), zc=(c==GXZ_A), zd=(d==GXZ_A);
    int ka = st->kasel;
    *need_const = 0;
    float cv[4];
    #define EMITA(slot, s) do{ int sc,o2; if(asrc((s),t,ka,tex_src,&sc,&o2,cv)){ *need_const=1; memcpy(cval,cv,16);} src[slot]=sc; op[slot]=o2; }while(0)
    #define EMITA_INV(slot, s) do{ int sc,o2; if(asrc((s),t,ka,tex_src,&sc,&o2,cv)){ *need_const=1; memcpy(cval,cv,16);} src[slot]=sc; op[slot]=inverse_alpha_op(o2); }while(0)
    src[0]=src[1]=src[2]=GPU_PREVIOUS; op[0]=op[1]=op[2]=GPU_TEVOP_A_SRC_ALPHA;

    if (za && zb && zc) { EMITA(0,d); return GPU_REPLACE; }
    if (zd) {
        if (zc) { EMITA(0,a); return GPU_REPLACE; }
        if (za) { EMITA(0,b); EMITA(1,c); return GPU_MODULATE; }
        if (zb) { EMITA(0,a); EMITA_INV(1,c); return GPU_MODULATE; }
        EMITA(0,a); EMITA(1,b); EMITA(2,c); return GPU_INTERPOLATE;
    }
    if (za && zb) { EMITA(0,d); return GPU_REPLACE; }
    if (za) { EMITA(0,b); EMITA(1,c); EMITA(2,d); return (st->aop==1)?GPU_MODULATE:GPU_MULTIPLY_ADD; }
    if (zb) { EMITA(0,a); EMITA_INV(1,c); EMITA(2,d); return (st->aop==1)?GPU_MODULATE:GPU_MULTIPLY_ADD; }
    EMITA(0,a); EMITA(1,b); EMITA(2,c); return GPU_INTERPOLATE;
    #undef EMITA
    #undef EMITA_INV
}

/* A PICA TEV stage has only one RGBA constant, while GX can read two different
 * TEV registers in the same lerp. This is common in JUT fonts and in emu64
 * primitive/environment-color materials:
 *
 *     lerp(a, b, c) = a * (1-c) + b * c
 *
 * Split that exact form over two PICA stages when a and b are distinct
 * constants. The first stage produces a*(1-c); the second multiply-adds b*c. */
static int can_split_color_lerp(const PcTevState* t, const PcTevStage* st, int tex_src) {
    if (st->cop != 0 || st->cin[3] != GXZ_C ||
        st->cin[0] == GXZ_C || st->cin[1] == GXZ_C || st->cin[2] == GXZ_C)
        return 0;
    int sa,oa,sb,ob,sc,oc;
    float ca[4], cb[4], cc[4];
    int na=csrc(st->cin[0],t,st->kcsel,tex_src,&sa,&oa,ca);
    int nb=csrc(st->cin[1],t,st->kcsel,tex_src,&sb,&ob,cb);
    int nc=csrc(st->cin[2],t,st->kcsel,tex_src,&sc,&oc,cc);
    return na && nb && !nc && memcmp(ca, cb, sizeof(ca)) != 0;
}

static int split_color_lerp(const PcTevState* t, const PcTevStage* st, int tex_src,
                            int pass, int src[3], int op[3], int* need_const, float cval[4]) {
    int ss, so, cs, co;
    float sv[4], cv[4];
    int s = pass ? st->cin[1] : st->cin[0];
    csrc(s, t, st->kcsel, tex_src, &ss, &so, sv);
    csrc(st->cin[2], t, st->kcsel, tex_src, &cs, &co, cv);
    *need_const = 1;
    memcpy(cval, sv, sizeof(sv));
    src[0]=ss; src[1]=cs; src[2]=GPU_PREVIOUS;
    op[0]=so; op[1]=pass ? co : inverse_rgb_op(co);
    op[2]=GPU_TEVOP_RGB_SRC_COLOR;
    return pass ? GPU_MULTIPLY_ADD : GPU_MODULATE;
}

static int can_split_alpha_lerp(const PcTevState* t, const PcTevStage* st, int tex_src) {
    if (st->aop != 0 || st->ain[3] != GXZ_A ||
        st->ain[0] == GXZ_A || st->ain[1] == GXZ_A || st->ain[2] == GXZ_A)
        return 0;
    int sa,oa,sb,ob,sc,oc;
    float ca[4], cb[4], cc[4];
    int na=asrc(st->ain[0],t,st->kasel,tex_src,&sa,&oa,ca);
    int nb=asrc(st->ain[1],t,st->kasel,tex_src,&sb,&ob,cb);
    int nc=asrc(st->ain[2],t,st->kasel,tex_src,&sc,&oc,cc);
    return na && nb && !nc && ca[3] != cb[3];
}

static int split_alpha_lerp(const PcTevState* t, const PcTevStage* st, int tex_src,
                            int pass, int src[3], int op[3], int* need_const, float cval[4]) {
    int ss, so, cs, co;
    float sv[4], cv[4];
    int s = pass ? st->ain[1] : st->ain[0];
    asrc(s, t, st->kasel, tex_src, &ss, &so, sv);
    asrc(st->ain[2], t, st->kasel, tex_src, &cs, &co, cv);
    *need_const = 1;
    memcpy(cval, sv, sizeof(sv));
    src[0]=ss; src[1]=cs; src[2]=GPU_PREVIOUS;
    op[0]=so; op[1]=pass ? co : inverse_alpha_op(co);
    op[2]=GPU_TEVOP_A_SRC_ALPHA;
    return pass ? GPU_MULTIPLY_ADD : GPU_MODULATE;
}

static u32 pack_rgba(const float c[4]) {
    int r=(int)(c[0]*255+0.5f), g=(int)(c[1]*255+0.5f), b=(int)(c[2]*255+0.5f), a=(int)(c[3]*255+0.5f);
    if(r<0)r=0;if(r>255)r=255;if(g<0)g=0;if(g>255)g=255;if(b<0)b=0;if(b>255)b=255;if(a<0)a=0;if(a>255)a=255;
    return (u32)r | ((u32)g<<8) | ((u32)b<<16) | ((u32)a<<24);
}

/* RGB and alpha share one PICA constant register, but each combiner can select
 * a different component from it. Pack the alpha combiner's scalar into a
 * component that the RGB operands do not consume. This handles, for example,
 * RGB interpolating with GX_CC_A0 while alpha interpolates with GX_CA_A2. */
static void merge_tev_constant(int csr[3], int cop[3], int asr[3], int aop[3],
                               int cneed, const float ccol[4],
                               int aneed, const float acol[4], float merged[4]) {
    memcpy(merged, cneed ? ccol : acol, sizeof(float) * 4);
    if (!aneed) return;
    if (!cneed) {
        merged[3] = acol[3];
        return;
    }

    int used = 0;
    for (int i = 0; i < 3; i++) {
        if (csr[i] != GPU_CONSTANT) continue;
        switch (cop[i]) {
            case GPU_TEVOP_RGB_SRC_COLOR:
            case GPU_TEVOP_RGB_ONE_MINUS_SRC_COLOR: used |= 0x7; break;
            case GPU_TEVOP_RGB_SRC_R:
            case GPU_TEVOP_RGB_ONE_MINUS_SRC_R:     used |= 0x1; break;
            case GPU_TEVOP_RGB_SRC_G:
            case GPU_TEVOP_RGB_ONE_MINUS_SRC_G:     used |= 0x2; break;
            case GPU_TEVOP_RGB_SRC_B:
            case GPU_TEVOP_RGB_ONE_MINUS_SRC_B:     used |= 0x4; break;
            case GPU_TEVOP_RGB_SRC_ALPHA:
            case GPU_TEVOP_RGB_ONE_MINUS_SRC_ALPHA: used |= 0x8; break;
            default: break;
        }
    }

    int channel = 3;
    if ((used & 0x8) && ccol[3] != acol[3]) {
        channel = -1;
        for (int c = 0; c < 3; c++) {
            if (!(used & (1 << c))) { channel = c; break; }
        }
        /* Reaching this fallback means RGB already consumes all four constant
         * components and would require another PICA stage. */
        if (channel < 0) channel = 3;
    }

    merged[channel] = acol[3];
    static const int alpha_src[4] = {
        GPU_TEVOP_A_SRC_R, GPU_TEVOP_A_SRC_G,
        GPU_TEVOP_A_SRC_B, GPU_TEVOP_A_SRC_ALPHA,
    };
    for (int i = 0; i < 3; i++) {
        if (asr[i] != GPU_CONSTANT) continue;
        int inverse = aop[i] & 1;
        aop[i] = alpha_src[channel] | inverse;
    }
}

static const GPU_TEVSCALE k_scale[4] = { GPU_TEVSCALE_1, GPU_TEVSCALE_2, GPU_TEVSCALE_4, GPU_TEVSCALE_1 };

void pc_plat_set_tev(const PcTevState* tev) {
    /* The gx_flush dirty flag gates *whether* we're called; but emu64 re-sets the
     * same combiner for every material, so also skip the expensive 6-stage PICA
     * reconfig when the resolved state is identical to the last one applied. */
    static PcTevState s_last_tev;
    static int s_have_last_tev = 0;
    if (s_have_last_tev && memcmp(tev, &s_last_tev, sizeof(*tev)) == 0) return;
    s_last_tev = *tev;
    s_have_last_tev = 1;

    pc_plat_draw_flush();

    int nst = tev->nstages; if (nst < 1) nst = 1; if (nst > 6) nst = 6;
    for (int i = 0; i < 6; i++) {
        C3D_TexEnv* env = C3D_GetTexEnv(i);
        C3D_TexEnvInit(env);
        C3D_TexEnvSrc(env, C3D_Both, GPU_PREVIOUS, GPU_PREVIOUS, GPU_PREVIOUS);
        C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
    }

    int pstage = 0;
    for (int i = 0; i < nst && pstage < 6; i++) {
        const PcTevStage* st = &tev->stage[i];
        int tex_src = (i == 0) ? GPU_TEXTURE0 : (i == 1) ? GPU_TEXTURE1 : GPU_TEXTURE2;
        int csplit = can_split_color_lerp(tev, st, tex_src);
        int asplit = can_split_alpha_lerp(tev, st, tex_src);
        /* Reserve one PICA stage for every remaining GX stage; never improve
         * this lerp by accidentally truncating a later stage. */
        int can_expand = pstage + (nst - i) + 1 <= 6;
        int passes = (csplit || asplit) && can_expand ? 2 : 1;

        for (int pass = 0; pass < passes; pass++, pstage++) {
            C3D_TexEnv* env = C3D_GetTexEnv(pstage);
            int csr[3], cop[3], asr[3], aop[3], cneed=0, aneed=0;
            float ccol[4]={1,1,1,1}, acol[4]={0,0,0,0};
            int cfunc, afunc;

            if (csplit && passes == 2)
                cfunc = split_color_lerp(tev, st, tex_src, pass, csr, cop, &cneed, ccol);
            else if (pass == 0)
                cfunc = reduce_color(tev, st, tex_src, csr, cop, &cneed, ccol);
            else {
                csr[0]=csr[1]=csr[2]=GPU_PREVIOUS;
                cop[0]=cop[1]=cop[2]=GPU_TEVOP_RGB_SRC_COLOR;
                cfunc=GPU_REPLACE;
            }

            if (asplit && passes == 2)
                afunc = split_alpha_lerp(tev, st, tex_src, pass, asr, aop, &aneed, acol);
            else if (pass == 0)
                afunc = reduce_alpha(tev, st, tex_src, asr, aop, &aneed, acol);
            else {
                asr[0]=asr[1]=asr[2]=GPU_PREVIOUS;
                aop[0]=aop[1]=aop[2]=GPU_TEVOP_A_SRC_ALPHA;
                afunc=GPU_REPLACE;
            }

            C3D_TexEnvSrc(env, C3D_RGB, csr[0], csr[1], csr[2]);
            C3D_TexEnvOpRgb(env, cop[0], cop[1], cop[2]);
            C3D_TexEnvFunc(env, C3D_RGB, (GPU_COMBINEFUNC)cfunc);
            C3D_TexEnvSrc(env, C3D_Alpha, asr[0], asr[1], asr[2]);
            C3D_TexEnvOpAlpha(env, aop[0], aop[1], aop[2]);
            C3D_TexEnvFunc(env, C3D_Alpha, (GPU_COMBINEFUNC)afunc);
            C3D_TexEnvScale(env, C3D_RGB,
                            (csplit && passes == 2 && pass == 0) ? GPU_TEVSCALE_1 :
                            (pass == 0 || csplit) ? k_scale[st->cscale & 3] : GPU_TEVSCALE_1);
            C3D_TexEnvScale(env, C3D_Alpha,
                            (asplit && passes == 2 && pass == 0) ? GPU_TEVSCALE_1 :
                            (pass == 0 || asplit) ? k_scale[st->ascale & 3] : GPU_TEVSCALE_1);

            if (cneed || aneed) {
                float merged[4];
                merge_tev_constant(csr, cop, asr, aop, cneed, ccol, aneed, acol, merged);
                /* merge_tev_constant may move alpha's scalar to R, G, or B. */
                C3D_TexEnvOpAlpha(env, aop[0], aop[1], aop[2]);
                C3D_TexEnvColor(env, pack_rgba(merged));
                pc_plat_diag("TEVST p=%d S=%d cf=%d cs=%d,%d,%d co=%d,%d,%d af=%d as=%d,%d,%d ao=%d,%d,%d cst=[%.2f,%.2f,%.2f,%.2f] gxcin=%d,%d,%d,%d gxain=%d,%d,%d,%d\n",
                             pstage, i, cfunc, csr[0], csr[1], csr[2], cop[0], cop[1], cop[2],
                             afunc, asr[0], asr[1], asr[2], aop[0], aop[1], aop[2],
                             merged[0], merged[1], merged[2], merged[3],
                             st->cin[0], st->cin[1], st->cin[2], st->cin[3],
                             st->ain[0], st->ain[1], st->ain[2], st->ain[3]);
            } else {
                pc_plat_diag("TEVST p=%d S=%d cf=%d cs=%d,%d,%d co=%d,%d,%d af=%d as=%d,%d,%d ao=%d,%d,%d gxcin=%d,%d,%d,%d gxain=%d,%d,%d,%d\n",
                             pstage, i, cfunc, csr[0], csr[1], csr[2], cop[0], cop[1], cop[2],
                             afunc, asr[0], asr[1], asr[2], aop[0], aop[1], aop[2],
                             st->cin[0], st->cin[1], st->cin[2], st->cin[3],
                             st->ain[0], st->ain[1], st->ain[2], st->ain[3]);
            }
        }
    }
}

/* Draw captured GX geometry. m is a row-major 4x4: clip = m * vec4(pos,1).
 * tex[0..2] select the texture sampled by TEV stages 0 through 2. Copies verts into
 * the per-frame ring so every draw stays alive until C3D_FrameEnd. */
void pc_plat_draw_verts(const PcPlatVtx* verts, int count, int prim,
                        const float* m, const void* const tex[3]) {
    if (count <= 0 || !s_vring) return;
    if (s_vring_used + count > VTX_RING_CAP) { g_perf_vring_overflow += count; return; }

    /* Append into the single per-frame buffer; draw via 'first' offset so the
     * BufInfo never has to be re-bound per draw (it's set once in frame_begin). */
    int first = s_vring_used;
    memcpy(s_vring + first, verts, (size_t)count * sizeof(PlatVtx));

    /* Row-major 4x4 -> C3D_Mtx rows (shader dp4's each row against vec4(pos,1)).
     * Cache the last-uploaded matrix — it's the same across all draws in a
     * flush, so skip the uniform upload for all but the first draw. */
    C3D_Mtx mtx;
    mtx.r[0] = FVec4_New(m[0],  m[1],  m[2],  m[3]);
    mtx.r[1] = FVec4_New(m[4],  m[5],  m[6],  m[7]);
    mtx.r[2] = FVec4_New(m[8],  m[9],  m[10], m[11]);
    mtx.r[3] = FVec4_New(m[12], m[13], m[14], m[15]);
    int mtx_change = s_st_projView_dirty || memcmp(&s_st_projView_mtx, &mtx, sizeof(mtx)) != 0;

    /* Missing stage textures bind white; textured stages bind independently. */
    const void* eff_tex[3] = { tex ? tex[0] : NULL, tex ? tex[1] : NULL,
                               tex ? tex[2] : NULL };
    for (int unit = 0; unit < 3; unit++)
        if (eff_tex[unit]) ((PcTexEntry*)eff_tex[unit])->last_used_frame = s_log_frame;
    int tex_change = (eff_tex[0] != s_st_tex[0] || eff_tex[1] != s_st_tex[1] ||
                      eff_tex[2] != s_st_tex[2]);

    GPU_Primitive_t gp = GPU_TRIANGLES;
    if (prim == PC_PRIM_TRISTRIP)     gp = GPU_TRIANGLE_STRIP;
    else if (prim == PC_PRIM_TRIFAN)  gp = GPU_TRIANGLE_FAN;

    /* Any GPU state change flushes the pending batch first (so it draws with the
     * prior state), then applies the change. */
    if (mtx_change || tex_change) {
        pc_plat_draw_flush();
        if (mtx_change) {
            s_st_projView_mtx = mtx; s_st_projView_dirty = 0;
            C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, s_uLoc_projView, &mtx);
        }
        if (tex_change) {
            for (int unit = 0; unit < 3; unit++) {
                if (eff_tex[unit] == s_st_tex[unit]) continue;
                if (eff_tex[unit]) {
                    const PcTexEntry* e = (const PcTexEntry*)eff_tex[unit];
                    C3D_TexBind(unit, (C3D_Tex*)&e->tex);
                    if (s_uLoc_uvscale[unit] >= 0)
                        C3D_FVUnifSet(GPU_VERTEX_SHADER, s_uLoc_uvscale[unit], e->uvs, e->uvt, 1.0f, 1.0f);
                } else {
                    C3D_TexBind(unit, &s_white_tex);
                    if (s_uLoc_uvscale[unit] >= 0)
                        C3D_FVUnifSet(GPU_VERTEX_SHADER, s_uLoc_uvscale[unit], 1.0f, 1.0f, 1.0f, 1.0f);
                }
                s_st_tex[unit] = eff_tex[unit];
            }
        }
    }

    /* Merge consecutive same-state batches into one C3D_DrawArrays.
     * Triangles: extend the vertex count (already contiguous in the ring).
     * Strips: insert degenerate vertices between them to keep winding;
     *   - prev even vertex count → 2 degenerates (4 degenerate tris)
     *   - prev odd  vertex count → 3 degenerates (5 degenerate tris)
     * The GPU discards zero-area triangles, strip continues correctly. */
    int merged = 0;
    if (s_batch_active && gp == s_batch_gp) {
        if (gp == GPU_TRIANGLES) {
            s_batch_count += count;
            pc_gx_merged_batches++;
            merged = 1;
        } else if (gp == GPU_TRIANGLE_STRIP) {
            int extra = 2 + (s_batch_count & 1);  /* 2 (even) or 3 (odd) */
            if (first + extra + count <= VTX_RING_CAP) {
                memmove(s_vring + first + extra, s_vring + first,
                        (size_t)count * sizeof(PlatVtx));
                s_vring[first]   = s_vring[first - 1];            /* repeat last of prev */
                s_vring[first+1] = s_vring[first + extra];        /* repeat first of curr */
                if (extra == 3)
                    s_vring[first+2] = s_vring[first + extra];    /* repeat first again */
                s_batch_count += extra + count;
                s_vring_used += extra;
                pc_gx_merged_batches++;
                merged = 1;
            }
        }
    }
    if (!merged) {
        pc_plat_draw_flush();
        s_batch_first = first; s_batch_count = count; s_batch_gp = gp; s_batch_active = 1;
    }

    s_vring_used += count;
}

/* --- Texture cache + PICA tiling --- */
#define TEX_CACHE_N 384
static PcTexEntry s_texcache[TEX_CACHE_N];
static int s_texcache_n   = 0;
static int s_texcache_rr  = 0;   /* round-robin eviction cursor when full */
static void efb_capture_forget_handle(const void* handle);

static void discard_texture_entry(PcTexEntry* e) {
    if (!e || !e->used) return;
    pc_3ds_texture_handle_evicted(e);
    efb_capture_forget_handle(e);
    C3D_TexDelete(&e->tex);
    e->used = 0;
}

/* Never recycle a texture referenced by a draw in the open frame. Citro3D
 * submits those draws at FrameEnd, so reusing its linear-memory allocation
 * earlier would make old geometry sample the newly uploaded image. */
static PcTexEntry* choose_evict_entry(void) {
    for (int k = 0; k < s_texcache_n; k++) {
        int idx = (s_texcache_rr + k) % s_texcache_n;
        PcTexEntry* e = &s_texcache[idx];
        if (e->used && !e->pinned && e->last_used_frame != s_log_frame &&
            !pc_3ds_texture_handle_is_bound(e)) {
            s_texcache_rr = (idx + 1) % s_texcache_n;
            return e;
        }
    }
    return NULL;
}

void* pc_plat_tex_find(uint32_t key, uint32_t hash) {
    for (int i = 0; i < s_texcache_n; i++)
        if (s_texcache[i].used && s_texcache[i].key == key && s_texcache[i].hash == hash)
            return &s_texcache[i];
    return NULL;
}

void* pc_plat_tex_find_ex(uint32_t key, uint32_t hash, int w, int h, uint32_t fmt,
                          int tlut_name, uint32_t tlut_key, uint32_t tlut_hash,
                          int wrap_s, int wrap_t, int filter) {
    for (int i = 0; i < s_texcache_n; i++)
        if (s_texcache[i].used && s_texcache[i].key == key && s_texcache[i].hash == hash &&
            s_texcache[i].w == w && s_texcache[i].h == h && s_texcache[i].fmt == fmt &&
            s_texcache[i].tlut_name == tlut_name && s_texcache[i].tlut_key == tlut_key &&
            s_texcache[i].tlut_hash == tlut_hash && s_texcache[i].wrap_s == wrap_s &&
            s_texcache[i].wrap_t == wrap_t && s_texcache[i].filter == filter)
            return &s_texcache[i];
    return NULL;
}

static int next_pow2(int x) { int p = 8; while (p < x) p <<= 1; return p; }

/* Linear RGBA8 (top-left origin, w x h) -> PICA 8x8-tiled, A,B,G,R byte order.
 * PICA only accepts power-of-two textures, so expand NPOT images over the full
 * allocation instead of leaving transparent padding and scaling their UVs.
 * This preserves the source's normalized texture period for repeat/mirror and
 * avoids filtering across the image/padding boundary. Linear-filtered NPOT
 * images use a one-time fixed-point bilinear expansion; nearest-filtered and
 * power-of-two images retain exact source texels. */
static void tile_rgba(const u8* lin, u8* out, int w, int h, int pw, int ph,
                      int linear_filter) {
    int tw = pw >> 3;
    int bilinear = linear_filter && (w != pw || h != ph);
    for (int dy = 0; dy < ph; dy++) {
        uint32_t yfp = (bilinear && ph > 1 && h > 1)
                     ? (uint32_t)(((uint64_t)dy * (uint32_t)(h - 1) << 16) / (uint32_t)(ph - 1)) : 0;
        int sy0 = bilinear ? (int)(yfp >> 16) : (dy * h) / ph;
        int sy1 = (sy0 + 1 < h) ? sy0 + 1 : sy0;
        uint32_t fy = yfp & 0xFFFFu;
        int py = ph - 1 - dy;                 /* PICA origin is bottom-left */
        for (int dx = 0; dx < pw; dx++) {
            uint32_t xfp = (bilinear && pw > 1 && w > 1)
                         ? (uint32_t)(((uint64_t)dx * (uint32_t)(w - 1) << 16) / (uint32_t)(pw - 1)) : 0;
            int sx0 = bilinear ? (int)(xfp >> 16) : (dx * w) / pw;
            int sx1 = (sx0 + 1 < w) ? sx0 + 1 : sx0;
            uint32_t fx = xfp & 0xFFFFu;
            int tx = dx >> 3, ty = py >> 3, ox = dx & 7, oy = py & 7;
            int in_tile = (ox & 1) | ((oy & 1) << 1) | ((ox & 2) << 1)
                        | ((oy & 2) << 2) | ((ox & 4) << 2) | ((oy & 4) << 3);
            u8* d = out + ((ty * tw + tx) * 64 + in_tile) * 4;
            if (!bilinear) {
                const u8* s = lin + (sy0 * w + sx0) * 4;
                d[0] = s[3]; d[1] = s[2]; d[2] = s[1]; d[3] = s[0];
            } else {
                const u8* s00 = lin + (sy0 * w + sx0) * 4;
                const u8* s10 = lin + (sy0 * w + sx1) * 4;
                const u8* s01 = lin + (sy1 * w + sx0) * 4;
                const u8* s11 = lin + (sy1 * w + sx1) * 4;
                u8 rgba[4];
                for (int c = 0; c < 4; c++) {
                    uint32_t top = (s00[c] * (0x10000u - fx) + s10[c] * fx + 0x8000u) >> 16;
                    uint32_t bot = (s01[c] * (0x10000u - fx) + s11[c] * fx + 0x8000u) >> 16;
                    rgba[c] = (u8)((top * (0x10000u - fy) + bot * fy + 0x8000u) >> 16);
                }
                d[0] = rgba[3]; d[1] = rgba[2]; d[2] = rgba[1]; d[3] = rgba[0];
            }
        }
    }
}

void* pc_plat_tex_upload(uint32_t key, uint32_t hash, const unsigned char* rgba,
                         int w, int h, int wrap_s, int wrap_t, int filter) {
    return pc_plat_tex_upload_ex(key, hash, rgba, w, h, 0, 0, 0, 0, wrap_s, wrap_t, filter);
}

/* Same as pc_plat_tex_upload, but the entry is pinned: the game's cache
 * eviction never recycles it. Used by the overlay so theme changes (which load
 * many textures and fill the cache) can't free the font/mod textures out from
 * under the free screen. */
void* pc_plat_tex_upload_pinned(uint32_t key, uint32_t hash, const unsigned char* rgba,
                                int w, int h, int wrap_s, int wrap_t, int filter) {
    void* hp = pc_plat_tex_upload(key, hash, rgba, w, h, wrap_s, wrap_t, filter);
    if (hp) ((PcTexEntry*)hp)->pinned = 1;
    return hp;
}

void* pc_plat_tex_upload_ex(uint32_t key, uint32_t hash, const unsigned char* rgba,
                            int w, int h, uint32_t fmt, int tlut_name,
                            uint32_t tlut_key, uint32_t tlut_hash,
                            int wrap_s, int wrap_t, int filter) {
    if (w < 1 || h < 1 || w > 1024 || h > 1024) return NULL;

    int pw = next_pow2(w), ph = next_pow2(h);
    if (pw > 1024 || ph > 1024) return NULL;

    PcTexEntry* e;
    if (s_texcache_n < TEX_CACHE_N) {
        e = &s_texcache[s_texcache_n++];
    } else {
        e = choose_evict_entry();
        if (!e) return NULL;
        discard_texture_entry(e);
    }
    e->used = 0;
    e->pinned = 0;

    int guard = 0;
    while (!C3D_TexInit(&e->tex, (u16)pw, (u16)ph, GPU_RGBA8)) {
        PcTexEntry* victim = choose_evict_entry();
        if (!victim || victim == e || ++guard > TEX_CACHE_N) {
            AC_LOG("tex_upload FAIL key=%x w=%d h=%d free=%u KiB\n",
                   (unsigned)key, w, h, (unsigned)(linearSpaceFree() / 1024));
            return NULL;
        }
        discard_texture_entry(victim);
    }

    u8* tiled = (u8*)linearAlloc((size_t)pw * ph * 4);
    if (!tiled) {
        AC_LOG("tex_upload FAIL (tiled) key=%x w=%d h=%d free=%u KiB\n",
               (unsigned)key, w, h, (unsigned)(linearSpaceFree() / 1024));
        C3D_TexDelete(&e->tex);
        return NULL;
    }
    tile_rgba(rgba, tiled, w, h, pw, ph, filter != 0);
    C3D_TexUpload(&e->tex, tiled);
    linearFree(tiled);

    if (fmt == 8) {
        s_frame_had_ci8 = 1;
        int nz = 0, tot = w * h;
        for (int i = 0; i < tot; i++) if (rgba[i*4+3] > 8) nz++;
        AC_LOG("CI8 dump key=%x %dx%d tlut=%d nz=%d/%d px0=%02x%02x%02x%02x px1=%02x%02x%02x%02x\n",
               (unsigned)key, w, h, tlut_name, nz, tot,
               rgba[0], rgba[1], rgba[2], rgba[3],
               rgba[4], rgba[5], rgba[6], rgba[7]);
        if (w <= 64 && h <= 64) {
            int a0 = 0, a1 = 0, a2 = 0, a3 = 0;
            for (int i = 0; i < tot; i++) {
                int aa = rgba[i*4+3];
                if (aa == 0) a0++; else if (aa < 128) a1++; else if (aa < 254) a2++; else a3++;
            }
            AC_LOG("CI8 alpha key=%x nz=%d a0=%d a1=%d a2=%d a3=%d\n", (unsigned)key, nz, a0, a1, a2, a3);
            {
                int cx = w/2, cy = h/2;
                const u8* pc0 = &rgba[(cy*w+cx)*4];
                AC_LOG("CI8 center key=%x (%d,%d)=%02x%02x%02x%02x topmid=%02x%02x%02x%02x leftmid=%02x%02x%02x%02x\n",
                       (unsigned)key, cx, cy, pc0[0], pc0[1], pc0[2], pc0[3],
                       rgba[(2*w+cx)*4], rgba[(2*w+cx)*4+1], rgba[(2*w+cx)*4+2], rgba[(2*w+cx)*4+3],
                       rgba[(cy*w+2)*4], rgba[(cy*w+2)*4+1], rgba[(cy*w+2)*4+2], rgba[(cy*w+2)*4+3]);
            }
            AC_LOG("CI8 map key=%x %dx%d\n", (unsigned)key, w, h);
            for (int yy = 0; yy < h; yy++) {
                char line[96]; int li = 0;
                for (int xx = 0; xx < w; xx++) {
                    const u8* px = &rgba[(yy*w+xx)*4];
                    line[li++] = px[3] > 128 ? '#' : (px[3] > 8 ? '+' : '.');
                }
                line[li] = 0;
                AC_LOG("%s\n", line);
            }
        }
    }

    GPU_TEXTURE_FILTER_PARAM f = filter ? GPU_LINEAR : GPU_NEAREST;
    C3D_TexSetFilter(&e->tex, f, f);
    GPU_TEXTURE_WRAP_PARAM gs = (wrap_s == 0) ? GPU_CLAMP_TO_EDGE : (wrap_s == 2) ? GPU_MIRRORED_REPEAT : GPU_REPEAT;
    GPU_TEXTURE_WRAP_PARAM gt = (wrap_t == 0) ? GPU_CLAMP_TO_EDGE : (wrap_t == 2) ? GPU_MIRRORED_REPEAT : GPU_REPEAT;
    C3D_TexSetWrap(&e->tex, gs, gt);

    e->key = key; e->hash = hash; e->used = 1;
    e->w = w; e->h = h; e->fmt = fmt;
    e->tlut_name = tlut_name; e->tlut_key = tlut_key; e->tlut_hash = tlut_hash;
    e->wrap_s = wrap_s; e->wrap_t = wrap_t; e->filter = filter;
    /* NPOT images occupy the full PICA allocation, so normalized GX UVs map
     * directly and the hardware wrap modes retain the correct logical period. */
    e->uvs = 1.0f;
    e->uvt = 1.0f;
    e->last_used_frame = -1;

    s_st_projView_dirty = 1;
    s_st_tex[0] = s_st_tex[1] = s_st_tex[2] = (const void*)-1;

    AC_LOG("upload frame=%d key=%x fmt=%u w=%d h=%d tlut=%d\n",
           s_log_frame, (unsigned)key, (unsigned)fmt, w, h, tlut_name);

    return e;
}

/* --- EFB capture (GXCopyTex -> submenu prerender backgrounds) --- */
#define EFB_CAPTURE_MAX 4
typedef struct { uint32_t dest_ptr; void* tex; } PcEfbCapture;
static PcEfbCapture s_efb_cap[EFB_CAPTURE_MAX];
static int s_efb_cap_n = 0;

/* The readback cannot run while the game's draw commands are still queued in
 * citro3d's GX command queue: C3D_SyncDisplayTransfer in-frame would queue the
 * transfer after them (executed only at C3D_FrameEnd) while gspWaitForPPF()
 * returns on the stale PPF of the previous frame's LCD transfer, so the read
 * races the render and sees a cleared buffer. Instead the request is deferred
 * to pc_plat_frame_end, after C3D_FrameEnd: the queue is drained there, the
 * stale PPF is consumed, and the transfer runs synchronously. */
static void* s_pending_cap_dest = NULL;

/* Dedicated, persistent texture for the EFB snapshot. A regular cache entry
 * cannot be allocated mid-frame (or at frame end): every texture used by the
 * current frame is protected from eviction until the next frame, so the
 * upload would fail when the cache is full. */
static PcTexEntry s_efb_tex;
static bool s_efb_tex_ok = false;

/* Staging buffers + texture, all allocated at boot while the linear heap is
 * still mostly free: the game's texture cache fills it during play, which is
 * why a lazy C3D_TexInit at menu time fails. The readback uses the proven
 * full-res SCALE_NO transfer (Azahar's 2x2 GPU downscale was unreliable) and
 * downsamples to the 256x128 texture in software. RGBA8 + tile_rgba tiling
 * throughout (the 16bpp PICA layout proved unreliable too). Permanent
 * footprint ~610 KB instead of the original ~1.3 MB. */
#define CAP_FW   240                      /* portrait framebuffer dims */
#define CAP_FH   400
#define CAP_RW   (CAP_FW / 2)             /* downscaled landscape image: 200x120 */
#define CAP_RH   (CAP_FH / 2)
#define CAP_PW   256                      /* pow2 texture: 256x128 */
#define CAP_PH   128
static u8* s_cap_linear = NULL;  /* CAP_FW*CAP_FH*4 RGBA8 readback (full res) */
static u8* s_cap_land   = NULL;  /* CAP_RH*CAP_RW*4 RGBA8 transposed+downsampled */
static u8* s_cap_tiled  = NULL;  /* CAP_PW*CAP_PH*4 RGBA8 tiled */
static bool s_cap_ready = false;

void pc_plat_efb_capture_init(void) {
    s_cap_linear = (u8*)linearAlloc(CAP_FW * CAP_FH * 4);
    s_cap_land   = (u8*)linearAlloc(CAP_RH * CAP_RW * 4);
    s_cap_tiled  = (u8*)linearAlloc(CAP_PW * CAP_PH * 4);
    if (!s_cap_linear || !s_cap_land || !s_cap_tiled ||
        !C3D_TexInit(&s_efb_tex.tex, CAP_PW, CAP_PH, GPU_RGBA8)) {
        pc_plat_diag("efb_capture: init FAIL (linear free %u KiB)\n",
                     (unsigned)(linearSpaceFree() / 1024));
        s_cap_ready = false;
        return;
    }
    C3D_TexSetFilter(&s_efb_tex.tex, GPU_LINEAR, GPU_LINEAR);
    C3D_TexSetWrap(&s_efb_tex.tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
    s_efb_tex.used = 1; s_efb_tex.pinned = 1;
    s_efb_tex.w = CAP_RH; s_efb_tex.h = CAP_RW; s_efb_tex.fmt = 0;
    /* The content is scaled to fill the whole 256x128 allocation, so the
     * backdrop rect's fixed [0,1]x[0,1] UV span covers the full image. */
    s_efb_tex.uvs = 1.0f;
    s_efb_tex.uvt = 1.0f;
    s_efb_tex.key = 0; s_efb_tex.hash = 0;
    s_efb_tex.last_used_frame = -1;
    s_efb_tex_ok = true;
    s_cap_ready = true;
    pc_plat_diag("efb_capture: ready (linear free %u KiB)\n",
                 (unsigned)(linearSpaceFree() / 1024));
}

static void efb_capture_forget_handle(const void* handle) {
    for (int i = 0; i < s_efb_cap_n; ) {
        if (s_efb_cap[i].tex != handle) { i++; continue; }
        s_efb_cap[i] = s_efb_cap[--s_efb_cap_n];
    }
}

void pc_plat_efb_capture_cleanup(void) {
    s_efb_cap_n = 0;
    s_pending_cap_dest = NULL;
}

void* pc_plat_efb_capture_find(uint32_t dest_ptr) {
    for (int i = 0; i < s_efb_cap_n; i++)
        if (s_efb_cap[i].dest_ptr == dest_ptr)
            return s_efb_cap[i].tex;
    return NULL;
}

static void efb_capture_store(uint32_t dest_ptr, void* tex) {
    for (int i = 0; i < s_efb_cap_n; i++) {
        if (s_efb_cap[i].dest_ptr == dest_ptr) {
            s_efb_cap[i].tex = tex;
            return;
        }
    }
    if (s_efb_cap_n < EFB_CAPTURE_MAX) {
        s_efb_cap[s_efb_cap_n].dest_ptr = dest_ptr;
        s_efb_cap[s_efb_cap_n].tex = tex;
        s_efb_cap_n++;
    }
}

void pc_plat_efb_capture_to(void* dest) {
    if (!dest) return;
    s_pending_cap_dest = dest;
    pc_plat_diag("efb_capture_to queued dest=%p\n", dest);
}

/* Perform the deferred readback; called from pc_plat_frame_end right after
 * C3D_FrameEnd, so the render queue is idle and transfers run synchronously. */
void pc_plat_efb_capture_finish(void) {
    void* dest = s_pending_cap_dest;
    s_pending_cap_dest = NULL;
    if (!dest || !s_rt || !s_cap_ready) return;

    int fw = (int)s_rt->frameBuf.width;   /* 240 — the framebuffer is stored portrait */
    int fh = (int)s_rt->frameBuf.height;  /* 400, presented rotated on the LCD */
    if (fw <= 0 || fh <= 0) return;

    u8* linear = s_cap_linear;
    u8* land = s_cap_land;
    u8* tiled = s_cap_tiled;

    int rw = fw / 2, rh = fh / 2;         /* 2x2 downsampled landscape dims */

    /* Full-res readback; the 2x2 downscale happens in software below (Azahar's
     * GX_TRANSFER_SCALE_XY was unreliable: half-cropped, tinted output). */
    u32 xfer = GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) |
               GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) |
               GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGBA8) |
               GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO);

    /* Out-of-frame C3D_SyncDisplayTransfer (safe path) takes care of
     * synchronization: it flushes/clears the GX queue, submits OUR transfer,
     * and its internal gspWaitForPPF() waits for OUR transfer's PPF. Any extra
     * gspWaitForPPF() here would block on a PPF that never fires (no transfer
     * in flight) or steal the next frame's LCD-transfer PPF. */
    C3D_SyncDisplayTransfer((u32*)s_rt->frameBuf.colorBuf, GX_BUFFER_DIM(fw, fh),
                            (u32*)linear, GX_BUFFER_DIM(fw, fh), xfer);

    size_t pix_size = (size_t)fw * (size_t)fh * 4;
    uint32_t key = (uint32_t)(uintptr_t)dest;
    uint32_t hash = 0;
    for (size_t i = 0; i < pix_size; i += 512)
        hash = hash * 31u + linear[i];

    /* Fused 2x2 box-average + rotate. The readback is stored portrait (240
     * wide x 400 tall); the LCD presents it with FB row 0 = left column
     * (lx = fy, ly = fw-1-fx), so the landscape backdrop image must sample
     * linear[fy=lx][fx=fw-1-ly]: row 0 = screen top, column 0 = screen left
     * (verified against the overlay projection + font text rendering). Each
     * output pixel is the average of the 2x2 block of the rotated source. */
    for (int y = 0; y < rw; y++) {
        u8* dst = land + (y * rh + 0) * 4;
        for (int x = 0; x < rh; x++) {
            int rxx = x;
            int ryy = rw - 1 - y;
            const u8* p0 = linear + ((2 * rxx + 0) * fw + (2 * ryy + 0)) * 4;
            const u8* p1 = linear + ((2 * rxx + 1) * fw + (2 * ryy + 0)) * 4;
            const u8* p2 = linear + ((2 * rxx + 0) * fw + (2 * ryy + 1)) * 4;
            const u8* p3 = linear + ((2 * rxx + 1) * fw + (2 * ryy + 1)) * 4;
            /* The transfer outputs standard RGBA8 (R,G,B,A); the tiler
             * reverses bytes for the game's own cache byte order, so store
             * the content as A,B,G,R to match how pc_plat_tex_upload feeds
             * tile_rgba — otherwise the PICA reads R from the alpha byte and
             * the backdrop comes out tinted. */
            dst[0] = (u8)(((unsigned)p0[3] + p1[3] + p2[3] + p3[3]) >> 2);
            dst[1] = (u8)(((unsigned)p0[2] + p1[2] + p2[2] + p3[2]) >> 2);
            dst[2] = (u8)(((unsigned)p0[1] + p1[1] + p2[1] + p3[1]) >> 2);
            dst[3] = (u8)(((unsigned)p0[0] + p1[0] + p2[0] + p3[0]) >> 2);
            dst += 4;
        }
    }

    tile_rgba(land, tiled, CAP_RH, CAP_RW, CAP_PW, CAP_PH, 1);
    C3D_TexUpload(&s_efb_tex.tex, tiled);
    s_st_projView_dirty = 1;
    s_st_tex[0] = s_st_tex[1] = s_st_tex[2] = (const void*)-1;
    efb_capture_store(key, &s_efb_tex);
    pc_plat_diag("efb_capture_to: store OK key=%08x hash=%08x free=%u KiB\n",
                 key, hash, (unsigned)(linearSpaceFree() / 1024));
}

/* PICA combines the depth write bit and RGBA channel masks in one register,
 * while GX exposes them as three independent state calls. */
static void apply_depth_write_mask(void) {
    /* PICA depth is inverted vs the GameCube (near = larger depth; the buffer is
     * cleared to 0 = far), so each GC compare maps to its reverse. */
    static const GPU_TESTFUNC f[8] = {
        GPU_NEVER,   /* GX_NEVER   */
        GPU_GREATER, /* GX_LESS    */
        GPU_EQUAL,   /* GX_EQUAL   */
        GPU_GEQUAL,  /* GX_LEQUAL  */
        GPU_LESS,    /* GX_GREATER */
        GPU_NOTEQUAL,/* GX_NEQUAL  */
        GPU_LEQUAL,  /* GX_GEQUAL  */
        GPU_ALWAYS,  /* GX_ALWAYS  */
    };
    int mask = 0;
    if (s_st_color_wr != 0) mask |= GPU_WRITE_RED | GPU_WRITE_GREEN | GPU_WRITE_BLUE;
    if (s_st_alpha_wr != 0) mask |= GPU_WRITE_ALPHA;
    if (s_st_dep_wr > 0)    mask |= GPU_WRITE_DEPTH;
    int cmp = s_st_dep_cmp >= 0 ? s_st_dep_cmp : PC_CMP_ALWAYS;
    C3D_DepthTest(s_st_dep_en > 0, f[cmp & 7], (GPU_WRITEMASK)mask);
}

void pc_plat_set_write_mask(int color_enable, int alpha_enable) {
    if (color_enable == s_st_color_wr && alpha_enable == s_st_alpha_wr) return;
    pc_plat_draw_flush();
    s_st_color_wr = color_enable;
    s_st_alpha_wr = alpha_enable;
    if (s_st_dep_en >= 0) apply_depth_write_mask();
}

/* Per-draw depth + cull state (set from the GX backend before each draw). */
void pc_plat_set_depth(int enable, int cmp, int write) {
    if (enable == s_st_dep_en && cmp == s_st_dep_cmp && write == s_st_dep_wr) return;
    pc_plat_draw_flush();
    s_st_dep_en = enable; s_st_dep_cmp = cmp; s_st_dep_wr = write;
    apply_depth_write_mask();
}

/* Match the desktop GX backend, including subtract and the EFB destination-
 * alpha compatibility case used by Animal Crossing. */
void pc_plat_set_blend(int type, int src, int dst, int logic_op) {
    if (type == s_st_bl_type && src == s_st_bl_src && dst == s_st_bl_dst &&
        logic_op == s_st_bl_op) return;
    pc_plat_draw_flush();
    s_st_bl_type = type; s_st_bl_src = src; s_st_bl_dst = dst; s_st_bl_op = logic_op;
    static const GPU_BLENDFACTOR bf_src[8] = {
        GPU_ZERO, GPU_ONE, GPU_DST_COLOR, GPU_ONE_MINUS_DST_COLOR,
        GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_DST_ALPHA, GPU_ONE_MINUS_DST_ALPHA,
    };
    static const GPU_BLENDFACTOR bf_dst[8] = {
        GPU_ZERO, GPU_ONE, GPU_SRC_COLOR, GPU_ONE_MINUS_SRC_COLOR,
        GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_DST_ALPHA, GPU_ONE_MINUS_DST_ALPHA,
    };
    if (type == 1) { /* GX_BM_BLEND */
        GPU_BLENDFACTOR s = bf_src[src & 7], d = bf_dst[dst & 7];
        /* GC EFB destination-alpha semantics differ from conventional RGBA
         * blending; this is the same correction used by pc_gx.c. */
        if (src == 6 && dst == 7) {
            s = GPU_SRC_ALPHA;
            d = GPU_ONE_MINUS_SRC_ALPHA;
        }
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, s, d, s, d);
    } else if (type == 3) { /* GX_BM_SUBTRACT */
        C3D_AlphaBlend(GPU_BLEND_REVERSE_SUBTRACT, GPU_BLEND_REVERSE_SUBTRACT,
                       GPU_ONE, GPU_ONE, GPU_ONE, GPU_ONE);
    } else {
        /* GX_BM_NONE and GX_BM_LOGIC match the current desktop behavior: copy.
         * The logic-op value remains tracked so adding exact logic ops later is
         * state-correct and cannot be hidden by the unchanged-state fast path. */
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
    }
}

/* Alpha test uses normal (non-inverted) compare semantics. */
void pc_plat_set_alpha_test(int enable, int cmp, int ref) {
    if (enable == s_st_at_en && cmp == s_st_at_cmp && ref == s_st_at_ref) return;
    pc_plat_draw_flush();
    s_st_at_en = enable; s_st_at_cmp = cmp; s_st_at_ref = ref;
    static const GPU_TESTFUNC f[8] = {
        GPU_NEVER, GPU_LESS, GPU_EQUAL, GPU_LEQUAL,
        GPU_GREATER, GPU_NOTEQUAL, GPU_GEQUAL, GPU_ALWAYS,
    };
    C3D_AlphaTest(enable ? true : false, f[cmp & 7], ref & 0xFF);
}

void pc_plat_set_cull(int mode) {
    if (mode == s_st_cull) return;
    pc_plat_draw_flush();
    s_st_cull = mode;
    GPU_CULLMODE c = GPU_CULL_NONE;
    if (mode == PC_CULL_FRONT)     c = GPU_CULL_FRONT_CCW;
    else if (mode == PC_CULL_BACK) c = GPU_CULL_BACK_CCW;
    C3D_CullFace(c);
}

/* Scissor: map GC 640x480 coords to 3DS 400x240 with -90° rotation.
 * The POST matrix in the vertex shader rotates the content so that GC
 * (x, y) → 3DS (400 - y*400/480, x*240/640).  The scissor rect corners
 * follow the same transform.  Writing to the PICA registers directly via
 * GPUCMD is safe between C3D_FrameBegin and C3D_FrameEnd. */
void pc_plat_set_scissor(int left, int top, int wd, int ht) {
    pc_plat_draw_flush();
    AC_LOG("scissor frame=%d l=%d t=%d w=%d h=%d\n", s_log_frame, left, top, wd, ht);

    /* Transform the four corners, then take the axis-aligned bounding box
     * in 3DS screen space. This handles the -90° rotation correctly and
     * also works when there is no POST matrix (straight scale+flip). */
    int r = left + wd;
    int b = top + ht;

    /* Each GC pixel (x,y) → active screen pixel (xs, ys):
     *   xs = (480 - y) * W / 480    — y goes to x, flipped
     *   ys = x * 240 / 640           — x goes to y
     * W = 400 on the top screen, 320 on the bottom. */
    int sw = pc_plat_screen_is_bottom() ? BOT_W : TOP_W;
#define MAP_X(y)  ((480 - (y)) * sw / 480)
#define MAP_Y(x)  ((x) * 240 / 640)

    int x1 = MAP_X(b);   /* bottom edge  → smallest 3DS x */
    int y1 = MAP_Y(left); /* left edge    → smallest 3DS y */
    int x2 = MAP_X(top);  /* top edge     → largest 3DS x  */
    int y2 = MAP_Y(r);    /* right edge   → largest 3DS y  */

#undef MAP_X
#undef MAP_Y

    if (x1 < 0) x1 = 0;
    if (x1 > sw) x1 = sw;
    if (y1 < 0) y1 = 0;
    if (y1 > 240) y1 = 240;
    if (x2 < 0) x2 = 0;
    if (x2 > sw) x2 = sw;
    if (y2 < 0) y2 = 0;
    if (y2 > 240) y2 = 240;

    if (x1 == x2) x2 = x1 + 1;  /* PICA needs non-zero area */
    if (y1 == y2) y2 = y1 + 1;

    /* PICA scissor registers (packed Y:X, 12-bit coords). Layout:
     *   0x00420: corner 2 (bottom-right)
     *   0x00422: corner 1 (top-left)
     *   0x00424: mode (0=off, 1=on)                              */
    bool full = (x1 <= 0 && y1 <= 0 && x2 >= sw - 1 && y2 >= 239);
    GPUCMD_AddSingleParam(0x00000424, full ? 0 : 1);
    GPUCMD_AddSingleParam(0x00000422, (y1 << 16) | (x1 & 0xFFF));
    GPUCMD_AddSingleParam(0x00000420, (y2 << 16) | (x2 & 0xFFF));
}

/* Viewport is effectively fixed on 3DS (always the full 400x240 top
 * screen, handled by the C3D_RenderTarget).  The POST matrix does the
 * coordinate rotation so there is no need to remap GX viewports. */
void pc_plat_set_viewport(int x, int y, int w, int h) {
    (void)x; (void)y; (void)w; (void)h;
}

void pc_plat_set_clear_color(uint32_t rgba) { s_clear = rgba; }

/* --- Free-screen overlay (pc_3ds_overlay.h) ----------------------------- */

void pc_plat_overlay_clear_frame(unsigned int rgba) {
    if (!s_rt || !s_top || !s_bottom) return;
    C3D_RenderTarget* free = (s_rt == s_top) ? s_bottom : s_top;
    C3D_FrameDrawOn(free);
    C3D_RenderTargetClear(free, C3D_CLEAR_ALL, rgba, 0);
}

void pc_plat_overlay_draw(const PcPlatVtx* verts, int count, const void* tex) {
    if (!verts || count <= 0 || !s_vring || !s_rt || !s_top || !s_bottom) return;

    /* Flush any pending game geometry first; the ring stays coherent. */
    pc_plat_draw_flush();

    if (s_vring_used + count > VTX_RING_CAP) return;
    int first = s_vring_used;
    memcpy(s_vring + first, verts, (size_t)count * sizeof(PlatVtx));
    s_vring_used += count;

    C3D_RenderTarget* free = (s_rt == s_top) ? s_bottom : s_top;
    C3D_FrameDrawOn(free);

    int W = (free == s_bottom) ? BOT_W : TOP_W;

    /* Orthographic projection mapping free-screen pixel (x, y) with a top-left
     * origin to NDC upright on the stored framebuffer (see the scissor mapping
     * for the same 1:1 pixel transform). */
    C3D_Mtx ovm;
    ovm.r[0] = FVec4_New(0.0f, -2.0f / 240.0f, 0.0f, 1.0f);
    ovm.r[1] = FVec4_New(-2.0f / (float)W, 0.0f, 0.0f, 1.0f);
    ovm.r[2] = FVec4_New(0.0f, 0.0f, 0.0f, 0.0f);
    ovm.r[3] = FVec4_New(0.0f, 0.0f, 0.0f, 1.0f);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, s_uLoc_projView, &ovm);

    /* The game may have left the texmtx/uvscale uniforms transformed; reset
     * them to identity so the overlay's raw UVs sample the texture directly. */
    for (int unit = 0; unit < 3; unit++) {
        if (s_uLoc_texmtx[unit] >= 0) {
            C3D_FVUnifSet(GPU_VERTEX_SHADER, s_uLoc_texmtx[unit],   1.0f, 0.0f, 0.0f, 0.0f);
            C3D_FVUnifSet(GPU_VERTEX_SHADER, s_uLoc_texmtx[unit]+1, 0.0f, 1.0f, 0.0f, 0.0f);
        }
        if (s_uLoc_uvscale[unit] >= 0)
            C3D_FVUnifSet(GPU_VERTEX_SHADER, s_uLoc_uvscale[unit], 1.0f, 1.0f, 1.0f, 1.0f);
    }

    /* Pass-through TEV: out = texture * vertex colour. */
    C3D_TexEnv* env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    C3D_TexEnvSrc(env, C3D_RGB, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
    C3D_TexEnvFunc(env, C3D_RGB, GPU_MODULATE);
    C3D_TexEnvSrc(env, C3D_Alpha, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
    C3D_TexEnvFunc(env, C3D_Alpha, GPU_MODULATE);
    for (int i = 1; i < 6; i++) {
        C3D_TexEnv* e = C3D_GetTexEnv(i);
        C3D_TexEnvInit(e);
        C3D_TexEnvSrc(e, C3D_Both, GPU_PREVIOUS, 0, 0);
        C3D_TexEnvFunc(e, C3D_Both, GPU_REPLACE);
    }

    if (tex) {
        PcTexEntry* e = (PcTexEntry*)tex;
        C3D_TexBind(0, (C3D_Tex*)&e->tex);
        e->last_used_frame = s_log_frame;
    } else {
        C3D_TexBind(0, &s_white_tex);
    }

    /* Overlay state: no depth, alpha blend, no cull, no scissor, alpha always
     * passes, every colour channel writes. */
    C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_ALL);
    C3D_AlphaTest(false, GPU_ALWAYS, 0);
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD,
                   GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA,
                   GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA);
    C3D_CullFace(GPU_CULL_NONE);
    C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);

    C3D_DrawArrays(GPU_TRIANGLES, first, count);
}

/* Overlay scissor. The overlay projection maps free-screen pixel (x,y)
 * (top-left origin) to the stored framebuffer via
 *     fx = tw - tw*x/W,  fy = th - th*y/240
 * (W = overlay width, tw/th = free target's pixel dims, which are stored
 * rotated). The scissor applies in that same post-viewport space, so map the
 * rect through the identical transform. */
void pc_plat_overlay_scissor(int x0, int y0, int x1, int y1) {
    if (!s_rt || !s_top || !s_bottom) { C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0); return; }
    if (x1 <= x0 || y1 <= y0) { C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0); return; }
    C3D_RenderTarget* free = (s_rt == s_top) ? s_bottom : s_top;
    int tw = (int)free->frameBuf.width;    /* stored framebuffer pixel width  (240) */
    int th = (int)free->frameBuf.height;   /* stored framebuffer pixel height (320/400) */
    int W  = (free == s_bottom) ? BOT_W : TOP_W;
    int l = tw - (tw * x1) / W;
    int r = tw - (tw * x0) / W;
    int t = th - (th * y1) / BOT_H;
    int b = th - (th * y0) / BOT_H;
    C3D_SetScissor(GPU_SCISSOR_NORMAL, l, t, r, b);
}

void pc_plat_overlay_screen_size(int* w, int* h) {
    if (w) *w = 0;
    if (h) *h = 0;
    if (!s_rt || !s_top || !s_bottom) return;
    C3D_RenderTarget* free = (s_rt == s_top) ? s_bottom : s_top;
    if (w) *w = (free == s_bottom) ? BOT_W : TOP_W;
    if (h) *h = BOT_H;
}

void pc_plat_tex_release(void* handle) {
    if (!handle) return;
    for (int i = 0; i < s_texcache_n; i++)
        if (&s_texcache[i] == handle && s_texcache[i].used) {
            discard_texture_entry(&s_texcache[i]);
            return;
        }
}

void pc_plat_touch_read(int* x, int* y, int* held) {
    if (x) *x = 0;
    if (y) *y = 0;
    if (held) *held = 0;
    u32 touch = hidKeysHeld() & KEY_TOUCH;
    if (touch && (x || y)) {
        touchPosition tp;
        hidTouchRead(&tp);
        if (x) *x = tp.px;
        if (y) *y = tp.py;
    }
    if (held) *held = touch ? 1 : 0;
}

/* Draw the dot-grid pattern full-screen on the bottom target. Called from
 * frame_begin while a submenu routes the game frame to the bottom, before the
 * game draws the submenu UI over it. Pass-through TEV + orthographic
 * projection, with the bottom's landscape dims and a repeat-wrapped tiling
 * texture. */
static void pattern_bg_draw_bottom(void) {
    if (!s_pattern_ok || !s_bottom || !s_rt || !s_vring) return;
    if (s_vring_used + 6 > VTX_RING_CAP) return;

    /* Animate the grass: rebuild the tile with the current time so the blades
     * sway. Time is derived from the frame counter in pc_3ds_glue.c. */
    {
        extern u32 pc_frame_counter;
        grass_tile_build((float)pc_frame_counter / 60.0f);
    }

    pc_plat_draw_flush();
    C3D_FrameDrawOn(s_bottom);

    int first = s_vring_used;
    float x = 0, y = 0, w = (float)BOT_W, h = (float)BOT_H;
    const float r = 1, g = 1, b = 1, a = 1;
    PlatVtx q[6] = {
        { x,     y,     0, 0,0,1, r,g,b,a,  0,      0 },
        { x,     y + h, 0, 0,0,1, r,g,b,a,  0,      PTN_V },
        { x + w, y,     0, 0,0,1, r,g,b,a,  PTN_U,  0 },
        { x + w, y,     0, 0,0,1, r,g,b,a,  PTN_U,  0 },
        { x,     y + h, 0, 0,0,1, r,g,b,a,  0,      PTN_V },
        { x + w, y + h, 0, 0,0,1, r,g,b,a,  PTN_U,  PTN_V },
    };
    memcpy(s_vring + first, q, sizeof(q));
    s_vring_used += 6;

    C3D_Mtx ovm;
    ovm.r[0] = FVec4_New(0.0f, -2.0f / 240.0f, 0.0f, 1.0f);
    ovm.r[1] = FVec4_New(-2.0f / (float)BOT_W, 0.0f, 0.0f, 1.0f);
    ovm.r[2] = FVec4_New(0.0f, 0.0f, 0.0f, 0.0f);
    ovm.r[3] = FVec4_New(0.0f, 0.0f, 0.0f, 1.0f);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, s_uLoc_projView, &ovm);
    for (int unit = 0; unit < 3; unit++) {
        if (s_uLoc_texmtx[unit] >= 0) {
            C3D_FVUnifSet(GPU_VERTEX_SHADER, s_uLoc_texmtx[unit],   1.0f, 0.0f, 0.0f, 0.0f);
            C3D_FVUnifSet(GPU_VERTEX_SHADER, s_uLoc_texmtx[unit]+1, 0.0f, 1.0f, 0.0f, 0.0f);
        }
        if (s_uLoc_uvscale[unit] >= 0)
            C3D_FVUnifSet(GPU_VERTEX_SHADER, s_uLoc_uvscale[unit], 1.0f, 1.0f, 1.0f, 1.0f);
    }
    C3D_TexEnv* env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    C3D_TexEnvSrc(env, C3D_RGB, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
    C3D_TexEnvFunc(env, C3D_RGB, GPU_MODULATE);
    C3D_TexEnvSrc(env, C3D_Alpha, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
    C3D_TexEnvFunc(env, C3D_Alpha, GPU_MODULATE);
    for (int i = 1; i < 6; i++) {
        C3D_TexEnv* e = C3D_GetTexEnv(i);
        C3D_TexEnvInit(e);
        C3D_TexEnvSrc(e, C3D_Both, GPU_PREVIOUS, 0, 0);
        C3D_TexEnvFunc(e, C3D_Both, GPU_REPLACE);
    }
    C3D_TexBind(0, &s_pattern_tex.tex);
    C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_ALL);
    C3D_AlphaTest(false, GPU_ALWAYS, 0);
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD,
                   GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA,
                   GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA);
    C3D_CullFace(GPU_CULL_NONE);
    C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
    C3D_DrawArrays(GPU_TRIANGLES, first, 6);

    C3D_FrameDrawOn(s_rt);   /* restore the game target */
}

/* Capture the top (non-touch) screen once, on the submenu-open rising edge.
 * The world was rendered to the top until the submenu opened, so a single
 * readback here freezes it; the result is redrawn on the top each submenu
 * frame. Runs at frame_begin before C3D_FrameBegin, where the GX queue is
 * idle (previous C3D_FrameEnd drained it) so the transfer is synchronous-safe.
 * One readback per open — no per-frame cost. */
static void world_bg_capture(void) {
    if (!s_world_ok || !s_top) return;
    u8* linear = s_wb_linear;
    u8* land = s_wb_land;
    u8* tiled = s_wb_tiled;
    if (!linear || !land || !tiled) return;

    int fw = WB_FW, fh = WB_FH;
    int rw = WB_RW, rh = WB_RH;

    u32 xfer = GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) |
               GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) |
               GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGBA8) |
               GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO);

    /* Out-of-frame C3D_SyncDisplayTransfer (safe path): flushes the idle GX
     * queue, submits this transfer, and waits on its PPF. Same as the EFB
     * capture, which runs at frame_end. */
    C3D_SyncDisplayTransfer((u32*)s_top->frameBuf.colorBuf, GX_BUFFER_DIM(fw, fh),
                            (u32*)linear, GX_BUFFER_DIM(fw, fh), xfer);

    /* Fused 2x2 box-average + rotate, identical mapping to the EFB capture
     * (landscape: row 0 = screen top, column 0 = screen left). */
    for (int y = 0; y < rw; y++) {
        u8* dst = land + (y * rh + 0) * 4;
        for (int x = 0; x < rh; x++) {
            int rxx = x;
            int ryy = rw - 1 - y;
            const u8* p0 = linear + ((2 * rxx + 0) * fw + (2 * ryy + 0)) * 4;
            const u8* p1 = linear + ((2 * rxx + 1) * fw + (2 * ryy + 0)) * 4;
            const u8* p2 = linear + ((2 * rxx + 0) * fw + (2 * ryy + 1)) * 4;
            const u8* p3 = linear + ((2 * rxx + 1) * fw + (2 * ryy + 1)) * 4;
            dst[0] = (u8)(((unsigned)p0[3] + p1[3] + p2[3] + p3[3]) >> 2);
            dst[1] = (u8)(((unsigned)p0[2] + p1[2] + p2[2] + p3[2]) >> 2);
            dst[2] = (u8)(((unsigned)p0[1] + p1[1] + p2[1] + p3[1]) >> 2);
            dst[3] = (u8)(((unsigned)p0[0] + p1[0] + p2[0] + p3[0]) >> 2);
            dst += 4;
        }
    }

    tile_rgba(land, tiled, WB_RH, WB_RW, WB_PW, WB_PH, 1);
    C3D_TexUpload(&s_world_tex.tex, tiled);
    s_st_projView_dirty = 1;
    s_st_tex[0] = s_st_tex[1] = s_st_tex[2] = (const void*)-1;
    s_world_has = true;
    pc_plat_diag("world_bg: frozen top captured\n");
}

/* Draw the captured world full-screen on the top (non-touch) target while a
 * submenu is routed to the bottom. Pass-through TEV + orthographic projection,
 * landscape dims (TOP_W x TOP_H), mirroring the pattern draw. */
static void world_bg_draw_top(void) {
    if (!s_world_ok || !s_world_has || !s_top || !s_rt || !s_vring) return;
    if (s_vring_used + 6 > VTX_RING_CAP) return;

    pc_plat_draw_flush();
    C3D_FrameDrawOn(s_top);

    int first = s_vring_used;
    float x = 0, y = 0, w = (float)TOP_W, h = (float)TOP_H;
    const float r = 1, g = 1, b = 1, a = 1;
    PlatVtx q[6] = {
        { x,     y,     0, 0,0,1, r,g,b,a,  0, 0 },
        { x,     y + h, 0, 0,0,1, r,g,b,a,  0, 1 },
        { x + w, y,     0, 0,0,1, r,g,b,a,  1, 0 },
        { x + w, y,     0, 0,0,1, r,g,b,a,  1, 0 },
        { x,     y + h, 0, 0,0,1, r,g,b,a,  0, 1 },
        { x + w, y + h, 0, 0,0,1, r,g,b,a,  1, 1 },
    };
    memcpy(s_vring + first, q, sizeof(q));
    s_vring_used += 6;

    C3D_Mtx ovm;
    ovm.r[0] = FVec4_New(0.0f, -2.0f / 240.0f, 0.0f, 1.0f);
    ovm.r[1] = FVec4_New(-2.0f / (float)TOP_W, 0.0f, 0.0f, 1.0f);
    ovm.r[2] = FVec4_New(0.0f, 0.0f, 0.0f, 0.0f);
    ovm.r[3] = FVec4_New(0.0f, 0.0f, 0.0f, 1.0f);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, s_uLoc_projView, &ovm);
    for (int unit = 0; unit < 3; unit++) {
        if (s_uLoc_texmtx[unit] >= 0) {
            C3D_FVUnifSet(GPU_VERTEX_SHADER, s_uLoc_texmtx[unit],   1.0f, 0.0f, 0.0f, 0.0f);
            C3D_FVUnifSet(GPU_VERTEX_SHADER, s_uLoc_texmtx[unit]+1, 0.0f, 1.0f, 0.0f, 0.0f);
        }
        if (s_uLoc_uvscale[unit] >= 0)
            C3D_FVUnifSet(GPU_VERTEX_SHADER, s_uLoc_uvscale[unit], 1.0f, 1.0f, 1.0f, 1.0f);
    }
    C3D_TexEnv* env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    C3D_TexEnvSrc(env, C3D_RGB, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
    C3D_TexEnvFunc(env, C3D_RGB, GPU_MODULATE);
    C3D_TexEnvSrc(env, C3D_Alpha, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
    C3D_TexEnvFunc(env, C3D_Alpha, GPU_MODULATE);
    for (int i = 1; i < 6; i++) {
        C3D_TexEnv* e = C3D_GetTexEnv(i);
        C3D_TexEnvInit(e);
        C3D_TexEnvSrc(e, C3D_Both, GPU_PREVIOUS, 0, 0);
        C3D_TexEnvFunc(e, C3D_Both, GPU_REPLACE);
    }
    C3D_TexBind(0, &s_world_tex.tex);
    C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_ALL);
    C3D_AlphaTest(false, GPU_ALWAYS, 0);
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD,
                   GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA,
                   GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA);
    C3D_CullFace(GPU_CULL_NONE);
    C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
    C3D_DrawArrays(GPU_TRIANGLES, first, 6);

    C3D_FrameDrawOn(s_rt);   /* restore the game target */
}

void pc_plat_frame_begin(void) {
    s_vring_used = 0;
    g_perf_vring_overflow = 0;
    g_dbg_vcmin = 1.0f; g_dbg_vcmax = 0.0f; g_dbg_vc_n = 0;
    s_log_frame++;
    AC_LOG("--- FRAME %d START ---\n", s_log_frame);

    /* Route the real game-rendered submenu (Inventory/Map) to the bottom touch
     * screen. The bottom carries the game's submenu frame over the platform's
     * pattern backdrop. */
    s_submenu_active = pc_3ds_submenu_on_bottom();

    /* Frozen world backdrop: on the submenu-open rising edge, capture the top
     * screen once. It still holds the world rendered while the submenu was
     * closed, and doing it here (before C3D_FrameBegin clears it) is one
     * readback per open, not per frame. */
    if (s_submenu_active && !s_submenu_was)
        world_bg_capture();
    s_submenu_was = s_submenu_active;

    /* Invalidate the per-draw state cache: citro3d state is re-established each
     * frame, so the first draw must re-emit TEV/depth/cull/texture. */
    s_st_texmtx_dirty = 1;
    s_st_projView_dirty = 1;
    s_st_tex[0] = s_st_tex[1] = s_st_tex[2] = (const void*)-1;
    s_st_dep_en = -1; s_st_dep_cmp = -1; s_st_dep_wr = -1;
    s_st_color_wr = -1; s_st_alpha_wr = -1;
    s_st_cull = -1;
    s_st_at_en = -1; s_st_at_cmp = -1; s_st_at_ref = -1;
    s_st_bl_type = -1; s_st_bl_src = -1; s_st_bl_dst = -1; s_st_bl_op = -1;
    s_batch_active = 0;

    C3D_FrameBegin(0);
    C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);

    /* On a screen switch, also draw-on + clear the now-inactive target this
     * frame so it presents solid black instead of a stuck copy of the last
     * frame. (C3D_FrameDrawOn marks a target for presentation; a target never
     * drawn-on is never transferred to its LCD framebuffer.) */
    if (s_old_rt) {
        C3D_FrameDrawOn(s_old_rt);
        C3D_RenderTargetClear(s_old_rt, C3D_CLEAR_ALL, s_clear, 0);
        s_old_rt = NULL;
    }

    C3D_RenderTargetClear(s_rt, C3D_CLEAR_ALL, s_clear, 0);
    C3D_FrameDrawOn(s_rt);

    /* Bind the single per-frame vertex buffer once; draws index it via 'first'. */
    if (s_vring) {
        C3D_BufInfo* buf = C3D_GetBufInfo();
        BufInfo_Init(buf);
        BufInfo_Add(buf, s_vring, sizeof(PlatVtx), 4, 0x3210); /* attribs 0,1,2,3 */
    }

    /* Route the real game-rendered submenu (Inventory/Map) to the bottom touch
     * screen. When the target changes mid-frame, re-clear + re-bind the final
     * target so the game's draws land on the right screen. (s_submenu_active
     * was resolved at the top of frame_begin, above.) */
    if (s_submenu_active) {
        if (s_rt != s_bottom)
            pc_plat_set_screen(1);
        C3D_RenderTargetClear(s_rt, C3D_CLEAR_ALL, s_clear, 0);
        C3D_FrameDrawOn(s_rt);
        pattern_bg_draw_bottom();   /* dot-grid backdrop under the submenu UI */
        world_bg_draw_top();        /* frozen world backdrop on the top screen */
        C3D_FrameDrawOn(s_rt);      /* (re)bind the game target */
    } else if (s_rt != (g_pc_3ds_manual_bottom ? s_bottom : s_top)) {
        pc_plat_set_screen(g_pc_3ds_manual_bottom);  /* manual toggle preference */
        C3D_RenderTargetClear(s_rt, C3D_CLEAR_ALL, s_clear, 0);
        C3D_FrameDrawOn(s_rt);
    }

    /* Always show the AC grass pattern on the bottom (touch) screen while the
     * game renders to the top: it is the backdrop for the submenu UI when open
     * (handled above) and also sits behind the free-screen overlay when idle,
     * so the bottom screen never shows a blank/black frame. */
    if (s_rt == s_top && s_pattern_ok)
        pattern_bg_draw_bottom();
}

/* Block until the next vertical blank — one VI retrace at 60 Hz. */
void pc_plat_wait_vblank(void) {
    gspWaitForVBlank();
}

void pc_plat_frame_end(void) {
    pc_plat_draw_flush();   /* emit the final pending batch before presenting */
    if (!s_submenu_active)
        pc_ovl_render();    /* free-screen overlay: suppressed while the real
                             * submenu owns the bottom screen */
    C3D_FrameEnd(0);
    if (s_pending_cap_dest)
        pc_plat_efb_capture_finish();   /* queue drained: safe synchronous readback */

    /* TEMP-DIAG: dump the top screen as ASCII when CI8 textures were used. */
    {
        extern int s_frame_had_ci8;
        static int dump_n = 0;
        if (s_frame_had_ci8 && s_cap_ready && dump_n < 14 && s_top) {
            s_frame_had_ci8 = 0;
            dump_n++;
            int fw = 240, fh = 400;
            u32 xfer = GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) |
                       GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) |
                       GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGBA8) |
                       GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO);
            C3D_SyncDisplayTransfer((u32*)s_top->frameBuf.colorBuf, GX_BUFFER_DIM(fw, fh),
                                    (u32*)s_cap_linear, GX_BUFFER_DIM(fw, fh), xfer);
            AC_LOG("--- SCREEN dump %d ---\n", dump_n);
            /* TEMP-DIAG: full-screen coarse color scan (step 20 LCD px).
             * Bytes are A,B,G,R; true RGB = (b[3], b[2], b[1]). */
            {
                static const char cls[] = "RBGY#X+.";
                AC_LOG("scan %dx%d:\n", 400 / 20, 240 / 20);
                for (int ly = 0; ly < 240; ly += 20) {
                    for (int lx = 0; lx < 400; lx += 20) {
                        int bx = fw - 1 - ly, by = fh - 1 - lx;
                        const u8* p = s_cap_linear + (bx * fw + by) * 4;
                        int r = p[3], g = p[2], b = p[1], a = p[0];
                        char c = '.';
                        if (a < 128) c = '.';
                        else if (r > 190 && g > 150 && b < 170) c = 'R';
                        else if (r < 170 && g > 190 && b < 170) c = 'G';
                        else if (r < 170 && g < 170 && b > 190) c = 'B';
                        else if (r > 200 && g > 200 && b < 150) c = 'Y';
                        else if (r > 190 && g > 190 && b > 190) c = '#';
                        else if (r < 70 && g < 70 && b < 70) c = 'X';
                        else if (r + g + b > 320) c = '+';
                        else c = '-';
                        AC_LOG("%c", c);
                    }
                    AC_LOG("\n");
                }
            }
            /* Crop the submenu grid area: LCD x 180..400, y 60..220, 2x2/char. */
            for (int row = 0; row < 80; row++) {
                char line[120]; int li = 0;
                for (int col = 0; col < 110; col++) {
                    int lx = 180 + col*2, ly = 60 + row*2;
                    int bx = fw - 1 - ly, by = fh - 1 - lx;
                    const u8* p = s_cap_linear + (bx * fw + by) * 4;
                    int r = p[0], g = p[1], b = p[2];
                    float lum = 0.299f*r + 0.587f*g + 0.114f*b;
                    char ch;
                    if (r > 200 && g < 160 && b < 160) ch = 'R';
                    else if (b > 200 && r < 160) ch = 'B';
                    else if (g > 200 && r < 160 && b < 160) ch = 'G';
                    else if (r > 200 && g > 200 && b < 160) ch = 'Y';
                    else if (lum > 200) ch = '#';
                    else if (lum > 120) ch = 'X';
                    else if (lum > 40) ch = '+';
                    else if (lum > 10) ch = '.';
                    else ch = ' ';
                    line[li++] = ch;
                }
                line[li] = 0;
                AC_LOG("%s\n", line);
            }
        } else {
            s_frame_had_ci8 = 0;
        }
    }

    AC_LOG("--- FRAME %d END ---\n", s_log_frame);
}
