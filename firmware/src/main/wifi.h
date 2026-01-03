#pragma once

#include "config.h"
#include "secrets.h"

#include <cstring>
#include <cstdio>

#include <esp_err.h>

#include <esp_app_desc.h>
#include <esp_event.h>
#include <esp_http_server.h>
#include <esp_log.h>
#include <esp_netif.h>
#include <esp_ota_ops.h>
#include <esp_wifi.h>
#include <nvs_flash.h>

// Define secrets in secrets.h

#ifdef __cplusplus
extern "C" {
#endif
// init Wi‑Fi(station mode), connection
// init NVS, esp_netif and register internal event handlers
esp_err_t wifi_init_sta(const char *ssid, const char *password, const char *hostname);

#ifdef __cplusplus
}
#endif