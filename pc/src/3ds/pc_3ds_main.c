/* pc_3ds_main.c - Nintendo 3DS backend entry point (libctru + citro3d).
 *
 * Bring-up (3ds/PORTING.md task 1): drives the game's real boot sequence
 * (OSInit -> disc/assets -> ac_entry -> boot_main) instead of the old smoke
 * test. Rendering (GX) is still stubbed, so expect it to run game init and
 * print diagnostics to the bottom-screen console, getting as far as the
 * stubs allow. Only this TU + pc_3ds_platform.c may touch libctru.
 */
#include <3ds.h>
#include "pc_3ds_backend.h"
#include <stdio.h>
#include <string.h>

/* libctru's default main-thread stack is ~32 KB — far too small for AC's boot
 * (JSystem + emu64 + deep init chains overflow it, faulting in fopen's prologue
 * on an unmapped stack). Give it a generous 1 MB. */
unsigned int __stacksize__ = 1 * 1024 * 1024;

/* --- Panic visibility -----------------------------------------------------
 * The game's svcBreak(PANIC) comes from abort()/assert(), whose messages
 * normally vanish (stderr is unconnected on 3DS). Route them through
 * svcOutputDebugString so they land in Azahar's log (azahar_log.txt), then
 * still break so behaviour is unchanged. addr2line the [abort] address against
 * the ELF to find a raw abort()'s caller. */
static void dbg_emit(const char* s) {
    /* Capture three ways: console (visible/frozen on break), Azahar debug log,
     * and a file on the virtual SD card (deterministic, host-readable at
     * ~/.local/share/azahar-emu/sdmc/ac_panic.txt). */
    fputs(s, stdout);
    fflush(stdout);
    svcOutputDebugString(s, strlen(s));
    FILE* f = fopen("sdmc:/ac_panic.txt", "a");
    if (f) { fputs(s, f); fflush(f); fclose(f); }
}

void __assert_func(const char* file, int line, const char* func, const char* expr) {
    char b[256];
    snprintf(b, sizeof(b), "\n*** [ASSERT] %s:%d %s: (%s) ***\n",
             file ? file : "?", line, func ? func : "?", expr ? expr : "?");
    dbg_emit(b);
    svcBreak(USERBREAK_PANIC);
    for (;;) {}
}

void abort(void) {
    char b[80];
    snprintf(b, sizeof(b), "\n*** [abort] caller=%p ***\n", __builtin_return_address(0));
    dbg_emit(b);
    svcBreak(USERBREAK_PANIC);
    for (;;) {}
}

/* --- ARM11 fault handler -------------------------------------------------
 * Catch CPU exceptions (data/prefetch abort, undefined instr, VFP) and dump
 * the fault address + full register set to sdmc:/ac_panic.txt so a hardware
 * ARM11 crash becomes host-readable (addr2line the pc/lr against the .elf).
 * Then chain to libctru's default handler so the normal crash screen still
 * shows. Uses a dedicated stack so a stack-overflow fault can still be caught. */
static u8 s_exc_stack[0x1000] __attribute__((aligned(8)));
static ERRF_ExceptionData s_exc_data;

static void exc_handler(ERRF_ExceptionInfo* e, CpuRegisters* r) {
    static const char* kind[] = { "PREFETCH_ABORT", "DATA_ABORT", "UNDEFINED", "VFP" };
    char b[640];
    int n = snprintf(b, sizeof(b),
        "\n*** ARM11 EXCEPTION: %s  far=%08lX fsr=%08lX\n"
        "pc=%08lX lr=%08lX sp=%08lX cpsr=%08lX\n"
        "r0=%08lX r1=%08lX r2=%08lX r3=%08lX r4=%08lX r5=%08lX r6=%08lX\n"
        "r7=%08lX r8=%08lX r9=%08lX r10=%08lX r11=%08lX r12=%08lX\n",
        (e->type <= 3) ? kind[e->type] : "?", (unsigned long)e->far, (unsigned long)e->fsr,
        (unsigned long)r->pc, (unsigned long)r->lr, (unsigned long)r->sp, (unsigned long)r->cpsr,
        (unsigned long)r->r[0],(unsigned long)r->r[1],(unsigned long)r->r[2],(unsigned long)r->r[3],
        (unsigned long)r->r[4],(unsigned long)r->r[5],(unsigned long)r->r[6],(unsigned long)r->r[7],
        (unsigned long)r->r[8],(unsigned long)r->r[9],(unsigned long)r->r[10],(unsigned long)r->r[11],
        (unsigned long)r->r[12]);
    svcOutputDebugString(b, n);
    FILE* f = fopen("sdmc:/ac_panic.txt", "a");
    if (f) { fwrite(b, 1, n, f); fflush(f); fclose(f); }
    ERRF_ExceptionHandler(e, r);   /* noreturn: shows the standard crash screen */
}

/* --- Game entry points (renamed via -Dmain=ac_entry / -Dmain=boot_main) --- */
extern void ac_entry(void);
extern int  boot_main(int argc, const char** argv);

/* --- Runtime init provided by the folded-in pc_*.c --- */
extern void OSInit(void);
extern int  pc_disc_init(void);
extern void pc_assets_init(void);

/* --- Platform globals/hooks normally in pc_main.c (excluded on 3DS) --- */
int g_pc_running = 1;

/* HID state captured by pc_platform_poll_events for pc_3ds_pad.c
 * (uint32_t/int16_t avoid colliding with dolphin typedefs in other TUs). */
uint32_t g_hid_keys_held = 0;
int16_t  g_hid_circle_x  = 0;
int16_t  g_hid_circle_y  = 0;
int16_t  g_hid_cstick_x  = 0;
int16_t  g_hid_cstick_y  = 0;

/* The game presents a frame through this; with GX stubbed it just clears and
 * flips so we can see the app is alive and advancing frames. */
void pc_platform_swap_buffers(void) {
    pc_plat_frame_begin();
    pc_plat_frame_end();
}

/* Pump input; B+X+START combo requests quit (matching GC debug mode).
 * ZL+ZR (New 3DS) or L+R+SELECT toggles which screen the game renders on. */
static int s_use_bottom_screen = 0;

int pc_platform_poll_events(void) {
    hidScanInput();
    g_hid_keys_held = hidKeysHeld();

    circlePosition cp;
    hidCircleRead(&cp);
    g_hid_circle_x = cp.dx;
    g_hid_circle_y = cp.dy;

    /* C-stick read requires IR service init; skip for now (always 0). */

    uint32_t held   = hidKeysHeld();
    uint32_t pressed = hidKeysDown();
    if ((held & KEY_B) && (held & KEY_X) && (held & KEY_START))
        g_pc_running = 0;

    /* Screen switch: ZL+ZR (New 3DS) or L+R+SELECT (any 3DS). */
    if (((pressed & KEY_ZL) && (pressed & KEY_ZR)) ||
        ((held & KEY_L) && (held & KEY_R) && (pressed & KEY_SELECT))) {
        s_use_bottom_screen = !s_use_bottom_screen;
        pc_plat_set_screen(s_use_bottom_screen);
    }
    return g_pc_running;
}

int main(int argc, char** argv) {
    (void)argc; (void)argv;

    /* New 3DS: run at 804 MHz + enable the L2 cache (no-op on Old 3DS).
     * Without this the New 3DS runs at the Old 3DS 268 MHz clock (~3x slower). */
    osSetSpeedupEnable(true);

    /* Install the ARM11 fault handler before anything can crash. */
    threadOnException(exc_handler, s_exc_stack + sizeof(s_exc_stack), &s_exc_data);

    pc_plat_gfx_init();
    extern void pc_3ds_ovl_demo_init(void);
    pc_3ds_ovl_demo_init();
#ifndef PC_3DS_NO_DEBUG_TEXT
    consoleInit(GFX_BOTTOM, NULL);
    setvbuf(stdout, NULL, _IONBF, 0);  /* unbuffered: every line shows immediately */

    printf("\x1b[2J");
    printf("Animal Crossing - 3DS boot\n");
    printf("---------------------------\n");
    printf("OSInit (arena)...\n");
#endif
    OSInit();
    #ifndef PC_3DS_NO_DEBUG_TEXT
    printf("  linear free: %lu KiB\n", (unsigned long)(linearSpaceFree() / 1024));
    printf("pc_disc_init...\n");
#endif
    int disc = pc_disc_init();
#ifndef PC_3DS_NO_DEBUG_TEXT
    printf("  disc -> %d\n", disc);
    printf("pc_settings_load...\n");
#endif
    extern void pc_settings_load(void);
    pc_settings_load();
#ifndef PC_3DS_NO_DEBUG_TEXT
    printf("pc_assets_init...\n");
#endif
    pc_assets_init();
#ifndef PC_3DS_NO_DEBUG_TEXT
    printf("ac_entry...\n");
#endif
    ac_entry();
#ifndef PC_3DS_NO_DEBUG_TEXT
    printf("boot_main (game init + loop)...\n");
#endif
    boot_main(0, NULL);

    #ifndef PC_3DS_NO_DEBUG_TEXT
    printf("\nboot_main returned. Press START.\n");
#endif
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;
        gspWaitForVBlank();
    }

    pc_plat_gfx_shutdown();
    return 0;
}
