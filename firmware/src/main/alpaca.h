#pragma once

#include "config.h"

#include <esp_err.h>
#include <esp_http_server.h>
#include <stdint.h>


#ifdef __cplusplus
extern "C" {
#endif

// Discovery port is fixed by spec; configurability in cparticular cases
static const uint16_t ALPACA_DISCOVERY_UDP_PORT = ALPACA_UDP_PORT;

// Start Alpaca services
// registers required Management endpoints on the given httpd server handle
// alpaca_http_port must be the TCP port where HTTP APIs are served.
// starts the UDP discovery responder task.
esp_err_t alpaca_start(httpd_handle_t server, uint16_t alpaca_http_port);

#ifdef __cplusplus
}
#endif
