#pragma once
#include <stdint.h>
void ui_rect(uint16_t *canvas, int x, int y, int w, int h, uint16_t color);
void ui_text(uint16_t *canvas, int x, int y, const char *text, unsigned scale, uint16_t color, unsigned max);
/* Case-sensitive text for SSIDs, credentials and the QWERTY keyboard. */
void ui_text_case(uint16_t *canvas, int x, int y, const char *text, unsigned scale, uint16_t color, unsigned max);
