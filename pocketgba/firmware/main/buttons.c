#include <string.h>
#include "libretro.h"
#include "config.h"
#include "buttons.h"

static uint16_t candidate, stable, suppressed, previous;
static int64_t changed_at[APP_BUTTON_COUNT];
static const unsigned joypad_ids[] = {
    RETRO_DEVICE_ID_JOYPAD_UP, RETRO_DEVICE_ID_JOYPAD_DOWN,
    RETRO_DEVICE_ID_JOYPAD_LEFT, RETRO_DEVICE_ID_JOYPAD_RIGHT,
    RETRO_DEVICE_ID_JOYPAD_A, RETRO_DEVICE_ID_JOYPAD_B,
    RETRO_DEVICE_ID_JOYPAD_L, RETRO_DEVICE_ID_JOYPAD_R,
    RETRO_DEVICE_ID_JOYPAD_START, RETRO_DEVICE_ID_JOYPAD_SELECT
};

static void reset_buttons(uint16_t raw, int64_t now)
{
    candidate = stable = suppressed = raw;
    previous = 0;
    for (unsigned i = 0; i < APP_BUTTON_COUNT; i++) changed_at[i] = now;
}

static buttons_state_t sample_buttons(uint16_t raw, int64_t now)
{
    for (unsigned i = 0; i < APP_BUTTON_COUNT; i++) {
        uint16_t bit = BUTTON_BIT(i);
        if ((raw ^ candidate) & bit) {
            candidate ^= bit;
            changed_at[i] = now;
        }
        if (now - changed_at[i] >= BUTTON_DEBOUNCE_US)
            stable = (stable & ~bit) | (candidate & bit);
    }
    suppressed &= stable | candidate;
    uint16_t held = stable & ~suppressed;
    buttons_state_t state = { .held = held, .pressed = held & ~previous };
    previous = held;
    return state;
}

void buttons_block_held(void)
{
    suppressed |= stable | candidate;
    previous = 0;
}

uint16_t buttons_joypad(uint16_t held)
{
    uint16_t mask = 0;
    /* Neutralize impossible opposing directions, while preserving diagonals. */
    unsigned vertical = BUTTON_BIT(APP_BUTTON_UP) | BUTTON_BIT(APP_BUTTON_DOWN);
    unsigned horizontal = BUTTON_BIT(APP_BUTTON_LEFT) | BUTTON_BIT(APP_BUTTON_RIGHT);
    if ((held & vertical) == vertical) held &= ~vertical;
    if ((held & horizontal) == horizontal) held &= ~horizontal;
    for (unsigned i = 0; i < sizeof(joypad_ids) / sizeof(joypad_ids[0]); i++)
        if (held & BUTTON_BIT(i)) mask |= 1u << joypad_ids[i];
    return mask;
}

button_nav_t buttons_navigation(uint16_t pressed)
{
    /* Only one menu action per poll. Center/back take priority over confirm. */
    if (pressed & BUTTON_BIT(APP_BUTTON_OPTIONS)) return BUTTON_NAV_OPTIONS;
    if (pressed & BUTTON_BIT(APP_BUTTON_B)) return BUTTON_NAV_BACK;
    if (pressed & BUTTON_BIT(APP_BUTTON_UP)) return BUTTON_NAV_UP;
    if (pressed & BUTTON_BIT(APP_BUTTON_DOWN)) return BUTTON_NAV_DOWN;
    if (pressed & (BUTTON_BIT(APP_BUTTON_A) | BUTTON_BIT(APP_BUTTON_START))) return BUTTON_NAV_CONFIRM;
    return BUTTON_NAV_NONE;
}

uint16_t buttons_named(const char *name)
{
    static const char *names[] = {"up", "down", "left", "right", "a", "b",
        "c", "d", "start", "select", "options"};
    for (unsigned i = 0; i < APP_BUTTON_COUNT; i++)
        if (!strcmp(name, names[i])) return BUTTON_BIT(i);
    if (!strcmp(name, "l")) return BUTTON_BIT(APP_BUTTON_C);
    if (!strcmp(name, "r")) return BUTTON_BIT(APP_BUTTON_D);
    if (!strcmp(name, "center")) return BUTTON_BIT(APP_BUTTON_OPTIONS);
    return 0;
}

#ifndef BUTTONS_TEST
#include "driver/gpio.h"
#include "esp_timer.h"
static const int pins[] = {
    BUTTON_UP_GPIO, BUTTON_DOWN_GPIO, BUTTON_LEFT_GPIO, BUTTON_RIGHT_GPIO,
    BUTTON_A_GPIO, BUTTON_B_GPIO, BUTTON_C_GPIO, BUTTON_D_GPIO,
    BUTTON_START_GPIO, BUTTON_SELECT_GPIO, BUTTON_OPTIONS_GPIO
};
_Static_assert(sizeof(pins) / sizeof(pins[0]) == APP_BUTTON_COUNT, "Missing button GPIO");

static uint16_t read_buttons(void)
{
    uint16_t raw = 0;
    for (unsigned i = 0; i < APP_BUTTON_COUNT; i++)
        if (!gpio_get_level(pins[i])) raw |= BUTTON_BIT(i);
    return raw;
}

void buttons_init(void)
{
    uint64_t mask = 0;
    for (unsigned i = 0; i < APP_BUTTON_COUNT; i++) {
        uint64_t bit = 1ULL << pins[i];
        /* Do not silently short two controls together after editing config.h. */
        ESP_ERROR_CHECK((mask & bit) ? ESP_ERR_INVALID_ARG : ESP_OK);
        mask |= bit;
    }
    gpio_config_t config = {
        .pin_bit_mask = mask, .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE, .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
    };
    ESP_ERROR_CHECK(gpio_config(&config));
    reset_buttons(read_buttons(), esp_timer_get_time());
}

buttons_state_t buttons_poll(void)
{
    return sample_buttons(read_buttons(), esp_timer_get_time());
}
#endif
