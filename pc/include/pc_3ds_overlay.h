/* pc_3ds_overlay.h - 2D modding API for the 3DS free screen.
 *
 * The 3DS port renders the game to one physical screen (top or bottom, user
 * switchable). The OTHER screen is "free" and normally sits empty. This header
 * exposes a tiny immediate-mode drawing API so mods can fill that screen with
 * e.g. an inventory panel, a town map, or an on-screen keyboard.
 *
 * Coordinate space: the free screen's pixel space, origin top-left.
 *   - free = bottom screen when the game renders on top: 320 wide x 240 tall
 *   - free = top    screen when the game renders on the bottom: 400 x 240
 * Colours are 0xRRGGBBAA.
 *
 * This header is collision-free: it only uses plain C types, so it may be
 * included from the decompiled game sources (which see dolphin/libultra types)
 * as well as from the port's own files. The implementation lives in
 * pc/src/3ds/pc_3ds_overlay.c.
 */
#ifndef PC_3DS_OVERLAY_H
#define PC_3DS_OVERLAY_H

#ifdef __cplusplus
extern "C" {
#endif

/* A draw callback produces the free screen's content each frame. It may call
 * the pc_ovl_* drawing functions below. */
typedef void (*PcOvlDrawFn)(void);

/* Register a callback that draws the free screen once per frame. Returns a
 * handle (>= 0) for pc_ovl_remove_draw_callback, or -1 if full (16 max). */
int  pc_ovl_add_draw_callback(PcOvlDrawFn fn);
void pc_ovl_remove_draw_callback(int handle);

/* Set the background colour the free screen is cleared to before the draw
 * callbacks run. Default 0x000000FF (opaque black). */
void pc_ovl_set_clear(unsigned int rgba);

/* Filled rectangle. */
void pc_ovl_rect(float x, float y, float w, float h, unsigned int rgba);

/* Textured rectangle. 'tex' is a handle from pc_ovl_tex_register. 'tint'
 * multiplies the texture (0xFFFFFFFF = unchanged). u/v in 0..1. */
void pc_ovl_tex_rect(unsigned int tex, float x, float y, float w, float h,
                     float u0, float v0, float u1, float v1, unsigned int tint);

/* Text using the built-in 8x8 bitmap font. 'scale' multiplies the 8x8 glyph
 * size (1.0 = 8x8 px per glyph). Line breaks with '\n'. */
void pc_ovl_text(float x, float y, const char* str, float scale, unsigned int rgba);

/* Width/height in pixels a pc_ovl_text call will occupy at the given scale
 * (including trailing '\n'). */
void pc_ovl_text_size(const char* str, float scale, float* w, float* h);

/* Get the free screen size in pixels (w=320/h=240 when the game renders on the
 * top screen, w=400/h=240 when it renders on the bottom). */
void pc_ovl_screen_size(int* w, int* h);

/* Register a texture from top-left-origin RGBA8 pixel data. Returns a handle
 * (non-zero) usable with pc_ovl_tex_rect, or 0 on failure. */
unsigned int pc_ovl_tex_register(const unsigned char* rgba, int w, int h);
void         pc_ovl_tex_release(unsigned int tex);

/* Touch panel state for the bottom screen (0..319, 0..239, origin top-left).
 * Only meaningful while the free screen is the bottom screen. *held is 1 while
 * a stylus is down, 0 otherwise. */
void pc_ovl_touch(int* x, int* y, int* held);

#ifdef __cplusplus
}
#endif
#endif /* PC_3DS_OVERLAY_H */
