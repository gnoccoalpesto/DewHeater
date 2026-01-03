#include <stdio.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "config.h"
#include "defaults.h"
#include "wifi.h"
#include "alpaca.h"
#if DEBUG
#include "dew_debugger.h"
#endif

void setup()
{
#if DEBUG
  // Delay to allow the serial monitor to connect
  vTaskDelay(pdMS_TO_TICKS(5000));
#endif

  // Initialize WiFi (NVS, netif, event loop and STA) and set hostname
  ESP_ERROR_CHECK(wifi_init_sta(WIFI_SSID, WIFI_PASSWORD, HOSTNAME));

  esp_app_desc_t desc;
  ESP_ERROR_CHECK(esp_ota_get_partition_description(
      esp_ota_get_running_partition(), &desc));

  httpd_config_t config = HTTPD_DEFAULT_CONFIG();

  // ALPACA PORT OVERRIDE HERE
  config.server_port = ALPACA_TCP_PORT;

  config.stack_size = 8192;
  config.max_uri_handlers = 64; // Default is 8, adjust to handle routes
  config.uri_match_fn = httpd_uri_match_wildcard; // allow wildcard URIs like /api/v1/dewstrip/*

  httpd_handle_t esp_http_server;
  ESP_ERROR_CHECK(httpd_start(&esp_http_server, &config));

  // Start Alpaca services (HTTP handlers + UDP discovery)
  ESP_ERROR_CHECK(alpaca_start(esp_http_server, (uint16_t)config.server_port));

  ESP_LOGI(TAG, "Starting Discovery server");

#if DEBUG
  start_dew_debugger();
#endif
}

extern "C" void app_main(void)
{
  setup();

  while (true)
  {
    vTaskDelay(pdMS_TO_TICKS(1000));
  }
}
