#pragma once
#include <stdbool.h>
#include "esp_err.h"

/* Only called on a game boot, before any network services are initialized. */
esp_err_t emulator_start(bool load_state);
