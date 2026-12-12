#pragma once
#include <stdint.h>

typedef enum {
    APP_BUTTON_UP, APP_BUTTON_DOWN, APP_BUTTON_LEFT, APP_BUTTON_RIGHT, APP_BUTTON_A, APP_BUTTON_B,
    APP_BUTTON_C, APP_BUTTON_D, APP_BUTTON_START, APP_BUTTON_SELECT, APP_BUTTON_OPTIONS, APP_BUTTON_COUNT
} button_t;
#define BUTTON_BIT(button) (1u << (button))
typedef struct { uint16_t held, pressed; } buttons_state_t;
typedef enum { BUTTON_NAV_NONE, BUTTON_NAV_UP, BUTTON_NAV_DOWN,
    BUTTON_NAV_CONFIRM, BUTTON_NAV_BACK, BUTTON_NAV_OPTIONS } button_nav_t;

void buttons_init(void);
buttons_state_t buttons_poll(void);
/* Require release before controls held across a menu transition can act. */
void buttons_block_held(void);
uint16_t buttons_joypad(uint16_t held);
button_nav_t buttons_navigation(uint16_t pressed);
/* Exact serial button names, including C/D aliases and Options/CENTER. */
uint16_t buttons_named(const char *name);
