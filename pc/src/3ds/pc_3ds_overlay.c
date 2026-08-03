/* pc_3ds_overlay.c - 2D modding API for the 3DS free screen.
 *
 * CPU side of the overlay (see pc_3ds_overlay.h). This TU is libctru-free:
 * it builds immediate-mode PcPlatVtx batches and hands them to the platform
 * layer (pc_3ds_platform.c) via pc_plat_overlay_draw, which is the only part
 * that talks to citro3d. That keeps libctru's typedefs out of this TU.
 */
#include <string.h>
#include <stdint.h>
#include "pc_3ds_overlay.h"
#include "pc_3ds_backend.h"
#include "pc_font_8x8.h"

#define PC_OVL_MAX_CBS    16
#define PC_OVL_MAX_VERTS  4096
#define PC_OVL_FONT_W     128
#define PC_OVL_FONT_H     48
#define PC_OVL_FONT_PH    64  /* pow2 padded height of the font atlas */

static PcOvlDrawFn s_cbs[PC_OVL_MAX_CBS];

static PcPlatVtx s_verts[PC_OVL_MAX_VERTS];
static int       s_vn = 0;
static const void* s_batch_tex = NULL;   /* texture of the pending batch (NULL = solid) */

static unsigned int s_clear = 0x000000FF; /* opaque black */
static void*        s_font_tex = NULL;
static unsigned int s_next_tex_id = 0x00001000;

/* --- Immediate-mode vertex building --- */

static void ovl_push(float x, float y, float u, float v,
                     float r, float g, float b, float a) {
    if (s_vn >= PC_OVL_MAX_VERTS) return;
    PcPlatVtx* p = &s_verts[s_vn++];
    p->pos[0] = x; p->pos[1] = y; p->pos[2] = 0.0f;
    p->normal[0] = 0.0f; p->normal[1] = 0.0f; p->normal[2] = 1.0f;
    p->color[0] = r; p->color[1] = g; p->color[2] = b; p->color[3] = a;
    p->uv[0] = u; p->uv[1] = v;
}

/* Submit the pending batch (with its texture) and reset the vertex cursor. */
static void ovl_flush(void) {
    if (s_vn <= 0) return;
    pc_plat_overlay_draw(s_verts, s_vn, s_batch_tex);
    s_vn = 0;
}

/* Start a new batch on a different texture; flush the previous one first so
 * every quad draws with the texture it was specified with. */
static void ovl_switch_tex(const void* tex) {
    if (s_batch_tex != tex)
        ovl_flush();
    s_batch_tex = tex;
}

static void ovl_quad(float x, float y, float w, float h,
                     float u0, float v0, float u1, float v1, unsigned int rgba) {
    float r = ((rgba >> 24) & 0xFF) / 255.0f;
    float g = ((rgba >> 16) & 0xFF) / 255.0f;
    float b = ((rgba >>  8) & 0xFF) / 255.0f;
    float a = ( rgba        & 0xFF) / 255.0f;
    ovl_push(x,     y,     u0, v0, r, g, b, a);
    ovl_push(x,     y + h, u0, v1, r, g, b, a);
    ovl_push(x + w, y,     u1, v0, r, g, b, a);
    ovl_push(x + w, y,     u1, v0, r, g, b, a);
    ovl_push(x,     y + h, u0, v1, r, g, b, a);
    ovl_push(x + w, y + h, u1, v1, r, g, b, a);
}

/* --- Public API --- */

int pc_ovl_add_draw_callback(PcOvlDrawFn fn) {
    if (!fn) return -1;
    for (int i = 0; i < PC_OVL_MAX_CBS; i++)
        if (!s_cbs[i]) { s_cbs[i] = fn; return i; }
    return -1;
}

void pc_ovl_remove_draw_callback(int handle) {
    if (handle >= 0 && handle < PC_OVL_MAX_CBS)
        s_cbs[handle] = NULL;
}

void pc_ovl_set_clear(unsigned int rgba) { s_clear = rgba; }

void pc_ovl_rect(float x, float y, float w, float h, unsigned int rgba) {
    ovl_switch_tex(NULL);
    ovl_quad(x, y, w, h, 0.0f, 0.0f, 1.0f, 1.0f, rgba);
}

void pc_ovl_tex_rect(unsigned int tex, float x, float y, float w, float h,
                     float u0, float v0, float u1, float v1, unsigned int tint) {
    ovl_switch_tex((const void*)(uintptr_t)tex);
    ovl_quad(x, y, w, h, u0, v0, u1, v1, tint);
}

static void ovl_char(unsigned char ch, float x, float y, float cw, float chh,
                     unsigned int rgba) {
    int idx = ch - 32;
    if (idx < 0 || idx > 95) idx = 0;
    int col = idx % 16, row = idx / 16;
    if (!s_font_tex) return;
    ovl_switch_tex(s_font_tex);
    /* Font atlas is 128x64 (padded to pow2), so glyph rows occupy 8/64 of the
     * texture height. */
    ovl_quad(x, y, cw, chh,
             col * 8.0f / 128.0f, row * 8.0f / 64.0f,
             (col + 1) * 8.0f / 128.0f, (row + 1) * 8.0f / 64.0f,
             rgba);
}

void pc_ovl_text(float x, float y, const char* str, float scale, unsigned int rgba) {
    if (!str) return;
    float cw = 8.0f * scale, chh = 8.0f * scale;
    float cx = x, cy = y;
    for (const char* s = str; *s; s++) {
        if (*s == '\n') { cx = x; cy += chh; continue; }
        ovl_char((unsigned char)*s, cx, cy, cw, chh, rgba);
        cx += cw;
    }
}

void pc_ovl_text_size(const char* str, float scale, float* w, float* h) {
    if (w) *w = 0.0f;
    if (h) *h = 0.0f;
    if (!str) return;
    float cw = 8.0f * scale, chh = 8.0f * scale;
    int lines = 1, len = 0, maxlen = 0;
    for (const char* s = str; *s; s++) {
        if (*s == '\n') {
            if (len > maxlen) maxlen = len;
            len = 0;
            lines++;
            continue;
        }
        len++;
    }
    if (len > maxlen) maxlen = len;
    if (w) *w = maxlen * cw;
    if (h) *h = lines * chh;
}

unsigned int pc_ovl_tex_register(const unsigned char* rgba, int w, int h) {
    if (!rgba || w < 1 || h < 1) return 0;
    void* hp = pc_plat_tex_upload_pinned(s_next_tex_id++, 0, rgba, w, h, 0, 0, 0);
    return (unsigned int)(uintptr_t)hp;
}

void pc_ovl_tex_release(unsigned int tex) {
    pc_plat_tex_release((void*)(uintptr_t)tex);
}

void pc_ovl_touch(int* x, int* y, int* held) {
    pc_plat_touch_read(x, y, held);
}

void pc_ovl_screen_size(int* w, int* h) {
    pc_plat_overlay_screen_size(w, h);
}

/* --- Lifecycle + per-frame render (called by pc_3ds_platform.c) --- */

void pc_ovl_init(void) {
    if (s_font_tex) return;
    /* Build the 8x8 font as an RGBA texture: white glyphs on transparent.
     * The atlas is padded to a pow2 height (48 -> 64) up front so glyph rows
     * land on exact 8-row boundaries; pc_plat_tex_upload would otherwise
     * stretch the NPOT image across the whole allocation and scramble them. */
    unsigned char rgba[PC_OVL_FONT_W * PC_OVL_FONT_PH * 4];
    memset(rgba, 0, sizeof(rgba));
    for (int i = 0; i < 96; i++) {
        int col = i % 16, row = i / 16;
        for (int y = 0; y < 8; y++) {
            unsigned char bits = pc_font_8x8[i][y];
            for (int x = 0; x < 8; x++) {
                if (!(bits & (0x80 >> x))) continue;
                int o = ((row * 8 + y) * PC_OVL_FONT_W + col * 8 + x) * 4;
                rgba[o + 0] = 0xFF; rgba[o + 1] = 0xFF;
                rgba[o + 2] = 0xFF; rgba[o + 3] = 0xFF;
            }
        }
    }
    s_font_tex = pc_plat_tex_upload_pinned(0x4F4C46u, 0x8A8Fu, rgba,
                                           PC_OVL_FONT_W, PC_OVL_FONT_PH, 0, 0, 0);
}

void pc_ovl_shutdown(void) {
    if (s_font_tex) {
        pc_plat_tex_release(s_font_tex);
        s_font_tex = NULL;
    }
}

void pc_ovl_render(void) {
    int active = 0;
    for (int i = 0; i < PC_OVL_MAX_CBS; i++)
        if (s_cbs[i]) { active = 1; break; }
    if (!active) return;

    pc_plat_overlay_clear_frame(s_clear);

    s_vn = 0;
    s_batch_tex = NULL;
    for (int i = 0; i < PC_OVL_MAX_CBS; i++)
        if (s_cbs[i]) s_cbs[i]();
    ovl_flush();
    s_batch_tex = NULL;
}
