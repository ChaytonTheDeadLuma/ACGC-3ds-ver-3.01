/* pc_3ds_ui.h - tiny immediate-mode UI toolkit for the free-screen overlay.
 *
 * A hand-rolled alternative to a full GUI library: widgets are drawn and
 * polled in one pass each frame (call the widget, read its return value).
 * Widgets draw themselves with the pc_ovl_* primitives and derive their state
 * from the stylus. This header is collision-free (plain C types only) and may
 * be included from the decompiled game sources too.
 *
 * Coordinate space matches the overlay API: free-screen pixel space, origin
 * top-left. Colours are 0xRRGGBBAA. Implementation: pc/src/3ds/pc_3ds_ui.c.
 */
#ifndef PC_3DS_UI_H
#define PC_3DS_UI_H

#ifdef __cplusplus
extern "C" {
#endif

/* Call once per frame, before any widget, to poll the stylus and track press
 * edges. Safe to call more than once (state is updated in place). */
void pc_ui_begin(void);

/* Stylus state for the current frame (bottom screen, 320x240, top-left). */
int  pc_ui_touch_down(void);        /* 1 while the stylus is held down */
int  pc_ui_touch_clicked(void);     /* 1 on the frame the stylus went down */
void pc_ui_touch_pos(int* x, int* y);

/* 1 while the stylus is held down inside the given rect. */
int  pc_ui_hit(float x, float y, float w, float h);

/* Push button. Draws a filled rect + centred label, brightens while pressed.
 * Returns 1 when the button is clicked (stylus pressed inside this frame). */
int  pc_ui_button(float x, float y, float w, float h, const char* label,
                  unsigned int col, unsigned int text_col, float text_scale);

/* Tab bar of 'count' equal tabs. 'cols[i]' is the tab colour; the active tab
 * is drawn full, the rest dimmed. Returns the index clicked this frame, or -1.
 * Pass the current index as 'cur' so the active tab stays highlighted. */
int  pc_ui_tabs(const char* const* labels, const unsigned int* cols, int count,
                float x, float y, float w, float h, int cur,
                unsigned int text_col, float text_scale);

#ifdef __cplusplus
}
#endif
#endif /* PC_3DS_UI_H */
