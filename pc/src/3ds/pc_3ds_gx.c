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
#include <math.h>

/* temporary texture diagnostics */
int g_dbg_draw_tex = 0, g_dbg_draw_notex = 0;

/* Profiling accumulators (reset every frame, printed in VIWaitForRetrace).
 * Wrapped to only accumulate when the PERF dump is about to fire (every 30
 * retraces, i.e. ~1/second) so the hot path doesn't pay for svcGetSystemTick(). */
static u32 s_retrace_count = 0;  /* VI retrace counter (declared early for PERF_ACTIVE) */
static uint64_t s_last_present_tick = 0;  /* system tick of last present, for frame pacing */
#define PERF_ACTIVE (0 && s_retrace_count % 30 == 29)
uint64_t g_perf_flush_ticks  = 0;
uint64_t g_perf_light_ticks  = 0;
uint64_t g_perf_tev_ticks    = 0;
uint64_t g_perf_drawcall_ticks = 0;
uint64_t g_perf_draw_ticks   = 0;
uint64_t g_perf_fb_ticks     = 0;
uint64_t g_perf_fe_ticks     = 0;
int g_perf_flush_calls  = 0;
int g_perf_light_calls  = 0;
int g_perf_draw_calls   = 0;
int g_perf_verts_drawn  = 0;

/* GX texcoord-gen constants. */
#define GX_TEXCOORD0     0
#define GX_TEXCOORD1     1
#define GX_TEXMTX0       30
#define GX_TEXMTX1       33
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

/* Per-texmap handles resolved in pc_3ds_tex.c. */
extern void* pc_3ds_texture_for_map(int map);

/* ------------------------------------------------------------------ */
/* Matrix state                                                        */
/* ------------------------------------------------------------------ */
/* All matrices row-major (clip = M * vec4(pos,1)). */
static float s_proj[16]        = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
static u32   s_proj_type       = GX_PERSPECTIVE;
static float s_posmtx[10][16];          /* modelview slots (3x4 GC -> 4x4)   */
static float s_nrmmtx[10][9];           /* normal slots (upper 3x3)          */
static unsigned char s_nrm_identity[10];
static int   s_cur_mtx         = 0;

static float  s_pm_cache[16], s_pv_cache[16];
static int    s_mtx_dirty = 1;

/* s_vp_cache = POST * VP, starts as POST * I (full-screen 0,0,640,480). */
static float  s_vp_cache[16] = {
    0.0f,  1.0f, 0.0f,  0.0f,
   -1.0f,  0.0f, 0.0f,  0.0f,
    0.0f,  0.0f, 0.5f, -0.5f,
    0.0f,  0.0f, 0.0f,  1.0f,
};
/* Texcoord generation: emu64 emits texel-space texcoords normalized by the
 * independent GX_TEXMTX0/GX_TEXMTX1 matrices. J2D uses GX_IDENTITY. */
static float s_texmtx[2][8] = {
    { 1,0,0,0,  0,1,0,0 },
    { 1,0,0,0,  0,1,0,0 },
};
static int s_texgen_mtx[2] = { GX_IDENTITY_MTX, GX_IDENTITY_MTX };
static const float s_texmtx_identity[8] = { 1,0,0,0,  0,1,0,0 };

/* Per-material render state (GXSetZMode / GXSetCullMode). */
static int s_z_enable = 0;
static int s_z_func   = PC_CMP_LEQUAL;  /* GX_LEQUAL */
static int s_z_write  = 0;
static int s_color_update = 1;
static int s_alpha_update = 1;
static int s_cull     = PC_CULL_NONE;

/* Alpha compare (GXSetAlphaCompare). PICA exposes one alpha test, so collapse
 * the common GX two-comparison forms used by emu64 into one equivalent test. */
static int s_at_enable = 0;
static int s_at_func   = PC_CMP_ALWAYS;
static int s_at_ref    = 0;

/* Scissor + viewport state (declared before gx_flush which references them). */
static int s_sc_left  = 0, s_sc_top  = 0, s_sc_wd  = 640, s_sc_ht  = 480;
static int s_vp_x     = 0, s_vp_y    = 0, s_vp_w   = 640, s_vp_h   = 480;
static int s_sc_dirty = 0;

/* Complete GXSetBlendMode tuple, translated by the platform layer. */
#define GX_BM_NONE 0
#define GX_BM_BLEND 1
#define GX_BM_LOGIC 2
#define GX_BM_SUBTRACT 3
#define GX_AOP_AND 0
#define GX_AOP_OR  1
static int s_bl_type   = GX_BM_NONE;
static int s_bl_src    = 1;  /* GX_BL_ONE  */
static int s_bl_dst    = 0;  /* GX_BL_ZERO */
static int s_bl_op     = 3;  /* GX_LO_COPY */

/* Full GX TEV state, captured verbatim from the GXSetTev* calls and translated
 * to PICA stages in pc_plat_set_tev(). Default stage 0 = GX_MODULATE. */
#define CC_TEXC  8
#define CC_RASC  10
#define CC_ONE   12
#define CC_KONST 14
#define CC_ZERO  15
#define CA_TEXA  4
#define CA_RASA  5
#define CA_ZERO  7
static PcTevState s_tev = {
    .nstages = 1,
    .stage = {
        { .cin = {CC_ZERO, CC_TEXC, CC_RASC, CC_ZERO},
          .ain = {CA_ZERO, CA_TEXA, CA_RASA, CA_ZERO},
          .tex_coord = 0, .tex_map = 0, .kcsel = 12, .kasel = 28 },
    },
};
/* Set whenever the game changes TEV state; gates the (otherwise per-batch) PICA
 * TEV reconfiguration in gx_flush, and forced once per frame on frame-open. */
static int s_tev_dirty = 1;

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
#ifndef PC_3DS_NO_DEBUG_TEXT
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
#endif
}


/* Post-projection fixup applied in clip space:
 *  - rotate -90deg about Z for the 3DS top-screen framebuffer orientation
 *  - remap GC/GL NDC z [-1,1] to PICA z [-1,0]  (z' = (z - w) / 2)
 * Row-major. Flip rows 0/1 signs if the image comes out mirrored/rotated.
 *
 * The GX viewport rect (VP) is folded in BEFORE this rotation as
 * pv = POST * VP * proj * modelview.  VP maps NDC [-1,1] to the GX viewport
 * rect (GC pixels 0..640 x 0..480, y down) and back to NDC, so a windowed
 * viewport (the 64x64 hand cursor, 128/256 character windows) renders at the
 * right size instead of filling the whole 3DS screen.  With the default
 * full-screen viewport (0,0,640,480) VP is the identity. */
static const float POST[16] = {
    0.0f,  1.0f, 0.0f,  0.0f,   /* x' =  y           */
   -1.0f,  0.0f, 0.0f,  0.0f,   /* y' = -x           */
    0.0f,  0.0f, 0.5f, -0.5f,   /* z' = (z - w) / 2  */
    0.0f,  0.0f, 0.0f,  1.0f,
};

/* Viewport matrix: NDC -> viewport rect -> NDC (homogeneous, row-major).
 * gx = left + (nx+1)*wd/2,  gy = top + (1-ny)*ht/2  (GX y is down, so "top"
 * is the top of the framebuffer).  Inverse of the full-screen mapping
 * nx = gx/320 - 1, ny = 1 - gy/240. */
static void vp_build(float out[16], int x, int y, int w, int h) {
#ifdef PC_ENHANCEMENTS
    /* UI (pillarbox) mode: remap sub-viewports into the 4:3 content area the
     * ortho projection factor centres on the wide screen.  Matches the
     * adj_left/adj_wd adjustment in pc_gx.c's GXSetViewport (offset 64,
     * scale 0.8 on the top screen).  Full-screen viewports stay untouched. */
    if (g_pc_widescreen_stretch == 2) {
        float af = pc_plat_aspect_factor();
        if (af < 1.0f) {
            int is_full = (x < 1 && y < 1 && w > 639 && h > 479);
            if (!is_full) {
                float off = (1.0f - af) * 0.5f * 640.0f;
                x = (int)(off + (float)x * af);
                w = (int)((float)w * af);
            }
        }
    }
#endif
    float fx = (float)x, fy = (float)y, fw = (float)w, fh = (float)h;
    out[0]  = fw / 640.0f;            out[1] = 0.0f; out[2] = 0.0f;
    out[3]  = fx / 320.0f - 1.0f + fw / 640.0f;
    out[4]  = 0.0f;                   out[5] = fh / 480.0f; out[6] = 0.0f;
    out[7]  = 1.0f - fy / 240.0f - fh / 480.0f;
    out[8]  = 0.0f; out[9] = 0.0f; out[10] = 1.0f; out[11] = 0.0f;
    out[12] = 0.0f; out[13] = 0.0f; out[14] = 0.0f; out[15] = 1.0f;
}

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
        memset(s_nrmmtx[i], 0, sizeof(s_nrmmtx[i]));
        s_nrmmtx[i][0] = s_nrmmtx[i][4] = s_nrmmtx[i][8] = 1.0f;
        s_nrm_identity[i] = 1;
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
static int s_state_dirty = 1;            /* force first GXBegin to start fresh */

/* GX lighting state bridge — populated each flush and consumed by the
 * platform layer to configure the PICA hardware lighting unit. */
GxLightState g_gx_light;
static void populate_gx_light(void);

/* Defined in pc_3ds_platform.c (vertex ring overflow counter). */
extern int g_perf_vring_overflow;

/* Channel-0 (COLOR0A0) state needed at flush time to resolve TEV RASC.
 * Defined here (above gx_flush) and updated by GXSetChanCtrl/GXSetChanMatColor.
 * GX_SRC_REG == 0, GX_SRC_VTX == 1 (dolphin GXColorSrc). */
static int   s_chan_enable[4]   = {0,0,0,0};
static int   s_chan_mat_src[4]  = {0,0,0,0};
static float s_mat_color[2][4]  = {{1,1,1,1},{1,1,1,1}};

/* --- Per-frame batching diagnostics (reset in GXBegin frame setup) --- */
int pc_gx_prim_draws[5];    /* draws by primitive: quads, tris, strips, fans, other */
int pc_gx_merged_batches;   /* GXBegin calls absorbed into an open batch */
int pc_gx_culled_draws;    /* batches skipped by whole-batch CPU frustum cull */
int pc_gx_flush_reason[18]; /* 0-15 = dirty bit that broke the batch, 16 = GXBegin, 17 = viewport/scissor */

/* Set when a flush actually broke a batch; the next state change claims it */
static int s_flush_pending_attr = 0;

/* PICA supports GPU_TRIANGLE_STRIP natively, so strips stay as strips.
 * Fans (PICA lacks native fan support) are converted to triangles at
 * accumulation time.  Strips and triangles can each merge with their own
 * kind within the ring buffer when state (matrix + texture) matches. */
static int s_strip_convert = 0;  /* 1 = convert strips to triangles too */
static int s_conv_active = 0;       /* current begin is a strip/fan being converted */
static int s_conv_is_fan = 0;
static int s_conv_src_count = 0;    /* source vertices committed this begin */
static int s_conv_src_expected = 0; /* expected source vertices */
static PcPlatVtx s_conv_v0, s_conv_v1;

/* Incremental AABB (tracked during commit_vertex, consumed by culling). */
static float s_aabb_min[3], s_aabb_max[3];

/* Whole-batch CPU frustum cull: PC_NO_BATCH_CULL=1 disables. */
static int s_batch_cull = 1;

/* Merge a single vertex position into the incremental AABB. */
static void aabb_add(const float p[3]) {
    for (int c = 0; c < 3; c++) {
        if (p[c] < s_aabb_min[c]) s_aabb_min[c] = p[c];
        if (p[c] > s_aabb_max[c]) s_aabb_max[c] = p[c];
    }
}

/* Commit g_gx.current_vertex into the batch. Converting batches buffer the
 * first two source vertices, then emit one triangle per subsequent vertex
 * (strips wind alternating; fans pivot on the first vertex). */
static void pc_gx_commit_vertex(void) {
    if (!s_conv_active) {
        if (s_cap_n < CAP_MAX) {
            s_cap[s_cap_n] = s_cur;
            aabb_add(s_cur.pos);
            s_cap_n++;
        }
        return;
    }
    int i = s_conv_src_count++;
    if (i == 0) { s_conv_v0 = s_cur; return; }
    if (i == 1) { s_conv_v1 = s_cur; return; }
    if (s_cap_n + 3 <= CAP_MAX) {
        PcPlatVtx* dst = &s_cap[s_cap_n];
        /* Strip triangle t = i-2 uses (v[t], v[t+1], v[t+2]); odd t swaps the
         * first two to preserve winding. Fan always pivots on v0. */
        if (s_conv_is_fan || (i & 1) == 0) {
            dst[0] = s_conv_v0;
            dst[1] = s_conv_v1;
        } else {
            dst[0] = s_conv_v1;
            dst[1] = s_conv_v0;
        }
        dst[2] = s_cur;
        for (int j = 0; j < 3; j++) aabb_add(dst[j].pos);
        s_cap_n += 3;
    }
    if (s_conv_is_fan) {
        s_conv_v1 = s_cur;
    } else {
        s_conv_v0 = s_conv_v1;
        s_conv_v1 = s_cur;
    }
}

/* Resolve the GC colour channel (matC * clamp(ambient + diffuse)) into each
 * captured vertex's colour. Defined below, after the light statics. */
static void resolve_channel(PcPlatVtx* v, int n);

/* Whole-batch CPU frustum cull: object-space AABB (tracked incrementally
 * during commit_vertex), 8 corners through the exact transform the vertex
 * shader applies (clip = PV * pos).  If all corners are outside the same
 * clip half-space, the whole convex hull is (linear in homogeneous coords),
 * so nothing rasterizes and the draw is skipped — each one saves the full
 * draw dispatch cost. */
static int pc_gx_batch_is_offscreen(int count) {
    (void)count;
    float mn[3], mx[3];
    memcpy(mn, s_aabb_min, sizeof(mn));
    memcpy(mx, s_aabb_max, sizeof(mx));
    const float* m = s_pv_cache;
    int outside[6] = {0, 0, 0, 0, 0, 0};
    for (int ci = 0; ci < 8; ci++) {
        float ox = (ci & 1) ? mx[0] : mn[0];
        float oy = (ci & 2) ? mx[1] : mn[1];
        float oz = (ci & 4) ? mx[2] : mn[2];
        float cx = m[0]*ox + m[1]*oy + m[2]*oz + m[3];
        float cy = m[4]*ox + m[5]*oy + m[6]*oz + m[7];
        float cz = m[8]*ox + m[9]*oy + m[10]*oz + m[11];
        float cw = m[12]*ox + m[13]*oy + m[14]*oz + m[15];
        if (cx < -cw) outside[0]++;
        if (cx >  cw) outside[1]++;
        if (cy < -cw) outside[2]++;
        if (cy >  cw) outside[3]++;
        if (cz < -cw) outside[4]++;
        if (cz >  cw) outside[5]++;
    }
    for (int p = 0; p < 6; p++)
        if (outside[p] == 8) return 1;
    return 0;
}

/* Batch classification: the PICA divides by clip w without near-plane
 * clipping, so vertices at w<=0 (or |NDC| far outside the viewport) turn
 * into screen-filling garbage quads, while GL clips them away.  Classify a
 * batch before drawing:
 *   0 = fully outside the frustum      -> cull (skip)
 *   1 = every vertex safely bounded    -> draw directly (fast path)
 *   2 = some vertex needs clipping     -> clip each triangle (GL behaviour)
 * clip.w is affine in position, so the 8 AABB corners bound it; only when a
 * corner is ambiguous do we scan the actual vertices. */
#define CLIP_DIRECT_BOUND 1.5f
#define CLIP_W_EPS        0.0001f

static int pc_gx_batch_classify(int count) {
    float mn[3], mx[3];
    memcpy(mn, s_aabb_min, sizeof(mn));
    memcpy(mx, s_aabb_max, sizeof(mx));
    const float* m = s_pv_cache;

    /* AABB fast pass: inside-bound corners need no per-vertex work; corners
     * fully outside the same plane cull the whole convex hull. */
    int outside[6] = {0, 0, 0, 0, 0, 0};
    int any_amb = 0;
    for (int ci = 0; ci < 8; ci++) {
        float ox = (ci & 1) ? mx[0] : mn[0];
        float oy = (ci & 2) ? mx[1] : mn[1];
        float oz = (ci & 4) ? mx[2] : mn[2];
        float cx = m[0]*ox + m[1]*oy + m[2]*oz + m[3];
        float cy = m[4]*ox + m[5]*oy + m[6]*oz + m[7];
        float cz = m[8]*ox + m[9]*oy + m[10]*oz + m[11];
        float cw = m[12]*ox + m[13]*oy + m[14]*oz + m[15];
        if (cw > 0.0f) {
            float ndc = (fabsf(cx) > fabsf(cy) ? fabsf(cx) : fabsf(cy));
            if (fabsf(cz) > ndc) ndc = fabsf(cz);
            if (ndc > CLIP_DIRECT_BOUND * cw) any_amb = 1;
        } else {
            any_amb = 1;
        }
        if (cx < -cw) outside[0]++;
        if (cx >  cw) outside[1]++;
        if (cy < -cw) outside[2]++;
        if (cy >  cw) outside[3]++;
        if (cz < -cw) outside[4]++;
        if (cz >  cw) outside[5]++;
    }
    for (int p = 0; p < 6; p++)
        if (outside[p] == 8) return 0;
    if (!any_amb) return 1;

    /* Ambiguous AABB: scan the actual vertices. */
    int clip_needed = 0;
    for (int i = 0; i < count; i++) {
        const float* v = s_cap[i].pos;
        float cx = m[0]*v[0] + m[1]*v[1] + m[2]*v[2] + m[3];
        float cy = m[4]*v[0] + m[5]*v[1] + m[6]*v[2] + m[7];
        float cz = m[8]*v[0] + m[9]*v[1] + m[10]*v[2] + m[11];
        float cw = m[12]*v[0] + m[13]*v[1] + m[14]*v[2] + m[15];
        if (cw <= 0.0f) return 2;
        float ndc = (fabsf(cx) > fabsf(cy) ? fabsf(cx) : fabsf(cy));
        if (fabsf(cz) > ndc) ndc = fabsf(cz);
        if (ndc > CLIP_DIRECT_BOUND * cw) clip_needed = 1;
    }
    return clip_needed ? 2 : 1;
}

/* Clip one triangle against the 6 clip planes (w > eps first, then the
 * x/y/z half-spaces) and emit the resulting fan as NDC pre-divided vertices
 * (drawn with an identity projView).  Returns vertex count (multiple of 3). */
static int pc_gx_clip_triangle(const float* m, const PcPlatVtx* t,
                               PcPlatVtx* out, int out_max) {
    /* Clip-space polygon with the attributes of each corner.  Attributes are
     * the full 12 floats (pos+normal+color+uv) so interpolation is uniform. */
    float  clip[2][16][4];
    float  attr[2][16][12];
    int    n = 3;
    for (int i = 0; i < 3; i++) {
        const float* v = t[i].pos;
        clip[0][i][0] = m[0]*v[0] + m[1]*v[1] + m[2]*v[2] + m[3];
        clip[0][i][1] = m[4]*v[0] + m[5]*v[1] + m[6]*v[2] + m[7];
        clip[0][i][2] = m[8]*v[0] + m[9]*v[1] + m[10]*v[2] + m[11];
        clip[0][i][3] = m[12]*v[0] + m[13]*v[1] + m[14]*v[2] + m[15];
        attr[0][i][0] = t[i].pos[0];    attr[0][i][1] = t[i].pos[1];
        attr[0][i][2] = t[i].pos[2];
        attr[0][i][3] = t[i].normal[0]; attr[0][i][4] = t[i].normal[1];
        attr[0][i][5] = t[i].normal[2];
        attr[0][i][6] = t[i].color[0];  attr[0][i][7] = t[i].color[1];
        attr[0][i][8] = t[i].color[2];  attr[0][i][9] = t[i].color[3];
        attr[0][i][10] = t[i].uv[0];    attr[0][i][11] = t[i].uv[1];
    }
    int cur = 0, nxt = 1;
    for (int p = 0; p < 7; p++) {
        /* 0 = w>eps, 1 = x>-w, 2 = x<w, 3 = y>-w, 4 = y<w, 5 = z>-w, 6 = z<w */
        int nn = 0;
        for (int i = 0; i < n; i++) {
            int j = (i + 1) % n;
            const float* pi = clip[cur][i];
            const float* pj = clip[cur][j];
            float fi, fj;
            switch (p) {
                case 0: fi = pi[3] - CLIP_W_EPS; fj = pj[3] - CLIP_W_EPS; break;
                case 1: fi = pi[0] + pi[3];      fj = pj[0] + pj[3];      break;
                case 2: fi = pi[3] - pi[0];      fj = pj[3] - pj[0];      break;
                case 3: fi = pi[1] + pi[3];      fj = pj[1] + pj[3];      break;
                case 4: fi = pi[3] - pi[1];      fj = pj[3] - pj[1];      break;
                case 5: fi = pi[2] + pi[3];      fj = pj[2] + pj[3];      break;
                default: fi = pi[3] - pi[2];     fj = pj[3] - pj[2];      break;
            }
            if (fi >= 0.0f) {
                memcpy(clip[nxt][nn], pi, sizeof(clip[nxt][0]));
                memcpy(attr[nxt][nn], attr[cur][i], sizeof(attr[nxt][0]));
                nn++;
            }
            if ((fi < 0.0f) != (fj < 0.0f)) {
                float t = fi / (fi - fj);
                if (t < 0.0f) t = 0.0f;
                if (t > 1.0f) t = 1.0f;
                for (int k = 0; k < 4; k++)
                    clip[nxt][nn][k] = pi[k] + t * (pj[k] - pi[k]);
                for (int k = 0; k < 12; k++)
                    attr[nxt][nn][k] = attr[cur][i][k] + t * (attr[cur][j][k] - attr[cur][i][k]);
                nn++;
            }
        }
        n = nn;
        if (n < 3) return 0;
        cur = 1 - cur;
        nxt = 1 - nxt;
    }
    /* Fan the polygon into triangles; positions pre-divided to NDC. */
    if (n > 16 || n < 3) return 0;
    int total = 0;
    for (int i = 1; i + 1 < n; i++) {
        if (total + 3 > out_max) break;
        const int idx[3] = { 0, i, i + 1 };
        for (int k = 0; k < 3; k++) {
            const float* c = clip[cur][idx[k]];
            const float* a = attr[cur][idx[k]];
            float w = c[3] > CLIP_W_EPS ? c[3] : CLIP_W_EPS;
            PcPlatVtx* o = &out[total + k];
            o->pos[0] = c[0] / w;  o->pos[1] = c[1] / w;  o->pos[2] = c[2] / w;
            o->normal[0] = a[3];   o->normal[1] = a[4];   o->normal[2] = a[5];
            o->color[0] = a[6];    o->color[1] = a[7];
            o->color[2] = a[8];    o->color[3] = a[9];
            o->uv[0] = a[10];      o->uv[1] = a[11];
        }
        total += 3;
    }
    return total;
}

static void gx_flush(void) {
    int n = s_cap_n;
    s_in_begin = 0;
    s_cap_n = 0;
    if (n <= 0) return;
    uint64_t _t0 = PERF_ACTIVE ? pc_plat_ticks() : 0;

    /* Lazily open the frame on the first geometry of the visual frame. This is
     * what avoids the flashing: frames with no draws never get cleared/presented,
     * so the redundant VIWaitForRetrace calls the game makes show nothing new. */
    if (!s_frame_open) {
        pc_plat_frame_begin();
        s_frame_open = 1;
        s_tev_dirty = 1;
        s_sc_dirty = 1;
    }

    /* Combined transform: POST * Viewport * Projection * Modelview (cached). */
    if (s_mtx_dirty) {
        mat4_mul(s_pm_cache, s_proj, s_posmtx[s_cur_mtx]);
        mat4_mul(s_pv_cache, s_vp_cache, s_pm_cache);
        s_mtx_dirty = 0;
    }

    /* Offscreen/behind-near-plane batch: skip the draw AND all state upload.
     * Like frameskip, dirty stays set so the next surviving flush applies
     * everything.  Classify the batch: 0 = fully outside (cull), 1 = safe
     * (direct), 2 = straddles the frustum (clip below). */
    int batch_cls = 0;
    if (s_batch_cull &&
        (s_prim == GX_QUADS ||
         s_prim == GX_TRIANGLES ||
         s_prim == GX_TRIANGLESTRIP ||
         s_prim == GX_TRIANGLEFAN)) {
        batch_cls = pc_gx_batch_classify(n);
        if (s_aabb_max[0] < 1.5f && s_aabb_min[0] > -1.5f &&
            s_aabb_max[1] < 1.5f && s_aabb_min[1] > -1.5f &&
            s_aabb_max[2] < 1.5f && s_aabb_min[2] > -1.5f) {
            pc_plat_diag("BATCH prim=%d n=%d cls=%d mtx=%d aabb=[%.3f,%.3f]x[%.3f,%.3f]x[%.3f,%.3f] at=en%d/f=%d/r=%d bl=%d z=en%d/f=%d/wr=%d uv=%.3f,%.3f..%.3f,%.3f pos=%.3f,%.3f pv00=%.3f pv05=%.3f\n",
                         s_prim, n, batch_cls, s_cur_mtx,
                         s_aabb_min[0], s_aabb_max[0], s_aabb_min[1], s_aabb_max[1], s_aabb_min[2], s_aabb_max[2],
                         s_at_enable, s_at_func, s_at_ref, s_bl_type,
                         s_z_enable, s_z_func, s_z_write,
                         s_cap[0].uv[0], s_cap[0].uv[1],
                         s_cap[0].pos[0], s_cap[0].pos[1],
                         s_pv_cache[0], s_pv_cache[5]);
        }
        if (batch_cls == 0) {
            pc_gx_culled_draws++;
            s_flush_pending_attr = 1;
            if (PERF_ACTIVE) g_perf_flush_ticks += pc_plat_ticks() - _t0;
            return;
        }
    }

    /* Apply this material's depth + cull + alpha-test + scissor state. */
    pc_plat_set_write_mask(s_color_update, s_alpha_update);
    pc_plat_set_depth(s_z_enable, s_z_func, s_z_write);
    pc_plat_set_cull(s_cull);
    pc_plat_set_alpha_test(s_at_enable, s_at_func, s_at_ref);
    pc_plat_set_blend(s_bl_type, s_bl_src, s_bl_dst, s_bl_op);
    if (s_sc_dirty) {
        pc_plat_set_scissor(s_sc_left, s_sc_top, s_sc_wd, s_sc_ht);
        s_sc_dirty = 0;
    }

    /* Match the desktop backend: each TEV stage resolves its own texmap. */
    const void* tex[3] = { NULL, NULL, NULL };
    for (int stage = 0; stage < 3 && stage < s_tev.nstages; stage++)
        tex[stage] = pc_3ds_texture_for_map(s_tev.stage[stage].tex_map);
    extern int g_dbg_draw_tex, g_dbg_draw_notex;
    if (tex[0] || tex[1] || tex[2]) g_dbg_draw_tex++; else g_dbg_draw_notex++;

    /* Track primitive type for PERF output */
    if (s_prim == GX_QUADS) pc_gx_prim_draws[0]++;
    else if (s_prim == GX_TRIANGLES) pc_gx_prim_draws[1]++;
    else if (s_prim == GX_TRIANGLESTRIP) pc_gx_prim_draws[2]++;
    else if (s_prim == GX_TRIANGLEFAN) pc_gx_prim_draws[3]++;
    else pc_gx_prim_draws[4]++;

    /* Resolve the GC colour channel into the per-vertex RASC the TEV samples
     * (matC from REG/VTX, lit by ambient + per-light diffuse). */
    { uint64_t _tl = PERF_ACTIVE ? pc_plat_ticks() : 0;
      resolve_channel(s_cap, n);
      if (PERF_ACTIVE) g_perf_light_ticks += pc_plat_ticks() - _tl; g_perf_light_calls++; }

    /* PICA texture unit N consumes texcoord N. Select the GX texgen requested
     * by that TEV stage, preserving the separate TEXMTX0/TEXMTX1 transforms. */
    float stage_texmtx[3][8];
    for (int stage = 0; stage < 3; stage++) {
        int coord = s_tev.stage[stage].tex_coord;
        int id = (coord >= 0 && coord < 2) ? s_texgen_mtx[coord] : GX_IDENTITY_MTX;
        int slot = (id >= GX_TEXMTX0 && id <= GX_TEXMTX1) ? (id - GX_TEXMTX0) / 3 : -1;
        memcpy(stage_texmtx[stage], slot >= 0 ? s_texmtx[slot] : s_texmtx_identity,
               sizeof(stage_texmtx[stage]));
    }
    pc_plat_set_texmtx(stage_texmtx);

    /* Translate the full GX TEV state to PICA stages — only when the game
     * actually changed TEV state (dirty flag), instead of hashing it every
     * batch. Forced once per frame (set on frame-open above). */
    if (s_tev_dirty) {
        uint64_t _tt = PERF_ACTIVE ? pc_plat_ticks() : 0;
        pc_plat_set_tev(&s_tev);
        s_tev_dirty = 0;
        if (PERF_ACTIVE) g_perf_tev_ticks += pc_plat_ticks() - _tt;
    }

    /* Quads are expanded to triangles; strips are drawn natively; fans are
     * converted to triangles at accumulation time.  Batches that straddle the
     * clip volume (batch_cls == 2) are clipped per triangle here so the PICA
     * never divides by clip w <= 0 — pre-divided NDC verts drawn with an
     * identity projView reproduce exactly what GL would have rasterized. */
    static const float s_ndc_identity[16] = {
        1,0,0,0,  0,1,0,0,  0,0,1,0,  0,0,0,1
    };
    static PcPlatVtx s_clipbuf[6144];
    if (batch_cls == 2) {
        int tn = 0;
        if (s_prim == GX_QUADS) {
            for (int q = 0; q + 4 <= n && tn < 6000; q += 4) {
                PcPlatVtx tri[3];
                tri[0] = s_cap[q+0]; tri[1] = s_cap[q+1]; tri[2] = s_cap[q+2];
                tn += pc_gx_clip_triangle(s_pv_cache, tri, s_clipbuf + tn, 6144 - tn);
                tri[0] = s_cap[q+0]; tri[1] = s_cap[q+2]; tri[2] = s_cap[q+3];
                tn += pc_gx_clip_triangle(s_pv_cache, tri, s_clipbuf + tn, 6144 - tn);
            }
        } else {
            for (int i = 0; i + 3 <= n && tn < 6000; i += 3) {
                tn += pc_gx_clip_triangle(s_pv_cache, &s_cap[i], s_clipbuf + tn,
                                          6144 - tn);
            }
        }
        if (tn > 0) {
            pc_plat_draw_verts(s_clipbuf, tn, PC_PRIM_TRIANGLES,
                               s_ndc_identity, tex);
        }
    } else if (s_prim == GX_QUADS) {
        int tn = 0;
        for (int q = 0; q + 4 <= n; q += 4) {
            s_exp[tn++] = s_cap[q+0];
            s_exp[tn++] = s_cap[q+1];
            s_exp[tn++] = s_cap[q+2];
            s_exp[tn++] = s_cap[q+0];
            s_exp[tn++] = s_cap[q+2];
            s_exp[tn++] = s_cap[q+3];
        }
        pc_plat_draw_verts(s_exp, tn, PC_PRIM_TRIANGLES, s_pv_cache, tex);
    } else if (s_prim == GX_TRIANGLESTRIP) {
        pc_plat_draw_verts(s_cap, n, PC_PRIM_TRISTRIP, s_pv_cache, tex);
    } else {
        /* Fans -> triangles (converted at accumulation) or native triangles */
        pc_plat_draw_verts(s_cap, n, PC_PRIM_TRIANGLES, s_pv_cache, tex);
    }
    /* GX_LINES / GX_POINTS: not drawn during bring-up. */
    g_perf_verts_drawn += n;
    s_flush_pending_attr = 1;
    if (PERF_ACTIVE) g_perf_flush_ticks += pc_plat_ticks() - _t0;
    g_perf_flush_calls++;
}

static void commit_pending(void) {
    if (s_pending)
        pc_gx_commit_vertex();
    s_pending = 0;
}

static void commit_and_flush(void) {
    if (!s_in_begin) return;
    commit_pending();
    gx_flush();
}

/* emu64 omits GXEnd() — flush when the expected vertex count is reached so the
 * batch renders with the state it was built with, not later state changes.
 * Converting batches complete on their SOURCE vertex count: emitted count
 * stays below expected_vertex_count until the last source vertex arrives. */
static void flush_if_complete(void) {
    if (!s_in_begin) return;
    int pend = s_pending ? 1 : 0;
    if (s_conv_active) {
        if (s_conv_src_expected <= 0) return;
        if (s_conv_src_count + pend < s_conv_src_expected) return;
    } else {
        if (s_expected <= 0) return;
        if (s_cap_n + pend < s_expected) return;
    }
    commit_and_flush();
}

void GXBegin(u32 primitive, u32 vtxfmt, u16 nverts) {
    (void)vtxfmt;

    int conv = 0, conv_fan = 0;
    u32 eff_prim = primitive;
    int emit_count = nverts;
    if (s_strip_convert &&
        (primitive == GX_TRIANGLESTRIP || primitive == GX_TRIANGLEFAN)) {
        conv = 1;
        conv_fan = (primitive == GX_TRIANGLEFAN);
        eff_prim = GX_TRIANGLES;
        emit_count = (nverts >= 3) ? ((int)nverts - 2) * 3 : 0;
    }

    /* Extend an open batch when state is clean and effective primitive matches.
     * The previous GXEnd (no-op) left the batch open for merging.
     * NOTE: strips are NOT extended — concatenating strips without degenerate
     * vertices creates spurious triangles between them. The platform layer's
     * batch merging handles strips separately with correct degenerates. */
    if (s_in_begin && !s_state_dirty && s_prim == eff_prim && s_conv_active == conv
        && eff_prim != GX_TRIANGLESTRIP) {
        commit_pending();
        s_expected += emit_count;
        if (conv) {
            s_conv_src_expected += nverts;
        }
        s_cur.color[0] = s_cur.color[1] = s_cur.color[2] = s_cur.color[3] = 1.0f;
        pc_gx_merged_batches++;
        return;
    }

    /* New batch: flush the previous one, then start fresh. */
    commit_and_flush();

    if (s_flush_pending_attr) {
        pc_gx_flush_reason[16]++;
        s_flush_pending_attr = 0;
    }

    s_prim = eff_prim;
    s_expected = emit_count;
    s_cap_n = 0;
    s_in_begin = 1;
    s_pending = 0;

    s_conv_active = conv;
    s_conv_is_fan = conv_fan;
    s_conv_src_count = 0;
    s_conv_src_expected = nverts;

    s_aabb_min[0] = s_aabb_min[1] = s_aabb_min[2] = INFINITY;
    s_aabb_max[0] = s_aabb_max[1] = s_aabb_max[2] = -INFINITY;

    s_cur.color[0] = s_cur.color[1] = s_cur.color[2] = s_cur.color[3] = 1.0f;

    s_state_dirty = 0;
}

void GXEnd(void) {
    if (!s_in_begin) return;
    commit_pending();
    if (s_state_dirty) {
        gx_flush();
        s_state_dirty = 0;
    }
}

void GXPosition3f32(float x, float y, float z) {
    /* Deferred commit: a new position commits the previously-built vertex. */
    if (s_pending)
        pc_gx_commit_vertex();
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

void GXNormal3f32(float nx, float ny, float nz) { s_cur.normal[0] = nx; s_cur.normal[1] = ny; s_cur.normal[2] = nz; }

void GXTexCoord2f32(float s, float t) { s_cur.uv[0] = s; s_cur.uv[1] = t; }
void GXTexCoord2s16(s16 s, s16 t)     { GXTexCoord2f32((float)s, (float)t); }
void GXTexCoord2u8(u8 s, u8 t)        { GXTexCoord2f32((float)s, (float)t); }

/* ------------------------------------------------------------------ */
/* Matrices                                                            */
/* ------------------------------------------------------------------ */
void GXSetProjection(const void* mtx, u32 type) {
    flush_if_complete();
    s_state_dirty = 1;
    memcpy(s_proj, mtx, sizeof(float) * 12);   /* GC stores 3 rows; row 3 implicit */
    s_proj_type = type;
    if (type == GX_PERSPECTIVE) {
        s_proj[12] = 0.0f; s_proj[13] = 0.0f; s_proj[14] = -1.0f; s_proj[15] = 0.0f;
    } else { /* GX_ORTHOGRAPHIC */
        s_proj[12] = 0.0f; s_proj[13] = 0.0f; s_proj[14] = 0.0f;  s_proj[15] = 1.0f;
    }
#ifdef PC_ENHANCEMENTS
    /* Widescreen: 0=hor+ (both), 1=stretch (none), 2=UI (ortho only).
     * Mirrors pc_gx.c on desktop; m_play.c toggles the mode with the
     * PC_NOOP_WIDESCREEN_* markers emu64 reads while building display lists.
     * hor+ scales the projection's x axis down so a wider horizontal FOV
     * fills the 5:3 top screen undistorted (the 3DS window mapping already
     * stretches NDC x [-1,1] across the full 400 px). */
    if (g_pc_widescreen_stretch == 0 ||
        (g_pc_widescreen_stretch == 2 && type == GX_ORTHOGRAPHIC)) {
        float af = pc_plat_aspect_factor();
        if (af < 0.999f || af > 1.001f)
            s_proj[0] *= af;
    }
#endif
    s_mtx_dirty = 1;
}

void GXLoadPosMtxImm(const void* mtx, u32 id) {
    flush_if_complete();
    s_state_dirty = 1;
    mtx_init_identity();
    int slot = (int)(id / 3);
    if (slot >= 0 && slot < 10) {
        memcpy(s_posmtx[slot], mtx, sizeof(float) * 12);   /* 3x4 row-major */
        s_posmtx[slot][12] = 0.0f; s_posmtx[slot][13] = 0.0f;
        s_posmtx[slot][14] = 0.0f; s_posmtx[slot][15] = 1.0f;
    }
    s_mtx_dirty = 1;
}

void GXSetCurrentMtx(u32 id) {
    u32 slot = id / 3;
    if (slot >= 10) return;
    if ((int)slot == s_cur_mtx) return;
    flush_if_complete();
    s_state_dirty = 1;
    s_cur_mtx = (int)slot;
    s_mtx_dirty = 1;
}

/* Public wrapper so pc_3ds_tex.c can flush an in-progress batch before changing
 * texture/TLUT state (mirrors pc_gx_flush_if_begin_complete on desktop). */
void pc_3ds_gx_flush_if_complete(void) { flush_if_complete(); }

/* --- Texcoord generation (emu64 texel->normalized texture matrix) --- */
void GXLoadTexMtxImm(const void* mtx, u32 id, u32 type) {
    (void)type;
    if (id == GX_TEXMTX0 || id == GX_TEXMTX1) {
        int slot = (int)(id - GX_TEXMTX0) / 3;
        const float* m = (const float*)mtx;
        if (memcmp(s_texmtx[slot], m, sizeof(s_texmtx[slot])) == 0) return;
        flush_if_complete(); s_state_dirty = 1;
        memcpy(s_texmtx[slot], m, sizeof(s_texmtx[slot]));
    }
}

void GXLoadNrmMtxImm(const void* mtx, u32 id) {
    mtx_init_identity();
    int slot = (int)(id / 3);
    if (slot < 0 || slot >= 10) return;
    const float* src = (const float*)mtx;
    float next[9] = {
        src[0], src[1], src[2],
        src[4], src[5], src[6],
        src[8], src[9], src[10],
    };
    if (memcmp(s_nrmmtx[slot], next, sizeof(next)) == 0) return;
    flush_if_complete();
    s_state_dirty = 1;
    memcpy(s_nrmmtx[slot], next, sizeof(next));
    static const float identity[9] = { 1,0,0, 0,1,0, 0,0,1 };
    s_nrm_identity[slot] = memcmp(next, identity, sizeof(identity)) == 0;
}

void GXSetTexCoordGen2(u32 dst, u32 func, u32 src, u32 mtx, u32 normalize, u32 postmtx) {
    (void)func; (void)src; (void)normalize; (void)postmtx;
    if (dst != GX_TEXCOORD0 && dst != GX_TEXCOORD1) return;
    if ((int)mtx == s_texgen_mtx[dst]) return;
    flush_if_complete(); s_state_dirty = 1;
    s_texgen_mtx[dst] = (int)mtx;
}

/* --- Depth + culling (GX compare/cull enum values match the PC_ orderings). --- */
void GXSetZMode(u8 compare_enable, u32 func, u8 update_enable) {
    int ne = compare_enable ? 1 : 0;
    int nf = (int)func;
    int nw = update_enable ? 1 : 0;
    if (ne == s_z_enable && nf == s_z_func && nw == s_z_write) return;
    flush_if_complete();
    s_state_dirty = 1;
    s_z_enable = ne; s_z_func = nf; s_z_write = nw;
}

void GXSetColorUpdate(u8 enable) {
    int next = enable ? 1 : 0;
    if (next == s_color_update) return;
    flush_if_complete();
    s_state_dirty = 1;
    s_color_update = next;
}

void GXSetAlphaUpdate(u8 enable) {
    int next = enable ? 1 : 0;
    if (next == s_alpha_update) return;
    flush_if_complete();
    s_state_dirty = 1;
    s_alpha_update = next;
}

void GXSetCullMode(u32 mode) {
    if ((int)mode == s_cull) return;
    flush_if_complete();
    s_state_dirty = 1;
    s_cull = (int)mode;
}

static void combine_alpha_compare(u32 comp0, u8 ref0, u32 op, u32 comp1, u8 ref1,
                                  int* enable, int* func, int* ref) {
    int c0 = (int)comp0, c1 = (int)comp1;
    int r0 = (int)ref0,  r1 = (int)ref1;

    *enable = 1;
    *func = c0;
    *ref = r0;

    if (op == GX_AOP_AND) {
        if (c0 == PC_CMP_NEVER || c1 == PC_CMP_NEVER) { *func = PC_CMP_NEVER; *ref = 0; return; }
        if (c0 == PC_CMP_ALWAYS) { *func = c1; *ref = r1; }
        else if (c1 == PC_CMP_ALWAYS) { *func = c0; *ref = r0; }
        else if (c0 == c1 && (c0 == PC_CMP_GEQUAL || c0 == PC_CMP_GREATER)) { *func = c0; *ref = r0 > r1 ? r0 : r1; }
        else if (c0 == c1 && (c0 == PC_CMP_LEQUAL || c0 == PC_CMP_LESS)) { *func = c0; *ref = r0 < r1 ? r0 : r1; }
        else { *func = c0; *ref = r0; }
    } else if (op == GX_AOP_OR) {
        if (c0 == PC_CMP_ALWAYS || c1 == PC_CMP_ALWAYS) { *enable = 0; *func = PC_CMP_ALWAYS; *ref = 0; return; }
        if (c0 == PC_CMP_NEVER) { *func = c1; *ref = r1; }
        else if (c1 == PC_CMP_NEVER) { *func = c0; *ref = r0; }
        else if (c0 == c1 && (c0 == PC_CMP_GEQUAL || c0 == PC_CMP_GREATER)) { *func = c0; *ref = r0 < r1 ? r0 : r1; }
        else if (c0 == c1 && (c0 == PC_CMP_LEQUAL || c0 == PC_CMP_LESS)) { *func = c0; *ref = r0 > r1 ? r0 : r1; }
        else { *func = c0; *ref = r0; }
    }

    if (*func == PC_CMP_ALWAYS) *enable = 0;
}

void GXSetAlphaCompare(u32 comp0, u8 ref0, u32 op, u32 comp1, u8 ref1) {
    int ne, nf, nr;
    combine_alpha_compare(comp0, ref0, op, comp1, ref1, &ne, &nf, &nr);
    if (ne == s_at_enable && nf == s_at_func && nr == s_at_ref) return;
    flush_if_complete();
    s_state_dirty = 1;
    s_at_func = nf; s_at_ref = nr; s_at_enable = ne;
}

void GXSetBlendMode(u32 type, u32 src_factor, u32 dst_factor, u32 op) {
    int nt = (int)type;
    int ns = (int)src_factor;
    int nd = (int)dst_factor;
    int no = (int)op;
    if (nt == s_bl_type && ns == s_bl_src && nd == s_bl_dst && no == s_bl_op) return;
    flush_if_complete();
    s_state_dirty = 1;
    s_bl_type = nt; s_bl_src = ns; s_bl_dst = nd; s_bl_op = no;
}

/* ------------------------------------------------------------------ */
/* Scissor + viewport                                                  */
/* ------------------------------------------------------------------ */
void GXSetScissor(u32 left, u32 top, u32 wd, u32 ht) {
    flush_if_complete();
    s_state_dirty = 1;
    if (s_flush_pending_attr) {
        pc_gx_flush_reason[17]++;
        s_flush_pending_attr = 0;
    }
    if ((int)left != s_sc_left || (int)top != s_sc_top ||
        (int)wd  != s_sc_wd   || (int)ht  != s_sc_ht) {
        s_sc_left = (int)left; s_sc_top = (int)top;
        s_sc_wd   = (int)wd;   s_sc_ht  = (int)ht;
        s_sc_dirty = 1;
    }
}

void GXSetScissorBoxOffset(s32 x, s32 y) { (void)x; (void)y; }

void GXSetViewport(f32 left, f32 top, f32 wd, f32 ht, f32 nearz, f32 farz) {
    (void)nearz; (void)farz;
    flush_if_complete();
    s_state_dirty = 1;
    if (s_flush_pending_attr) {
        pc_gx_flush_reason[17]++;
        s_flush_pending_attr = 0;
    }
    int ix = (int)left, iy = (int)top, iw = (int)wd, ih = (int)ht;
    if (ix != s_vp_x || iy != s_vp_y || iw != s_vp_w || ih != s_vp_h) {
        s_vp_x = ix; s_vp_y = iy; s_vp_w = iw; s_vp_h = ih;
        float vp[16];
        vp_build(vp, ix, iy, iw, ih);
        mat4_mul(s_vp_cache, POST, vp);
        s_mtx_dirty = 1;
    }
}

/* ------------------------------------------------------------------ */
/* Lighting state (GXSetChanCtrl / GXInitLight* / etc.)               */
/* ------------------------------------------------------------------ */
#define GX_COLOR0      0
#define GX_COLOR1      1
#define GX_ALPHA0      2
#define GX_ALPHA1      3
#define GX_COLOR0A0    4
#define GX_COLOR1A1    5
#define GX_DF_NONE     0
#define GX_DF_SIGN     1
#define GX_DF_CLAMP    2
#define GX_AF_NONE     0
#define GX_AF_SPOT     2

static int s_num_chans       = 0;
/* s_chan_enable, s_chan_mat_src, s_mat_color are declared above gx_flush. */
static int s_chan_amb_src[4] = {0,0,0,0};
static int s_chan_light_mask[4] = {0,0,0,0};
static int s_chan_diff_fn[4] = {0,0,0,0};
static int s_chan_attn_fn[4] = {0,0,0,0};
static float s_amb_color[2][4] = {{0,0,0,0},{0,0,0,0}};

typedef struct {
    float pos[3];
    float dir[3];            /* original direction (for spot calcs)        */
    float nd[3];             /* pre-normalized unit direction              */
    float col[4];
    float a0,a1,a2;
    float k0,k1,k2;
} Light3DS;
static Light3DS s_lights[8];

/* Unpack a u32 stored as GXColor bytes (LE-safe) into float RGBA. */
static void unpack_gxcolor(u32 c, float* f) {
    const u8* b = (const u8*)&c;
    f[0]=b[0]/255.0f; f[1]=b[1]/255.0f; f[2]=b[2]/255.0f; f[3]=b[3]/255.0f;
}

/* Bake the GameCube colour-channel result into each captured vertex colour:
 *   matC   = (mat_src==VTX) ? vertex colour : material register
 *   if lit: out.rgb = matC * clamp(ambC + Σ max(0, N·L) · lightColour, 0, 1)
 *   else  : out.rgb = matC
 * GC channel lighting is per-vertex Gouraud, so doing it here is exact in form.
 * emu64 supplies directional lights via GXInitLightPos (the light direction is
 * in .pos, with .dir/.nd left zero), so we take the light vector from .pos. */
static void resolve_channel(PcPlatVtx* v, int n) {
    int msrc = s_chan_mat_src[0];   /* 0=REG, 1=VTX */
    int en   = s_chan_enable[0];
    int asrc = s_chan_amb_src[0];
    const float* mat = s_mat_color[0];
    const float* amb = s_amb_color[0];

    /* VTX material + no lighting -> vertex colour already is the channel result. */
    if (msrc != 0 && !en) return;

    /* Pre-normalize each enabled light's direction (from .pos, fallback .nd). */
    float ldir[8][3]; float lcol[8][3]; int lcount = 0; int lidx[8];
    if (en) {
        for (int L = 0; L < 8; L++) {
            if (!(s_chan_light_mask[0] & (1 << L))) continue;
            float dx = s_lights[L].pos[0], dy = s_lights[L].pos[1], dz = s_lights[L].pos[2];
            float dd = dx*dx + dy*dy + dz*dz;
            if (dd < 1e-12f) { dx = s_lights[L].nd[0]; dy = s_lights[L].nd[1]; dz = s_lights[L].nd[2];
                               dd = dx*dx + dy*dy + dz*dz; }
            if (dd < 1e-12f) continue;
            float inv = 1.0f / sqrtf(dd);
            ldir[lcount][0]=dx*inv; ldir[lcount][1]=dy*inv; ldir[lcount][2]=dz*inv;
            lcol[lcount][0]=s_lights[L].col[0]; lcol[lcount][1]=s_lights[L].col[1]; lcol[lcount][2]=s_lights[L].col[2];
            lidx[lcount] = L; lcount++;
        }
    }

    for (int i = 0; i < n; i++) {
        float mc0, mc1, mc2;
        if (msrc == 0) { mc0=mat[0]; mc1=mat[1]; mc2=mat[2]; }
        else           { mc0=v[i].color[0]; mc1=v[i].color[1]; mc2=v[i].color[2]; }

        if (!en) { v[i].color[0]=mc0; v[i].color[1]=mc1; v[i].color[2]=mc2; continue; }

        float a0,a1,a2;
        if (asrc == 0) { a0=amb[0]; a1=amb[1]; a2=amb[2]; }
        else           { a0=v[i].color[0]; a1=v[i].color[1]; a2=v[i].color[2]; }

        /* Match the desktop shader: transform by the GX normal matrix, then
         * normalize before taking the directional-light dot product. */
        float ox=v[i].normal[0], oy=v[i].normal[1], oz=v[i].normal[2];
        float nx=ox, ny=oy, nz=oz;
        if (!s_nrm_identity[s_cur_mtx]) {
            const float* nm = s_nrmmtx[s_cur_mtx];
            nx=nm[0]*ox+nm[1]*oy+nm[2]*oz;
            ny=nm[3]*ox+nm[4]*oy+nm[5]*oz;
            nz=nm[6]*ox+nm[7]*oy+nm[8]*oz;
        }
        float nn=nx*nx+ny*ny+nz*nz;
        /* emu64 normals and rotation-only normal matrices are unit length.
         * Avoid the ARM11 sqrt hot path unless scaling or numerical drift
         * changes the length enough to affect lighting. */
        if (nn > 1e-12f && (nn < 0.9999f || nn > 1.0001f)) {
            float invn=1.0f/sqrtf(nn); nx*=invn; ny*=invn; nz*=invn;
        }

        float dr=0, dg=0, db=0;
        for (int k = 0; k < lcount; k++) {
            float d = nx*ldir[k][0] + ny*ldir[k][1] + nz*ldir[k][2];
            if (d < 0) d = 0;
            dr += d*lcol[k][0]; dg += d*lcol[k][1]; db += d*lcol[k][2];
        }
        float lr=a0+dr, lg=a1+dg, lb=a2+db;
        if (lr>1) lr=1; if (lg>1) lg=1; if (lb>1) lb=1;
        if (lr<0) lr=0; if (lg<0) lg=0; if (lb<0) lb=0;
        v[i].color[0]=mc0*lr; v[i].color[1]=mc1*lg; v[i].color[2]=mc2*lb;
    }
    (void)lidx;
}

/* Populate g_gx_light from the current GX lighting state for the platform
 * layer to configure the PICA hardware lighting unit. */
static void populate_gx_light(void) {
    g_gx_light.num_chans   = s_num_chans;
    g_gx_light.enabled     = (s_num_chans > 0 && s_chan_enable[0]) ? 1 : 0;
    g_gx_light.amb_src     = s_chan_amb_src[0];
    g_gx_light.mat_src     = s_chan_mat_src[0];
    g_gx_light.light_mask  = s_chan_light_mask[0];
    g_gx_light.diff_fn     = s_chan_diff_fn[0];
    g_gx_light.attn_fn     = s_chan_attn_fn[0];
    memcpy(g_gx_light.amb_color, s_amb_color[0], sizeof(float) * 3);
    memcpy(g_gx_light.mat_color, s_mat_color[0], sizeof(float) * 3);
    g_gx_light.num_lights = 8;
    for (int i = 0; i < 8; i++) {
        memcpy(g_gx_light.light_pos[i], s_lights[i].pos, sizeof(float) * 3);
        memcpy(g_gx_light.light_dir[i], s_lights[i].nd,  sizeof(float) * 3);
        memcpy(g_gx_light.light_col[i], s_lights[i].col, sizeof(float) * 3);
        memcpy(g_gx_light.light_a[i], &s_lights[i].a0, sizeof(float) * 3);
        memcpy(g_gx_light.light_k[i], &s_lights[i].k0, sizeof(float) * 3);
    }
}

/* --- TEV colour combine (full per-stage capture) --- */
void GXSetTevColorIn(u32 stage, u32 a, u32 b, u32 c, u32 d) {
    flush_if_complete(); s_state_dirty = 1;
    if (stage >= 8) return;
    s_tev_dirty = 1;
    s_tev.stage[stage].cin[0] = (signed char)a; s_tev.stage[stage].cin[1] = (signed char)b;
    s_tev.stage[stage].cin[2] = (signed char)c; s_tev.stage[stage].cin[3] = (signed char)d;
}
void GXSetTevAlphaIn(u32 stage, u32 a, u32 b, u32 c, u32 d) {
    flush_if_complete(); s_state_dirty = 1;
    if (stage >= 8) return;
    s_tev_dirty = 1;
    s_tev.stage[stage].ain[0] = (signed char)a; s_tev.stage[stage].ain[1] = (signed char)b;
    s_tev.stage[stage].ain[2] = (signed char)c; s_tev.stage[stage].ain[3] = (signed char)d;
}
void GXSetTevColorOp(u32 stage, u32 op, u32 bias, u32 scale, u8 clamp, u32 out_reg) {
    flush_if_complete(); s_state_dirty = 1;
    (void)clamp; (void)out_reg;
    if (stage >= 8) return;
    s_tev_dirty = 1;
    s_tev.stage[stage].cop = (signed char)op;     /* 0=ADD 1=SUB */
    s_tev.stage[stage].cbias = (signed char)bias; /* 0=zero 1=+.5 2=-.5 */
    s_tev.stage[stage].cscale = (signed char)scale;
}
void GXSetTevAlphaOp(u32 stage, u32 op, u32 bias, u32 scale, u8 clamp, u32 out_reg) {
    flush_if_complete(); s_state_dirty = 1;
    (void)clamp; (void)out_reg;
    if (stage >= 8) return;
    s_tev_dirty = 1;
    s_tev.stage[stage].aop = (signed char)op;
    s_tev.stage[stage].abias = (signed char)bias;
    s_tev.stage[stage].ascale = (signed char)scale;
}
void GXSetNumTevStages(u8 n) { flush_if_complete(); s_state_dirty = 1; s_tev.nstages = (n < 1) ? 1 : (n > 8 ? 8 : n); s_tev_dirty = 1; }

void GXSetTevKColorSel(u32 stage, u32 sel) { flush_if_complete(); s_state_dirty = 1; if (stage < 8) { s_tev.stage[stage].kcsel = (signed char)sel; s_tev_dirty = 1; } }
void GXSetTevKAlphaSel(u32 stage, u32 sel) { flush_if_complete(); s_state_dirty = 1; if (stage < 8) { s_tev.stage[stage].kasel = (signed char)sel; s_tev_dirty = 1; } }

static void unpack_rgba8(u32 c, float* f) {  /* 0xRRGGBBAA */
    f[0]=((c>>24)&0xFF)/255.0f; f[1]=((c>>16)&0xFF)/255.0f;
    f[2]=((c>> 8)&0xFF)/255.0f; f[3]=( c     &0xFF)/255.0f;
}
void GXSetTevKColor(u32 id, u32 color) { flush_if_complete(); s_state_dirty = 1; if (id < 4) { unpack_rgba8(color, s_tev.kcolor[id]); s_tev_dirty = 1; } }
void GXSetTevColor(u32 id, u32 color)  { flush_if_complete(); s_state_dirty = 1; if (id < 4) { if (id == 0) { unpack_gxcolor(color, s_tev.creg[id]); } else { unpack_rgba8(color, s_tev.creg[id]); } s_tev_dirty = 1; } pc_plat_diag("TEVREG id=%d c=%08x -> [%.2f,%.2f,%.2f,%.2f]\n", id, color, s_tev.creg[id][0], s_tev.creg[id][1], s_tev.creg[id][2], s_tev.creg[id][3]); }
void GXSetTevColorS10(u32 id, s16 r, s16 g, s16 b, s16 a) {
    flush_if_complete(); s_state_dirty = 1;
    if (id >= 4) return;
    s_tev_dirty = 1;
    s_tev.creg[id][0]=r/255.0f; s_tev.creg[id][1]=g/255.0f;
    s_tev.creg[id][2]=b/255.0f; s_tev.creg[id][3]=a/255.0f;
}

/* GXSetTevOrder texcoord and texmap selection. */
void GXSetTevTexMap(u32 stage, int coord, int map) { flush_if_complete(); s_state_dirty = 1; if (stage < 8) { s_tev.stage[stage].tex_coord = (signed char)coord; s_tev.stage[stage].tex_map = (signed char)map; s_tev_dirty = 1; } }

/* Presets expand to the same color/alpha inputs as the GameCube GXSetTevOp. */
void GXSetTevOp(u32 stage, u32 mode) {
    flush_if_complete(); s_state_dirty = 1;
    if (stage >= 8) return;
    PcTevStage* s = &s_tev.stage[stage];
    s_tev_dirty = 1;
    s->cop = 0; s->aop = 0; s->cbias = 0; s->abias = 0; s->cscale = 0; s->ascale = 0;
    switch (mode) {
        case 0: /* GX_MODULATE */
            s->cin[0]=CC_ZERO; s->cin[1]=CC_TEXC; s->cin[2]=CC_RASC; s->cin[3]=CC_ZERO;
            s->ain[0]=CA_ZERO; s->ain[1]=CA_TEXA; s->ain[2]=CA_RASA; s->ain[3]=CA_ZERO; break;
        case 3: /* GX_REPLACE  */
            s->cin[0]=CC_ZERO; s->cin[1]=CC_ZERO; s->cin[2]=CC_ZERO; s->cin[3]=CC_TEXC;
            s->ain[0]=CA_ZERO; s->ain[1]=CA_ZERO; s->ain[2]=CA_ZERO; s->ain[3]=CA_TEXA; break;
        case 4: /* GX_PASSCLR  */
            s->cin[0]=CC_ZERO; s->cin[1]=CC_ZERO; s->cin[2]=CC_ZERO; s->cin[3]=CC_RASC;
            s->ain[0]=CA_ZERO; s->ain[1]=CA_ZERO; s->ain[2]=CA_ZERO; s->ain[3]=CA_RASA; break;
        default: /* GX_DECAL/GX_BLEND -> approximate as modulate */
            s->cin[0]=CC_ZERO; s->cin[1]=CC_TEXC; s->cin[2]=CC_RASC; s->cin[3]=CC_ZERO;
            s->ain[0]=CA_ZERO; s->ain[1]=CA_TEXA; s->ain[2]=CA_RASA; s->ain[3]=CA_ZERO; break;
    }
}

/* ------------------------------------------------------------------ */
/* Lighting API                                                        */
/* ------------------------------------------------------------------ */
/* GXLightObj memory layout (matches GXPriv.h / dolphin's struct) */
typedef struct { u32 pad[3]; u32 color; float a0,a1,a2; float k0,k1,k2; float px,py,pz; float nx,ny,nz; } LightObj;

static int light_channel_idx(unsigned chan) {
    switch (chan) {
        case GX_COLOR0: case GX_ALPHA0: case GX_COLOR0A0: return 0;
        case GX_COLOR1: case GX_ALPHA1: case GX_COLOR1A1: return 1;
        default: return -1;
    }
}

void GXSetNumChans(unsigned char n) {
    if ((int)n == s_num_chans) return;
    flush_if_complete(); s_state_dirty = 1; s_num_chans = n;
}

void GXSetChanCtrl(unsigned chan, unsigned char enable, unsigned amb_src, unsigned mat_src,
                   unsigned light_mask, unsigned diff_fn, unsigned attn_fn) {
    int idx = light_channel_idx(chan);
    if (idx < 0) return;
    int is_alpha = (chan == GX_ALPHA0 || chan == GX_ALPHA1);
    int ci = is_alpha ? idx*2+1 : idx*2;
    if (enable == (unsigned)s_chan_enable[ci] && amb_src == (unsigned)s_chan_amb_src[ci] &&
        mat_src == (unsigned)s_chan_mat_src[ci] && light_mask == (unsigned)s_chan_light_mask[ci] &&
        diff_fn == (unsigned)s_chan_diff_fn[ci] && attn_fn == (unsigned)s_chan_attn_fn[ci])
        return;
    flush_if_complete();
    s_state_dirty = 1;
    int combined = (chan == GX_COLOR0A0 || chan == GX_COLOR1A1);
    if (!is_alpha || combined) {
        s_chan_enable[idx*2]     = enable;
        s_chan_amb_src[idx*2]    = amb_src;
        s_chan_mat_src[idx*2]    = mat_src;
        s_chan_light_mask[idx*2] = light_mask;
        s_chan_diff_fn[idx*2]    = diff_fn;
        s_chan_attn_fn[idx*2]    = attn_fn;
    }
    if (is_alpha || combined) {
        s_chan_enable[idx*2+1]     = enable;
        s_chan_amb_src[idx*2+1]    = amb_src;
        s_chan_mat_src[idx*2+1]    = mat_src;
        s_chan_light_mask[idx*2+1] = light_mask;
        s_chan_diff_fn[idx*2+1]    = diff_fn;
        s_chan_attn_fn[idx*2+1]    = attn_fn;
    }
}

void GXSetChanAmbColor(unsigned chan, unsigned color_packed) {
    int idx = light_channel_idx(chan);
    if (idx < 0) return;
    float tmp[4];
    unpack_gxcolor(color_packed, tmp);
    if (memcmp(tmp, s_amb_color[idx], sizeof(tmp)) == 0) return;
    flush_if_complete();
    s_state_dirty = 1;
    memcpy(s_amb_color[idx], tmp, sizeof(tmp));
}

void GXSetChanMatColor(unsigned chan, unsigned color_packed) {
    int idx = light_channel_idx(chan);
    if (idx < 0) return;
    float tmp[4];
    unpack_gxcolor(color_packed, tmp);
    if (memcmp(tmp, s_mat_color[idx], sizeof(tmp)) == 0) return;
    flush_if_complete();
    s_state_dirty = 1;
    memcpy(s_mat_color[idx], tmp, sizeof(tmp));
}

void GXInitLightAttn(void* lt, float a0, float a1, float a2, float k0, float k1, float k2) {
    LightObj* l = (LightObj*)lt;
    l->a0=a0; l->a1=a1; l->a2=a2; l->k0=k0; l->k1=k1; l->k2=k2;
}

void GXInitLightColor(void* lt, unsigned color) {
    ((LightObj*)lt)->color = color;
}

void GXInitLightDir(void* lt, float nx, float ny, float nz) {
    LightObj* l = (LightObj*)lt;
    l->nx=nx; l->ny=ny; l->nz=nz;
}

void GXInitLightPos(void* lt, float x, float y, float z) {
    LightObj* l = (LightObj*)lt;
    l->px=x; l->py=y; l->pz=z;
}

void GXLoadLightObjImm(void* lt, unsigned light) {
    flush_if_complete();
    s_state_dirty = 1;
    int slot = -1;
    for (int i = 0; i < 8; i++) { if (light == (1u<<i)) { slot = i; break; } }
    if (slot < 0) return;
    LightObj* l = (LightObj*)lt;
    s_lights[slot].pos[0]=l->px;  s_lights[slot].pos[1]=l->py;  s_lights[slot].pos[2]=l->pz;
    s_lights[slot].dir[0]=l->nx;  s_lights[slot].dir[1]=l->ny;  s_lights[slot].dir[2]=l->nz;
    s_lights[slot].a0=l->a0;      s_lights[slot].a1=l->a1;      s_lights[slot].a2=l->a2;
    s_lights[slot].k0=l->k0;      s_lights[slot].k1=l->k1;      s_lights[slot].k2=l->k2;
    unpack_gxcolor(l->color, s_lights[slot].col);
    /* Pre-normalize direction so the PICA doesn't get a non-unit vector. */
    float dd = l->nx*l->nx + l->ny*l->ny + l->nz*l->nz;
    if (dd > 1e-12f) { float inv = 1.0f/sqrtf(dd); s_lights[slot].nd[0]=l->nx*inv; s_lights[slot].nd[1]=l->ny*inv; s_lights[slot].nd[2]=l->nz*inv; }
    else             { s_lights[slot].nd[0]=0;       s_lights[slot].nd[1]=0;       s_lights[slot].nd[2]=0; }
}

/* ------------------------------------------------------------------ */
/* Frame present                                                       */
/* ------------------------------------------------------------------ */
/* s_retrace_count declared at file top for PERF_ACTIVE macro */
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
    /* Widescreen mode is set by the PC_NOOP_WIDESCREEN_* markers while emu64
     * processes this frame's display lists; reset to hor+ (the default) so
     * gameplay never inherits the previous frame's stretch/pillarbox mode.
     * Equivalent to pc_gx_begin_frame's reset on desktop. */
    g_pc_widescreen_stretch = 0;

    /* Frameskip fast path: logic-only ticks need NO drawing, NO VBlank wait.
     * Discard any immediate-mode geometry batched during game_main so the next
     * visual tick starts with a clean buffer.  If a frame was spuriously opened
     * by a stray gx_flush, close it to keep citro3d consistent. */
    if (g_pc_frameskip_active) {
        s_cap_n = 0;
        s_in_begin = 0;
        s_pending = 0;
        if (s_frame_open) {
            pc_plat_frame_end();
            s_frame_open = 0;
        }
        if (!pc_platform_poll_events()) {
            g_pc_running = 0;
            return;
        }
        s_retrace_count++;
        pc_frame_counter++;
        pc_audio_tick();
        return;
    }

    commit_and_flush();              /* draw any batch left open without GXEnd */

    /* Each VIWaitForRetrace must wait exactly one VI retrace (one vblank) to
     * match the GameCube. A present (C3D_FrameEnd) already syncs to vblank;
     * a redundant retrace (nothing drawn) waits explicitly. AC calls this twice
     * per frame -> 2 vblanks -> 30 fps. Without the second wait the loop ran at
     * 60 fps (2x game speed). */
    int presented = s_frame_open;
    if (s_frame_open) {
        pc_plat_frame_end();         /* present what was drawn (syncs to vblank) */
        s_frame_open = 0;
    } else {
        pc_plat_wait_vblank();
    }

    if (!pc_platform_poll_events()) {
        g_pc_running = 0;
        return;
    }

    /* Vsync tick advances every call — the game's frame pacing waits on it. */
    s_retrace_count++;
    pc_frame_counter++;

    /* Drive audio production/feed once per VI retrace (game-thread driven; the
     * audio mqueues are no-op mutexes on 3DS so this stays single-threaded). */
    pc_audio_tick();

    /* Frame pacing: after a present, sleep to maintain target FPS.  On 3DS the
     * visual tick's two VBlank waits (this present + the redundant retrace) take
     * ~33ms, so at 24 FPS target (41.7ms budget) we need ~8.7ms of additional
     * sleep.  pc_plat_sleep_ms wraps libctru's svcSleepThread. */
    if (presented && g_pc_fps_target > 0) {
        uint64_t now      = pc_plat_ticks();
        uint64_t period   = pc_plat_tick_freq() / (uint64_t)g_pc_fps_target;
        uint64_t elapsed  = now - s_last_present_tick;
        if (elapsed < period) {
            uint64_t need_ns = (period - elapsed) * 1000000000ULL / pc_plat_tick_freq();
            pc_plat_sleep_ms((int)(need_ns / 1000000ULL));
        }
        s_last_present_tick = pc_plat_ticks();
    }

    #ifndef PC_3DS_NO_DEBUG_TEXT
    /* temporary: dump texture diagnostics once a second */
    if ((s_retrace_count % 30) == 0) {
        extern int g_dbg_load_ok, g_dbg_load_fail, g_dbg_load_skip,
                   g_dbg_load_cached, g_dbg_load_unkfmt;
        /* flush_ticks wraps all of gx_flush (incl. draw_verts, resolve_channel,
         * set_tev). Break it out: light = resolve_channel, tev = set_tev, and the
         * remaining "flush" = set_texmtx + state + dispatch. */
        uint64_t lt = g_perf_light_ticks, tt = g_perf_tev_ticks;
        uint64_t rest = g_perf_flush_ticks - g_perf_draw_ticks - lt - tt;
        uint64_t total = g_perf_fb_ticks + g_perf_draw_ticks + lt + tt + rest + g_perf_fe_ticks;
        unsigned pct_d   = total ? (unsigned)(g_perf_draw_ticks * 100ULL / total) : 0;
        unsigned pct_fb  = total ? (unsigned)(g_perf_fb_ticks   * 100ULL / total) : 0;
        unsigned pct_fe  = total ? (unsigned)(g_perf_fe_ticks   * 100ULL / total) : 0;
        unsigned pct_fl  = total ? (unsigned)(rest             * 100ULL / total) : 0;
        unsigned pct_lt  = total ? (unsigned)(lt               * 100ULL / total) : 0;
        unsigned pct_tt  = total ? (unsigned)(tt               * 100ULL / total) : 0;
        /* Cross-cutting: of the whole frame, how much is C3D_DrawArrays itself
         * (spans draw/tev/flush). High => draw-call-bound => batching pays. */
        extern uint64_t g_perf_drawcall_ticks;
        unsigned pct_dc  = total ? (unsigned)(g_perf_drawcall_ticks * 100ULL / total) : 0;
        printf("[PERF] draw=%u%%(%dx) flush=%u%% light=%u%% tev=%u%% fb=%u%% fe=%u%% vtx=%d ovf=%d\n"
                "      | tex=%d notex=%d | load ok=%d cache=%d fail=%d skip=%d\n"
                "      | draws: q=%d t=%d s=%d f=%d o=%d merged=%d culled=%d\n",
                pct_d, g_perf_draw_calls,
                pct_fl, pct_lt, pct_tt, pct_fb, pct_fe,
                g_perf_verts_drawn, g_perf_vring_overflow,
                g_dbg_draw_tex, g_dbg_draw_notex, g_dbg_load_ok, g_dbg_load_cached,
                g_dbg_load_fail, g_dbg_load_skip,
                pc_gx_prim_draws[0], pc_gx_prim_draws[1], pc_gx_prim_draws[2],
                pc_gx_prim_draws[3], pc_gx_prim_draws[4],
                pc_gx_merged_batches, pc_gx_culled_draws);
        /* also write to SD so it can be read off-device for diagnosis */
        FILE* pf = fopen("sdmc:/perf.txt", "w");
        if (pf) {
            extern float g_dbg_vcmin, g_dbg_vcmax; extern int g_dbg_vc_n;
            fprintf(pf, "draws=%d verts=%d ovf=%d | tex=%d notex=%d | "
                        "load ok=%d cache=%d fail=%d skip=%d unkfmt=%d | "
                        "draw%%=%u flush%%=%u light%%=%u tev%%=%u fb%%=%u fe%%=%u dc%%=%u | "
                        "vcol min=%.3f max=%.3f n=%d merged=%d culled=%d\n",
                    g_perf_draw_calls, g_perf_verts_drawn, g_perf_vring_overflow,
                    g_dbg_draw_tex, g_dbg_draw_notex,
                    g_dbg_load_ok, g_dbg_load_cached, g_dbg_load_fail, g_dbg_load_skip, g_dbg_load_unkfmt,
                    pct_d, pct_fl, pct_lt, pct_tt, pct_fb, pct_fe, pct_dc,
                    g_dbg_vcmin, g_dbg_vcmax, g_dbg_vc_n,
                    pc_gx_merged_batches, pc_gx_culled_draws);
            fclose(pf);
        }
        g_perf_flush_ticks = g_perf_draw_ticks = 0;
        g_perf_light_ticks = g_perf_tev_ticks = g_perf_drawcall_ticks = 0;
        g_perf_fb_ticks = g_perf_fe_ticks = 0;
        g_perf_flush_calls = g_perf_draw_calls = 0;
        g_perf_light_calls = 0;
        g_perf_verts_drawn = 0;
        g_dbg_draw_tex = g_dbg_draw_notex = 0;
        g_dbg_load_ok = g_dbg_load_fail = g_dbg_load_skip = 0;
        g_dbg_load_cached = g_dbg_load_unkfmt = 0;
        memset(pc_gx_prim_draws, 0, sizeof(pc_gx_prim_draws));
        memset(pc_gx_flush_reason, 0, sizeof(pc_gx_flush_reason));
        pc_gx_merged_batches = 0;
        pc_gx_culled_draws = 0;
        s_flush_pending_attr = 0;
    }
#endif
}

u32 VIGetRetraceCount(void) { return s_retrace_count; }

/* ------------------------------------------------------------------ */
/* EFB copy + GX display lists (submenu prerender / keyboard bg)       */
/* ------------------------------------------------------------------ */
typedef struct {
    int active;
    u8* buf;
    u32 size;
    u32 off;
    int overflow;
} PcGxDlState;

static PcGxDlState s_gx_dl = {0};
static u16 s_tex_copy_src[4] = {0, 0, 640, 480};
static u16 s_tex_copy_dst[2] = {640, 480};
static u32 s_tex_copy_fmt = 0;
static u16 s_disp_copy_src[4] = {0, 0, 640, 480};
static u16 s_disp_copy_dst[2] = {640, 480};

enum {
    PCGX_DL_OP_TEXCOPY_SRC = 0x1001,
    PCGX_DL_OP_TEXCOPY_DST = 0x1002,
    PCGX_DL_OP_COPY_FILTER = 0x1003,
    PCGX_DL_OP_COPY_TEX    = 0x1004,
};

static void gx_dl_write(const void* data, u32 len) {
    if (!s_gx_dl.active || s_gx_dl.overflow) return;
    if (s_gx_dl.off + len > s_gx_dl.size) { s_gx_dl.overflow = 1; return; }
    memcpy(s_gx_dl.buf + s_gx_dl.off, data, len);
    s_gx_dl.off += len;
}

static void gx_copy_tex_execute(void* dest, int clear) {
    (void)clear;
    (void)s_tex_copy_fmt;
    (void)s_tex_copy_dst;
    if (!dest) return;
    if (s_tex_copy_src[2] <= 0 || s_tex_copy_src[3] <= 0) return;
    commit_and_flush();
    pc_plat_efb_capture_to(dest);
}

void GXSetTexCopySrc(u16 left, u16 top, u16 wd, u16 ht) {
    if (s_gx_dl.active) {
        u32 pkt[5] = { PCGX_DL_OP_TEXCOPY_SRC, left, top, wd, ht };
        gx_dl_write(pkt, sizeof(pkt));
        return;
    }
    s_tex_copy_src[0] = left;
    s_tex_copy_src[1] = top;
    s_tex_copy_src[2] = wd;
    s_tex_copy_src[3] = ht;
}

void GXSetTexCopyDst(u16 wd, u16 ht, u32 fmt, int mipmap) {
    if (s_gx_dl.active) {
        u32 pkt[5] = { PCGX_DL_OP_TEXCOPY_DST, wd, ht, fmt, mipmap ? 1u : 0u };
        gx_dl_write(pkt, sizeof(pkt));
        return;
    }
    s_tex_copy_dst[0] = wd;
    s_tex_copy_dst[1] = ht;
    s_tex_copy_fmt = fmt;
    (void)mipmap;
}

void GXSetCopyFilter(int aa, const u8* pattern, int vf, const u8* vfilter) {
    if (s_gx_dl.active) {
        u32 op = PCGX_DL_OP_COPY_FILTER;
        gx_dl_write(&op, sizeof(op));
        return;
    }
    (void)aa; (void)pattern; (void)vf; (void)vfilter;
}

void GXCopyTex(void* dest, int clear) {
    if (s_gx_dl.active) {
        u32 op = PCGX_DL_OP_COPY_TEX;
        u64 dest64 = (u64)(uintptr_t)dest;
        u32 clr = clear ? 1u : 0u;
        gx_dl_write(&op, sizeof(op));
        gx_dl_write(&dest64, sizeof(dest64));
        gx_dl_write(&clr, sizeof(clr));
        return;
    }
    gx_copy_tex_execute(dest, clear);
}

void GXSetDispCopySrc(u16 left, u16 top, u16 wd, u16 ht) {
    s_disp_copy_src[0] = left;
    s_disp_copy_src[1] = top;
    s_disp_copy_src[2] = wd;
    s_disp_copy_src[3] = ht;
}

void GXSetDispCopyDst(u16 wd, u16 ht) {
    s_disp_copy_dst[0] = wd;
    s_disp_copy_dst[1] = ht;
}

u32 GXSetDispCopyYScale(float vscale) {
    (void)vscale;
    return (u32)s_disp_copy_dst[1];
}

void GXSetDispCopyGamma(u32 gamma) {
    (void)gamma;
}

void GXCopyDisp(void* dest, int clear) {
    (void)clear;
    if (!dest) return;
    if (s_disp_copy_src[2] <= 0 || s_disp_copy_src[3] <= 0) return;
    commit_and_flush();
    pc_plat_efb_capture_to(dest);
}

void GXBeginDisplayList(void* list, u32 size) {
    s_gx_dl.active = 1;
    s_gx_dl.buf = (u8*)list;
    s_gx_dl.size = size;
    s_gx_dl.off = 0;
    s_gx_dl.overflow = 0;
}

u32 GXEndDisplayList(void) {
    u32 nbytes = 0;
    if (s_gx_dl.active && !s_gx_dl.overflow)
        nbytes = s_gx_dl.off;
    s_gx_dl.active = 0;
    s_gx_dl.buf = NULL;
    s_gx_dl.size = 0;
    s_gx_dl.off = 0;
    s_gx_dl.overflow = 0;
    return nbytes;
}

void GXCallDisplayList(void* list, u32 nbytes) {
    if (!list || nbytes == 0) return;

    const u8* p = (const u8*)list;
    u32 off = 0;

    while (off + sizeof(u32) <= nbytes) {
        u32 op = 0;
        memcpy(&op, p + off, sizeof(op));
        off += sizeof(op);

        switch (op) {
        case PCGX_DL_OP_TEXCOPY_SRC: {
            u32 v[4];
            if (off + sizeof(v) > nbytes) return;
            memcpy(v, p + off, sizeof(v));
            off += sizeof(v);
            GXSetTexCopySrc((u16)v[0], (u16)v[1], (u16)v[2], (u16)v[3]);
            break;
        }
        case PCGX_DL_OP_TEXCOPY_DST: {
            u32 v[4];
            if (off + sizeof(v) > nbytes) return;
            memcpy(v, p + off, sizeof(v));
            off += sizeof(v);
            GXSetTexCopyDst((u16)v[0], (u16)v[1], v[2], (int)v[3]);
            break;
        }
        case PCGX_DL_OP_COPY_FILTER:
            break;
        case PCGX_DL_OP_COPY_TEX: {
            u64 dest64 = 0;
            u32 clr = 0;
            if (off + sizeof(dest64) + sizeof(clr) > nbytes) return;
            memcpy(&dest64, p + off, sizeof(dest64));
            off += sizeof(dest64);
            memcpy(&clr, p + off, sizeof(clr));
            off += sizeof(clr);
            gx_copy_tex_execute((void*)(uintptr_t)dest64, (int)clr);
            break;
        }
        default:
            return;
        }
    }
}
