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
void pc_plat_frame_begin(void);    /* begin frame, bind+clear top target */
void pc_plat_frame_end(void);      /* present */
void pc_plat_set_clear_color(uint32_t rgba);
void pc_plat_draw_test(void);      /* hardcoded test triangle (bring-up) */

#ifdef __cplusplus
}
#endif

#endif /* PC_3DS_BACKEND_H */
