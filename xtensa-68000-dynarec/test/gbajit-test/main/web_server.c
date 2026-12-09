#include <stdlib.h>
#include <string.h>
#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "config.h"
#include "rom.h"
#include "web_server.h"

extern const unsigned char index_start[] asm("_binary_index_html_start");
extern const unsigned char index_end[] asm("_binary_index_html_end");
static httpd_handle_t server;
static TaskHandle_t home_task;
static uint8_t *upload_buffer;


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
            !cJSON_AddNumberToObject(game, "size", library.games[i].size) || !cJSON_AddItemToArray(games, game)) {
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
    upload_buffer = heap_caps_malloc(APP_UPLOAD_CHUNK_SIZE, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!upload_buffer) {
        return ESP_ERR_NO_MEM;
    }
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.stack_size = 6144;
    config.max_open_sockets = 3;
    config.max_uri_handlers = 4;
    config.lru_purge_enable = true;
    config.recv_wait_timeout = 5;
    config.send_wait_timeout = 5;
    esp_err_t err = httpd_start(&server, &config);
    if (err != ESP_OK) {
        free(upload_buffer);
        upload_buffer = NULL;
        return err;
    }
    const httpd_uri_t routes[] = {
        {.uri = "/", .method = HTTP_GET, .handler = index_handler},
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
