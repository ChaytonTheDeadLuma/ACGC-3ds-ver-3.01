/* pc_3ds_platform.c - the one 3DS TU that talks to libctru/citro3d directly.
 * Exposes collision-free wrappers (pc_3ds_backend.h) so the rest of the port
 * never pulls libctru symbols into translation units that also see the decomp. */
#include <3ds.h>
#include <citro3d.h>
#include <string.h>
#include <stdio.h>
#include "pc_3ds_backend.h"
#include "vshader_shbin.h"   /* generated: vshader_shbin[] + vshader_shbin_size */

#define AC_LOG_PATH "sdmc:/ac_debug_log.txt"
static FILE* s_log = NULL;
static int s_log_frame = 0;
#define AC_LOG(...) do { if (s_log) { fprintf(s_log, __VA_ARGS__); fflush(s_log); } } while(0)

/* Profiling counters defined in pc_3ds_gx.c. */
extern uint64_t g_perf_draw_ticks, g_perf_fb_ticks, g_perf_fe_ticks;
extern uint64_t g_perf_drawcall_ticks;
extern int      g_perf_draw_calls;
extern int      pc_gx_merged_batches;

/* GX lighting state (populated by pc_3ds_gx.c, consumed by pc_plat_apply_gx_lights). */
GxLightState g_gx_light = {0};

/* --- Timing --- */
uint64_t pc_plat_ticks(void)     { return svcGetSystemTick(); }
uint64_t pc_plat_tick_freq(void) { return SYSCLOCK_ARM11; }   /* ~268 MHz, fixed */
void     pc_plat_sleep_ms(int ms){ svcSleepThread((int64_t)ms * 1000000LL); }
s64      pc_plat_rtc_secs(void) {
    /* PTMSYSM_GetRtcTime returns ms since Y2K (GC epoch = Jan 1 2000).
     * On failure (service not initialized, emulator quirk) return 0. */
    s64 ms_y2k;
    Result r = PTMSYSM_GetRtcTime(&ms_y2k);
    return R_SUCCEEDED(r) ? (s64)(ms_y2k / 1000) : 0;
}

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
static uint32_t          s_clear = 0x000000FF;  /* black */

/* --- Shader / vertex pipeline --- */
static DVLB_s*        s_vshader_dvlb = NULL;
static shaderProgram_s s_program;
static int            s_uLoc_projView = -1;
static int            s_uLoc_uvscale  = -1;
static int            s_uLoc_texmtx   = -1;

/* Vertex layout the Picasso shader expects (v0=pos, v3=normal, v1=color, v2=texcoord). */
typedef struct { float x, y, z; float nx, ny, nz; float r, g, b, a; float u, v; } PlatVtx;

/* Hardcoded test triangle (clip space, identity transform). */
static const PlatVtx s_tri[3] = {
    { -0.5f, -0.5f, 0.0f,  0.f, 0.f, 1.f,  1.f, 0.f, 0.f, 1.f,  0.f, 0.f },
    {  0.5f, -0.5f, 0.0f,  0.f, 0.f, 1.f,  0.f, 1.f, 0.f, 1.f,  1.f, 0.f },
    {  0.0f,  0.5f, 0.0f,  0.f, 0.f, 1.f,  0.f, 0.f, 1.f, 1.f,  0.5f, 1.f },
};
static PlatVtx* s_vbo = NULL;

/* Cached texmtx state (2x4 row-major). Reset per frame so first draw re-uploads. */
static float s_st_texmtx[8];
static int   s_st_texmtx_dirty = 1;

/* Cached projView uniform — unchanged across all draws within a single
 * gx_flush, so skip re-uploading until the next frame. */
static C3D_Mtx s_st_projView_mtx;
static int     s_st_projView_dirty = 1;

void pc_plat_set_texmtx(const float m[8]) {
    if (s_uLoc_texmtx < 0) return;
    if (!s_st_texmtx_dirty && memcmp(m, s_st_texmtx, sizeof(s_st_texmtx)) == 0)
        return;
    pc_plat_draw_flush();
    memcpy(s_st_texmtx, m, sizeof(s_st_texmtx));
    s_st_texmtx_dirty = 0;
    C3D_FVUnifSet(GPU_VERTEX_SHADER, s_uLoc_texmtx,   m[0], m[1], m[2], m[3]);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, s_uLoc_texmtx+1, m[4], m[5], m[6], m[7]);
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
static const void* s_st_tex      = NULL;
static C3D_Tex     s_white_tex;           /* 1x1 white fallback for untextured draws */
static int         s_st_dep_en = -1, s_st_dep_cmp = -1, s_st_dep_wr = -1;
static int         s_st_cull   = -1;
static int         s_st_at_en = -1, s_st_at_cmp = -1, s_st_at_ref = -1;
static int         s_st_bl_en = -1, s_st_bl_src = -1, s_st_bl_dst = -1;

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
    C3D_Tex tex;
    float uvs, uvt;
    int used;
} PcTexEntry;

void pc_plat_gfx_init(void) {
    gfxInitDefault();
    s_log = fopen(AC_LOG_PATH, "w");
    if (s_log) { fprintf(s_log, "=== AC 3DS debug log ===\n"); fflush(s_log); }
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE * 2);
    s_top = C3D_RenderTargetCreate(TOP_H, TOP_W, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
    C3D_RenderTargetSetOutput(s_top, GFX_TOP, GFX_LEFT, DISPLAY_TRANSFER_FLAGS);

    /* Shader program */
    s_vshader_dvlb = DVLB_ParseFile((u32*)vshader_shbin, vshader_shbin_size);
    shaderProgramInit(&s_program);
    shaderProgramSetVsh(&s_program, &s_vshader_dvlb->DVLE[0]);
    C3D_BindProgram(&s_program);
    s_uLoc_projView = shaderInstanceGetUniformLocation(s_program.vertexShader, "projView");
    s_uLoc_uvscale  = shaderInstanceGetUniformLocation(s_program.vertexShader, "uvscale");
    s_uLoc_texmtx   = shaderInstanceGetUniformLocation(s_program.vertexShader, "texmtx");
    /* Initialise texmtx to identity. */
    if (s_uLoc_texmtx >= 0) {
        C3D_FVUnifSet(GPU_VERTEX_SHADER, s_uLoc_texmtx,   1.0f, 0.0f, 0.0f, 0.0f);
        C3D_FVUnifSet(GPU_VERTEX_SHADER, s_uLoc_texmtx+1, 0.0f, 1.0f, 0.0f, 0.0f);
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
}

void pc_plat_gfx_shutdown(void) {
    pc_plat_efb_capture_cleanup();
    if (s_log) { fclose(s_log); s_log = NULL; }
    if (s_vring) { linearFree(s_vring); s_vring = NULL; }
    if (s_vbo) { linearFree(s_vbo); s_vbo = NULL; }
    shaderProgramFree(&s_program);
    if (s_vshader_dvlb) { DVLB_Free(s_vshader_dvlb); s_vshader_dvlb = NULL; }
    if (s_top) { C3D_RenderTargetDelete(s_top); s_top = NULL; }
    C3D_Fini();
    gfxExit();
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
    out[0]=out[1]=out[2]=out[3]=1.0f;  /* alpha-channel konst sels: approximate white */
}

/* Map a GX colour source -> (PICA src, RGB operand). Returns 1 and fills cval if
 * the source needs the stage CONSTANT colour. */
static int csrc(int s, const PcTevState* t, int kcsel, int* src, int* op, float cval[4]) {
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
        case 8:  *src = GPU_TEXTURE0; return 0;                                   /* TEXC */
        case 9:  *src = GPU_TEXTURE0; *op = GPU_TEVOP_RGB_SRC_ALPHA; return 0;    /* TEXA */
        case 10: *src = GPU_PRIMARY_COLOR; return 0;                              /* RASC */
        case 11: *src = GPU_PRIMARY_COLOR; *op = GPU_TEVOP_RGB_SRC_ALPHA; return 0;/* RASA */
        case 13: *src = GPU_CONSTANT; cval[0]=cval[1]=cval[2]=cval[3]=0.5f; return 1; /* HALF */
        case 14: *src = GPU_CONSTANT; konst_rgba(t,kcsel,cval); return 1;         /* KONST */
        case 12: default: *src = GPU_CONSTANT; cval[0]=cval[1]=cval[2]=cval[3]=1.0f; return 1; /* ONE */
    }
}

/* Map a GX alpha source -> (PICA src, alpha operand). */
static int asrc(int s, const PcTevState* t, int kasel, int* src, int* op, float cval[4]) {
    *op = GPU_TEVOP_A_SRC_ALPHA;
    switch (s) {
        case 0:  *src = GPU_PREVIOUS; return 0;                              /* APREV */
        case 1:  *src = GPU_CONSTANT; memcpy(cval,t->creg[1],16); return 1;  /* A0 */
        case 2:  *src = GPU_CONSTANT; memcpy(cval,t->creg[2],16); return 1;  /* A1 */
        case 3:  *src = GPU_CONSTANT; memcpy(cval,t->creg[3],16); return 1;  /* A2 */
        case 4:  *src = GPU_TEXTURE0; return 0;                              /* TEXA */
        case 5:  *src = GPU_PRIMARY_COLOR; return 0;                         /* RASA */
        case 6:  *src = GPU_CONSTANT; konst_rgba(t,kasel,cval); return 1;    /* KONST */
        case 7:  default: *src = GPU_CONSTANT; cval[0]=cval[1]=cval[2]=cval[3]=0.0f; return 1; /* ZERO */
    }
}

/* Reduce GC stage colour (a,b,c,d, op) to a PICA combine func + up to 3 srcs.
 * Fills src[3]/op[3]; returns the GPU_COMBINEFUNC. ZERO inputs select the form.
 * 'need_const'/'cval' carry the (single) per-stage CONSTANT if any arg uses it. */
static int reduce_color(const PcTevState* t, const PcTevStage* st,
                        int src[3], int op[3], int* need_const, float cval[4]) {
    int a=st->cin[0], b=st->cin[1], c=st->cin[2], d=st->cin[3];
    int za=(a==GXZ_C), zb=(b==GXZ_C), zc=(c==GXZ_C), zd=(d==GXZ_C), c1=(c==GXO_C);
    int kc = st->kcsel;
    *need_const = 0;
    float cv[4];
    #define EMIT(slot, s) do{ int sc,o2; if(csrc((s),t,kc,&sc,&o2,cv)){ *need_const=1; memcpy(cval,cv,16);} src[slot]=sc; op[slot]=o2; }while(0)
    #define EMIT_INV(slot, s) do{ int sc,o2; if(csrc((s),t,kc,&sc,&o2,cv)){ *need_const=1; memcpy(cval,cv,16);} src[slot]=sc; op[slot]=GPU_TEVOP_RGB_ONE_MINUS_SRC_COLOR; }while(0)
    src[0]=src[1]=src[2]=GPU_PREVIOUS; op[0]=op[1]=op[2]=GPU_TEVOP_RGB_SRC_COLOR;

    if (za && zb && zc) { EMIT(0,d); return GPU_REPLACE; }          /* out = d */
    if (zd) {
        if (zc)      { EMIT(0,a); return GPU_REPLACE; }             /* lerp(a,b,0)=a */
        if (c1)      { EMIT(0,b); return GPU_REPLACE; }             /* lerp(a,b,1)=b */
        if (za)      { EMIT(0,b); EMIT(1,c); return GPU_MODULATE; } /* b*c */
        if (zb)      { EMIT(0,a); EMIT_INV(1,c); return GPU_MODULATE; } /* a*(1-c) */
        EMIT(0,b); EMIT(1,a); EMIT(2,c); return GPU_INTERPOLATE;    /* lerp(a,b,c) */
    }
    /* d != 0 */
    if (za && zb) { EMIT(0,d); return GPU_REPLACE; }
    if (za)      { EMIT(0,b); EMIT(1,c); EMIT(2,d);                 /* d + b*c */
                   return (st->cop==1) ? GPU_MODULATE : GPU_MULTIPLY_ADD; }
    if (zb)      { EMIT(0,a); EMIT_INV(1,c); EMIT(2,d);             /* d + a*(1-c) */
                   return (st->cop==1) ? GPU_MODULATE : GPU_MULTIPLY_ADD; }
    if (zc)      { if (st->cop==1){ EMIT(0,d); EMIT(1,a); return GPU_SUBTRACT; }
                   EMIT(0,a); EMIT(1,d); return GPU_ADD; }          /* d + a */
    if (c1)      { if (st->cop==1){ EMIT(0,d); EMIT(1,b); return GPU_SUBTRACT; }
                   EMIT(0,b); EMIT(1,d); return GPU_ADD; }          /* d + b */
    EMIT(0,b); EMIT(1,a); EMIT(2,c); return GPU_INTERPOLATE;        /* approx: drop d */
    #undef EMIT
    #undef EMIT_INV
}

/* Reduce GC stage alpha. Mirrors reduce_color with alpha sources. */
static int reduce_alpha(const PcTevState* t, const PcTevStage* st,
                        int src[3], int op[3], int* need_const, float cval[4]) {
    int a=st->ain[0], b=st->ain[1], c=st->ain[2], d=st->ain[3];
    int za=(a==GXZ_A), zb=(b==GXZ_A), zc=(c==GXZ_A), zd=(d==GXZ_A);
    int ka = st->kasel;
    *need_const = 0;
    float cv[4];
    #define EMITA(slot, s) do{ int sc,o2; if(asrc((s),t,ka,&sc,&o2,cv)){ *need_const=1; memcpy(cval,cv,16);} src[slot]=sc; op[slot]=o2; }while(0)
    src[0]=src[1]=src[2]=GPU_PREVIOUS; op[0]=op[1]=op[2]=GPU_TEVOP_A_SRC_ALPHA;

    if (za && zb && zc) { EMITA(0,d); return GPU_REPLACE; }
    if (zd) {
        if (zc) { EMITA(0,a); return GPU_REPLACE; }
        if (za) { EMITA(0,b); EMITA(1,c); return GPU_MODULATE; }
        EMITA(0,b); EMITA(1,a); EMITA(2,c); return GPU_INTERPOLATE;
    }
    if (za && zb) { EMITA(0,d); return GPU_REPLACE; }
    if (za) { EMITA(0,b); EMITA(1,c); EMITA(2,d); return (st->aop==1)?GPU_MODULATE:GPU_MULTIPLY_ADD; }
    if (zc) { if(st->aop==1){EMITA(0,d);EMITA(1,a);return GPU_SUBTRACT;} EMITA(0,a);EMITA(1,d);return GPU_ADD; }
    EMITA(0,b); EMITA(1,a); EMITA(2,c); return GPU_INTERPOLATE;
    #undef EMITA
}

static u32 pack_rgba(const float c[4]) {
    int r=(int)(c[0]*255+0.5f), g=(int)(c[1]*255+0.5f), b=(int)(c[2]*255+0.5f), a=(int)(c[3]*255+0.5f);
    if(r<0)r=0;if(r>255)r=255;if(g<0)g=0;if(g>255)g=255;if(b<0)b=0;if(b>255)b=255;if(a<0)a=0;if(a>255)a=255;
    return (u32)r | ((u32)g<<8) | ((u32)b<<16) | ((u32)a<<24);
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
        if (i >= nst) {
            /* Unused stage: pass the previous result through unchanged. */
            C3D_TexEnvSrc(env, C3D_Both, GPU_PREVIOUS, GPU_PREVIOUS, GPU_PREVIOUS);
            C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
            continue;
        }
        const PcTevStage* st = &tev->stage[i];
        int csr[3], cop[3], asr[3], aop[3], cneed=0, aneed=0;
        float ccol[4]={1,1,1,1}, acol[4]={0,0,0,0};
        int cfunc = reduce_color(tev, st, csr, cop, &cneed, ccol);
        int afunc = reduce_alpha(tev, st, asr, aop, &aneed, acol);
        C3D_TexEnvSrc(env, C3D_RGB,   csr[0], csr[1], csr[2]);
        C3D_TexEnvOpRgb(env, cop[0], cop[1], cop[2]);
        C3D_TexEnvFunc(env, C3D_RGB,   (GPU_COMBINEFUNC)cfunc);
        C3D_TexEnvSrc(env, C3D_Alpha, asr[0], asr[1], asr[2]);
        C3D_TexEnvOpAlpha(env, aop[0], aop[1], aop[2]);
        C3D_TexEnvFunc(env, C3D_Alpha, (GPU_COMBINEFUNC)afunc);
        C3D_TexEnvScale(env, C3D_RGB,   k_scale[st->cscale & 3]);
        C3D_TexEnvScale(env, C3D_Alpha, k_scale[st->ascale & 3]);
        /* One CONSTANT per stage: colour's wins, else alpha's. */
        if (cneed)      C3D_TexEnvColor(env, pack_rgba(ccol));
        else if (aneed) C3D_TexEnvColor(env, pack_rgba(acol));
    }
}

/* Draw captured GX geometry. 'm' is a row-major 4x4: clip = m * vec4(pos,1).
 * 'tex' (a C3D_Tex* handle) selects modulate(tex0 * vertex colour); NULL keeps
 * vertex colour only. Copies verts into the per-frame ring (bump-allocated) so
 * each draw keeps its own data alive until C3D_FrameEnd. */
void pc_plat_draw_verts(const PcPlatVtx* verts, int count, int prim,
                        const float* m, const void* tex) {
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

    /* Untextured draws bind a 1x1 white texture so any TEV stage sampling
     * GPU_TEXTURE0 reads white (tex*ras == ras); textured draws bind the real
     * texture. The TEV combiner itself is configured by pc_plat_set_tev. */
    const void* eff_tex = tex ? tex : NULL;
    int tex_change = (eff_tex != s_st_tex);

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
            if (eff_tex) {
                const PcTexEntry* e = (const PcTexEntry*)eff_tex;
                C3D_TexBind(0, (C3D_Tex*)&e->tex);
                C3D_FVUnifSet(GPU_VERTEX_SHADER, s_uLoc_uvscale, e->uvs, e->uvt, 1.0f, 1.0f);
            } else {
                C3D_TexBind(0, &s_white_tex);
                C3D_FVUnifSet(GPU_VERTEX_SHADER, s_uLoc_uvscale, 1.0f, 1.0f, 1.0f, 1.0f);
            }
            s_st_tex = eff_tex;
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

void* pc_plat_tex_find(uint32_t key, uint32_t hash) {
    for (int i = 0; i < s_texcache_n; i++)
        if (s_texcache[i].used && s_texcache[i].key == key && s_texcache[i].hash == hash)
            return &s_texcache[i];
    return NULL;
}

void* pc_plat_tex_find_ex(uint32_t key, uint32_t hash, int w, int h, uint32_t fmt,
                          int tlut_name, uint32_t tlut_key, uint32_t tlut_hash) {
    for (int i = 0; i < s_texcache_n; i++)
        if (s_texcache[i].used && s_texcache[i].key == key && s_texcache[i].hash == hash &&
            s_texcache[i].w == w && s_texcache[i].h == h && s_texcache[i].fmt == fmt &&
            s_texcache[i].tlut_name == tlut_name && s_texcache[i].tlut_key == tlut_key &&
            s_texcache[i].tlut_hash == tlut_hash)
            return &s_texcache[i];
    return NULL;
}

static int next_pow2(int x) { int p = 8; while (p < x) p <<= 1; return p; }

/* Linear RGBA8 (top-left origin, w x h) -> PICA 8x8-tiled, A,B,G,R byte order
 * (PICA stores RGBA8 as a little-endian u32, so bytes are A(LSB),B,G,R(MSB)).
 * V-flipped (PICA origin is bottom-left), placed at the bottom-left of a
 * pw x ph padded texture (padding zeroed). For pow2 source pw==w, ph==h. */
static void tile_rgba(const u8* lin, u8* out, int w, int h, int pw, int ph) {
    int tw = pw >> 3;
    memset(out, 0, (size_t)pw * ph * 4);
    for (int sy = 0; sy < h; sy++) {
        int py = h - 1 - sy;                  /* flip within image height */
        for (int sx = 0; sx < w; sx++) {
            int tx = sx >> 3, ty = py >> 3, ox = sx & 7, oy = py & 7;
            int in_tile = (ox & 1) | ((oy & 1) << 1) | ((ox & 2) << 1)
                        | ((oy & 2) << 2) | ((ox & 4) << 2) | ((oy & 4) << 3);
            const u8* s = lin + (sy * w + sx) * 4;   /* s = R,G,B,A */
            u8* d = out + ((ty * tw + tx) * 64 + in_tile) * 4;
            d[0] = s[3]; d[1] = s[2]; d[2] = s[1]; d[3] = s[0];   /* PICA order A,B,G,R (LE u32) */
        }
    }
}

void* pc_plat_tex_upload(uint32_t key, uint32_t hash, const unsigned char* rgba,
                         int w, int h, int wrap_s, int wrap_t, int filter) {
    return pc_plat_tex_upload_ex(key, hash, rgba, w, h, 0, 0, 0, 0, wrap_s, wrap_t, filter);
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
        e = &s_texcache[s_texcache_rr];
        s_texcache_rr = (s_texcache_rr + 1) % TEX_CACHE_N;
        if (e->used) C3D_TexDelete(&e->tex);
    }
    e->used = 0;

    int guard = 0;
    while (!C3D_TexInit(&e->tex, (u16)pw, (u16)ph, GPU_RGBA8)) {
        int victim = -1;
        for (int k = 0; k < s_texcache_n; k++) {
            int idx = (s_texcache_rr + k) % s_texcache_n;
            if (s_texcache[idx].used && &s_texcache[idx] != e) { victim = idx; break; }
        }
        if (victim < 0 || ++guard > TEX_CACHE_N) return NULL;
        C3D_TexDelete(&s_texcache[victim].tex);
        s_texcache[victim].used = 0;
        s_texcache_rr = (victim + 1) % s_texcache_n;
    }

    u8* tiled = (u8*)linearAlloc((size_t)pw * ph * 4);
    if (!tiled) { C3D_TexDelete(&e->tex); return NULL; }
    tile_rgba(rgba, tiled, w, h, pw, ph);
    C3D_TexUpload(&e->tex, tiled);
    linearFree(tiled);

    GPU_TEXTURE_FILTER_PARAM f = filter ? GPU_LINEAR : GPU_NEAREST;
    C3D_TexSetFilter(&e->tex, f, f);
    GPU_TEXTURE_WRAP_PARAM gs = (wrap_s == 0) ? GPU_CLAMP_TO_EDGE : (wrap_s == 2) ? GPU_MIRRORED_REPEAT : GPU_REPEAT;
    GPU_TEXTURE_WRAP_PARAM gt = (wrap_t == 0) ? GPU_CLAMP_TO_EDGE : (wrap_t == 2) ? GPU_MIRRORED_REPEAT : GPU_REPEAT;
    C3D_TexSetWrap(&e->tex, gs, gt);

    e->key = key; e->hash = hash; e->used = 1;
    e->w = w; e->h = h; e->fmt = fmt;
    e->tlut_name = tlut_name; e->tlut_key = tlut_key; e->tlut_hash = tlut_hash;
    e->uvs = (float)w / (float)pw;
    e->uvt = (float)h / (float)ph;

    s_st_projView_dirty = 1;
    s_st_tex = (const void*)-1;

    AC_LOG("upload frame=%d key=%x fmt=%u w=%d h=%d tlut=%d\n",
           s_log_frame, (unsigned)key, (unsigned)fmt, w, h, tlut_name);

    return e;
}

/* --- EFB capture (GXCopyTex -> submenu prerender backgrounds) --- */
#define EFB_CAPTURE_MAX 4
typedef struct { uint32_t dest_ptr; void* tex; } PcEfbCapture;
static PcEfbCapture s_efb_cap[EFB_CAPTURE_MAX];
static int s_efb_cap_n = 0;

void pc_plat_efb_capture_cleanup(void) {
    s_efb_cap_n = 0;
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
    if (!s_top || !dest) return;

    pc_plat_draw_flush();

    int fw = (int)s_top->frameBuf.width;
    int fh = (int)s_top->frameBuf.height;
    if (fw <= 0 || fh <= 0) return;

    size_t rgba_size = (size_t)fw * (size_t)fh * 4;
    u8* linear = (u8*)linearAlloc(rgba_size);
    if (!linear) return;

    u32 xfer = GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) |
               GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) |
               GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGBA8) |
               GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO);

    C3D_SyncDisplayTransfer((u32*)s_top->frameBuf.colorBuf, GX_BUFFER_DIM(fw, fh),
                            (u32*)linear, GX_BUFFER_DIM(fw, fh), xfer);
    gspWaitForPPF();

    AC_LOG("efb_capture: fw=%d fh=%d linear[0]=%02x%02x%02x%02x\n",
           fw, fh, linear[0], linear[1], linear[2], linear[3]);

    uint32_t key = (uint32_t)(uintptr_t)dest;
    uint32_t hash = 0;
    for (size_t i = 0; i < rgba_size; i += 512)
        hash = hash * 31u + linear[i];

    void* tex = pc_plat_tex_upload(key, hash, linear, fw, fh, 0, 0, 1);
    linearFree(linear);
    if (tex)
        efb_capture_store(key, tex);
}

/* Per-draw depth + cull state (set from the GX backend before each draw). */
void pc_plat_set_depth(int enable, int cmp, int write) {
    if (enable == s_st_dep_en && cmp == s_st_dep_cmp && write == s_st_dep_wr) return;
    pc_plat_draw_flush();
    s_st_dep_en = enable; s_st_dep_cmp = cmp; s_st_dep_wr = write;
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
    C3D_DepthTest(enable ? true : false, f[cmp & 7], write ? GPU_WRITE_ALL : GPU_WRITE_COLOR);
}

/* Blend: GX_BM_NONE -> opaque (replace), GX_BM_BLEND -> map the factors. */
void pc_plat_set_blend(int enable, int src, int dst) {
    if (enable == s_st_bl_en && src == s_st_bl_src && dst == s_st_bl_dst) return;
    pc_plat_draw_flush();
    s_st_bl_en = enable; s_st_bl_src = src; s_st_bl_dst = dst;
    static const GPU_BLENDFACTOR bf_src[8] = {
        GPU_ZERO, GPU_ONE, GPU_DST_COLOR, GPU_ONE_MINUS_DST_COLOR,
        GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_DST_ALPHA, GPU_ONE_MINUS_DST_ALPHA,
    };
    static const GPU_BLENDFACTOR bf_dst[8] = {
        GPU_ZERO, GPU_ONE, GPU_SRC_COLOR, GPU_ONE_MINUS_SRC_COLOR,
        GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_DST_ALPHA, GPU_ONE_MINUS_DST_ALPHA,
    };
    if (!enable) {
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
    } else {
        GPU_BLENDFACTOR s = bf_src[src & 7], d = bf_dst[dst & 7];
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, s, d, s, d);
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

    /* Each GC pixel (x,y) → 3DS pixel (xs, ys):
     *   xs = (480 - y) * 400 / 480   — y goes to x, flipped
     *   ys = x * 240 / 640            — x goes to y            */
#define MAP_X(y)  ((480 - (y)) * 400 / 480)
#define MAP_Y(x)  ((x) * 240 / 640)

    int x1 = MAP_X(b);   /* bottom edge  → smallest 3DS x */
    int y1 = MAP_Y(left); /* left edge    → smallest 3DS y */
    int x2 = MAP_X(top);  /* top edge     → largest 3DS x  */
    int y2 = MAP_Y(r);    /* right edge   → largest 3DS y  */

#undef MAP_X
#undef MAP_Y

    if (x1 < 0) x1 = 0; if (x1 > 400) x1 = 400;
    if (y1 < 0) y1 = 0; if (y1 > 240) y1 = 240;
    if (x2 < 0) x2 = 0; if (x2 > 400) x2 = 400;
    if (y2 < 0) y2 = 0; if (y2 > 240) y2 = 240;

    if (x1 == x2) x2 = x1 + 1;  /* PICA needs non-zero area */
    if (y1 == y2) y2 = y1 + 1;

    /* PICA scissor registers (packed Y:X, 12-bit coords). Layout:
     *   0x00420: corner 2 (bottom-right)
     *   0x00422: corner 1 (top-left)
     *   0x00424: mode (0=off, 1=on)                              */
    bool full = (x1 <= 0 && y1 <= 0 && x2 >= 399 && y2 >= 239);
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

void pc_plat_frame_begin(void) {
    s_vring_used = 0;
    g_perf_vring_overflow = 0;
    g_dbg_vcmin = 1.0f; g_dbg_vcmax = 0.0f; g_dbg_vc_n = 0;
    s_log_frame++;
    AC_LOG("--- FRAME %d START ---\n", s_log_frame);

    /* Invalidate the per-draw state cache: citro3d state is re-established each
     * frame, so the first draw must re-emit TEV/depth/cull/texture. */
    s_st_texmtx_dirty = 1;
    s_st_projView_dirty = 1;
    s_st_tex = (const void*)-1;
    s_st_dep_en = -1; s_st_dep_cmp = -1; s_st_dep_wr = -1;
    s_st_cull = -1;
    s_st_at_en = -1; s_st_at_cmp = -1; s_st_at_ref = -1;
    s_st_bl_en = -1; s_st_bl_src = -1; s_st_bl_dst = -1;
    s_batch_active = 0;

    C3D_FrameBegin(0);
    C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
    C3D_RenderTargetClear(s_top, C3D_CLEAR_ALL, s_clear, 0);
    C3D_FrameDrawOn(s_top);

    /* Bind the single per-frame vertex buffer once; draws index it via 'first'. */
    if (s_vring) {
        C3D_BufInfo* buf = C3D_GetBufInfo();
        BufInfo_Init(buf);
        BufInfo_Add(buf, s_vring, sizeof(PlatVtx), 4, 0x3210); /* attribs 0,1,2,3 */
    }
}

/* Block until the next vertical blank — one VI retrace at 60 Hz. */
void pc_plat_wait_vblank(void) {
    gspWaitForVBlank();
}

void pc_plat_frame_end(void) {
    pc_plat_draw_flush();   /* emit the final pending batch before presenting */
    C3D_FrameEnd(0);
    AC_LOG("--- FRAME %d END ---\n", s_log_frame);
}
