#include <stdio.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "config.h"
#include "wifi.h"
#include "alpaca.h"
#if DEBUG
  #include "dew_debugger.h"
#endif

void esp_start()
{
  esp_app_desc_t desc;
  ESP_ERROR_CHECK(esp_ota_get_partition_description(
      esp_ota_get_running_partition(), &desc));
}

void setup()
{
#if DEBUG
  // Delay to allow the serial monitor to connect
  vTaskDelay(pdMS_TO_TICKS(5000));
#endif

  // Initialize WiFi (NVS, netif, event loop and STA) and set hostname
  wifi_connect();

  esp_start();

  // Start HTTP server with Alpaca handlers
  alpaca_start();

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
