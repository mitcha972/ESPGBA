#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "wifi_profiles.h"
#define WIFI_SCAN_MAX 16
typedef struct { char ssid[WIFI_SSID_SIZE]; int rssi; bool open, supported; } wifi_network_t;
typedef struct {
    uint32_t revision;
    bool connected, ap_active, busy, scanning;
    char ssid[WIFI_SSID_SIZE], ip[16], notice[80];
    unsigned profile_count, scan_count;
    char profiles[WIFI_PROFILE_MAX][WIFI_SSID_SIZE];
    wifi_network_t networks[WIFI_SCAN_MAX];
} wifi_status_t;
esp_err_t wifi_start(void);
void wifi_stop(void);
void wifi_poll(void);
void wifi_get_status(wifi_status_t *status);
esp_err_t wifi_request_connect(const char *ssid, const char *password);
esp_err_t wifi_request_saved(unsigned index);
esp_err_t wifi_request_forget(unsigned index);
esp_err_t wifi_request_scan(void);
esp_err_t wifi_request_setup(void);
