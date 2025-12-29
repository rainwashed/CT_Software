#include "esp_err.h"
#include "esp_event_base.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_types.h"
#include "esp_wifi_default.h"
#include "esp_wifi_types_generic.h"
#include "http_parser.h"
#include "nvs.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define LOG_LOCAL_LEVEL ESP_LOG_VERBOSE
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_mac.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"

#define WIFI_SSID "test"
#define WIFI_PASSWORD "password123"
#define MAX_CONNECTIONS 2

static const char *TAG = "ws_echo_server";

static void wifi_event_handler(void *arg, esp_event_base_t event_base,
                               int32_t event_id, void *event_data) {
    if (event_id == WIFI_EVENT_AP_STACONNECTED) {
        wifi_event_ap_staconnected_t *event =
            (wifi_event_ap_staconnected_t *)event_data;
        ESP_LOGI(TAG, "station " MACSTR " join, AID=%d", MAC2STR(event->mac),
                 event->aid);
    } else if (event_id == WIFI_EVENT_AP_STADISCONNECTED) {
        wifi_event_ap_stadisconnected_t *event =
            (wifi_event_ap_stadisconnected_t *)event_data;
        ESP_LOGI(TAG, "station " MACSTR " leave, AID=%d, reason=%d",
                 MAC2STR(event->mac), event->aid, event->reason);
    }
}

const esp_event_handler_instance_t event_handle;

void setup_wifi(void) {
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_ap();

    wifi_init_config_t wifi_init_config = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&wifi_init_config));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL, event_handle));

    wifi_config_t wifi_config = {.ap = {
                                     .ssid = WIFI_SSID,
                                     .ssid_len = strlen(WIFI_SSID),
                                     .password = WIFI_PASSWORD,
                                     .authmode = WIFI_AUTH_WPA2_PSK,
                                     .pmf_cfg = {.required = true},
                                     .max_connection = MAX_CONNECTIONS,
                                 }};

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_LOGI(TAG,
             "setup_wifi finished. SSID:%s; password:%s; max_con=%d; ip=%s",
             WIFI_SSID, WIFI_PASSWORD, MAX_CONNECTIONS, "192.168.4.1");
}

static esp_err_t ws_handler(httpd_req_t *req) {
    if (req->method == HTTP_GET) {
        ESP_LOGI(TAG, "finished ws handshake");
        return ESP_OK;
    }

    uint8_t recv_buf[64];
    httpd_ws_frame_t ws_pkt_rec = {
        .payload = recv_buf,
        .type = HTTPD_WS_TYPE_TEXT,
    };
    ESP_ERROR_CHECK(httpd_ws_recv_frame(req, &ws_pkt_rec, sizeof(recv_buf)));

    ESP_LOGI(TAG, "recv_buf=%s", recv_buf);

    const char *msg = "Hello websocket!";
    time_t unix_time = time(NULL);
    char msg_buffer[strlen(msg) + 32];
    snprintf(msg_buffer, sizeof(msg_buffer), "%s; time=%lld", msg,
             (long long)unix_time);

    ESP_LOGI(TAG, "msg_buffer=%s; expected='%s; time=%lld'", msg_buffer, msg,
             unix_time);

    httpd_ws_frame_t ws_pkt = {
        .type = HTTPD_WS_TYPE_TEXT,
        .final = true,
        .payload = (uint8_t *)msg_buffer,
        .len = strlen(msg_buffer),
    };

    ESP_ERROR_CHECK(httpd_ws_send_frame(req, &ws_pkt));

    return ESP_OK;
}

static esp_err_t ws_async_handler(httpd_req_t *req) { return ESP_OK; }

static httpd_uri_t ws_route = {
    .method = HTTP_GET,
    .uri = "/",
    .handler = ws_handler,
    .user_ctx = NULL,
    .is_websocket = true,
};

/* static httpd_uri_t ws_route = {
  .method = HTTP_GET,
  .uri = "/",
  .handler = ws_async_handler,
  .user_ctx = NULL,
  .is_websocket = true,
};

 */
static httpd_handle_t server_handle;
void setup_http_server(void) {
    httpd_config_t httpd_config = HTTPD_DEFAULT_CONFIG();
    ESP_ERROR_CHECK(httpd_start(&server_handle, &httpd_config));

    httpd_register_uri_handler(server_handle, &ws_route);
}

void app_main(void) {
    esp_err_t nvs_flash_err = nvs_flash_init();
    if (nvs_flash_err == ESP_ERR_NVS_NO_FREE_PAGES ||
        nvs_flash_err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        nvs_flash_err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(nvs_flash_err);

    ESP_LOGI(TAG, "Hello World!");
    setup_wifi();
    setup_http_server();
}