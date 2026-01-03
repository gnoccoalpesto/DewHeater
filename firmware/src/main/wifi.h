#pragma once

#include "config.h"
#include "secrets.h"
#include <cstring>
#include <cstdio>
#include <esp_app_desc.h>
#include <esp_event.h>
#include <esp_http_server.h>
#include <esp_netif.h>
#include <esp_ota_ops.h>
#include <esp_wifi.h>
#include <nvs_flash.h>

// Define secrets in secrets.h

#ifdef __cplusplus
extern "C" {
#endif

// TODO do i need it here since internal?
// init Wi‑Fi(station mode), connection
// init NVS, esp_netif and register internal event handlers
esp_err_t wifi_init_sta(const char *ssid, const char *password, const char *hostname);

// void wifi_setup();
void wifi_connect();
// void wifi_disconnect();
#ifdef __cplusplus
}
#endif
