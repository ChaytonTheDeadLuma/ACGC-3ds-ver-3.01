/* pc_3ds_platform.c - the one 3DS TU that talks to libctru/citro3d directly.
 * Exposes collision-free wrappers (pc_3ds_backend.h) so the rest of the port
 * never pulls libctru symbols into translation units that also see the decomp. */
#include <3ds.h>
#include <citro3d.h>
#include <string.h>
#include "pc_3ds_backend.h"
#include "vshader_shbin.h"   /* generated: vshader_shbin[] + vshader_shbin_size */

/* Profiling counters defined in pc_3ds_gx.c. */
extern uint64_t g_perf_draw_ticks, g_perf_fb_ticks, g_perf_fe_ticks;
extern int      g_perf_draw_calls;

/* GX lighting state (populated by pc_3ds_gx.c, consumed by pc_plat_apply_gx_lights). */
GxLightState g_gx_light = {0};

/* PICA hardware lighting environment + lights. */
static C3D_LightEnv s_lightEnv;
static C3D_Light    s_lights[8];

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
    GxLightState* gl = &g_gx_light;

    /* Dirty-track: lighting state persists in C3D across draws/frames, so only
     * reconfigure (and break the draw batch) when it actually changes. */
    static GxLightState s_applied;
    static int s_applied_valid = 0;
    if (s_applied_valid && memcmp(&s_applied, gl, sizeof(GxLightState)) == 0)
        return;
    pc_plat_draw_flush();
    s_applied = *gl;
    s_applied_valid = 1;

    if (!gl->enabled || gl->num_chans == 0) {
        for (int i = 0; i < 8; i++)
            C3D_LightEnable(&s_lights[i], false);
        return;
    }

    /* Scene ambient = GX channel ambient colour register */
    C3D_LightEnvAmbient(&s_lightEnv, gl->amb_color[0], gl->amb_color[1], gl->amb_color[2]);

    /* Material: when mat_src=REG (0), set diffuse from the register mat_color.
     * When mat_src=VTX (1), use identity diffuse so the vertex shader's colour
     * output (outclr = vertex attribute colour) acts as the material modulator. */
    C3D_Material mtl;
    memset(&mtl, 0, sizeof(mtl));
    mtl.ambient[0] = mtl.ambient[1] = mtl.ambient[2] = 1.0f;
    if (gl->mat_src == 0) {
        mtl.diffuse[0] = gl->mat_color[0];
        mtl.diffuse[1] = gl->mat_color[1];
        mtl.diffuse[2] = gl->mat_color[2];
    } else {
        mtl.diffuse[0] = mtl.diffuse[1] = mtl.diffuse[2] = 1.0f;
    }
    C3D_LightEnvMaterial(&s_lightEnv, &mtl);

    /* Configure each light.  attn_fn==2 → positional, else directional. */
    int active = gl->light_mask;
    for (int i = 0; i < 8; i++) {
        if (!(active & (1 << i))) {
            C3D_LightEnable(&s_lights[i], false);
            continue;
        }
        C3D_LightEnable(&s_lights[i], true);
        C3D_LightAmbient(&s_lights[i], 0, 0, 0);
        C3D_LightDiffuse(&s_lights[i], gl->light_col[i][0], gl->light_col[i][1], gl->light_col[i][2]);
        C3D_LightSpecular0(&s_lights[i], 0, 0, 0);
        C3D_LightSpecular1(&s_lights[i], 0, 0, 0);

        C3D_FVec pos;
        if (gl->attn_fn == 2) {
            pos = FVec4_New(gl->light_pos[i][0], gl->light_pos[i][1], gl->light_pos[i][2], 1.0f);
        } else {
            pos = FVec4_New(gl->light_dir[i][0], gl->light_dir[i][1], gl->light_dir[i][2], 0.0f);
        }
        C3D_LightPosition(&s_lights[i], &pos);
    }
}

/* Per-frame streaming vertex ring for captured GX geometry. citro3d defers
 * all draws to C3D_FrameEnd, so each draw within a frame needs its own region;
 * the ring bump-allocates per draw and resets at frame_begin. Lives in linear
 * (GPU-visible) memory. Layout matches PcPlatVtx == PlatVtx (9 floats). */
#define VTX_RING_CAP 65536          /* verts/frame; ~2.3 MB at 36 B/vert */
static PlatVtx* s_vring = NULL;
static int      s_vring_used = 0;
int g_perf_vring_overflow = 0;

/* Per-draw state cache — only re-emit GPU commands when state actually changes,
 * to keep libctru's command buffer from overflowing on draw-heavy scenes.
 * Reset each frame_begin since citro3d state is re-established per frame. */
static const void* s_st_tex      = NULL;
static int         s_st_combine  = -1;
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
typedef struct { uint32_t key, hash; C3D_Tex tex; float uvs, uvt; int used; } PcTexEntry;

void pc_plat_gfx_init(void) {
    gfxInitDefault();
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

    /* TEV stage 0: use the fragment primary color (which is the lit vertex
     * color from the PICA hardware lighting unit when enabled, or just the
     * shader output color when lighting is disabled). */
    C3D_TexEnv* env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    C3D_TexEnvSrc(env, C3D_Both, GPU_FRAGMENT_PRIMARY_COLOR, 0, 0);
    C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);

    /* Initialise PICA hardware lighting environment (disabled by default —
     * lights are configured and enabled in pc_plat_apply_gx_lights).
     * Configure the normal source permutation: vertex cache slot 1 (the second
     * attribute loaded by AttrInfo_AddLoader, which is register v3 = normal). */
    C3D_LightEnvInit(&s_lightEnv);
    s_lightEnv.flags |= C3DF_LightEnv_Dirty;
    s_lightEnv.conf.permutation = GPU_LIGHTPERM(0, 1) | GPU_LIGHTPERM(1, 2);
    C3D_LightEnvBind(&s_lightEnv);
    {
        C3D_Material mtl;
        memset(&mtl, 0, sizeof(mtl));
        mtl.ambient[0] = mtl.ambient[1] = mtl.ambient[2] = 1.0f;
        mtl.diffuse[0] = mtl.diffuse[1] = mtl.diffuse[2] = 1.0f;
        C3D_LightEnvMaterial(&s_lightEnv, &mtl);
    }
    C3D_LightEnvAmbient(&s_lightEnv, 0.0f, 0.0f, 0.0f);
    for (int i = 0; i < 8; i++)
        C3D_LightInit(&s_lights[i], &s_lightEnv);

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

/* Draw captured GX geometry. 'm' is a row-major 4x4: clip = m * vec4(pos,1).
 * 'tex' (a C3D_Tex* handle) selects modulate(tex0 * vertex colour); NULL keeps
 * vertex colour only. Copies verts into the per-frame ring (bump-allocated) so
 * each draw keeps its own data alive until C3D_FrameEnd. */
void pc_plat_draw_verts(const PcPlatVtx* verts, int count, int prim,
                        const float* m, const void* tex, int combine) {
    if (count <= 0 || !s_vring) return;
    uint64_t _t0 = pc_plat_ticks();
    if (s_vring_used + count > VTX_RING_CAP) { g_perf_vring_overflow += count; return; }

    /* No texture bound -> fall back to vertex colour regardless of the combine. */
    if (!tex && combine != PC_CB_REPLACE_COLOR) combine = PC_CB_REPLACE_COLOR;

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
    int mtx_change     = s_st_projView_dirty || memcmp(&s_st_projView_mtx, &mtx, sizeof(mtx)) != 0;
    int combine_change = (combine != s_st_combine);
    int tex_change     = (tex && tex != s_st_tex);

    GPU_Primitive_t gp = GPU_TRIANGLES;
    if (prim == PC_PRIM_TRISTRIP)     gp = GPU_TRIANGLE_STRIP;
    else if (prim == PC_PRIM_TRIFAN)  gp = GPU_TRIANGLE_FAN;

    /* Any GPU state change flushes the pending batch first (so it draws with the
     * prior state), then applies the change. */
    if (mtx_change || combine_change || tex_change) {
        pc_plat_draw_flush();
        if (mtx_change) {
            s_st_projView_mtx = mtx; s_st_projView_dirty = 0;
            C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, s_uLoc_projView, &mtx);
        }
        if (combine_change) {
            C3D_TexEnv* env = C3D_GetTexEnv(0);
            C3D_TexEnvInit(env);
            if (combine == PC_CB_REPLACE_TEX) {
                C3D_TexEnvSrc(env, C3D_Both, GPU_TEXTURE0, GPU_TEXTURE0, GPU_TEXTURE0);
                C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
            } else if (combine == PC_CB_REPLACE_COLOR) {
                C3D_TexEnvSrc(env, C3D_Both, GPU_FRAGMENT_PRIMARY_COLOR, GPU_FRAGMENT_PRIMARY_COLOR, GPU_FRAGMENT_PRIMARY_COLOR);
                C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
            } else { /* PC_CB_MODULATE */
                C3D_TexEnvSrc(env, C3D_Both, GPU_TEXTURE0, GPU_FRAGMENT_PRIMARY_COLOR, GPU_FRAGMENT_PRIMARY_COLOR);
                C3D_TexEnvFunc(env, C3D_Both, GPU_MODULATE);
            }
            s_st_combine = combine;
        }
        if (tex_change) {
            const PcTexEntry* e = (const PcTexEntry*)tex;
            C3D_TexBind(0, (C3D_Tex*)&e->tex);
            C3D_FVUnifSet(GPU_VERTEX_SHADER, s_uLoc_uvscale, e->uvs, e->uvt, 1.0f, 1.0f);
            s_st_tex = tex;
        }
    }

    /* Merge contiguous same-state GX_TRIANGLES batches into one draw. */
    if (s_batch_active && gp == s_batch_gp && gp == GPU_TRIANGLES) {
        s_batch_count += count;
    } else {
        pc_plat_draw_flush();
        s_batch_first = first; s_batch_count = count; s_batch_gp = gp; s_batch_active = 1;
    }

    s_vring_used += count;
    g_perf_draw_ticks += pc_plat_ticks() - _t0;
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
    if (w < 1 || h < 1 || w > 1024 || h > 1024) return NULL;

    /* Pad non-power-of-two (and <8) dims up to the next pow2 for PICA. */
    int pw = next_pow2(w), ph = next_pow2(h);
    if (pw > 1024 || ph > 1024) return NULL;

    /* Pick a cache slot (grow, then round-robin evict). */
    PcTexEntry* e;
    if (s_texcache_n < TEX_CACHE_N) {
        e = &s_texcache[s_texcache_n++];
    } else {
        e = &s_texcache[s_texcache_rr];
        s_texcache_rr = (s_texcache_rr + 1) % TEX_CACHE_N;
        if (e->used) C3D_TexDelete(&e->tex);
    }
    e->used = 0;

    /* Allocate the texture (linear). On OOM, evict the oldest cached texture and
     * retry so the current working set always fits whatever linear is free. */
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
        s_texcache_rr = (victim + 1) % TEX_CACHE_N;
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
    e->uvs = (float)w / (float)pw;
    e->uvt = (float)h / (float)ph;
    return e;   /* handle is the entry (C3D_Tex + uv scale) */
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
    static const GPU_BLENDFACTOR bf[8] = {
        GPU_ZERO, GPU_ONE, GPU_SRC_COLOR, GPU_ONE_MINUS_SRC_COLOR,
        GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_DST_ALPHA, GPU_ONE_MINUS_DST_ALPHA,
    };
    if (!enable) {
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
    } else {
        GPU_BLENDFACTOR s = bf[src & 7], d = bf[dst & 7];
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

void pc_plat_set_clear_color(uint32_t rgba) { s_clear = rgba; }

void pc_plat_frame_begin(void) {
    s_vring_used = 0;
    g_perf_vring_overflow = 0;

    /* Invalidate the per-draw state cache: citro3d state is re-established each
     * frame, so the first draw must re-emit TEV/depth/cull/texture. */
    s_st_texmtx_dirty = 1;
    s_st_projView_dirty = 1;
    s_st_tex = NULL; s_st_combine = -1;
    s_st_dep_en = -1; s_st_dep_cmp = -1; s_st_dep_wr = -1;
    s_st_cull = -1;
    s_st_at_en = -1; s_st_at_cmp = -1; s_st_at_ref = -1;
    s_st_bl_en = -1; s_st_bl_src = -1; s_st_bl_dst = -1;
    s_batch_active = 0;

    uint64_t _t0 = pc_plat_ticks();
    C3D_FrameBegin(0);
    g_perf_fb_ticks += pc_plat_ticks() - _t0;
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
    uint64_t _t0 = pc_plat_ticks();
    C3D_FrameEnd(0);
    g_perf_fe_ticks += pc_plat_ticks() - _t0;
}
