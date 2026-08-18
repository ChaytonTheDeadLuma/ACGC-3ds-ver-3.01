/* pc_3ds_keyboard.c - 3DS system keyboard (swkbd) integration.
 *
 * Keeps the libctru hardware applet behind the pc_3ds_backend.h wrappers so
 * this TU (which also sees the decomp's types) never pulls in <3ds.h>.
 */
#include "pc_3ds_keyboard.h"
#include "pc_settings.h"
#include "pc_3ds_backend.h"

#include "m_font.h"

/* --- game character code <-> UTF-8 conversion ------------------------------ */

/* Map a single UTF-8 character (as found in the swkbd result) to an AC game
 * character code. Returns -1 for characters the game keyboard cannot show. */
static int utf8_to_game_code(const u8* text) {
    unsigned char c = (unsigned char)text[0];

    if (c < 0x80) {
        static const int ascii_map[128] = {
            -1,-1,-1,-1,-1,-1,-1,-1, -1,-1,-1,-1,-1,-1,-1,-1,
            -1,-1,-1,-1,-1,-1,-1,-1, -1,-1,-1,-1,-1,-1,-1,-1,
            ' ','!','"', -1,-1,'%','&','\'','(',')','*','+',',','-','.','/',
            '0','1','2','3','4','5','6','7','8','9',':',';','<','=','>','?',
            '@','A','B','C','D','E','F','G','H','I','J','K','L','M','N','O',
            'P','Q','R','S','T','U','V','W','X','Y','Z', -1,'\\', -1, -1,'_',
             -1,'a','b','c','d','e','f','g','h','i','j','k','l','m','n','o',
            'p','q','r','s','t','u','v','w','x','y','z', -1, -1, -1, -1, -1,
        };
        return ascii_map[c];
    }

    /* 2-byte UTF-8: accented characters (see m_font.h for CHAR_* defines) */
    if (c >= 0xC0 && c <= 0xDF) {
        unsigned char c2 = (unsigned char)text[1];
        if ((c2 & 0xC0) != 0x80) return -1;
        int cp = ((c & 0x1F) << 6) | (c2 & 0x3F);

        if (cp == 0xA1) return CHAR_INVERT_EXCLAMATION;
        if (cp == 0xBF) return CHAR_INVERT_QUESTIONMARK;

        if (cp >= 0xC0 && cp <= 0xDF) {
            static const int upper[] = {
                CHAR_GRAVE_A, CHAR_ACUTE_A, CHAR_CIRCUMFLEX_A, CHAR_TILDE_A,
                CHAR_DIAERESIS_A, CHAR_ANGSTROM_A, CHAR_ASH, CHAR_CEDILLA,
                CHAR_GRAVE_E, CHAR_ACUTE_E, CHAR_CIRCUMFLEX_E, CHAR_DIARESIS_E,
                CHAR_GRAVE_I, CHAR_ACUTE_I, CHAR_CIRCUMFLEX_I, CHAR_DIARESIS_I,
                CHAR_ETH, CHAR_TILDE_N,
                CHAR_GRAVE_O, CHAR_ACUTE_O, CHAR_CIRCUMFLEX_O, CHAR_TILDE_O,
                CHAR_DIARESIS_O, -1,
                CHAR_OE, CHAR_GRAVE_U, CHAR_ACUTE_U, CHAR_CIRCUMFLEX_U,
                CHAR_DIARESIS_U, CHAR_ACUTE_Y, CHAR_THORN, CHAR_LOWER_BETA
            };
            return upper[cp - 0xC0];
        }
        if (cp >= 0xE0 && cp <= 0xFF) {
            static const int lower[] = {
                CHAR_GRAVE_a, CHAR_ACUTE_a, CHAR_CIRCUMFLEX_a, CHAR_TILDE_a,
                CHAR_DIARESIS_a, CHAR_ANGSTROM_a, CHAR_LOWER_ASH, CHAR_LOWER_CEDILLA,
                CHAR_GRAVE_e, CHAR_ACUTE_e, CHAR_CIRCUMFLEX_e, CHAR_DIARESIS_e,
                CHAR_GRAVE_i, CHAR_ACUTE_i, CHAR_CIRCUMFLEX_i, CHAR_DIARESIS_i,
                CHAR_LOWER_ETH, CHAR_TILDE_n,
                CHAR_GRAVE_o, CHAR_ACUTE_o, CHAR_CIRCUMFLEX_o, CHAR_TILDE_o,
                CHAR_DIARESIS_o, -1,
                CHAR_oe, CHAR_GRAVE_u, CHAR_ACUTE_u, CHAR_CIRCUMFLEX_u,
                CHAR_DIARESIS_u, CHAR_ACUTE_y, CHAR_LOWER_THORN, CHAR_DIARESIS_y
            };
            return lower[cp - 0xE0];
        }
        return -1;
    }

    return -1;
}

/* Encode a game character code to UTF-8. Returns bytes written (0 if the code
 * has no text equivalent, e.g. the decorative icon symbols). */
static int game_code_to_utf8(int code, u8* out) {
    if (code >= 0x20 && code <= 0x7E) {
        out[0] = (u8)code;
        return 1;
    }
    switch (code) {
        case CHAR_SPACE: out[0]=' '; return 1;
        case CHAR_INVERT_EXCLAMATION:  out[0]=0xC2; out[1]=0xA1; return 2; /* ¡ */
        case CHAR_INVERT_QUESTIONMARK: out[0]=0xC2; out[1]=0xBF; return 2; /* ¿ */
        case CHAR_GRAVE_A:     out[0]=0xC3; out[1]=0x80; return 2; /* À */
        case CHAR_ACUTE_A:     out[0]=0xC3; out[1]=0x81; return 2; /* Á */
        case CHAR_CIRCUMFLEX_A:out[0]=0xC3; out[1]=0x82; return 2; /* Â */
        case CHAR_TILDE_A:     out[0]=0xC3; out[1]=0x83; return 2; /* Ã */
        case CHAR_DIAERESIS_A: out[0]=0xC3; out[1]=0x84; return 2; /* Ä */
        case CHAR_ANGSTROM_A:  out[0]=0xC3; out[1]=0x85; return 2; /* Å */
        case CHAR_ASH:         out[0]=0xC3; out[1]=0x86; return 2; /* Æ */
        case CHAR_CEDILLA:     out[0]=0xC3; out[1]=0x87; return 2; /* Ç */
        case CHAR_GRAVE_E:     out[0]=0xC3; out[1]=0x88; return 2; /* È */
        case CHAR_ACUTE_E:     out[0]=0xC3; out[1]=0x89; return 2; /* É */
        case CHAR_CIRCUMFLEX_E:out[0]=0xC3; out[1]=0x8A; return 2; /* Ê */
        case CHAR_DIARESIS_E:  out[0]=0xC3; out[1]=0x8B; return 2; /* Ë */
        case CHAR_GRAVE_I:     out[0]=0xC3; out[1]=0x8C; return 2; /* Ì */
        case CHAR_ACUTE_I:     out[0]=0xC3; out[1]=0x8D; return 2; /* Í */
        case CHAR_CIRCUMFLEX_I:out[0]=0xC3; out[1]=0x8E; return 2; /* Î */
        case CHAR_DIARESIS_I:  out[0]=0xC3; out[1]=0x8F; return 2; /* Ï */
        case CHAR_ETH:         out[0]=0xC3; out[1]=0x90; return 2; /* Ð */
        case CHAR_TILDE_N:     out[0]=0xC3; out[1]=0x91; return 2; /* Ñ */
        case CHAR_GRAVE_O:     out[0]=0xC3; out[1]=0x92; return 2; /* Ò */
        case CHAR_ACUTE_O:     out[0]=0xC3; out[1]=0x93; return 2; /* Ó */
        case CHAR_CIRCUMFLEX_O:out[0]=0xC3; out[1]=0x94; return 2; /* Ô */
        case CHAR_TILDE_O:     out[0]=0xC3; out[1]=0x95; return 2; /* Õ */
        case CHAR_DIARESIS_O:  out[0]=0xC3; out[1]=0x96; return 2; /* Ö */
        case CHAR_OE:          out[0]=0xC3; out[1]=0x98; return 2; /* Ø */
        case CHAR_GRAVE_U:     out[0]=0xC3; out[1]=0x99; return 2; /* Ù */
        case CHAR_ACUTE_U:     out[0]=0xC3; out[1]=0x9A; return 2; /* Ú */
        case CHAR_CIRCUMFLEX_U:out[0]=0xC3; out[1]=0x9B; return 2; /* Û */
        case CHAR_DIARESIS_U:  out[0]=0xC3; out[1]=0x9C; return 2; /* Ü */
        case CHAR_ACUTE_Y:     out[0]=0xC3; out[1]=0x9D; return 2; /* Ý */
        case CHAR_THORN:       out[0]=0xC3; out[1]=0x9E; return 2; /* Þ */
        case CHAR_LOWER_BETA:  out[0]=0xC3; out[1]=0x9F; return 2; /* ß */
        case CHAR_GRAVE_a:     out[0]=0xC3; out[1]=0xA0; return 2; /* à */
        case CHAR_ACUTE_a:     out[0]=0xC3; out[1]=0xA1; return 2; /* á */
        case CHAR_CIRCUMFLEX_a:out[0]=0xC3; out[1]=0xA2; return 2; /* â */
        case CHAR_TILDE_a:     out[0]=0xC3; out[1]=0xA3; return 2; /* ã */
        case CHAR_DIARESIS_a: out[0]=0xC3; out[1]=0xA4; return 2; /* ä */
        case CHAR_ANGSTROM_a:  out[0]=0xC3; out[1]=0xA5; return 2; /* å */
        case CHAR_LOWER_ASH:   out[0]=0xC3; out[1]=0xA6; return 2; /* æ */
        case CHAR_LOWER_CEDILLA: out[0]=0xC3; out[1]=0xA7; return 2; /* ç */
        case CHAR_GRAVE_e:     out[0]=0xC3; out[1]=0xA8; return 2; /* è */
        case CHAR_ACUTE_e:     out[0]=0xC3; out[1]=0xA9; return 2; /* é */
        case CHAR_CIRCUMFLEX_e:out[0]=0xC3; out[1]=0xAA; return 2; /* ê */
        case CHAR_DIARESIS_e:  out[0]=0xC3; out[1]=0xAB; return 2; /* ë */
        case CHAR_GRAVE_i:     out[0]=0xC3; out[1]=0xAC; return 2; /* ì */
        case CHAR_ACUTE_i:     out[0]=0xC3; out[1]=0xAD; return 2; /* í */
        case CHAR_CIRCUMFLEX_i:out[0]=0xC3; out[1]=0xAE; return 2; /* î */
        case CHAR_DIARESIS_i:  out[0]=0xC3; out[1]=0xAF; return 2; /* ï */
        case CHAR_LOWER_ETH:   out[0]=0xC3; out[1]=0xB0; return 2; /* ð */
        case CHAR_TILDE_n:     out[0]=0xC3; out[1]=0xB1; return 2; /* ñ */
        case CHAR_GRAVE_o:     out[0]=0xC3; out[1]=0xB2; return 2; /* ò */
        case CHAR_ACUTE_o:     out[0]=0xC3; out[1]=0xB3; return 2; /* ó */
        case CHAR_CIRCUMFLEX_o:out[0]=0xC3; out[1]=0xB4; return 2; /* ô */
        case CHAR_TILDE_o:     out[0]=0xC3; out[1]=0xB5; return 2; /* õ */
        case CHAR_DIARESIS_o:  out[0]=0xC3; out[1]=0xB6; return 2; /* ö */
        case CHAR_oe:          out[0]=0xC3; out[1]=0xB8; return 2; /* ø */
        case CHAR_GRAVE_u:     out[0]=0xC3; out[1]=0xB9; return 2; /* ù */
        case CHAR_ACUTE_u:     out[0]=0xC3; out[1]=0xBA; return 2; /* ú */
        case CHAR_CIRCUMFLEX_u:out[0]=0xC3; out[1]=0xBB; return 2; /* û */
        case CHAR_DIARESIS_u:  out[0]=0xC3; out[1]=0xBC; return 2; /* ü */
        case CHAR_ACUTE_y:     out[0]=0xC3; out[1]=0xBD; return 2; /* ý */
        case CHAR_LOWER_THORN: out[0]=0xC3; out[1]=0xBE; return 2; /* þ */
        case CHAR_DIARESIS_y:  out[0]=0xC3; out[1]=0xBF; return 2; /* ÿ */
        default: break;
    }
    return 0;
}

/* Advance a UTF-8 pointer past one code point. */
static void utf8_advance(const u8** p) {
    unsigned char lead = (unsigned char)**p;
    if (lead < 0x80)       *p += 1;
    else if (lead < 0xE0)  *p += 2;
    else if (lead < 0xF0)  *p += 3;
    else                   *p += 4;
}

int pc_3ds_keyboard_enabled(void) {
    return g_pc_settings.pc_3ds_keyboard;
}

int pc_3ds_keyboard_edit(u8* str, int cur_len, int max_len, int max_lines, int line_width) {
    int i;
    int multiline;
    u8 prefill[500];
    int prefill_len = 0;

    if (max_len <= 0) return -1;
    if (max_len > 500) max_len = 500; /* swkbd cap */
    if (cur_len < 0) cur_len = 0;
    if (max_lines < 1) max_lines = 1;
    if (line_width < 1) line_width = 32;
    multiline = (max_lines > 1);

    /* Build the prefill string from the current game codes. */
    if (cur_len > max_len) cur_len = max_len;
    for (i = 0; i < cur_len; i++) {
        u8 b[8];
        int n = game_code_to_utf8(str[i], b);
        if (n <= 0) continue;
        if (prefill_len + n >= (int)sizeof(prefill)) break;
        memcpy(prefill + prefill_len, b, n);
        prefill_len += n;
    }
    prefill[prefill_len] = '\0';

    char out[4096];
    int confirmed = pc_plat_swkbd_input((const char*)prefill, max_len, multiline, out, sizeof(out));
    if (!confirmed) return -1; /* cancelled */

    /* Convert the typed UTF-8 string to game codes, honouring line width. */
    out[sizeof(out) - 1] = '\0'; /* ensure NUL within bounds */
    {
        const u8* p = (const u8*)out;
        int written = 0;
        int line_len = 0;
        int line_idx = 0;

        while (*p && line_idx < max_lines && written < max_len) {
            int code = utf8_to_game_code(p);

            if (code == '\n') {
                if (multiline && written < max_len) {
                    str[written++] = CHAR_NEW_LINE;
                    line_len = 0;
                    line_idx++;
                }
            } else if (code >= 0) {
                if (line_len >= line_width) {
                    if (!multiline || line_idx + 1 >= max_lines) {
                        /* drop the overflow; the field can't hold it */
                        utf8_advance(&p);
                        continue;
                    }
                    line_len = 0;
                    line_idx++;
                    if (written < max_len) {
                        str[written++] = CHAR_NEW_LINE;
                    }
                }
                if (written < max_len) {
                    str[written++] = (u8)code;
                    line_len++;
                }
            }
            utf8_advance(&p);
        }

        /* The caller clears the rest of the field to spaces; return the
         * meaningful character count (may be 0 for an empty/cancelled field). */
        return written;
    }
}