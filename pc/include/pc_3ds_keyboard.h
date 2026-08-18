/* pc_3ds_keyboard.h - 3DS system keyboard (swkbd) integration.
 *
 * Only this file (and pc_3ds_keyboard.c) touches libctru's <3ds.h> hardware
 * applet. Everything else uses the pure functions below through pc_3ds_keyboard_enabled().
 */
#ifndef PC_3DS_KEYBOARD_H
#define PC_3DS_KEYBOARD_H

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Whether the "3ds Keyboard" setting is currently ON. */
int pc_3ds_keyboard_enabled(void);

/* One-shot edit of a game text buffer using the 3DS system keyboard.
 *
 *   str       - in/out buffer of game characters (the field being edited).
 *   cur_len   - number of meaningful characters currently in str (for prefill).
 *   cap_size  - total capacity of str (input_length * max_lines; includes trailing
 *               padding room we may fill).
 *   max_lines - number of display lines the field supports (1 = single line).
 *   line_width- max number of characters (approx.) per line.
 *
 * Shows the system keyboard, prefilled with the current text. If the user
 * confirms, the typed text is converted to game character codes and written
 * into `str` (auto-wrapping to line_width, up to max_lines). Returns the new
 * character count (>= 0), or -1 if the user cancelled.
 */
int pc_3ds_keyboard_edit(u8* str, int cur_len, int max_len, int max_lines, int line_width);

#ifdef __cplusplus
}
#endif

#endif /* PC_3DS_KEYBOARD_H */