#include <stdint.h>
#include <string.h>
#include "config.h"
#include "ui.h"
/* Compact 5x7 row glyphs, drawn directly into the menu canvas. */
static const char symbols[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 .:-/[]>?_%"
    "abcdefghijklmnopqrstuvwxyz!\"#$&'()*+,;<=@\\^`{|}~";
static const uint8_t glyphs[][7] = {
 {14,17,17,31,17,17,17},{30,17,17,30,17,17,30},{14,17,16,16,16,17,14},
 {30,17,17,17,17,17,30},{31,16,16,30,16,16,31},{31,16,16,30,16,16,16},
 {14,17,16,23,17,17,15},{17,17,17,31,17,17,17},{31,4,4,4,4,4,31},
 {7,2,2,2,18,18,12},{17,18,20,24,20,18,17},{16,16,16,16,16,16,31},
 {17,27,21,21,17,17,17},{17,25,21,19,17,17,17},{14,17,17,17,17,17,14},
 {30,17,17,30,16,16,16},{14,17,17,17,21,18,13},{30,17,17,30,20,18,17},
 {15,16,16,14,1,1,30},{31,4,4,4,4,4,4},{17,17,17,17,17,17,14},
 {17,17,17,17,17,10,4},{17,17,17,21,21,21,10},{17,17,10,4,10,17,17},
 {17,17,10,4,4,4,4},{31,1,2,4,8,16,31},
 {14,17,19,21,25,17,14},{4,12,4,4,4,4,14},{14,17,1,2,4,8,31},
 {30,1,1,14,1,1,30},{2,6,10,18,31,2,2},{31,16,16,30,1,1,30},
 {14,16,16,30,17,17,14},{31,1,2,4,8,8,8},{14,17,17,14,17,17,14},
 {14,17,17,15,1,1,14},{0,0,0,0,0,0,0},{0,0,0,0,0,6,6},
 {0,6,6,0,6,6,0},{0,0,0,31,0,0,0},{1,2,2,4,8,8,16},
 {14,8,8,8,8,8,14},{14,2,2,2,2,2,14},{16,8,4,2,4,8,16},
 {14,17,1,2,4,0,4},{0,0,0,0,0,0,31},{25,25,2,4,8,19,19},
 /* Lowercase a-z. */
 {0,0,14,1,15,17,15},{16,16,30,17,17,17,30},{0,0,14,16,16,17,14},
 {1,1,15,17,17,17,15},{0,0,14,17,31,16,14},{6,8,8,30,8,8,8},
 {0,14,17,17,15,1,14},{16,16,30,17,17,17,17},{4,0,12,4,4,4,14},
 {2,0,6,2,2,18,12},{16,16,18,20,24,20,18},{12,4,4,4,4,4,14},
 {0,0,26,21,21,21,21},{0,0,30,17,17,17,17},{0,0,14,17,17,17,14},
 {0,30,17,17,30,16,16},{0,15,17,17,15,1,1},{0,0,22,25,16,16,16},
 {0,0,15,16,14,1,30},{8,8,30,8,8,9,6},{0,0,17,17,17,19,13},
 {0,0,17,17,17,10,4},{0,0,17,17,21,21,10},{0,0,17,10,4,10,17},
 {0,17,17,17,15,1,14},{0,0,31,2,4,8,31},
 /* Remaining printable ASCII punctuation in symbols[] order. */
 {4,4,4,4,4,0,4},{10,10,10,0,0,0,0},{10,31,10,10,31,10,0},
 {4,15,20,14,5,30,4},{12,18,20,8,21,18,13},{4,4,8,0,0,0,0},
 {2,4,8,8,8,4,2},{8,4,2,2,2,4,8},{0,21,14,31,14,21,0},
 {0,4,4,31,4,4,0},{0,0,0,0,6,4,8},{0,6,6,0,6,4,8},
 {2,4,8,16,8,4,2},{0,0,31,0,31,0,0},{14,17,23,21,23,16,14},
 {16,8,8,4,2,2,1},{4,10,17,0,0,0,0},{8,4,2,0,0,0,0},
 {2,4,4,8,4,4,2},{4,4,4,4,4,4,4},{8,4,4,2,4,4,8},
 {0,0,9,22,0,0,0}
};
_Static_assert(sizeof(glyphs) / sizeof(glyphs[0]) == sizeof(symbols) - 1, "Font mapping mismatch");
void ui_rect(uint16_t *canvas, int x, int y, int w, int h, uint16_t color)
{
    for (int row = y < 0 ? 0 : y; row < y + h && row < LCD_HEIGHT; row++)
        for (int col = x < 0 ? 0 : x; col < x + w && col < LCD_WIDTH; col++) canvas[row * LCD_WIDTH + col] = color;
}
static void draw_text(uint16_t *canvas, int x, int y, const char *s, unsigned scale, uint16_t color, unsigned max, int fold_case)
{
    for (unsigned n = 0; *s && n < max; n++, s++, x += 6 * scale) {
        unsigned char c = *s;
        if (fold_case && c >= 'a' && c <= 'z') c -= 32;
        const char *p = strchr(symbols, c);
        unsigned index = p ? (unsigned)(p - symbols) : 44; /* '?' for unsupported UTF-8 bytes */
        for (unsigned row = 0; row < 7; row++)
            for (unsigned col = 0; col < 5; col++)
                if (glyphs[index][row] & (16 >> col)) ui_rect(canvas, x + col * scale, y + row * scale, scale, scale, color);
    }
}
void ui_text(uint16_t *canvas, int x, int y, const char *s, unsigned scale, uint16_t color, unsigned max)
{ draw_text(canvas, x, y, s, scale, color, max, 1); }
void ui_text_case(uint16_t *canvas, int x, int y, const char *s, unsigned scale, uint16_t color, unsigned max)
{ draw_text(canvas, x, y, s, scale, color, max, 0); }
