/* 1. Standard C Library Headers */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

/* 2. FreeRTOS Headers */
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/projdefs.h"
#include "freertos/idf_additions.h"
#include "portmacro.h"

/* 3. ESP-IDF Platform Headers */
#include "nvs.h"
#include "nvs_flash.h"
#include "esp_system.h"
#include "esp_err.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "esp_netif.h"
#include "esp_netif_types.h"

/* 4. Networking and Protocol Headers */
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "esp_wifi_types_generic.h"
#include "esp_event.h"
#include "esp_event_base.h"
#include "esp_http_server.h"
#include "http_parser.h"

/* 5. Logging (Macros defined before header) */
#define LOG_LOCAL_LEVEL ESP_LOG_VERBOSE
#include "esp_log.h"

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
        ESP_LOGI(TAG, "finished ws handshake on sync branch");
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

typedef struct {
    httpd_handle_t handle;
    int socketfd;
    char *payload;
} async_client_t;

static async_client_t connected_clients[MAX_CONNECTIONS] = {};
static SemaphoreHandle_t connected_clients_mutex;

static void send_async_callback(void *arg) {
    async_client_t *client = (async_client_t *)arg;
    char *data = client->payload;
    httpd_handle_t hd = client->handle;
    int fd = client->socketfd;

    httpd_ws_frame_t pkt;
    memset(&pkt, 0, sizeof(httpd_ws_frame_t));
    pkt.payload = (uint8_t *)data;
    pkt.len = strlen(data);
    pkt.type = HTTPD_WS_TYPE_TEXT;

    httpd_ws_send_frame_async(hd, fd, &pkt);
    free(client);
}

static void broadcast(const char *msg) {
    if (xSemaphoreTake(connected_clients_mutex, portMAX_DELAY)) {
        for (int i = 0; i < MAX_CONNECTIONS; i++) {
            async_client_t selected_client = connected_clients[i];
            if (selected_client.handle != NULL &&
                selected_client.socketfd != -1) {
                async_client_t *client = malloc(sizeof(async_client_t));
                client->handle = selected_client.handle;
                client->socketfd = selected_client.socketfd;
                client->payload = strdup(msg);

                esp_err_t ret = httpd_queue_work(client->handle,
                                                 send_async_callback, client);

                if (ret != ESP_OK) {
                    free(client->payload);
                    free(client);
                }
            }
        }
        xSemaphoreGive(connected_clients_mutex);

        return;
    }
}

static esp_err_t ws_async_handler(httpd_req_t *req) {
    if (req->method == HTTP_GET) {
        ESP_LOGI(TAG, "finished ws handshake on async branch");
        int sfd = httpd_req_to_sockfd(req);
        async_client_t new_client = {
            .handle = req->handle,
            .socketfd = sfd,
        };

        if (xSemaphoreTake(connected_clients_mutex, portMAX_DELAY)) {
            for (int i = 0; i < MAX_CONNECTIONS; i++) {
                if (connected_clients[i].handle == NULL ||
                    connected_clients[i].socketfd == -1) {
                    connected_clients[i] = new_client;
                    ESP_LOGI(TAG,
                             "added new socket on async branch; socketfd=%d",
                             new_client.socketfd);
                    break;
                }
            }
            xSemaphoreGive(connected_clients_mutex);
            return ESP_OK;
        }
    }

    return ESP_OK;
}

static void on_socket_client_disconnect(void *arg, esp_event_base_t base,
                                        int32_t event_id, void *event_data) {
    int fd = *((int *)event_data);

    ESP_LOGI(TAG, "client disconnected with socketfd=%d", fd);

    if (xSemaphoreTake(connected_clients_mutex, portMAX_DELAY)) {
        for (int i = 0; i < MAX_CONNECTIONS; i++) {
            if (connected_clients[i].socketfd == fd) {
                connected_clients[i] = (async_client_t){
                    .socketfd = -1,
                    .handle = NULL,
                };
                ESP_LOGI(TAG, "removed client from table on index=%d", i);
                break;
            }
        }
        xSemaphoreGive(connected_clients_mutex);
    }
}

static void simulate_sending_async_data() {
    while (1) {
        char msg[64];
        float random_num = (float)(esp_random() % 100);
        snprintf(msg, sizeof(msg), "%s; time=%f", "Hello from async branch",
                 random_num);
        broadcast(msg);
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}

static httpd_uri_t ws_route = {
    .method = HTTP_GET,
    .uri = "/",
    .handler = ws_handler,
    .user_ctx = NULL,
    .is_websocket = true,
};

static httpd_uri_t ws_async_route = {
    .method = HTTP_GET,
    .uri = "/async",
    .handler = ws_async_handler,
    .user_ctx = NULL,
    .is_websocket = true,
};

static httpd_handle_t server_handle;
void setup_http_server(void) {
    httpd_config_t httpd_config = HTTPD_DEFAULT_CONFIG();
    ESP_ERROR_CHECK(httpd_start(&server_handle, &httpd_config));

    httpd_register_uri_handler(server_handle, &ws_route);
    httpd_register_uri_handler(server_handle, &ws_async_route);
    esp_event_handler_register(ESP_HTTP_SERVER_EVENT,
                               HTTP_SERVER_EVENT_DISCONNECTED,
                               &on_socket_client_disconnect, NULL);
}

void cleanup(void) { ESP_ERROR_CHECK(httpd_stop(server_handle)); }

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
    connected_clients_mutex = xSemaphoreCreateMutex();
    xTaskCreate(simulate_sending_async_data, "simulate_async_data", 2048, NULL,
                5, NULL);

    esp_register_shutdown_handler(cleanup);
}