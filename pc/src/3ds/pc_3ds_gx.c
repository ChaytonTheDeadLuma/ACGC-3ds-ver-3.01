/* pc_3ds_gx.c - GX -> citro3d backend.
 *
 * This is "decomp-side": it sees the GX/GC types and talks to citro3d ONLY
 * through the collision-free pc_3ds_backend.h wrappers (never <3ds.h> directly),
 * so libctru's symbols never meet libultra/dolphin in one TU.
 *
 * Immediate-mode vertex capture: GXBegin/GXPosition/GXColor/GXTexCoord/GXEnd
 * accumulate into a CPU batch which is flushed (transformed + drawn) as one
 * citro3d draw. GX matrices (projection + modelview) feed the vertex shader's
 * projView uniform. Mirrors the deferred-commit model in pc/src/pc_gx.c.
 *
 * NOTE: every function implemented here must be removed from the generated
 * pc_3ds_gx_stubs.c to avoid duplicate definitions.
 */
#include "pc_platform.h"
#include "pc_3ds_backend.h"
#include <string.h>
#include <stdio.h>

/* temporary texture diagnostics */
int g_dbg_draw_tex = 0, g_dbg_draw_notex = 0;

/* GX texcoord-gen constants. */
#define GX_TEXCOORD0     0
#define GX_TEXMTX0       30
#define GX_IDENTITY_MTX  60

/* GX primitive / projection constants (avoid pulling GXEnum.h into this TU). */
#define GX_QUADS         0x80
#define GX_TRIANGLES     0x90
#define GX_TRIANGLESTRIP 0x98
#define GX_TRIANGLEFAN   0xA0
#define GX_PERSPECTIVE   0
#define GX_ORTHOGRAPHIC  1

/* Matches the dolphin GXColor layout (4-byte struct, passed in r0). */
typedef struct { u8 r, g, b, a; } GXColor;

extern u32 pc_frame_counter;  /* defined in pc_3ds_glue.c */

/* Active texture for the current material (texmap referenced by TEV stage 0),
 * resolved in pc_3ds_tex.c; NULL when the material is untextured. */
extern void* pc_3ds_active_texture(void);

/* ------------------------------------------------------------------ */
/* Matrix state                                                        */
/* ------------------------------------------------------------------ */
/* All matrices row-major (clip = M * vec4(pos,1)). */
static float s_proj[16]        = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
static u32   s_proj_type       = GX_PERSPECTIVE;
static float s_posmtx[10][16];          /* modelview slots (3x4 GC -> 4x4)   */
static int   s_cur_mtx         = 0;

/* Texcoord generation: emu64 emits texel-space texcoords normalized by a 2x4
 * texture matrix (GX_TEXMTX0); J2D uses GX_IDENTITY (already-normalized coords).
 * Apply s_texmtx in the flush only when texcoord0 uses GX_TEXMTX0. */
static float s_texmtx[8]   = { 1,0,0,0,  0,1,0,0 };  /* 2x4 row-major */
static int   s_texgen0_mtx = GX_IDENTITY_MTX;

/* Per-material render state (GXSetZMode / GXSetCullMode). */
static int s_z_enable = 0;
static int s_z_func   = PC_CMP_LEQUAL;  /* GX_LEQUAL */
static int s_z_write  = 0;
static int s_cull     = PC_CULL_NONE;

/* Alpha compare (GXSetAlphaCompare) — primary test only. */
static int s_at_enable = 0;
static int s_at_func   = PC_CMP_ALWAYS;
static int s_at_ref    = 0;

/* Blend (GXSetBlendMode): enabled only for GX_BM_BLEND. */
#define GX_BM_BLEND 1
static int s_bl_enable = 0;
static int s_bl_src    = 1;  /* GX_BL_ONE  */
static int s_bl_dst    = 0;  /* GX_BL_ZERO */

/* TEV stage-0 colour combine inputs (GX_CC_* values). Default = GX_MODULATE. */
#define CC_TEXC  8
#define CC_RASC  10
#define CC_ONE   12
#define CC_KONST 14
#define CC_ZERO  15
static int s_tev0_a = CC_ZERO, s_tev0_b = CC_TEXC, s_tev0_c = CC_RASC, s_tev0_d = CC_ZERO;

/* --- TEV combine dump (diagnostic): record every unique combine AC uses to
 * sdmc:/tev.txt so the real mapping can be implemented from data, not guesses. */
#include <stdio.h>
static int s_d_num = 1;
static int s_d_cin[8][4];   /* per-stage colour in: a,b,c,d (GX_CC_*) */
static int s_d_ain[8][4];   /* per-stage alpha in                     */
static int s_d_cop[8], s_d_bias[8], s_d_scale[8];
static int s_d_map[8], s_d_chan[8];  /* per-stage texmap + colour channel */

static void tev_dump(void) {
    static unsigned seen[256]; static int nseen = 0;
    int n = s_d_num; if (n < 1) n = 1; if (n > 8) n = 8;
    unsigned h = (unsigned)n;
    for (int st = 0; st < n; st++) {
        for (int k = 0; k < 4; k++) { h = h*131 + (unsigned)s_d_cin[st][k]; h = h*131 + (unsigned)s_d_ain[st][k]; }
        h = h*131 + (unsigned)(s_d_cop[st]*7 + s_d_bias[st]*3 + s_d_scale[st]);
        h = h*131 + (unsigned)(s_d_map[st]*31 + s_d_chan[st]);
    }
    for (int i = 0; i < nseen; i++) if (seen[i] == h) return;
    if (nseen < 256) seen[nseen++] = h;
    FILE* f = fopen("sdmc:/tev.txt", "a");
    if (!f) return;
    fprintf(f, "n=%d", n);
    for (int st = 0; st < n; st++)
        fprintf(f, " || s%d cin=%d,%d,%d,%d ain=%d,%d,%d,%d op=%d bias=%d scl=%d map=%d chan=%d",
                st, s_d_cin[st][0], s_d_cin[st][1], s_d_cin[st][2], s_d_cin[st][3],
                s_d_ain[st][0], s_d_ain[st][1], s_d_ain[st][2], s_d_ain[st][3],
                s_d_cop[st], s_d_bias[st], s_d_scale[st], s_d_map[st], s_d_chan[st]);
    fputc('\n', f);
    fclose(f);
}

/* Classify stage 0 (out = d + lerp(a,b,c)) into a PC_CB_* combine mode. */
static int tev0_combine(void) {
    int a = s_tev0_a, b = s_tev0_b, c = s_tev0_c, d = s_tev0_d;
    /* out = d  (a,b,c all zero) */
    if (a == CC_ZERO && b == CC_ZERO && c == CC_ZERO)
        return (d == CC_RASC) ? PC_CB_REPLACE_COLOR : PC_CB_REPLACE_TEX;
    /* out = a  (c,d zero) */
    if (c == CC_ZERO && d == CC_ZERO) {
        if (a == CC_RASC) return PC_CB_REPLACE_COLOR;
        if (a == CC_TEXC) return PC_CB_REPLACE_TEX;
    }
    /* out = b*c  (a,d zero) */
    if (a == CC_ZERO && d == CC_ZERO) {
        int hasTex = (b == CC_TEXC || c == CC_TEXC);
        int hasRas = (b == CC_RASC || c == CC_RASC);
        if (hasTex && hasRas) return PC_CB_MODULATE;
        if (hasTex)           return PC_CB_REPLACE_TEX;   /* tex * konst/one ~ tex */
        if (hasRas)           return PC_CB_REPLACE_COLOR;
    }
    return PC_CB_MODULATE;  /* fallback */
}

/* Post-projection fixup applied in clip space:
 *  - rotate -90deg about Z for the 3DS top-screen framebuffer orientation
 *  - remap GC/GL NDC z [-1,1] to PICA z [-1,0]  (z' = (z - w) / 2)
 * Row-major. Flip rows 0/1 signs if the image comes out mirrored/rotated. */
static const float POST[16] = {
    0.0f,  1.0f, 0.0f,  0.0f,   /* x' =  y           */
   -1.0f,  0.0f, 0.0f,  0.0f,   /* y' = -x           */
    0.0f,  0.0f, 0.5f, -0.5f,   /* z' = (z - w) / 2  */
    0.0f,  0.0f, 0.0f,  1.0f,
};

static void mat4_mul(float* out, const float* a, const float* b) {
    /* out = a * b, row-major */
    float t[16];
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            t[r*4+c] = a[r*4+0]*b[0*4+c] + a[r*4+1]*b[1*4+c]
                     + a[r*4+2]*b[2*4+c] + a[r*4+3]*b[3*4+c];
        }
    }
    memcpy(out, t, sizeof(t));
}

static void mtx_init_identity(void) {
    static int done = 0;
    if (done) return;
    done = 1;
    for (int i = 0; i < 10; i++) {
        memset(s_posmtx[i], 0, sizeof(s_posmtx[i]));
        s_posmtx[i][0] = s_posmtx[i][5] = s_posmtx[i][10] = s_posmtx[i][15] = 1.0f;
    }
}

/* ------------------------------------------------------------------ */
/* Vertex capture                                                      */
/* ------------------------------------------------------------------ */
#define CAP_MAX 16384                    /* verts per GXBegin batch          */
static PcPlatVtx s_cap[CAP_MAX];
static PcPlatVtx s_exp[CAP_MAX + CAP_MAX/2]; /* quad -> triangle expansion   */
static int       s_cap_n   = 0;
static int       s_in_begin = 0;
static u32       s_prim    = GX_TRIANGLES;
static int       s_expected = 0;
static int       s_pending = 0;          /* a vertex is staged for commit    */
static PcPlatVtx s_cur;                  /* vertex under construction        */

static int s_frame_open = 0;             /* is a citro3d frame open to draw into? */

static void gx_flush(void) {
    int n = s_cap_n;
    s_in_begin = 0;
    s_cap_n = 0;
    if (n <= 0) return;

    /* Lazily open the frame on the first geometry of the visual frame. This is
     * what avoids the flashing: frames with no draws never get cleared/presented,
     * so the redundant VIWaitForRetrace calls the game makes show nothing new. */
    if (!s_frame_open) { pc_plat_frame_begin(); s_frame_open = 1; }

    /* Combined transform: POST * Projection * Modelview. */
    float pm[16], pv[16];
    mtx_init_identity();
    mat4_mul(pm, s_proj, s_posmtx[s_cur_mtx]);
    mat4_mul(pv, POST, pm);

    /* Apply this material's depth + cull + alpha-test state to the upcoming draw. */
    pc_plat_set_depth(s_z_enable, s_z_func, s_z_write);
    pc_plat_set_cull(s_cull);
    pc_plat_set_alpha_test(s_at_enable, s_at_func, s_at_ref);
    pc_plat_set_blend(s_bl_enable, s_bl_src, s_bl_dst);

    /* Bind the texture for the texmap that TEV stage 0 samples (NULL = none). */
    const void* tex = pc_3ds_active_texture();
    int combine = tev0_combine();
    extern int g_dbg_draw_tex, g_dbg_draw_notex;
    if (tex) g_dbg_draw_tex++; else g_dbg_draw_notex++;

    /* Normalize emu64's texel-space texcoords via the 2x4 texture matrix.
     * (J2D uses GX_IDENTITY -> coords already normalized, leave them alone.) */
    if (tex && s_texgen0_mtx == GX_TEXMTX0) {
        for (int i = 0; i < n; i++) {
            float s = s_cap[i].uv[0], t = s_cap[i].uv[1];
            s_cap[i].uv[0] = s_texmtx[0]*s + s_texmtx[1]*t + s_texmtx[3];
            s_cap[i].uv[1] = s_texmtx[4]*s + s_texmtx[5]*t + s_texmtx[7];
        }
    }

    if (s_prim == GX_QUADS) {
        int tn = 0;
        for (int q = 0; q + 4 <= n; q += 4) {
            s_exp[tn++] = s_cap[q+0];
            s_exp[tn++] = s_cap[q+1];
            s_exp[tn++] = s_cap[q+2];
            s_exp[tn++] = s_cap[q+0];
            s_exp[tn++] = s_cap[q+2];
            s_exp[tn++] = s_cap[q+3];
        }
        pc_plat_draw_verts(s_exp, tn, PC_PRIM_TRIANGLES, pv, tex, combine);
    } else if (s_prim == GX_TRIANGLES) {
        pc_plat_draw_verts(s_cap, n, PC_PRIM_TRIANGLES, pv, tex, combine);
    } else if (s_prim == GX_TRIANGLESTRIP) {
        pc_plat_draw_verts(s_cap, n, PC_PRIM_TRISTRIP, pv, tex, combine);
    } else if (s_prim == GX_TRIANGLEFAN) {
        pc_plat_draw_verts(s_cap, n, PC_PRIM_TRIFAN, pv, tex, combine);
    }
    /* GX_LINES / GX_POINTS: not drawn during bring-up. */
}

static void commit_pending(void) {
    if (s_pending && s_cap_n < CAP_MAX) s_cap[s_cap_n++] = s_cur;
    s_pending = 0;
}

static void commit_and_flush(void) {
    if (!s_in_begin) return;
    commit_pending();
    gx_flush();
}

/* emu64 omits GXEnd() — flush when the expected vertex count is reached so the
 * batch renders with the state it was built with, not later state changes. */
static void flush_if_complete(void) {
    if (!s_in_begin || s_expected <= 0) return;
    int submitted = s_cap_n + (s_pending ? 1 : 0);
    if (submitted < s_expected) return;
    commit_and_flush();
}

void GXBegin(u32 primitive, u32 vtxfmt, u16 nverts) {
    (void)vtxfmt;
    commit_and_flush();              /* flush previous batch if GXEnd was omitted */
    s_prim = primitive;
    s_expected = nverts;
    s_cap_n = 0;
    s_in_begin = 1;
    s_pending = 0;
    s_cur.color[0] = s_cur.color[1] = s_cur.color[2] = s_cur.color[3] = 1.0f;
}

void GXEnd(void) { commit_and_flush(); }

void GXPosition3f32(float x, float y, float z) {
    /* Deferred commit: a new position commits the previously-built vertex. */
    if (s_pending && s_cap_n < CAP_MAX) s_cap[s_cap_n++] = s_cur;
    s_cur.pos[0] = x; s_cur.pos[1] = y; s_cur.pos[2] = z;
    s_cur.uv[0] = 0.0f; s_cur.uv[1] = 0.0f;   /* carry color, reset texcoord */
    s_pending = 1;
}
void GXPosition2f32(float x, float y)   { GXPosition3f32(x, y, 0.0f); }
void GXPosition2u16(u16 x, u16 y)       { GXPosition3f32((float)x, (float)y, 0.0f); }

void GXColor4u8(u8 r, u8 g, u8 b, u8 a) {
    s_cur.color[0] = r / 255.0f;
    s_cur.color[1] = g / 255.0f;
    s_cur.color[2] = b / 255.0f;
    s_cur.color[3] = a / 255.0f;
}
void GXColor1u32(u32 clr) {
    GXColor4u8((clr >> 24) & 0xFF, (clr >> 16) & 0xFF, (clr >> 8) & 0xFF, clr & 0xFF);
}

void GXTexCoord2f32(float s, float t) { s_cur.uv[0] = s; s_cur.uv[1] = t; }
void GXTexCoord2s16(s16 s, s16 t)     { GXTexCoord2f32((float)s, (float)t); }
void GXTexCoord2u8(u8 s, u8 t)        { GXTexCoord2f32((float)s, (float)t); }

/* ------------------------------------------------------------------ */
/* Matrices                                                            */
/* ------------------------------------------------------------------ */
void GXSetProjection(const void* mtx, u32 type) {
    flush_if_complete();
    memcpy(s_proj, mtx, sizeof(float) * 12);   /* GC stores 3 rows; row 3 implicit */
    s_proj_type = type;
    if (type == GX_PERSPECTIVE) {
        s_proj[12] = 0.0f; s_proj[13] = 0.0f; s_proj[14] = -1.0f; s_proj[15] = 0.0f;
    } else { /* GX_ORTHOGRAPHIC */
        s_proj[12] = 0.0f; s_proj[13] = 0.0f; s_proj[14] = 0.0f;  s_proj[15] = 1.0f;
    }
}

void GXLoadPosMtxImm(const void* mtx, u32 id) {
    flush_if_complete();
    mtx_init_identity();
    int slot = (int)(id / 3);
    if (slot >= 0 && slot < 10) {
        memcpy(s_posmtx[slot], mtx, sizeof(float) * 12);   /* 3x4 row-major */
        s_posmtx[slot][12] = 0.0f; s_posmtx[slot][13] = 0.0f;
        s_posmtx[slot][14] = 0.0f; s_posmtx[slot][15] = 1.0f;
    }
}

void GXSetCurrentMtx(u32 id) {
    flush_if_complete();
    u32 slot = id / 3;
    if (slot < 10) s_cur_mtx = (int)slot;
}

/* Public wrapper so pc_3ds_tex.c can flush an in-progress batch before changing
 * texture/TLUT state (mirrors pc_gx_flush_if_begin_complete on desktop). */
void pc_3ds_gx_flush_if_complete(void) { flush_if_complete(); }

/* --- Texcoord generation (emu64 texel->normalized texture matrix) --- */
void GXLoadTexMtxImm(const void* mtx, u32 id, u32 type) {
    (void)type;
    if (id == GX_TEXMTX0) {
        const float* m = (const float*)mtx;   /* 2x4 row-major */
        for (int i = 0; i < 8; i++) s_texmtx[i] = m[i];
    }
}

void GXSetTexCoordGen2(u32 dst, u32 func, u32 src, u32 mtx, u32 normalize, u32 postmtx) {
    (void)func; (void)src; (void)normalize; (void)postmtx;
    if (dst == GX_TEXCOORD0) s_texgen0_mtx = (int)mtx;
}

/* --- Depth + culling (GX compare/cull enum values match the PC_ orderings). --- */
void GXSetZMode(u8 compare_enable, u32 func, u8 update_enable) {
    flush_if_complete();
    s_z_enable = compare_enable ? 1 : 0;
    s_z_func   = (int)func;
    s_z_write  = update_enable ? 1 : 0;
}

void GXSetCullMode(u32 mode) {
    flush_if_complete();
    s_cull = (int)mode;
}

/* Alpha compare: use the primary comparison (comp0/ref0). Treat ALWAYS as "off"
 * so opaque materials don't pay for a test. GX compare enums match PC_CMP_*. */
void GXSetAlphaCompare(u32 comp0, u8 ref0, u32 op, u32 comp1, u8 ref1) {
    (void)op; (void)comp1; (void)ref1;
    flush_if_complete();
    s_at_func   = (int)comp0;
    s_at_ref    = (int)ref0;
    s_at_enable = (comp0 != PC_CMP_ALWAYS);
}

/* Blend: only GX_BM_BLEND actually blends; NONE/LOGIC/SUBTRACT -> opaque here. */
void GXSetBlendMode(u32 type, u32 src_factor, u32 dst_factor, u32 op) {
    (void)op;
    flush_if_complete();
    s_bl_enable = (type == GX_BM_BLEND);
    s_bl_src    = (int)src_factor;
    s_bl_dst    = (int)dst_factor;
}

/* --- TEV colour combine (stage 0 only) --- */
void GXSetTevColorIn(u32 stage, u32 a, u32 b, u32 c, u32 d) {
    if (stage != 0) return;
    s_tev0_a = (int)a; s_tev0_b = (int)b; s_tev0_c = (int)c; s_tev0_d = (int)d;
}

/* Presets expand to the same color-in inputs as the GameCube GXSetTevOp. */
void GXSetTevOp(u32 stage, u32 mode) {
    if (stage != 0) return;
    switch (mode) {
        case 0: /* GX_MODULATE */ s_tev0_a=CC_ZERO; s_tev0_b=CC_TEXC; s_tev0_c=CC_RASC; s_tev0_d=CC_ZERO; break;
        case 3: /* GX_REPLACE  */ s_tev0_a=CC_ZERO; s_tev0_b=CC_ZERO; s_tev0_c=CC_ZERO; s_tev0_d=CC_TEXC; break;
        case 4: /* GX_PASSCLR  */ s_tev0_a=CC_ZERO; s_tev0_b=CC_ZERO; s_tev0_c=CC_ZERO; s_tev0_d=CC_RASC; break;
        default: /* DECAL/BLEND -> approximate as modulate */
                                  s_tev0_a=CC_ZERO; s_tev0_b=CC_TEXC; s_tev0_c=CC_RASC; s_tev0_d=CC_ZERO; break;
    }
}

/* ------------------------------------------------------------------ */
/* Frame present                                                       */
/* ------------------------------------------------------------------ */
static u32 s_retrace_count = 0;

void GXSetCopyClear(GXColor clear_clr, u32 clear_z) {
    (void)clear_z;
    u32 rgba = ((u32)clear_clr.r << 24) | ((u32)clear_clr.g << 16) |
               ((u32)clear_clr.b << 8)  |  (u32)clear_clr.a;
    pc_plat_set_clear_color(rgba);
}

/* Frame model: a frame is opened lazily on the first GX draw (gx_flush) and
 * presented here. If nothing was drawn since the last present, s_frame_open is
 * false and we just pump input — the game's redundant VIWaitForRetrace calls
 * then don't strobe a blank cleared frame. */
void VIWaitForRetrace(void) {
    commit_and_flush();              /* draw any batch left open without GXEnd */

    if (s_frame_open) {
        pc_plat_frame_end();         /* present what was drawn */
        s_frame_open = 0;
    }

    if (!pc_platform_poll_events()) {
        g_pc_running = 0;
        return;
    }

    /* Vsync tick advances every call — the game's frame pacing waits on it. */
    s_retrace_count++;
    pc_frame_counter++;

    /* temporary: dump texture diagnostics once a second */
    if ((s_retrace_count % 30) == 0) {
        extern int g_dbg_load_ok, g_dbg_load_fail, g_dbg_load_skip,
                   g_dbg_load_cached, g_dbg_load_unkfmt;
        printf("[GFX] draw tex=%d notex=%d | load ok=%d cache=%d fail=%d skip=%d unkfmt=%d\n",
               g_dbg_draw_tex, g_dbg_draw_notex, g_dbg_load_ok, g_dbg_load_cached,
               g_dbg_load_fail, g_dbg_load_skip, g_dbg_load_unkfmt);
        g_dbg_draw_tex = g_dbg_draw_notex = 0;
        g_dbg_load_ok = g_dbg_load_fail = g_dbg_load_skip = 0;
        g_dbg_load_cached = g_dbg_load_unkfmt = 0;
    }
}

u32 VIGetRetraceCount(void) { return s_retrace_count; }
