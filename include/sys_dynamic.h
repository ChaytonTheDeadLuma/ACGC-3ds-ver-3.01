#ifndef SYS_DYNAMIC_H
#define SYS_DYNAMIC_H

#include "types.h"
#include "PR/mbi.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SYSDYNAMIC_START_MAGIC 0x1234
#define SYSDYNAMIC_END_MAGIC 0x5678

/*
#define SHADOW_SIZE 512
#define LIGHT_SIZE 256
#define LINE_XLU_SIZE 9952
#define OVERLAY_SIZE 2048
#define LINE_OPA_SIZE 1024
#define WORK_SIZE 128
#define UNK_BUF0_SIZE 32
#define POLY_OPA_SIZE 1792
#define POLY_XLU_SIZE 512
#define FONT_SIZE 256
*/

#define POLY_OPA_SIZE 9952
#define POLY_XLU_SIZE 2048
#define OVERLAY_SIZE 1024
#define WORK_SIZE 128
#define UNK_BUF0_SIZE 32
#define FONT_SIZE 1792
#define SHADOW_SIZE 512
#define LIGHT_SIZE 256
/* BG light display-list buffers (Gfx_list10/11, written by LightsN_disp_BG).
 * GC originals were 512/256, sized for the 4:3 cull frustum. The PC port's
 * widescreen cull-widening (PC_ENHANCEMENTS) passes more actors through the
 * frustum, so a dense scene emits more BG light commands than 512/256 hold;
 * the overrun walks past sys_dynamic (new1 is the last buffer) into the .bss
 * globals (ZeroVec, Matrix_now) and faults. Enlarged to cover the 200-actor
 * cap (mAc_MAX_ACTORS) with headroom. (Original GC sizes: 512 / 256.) */
#define NEW0_SIZE 2048
#define NEW1_SIZE 2048

typedef struct dynamic_s {
    u16 start_magic;
    
    Gfx poly_opa[POLY_OPA_SIZE];
    Gfx poly_xlu[POLY_XLU_SIZE];
    Gfx overlay[OVERLAY_SIZE];
    Gfx work[WORK_SIZE];
    Gfx unused[UNK_BUF0_SIZE];
    Gfx font[FONT_SIZE];
    Gfx shadow[SHADOW_SIZE];
    Gfx light[LIGHT_SIZE];
    Gfx new0[NEW0_SIZE];
    Gfx new1[NEW1_SIZE];

    u16 end_magic;
} dynamic_t;

extern dynamic_t sys_dynamic;

#define SYSDYNAMIC_OPEN() \
do { \
  dynamic_t* __dyn = &sys_dynamic;\
while (0)

#define SYSDYNAMIC_CLOSE() \
  (void)__dyn; \
} while (0)

#define SYSDYNAMIC_CHECK_START() (__dyn->start_magic == SYSDYNAMIC_START_MAGIC)
#define SYSDYNAMIC_CHECK_END() (__dyn->end_magic == SYSDYNAMIC_END_MAGIC)

#ifdef __cplusplus
};
#endif

#endif
