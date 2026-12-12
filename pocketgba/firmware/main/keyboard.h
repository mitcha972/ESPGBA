#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef enum { KEYBOARD_EDITING, KEYBOARD_OK, KEYBOARD_CANCEL } keyboard_result_t;
typedef struct {
    char text[64];
    unsigned row, column, page, limit;
    bool secret, visible;
} keyboard_t;
void keyboard_init(keyboard_t *keyboard, bool password, unsigned limit);
keyboard_result_t keyboard_press(keyboard_t *keyboard, uint16_t pressed);
const char *keyboard_key_label(const keyboard_t *keyboard, unsigned row, unsigned column, char character[2]);
void keyboard_draw(const keyboard_t *keyboard, uint16_t *canvas, const char *title, const char *subtitle, const char *notice);
