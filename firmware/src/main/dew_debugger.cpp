#include "dew_debugger.h"

#include "config.h"
#include "dew_control.h"

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <esp_log.h>

// Task implementation local to this compilation unit
static void dew_state_debugger_task(void *arg) {
  (void)arg;
  for (;;) {
    ESP_LOGI(TAG, "Dew states: 1=%d 2=%d 3=%d", dew_strip1_on, dew_strip2_on, dew_strip3_on);
    ESP_LOGI(TAG, "Dew power: 1=%d 2=%d 3=%d", dew_strip1_power_percent, dew_strip2_power_percent, dew_strip3_power_percent);
    vTaskDelay(pdMS_TO_TICKS(5000));
  }
  vTaskDelete(NULL);
}

void start_dew_debugger(void) {
  BaseType_t rc = xTaskCreate(dew_state_debugger_task, "dew_state_debug", 2 * 1024, NULL, tskIDLE_PRIORITY + 1, NULL);
  if (rc != pdPASS) {
    ESP_LOGW(TAG, "Failed to create dew_state_debugger_task");
  }
}
