/* pc_3ds_tex.c - GX textures -> citro3d (C3D_Tex), decomp-side.
 *
 * Decodes GC tiled texture formats to linear RGBA8 (decoders ported verbatim
 * from pc/src/pc_gx_texture.c), then hands the RGBA8 to the platform layer
 * (pc_plat_tex_*) which tiles it for PICA and builds a cached C3D_Tex. Talks to
 * citro3d only through pc_3ds_backend.h wrappers.
 *
 * TEXEL0/TEXEL1 are tracked per GX texmap and bound independently according to
 * each TEV stage GXSetTevOrder state.
 *
 * NOTE: functions implemented here must be removed from pc_3ds_gx_stubs.c.
 */
#include "pc_platform.h"
#include "pc_3ds_backend.h"
#include <string.h>
#include <stdlib.h>

/* GC texture / TLUT format constants (hardcoded to avoid pulling GXEnum.h). */
#define GX_TF_I4     0x0
#define GX_TF_I8     0x1
#define GX_TF_IA4    0x2
#define GX_TF_IA8    0x3
#define GX_TF_RGB565 0x4
#define GX_TF_RGB5A3 0x5
#define GX_TF_RGBA8  0x6
#define GX_TF_C4     0x8
#define GX_TF_C8     0x9
#define GX_TF_CMPR   0xE
#define GX_TL_IA8    0
#define GX_TL_RGB565 1
#define GX_TL_RGB5A3 2
#define GX_TEXMAP_NULL 0xFF

/* GXTexObj layout (TARGET_PC: 22 u32) — must match pc/src/pc_gx_texture.c. */
#define TEXOBJ_IMAGE_PTR   0
#define TEXOBJ_WIDTH       1
#define TEXOBJ_HEIGHT      2
#define TEXOBJ_FORMAT      3
#define TEXOBJ_WRAP_S      4
#define TEXOBJ_WRAP_T      5
#define TEXOBJ_MIPMAP      6
#define TEXOBJ_MIN_FILTER  7
#define TEXOBJ_MAG_FILTER  8
#define TEXOBJ_TLUT_NAME   17
#define TEXOBJ_SIZE        22
#define TLUTOBJ_DATA       0
#define TLUTOBJ_FORMAT     1
#define TLUTOBJ_N_ENTRIES  2

/* Texture binding state, queried by pc_3ds_gx.c's flush via pc_3ds_active_texture().
 * Tracked PER texmap id: emu64 loads all 8 texmap slots per material (most empty),
 * so a single "current texture" would be clobbered by the empty slots. The draw
 * uses whichever texmap TEV stage 0 references. */
static void* s_tex_for_map[8] = { 0 };
static int   s_stage0_map      = GX_TEXMAP_NULL;
static int   s_stage0_textured = 0;
static void* s_last_active_tex = NULL;

void* pc_3ds_active_texture(void) {
    if (!s_stage0_textured || s_stage0_map < 0 || s_stage0_map >= 8) return NULL;
    return s_tex_for_map[s_stage0_map];
}

void* pc_3ds_texture_for_map(int map) {
    if (map < 0 || map >= 8) return NULL;
    return s_tex_for_map[map];
}

void pc_3ds_texture_handle_evicted(const void* handle) {
    if (!handle) return;
    for (int map = 0; map < 8; map++)
        if (s_tex_for_map[map] == handle) s_tex_for_map[map] = NULL;
    if (s_last_active_tex == handle) s_last_active_tex = NULL;
}

int pc_3ds_texture_handle_is_bound(const void* handle) {
    if (!handle) return 0;
    for (int map = 0; map < 8; map++)
        if (s_tex_for_map[map] == handle) return 1;
    return 0;
}

void* pc_3ds_texture_for_tev(const PcTevState* tev) {
    if (!tev) return pc_3ds_active_texture();
    int nst = tev->nstages;
    if (nst < 1) nst = 1;
    if (nst > 8) nst = 8;
    for (int i = 0; i < nst; i++) {
        int map = tev->stage[i].tex_map;
        if (map >= 0 && map < 8 && s_tex_for_map[map])
            return s_tex_for_map[map];
    }
    return NULL;
}

extern void pc_3ds_gx_flush_if_complete(void);  /* in pc_3ds_gx.c */

/* --- temporary texture diagnostics (printed from VIWaitForRetrace) --- */
int g_dbg_load_ok = 0, g_dbg_load_fail = 0, g_dbg_load_skip = 0,
    g_dbg_load_cached = 0, g_dbg_load_unkfmt = 0;
int g_dbg_efb_hits = 0; /* EFB-snapshot bypass hits in GXLoadTexObj */

/* --- TLUT slots --- (is_be: 1 = ROM/JSystem big-endian, 0 = emu64 native LE) */
static struct { const void* data; int format; int n_entries; int is_be; } s_tlut[16];

/* emu64 marks its software-converted (native little-endian) palettes via this. */
void pc_gx_tlut_set_native_le(unsigned int idx) {
    if (idx < 16) s_tlut[idx].is_be = 0;
}

/* =================================================================== */
/* GC texture format decoders (tile layout -> linear RGBA8)            */
/* Ported verbatim from pc/src/pc_gx_texture.c.                        */
/* =================================================================== */
static inline u16 read_be16(const u8* p) { return (u16)((p[0] << 8) | p[1]); }

static void decode_I4(const u8* src, u8* dst, int w, int h) {
    int bw = (w + 7) / 8, bh = (h + 7) / 8;
    for (int by = 0; by < bh; by++) for (int bx = 0; bx < bw; bx++)
        for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x += 2) {
            u8 val = *src++;
            int px0 = bx * 8 + x, py = by * 8 + y, px1 = px0 + 1;
            u8 i0 = (val >> 4) | (val & 0xF0);
            u8 i1 = (val & 0x0F) | ((val & 0x0F) << 4);
            if (px0 < w && py < h) { int idx = (py*w+px0)*4; dst[idx]=dst[idx+1]=dst[idx+2]=i0; dst[idx+3]=i0; }
            if (px1 < w && py < h) { int idx = (py*w+px1)*4; dst[idx]=dst[idx+1]=dst[idx+2]=i1; dst[idx+3]=i1; }
        }
}
static void decode_I8(const u8* src, u8* dst, int w, int h) {
    int bw = (w + 7) / 8, bh = (h + 3) / 4;
    for (int by = 0; by < bh; by++) for (int bx = 0; bx < bw; bx++)
        for (int y = 0; y < 4; y++) for (int x = 0; x < 8; x++) {
            u8 val = *src++;
            int px = bx*8+x, py = by*4+y;
            if (px < w && py < h) { int idx=(py*w+px)*4; dst[idx]=dst[idx+1]=dst[idx+2]=val; dst[idx+3]=val; }
        }
}
static void decode_IA4(const u8* src, u8* dst, int w, int h) {
    int bw = (w + 7) / 8, bh = (h + 3) / 4;
    for (int by = 0; by < bh; by++) for (int bx = 0; bx < bw; bx++)
        for (int y = 0; y < 4; y++) for (int x = 0; x < 8; x++) {
            u8 val = *src++;
            int px = bx*8+x, py = by*4+y;
            if (px < w && py < h) {
                u8 a = (val >> 4) | (val & 0xF0);
                u8 i = (val & 0x0F) | ((val & 0x0F) << 4);
                int idx=(py*w+px)*4; dst[idx]=dst[idx+1]=dst[idx+2]=i; dst[idx+3]=a;
            }
        }
}
static void decode_IA8(const u8* src, u8* dst, int w, int h) {
    int bw = (w + 3) / 4, bh = (h + 3) / 4;
    for (int by = 0; by < bh; by++) for (int bx = 0; bx < bw; bx++)
        for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) {
            u8 a = *src++, i = *src++;
            int px = bx*4+x, py = by*4+y;
            if (px < w && py < h) { int idx=(py*w+px)*4; dst[idx]=dst[idx+1]=dst[idx+2]=i; dst[idx+3]=a; }
        }
}
static void decode_RGB565(const u8* src, u8* dst, int w, int h) {
    int bw = (w + 3) / 4, bh = (h + 3) / 4;
    for (int by = 0; by < bh; by++) for (int bx = 0; bx < bw; bx++)
        for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) {
            u16 val = (src[0] << 8) | src[1]; src += 2;
            int px = bx*4+x, py = by*4+y;
            if (px < w && py < h) {
                u8 r = ((val >> 11) & 0x1F) * 255 / 31;
                u8 g = ((val >> 5) & 0x3F) * 255 / 63;
                u8 b = (val & 0x1F) * 255 / 31;
                int idx=(py*w+px)*4; dst[idx]=r; dst[idx+1]=g; dst[idx+2]=b; dst[idx+3]=255;
            }
        }
}
static void decode_rgb5a3_entry(u16 val, u8* r, u8* g, u8* b, u8* a) {
    if (val & 0x8000) {
        *r = ((val >> 10) & 0x1F) * 255 / 31; *g = ((val >> 5) & 0x1F) * 255 / 31;
        *b = (val & 0x1F) * 255 / 31; *a = 255;
    } else {
        *a = ((val >> 12) & 0x07) * 255 / 7; *r = ((val >> 8) & 0x0F) * 255 / 15;
        *g = ((val >> 4) & 0x0F) * 255 / 15; *b = (val & 0x0F) * 255 / 15;
    }
}
static void decode_rgb565_entry(u16 val, u8* r, u8* g, u8* b, u8* a) {
    *r = (u8)(((val >> 11) & 0x1F) * 255 / 31); *g = (u8)(((val >> 5) & 0x3F) * 255 / 63);
    *b = (u8)((val & 0x1F) * 255 / 31); *a = 255;
}
static void decode_RGB5A3(const u8* src, u8* dst, int w, int h) {
    int bw = (w + 3) / 4, bh = (h + 3) / 4;
    for (int by = 0; by < bh; by++) for (int bx = 0; bx < bw; bx++)
        for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) {
            u16 val = (src[0] << 8) | src[1]; src += 2;
            int px = bx*4+x, py = by*4+y;
            if (px < w && py < h) { int idx=(py*w+px)*4; decode_rgb5a3_entry(val,&dst[idx],&dst[idx+1],&dst[idx+2],&dst[idx+3]); }
        }
}
static void decode_RGBA8(const u8* src, u8* dst, int w, int h) {
    int bw = (w + 3) / 4, bh = (h + 3) / 4;
    for (int by = 0; by < bh; by++) for (int bx = 0; bx < bw; bx++) {
        u8 ar[16][2];
        for (int i = 0; i < 16; i++) { ar[i][0] = *src++; ar[i][1] = *src++; }
        for (int i = 0; i < 16; i++) {
            int x = i % 4, y = i / 4, px = bx*4+x, py = by*4+y;
            u8 g = *src++, b = *src++;
            if (px < w && py < h) { int idx=(py*w+px)*4; dst[idx]=ar[i][1]; dst[idx+1]=g; dst[idx+2]=b; dst[idx+3]=ar[i][0]; }
        }
    }
}
static void decode_CMPR(const u8* src, u8* dst, int w, int h) {
    int bw = (w + 7) / 8, bh = (h + 7) / 8;
    for (int by = 0; by < bh; by++) for (int bx = 0; bx < bw; bx++)
        for (int sub = 0; sub < 4; sub++) {
            int sx = (sub & 1) * 4, sy = (sub >> 1) * 4;
            u16 c0 = (src[0] << 8) | src[1], c1 = (src[2] << 8) | src[3]; src += 4;
            u8 pal[4][4];
            pal[0][0]=((c0>>11)&0x1F)*255/31; pal[0][1]=((c0>>5)&0x3F)*255/63; pal[0][2]=(c0&0x1F)*255/31; pal[0][3]=255;
            pal[1][0]=((c1>>11)&0x1F)*255/31; pal[1][1]=((c1>>5)&0x3F)*255/63; pal[1][2]=(c1&0x1F)*255/31; pal[1][3]=255;
            if (c0 > c1) {
                for (int c = 0; c < 3; c++) { pal[2][c]=(2*pal[0][c]+pal[1][c])/3; pal[3][c]=(pal[0][c]+2*pal[1][c])/3; }
                pal[2][3]=pal[3][3]=255;
            } else {
                for (int c = 0; c < 3; c++) pal[2][c]=(pal[0][c]+pal[1][c])/2;
                pal[2][3]=255; pal[3][0]=pal[3][1]=pal[3][2]=0; pal[3][3]=0;
            }
            for (int y = 0; y < 4; y++) {
                u8 row = *src++;
                for (int x = 0; x < 4; x++) {
                    int ci = (row >> (6 - x*2)) & 3, px = bx*8+sx+x, py = by*8+sy+y;
                    if (px < w && py < h) { int idx=(py*w+px)*4; dst[idx]=pal[ci][0]; dst[idx+1]=pal[ci][1]; dst[idx+2]=pal[ci][2]; dst[idx+3]=pal[ci][3]; }
                }
            }
        }
}
static void build_palette(const void* tlut, int fmt, int n, u8 pal[256][4], int is_be) {
    for (int i = 0; i < 256; i++) { pal[i][0]=pal[i][1]=pal[i][2]=(u8)i; pal[i][3]=255; }
    if (!tlut || n <= 0) return;
    if (n > 256) n = 256;
    const u8* pb = (const u8*)tlut;
    const u16* pw = (const u16*)tlut;
    for (int i = 0; i < n; i++) {
        u16 val = is_be ? read_be16(pb + i*2) : pw[i];   /* emu64 TLUTs are native LE */
        if (fmt == GX_TL_RGB5A3)      decode_rgb5a3_entry(val,&pal[i][0],&pal[i][1],&pal[i][2],&pal[i][3]);
        else if (fmt == GX_TL_RGB565) decode_rgb565_entry(val,&pal[i][0],&pal[i][1],&pal[i][2],&pal[i][3]);
        else if (is_be) { pal[i][0]=pal[i][1]=pal[i][2]=(u8)(val>>8); pal[i][3]=(u8)(val&0xFF); } /* IA8 BE */
        else            { pal[i][0]=pal[i][1]=pal[i][2]=(u8)(val&0xFF); pal[i][3]=(u8)(val>>8); } /* IA8 LE */
    }
}
static void decode_CI4(const u8* src, u8* dst, int w, int h, const u8 pal[256][4]) {
    int bw = (w + 7) / 8, bh = (h + 7) / 8;
    for (int by = 0; by < bh; by++) for (int bx = 0; bx < bw; bx++)
        for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x += 2) {
            u8 val = *src++;
            int px0 = bx*8+x, py = by*8+y, px1 = px0+1, ci0 = (val>>4)&0xF, ci1 = val&0xF;
            if (px0 < w && py < h) { int idx=(py*w+px0)*4; dst[idx]=pal[ci0][0]; dst[idx+1]=pal[ci0][1]; dst[idx+2]=pal[ci0][2]; dst[idx+3]=pal[ci0][3]; }
            if (px1 < w && py < h) { int idx=(py*w+px1)*4; dst[idx]=pal[ci1][0]; dst[idx+1]=pal[ci1][1]; dst[idx+2]=pal[ci1][2]; dst[idx+3]=pal[ci1][3]; }
        }
}
static void decode_CI8(const u8* src, u8* dst, int w, int h, const u8 pal[256][4]) {
    int bw = (w + 7) / 8, bh = (h + 3) / 4;
    for (int by = 0; by < bh; by++) for (int bx = 0; bx < bw; bx++)
        for (int y = 0; y < 4; y++) for (int x = 0; x < 8; x++) {
            u8 val = *src++;
            int px = bx*8+x, py = by*4+y;
            if (px < w && py < h) { int idx=(py*w+px)*4; dst[idx]=pal[val][0]; dst[idx+1]=pal[val][1]; dst[idx+2]=pal[val][2]; dst[idx+3]=pal[val][3]; }
        }
}
static int gc_format_bpp(u32 fmt) {
    switch (fmt) {
        case GX_TF_I4: case GX_TF_C4: case GX_TF_CMPR: return 4;
        case GX_TF_I8: case GX_TF_IA4: case GX_TF_C8: return 8;
        case GX_TF_IA8: case GX_TF_RGB565: case GX_TF_RGB5A3: return 16;
        case GX_TF_RGBA8: return 32;
        default: return 8;
    }
}
static u32 tex_hash(const void* data, int w, int h, u32 fmt) {
    if (!data || (uintptr_t)data < 0x10000) return 0;
    int n = (w * h * gc_format_bpp(fmt)) / 8;
    const u8* p = (const u8*)data;
    u32 hsh = 0x811c9dc5u;
    int lim = n < 512 ? n : 256;
    for (int i = 0; i < lim; i++) { hsh ^= p[i]; hsh *= 16777619u; }
    if (n > 512) for (int i = n - 256; i < n; i++) { hsh ^= p[i]; hsh *= 16777619u; }
    return hsh;
}

static u32 tlut_hash(const void* data, int fmt, int n_entries, int is_be) {
    if (!data || (uintptr_t)data < 0x10000 || n_entries <= 0) return 0;
    int n = n_entries * 2;
    if (n > 512) n = 512;
    const u8* p = (const u8*)data;
    u32 hsh = 0x811c9dc5u;
    for (int i = 0; i < n; i++) { hsh ^= p[i]; hsh *= 16777619u; }
    hsh ^= (u32)(fmt & 0xFF); hsh *= 16777619u;
    hsh ^= (u32)(n_entries & 0xFFFF); hsh *= 16777619u;
    hsh ^= (u32)(is_be & 1); hsh *= 16777619u;
    return hsh;
}

/* =================================================================== */
/* GX texture object API                                               */
/* =================================================================== */
void GXInitTexObj(void* obj, void* img, u16 w, u16 h, u32 fmt, u32 ws, u32 wt, u8 mip) {
    u32* o = (u32*)obj;
    memset(o, 0, TEXOBJ_SIZE * sizeof(u32));
    o[TEXOBJ_IMAGE_PTR] = (u32)(uintptr_t)img;
    o[TEXOBJ_WIDTH] = w; o[TEXOBJ_HEIGHT] = h; o[TEXOBJ_FORMAT] = fmt;
    o[TEXOBJ_WRAP_S] = ws; o[TEXOBJ_WRAP_T] = wt; o[TEXOBJ_MIPMAP] = mip;
    o[TEXOBJ_MIN_FILTER] = 1; o[TEXOBJ_MAG_FILTER] = 1;
    o[TEXOBJ_TLUT_NAME] = 0xFFFFFFFFu;
}
void GXInitTexObjCI(void* obj, void* img, u16 w, u16 h, u32 fmt, u32 ws, u32 wt, u8 mip, u32 tlut) {
    GXInitTexObj(obj, img, w, h, fmt, ws, wt, mip);
    ((u32*)obj)[TEXOBJ_TLUT_NAME] = tlut;
}
void GXInitTexObjData(void* obj, void* img) { ((u32*)obj)[TEXOBJ_IMAGE_PTR] = (u32)(uintptr_t)img; }
void GXInitTexObjLOD(void* obj, u32 minf, u32 magf, float a, float b, float c, u8 d, u8 e, u32 f) {
    (void)a;(void)b;(void)c;(void)d;(void)e;(void)f;
    ((u32*)obj)[TEXOBJ_MIN_FILTER] = minf; ((u32*)obj)[TEXOBJ_MAG_FILTER] = magf;
}
void GXInitTexObjWrapMode(void* obj, u32 s, u32 t) {
    ((u32*)obj)[TEXOBJ_WRAP_S] = s; ((u32*)obj)[TEXOBJ_WRAP_T] = t;
}

void GXInitTlutObj(void* obj, void* lut, u32 fmt, u16 n) {
    u32* o = (u32*)obj;
    memset(o, 0, 4 * sizeof(u32));
    o[TLUTOBJ_DATA] = (u32)(uintptr_t)lut; o[TLUTOBJ_FORMAT] = fmt; o[TLUTOBJ_N_ENTRIES] = n;
}
void GXLoadTlut(void* obj, u32 idx) {
    pc_3ds_gx_flush_if_complete();
    if (idx >= 16) return;
    u32* o = (u32*)obj;
    s_tlut[idx].data = (const void*)(uintptr_t)o[TLUTOBJ_DATA];
    s_tlut[idx].format = (int)o[TLUTOBJ_FORMAT];
    s_tlut[idx].n_entries = (int)o[TLUTOBJ_N_ENTRIES];
    s_tlut[idx].is_be = 1;   /* default BE (ROM/JSystem); emu64 overrides via _set_native_le */
}

void GXLoadTexObj(void* obj, u32 id) {
    pc_3ds_gx_flush_if_complete();
    if (id >= 8) return;            /* only texmap 0..7 */
    u32* o = (u32*)obj;
    void* img = (void*)(uintptr_t)o[TEXOBJ_IMAGE_PTR];
    int w = (int)o[TEXOBJ_WIDTH], h = (int)o[TEXOBJ_HEIGHT];
    u32 fmt = o[TEXOBJ_FORMAT];
    u32 ws = o[TEXOBJ_WRAP_S], wt = o[TEXOBJ_WRAP_T], filt = o[TEXOBJ_MIN_FILTER];

    if (!img || (uintptr_t)img < 0x10000 || w <= 0 || h <= 0 || w > 1024 || h > 1024) { s_tex_for_map[id] = NULL; g_dbg_load_skip++; return; }

    /* CI formats need their TLUT folded into the content key. */
    u32 tlut_key = 0;
    u32 pal_hash = 0;
    int tlut_name = (fmt == GX_TF_C4 || fmt == GX_TF_C8) ? (int)o[TEXOBJ_TLUT_NAME] : -1;
    if (tlut_name >= 0 && tlut_name < 16 && s_tlut[tlut_name].data) {
        tlut_key = (u32)(uintptr_t)s_tlut[tlut_name].data;
        pal_hash = tlut_hash(s_tlut[tlut_name].data, s_tlut[tlut_name].format,
                             s_tlut[tlut_name].n_entries, s_tlut[tlut_name].is_be);
    }

    u32 key  = o[TEXOBJ_IMAGE_PTR];
    u32 hash = tex_hash(img, w, h, fmt) ^ (pal_hash * 2654435761u);

    /* EFB snapshot bypass (prbuf submenu backgrounds from GXCopyTex). */
    {
        void* efb = pc_plat_efb_capture_find(key);
        if (efb) { s_tex_for_map[id] = efb; s_last_active_tex = efb; g_dbg_load_cached++; g_dbg_efb_hits++; return; }
    }

    /* Cache hit: bind existing C3D_Tex. */
    void* cached = pc_plat_tex_find_ex(key, hash, w, h, fmt, tlut_name, tlut_key, pal_hash,
                                       (int)ws, (int)wt, (int)filt);
    if (cached) { s_tex_for_map[id] = cached; s_last_active_tex = cached; g_dbg_load_cached++; return; }

    /* Decode GC -> linear RGBA8, then hand to the platform tiler/uploader. */
    u8* rgba = (u8*)malloc((size_t)w * h * 4);
    if (!rgba) { s_tex_for_map[id] = NULL; return; }
    memset(rgba, 0, (size_t)w * h * 4);

    u8 pal[256][4];
    if (tlut_name >= 0 && tlut_name < 16 && s_tlut[tlut_name].data)
        build_palette(s_tlut[tlut_name].data, s_tlut[tlut_name].format, s_tlut[tlut_name].n_entries, pal, s_tlut[tlut_name].is_be);
    else
        build_palette(NULL, 0, 0, pal, 1);

#ifdef TARGET_PC
    if (tlut_name >= 0 && tlut_name < 16 && s_tlut[tlut_name].data) {
        const u16* pw = (const u16*)s_tlut[tlut_name].data;
        int nn = s_tlut[tlut_name].n_entries; if (nn > 8) nn = 8;
        pc_plat_diag("TLUT raw name=%d fmt=%d n=%d be=%d v0=%04x v1=%04x v2=%04x v3=%04x p0=%02x%02x%02x%02x p1=%02x%02x%02x%02x\n",
                     tlut_name, s_tlut[tlut_name].format, s_tlut[tlut_name].n_entries, s_tlut[tlut_name].is_be,
                     nn > 0 ? pw[0] : 0, nn > 1 ? pw[1] : 0, nn > 2 ? pw[2] : 0, nn > 3 ? pw[3] : 0,
                     pal[0][0], pal[0][1], pal[0][2], pal[0][3],
                     pal[1][0], pal[1][1], pal[1][2], pal[1][3]);
    }
#endif

    switch (fmt) {
        case GX_TF_I4:     decode_I4(img, rgba, w, h); break;
        case GX_TF_I8:     decode_I8(img, rgba, w, h); break;
        case GX_TF_IA4:    decode_IA4(img, rgba, w, h); break;
        case GX_TF_IA8:    decode_IA8(img, rgba, w, h); break;
        case GX_TF_RGB565: decode_RGB565(img, rgba, w, h); break;
        case GX_TF_RGB5A3: decode_RGB5A3(img, rgba, w, h); break;
        case GX_TF_RGBA8:  decode_RGBA8(img, rgba, w, h); break;
        case GX_TF_C4:     decode_CI4(img, rgba, w, h, pal); break;
        case GX_TF_C8:     decode_CI8(img, rgba, w, h, pal); break;
        case GX_TF_CMPR:   decode_CMPR(img, rgba, w, h); break;
        default: free(rgba); s_tex_for_map[id] = NULL; g_dbg_load_unkfmt++; return;
    }

    s_tex_for_map[id] = pc_plat_tex_upload_ex(key, hash, rgba, w, h, fmt, tlut_name,
                                              tlut_key, pal_hash, (int)ws, (int)wt, (int)filt);
    if (s_tex_for_map[id]) s_last_active_tex = s_tex_for_map[id];
    if (s_tex_for_map[id]) g_dbg_load_ok++; else g_dbg_load_fail++;
    free(rgba);
}

void GXInvalidateTexAll(void) { /* no TMEM to flush; cache keys on ptr+hash */ }

/* TEV order: record each stage texcoord and texmap for GX state translation. */
extern void GXSetTevTexMap(u32 stage, int coord, int map);
void GXSetTevOrder(u32 stage, u32 coord, u32 map, u32 color) {
    (void)color;
    int textured = (map != GX_TEXMAP_NULL && map < 8);
    if (stage == 0) {
        s_stage0_map      = (int)map;
        s_stage0_textured = textured;
    }
    GXSetTevTexMap(stage, textured ? (int)coord : -1, textured ? (int)map : -1);
}
