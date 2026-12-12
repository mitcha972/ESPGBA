#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"
#include "config.h"
#include "rom.h"
#include "wifi.h"

typedef enum { REQUEST_NONE, REQUEST_JOIN, REQUEST_FORGET, REQUEST_SCAN, REQUEST_SETUP } request_t;
static esp_netif_t *ap, *station;
static SemaphoreHandle_t mutex;
static esp_event_handler_instance_t wifi_events, ip_events;
static nvs_handle_t storage;
static esp_err_t storage_error;
static bool storage_open;
static wifi_profiles_t profiles;
static wifi_status_t state;
static wifi_profile_t pending_profile, joining;
static request_t request;
static unsigned pending_index, auto_index;
static bool running, got_ip, disconnected, scan_done, auto_connect;
static esp_netif_ip_info_t received_ip;
static int64_t deadline, ap_stop_at, ignore_disconnect_until;
static void lock(void) { xSemaphoreTake(mutex, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(mutex); }
static void notice(const char *text) { snprintf(state.notice, sizeof(state.notice), "%s", text); state.revision++; }

static void event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    lock();
    if (running) {
        if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
            received_ip = ((ip_event_got_ip_t *)data)->ip_info; got_ip = true;
        }
        if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) disconnected = true;
        if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) scan_done = true;
    }
    unlock();
}

static void sync_profile_names(void)
{
    state.profile_count = profiles.count;
    memset(state.profiles, 0, sizeof(state.profiles));
    for (unsigned i = 0; i < profiles.count; i++) memcpy(state.profiles[i], profiles.items[i].ssid, WIFI_SSID_SIZE);
}

static esp_err_t persist(const wifi_profiles_t *next)
{
    if (storage_error != ESP_OK) return storage_error;
    esp_err_t err = nvs_set_blob(storage, "profiles", next, sizeof(*next));
    if (err == ESP_OK) err = nvs_commit(storage);
    if (err != ESP_OK) {
        /* An uncertain transaction must not be overwritten or erased as recovery. */
        storage_error = err;
        return err;
    }
    profiles = *next; sync_profile_names(); return ESP_OK;
}

static void setup_ap(const char *message)
{
    esp_wifi_disconnect();
    esp_wifi_scan_stop();
    esp_err_t err = esp_wifi_set_mode(WIFI_MODE_AP);
    state.connected = state.busy = state.scanning = false;
    state.ap_active = err == ESP_OK;
    state.ssid[0] = 0;
    snprintf(state.ip, sizeof(state.ip), "192.168.4.1");
    deadline = ap_stop_at = 0; auto_connect = false; disconnected = got_ip = false;
    notice(err == ESP_OK ? message : "Could not start setup hotspot / check serial");
    ESP_LOGI("wifi", "Setup hotspot %s at http://192.168.4.1", APP_WIFI_SSID);
}

static void begin_join(const wifi_profile_t *profile)
{
    joining = *profile;
    esp_wifi_disconnect();
    wifi_config_t config = {0};
    memcpy(config.sta.ssid, joining.ssid, strlen(joining.ssid));
    memcpy(config.sta.password, joining.password, strlen(joining.password));
    config.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    config.sta.threshold.authmode = joining.password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    config.sta.pmf_cfg.capable = true;
    esp_err_t err = esp_wifi_set_mode(state.ap_active ? WIFI_MODE_APSTA : WIFI_MODE_STA);
    if (err == ESP_OK) err = esp_wifi_set_config(WIFI_IF_STA, &config);
    if (err == ESP_OK) err = esp_wifi_connect();
    state.connected = false; state.busy = true; state.scanning = false;
    snprintf(state.ssid, sizeof(state.ssid), "%s", joining.ssid);
    if (!state.ap_active) state.ip[0] = 0;
    int64_t now = esp_timer_get_time();
    deadline = now + (err == ESP_OK ? 12 * 1000000LL : 1);
    ignore_disconnect_until = now + 500000;
    got_ip = disconnected = false;
    notice("Connecting / Wi-Fi is 2.4 GHz only");
    ESP_LOGI("wifi", "Connecting to %s (credentials hidden)", joining.ssid);
    memset(&config, 0, sizeof(config));
}

esp_err_t wifi_start(void)
{
    if (!mutex) mutex = xSemaphoreCreateMutex();
    if (!mutex) return ESP_ERR_NO_MEM;
    memset(&state, 0, sizeof(state)); memset(&profiles, 0, sizeof(profiles));
    profiles.version = WIFI_PROFILE_VERSION;
    storage_error = nvs_open("pg_wifi", NVS_READWRITE, &storage);
    storage_open = storage_error == ESP_OK;
    if (storage_open) {
        size_t length = sizeof(profiles);
        esp_err_t loaded = nvs_get_blob(storage, "profiles", &profiles, &length);
        if (loaded == ESP_ERR_NVS_NOT_FOUND) { memset(&profiles, 0, sizeof(profiles)); profiles.version = WIFI_PROFILE_VERSION; }
        else if (loaded != ESP_OK || length != sizeof(profiles) || !wifi_profiles_valid(&profiles)) {
            storage_error = ESP_ERR_INVALID_STATE;
            memset(&profiles, 0, sizeof(profiles)); profiles.version = WIFI_PROFILE_VERSION;
        }
    }
    sync_profile_names();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    station = esp_netif_create_default_wifi_sta();
    ap = esp_netif_create_default_wifi_ap();
    if (!station || !ap) return ESP_ERR_NO_MEM;
    esp_netif_set_hostname(station, "pocketgba");
    ESP_ERROR_CHECK(esp_netif_dhcps_stop(ap));
    esp_netif_ip_info_t ip = {0};
    ip.ip.addr = ip.gw.addr = ESP_IP4TOADDR(192, 168, 4, 1);
    ip.netmask.addr = ESP_IP4TOADDR(255, 255, 255, 0);
    ESP_ERROR_CHECK(esp_netif_set_ip_info(ap, &ip));
    ESP_ERROR_CHECK(esp_netif_dhcps_start(ap));
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, event, NULL, &wifi_events));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, event, NULL, &ip_events));
    wifi_config_t config = { .ap = {
        .ssid = APP_WIFI_SSID, .ssid_len = sizeof(APP_WIFI_SSID) - 1,
        .password = APP_WIFI_PASSWORD, .channel = APP_WIFI_CHANNEL,
        .max_connection = APP_WIFI_MAX_CLIENTS, .authmode = WIFI_AUTH_WPA2_PSK
    }};
    ESP_ERROR_CHECK(esp_wifi_set_mode(profiles.count ? WIFI_MODE_APSTA : WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &config));
    running = true; request = REQUEST_NONE; got_ip = disconnected = scan_done = false;
    ESP_ERROR_CHECK(esp_wifi_start());
    lock();
    state.ap_active = !profiles.count;
    if (profiles.count) {
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
        auto_connect = true; auto_index = 0; begin_join(&profiles.items[0]);
    } else setup_ap(storage_error == ESP_OK ? "Setup hotspot ready / add a 2.4 GHz network" : "Saved Wi-Fi unavailable / settings not erased");
    unlock();
    return ESP_OK;
}

void wifi_get_status(wifi_status_t *status)
{
    lock(); *status = state; unlock();
}

static esp_err_t queue(request_t action, const wifi_profile_t *profile, unsigned index)
{
    if (!rom_network_changes_allowed()) return ESP_ERR_INVALID_STATE;
    lock();
    esp_err_t err = ESP_OK;
    if (!running || request != REQUEST_NONE || (state.busy && action != REQUEST_SETUP)) err = ESP_ERR_INVALID_STATE;
    else if (action == REQUEST_JOIN) {
        wifi_profiles_t next = profiles;
        if (storage_error != ESP_OK) err = storage_error;
        else if (!wifi_profiles_put(&next, profile)) err = ESP_ERR_NO_MEM;
    } else if (action == REQUEST_FORGET && index >= profiles.count) err = ESP_ERR_NOT_FOUND;
    if (err == ESP_OK) {
        request = action; pending_index = index;
        if (profile) pending_profile = *profile;
        state.busy = true; state.revision++;
    }
    unlock(); return err;
}

esp_err_t wifi_request_connect(const char *ssid, const char *password)
{
    if (!wifi_credentials_valid(ssid, password)) return ESP_ERR_INVALID_ARG;
    wifi_profile_t profile = {0};
    memcpy(profile.ssid, ssid, strlen(ssid)); memcpy(profile.password, password, strlen(password));
    esp_err_t err = queue(REQUEST_JOIN, &profile, 0);
    memset(&profile, 0, sizeof(profile)); return err;
}
esp_err_t wifi_request_saved(unsigned index)
{
    lock();
    wifi_profile_t profile = {0}; bool valid = index < profiles.count;
    if (valid) profile = profiles.items[index];
    unlock();
    esp_err_t err = valid ? queue(REQUEST_JOIN, &profile, 0) : ESP_ERR_NOT_FOUND;
    memset(&profile, 0, sizeof(profile)); return err;
}
esp_err_t wifi_request_forget(unsigned index) { return queue(REQUEST_FORGET, NULL, index); }
esp_err_t wifi_request_scan(void) { return queue(REQUEST_SCAN, NULL, 0); }
esp_err_t wifi_request_setup(void) { return queue(REQUEST_SETUP, NULL, 0); }

void wifi_poll(void)
{
    lock();
    if (!running) { unlock(); return; }
    int64_t now = esp_timer_get_time();
    request_t action = request; request = REQUEST_NONE;
    if (action == REQUEST_SETUP) setup_ap("Setup hotspot ready / saved networks kept");
    if (action == REQUEST_JOIN) { auto_connect = false; begin_join(&pending_profile); memset(&pending_profile, 0, sizeof(pending_profile)); }
    if (action == REQUEST_FORGET) {
        wifi_profiles_t next = profiles;
        bool current = pending_index < profiles.count && state.connected && !strcmp(profiles.items[pending_index].ssid, state.ssid);
        bool removed = wifi_profiles_remove(&next, pending_index);
        esp_err_t err = removed ? persist(&next) : ESP_ERR_NOT_FOUND;
        state.busy = false;
        if (err == ESP_OK && current) setup_ap("Network forgotten / setup hotspot ready");
        else notice(err == ESP_OK ? "Network forgotten / games and saves kept" : "Could not save Wi-Fi changes / reset to retry");
    }
    if (action == REQUEST_SCAN) {
        scan_done = false;
        esp_err_t err = esp_wifi_set_mode(state.ap_active ? WIFI_MODE_APSTA : WIFI_MODE_STA);
        wifi_scan_config_t config = {0};
        if (err == ESP_OK) err = esp_wifi_scan_start(&config, false);
        state.scanning = err == ESP_OK; state.busy = state.scanning;
        notice(err == ESP_OK ? "Scanning nearby 2.4 GHz networks" : "Scan failed / try again");
        deadline = now + 10 * 1000000LL;
    }
    if (scan_done && state.scanning) {
        scan_done = false;
        uint16_t count = 24;
        wifi_ap_record_t *records = heap_caps_calloc(count, sizeof(*records), MALLOC_CAP_SPIRAM);
        esp_err_t err = records ? esp_wifi_scan_get_ap_records(&count, records) : ESP_ERR_NO_MEM;
        state.scan_count = 0;
        if (err == ESP_OK) for (unsigned i = 0; i < count && state.scan_count < WIFI_SCAN_MAX; i++) {
            const char *ssid = (const char *)records[i].ssid;
            if (!*ssid) continue;
            bool duplicate = false;
            for (unsigned j = 0; j < state.scan_count; j++) if (!strcmp(state.networks[j].ssid, ssid)) duplicate = true;
            if (duplicate) continue;
            wifi_network_t *network = &state.networks[state.scan_count++];
            snprintf(network->ssid, sizeof(network->ssid), "%s", ssid);
            network->rssi = records[i].rssi; network->open = records[i].authmode == WIFI_AUTH_OPEN;
            network->supported = network->open || records[i].authmode == WIFI_AUTH_WPA2_PSK || records[i].authmode == WIFI_AUTH_WPA_WPA2_PSK || records[i].authmode == WIFI_AUTH_WPA2_WPA3_PSK;
        }
        free(records);
        if (err != ESP_OK) esp_wifi_clear_ap_list();
        state.busy = state.scanning = false; deadline = 0;
        if (state.ap_active && !state.connected) esp_wifi_set_mode(WIFI_MODE_AP);
        notice(err == ESP_OK ? "Scan ready / choose a network" : "Scan unavailable / enter the name manually");
    }
    if (got_ip) {
        got_ip = false;
        wifi_ap_record_t actual;
        if (state.busy && !state.scanning && esp_wifi_sta_get_ap_info(&actual) == ESP_OK &&
            !strcmp((const char *)actual.ssid, joining.ssid)) {
            disconnected = false; state.connected = true; state.busy = state.scanning = false; deadline = 0;
            snprintf(state.ip, sizeof(state.ip), IPSTR, IP2STR(&received_ip.ip));
            wifi_profiles_t next = profiles;
            esp_err_t saved = wifi_profiles_put(&next, &joining) ? persist(&next) : ESP_ERR_INVALID_STATE;
            notice(saved == ESP_OK ? "Connected / network remembered" : "Connected / could not remember network");
            ESP_LOGI("wifi", "Connected to %s at http://%s", state.ssid, state.ip);
            ap_stop_at = state.ap_active ? now + 10 * 1000000LL : 0;
            memset(&joining, 0, sizeof(joining));
        }
    }
    if (disconnected && !state.connected && now < ignore_disconnect_until) disconnected = false;
    if (state.connected && disconnected) {
        disconnected = false; state.connected = false;
        if (profiles.count) { auto_connect = true; auto_index = 0; begin_join(&profiles.items[0]); }
        else setup_ap("Connection lost / setup hotspot ready");
    } else if (state.busy && !state.scanning && action == REQUEST_NONE &&
               (disconnected || (deadline && now >= deadline))) {
        disconnected = false;
        if (auto_connect && ++auto_index < profiles.count) begin_join(&profiles.items[auto_index]);
        else { memset(&joining, 0, sizeof(joining)); setup_ap("Could not connect / saved networks kept"); }
    }
    if (state.scanning && deadline && now >= deadline) {
        esp_wifi_scan_stop(); state.busy = state.scanning = false; deadline = 0;
        if (state.ap_active && !state.connected) esp_wifi_set_mode(WIFI_MODE_AP);
        notice("Scan timed out / enter the name manually");
    }
    if (state.connected && ap_stop_at && now >= ap_stop_at) {
        if (esp_wifi_set_mode(WIFI_MODE_STA) == ESP_OK) { state.ap_active = false; state.revision++; }
        ap_stop_at = 0;
    }
    unlock();
}

void wifi_stop(void)
{
    lock(); running = false; unlock();
    esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_events);
    esp_event_handler_instance_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, ip_events);
    ESP_ERROR_CHECK(esp_wifi_stop()); ESP_ERROR_CHECK(esp_wifi_deinit());
    esp_netif_destroy_default_wifi(station); esp_netif_destroy_default_wifi(ap);
    station = ap = NULL;
    ESP_ERROR_CHECK(esp_event_loop_delete_default());
    if (storage_open) nvs_close(storage);
    memset(&profiles, 0, sizeof(profiles)); memset(&joining, 0, sizeof(joining)); memset(&pending_profile, 0, sizeof(pending_profile));
}
