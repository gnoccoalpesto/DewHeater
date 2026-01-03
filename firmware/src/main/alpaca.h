#pragma once

#include "config.h"
#include <esp_http_server.h>
#include <stdint.h>
#include "dew_control.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs.h>
#include <nvs_flash.h>
#include <esp_system.h>
#include <esp_random.h>
#include <cJSON.h>
#include <cmath>
#include <string>
#include <vector>
#include <esp_event.h>
#include <esp_netif.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>


// Alpaca error codes (from AlpacaErrorConsts.h template)
static const int32_t kAlpacaSuccess = 0x0;
static const int32_t kAlpacaNotImplemented = 0x400;
static const int32_t kAlpacaInvalidValue = 0x401;
static const int32_t kAlpacaNotConnected = 0x407;

#ifdef __cplusplus
extern "C" {
#endif

// Discovery port is fixed by spec; configurability in cparticular cases
static const uint16_t ALPACA_DISCOVERY_UDP_PORT = ALPACA_UDP_PORT;

// Start Alpaca services
// registers required Management endpoints on the given httpd server handle
// alpaca_http_port must be the TCP port where HTTP APIs are served.
// starts the UDP discovery responder task.
// esp_err_t alpaca_start(httpd_handle_t server, uint16_t alpaca_http_port);
void alpaca_start();

#ifdef __cplusplus
}
#endif
