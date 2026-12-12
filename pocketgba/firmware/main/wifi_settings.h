#pragma once
#include <stdbool.h>
#include <stdint.h>
bool wifi_settings_active(void);
void wifi_settings_open(uint16_t *canvas);
void wifi_settings_draw(void);
void wifi_settings_poll(void);
void wifi_settings_press(uint16_t pressed);
bool wifi_settings_command(const char *line, uint16_t *canvas);
