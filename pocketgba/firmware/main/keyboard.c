/* Standard QWERTY character pages with visible editing/confirmation actions.
 * Retro-Go's Wi-Fi input UI was consulted as a reference; this implementation
 * uses PocketGBA's own canvas, bounded state and selectable action buttons. */
#include <string.h>
#include "buttons.h"
#include "keyboard.h"
#include "emulator_ui_palette.h"
#ifndef KEYBOARD_TEST
#include "ui.h"
#endif
static const char *pages[] = {
    "1234567890qwertyuiopasdfghjkl;zxcvbnm,./",
    "1234567890QWERTYUIOPASDFGHJKL:ZXCVBNM<>?",
    "!@#$%^&*()[]{}\\|:;\"'<>?/+=_-~`1234567890"
};
static const unsigned columns[] = {10, 10, 10, 10, 5, 3};

void keyboard_init(keyboard_t *keyboard, bool password, unsigned limit)
{
    memset(keyboard, 0, sizeof(*keyboard));
    keyboard->secret = password;
    keyboard->visible = true;
    keyboard->limit = limit < sizeof(keyboard->text) ? limit : sizeof(keyboard->text) - 1;
}

const char *keyboard_key_label(const keyboard_t *keyboard, unsigned row, unsigned column, char character[2])
{
    if (row >= 6 || column >= columns[row]) return "";
    if (row < 4) {
        character[0] = pages[keyboard->page][row * 10 + column]; character[1] = 0;
        return character;
    }
    static const char *editing[] = {"abc", "ABC", "#+=", "Space", "Backspace"};
    if (row == 4) return editing[column];
    if (!column) return keyboard->visible ? "Hide" : "Show";
    return column == 1 ? "Cancel" : "OK";
}

keyboard_result_t keyboard_press(keyboard_t *keyboard, uint16_t pressed)
{
    if (pressed & (BUTTON_BIT(APP_BUTTON_B) | BUTTON_BIT(APP_BUTTON_OPTIONS))) return KEYBOARD_CANCEL;
    unsigned row = keyboard->row, column = keyboard->column;
    if (pressed & (BUTTON_BIT(APP_BUTTON_UP) | BUTTON_BIT(APP_BUTTON_DOWN))) {
        unsigned next = (row + ((pressed & BUTTON_BIT(APP_BUTTON_UP)) ? 5 : 1)) % 6;
        keyboard->column = ((2 * column + 1) * columns[next]) / (2 * columns[row]);
        keyboard->row = next;
    } else if (pressed & BUTTON_BIT(APP_BUTTON_LEFT)) keyboard->column = (column + columns[row] - 1) % columns[row];
    else if (pressed & BUTTON_BIT(APP_BUTTON_RIGHT)) keyboard->column = (column + 1) % columns[row];
    else if (pressed & BUTTON_BIT(APP_BUTTON_A)) {
        size_t length = strlen(keyboard->text);
        if (row < 4 || (row == 4 && column == 3)) {
            if (length < keyboard->limit) {
                keyboard->text[length] = row < 4 ? pages[keyboard->page][row * 10 + column] : ' ';
                keyboard->text[length + 1] = 0;
            }
        } else if (row == 4) {
            if (column < 3) keyboard->page = column;
            if (column == 4 && length) keyboard->text[length - 1] = 0;
        } else {
            if (!column) keyboard->visible = !keyboard->visible;
            if (column == 1) return KEYBOARD_CANCEL;
            if (column == 2) return KEYBOARD_OK;
        }
    }
    return KEYBOARD_EDITING;
}

#ifndef KEYBOARD_TEST
void keyboard_draw(const keyboard_t *keyboard, uint16_t *canvas, const char *title, const char *subtitle, const char *notice)
{
    ui_rect(canvas, 0, 0, 480, 320, EMULATOR_UI_BACKGROUND);
    ui_text(canvas, 20, 12, title, 2, EMULATOR_UI_TEXT, 36);
    ui_text_case(canvas, 20, 36, subtitle, 1, EMULATOR_UI_MUTED, 72);
    ui_rect(canvas, 18, 54, 444, 30, EMULATOR_UI_PANEL);
    char visible[65]; size_t length = strlen(keyboard->text), start = length > 34 ? length - 34 : 0;
    for (size_t i = start; i < length; i++) visible[i - start] = keyboard->secret && !keyboard->visible ? '*' : keyboard->text[i];
    visible[length - start] = '_'; visible[length - start + 1] = 0;
    ui_text_case(canvas, 24, 62, visible, 2, EMULATOR_UI_ACCENT, 35);
    ui_text(canvas, 20, 90, notice, 1, EMULATOR_UI_ACCENT, 72);
    for (unsigned row = 0; row < 6; row++) {
        unsigned width = 440 / columns[row], y = row < 4 ? 110 + row * 30 : 234 + (row - 4) * 29;
        for (unsigned col = 0; col < columns[row]; col++) {
            bool selected = keyboard->row == row && keyboard->column == col;
            char character[2]; const char *label = keyboard_key_label(keyboard, row, col, character);
            unsigned scale = row < 4 ? 2 : 1;
            ui_rect(canvas, 20 + col * width, y, width - 3, 26, selected ? EMULATOR_UI_ACCENT : EMULATOR_UI_PANEL);
            int x = 20 + col * width + ((int)width - 3 - (int)strlen(label) * 6 * scale) / 2;
            ui_text_case(canvas, x, y + (row < 4 ? 6 : 9), label, scale, selected ? EMULATOR_UI_BACKGROUND : EMULATOR_UI_TEXT, 20);
        }
    }
    ui_text(canvas, 20, 302, "D-PAD MOVE / A SELECT / B BACK", 1, EMULATOR_UI_MUTED, 72);
}
#endif
