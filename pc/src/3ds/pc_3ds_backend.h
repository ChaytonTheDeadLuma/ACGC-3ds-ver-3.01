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

/* --- Timing (ARM11 system tick) --- */
uint64_t pc_plat_ticks(void);      /* monotonic tick counter            */
uint64_t pc_plat_tick_freq(void);  /* ticks per second (SYSCLOCK_ARM11) */
void     pc_plat_sleep_ms(int ms);

/* --- Large allocations (linear heap, for the 24 MB GC arena fallback) --- */
void*    pc_plat_linear_alloc(unsigned size);
void     pc_plat_linear_free(void* p);
unsigned pc_plat_linear_free_bytes(void);  /* free linear heap, bytes */

/* --- Graphics frame (citro3d) --- */
void pc_plat_gfx_init(void);
void pc_plat_gfx_shutdown(void);
void pc_plat_frame_begin(void);    /* begin frame, bind+clear top target, reset vtx ring */
void pc_plat_frame_end(void);      /* present */
void pc_plat_set_clear_color(uint32_t rgba);
void pc_plat_draw_test(void);      /* hardcoded test triangle (bring-up) */

/* --- Captured GX geometry --- */
/* Vertex layout the Picasso shader expects (v0=pos, v1=color, v2=texcoord).
 * Plain floats only — shared between the decomp-side GX backend and the
 * citro3d platform layer without leaking libctru/citro3d types. */
typedef struct {
    float pos[3];
    float color[4];
    float uv[2];
} PcPlatVtx;

/* Primitive kinds the platform draw understands (mapped to PICA primitives). */
enum {
    PC_PRIM_TRIANGLES = 0,
    PC_PRIM_TRISTRIP  = 1,
    PC_PRIM_TRIFAN    = 2,
};

/* Draw captured geometry into the open frame. 'mtx16' is a row-major 4x4
 * transform applied as clip = mtx * vec4(pos, 1). Must be called between
 * pc_plat_frame_begin/end. Verts are copied into a per-frame ring buffer. */
void pc_plat_draw_verts(const PcPlatVtx* verts, int count, int prim, const float* mtx16);

#ifdef __cplusplus
}
#endif

#endif /* PC_3DS_BACKEND_H */
