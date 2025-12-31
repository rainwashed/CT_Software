#pragma once

/* 1. Standard C Library Headers */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

/* 2. FreeRTOS Headers */
#include "esp_log_write.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/projdefs.h"
#include "freertos/task.h"
#include "portmacro.h"

/* 3. ESP-IDF Platform Headers */
#include "esp_err.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_netif_types.h"
#include "esp_random.h"
#include "esp_system.h"
#include "nvs.h"
#include "nvs_flash.h"

/* 4. Networking and Protocol Headers */
#include "esp_event.h"
#include "esp_event_base.h"
#include "esp_http_server.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "esp_wifi_types_generic.h"
#include "http_parser.h"

/* 5. Logging (Macros defined before header) */
#define LOG_LOCAL_LEVEL ESP_LOG_VERBOSE
#include "esp_log.h"

#define WIFI_SSID "MySuperAwesomeProject-CT_v1"
#define WIFI_PASSWORD "password123"
#define MAX_CONNECTIONS 2

void setup_wifi(void);
void broadcast(const char *msg);
void setup_http_server(void);
void cleanup(void);