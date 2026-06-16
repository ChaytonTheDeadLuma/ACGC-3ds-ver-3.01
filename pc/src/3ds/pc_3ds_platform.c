/* pc_3ds_platform.c - the one 3DS TU that talks to libctru/citro3d directly.
 * Exposes collision-free wrappers (pc_3ds_backend.h) so the rest of the port
 * never pulls libctru symbols into translation units that also see the decomp. */
#include <3ds.h>
#include <citro3d.h>
#include <string.h>
#include "pc_3ds_backend.h"
#include "vshader_shbin.h"   /* generated: vshader_shbin[] + vshader_shbin_size */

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

/* --- Shader / vertex pipeline --- */
static DVLB_s*        s_vshader_dvlb = NULL;
static shaderProgram_s s_program;
static int            s_uLoc_projView = -1;

/* Vertex layout the Picasso shader expects (v0=pos, v1=color, v2=texcoord). */
typedef struct { float x, y, z; float r, g, b, a; float u, v; } PlatVtx;

/* Hardcoded test triangle (clip space, identity transform). */
static const PlatVtx s_tri[3] = {
    { -0.5f, -0.5f, 0.0f,  1.f, 0.f, 0.f, 1.f,  0.f, 0.f },
    {  0.5f, -0.5f, 0.0f,  0.f, 1.f, 0.f, 1.f,  1.f, 0.f },
    {  0.0f,  0.5f, 0.0f,  0.f, 0.f, 1.f, 1.f,  0.5f, 1.f },
};
static PlatVtx* s_vbo = NULL;

/* Per-frame streaming vertex ring for captured GX geometry. citro3d defers
 * all draws to C3D_FrameEnd, so each draw within a frame needs its own region;
 * the ring bump-allocates per draw and resets at frame_begin. Lives in linear
 * (GPU-visible) memory. Layout matches PcPlatVtx == PlatVtx (9 floats). */
#define VTX_RING_CAP 98304          /* verts/frame; ~3.5 MB at 36 B/vert */
static PlatVtx* s_vring = NULL;
static int      s_vring_used = 0;
static int      s_vring_overflow = 0;

void pc_plat_gfx_init(void) {
    gfxInitDefault();
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    s_top = C3D_RenderTargetCreate(TOP_H, TOP_W, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
    C3D_RenderTargetSetOutput(s_top, GFX_TOP, GFX_LEFT, DISPLAY_TRANSFER_FLAGS);

    /* Shader program */
    s_vshader_dvlb = DVLB_ParseFile((u32*)vshader_shbin, vshader_shbin_size);
    shaderProgramInit(&s_program);
    shaderProgramSetVsh(&s_program, &s_vshader_dvlb->DVLE[0]);
    C3D_BindProgram(&s_program);
    s_uLoc_projView = shaderInstanceGetUniformLocation(s_program.vertexShader, "projView");

    /* Attribute layout: v0 pos(3f), v1 color(4f), v2 texcoord(2f) */
    C3D_AttrInfo* attr = C3D_GetAttrInfo();
    AttrInfo_Init(attr);
    AttrInfo_AddLoader(attr, 0, GPU_FLOAT, 3);
    AttrInfo_AddLoader(attr, 1, GPU_FLOAT, 4);
    AttrInfo_AddLoader(attr, 2, GPU_FLOAT, 2);

    /* TEV stage 0: output the interpolated vertex (primary) color. */
    C3D_TexEnv* env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    C3D_TexEnvSrc(env, C3D_Both, GPU_PRIMARY_COLOR, 0, 0);
    C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);

    /* Bring-up: no culling, no depth test — render whatever we submit. */
    C3D_CullFace(GPU_CULL_NONE);
    C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_ALL);

    /* Upload the test triangle into a linear VBO once. */
    s_vbo = (PlatVtx*)linearAlloc(sizeof(s_tri));
    memcpy(s_vbo, s_tri, sizeof(s_tri));

    /* Streaming ring for captured GX geometry. */
    s_vring = (PlatVtx*)linearAlloc(VTX_RING_CAP * sizeof(PlatVtx));
}

void pc_plat_gfx_shutdown(void) {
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
    BufInfo_Add(buf, s_vbo, sizeof(PlatVtx), 3, 0x210); /* attribs 0,1,2 */

    C3D_DrawArrays(GPU_TRIANGLES, 0, 3);
}

/* Draw captured GX geometry. 'm' is a row-major 4x4: clip = m * vec4(pos,1).
 * Copies verts into the per-frame ring (bump-allocated) so each draw keeps its
 * own data alive until C3D_FrameEnd. */
void pc_plat_draw_verts(const PcPlatVtx* verts, int count, int prim, const float* m) {
    if (count <= 0 || !s_vring) return;
    if (s_vring_used + count > VTX_RING_CAP) { s_vring_overflow += count; return; }

    PlatVtx* dst = s_vring + s_vring_used;
    memcpy(dst, verts, (size_t)count * sizeof(PlatVtx));

    /* Row-major 4x4 -> C3D_Mtx rows (shader dp4's each row against vec4(pos,1)). */
    C3D_Mtx mtx;
    mtx.r[0] = FVec4_New(m[0],  m[1],  m[2],  m[3]);
    mtx.r[1] = FVec4_New(m[4],  m[5],  m[6],  m[7]);
    mtx.r[2] = FVec4_New(m[8],  m[9],  m[10], m[11]);
    mtx.r[3] = FVec4_New(m[12], m[13], m[14], m[15]);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, s_uLoc_projView, &mtx);

    C3D_BufInfo* buf = C3D_GetBufInfo();
    BufInfo_Init(buf);
    BufInfo_Add(buf, dst, sizeof(PlatVtx), 3, 0x210); /* attribs 0,1,2 */

    GPU_Primitive_t gp = GPU_TRIANGLES;
    if (prim == PC_PRIM_TRISTRIP)     gp = GPU_TRIANGLE_STRIP;
    else if (prim == PC_PRIM_TRIFAN)  gp = GPU_TRIANGLE_FAN;
    C3D_DrawArrays(gp, 0, count);

    s_vring_used += count;
}

void pc_plat_set_clear_color(uint32_t rgba) { s_clear = rgba; }

void pc_plat_frame_begin(void) {
    s_vring_used = 0;
    s_vring_overflow = 0;
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    C3D_RenderTargetClear(s_top, C3D_CLEAR_ALL, s_clear, 0);
    C3D_FrameDrawOn(s_top);
}

void pc_plat_frame_end(void) {
    C3D_FrameEnd(0);
}
