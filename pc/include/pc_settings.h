#ifndef PC_SETTINGS_H
#define PC_SETTINGS_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int window_width;
    int window_height;
    int fullscreen;       /* 0=windowed, 1=fullscreen, 2=borderless */
    int vsync;            /* 0=off, 1=on */
    int max_fps;          /* 0=unlimited, otherwise frame limiter target */
    int msaa;             /* 0=off, 2/4/8=samples */
    int preload_textures; /* 0=off (load on demand), 1=on (load all at startup), 2=on + cache file */
    int frameskip;        /* legacy: mapped to fps_target on load */
    int verbose;          /* 0=off, 1=on */
    int show_fps;         /* 0=off, 1=on */
    int master_volume;    /* 0-100 */
    int bgm_volume;       /* 0-100 */
    int sfx_volume;       /* 0-100 */
    int voice_volume;     /* 0-100 */
    int zoom_enabled;     /* 0=off, 1=on */
    int fps_target;       /* 0=60fps, 1=50fps, 2=40fps, 3=30fps, 4=20fps, 5=unlimited, 6=auto */
    int render_scale;     /* render resolution %: 100, 75, 50, 25 */
    int window_size;      /* 0=320x240, 1=480x360, 2=640x480, 3=960x720, 4=1280x960, 5=custom */
    int scale_mode;       /* 0=stretch, 1=center (letterbox) */
    int acre_render;      /* 0=full 3x3 (9 acres), 1=center+NSEW (5), 2=current acre only (1) */
    int disable_resetti;  /* 0=normal (Resetti appears on reset), 1=disable reset penalty */
    int nes_aspect;       /* NES emulator aspect: 0=fullscreen stretch, 1=4:3 pillarbox (default) */
    int pc_3ds_keyboard;  /* 0=off, 1=use 3DS system keyboard (swkbd) for editor input */
    int pc_3ds_submenu_mode; /* 3DS: which submenus route to the bottom/touch screen. 0=minimal (inventory only), 1=full (all mouse-capable), 2=none */
    int pc_3ds_touchscreen;  /* 3DS: 0=off, 1=use the touchscreen as the mouse pointer */
} PCSettings;

extern PCSettings g_pc_settings;

void pc_settings_load(void);
void pc_settings_save(void);
void pc_settings_apply(void);
void pc_settings_cycle_resolution(int* width, int* height, int dir);

#ifdef __cplusplus
}
#endif

#endif /* PC_SETTINGS_H */
