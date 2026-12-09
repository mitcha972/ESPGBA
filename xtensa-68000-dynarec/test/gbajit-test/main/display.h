#pragma once
#include <stdint.h>
#include "esp_err.h"

typedef struct {
    uint32_t frames;
    uint64_t transfer_us;
} display_stats_t;

void display_init(void);
void display_init_home(void);
void display_fill(uint16_t color);
/* Home screen, or an in-game menu after display_pause(). */
void display_draw_ui(const uint16_t *canvas);
void display_pause(void);
void display_resume(void);
void display_draw_paused_frame(const uint16_t *screen);
/* Start after the core's caches are allocated. Falls back to synchronous
 * presentation if the additional snapshot/task cannot be allocated. */
esp_err_t display_start_async(void);
void display_draw_frame(const uint16_t *screen);
void display_get_stats(display_stats_t *stats);
