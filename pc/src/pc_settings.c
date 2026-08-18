/* pc_settings.c - runtime settings loaded from settings.ini */
#include "pc_settings.h"
#include "pc_platform.h"

PCSettings g_pc_settings = {
    .window_width  = PC_SCREEN_WIDTH,
    .window_height = PC_SCREEN_HEIGHT,
    .fullscreen    = 0,
    .vsync         = 0,
    .max_fps       = 60,
    .msaa          = 0,
    .preload_textures = 0,
    .frameskip = 0,
    .verbose = 0,
    .show_fps = 0,
    .master_volume = 100,
    .bgm_volume = 100,
    .sfx_volume = 100,
    .voice_volume = 100,
    .zoom_enabled = 1,
    .fps_target    = 4,    /* 20fps default (lowest) */
    .render_scale  = 25,   /* 25% render resolution (lowest) */
    .window_size   = 2,    /* 640x480 default */
    .scale_mode    = 0,
    .acre_render   = 1,    /* center+NSEW (5 acres) */
    .disable_resetti = 0,
    .nes_aspect = 1,
    .pc_3ds_keyboard = 0,
    .pc_3ds_submenu_mode = 0,
    .pc_3ds_touchscreen = 1,
};

static const char* SETTINGS_FILE = "settings.ini";

static const char* DEFAULT_SETTINGS =
    "[Graphics]\n"
    "# Window size (ignored in fullscreen)\n"
    "window_width = 640\n"
    "window_height = 480\n"
    "\n"
    "# 0 = windowed, 1 = fullscreen, 2 = borderless fullscreen\n"
    "fullscreen = 0\n"
    "\n"
    "# Vertical sync: 0 = off, 1 = on\n"
    "vsync = 0\n"
    "\n"
    "# Max FPS: 60, 120, 180, 240, or 0 for unlimited\n"
    "max_fps = 60\n"
    "\n"
    "# Anti-aliasing samples: 0 = off, 2, 4, or 8\n"
    "msaa = 0\n"
    "\n"
    "[Enhancements]\n"
    "# Preload HD textures at startup: 0 = off (load on demand), 1 = preload, 2 = preload + cache file (fastest)\n"
    "preload_textures = 0\n"
    "\n"
    "[Performance]\n"
    "# FPS target: 0=60fps, 1=50fps, 2=40fps, 3=30fps, 4=20fps, 5=unlimited, 6=auto\n"
    "fps_target = 4\n"
    "\n"
    "# Render scale %%: 100=native, 75, 50, 25 (lower = faster on limited hardware)\n"
    "render_scale = 25\n"
    "\n"
    "# Window size preset: 0=320x240, 1=480x360, 2=640x480, 3=960x720, 4=1280x960, 5=custom\n"
    "window_size = 2\n"
    "\n"
    "# Scale mode: 0=stretch to fill screen, 1=center (letterbox)\n"
    "scale_mode = 0\n"
    "\n"
    "# Acre render distance: 0=full 3x3 (9 acres), 1=center+NSEW (5), 2=current acre only (1)\n"
    "acre_render = 1\n"
    "\n"
    "[Audio]\n"
    "# Volume levels: 0-100\n"
    "master_volume = 100\n"
    "bgm_volume = 100\n"
    "sfx_volume = 100\n"
    "voice_volume = 100\n"
    "\n"
    "[Gameplay]\n"
    "# Show FPS counter: 0 = off, 1 = on\n"
    "show_fps = 0\n"
    "\n"
    "# Camera zoom (L + D-pad): 0 = off, 1 = on\n"
    "zoom_enabled = 1\n"
    "\n"
    "# Disable Mr. Resetti: 0 = normal, 1 = disable\n"
    "disable_resetti = 0\n"
    "\n"
    "# NES emulator aspect ratio: 0 = stretch to fullscreen, 1 = 4:3 pillarbox\n"
    "nes_aspect = 1\n"
    "\n"
    "[3DS]\n"
    "# Use the 3DS system touchscreen keyboard instead of the in-game keyboard: 0 = off, 1 = on\n"
    "3ds_keyboard = 0\n"
    "\n"
    "# Submenu placement on the touch screen: 0 = minimal (inventory only), 1 = full (all mouse-capable), 2 = none (submenu on the top screen)\n"
    "3ds_submenu_mode = 0\n"
    "\n"
    "# Use the touchscreen as the mouse pointer in menus: 0 = off, 1 = on\n"
    "3ds_touchscreen = 1\n"
    "\n"
    "[Debug]\n"
    "# Verbose logging: 0 = off, 1 = on (log to console)\n"
    "verbose = 0\n";

static const char* skip_ws(const char* s) {
    while (*s == ' ' || *s == '\t') s++;
    return s;
}

static void trim_end(char* s) {
    int len = (int)strlen(s);
    while (len > 0 && (s[len-1] == ' ' || s[len-1] == '\t' ||
                       s[len-1] == '\r' || s[len-1] == '\n')) {
        s[--len] = '\0';
    }
}

static void apply_setting(const char* key, const char* value) {
    int val = atoi(value);

    if (strcmp(key, "window_width") == 0) {
        if (val >= 320) g_pc_settings.window_width = val;
    } else if (strcmp(key, "window_height") == 0) {
        if (val >= 240) g_pc_settings.window_height = val;
    } else if (strcmp(key, "fullscreen") == 0) {
        if (val >= 0 && val <= 2) g_pc_settings.fullscreen = val;
    } else if (strcmp(key, "vsync") == 0) {
        if (val == 0 || val == 1) g_pc_settings.vsync = val;
    } else if (strcmp(key, "max_fps") == 0) {
        if (val == 0 || val == 60 || val == 120 || val == 180 || val == 240) {
            g_pc_settings.max_fps = val;
        }
    } else if (strcmp(key, "msaa") == 0) {
        if (val == 0 || val == 2 || val == 4 || val == 8)
            g_pc_settings.msaa = val;
    } else if (strcmp(key, "preload_textures") == 0) {
        if (val >= 0 && val <= 2) g_pc_settings.preload_textures = val;
    } else if (strcmp(key, "frameskip") == 0) {
        /* Legacy: map old frameskip values to fps_target */
        if (val >= 1 && g_pc_settings.fps_target == 0)
            g_pc_settings.fps_target = 3; /* 30fps */
        g_pc_settings.frameskip = val;
    } else if (strcmp(key, "fps_target") == 0) {
        if (val >= 0 && val <= 6) g_pc_settings.fps_target = val;
    } else if (strcmp(key, "render_scale") == 0) {
        if (val == 25 || val == 50 || val == 75 || val == 100)
            g_pc_settings.render_scale = val;
    } else if (strcmp(key, "window_size") == 0) {
        if (val >= 0 && val <= 5) g_pc_settings.window_size = val;
    } else if (strcmp(key, "scale_mode") == 0) {
        if (val == 0 || val == 1) g_pc_settings.scale_mode = val;
    } else if (strcmp(key, "verbose") == 0) {
        if (val == 0 || val == 1) g_pc_settings.verbose = val;
    } else if (strcmp(key, "show_fps") == 0) {
        if (val == 0 || val == 1) g_pc_settings.show_fps = val;
    } else if (strcmp(key, "master_volume") == 0) {
        if (val >= 0 && val <= 100) g_pc_settings.master_volume = val;
    } else if (strcmp(key, "bgm_volume") == 0) {
        if (val >= 0 && val <= 100) g_pc_settings.bgm_volume = val;
    } else if (strcmp(key, "sfx_volume") == 0) {
        if (val >= 0 && val <= 100) g_pc_settings.sfx_volume = val;
    } else if (strcmp(key, "voice_volume") == 0) {
        if (val >= 0 && val <= 100) g_pc_settings.voice_volume = val;
    } else if (strcmp(key, "zoom_enabled") == 0) {
        if (val == 0 || val == 1) g_pc_settings.zoom_enabled = val;
    } else if (strcmp(key, "acre_render") == 0) {
        if (val >= 0 && val <= 2) g_pc_settings.acre_render = val;
    } else if (strcmp(key, "disable_resetti") == 0) {
        if (val == 0 || val == 1) g_pc_settings.disable_resetti = val;
    } else if (strcmp(key, "nes_aspect") == 0) {
        if (val == 0 || val == 1) g_pc_settings.nes_aspect = val;
    } else if (strcmp(key, "3ds_keyboard") == 0) {
        if (val == 0 || val == 1) g_pc_settings.pc_3ds_keyboard = val;
    } else if (strcmp(key, "3ds_submenu_mode") == 0) {
        if (val >= 0 && val <= 2) g_pc_settings.pc_3ds_submenu_mode = val;
    } else if (strcmp(key, "3ds_touchscreen") == 0) {
        if (val == 0 || val == 1) g_pc_settings.pc_3ds_touchscreen = val;
    }
}

#ifndef PC_PLATFORM_3DS
static void apply_frame_limit_setting(void) {
    int max_fps;

    if (g_pc_frame_limit_override >= 0) {
        g_pc_settings.max_fps = g_pc_frame_limit_override;
        g_pc_frame_limit_override = -1;
    }

    max_fps = g_pc_settings.max_fps;

    if (max_fps <= 0) {
        g_frame_limiter = 0;
    } else {
        g_frame_limiter = (u32)max_fps;
    }
}
#endif

static void write_defaults(const char* path) {
    FILE* f = fopen(path, "w");
    if (f) {
        fputs(DEFAULT_SETTINGS, f);
        fclose(f);
    }
}

void pc_settings_save(void) {
    FILE* f = fopen(SETTINGS_FILE, "w");
    if (!f) {
        printf("[Settings] Failed to write %s\n", SETTINGS_FILE);
        return;
    }
    fprintf(f, "[Graphics]\n");
    fprintf(f, "# Window size (ignored in fullscreen)\n");
    fprintf(f, "window_width = %d\n", g_pc_settings.window_width);
    fprintf(f, "window_height = %d\n", g_pc_settings.window_height);
    fprintf(f, "\n");
    fprintf(f, "# 0 = windowed, 1 = fullscreen, 2 = borderless fullscreen\n");
    fprintf(f, "fullscreen = %d\n", g_pc_settings.fullscreen);
    fprintf(f, "\n");
    fprintf(f, "# Vertical sync: 0 = off, 1 = on\n");
    fprintf(f, "vsync = %d\n", g_pc_settings.vsync);
    fprintf(f, "\n");
    fprintf(f, "# Max FPS: 60, 120, 180, 240, or 0 for unlimited\n");
    fprintf(f, "max_fps = %d\n", g_pc_settings.max_fps);
    fprintf(f, "\n");
    fprintf(f, "# Anti-aliasing samples: 0 = off, 2, 4, or 8\n");
    fprintf(f, "msaa = %d\n", g_pc_settings.msaa);
    fprintf(f, "\n");
    fprintf(f, "[Enhancements]\n");
    fprintf(f, "# Preload HD textures at startup: 0 = off (load on demand), 1 = preload, 2 = preload + cache file (fastest)\n");
    fprintf(f, "preload_textures = %d\n", g_pc_settings.preload_textures);
    fprintf(f, "\n");
    fprintf(f, "[Performance]\n");
    fprintf(f, "# FPS target: 0=60fps, 1=50fps, 2=40fps, 3=30fps, 4=20fps, 5=unlimited, 6=auto\n");
    fprintf(f, "fps_target = %d\n", g_pc_settings.fps_target);
    fprintf(f, "\n");
    fprintf(f, "# Render scale %%: 100=native, 75, 50, 25\n");
    fprintf(f, "render_scale = %d\n", g_pc_settings.render_scale);
    fprintf(f, "\n");
    fprintf(f, "# Window size preset: 0=320x240, 1=480x360, 2=640x480, 3=960x720, 4=1280x960, 5=custom\n");
    fprintf(f, "window_size = %d\n", g_pc_settings.window_size);
    fprintf(f, "\n");
    fprintf(f, "# Scale mode: 0=stretch to fill screen, 1=center (letterbox)\n");
    fprintf(f, "scale_mode = %d\n", g_pc_settings.scale_mode);
    fprintf(f, "\n");
    fprintf(f, "# Acre render distance: 0=full 3x3 (9 acres), 1=center+NSEW (5), 2=current acre only (1)\n");
    fprintf(f, "acre_render = %d\n", g_pc_settings.acre_render);
    fprintf(f, "\n");
    fprintf(f, "[Audio]\n");
    fprintf(f, "master_volume = %d\n", g_pc_settings.master_volume);
    fprintf(f, "bgm_volume = %d\n", g_pc_settings.bgm_volume);
    fprintf(f, "sfx_volume = %d\n", g_pc_settings.sfx_volume);
    fprintf(f, "voice_volume = %d\n", g_pc_settings.voice_volume);
    fprintf(f, "\n");
    fprintf(f, "[Gameplay]\n");
    fprintf(f, "show_fps = %d\n", g_pc_settings.show_fps);
    fprintf(f, "zoom_enabled = %d\n", g_pc_settings.zoom_enabled);
    fprintf(f, "\n");
    fprintf(f, "# Disable Mr. Resetti: 0 = normal, 1 = disable\n");
    fprintf(f, "disable_resetti = %d\n", g_pc_settings.disable_resetti);
    fprintf(f, "\n");
    fprintf(f, "# NES emulator aspect ratio: 0 = stretch to fullscreen, 1 = 4:3 pillarbox\n");
    fprintf(f, "nes_aspect = %d\n", g_pc_settings.nes_aspect);
    fprintf(f, "\n");
    fprintf(f, "[3DS]\n");
    fprintf(f, "# Use the 3DS system touchscreen keyboard instead of the in-game keyboard: 0 = off, 1 = on\n");
    fprintf(f, "3ds_keyboard = %d\n", g_pc_settings.pc_3ds_keyboard);
    fprintf(f, "\n");
    fprintf(f, "# Submenu placement on the touch screen: 0 = minimal (inventory only), 1 = full (all mouse-capable), 2 = none (submenu on the top screen)\n");
    fprintf(f, "3ds_submenu_mode = %d\n", g_pc_settings.pc_3ds_submenu_mode);
    fprintf(f, "\n");
    fprintf(f, "# Use the touchscreen as the mouse pointer in menus: 0 = off, 1 = on\n");
    fprintf(f, "3ds_touchscreen = %d\n", g_pc_settings.pc_3ds_touchscreen);
    fprintf(f, "\n");
    fprintf(f, "[Debug]\n");
    fprintf(f, "verbose = %d\n", g_pc_settings.verbose);
    fclose(f);
    printf("[Settings] Saved %s\n", SETTINGS_FILE);
}

/* Accessor for TUs that can't include pc_settings.h (pc_nes_fixnes.c). */
int pc_settings_get_nes_aspect(void) {
    return g_pc_settings.nes_aspect;
}

#ifndef PC_PLATFORM_3DS
/* --- Resolution preset table (shared) ---
 * Ordered by width then height. The desktop's native size is injected at
 * first use (de-duplicated against the static list) so the user can snap
 * to whatever their monitor is running. Multiple presets share widths now
 * (e.g. 1280x720 vs 1280x960), so cycling is index-based rather than the
 * old width-comparison. */
#define RES_MAX 32
static int res_w_tbl[RES_MAX];
static int res_h_tbl[RES_MAX];
static int res_count = 0;

static void add_preset(int w, int h) {
    if (res_count >= RES_MAX) return;
    for (int i = 0; i < res_count; i++) {
        if (res_w_tbl[i] == w && res_h_tbl[i] == h) return; /* de-dupe */
    }
    int at = res_count;
    for (int i = 0; i < res_count; i++) {
        if (res_w_tbl[i] > w || (res_w_tbl[i] == w && res_h_tbl[i] > h)) {
            at = i;
            break;
        }
    }
    for (int i = res_count; i > at; i--) {
        res_w_tbl[i] = res_w_tbl[i - 1];
        res_h_tbl[i] = res_h_tbl[i - 1];
    }
    res_w_tbl[at] = w;
    res_h_tbl[at] = h;
    res_count++;
}

static void ensure_presets(void) {
    if (res_count > 0) return;
    /* 4:3 */
    add_preset(640,  480);
    add_preset(800,  600);
    add_preset(960,  720);
    add_preset(1024, 768);
    add_preset(1152, 864);
    add_preset(1280, 960);
    add_preset(1400, 1050);
    add_preset(1600, 1200);
    /* 16:9 */
    add_preset(1280, 720);
    add_preset(1366, 768);
    add_preset(1600, 900);
    add_preset(1920, 1080);
    add_preset(2560, 1440);
    add_preset(3840, 2160);
    /* Desktop native (inserted sorted, de-duped against the list above). */
    SDL_DisplayMode mode;
    if (SDL_GetDesktopDisplayMode(0, &mode) == 0) {
        add_preset(mode.w, mode.h);
    }
}

/* Find the closest preset by total pixel count. Used when the caller's
 * current (w, h) isn't in the list (e.g. custom settings.ini value). */
static int nearest_index(int w, int h) {
    long long want = (long long)w * h;
    int best = 0;
    long long best_diff = (long long)1 << 62;
    for (int i = 0; i < res_count; i++) {
        long long diff = (long long)res_w_tbl[i] * res_h_tbl[i] - want;
        if (diff < 0) diff = -diff;
        if (diff < best_diff) { best_diff = diff; best = i; }
    }
    return best;
}

void pc_settings_cycle_resolution(int* width, int* height, int dir) {
    ensure_presets();
    int cur = -1;
    for (int i = 0; i < res_count; i++) {
        if (res_w_tbl[i] == *width && res_h_tbl[i] == *height) { cur = i; break; }
    }
    if (cur < 0) cur = nearest_index(*width, *height);

    if (dir > 0 && cur < res_count - 1) cur++;
    else if (dir < 0 && cur > 0) cur--;

    *width  = res_w_tbl[cur];
    *height = res_h_tbl[cur];
}
#endif

/* Window size preset table: {width, height} */
static const int s_window_presets[5][2] = {
    {320, 240},
    {480, 360},
    {640, 480},
    {960, 720},
    {1280, 960},
};

#ifndef PC_PLATFORM_3DS
/* FPS target enum -> actual Hz */
static const int s_fps_target_hz[7] = {60, 50, 40, 30, 20, 0, 60}; /* 6=auto starts at 60 */
#endif

void pc_settings_apply(void) {
#ifndef PC_PLATFORM_3DS
    if (!g_pc_window) return;
#endif

    /* Resolve window size from preset (unless custom) */
    if (g_pc_settings.window_size >= 0 && g_pc_settings.window_size < 5) {
        g_pc_settings.window_width  = s_window_presets[g_pc_settings.window_size][0];
        g_pc_settings.window_height = s_window_presets[g_pc_settings.window_size][1];
    }

#ifndef PC_PLATFORM_3DS
    if (g_pc_settings.fullscreen == 1 || g_pc_settings.fullscreen == 2) {
        SDL_SetWindowFullscreen(g_pc_window, SDL_WINDOW_FULLSCREEN_DESKTOP);
    } else {
        SDL_SetWindowFullscreen(g_pc_window, 0);
        SDL_SetWindowSize(g_pc_window, g_pc_settings.window_width, g_pc_settings.window_height);
        SDL_SetWindowPosition(g_pc_window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    }

    SDL_GL_SetSwapInterval(g_pc_settings.vsync);
    apply_frame_limit_setting();
#endif

    /* Apply fps_target to the global used by the frame pacing system.
     * On 3DS the game's two VIWaitForRetrace vblank waits per frame already
     * rate-limit presentation to the native cadence, so the pacing cap is
     * disabled entirely — the game always runs at full speed. */
#ifdef PC_PLATFORM_3DS
    g_pc_fps_target = 0;
#else
    int ti = g_pc_settings.fps_target;
    if (ti < 0 || ti > 6) ti = 0;
    g_pc_fps_target = s_fps_target_hz[ti];
#endif

    pc_platform_update_window_size(); /* also updates g_pc_render_w/h */

    printf("[Settings] Applied: %dx%d (render %dx%d) fullscreen=%d vsync=%d msaa=%d fps_target=%d\n",
           g_pc_settings.window_width, g_pc_settings.window_height,
           g_pc_render_w, g_pc_render_h,
           g_pc_settings.fullscreen, g_pc_settings.vsync, g_pc_settings.msaa,
           g_pc_fps_target);
}

void pc_settings_load(void) {
    FILE* f = fopen(SETTINGS_FILE, "r");
    if (!f) {
        write_defaults(SETTINGS_FILE);
#ifndef PC_PLATFORM_3DS
        apply_frame_limit_setting();
#endif
        printf("[Settings] Created default %s\n", SETTINGS_FILE);
        return;
    }

    char line[256];
    while (fgets(line, sizeof(line), f)) {
        const char* p = skip_ws(line);

        if (*p == '#' || *p == ';' || *p == '\0' || *p == '\n' || *p == '[')
            continue;

        char* eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        char* key = (char*)skip_ws(line);
        trim_end(key);
        char* value = (char*)skip_ws(eq + 1);
        trim_end(value);

        if (*key && *value) {
            apply_setting(key, value);
        }
    }
    fclose(f);
    /* Apply fps_target to global immediately (window not open yet at load time,
     * but g_pc_fps_target must be set before the game loop starts) */
    {
        int ti = g_pc_settings.fps_target;
        if (ti < 0 || ti > 6) ti = 0;
        const int fps_hz[7] = {60, 50, 40, 30, 20, 0, 60};
        g_pc_fps_target = fps_hz[ti];
    }
#ifndef PC_PLATFORM_3DS
    apply_frame_limit_setting();
#endif
    printf("[Settings] Loaded %s: %dx%d fullscreen=%d vsync=%d msaa=%d preload=%d fps_target=%d render_scale=%d\n",
           SETTINGS_FILE, g_pc_settings.window_width, g_pc_settings.window_height,
           g_pc_settings.fullscreen, g_pc_settings.vsync, g_pc_settings.msaa,
           g_pc_settings.preload_textures, g_pc_settings.fps_target,
           g_pc_settings.render_scale);
}
