// #include "sdkconfig.h"
#include "wifi.h"

#include <esp_app_desc.h>
#include <esp_event.h>
#include <esp_http_server.h>
#include <esp_log.h>
#include <esp_netif.h>
#include <esp_ota_ops.h>
#include <esp_wifi.h>
#include <nvs_flash.h>

static void event_handler(void *arg, 
                          esp_event_base_t event_base,
                          int32_t event_id, 
                          void *event_data
                          ) 
{
  ESP_LOGI(TAG, "Event dispatched from event loop base=%s, event_id=%ld",
           event_base, event_id);

  if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) 
  {
    esp_wifi_connect();
  } 
  else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) 
  {
    wifi_event_sta_disconnected_t *dis = (wifi_event_sta_disconnected_t *)event_data;
    ESP_LOGW(TAG, "WiFi disconnected, reason: %d", dis->reason);
    // simple reconnect backoff
    vTaskDelay(pdMS_TO_TICKS(1000));
    esp_err_t rc = esp_wifi_connect();
    if (rc == ESP_ERR_WIFI_CONN) 
    {
      ESP_LOGW(TAG, "Reconnect already in progress");
    } 
    else if (rc != ESP_OK) 
    {
      ESP_LOGE(TAG, "esp_wifi_connect failed: %d", rc);
    }
  }

  if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) 
  {
    ip_event_got_ip_t *ip_info = (ip_event_got_ip_t *)event_data;

    char buf[16];

    printf("Got IP address: '%s'\n",
           esp_ip4addr_ntoa(&ip_info->ip_info.ip, buf, sizeof(buf)));
  }
}

extern "C" esp_err_t wifi_init_sta(const char *ssid, 
                                  const char *password, 
                                  const char *hostname
                                  ) 
{
  // Enable informative logging for WiFi and netif
  esp_log_level_set("wifi", ESP_LOG_INFO);
  esp_log_level_set("esp_netif", ESP_LOG_INFO);
  
  esp_err_t ret = nvs_flash_init();
  if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) 
  {
    ESP_ERROR_CHECK(nvs_flash_erase());
    ret = nvs_flash_init();
  }

  if (ret != ESP_OK) return ret;

  ESP_ERROR_CHECK(esp_netif_init());
  ESP_ERROR_CHECK(esp_event_loop_create_default());

  esp_netif_t *sta_netif = esp_netif_create_default_wifi_sta();
  if (hostname && hostname[0]) 
  {
    esp_err_t hret = esp_netif_set_hostname(sta_netif, hostname);
    if (hret != ESP_OK) 
    {
      ESP_LOGW(TAG, "Failed to set hostname: %d", hret);
    }
  }

  wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
  ESP_ERROR_CHECK(esp_wifi_init(&cfg));

  ESP_ERROR_CHECK(esp_event_handler_instance_register(
      IP_EVENT, IP_EVENT_STA_GOT_IP, &event_handler, NULL, NULL));

  ESP_ERROR_CHECK(esp_event_handler_instance_register(
      WIFI_EVENT, ESP_EVENT_ANY_ID, event_handler, nullptr, nullptr));

  wifi_config_t wifi_config;
  memset(&wifi_config, 0, sizeof(wifi_config));
  if (ssid) strncpy((char *)wifi_config.sta.ssid, ssid, sizeof(wifi_config.sta.ssid) - 1);
  if (password) strncpy((char *)wifi_config.sta.password, password, sizeof(wifi_config.sta.password) - 1);

  ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
  ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
  ESP_ERROR_CHECK(esp_wifi_start());

  // initiate connection (don't treat transient connect failures as fatal;
  // retries are handled by the event handler)
  esp_err_t rc = esp_wifi_connect();
  if (rc == ESP_ERR_WIFI_CONN) 
  {
    ESP_LOGW(TAG, "esp_wifi_connect(): already connecting");
  } 
  else if (rc != ESP_OK) 
  {
    ESP_LOGW(TAG, "esp_wifi_connect returned %d; will rely on event handler to retry", rc);
  }

  ESP_LOGI(TAG, "WiFi initialized (SSID='%s')", ssid ? ssid : "");
  return ESP_OK;
}
