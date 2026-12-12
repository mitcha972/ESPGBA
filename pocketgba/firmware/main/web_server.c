#include <stdlib.h>
#include <string.h>
#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lwip/sockets.h"
#include "config.h"
#include "rom.h"
#include "web_server.h"
#include "wifi.h"
#include "progress.h"

extern const unsigned char index_start[] asm("_binary_index_html_start");
extern const unsigned char index_end[] asm("_binary_index_html_end");
extern const unsigned char wifi_start_html[] asm("_binary_wifi_html_start");
extern const unsigned char wifi_end_html[] asm("_binary_wifi_html_end");
static httpd_handle_t server;
static TaskHandle_t home_task;
static uint8_t *upload_buffer;
static bool launch_pending;
static portMUX_TYPE launch_lock = portMUX_INITIALIZER_UNLOCKED;
bool web_server_take_launch(void)
{
    portENTER_CRITICAL(&launch_lock); bool value = launch_pending; launch_pending = false; portEXIT_CRITICAL(&launch_lock); return value;
}

static esp_err_t socket_open(httpd_handle_t handle, int fd)
{
    /* HTTPD sends custom header fields in several small writes. Flush each
     * promptly instead of leaving a partial HTTP header waiting on Nagle. */
    int no_delay = 1;
    return setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &no_delay, sizeof(no_delay)) == 0 ? ESP_OK : ESP_FAIL;
}


static esp_err_t error_response(httpd_req_t *req, const char *status, const char *message)
{
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "Connection", "close");
    /* IDF flushes custom errors with TCP_NODELAY before the socket closes.
     * Without this, unread upload bytes can reset a buffered error response. */
    httpd_resp_send_custom_err(req, status, message);
    /* Close the socket: rejected uploads can still have an unread request body. */
    return ESP_FAIL;
}

static esp_err_t index_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, (const char *)index_start, index_end - index_start - 1);
}

static esp_err_t wifi_page_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, (const char *)wifi_start_html, wifi_end_html - wifi_start_html - 1);
}

static esp_err_t play_handler(httpd_req_t *req)
{
    char text[16]; uint32_t id;
    if (req->content_len || httpd_req_get_hdr_value_str(req, "X-ROM-ID", text, sizeof(text)) != ESP_OK || !rom_parse_id(text, &id))
        return error_response(req, "400 Bad Request", "Choose a valid game ID.");
    if (rom_request_game_boot(id) != ESP_OK) return error_response(req, "409 Conflict", "Launch blocked. Wait for uploads to finish.");
    httpd_resp_set_type(req, "text/plain"); httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t err = httpd_resp_sendstr(req, "Launching on the console. Wi-Fi turns off during gameplay.");
    portENTER_CRITICAL(&launch_lock); launch_pending = true; portEXIT_CRITICAL(&launch_lock);
    xTaskNotifyGive(home_task);
    return err;
}

static esp_err_t save_download_handler(httpd_req_t *req)
{
    char query[24], text[16]; uint32_t id;
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK ||
        httpd_query_key_value(query, "id", text, sizeof(text)) != ESP_OK || !rom_parse_id(text, &id))
        return error_response(req, "400 Bad Request", "Choose a saved game's ID.");
    rom_library_t library; rom_get_library(&library);
    progress_key_t key = {0};
    for (unsigned i = 0; i < library.count; i++) if (library.games[i].id == id)
        key = (progress_key_t){.crc = library.games[i].crc, .size = library.games[i].size};
    progress_info_t info;
    if (!key.size || progress_get_info(key, PROGRESS_STATE, &info) != ESP_OK)
        return error_response(req, "404 Not Found", "No saved state for this game.");
    uint8_t *data = heap_caps_malloc(info.size, MALLOC_CAP_SPIRAM);
    if (!data) return error_response(req, "503 Service Unavailable", "Not enough memory to export the state.");
    esp_err_t err = progress_get(key, PROGRESS_STATE, info.schema, data, info.size);
    if (err != ESP_OK) { free(data); return error_response(req, "500 Internal Server Error", "Saved state failed verification."); }
    /* PGST v1, eight little-endian uint32 fields, then the verified snapshot. */
    uint32_t header[] = {0x54534750, 1, key.crc, key.size, info.schema, info.size, info.crc, 0};
    char filename[80]; snprintf(filename, sizeof(filename), "attachment; filename=\"PocketGBA-%lu.pgstate\"", (unsigned long)id);
    httpd_resp_set_type(req, "application/octet-stream");
    httpd_resp_set_hdr(req, "Content-Disposition", filename); httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    err = httpd_resp_send_chunk(req, (const char *)header, sizeof(header));
    for (size_t offset = 0; err == ESP_OK && offset < info.size;) {
        size_t count = info.size - offset; if (count > 4096) count = 4096;
        err = httpd_resp_send_chunk(req, (const char *)data + offset, count); offset += count;
    }
    if (err == ESP_OK) err = httpd_resp_send_chunk(req, NULL, 0);
    free(data); return err;
}

static esp_err_t wifi_status_handler(httpd_req_t *req)
{
    wifi_status_t status; wifi_get_status(&status);
    cJSON *json = cJSON_CreateObject();
    cJSON *profiles_json = json ? cJSON_AddArrayToObject(json, "profiles") : NULL;
    cJSON *networks = json ? cJSON_AddArrayToObject(json, "networks") : NULL;
    bool ok = profiles_json && networks && cJSON_AddBoolToObject(json, "connected", status.connected) &&
        cJSON_AddBoolToObject(json, "ap", status.ap_active) && cJSON_AddBoolToObject(json, "busy", status.busy) &&
        cJSON_AddBoolToObject(json, "scanning", status.scanning) && cJSON_AddStringToObject(json, "ssid", status.ssid) &&
        cJSON_AddStringToObject(json, "ip", status.ip) && cJSON_AddStringToObject(json, "notice", status.notice);
    for (unsigned i = 0; ok && i < status.profile_count; i++) {
        cJSON *name = cJSON_CreateString(status.profiles[i]);
        if (!name || !cJSON_AddItemToArray(profiles_json, name)) { cJSON_Delete(name); ok = false; }
    }
    for (unsigned i = 0; ok && i < status.scan_count; i++) {
        wifi_network_t *network = &status.networks[i];
        cJSON *item = cJSON_CreateObject();
        if (!item || !cJSON_AddStringToObject(item, "ssid", network->ssid) ||
            !cJSON_AddNumberToObject(item, "rssi", network->rssi) || !cJSON_AddBoolToObject(item, "open", network->open) ||
            !cJSON_AddBoolToObject(item, "supported", network->supported) || !cJSON_AddItemToArray(networks, item)) {
            cJSON_Delete(item); ok = false;
        }
    }
    char *body = ok ? cJSON_PrintUnformatted(json) : NULL;
    cJSON_Delete(json);
    if (!body) return error_response(req, "500 Internal Server Error", "Cannot read Wi-Fi settings.");
    /* Passwords never appear in the public status structure or response. */
    httpd_resp_set_type(req, "application/json"); httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t err = httpd_resp_sendstr(req, body); free(body); return err;
}

static esp_err_t wifi_action_handler(httpd_req_t *req)
{
    char type[40], body[256];
    if (req->content_len <= 0 || req->content_len >= sizeof(body) ||
        httpd_req_get_hdr_value_str(req, "Content-Type", type, sizeof(type)) != ESP_OK || strcmp(type, "application/json"))
        return error_response(req, "400 Bad Request", "Send a small JSON Wi-Fi request.");
    size_t received = 0, length = req->content_len;
    while (received < length) {
        int count = httpd_req_recv(req, body + received, length - received);
        if (count <= 0) { memset(body, 0, sizeof(body)); return error_response(req, "408 Request Timeout", "Wi-Fi request interrupted."); }
        received += count;
    }
    body[length] = 0;
    bool invalid = memchr(body, 0, length) != NULL;
    /* Reject decoded NUL rather than letting a credential silently truncate.
     * Escaped literal backslashes remain valid (e.g. a password containing \u0000). */
    for (size_t i = 0; i + 1 < length; i++) if (body[i] == '\\') {
        i++;
        if (body[i] == 'u' && i + 4 < length && !strncmp(body + i + 1, "0000", 4)) invalid = true;
    }
    cJSON *json = invalid ? NULL : cJSON_ParseWithLengthOpts(body, length + 1, NULL, true);
    cJSON *action = json ? cJSON_GetObjectItemCaseSensitive(json, "action") : NULL;
    esp_err_t err = ESP_ERR_INVALID_ARG;
    if (cJSON_IsString(action)) {
        cJSON *ssid = cJSON_GetObjectItemCaseSensitive(json, "ssid"), *password = cJSON_GetObjectItemCaseSensitive(json, "password");
        cJSON *index = cJSON_GetObjectItemCaseSensitive(json, "index");
        if (!strcmp(action->valuestring, "connect") && cJSON_IsString(ssid) && cJSON_IsString(password)) err = wifi_request_connect(ssid->valuestring, password->valuestring);
        else if (!strcmp(action->valuestring, "scan")) err = wifi_request_scan();
        else if (!strcmp(action->valuestring, "setup")) err = wifi_request_setup();
        else if (cJSON_IsNumber(index) && index->valueint >= 1 && index->valueint <= WIFI_PROFILE_MAX && index->valuedouble == index->valueint) {
            if (!strcmp(action->valuestring, "saved")) err = wifi_request_saved(index->valueint - 1);
            if (!strcmp(action->valuestring, "forget")) err = wifi_request_forget(index->valueint - 1);
        }
    }
    cJSON_Delete(json); memset(body, 0, sizeof(body));
    if (err != ESP_OK) return error_response(req, err == ESP_ERR_INVALID_ARG ? "400 Bad Request" : "409 Conflict",
        err == ESP_ERR_INVALID_ARG ? "Use a 1-32 byte network name and an 8-63 character password, or empty for open Wi-Fi." :
        err == ESP_ERR_NO_MEM ? "Four networks are saved. Forget one before adding another." : "Wi-Fi is busy or unavailable. Wait for uploads or connection attempts to finish.");
    httpd_resp_set_status(req, "202 Accepted"); httpd_resp_set_type(req, "text/plain");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, "Wi-Fi request accepted. Watch the console for the connection address.");
}

static esp_err_t status_handler(httpd_req_t *req)
{
    rom_library_t library;
    rom_get_library(&library);
    cJSON *json = cJSON_CreateObject();
    cJSON *games = json ? cJSON_AddArrayToObject(json, "games") : NULL;
    if (!games) { cJSON_Delete(json); return error_response(req, "500 Internal Server Error", "Cannot read library."); }
    if (!cJSON_AddNumberToObject(json, "capacity", library.capacity) ||
        !cJSON_AddNumberToObject(json, "used", library.used) ||
        !cJSON_AddNumberToObject(json, "free", library.free) ||
        !cJSON_AddNumberToObject(json, "largest_free", library.largest_free) ||
        !cJSON_AddNumberToObject(json, "block_size", library.block_size) ||
        !cJSON_AddNumberToObject(json, "max_games", ROM_MAX_GAMES) ||
        !cJSON_AddBoolToObject(json, "uploading", library.uploading) ||
        !cJSON_AddBoolToObject(json, "locked", library.locked)) {
        cJSON_Delete(json);
        return error_response(req, "500 Internal Server Error", "Not enough memory to read library.");
    }
    for (unsigned i = 0; i < library.count; i++) {
        cJSON *game = cJSON_CreateObject();
        if (!game || !cJSON_AddNumberToObject(game, "id", library.games[i].id) ||
            !cJSON_AddStringToObject(game, "name", library.games[i].name) ||
            !cJSON_AddNumberToObject(game, "size", library.games[i].size) ||
            !cJSON_AddBoolToObject(game, "has_state", progress_exists((progress_key_t){library.games[i].crc, library.games[i].size}, PROGRESS_STATE)) || !cJSON_AddItemToArray(games, game)) {
            cJSON_Delete(game); cJSON_Delete(json);
            return error_response(req, "500 Internal Server Error", "Cannot read library.");
        }
    }
    char *body = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);
    if (!body) {
        return error_response(req, "500 Internal Server Error", "Not enough memory to read ROM status.");
    }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t err = httpd_resp_send(req, body, HTTPD_RESP_USE_STRLEN);
    free(body);
    return err;
}

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool decode_name(const char *source, char *name)
{
    size_t length = 0;
    while (*source) {
        unsigned char c = (unsigned char)*source++;
        if (c == '%') {
            if (!source[0] || !source[1]) return false;
            int high = hex_digit(source[0]), low = hex_digit(source[1]);
            if (high < 0 || low < 0) return false;
            c = (high << 4) | low;
            source += 2;
        }
        if (!c || length >= APP_ROM_NAME_LENGTH - 1) return false;
        name[length++] = c;
    }
    name[length] = 0;
    return true;
}

static esp_err_t upload_handler(httpd_req_t *req)
{
    if (req->content_len > rom_capacity()) {
        return error_response(req, "413 Content Too Large", "ROM exceeds the flash partition capacity (normally 8 MiB).");
    }
    if (req->content_len < 0xc0) {
        return error_response(req, "400 Bad Request", "The ROM is empty or too small to contain a GBA header.");
    }
    char content_type[40];
    if (httpd_req_get_hdr_value_str(req, "Content-Type", content_type, sizeof(content_type)) != ESP_OK ||
        strcmp(content_type, "application/octet-stream")) {
        return error_response(req, "415 Unsupported Media Type", "Send the raw .gba file as application/octet-stream.");
    }
    char encoded[APP_ROM_NAME_LENGTH * 3];
    char name[APP_ROM_NAME_LENGTH];
    if (httpd_req_get_hdr_value_str(req, "X-ROM-Name", encoded, sizeof(encoded)) != ESP_OK ||
        !decode_name(encoded, name)) {
        return error_response(req, "400 Bad Request", "Invalid or too long ROM filename (maximum 95 UTF-8 bytes).");
    }
    esp_err_t err = rom_upload_begin(name, req->content_len);
    if (err != ESP_OK) {
        const char *status = err == ESP_ERR_NO_MEM ? "507 Insufficient Storage" :
            err == ESP_ERR_INVALID_ARG ? "400 Bad Request" : "409 Conflict";
        const char *message = err == ESP_ERR_NO_MEM ? "Not enough contiguous free storage or library slots. Delete a game first." :
            err == ESP_ERR_NOT_SUPPORTED ? "This filename is already in the library. Delete it first to replace it." :
            err == ESP_ERR_INVALID_ARG ? "Choose a valid .gba filename (no ._ metadata files)." :
            "Library busy or locked. Wait for the upload, or reset the console.";
        return error_response(req, status, message);
    }
    xTaskNotifyGive(home_task);
    size_t remaining = req->content_len;
    int64_t upload_deadline = esp_timer_get_time() + 300000000LL;
    while (remaining) {
        if (esp_timer_get_time() >= upload_deadline) {
            rom_upload_abort();
            return error_response(req, "408 Request Timeout", "Upload exceeded five minutes. Saved games are unchanged.");
        }
        size_t count = remaining < APP_UPLOAD_CHUNK_SIZE ? remaining : APP_UPLOAD_CHUNK_SIZE;
        int received = httpd_req_recv(req, (char *)upload_buffer, count);
        if (received <= 0) {
            rom_upload_abort();
            return error_response(req, received == HTTPD_SOCK_ERR_TIMEOUT ? "408 Request Timeout" : "400 Bad Request",
                                  "Upload interrupted or timed out. Saved games are unchanged; upload again.");
        }
        err = rom_upload_write(upload_buffer, received);
        if (err != ESP_OK) {
            ESP_LOGE("web", "Flash upload failed: %s", esp_err_to_name(err));
            rom_upload_abort();
            return error_response(req, "500 Internal Server Error", "Flash write failed. Saved games are unchanged; upload again.");
        }
        remaining -= received;
    }
    ESP_LOGI("web", "Upload received: %u bytes; verifying flash", (unsigned)req->content_len);
    err = rom_upload_finish();
    if (err != ESP_OK) {
        ESP_LOGE("web", "ROM validation/commit failed: %s", esp_err_to_name(err));
        bool bad_header = err == ESP_ERR_INVALID_CRC || err == ESP_ERR_INVALID_RESPONSE;
        return error_response(req, bad_header ? "400 Bad Request" : "500 Internal Server Error",
                              bad_header ? "Invalid GBA header, header checksum or flash CRC. Upload a compatible .gba file." :
                              "Could not verify or save the complete ROM. Upload again.");
    }
    ESP_LOGI("web", "ROM verified and added to library; staying on home screen");
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    err = httpd_resp_sendstr(req, "Game verified and saved to the library. Select it on the console home screen.");
    xTaskNotifyGive(home_task);
    return err;
}

static esp_err_t delete_handler(httpd_req_t *req)
{
    char header[16];
    if (req->content_len || httpd_req_get_hdr_value_str(req, "X-ROM-ID", header, sizeof(header)) != ESP_OK)
        return error_response(req, "400 Bad Request", "A game ID is required.");
    uint32_t id;
    if (!rom_parse_id(header, &id))
        return error_response(req, "400 Bad Request", "Invalid game ID.");
    esp_err_t err = rom_delete(id);
    if (err != ESP_OK) return error_response(req, err == ESP_ERR_NOT_FOUND ? "404 Not Found" : "409 Conflict", "Game not found, or library busy/locked.");
    xTaskNotifyGive(home_task);
    return httpd_resp_sendstr(req, "Game removed. Storage is available for new uploads.");
}

esp_err_t web_server_start(TaskHandle_t menu_task)
{
    home_task = menu_task;
    launch_pending = false;
    esp_err_t saves = progress_init();
    if (saves != ESP_OK) ESP_LOGW("web", "Save exports unavailable: %s", esp_err_to_name(saves));
    upload_buffer = heap_caps_malloc(APP_UPLOAD_CHUNK_SIZE, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!upload_buffer) {
        return ESP_ERR_NO_MEM;
    }
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.stack_size = 6144;
    config.max_open_sockets = 3;
    config.max_uri_handlers = 9;
    config.lru_purge_enable = true;
    config.recv_wait_timeout = 5;
    config.send_wait_timeout = 5;
    config.open_fn = socket_open;
    esp_err_t err = httpd_start(&server, &config);
    if (err != ESP_OK) {
        free(upload_buffer);
        upload_buffer = NULL;
        return err;
    }
    const httpd_uri_t routes[] = {
        {.uri = "/", .method = HTTP_GET, .handler = index_handler},
        {.uri = "/api/play", .method = HTTP_POST, .handler = play_handler},
        {.uri = "/api/save", .method = HTTP_GET, .handler = save_download_handler},
        {.uri = "/wifi", .method = HTTP_GET, .handler = wifi_page_handler},
        {.uri = "/api/wifi", .method = HTTP_GET, .handler = wifi_status_handler},
        {.uri = "/api/wifi", .method = HTTP_POST, .handler = wifi_action_handler},
        {.uri = "/api/rom", .method = HTTP_GET, .handler = status_handler},
        {.uri = "/api/rom", .method = HTTP_POST, .handler = upload_handler},
        {.uri = "/api/rom", .method = HTTP_DELETE, .handler = delete_handler},
    };
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); i++) {
        err = httpd_register_uri_handler(server, &routes[i]);
        if (err != ESP_OK) {
            web_server_stop();
            return err;
        }
    }
    return ESP_OK;
}

void web_server_stop(void)
{
    if (server) {
        httpd_stop(server);
        server = NULL;
    }
    free(upload_buffer);
    upload_buffer = NULL;
}
