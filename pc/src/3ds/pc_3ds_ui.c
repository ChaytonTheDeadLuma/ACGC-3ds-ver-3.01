/* pc_3ds_ui.c - immediate-mode UI toolkit built on the free-screen overlay.
 * See pc_3ds_ui.h for the API. This file only depends on pc_3ds_overlay.h so
 * it stays collision-free for the decompiled game sources.
 */
#include "pc_3ds_ui.h"
#include "pc_3ds_overlay.h"

static int s_down = 0;   /* stylus held this frame */
static int s_prev = 0;   /* stylus held last frame */
static int s_tx = 0;
static int s_ty = 0;

void pc_ui_begin(void) {
    int x, y, held;
    pc_ovl_touch(&x, &y, &held);
    s_prev = s_down;
    s_down = held;
    s_tx = x;
    s_ty = y;
}

int pc_ui_touch_down(void)    { return s_down; }
int pc_ui_touch_clicked(void) { return s_down && !s_prev; }

void pc_ui_touch_pos(int* x, int* y) {
    if (x) *x = s_tx;
    if (y) *y = s_ty;
}

int pc_ui_hit(float x, float y, float w, float h) {
    return s_down && s_tx >= x && s_tx < x + w && s_ty >= y && s_ty < y + h;
}

int pc_ui_button(float x, float y, float w, float h, const char* label,
                 unsigned int col, unsigned int text_col, float text_scale) {
    int hit = pc_ui_hit(x, y, w, h);
    pc_ovl_rect(x, y, w, h, col);
    if (hit)
        pc_ovl_rect(x, y, w, h, 0xFFFFFF55); /* press highlight */
    float tw, th;
    pc_ovl_text_size(label, text_scale, &tw, &th);
    pc_ovl_text(x + (w - tw) * 0.5f, y + (h - th) * 0.5f, label, text_scale,
                text_col);
    return hit && s_down && !s_prev;
}

int pc_ui_tabs(const char* const* labels, const unsigned int* cols, int count,
               float x, float y, float w, float h, int cur,
               unsigned int text_col, float text_scale) {
    int ret = -1;
    float tw = w / count;
    for (int i = 0; i < count; i++) {
        unsigned int col = cols[i];
        if (i != cur) { /* dim inactive tabs to ~60% */
            unsigned int r = ((col >> 24) & 0xFF) * 3 / 5;
            unsigned int g = ((col >> 16) & 0xFF) * 3 / 5;
            unsigned int b = ((col >> 8)  & 0xFF) * 3 / 5;
            col = (r << 24) | (g << 16) | (b << 8) | 0xFF;
        }
        if (pc_ui_button(x + i * tw, y, tw, h, labels[i], col, text_col,
                         text_scale))
            ret = i;
    }
    return ret;
}
