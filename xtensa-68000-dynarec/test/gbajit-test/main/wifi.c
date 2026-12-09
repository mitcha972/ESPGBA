#include <string.h>
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "config.h"
#include "wifi.h"

static esp_netif_t *ap;

esp_err_t wifi_start(void)
{
    _Static_assert(sizeof(APP_WIFI_SSID) > 1 && sizeof(APP_WIFI_SSID) <= 33, "SSID must be 1..32 bytes");
    _Static_assert(sizeof(APP_WIFI_PASSWORD) >= 9 && sizeof(APP_WIFI_PASSWORD) <= 64,
                   "WPA2 password must be 8..63 bytes");
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    ap = esp_netif_create_default_wifi_ap();
    if (!ap) {
        return ESP_ERR_NO_MEM;
    }

    /* Pin the local address rather than relying on a router or DNS. */
    ESP_ERROR_CHECK(esp_netif_dhcps_stop(ap));
    esp_netif_ip_info_t ip = {0};
    ip.ip.addr = ESP_IP4TOADDR(192, 168, 4, 1);
    ip.gw.addr = ESP_IP4TOADDR(192, 168, 4, 1);
    ip.netmask.addr = ESP_IP4TOADDR(255, 255, 255, 0);
    ESP_ERROR_CHECK(esp_netif_set_ip_info(ap, &ip));
    ESP_ERROR_CHECK(esp_netif_dhcps_start(ap));

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    wifi_config_t config = {
        .ap = {
            .ssid = APP_WIFI_SSID,
            .ssid_len = sizeof(APP_WIFI_SSID) - 1,
            .password = APP_WIFI_PASSWORD,
            .channel = APP_WIFI_CHANNEL,
            .max_connection = APP_WIFI_MAX_CLIENTS,
            .authmode = WIFI_AUTH_WPA2_PSK,
            .pmf_cfg = {.required = false},
        },
    };
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &config));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_LOGI("wifi", "Access point %s ready at http://192.168.4.1", APP_WIFI_SSID);
    return ESP_OK;
}

void wifi_stop(void)
{
    ESP_ERROR_CHECK(esp_wifi_stop());
    ESP_ERROR_CHECK(esp_wifi_deinit());
    esp_netif_destroy_default_wifi(ap);
    ap = NULL;
    ESP_ERROR_CHECK(esp_event_loop_delete_default());
}
