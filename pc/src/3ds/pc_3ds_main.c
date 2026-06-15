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

/* libctru's default main-thread stack is ~32 KB — far too small for AC's boot
 * (JSystem + emu64 + deep init chains overflow it, faulting in fopen's prologue
 * on an unmapped stack). Give it a generous 1 MB. */
unsigned int __stacksize__ = 1 * 1024 * 1024;

/* --- Game entry points (renamed via -Dmain=ac_entry / -Dmain=boot_main) --- */
extern void ac_entry(void);
extern int  boot_main(int argc, const char** argv);

/* --- Runtime init provided by the folded-in pc_*.c --- */
extern void OSInit(void);
extern int  pc_disc_init(void);
extern void pc_assets_init(void);

/* --- Platform globals/hooks normally in pc_main.c (excluded on 3DS) --- */
int g_pc_running = 1;

/* The game presents a frame through this; with GX stubbed it just clears and
 * flips so we can see the app is alive and advancing frames. */
void pc_platform_swap_buffers(void) {
    pc_plat_frame_begin();
    pc_plat_frame_end();
}

/* Pump input; START requests quit. */
int pc_platform_poll_events(void) {
    hidScanInput();
    if (hidKeysDown() & KEY_START)
        g_pc_running = 0;
    return g_pc_running;
}

int main(int argc, char** argv) {
    (void)argc; (void)argv;

    pc_plat_gfx_init();
    consoleInit(GFX_BOTTOM, NULL);
    setvbuf(stdout, NULL, _IONBF, 0);  /* unbuffered: every line shows immediately */

    printf("\x1b[2J");
    printf("Animal Crossing - 3DS boot\n");
    printf("---------------------------\n");
    printf("OSInit (arena)...\n");
    OSInit();
    printf("  linear free: %lu KiB\n", (unsigned long)(linearSpaceFree() / 1024));
    printf("pc_disc_init...\n");
    int disc = pc_disc_init();
    printf("  disc -> %d\n", disc);
    printf("pc_assets_init...\n");
    pc_assets_init();
    printf("ac_entry...\n");
    ac_entry();
    printf("boot_main (game init + loop)...\n");
    boot_main(0, NULL);

    printf("\nboot_main returned. Press START.\n");
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;
        gspWaitForVBlank();
    }

    pc_plat_gfx_shutdown();
    return 0;
}
