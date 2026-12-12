#pragma once
#include <stdbool.h>
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

esp_err_t web_server_start(TaskHandle_t menu_task);
void web_server_stop(void);
bool web_server_take_launch(void);
