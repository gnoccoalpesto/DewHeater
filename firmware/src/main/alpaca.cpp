#include "alpaca.h"
#include "dew_control.h"
#include "config.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include <esp_log.h>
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
#include <esp_http_server.h>

// Alpaca error codes (from AlpacaErrorConsts.h template)
static const int32_t kAlpacaSuccess = 0x0;
static const int32_t kAlpacaNotImplemented = 0x400;
static const int32_t kAlpacaInvalidValue = 0x401;
static const int32_t kAlpacaNotConnected = 0x407;

// Forward declarations (some helpers are used before their definitions)
static esp_err_t alpaca_send_response(httpd_req_t *req, cJSON *root, int32_t client_transaction_id);
static bool alpaca_parse_bool(const char *value, bool *out);

// Helper: send JSON response
static esp_err_t send_json_response(httpd_req_t *req, const char *status) {
  char buf[32];
  snprintf(buf, sizeof(buf), "{\"result\":\"%s\"}", status);
  httpd_resp_set_type(req, "application/json");
  return httpd_resp_send(req, buf, HTTPD_RESP_USE_STRLEN);
}

static void send_text_error(httpd_req_t *req, const char *status, const char *message)
{
  httpd_resp_set_type(req, "text/plain");
  httpd_resp_set_status(req, status);
  httpd_resp_send(req, message, HTTPD_RESP_USE_STRLEN);
}

static uint32_t g_server_transaction_id = 0;
static uint16_t g_alpaca_http_port = ALPACA_TCP_PORT;
static bool g_switch0_connected = false;

static uint32_t alpaca_next_server_transaction_id()
{
  return __atomic_add_fetch(&g_server_transaction_id, 1, __ATOMIC_RELAXED);
}

static bool alpaca_try_get_query_i32(httpd_req_t *req, const char *key, int32_t *out)
{
  if (!out || !key)
  {
    return false;
  }

  size_t query_len = httpd_req_get_url_query_len(req);
  if (query_len == 0 || query_len > 512)
  {
    return false;
  }

  char query[513];
  memset(query, 0, sizeof(query));
  if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK)
  {
    return false;
  }

  char *p = query;
  while (p && *p)
  {
    char *key_start = p;
    char *eq = strchr(p, '=');
    if (!eq)
      break;
    *eq = '\0';
    char *value_start = eq + 1;

    char *amp = strchr(value_start, '&');
    if (amp)
    {
      *amp = '\0';
      p = amp + 1;
    }
    else
    {
      p = NULL;
    }

    if (strcasecmp(key_start, key) == 0)
    {
      *out = (int32_t)strtol(value_start, NULL, 10);
      return true;
    }
  }

  return false;
}


// Non-mutating query/body parser: finds key=value pairs separated by '&'.
static bool alpaca_find_param_ci(const char *kv, const char *key, char *out_value, size_t out_value_len)
{
  if (!kv || !key || !out_value || out_value_len == 0)
  {
    return false;
  }

  const char *p = kv;
  const size_t key_len = strlen(key);

  while (*p)
  {
    const char *seg_end = strchr(p, '&');
    if (!seg_end)
    {
      seg_end = p + strlen(p);
    }

    const char *eq = (const char *)memchr(p, '=', (size_t)(seg_end - p));
    if (eq)
    {
      const size_t this_key_len = (size_t)(eq - p);
      if (this_key_len == key_len && strncasecmp(p, key, key_len) == 0)
      {
        const char *val = eq + 1;
        const size_t val_len = (size_t)(seg_end - val);
        const size_t copy_len = (val_len < (out_value_len - 1)) ? val_len : (out_value_len - 1);
        memcpy(out_value, val, copy_len);
        out_value[copy_len] = '\0';
        return true;
      }
    }

    if (*seg_end == '\0')
    {
      break;
    }
    p = seg_end + 1;
  }

  return false;
}

static void alpaca_add_error(cJSON *root, int32_t err, const char *msg)
{
  cJSON_AddNumberToObject(root, "ErrorNumber", err);
  cJSON_AddStringToObject(root, "ErrorMessage", msg ? msg : "");
}

static int32_t alpaca_get_client_transaction_id(httpd_req_t *req)
{
  int32_t client_transaction_id = 0;
  (void)alpaca_try_get_query_i32(req, "ClientTransactionID", &client_transaction_id);
  if (client_transaction_id < 0)
  {
    client_transaction_id = 0;
  }
  return client_transaction_id;
}

static esp_err_t alpaca_send_error_200(httpd_req_t *req, int32_t client_transaction_id, int32_t err, const char *msg)
{
  cJSON *root = cJSON_CreateObject();
  alpaca_add_error(root, err, msg);
  return alpaca_send_response(req, root, client_transaction_id);
}

static bool alpaca_read_body_once(httpd_req_t *req, char *out_body, size_t out_body_len)
{
  if (!req || !out_body || out_body_len == 0)
  {
    return false;
  }

  out_body[0] = '\0';
  if (req->content_len <= 0)
  {
    return false;
  }
  if ((size_t)req->content_len >= out_body_len)
  {
    return false;
  }

  int recv_len = httpd_req_recv(req, out_body, req->content_len);
  if (recv_len <= 0)
  {
    return false;
  }
  out_body[recv_len] = '\0';
  return true;
}

static bool alpaca_read_query_once(httpd_req_t *req, char *out_query, size_t out_query_len)
{
  if (!req || !out_query || out_query_len == 0)
  {
    return false;
  }

  out_query[0] = '\0';
  size_t query_len = httpd_req_get_url_query_len(req);
  if (query_len == 0)
  {
    return false;
  }
  if (query_len >= out_query_len)
  {
    return false;
  }
  if (httpd_req_get_url_query_str(req, out_query, out_query_len) != ESP_OK)
  {
    out_query[0] = '\0';
    return false;
  }
  return true;
}

static bool alpaca_get_param_str_from_query_or_body(const char *query, const char *body, const char *key, char *out, size_t out_len)
{
  if (query && query[0] != '\0')
  {
    if (alpaca_find_param_ci(query, key, out, out_len))
    {
      return true;
    }
  }
  if (body && body[0] != '\0')
  {
    if (alpaca_find_param_ci(body, key, out, out_len))
    {
      return true;
    }
  }
  return false;
}

static bool alpaca_get_param_i32_from_query_or_body(const char *query, const char *body, const char *key, int32_t *out)
{
  if (!out)
  {
    return false;
  }
  char buf[24] = {0};
  if (!alpaca_get_param_str_from_query_or_body(query, body, key, buf, sizeof(buf)))
  {
    return false;
  }
  char *end = nullptr;
  long v = strtol(buf, &end, 10);
  if (end == buf || *end != '\0')
  {
    return false;
  }
  *out = (int32_t)v;
  return true;
}

static bool alpaca_get_param_double_from_query_or_body(const char *query, const char *body, const char *key, double *out)
{
  if (!out)
  {
    return false;
  }
  char buf[32] = {0};
  if (!alpaca_get_param_str_from_query_or_body(query, body, key, buf, sizeof(buf)))
  {
    return false;
  }
  char *end = nullptr;
  double v = strtod(buf, &end);
  if (end == buf || *end != '\0')
  {
    return false;
  }
  *out = v;
  return true;
}

static bool alpaca_get_param_bool_from_query_or_body(const char *query, const char *body, const char *key, bool *out)
{
  if (!out)
  {
    return false;
  }
  char buf[16] = {0};
  if (!alpaca_get_param_str_from_query_or_body(query, body, key, buf, sizeof(buf)))
  {
    return false;
  }
  return alpaca_parse_bool(buf, out);
}

static volatile int *alpaca_switch_on_ptr(int32_t id)
{
  switch (id)
  {
  case 0:
    return &dew_strip1_on;
  case 1:
    return &dew_strip2_on;
  case 2:
    return &dew_strip3_on;
  default:
    return nullptr;
  }
}

static volatile int *alpaca_switch_power_ptr(int32_t id)
{
  switch (id)
  {
  case 0:
    return &dew_strip1_power_percent;
  case 1:
    return &dew_strip2_power_percent;
  case 2:
    return &dew_strip3_power_percent;
  default:
    return nullptr;
  }
}

static const char *alpaca_switch_name(int32_t id)
{
  switch (id)
  {
  case 0:
    return "Dew strip 1";
  case 1:
    return "Dew strip 2";
  case 2:
    return "Dew strip 3";
  default:
    return "";
  }
}

static const char *alpaca_switch_description(int32_t id)
{
  switch (id)
  {
  case 0:
    return "Dew heater output channel 1";
  case 1:
    return "Dew heater output channel 2";
  case 2:
    return "Dew heater output channel 3";
  default:
    return "";
  }
}

static bool alpaca_parse_bool(const char *value, bool *out)
{
  if (!value || !out)
  {
    return false;
  }
  if (strcasecmp(value, "true") == 0 || strcmp(value, "1") == 0)
  {
    *out = true;
    return true;
  }
  if (strcasecmp(value, "false") == 0 || strcmp(value, "0") == 0)
  {
    *out = false;
    return true;
  }
  return false;
}

static esp_err_t alpaca_send_response(httpd_req_t *req, cJSON *root, int32_t client_transaction_id)
{
  if (!root)
  {
    send_text_error(req, HTTPD_500, "internal error");
    return ESP_FAIL;
  }

  cJSON_AddNumberToObject(root, "ClientTransactionID", client_transaction_id);
  cJSON_AddNumberToObject(root, "ServerTransactionID", (double)alpaca_next_server_transaction_id());

  // Ensure required fields exist for all 200 responses.
  if (!cJSON_GetObjectItem(root, "ErrorNumber"))
  {
    cJSON_AddNumberToObject(root, "ErrorNumber", 0);
  }
  if (!cJSON_GetObjectItem(root, "ErrorMessage"))
  {
    cJSON_AddStringToObject(root, "ErrorMessage", "");
  }

  char json[768];
  memset(json, 0, sizeof(json));
  cJSON_bool ok = cJSON_PrintPreallocated(root, json, sizeof(json), false);
  cJSON_Delete(root);

  if (!ok)
  {
    send_text_error(req, HTTPD_500, "internal error");
    return ESP_FAIL;
  }

  httpd_resp_set_type(req, HTTPD_TYPE_JSON);
  httpd_resp_set_status(req, HTTPD_200);
  return httpd_resp_send(req, json, HTTPD_RESP_USE_STRLEN);
}

static bool alpaca_get_or_create_unique_id(char *out_uuid, size_t out_uuid_len)
{
  if (!out_uuid || out_uuid_len < 37)
  {
    return false;
  }

  nvs_handle_t nvs;
  if (nvs_open("alpaca", NVS_READWRITE, &nvs) != ESP_OK)
  {
    return false;
  }

  size_t required = out_uuid_len;
  esp_err_t err = nvs_get_str(nvs, "uniqueid", out_uuid, &required);
  if (err == ESP_OK && out_uuid[0] != '\0')
  {
    nvs_close(nvs);
    return true;
  }

  // Generate RFC4122-ish UUIDv4 (random) and persist.
  uint8_t b[16];
  esp_fill_random(b, sizeof(b));
  b[6] = (uint8_t)((b[6] & 0x0F) | 0x40); // version 4
  b[8] = (uint8_t)((b[8] & 0x3F) | 0x80); // variant 1

  snprintf(out_uuid, out_uuid_len,
           "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
           b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);

  (void)nvs_set_str(nvs, "uniqueid", out_uuid);
  (void)nvs_commit(nvs);
  nvs_close(nvs);

  return true;
}

// Handler for dew strip ON/OFF control
static esp_err_t dew_strip_control_handler(httpd_req_t *req) {
  ESP_LOGI(TAG, "dew_strip_control_handler called: uri=%s method=%d", req->uri, req->method);

  /* URL: /api/v1/dewstrip/<n>/<cmd>
     where <cmd> can be "on", "off", or a numeric percentage 0-100
  */
  char path[64];
  strncpy(path, req->uri, sizeof(path) - 1);
  path[sizeof(path) - 1] = 0;

  int strip = 0;
  char cmd[16] = {0};
  if (sscanf(path, "/api/v1/dewstrip/%d/%15s", &strip, cmd) == 2) {
    ESP_LOGI(TAG, "Parsed request: strip=%d cmd=%s", strip, cmd);

    if (strip < 1 || strip > 3) {
      ESP_LOGW(TAG, "Invalid strip number: %d", strip);
      return send_json_response(req, "error");
    }

    // Handle explicit on/off
    if (strcmp(cmd, "on") == 0 || strcmp(cmd, "off") == 0) {
      int *target = NULL;
      if (strip == 1) target = (int *)&dew_strip1_on;
      else if (strip == 2) target = (int *)&dew_strip2_on;
      else if (strip == 3) target = (int *)&dew_strip3_on;
      if (target) {
        *target = (strcmp(cmd, "on") == 0) ? 1 : 0;
        ESP_LOGI(TAG, "Set dew_strip%d_on=%d", strip, *target);
        return send_json_response(req, "ok");
      }
    }

    // Try to parse numeric percentage (0..100)
    char *endptr = NULL;
    long val = strtol(cmd, &endptr, 10);
    if (endptr != cmd && *endptr == '\0') {
      if (val >= 0 && val <= 100) {
        int *target = NULL;
        if (strip == 1) target = (int *)&dew_strip1_power_percent;
        else if (strip == 2) target = (int *)&dew_strip2_power_percent;
        else if (strip == 3) target = (int *)&dew_strip3_power_percent;
        if (target) {
          *target = (int)val;
          ESP_LOGI(TAG, "Set dew_strip%d_power_percent=%d", strip, *target);
          return send_json_response(req, "ok");
        }
      } else {
        ESP_LOGW(TAG, "Numeric value out of range: %ld", val);
      }
    }

    ESP_LOGW(TAG, "Unrecognized dewstrip command: %s", cmd);
  } else {
    ESP_LOGW(TAG, "Failed to parse dewstrip URI: %s", path);
  }
  return send_json_response(req, "error");
}
/*
TODO device addition
    std::vector<AlpacaServer::Device *> devices = {
        new MyDevice1(),
        new MyDevice2(), ...
    };
*/


// Simple HTTP handler that returns a minimal Alpaca device list at
// GET /api/v1/devices
static esp_err_t devices_get_handler(httpd_req_t *req) {
  // Minimal response: one device describing this controller
  const char *resp = "[{\"DeviceName\":\"dew_controller\",\"DeviceNumber\":0,\"DeviceType\":\"Controller\",\"Version\":\"0.0.1\"}]";
  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, resp, strlen(resp));
  return ESP_OK;
}

// Management endpoints (required by Alpaca spec)
static esp_err_t mgmt_apiversions_get_handler(httpd_req_t *req)
{
  int32_t client_transaction_id = alpaca_get_client_transaction_id(req);

  cJSON *root = cJSON_CreateObject();
  int versions[] = {1};
  cJSON_AddItemToObject(root, "Value", cJSON_CreateIntArray(versions, 1));
  cJSON_AddNumberToObject(root, "ErrorNumber", 0);
  cJSON_AddStringToObject(root, "ErrorMessage", "");
  return alpaca_send_response(req, root, client_transaction_id);
}

static esp_err_t mgmt_description_get_handler(httpd_req_t *req)
{
  int32_t client_transaction_id = alpaca_get_client_transaction_id(req);

  cJSON *root = cJSON_CreateObject();
  cJSON *value = cJSON_CreateObject();

  cJSON_AddStringToObject(value, "ServerName", DEVICENAME);
  cJSON_AddStringToObject(value, "Manufacturer", "alpaca-dew-heater");
  cJSON_AddStringToObject(value, "ManufacturerVersion", VERSION);
  cJSON_AddStringToObject(value, "Location", "");

  cJSON_AddItemToObject(root, "Value", value);
  cJSON_AddNumberToObject(root, "ErrorNumber", 0);
  cJSON_AddStringToObject(root, "ErrorMessage", "");
  return alpaca_send_response(req, root, client_transaction_id);
}

static esp_err_t mgmt_configureddevices_get_handler(httpd_req_t *req)
{
  int32_t client_transaction_id = alpaca_get_client_transaction_id(req);

  char unique_id[64] = {0};
  bool have_unique_id = false;

#if defined(ALPACA_UNIQUE_ID)
  if (ALPACA_UNIQUE_ID[0] != '\0')
  {
    strlcpy(unique_id, ALPACA_UNIQUE_ID, sizeof(unique_id));
    have_unique_id = true;
  }
#endif

  if (!have_unique_id)
  {
    if (!alpaca_get_or_create_unique_id(unique_id, sizeof(unique_id)))
    {
      send_text_error(req, HTTPD_500, "failed to load unique id");
      return ESP_FAIL;
    }
  }

  cJSON *root = cJSON_CreateObject();
  cJSON *devices = cJSON_CreateArray();
  cJSON *device = cJSON_CreateObject();

  cJSON_AddStringToObject(device, "DeviceName", DEVICENAME);
  cJSON_AddStringToObject(device, "DeviceType", "Switch");
  cJSON_AddNumberToObject(device, "DeviceNumber", 0);
  cJSON_AddStringToObject(device, "UniqueID", unique_id);

  cJSON_AddItemToArray(devices, device);
  cJSON_AddItemToObject(root, "Value", devices);

  cJSON_AddNumberToObject(root, "ErrorNumber", 0);
  cJSON_AddStringToObject(root, "ErrorMessage", "");
  return alpaca_send_response(req, root, client_transaction_id);
}

// Minimal Alpaca Common Device API skeleton for switch/0
static bool alpaca_parse_device_number_0(const char *uri)
{
  // Expecting /api/v1/switch/0/<command>
  if (!uri)
  {
    return false;
  }
  // quick check only; routing already constrains.
  return strstr(uri, "/api/v1/switch/0/") == uri;
}

static esp_err_t switch0_get_connected_handler(httpd_req_t *req)
{
  if (!alpaca_parse_device_number_0(req->uri))
  {
    send_text_error(req, HTTPD_400, "bad request");
    return ESP_FAIL;
  }

  int32_t client_transaction_id = alpaca_get_client_transaction_id(req);

  cJSON *root = cJSON_CreateObject();
  cJSON_AddBoolToObject(root, "Value", g_switch0_connected);
  cJSON_AddNumberToObject(root, "ErrorNumber", 0);
  cJSON_AddStringToObject(root, "ErrorMessage", "");
  return alpaca_send_response(req, root, client_transaction_id);
}

static esp_err_t switch0_put_connected_handler(httpd_req_t *req)
{
  if (!alpaca_parse_device_number_0(req->uri))
  {
    send_text_error(req, HTTPD_400, "bad request");
    return ESP_FAIL;
  }

  int32_t client_transaction_id = alpaca_get_client_transaction_id(req);

  char query[513];
  char body[513];
  bool have_query = alpaca_read_query_once(req, query, sizeof(query));
  bool have_body = alpaca_read_body_once(req, body, sizeof(body));

  bool b;
  if (!alpaca_get_param_bool_from_query_or_body(have_query ? query : "", have_body ? body : "", "Connected", &b))
  {
    return alpaca_send_error_200(req, client_transaction_id, kAlpacaInvalidValue, "Invalid value");
  }

  g_switch0_connected = b;

  cJSON *root = cJSON_CreateObject();
  cJSON_AddNumberToObject(root, "ErrorNumber", 0);
  cJSON_AddStringToObject(root, "ErrorMessage", "");
  return alpaca_send_response(req, root, client_transaction_id);
}

static esp_err_t switch0_get_interfaceversion_handler(httpd_req_t *req)
{
  int32_t client_transaction_id = alpaca_get_client_transaction_id(req);

  cJSON *root = cJSON_CreateObject();
  cJSON_AddNumberToObject(root, "Value", 1);
  cJSON_AddNumberToObject(root, "ErrorNumber", 0);
  cJSON_AddStringToObject(root, "ErrorMessage", "");
  return alpaca_send_response(req, root, client_transaction_id);
}

static esp_err_t switch0_get_name_handler(httpd_req_t *req)
{
  int32_t client_transaction_id = alpaca_get_client_transaction_id(req);

  cJSON *root = cJSON_CreateObject();
  cJSON_AddStringToObject(root, "Value", DEVICENAME);
  cJSON_AddNumberToObject(root, "ErrorNumber", 0);
  cJSON_AddStringToObject(root, "ErrorMessage", "");
  return alpaca_send_response(req, root, client_transaction_id);
}

static esp_err_t switch0_get_description_handler(httpd_req_t *req)
{
  int32_t client_transaction_id = alpaca_get_client_transaction_id(req);

  cJSON *root = cJSON_CreateObject();
  cJSON_AddStringToObject(root, "Value", "Dew heater controller (skeleton switch)");
  cJSON_AddNumberToObject(root, "ErrorNumber", 0);
  cJSON_AddStringToObject(root, "ErrorMessage", "");
  return alpaca_send_response(req, root, client_transaction_id);
}

static esp_err_t switch0_get_driverinfo_handler(httpd_req_t *req)
{
  int32_t client_transaction_id = alpaca_get_client_transaction_id(req);

  cJSON *root = cJSON_CreateObject();
  cJSON_AddStringToObject(root, "Value", "dew_heater firmware");
  cJSON_AddNumberToObject(root, "ErrorNumber", 0);
  cJSON_AddStringToObject(root, "ErrorMessage", "");
  return alpaca_send_response(req, root, client_transaction_id);
}

static esp_err_t switch0_get_driverversion_handler(httpd_req_t *req)
{
  int32_t client_transaction_id = alpaca_get_client_transaction_id(req);

  cJSON *root = cJSON_CreateObject();
  cJSON_AddStringToObject(root, "Value", VERSION);
  cJSON_AddNumberToObject(root, "ErrorNumber", 0);
  cJSON_AddStringToObject(root, "ErrorMessage", "");
  return alpaca_send_response(req, root, client_transaction_id);
}

static esp_err_t switch0_get_supportedactions_handler(httpd_req_t *req)
{
  int32_t client_transaction_id = alpaca_get_client_transaction_id(req);

  cJSON *root = cJSON_CreateObject();
  cJSON_AddItemToObject(root, "Value", cJSON_CreateArray());
  cJSON_AddNumberToObject(root, "ErrorNumber", 0);
  cJSON_AddStringToObject(root, "ErrorMessage", "");
  return alpaca_send_response(req, root, client_transaction_id);
}

// Switch API mapping to 3 dew channels
static esp_err_t switch0_get_maxswitch_handler(httpd_req_t *req)
{
  int32_t client_transaction_id = alpaca_get_client_transaction_id(req);
  if (!g_switch0_connected)
  {
    return alpaca_send_error_200(req, client_transaction_id, kAlpacaNotConnected, "Not connected");
  }
  cJSON *root = cJSON_CreateObject();
  cJSON_AddNumberToObject(root, "Value", 3);
  alpaca_add_error(root, kAlpacaSuccess, "");
  return alpaca_send_response(req, root, client_transaction_id);
}

static esp_err_t switch0_get_canwrite_handler(httpd_req_t *req)
{
  int32_t client_transaction_id = alpaca_get_client_transaction_id(req);
  if (!g_switch0_connected)
  {
    return alpaca_send_error_200(req, client_transaction_id, kAlpacaNotConnected, "Not connected");
  }

  char query[513];
  bool have_query = alpaca_read_query_once(req, query, sizeof(query));
  int32_t id;
  if (!alpaca_get_param_i32_from_query_or_body(have_query ? query : "", "", "Id", &id))
  {
    return alpaca_send_error_200(req, client_transaction_id, kAlpacaInvalidValue, "Invalid value");
  }
  if (!alpaca_switch_on_ptr(id))
  {
    return alpaca_send_error_200(req, client_transaction_id, kAlpacaInvalidValue, "Invalid value");
  }

  cJSON *root = cJSON_CreateObject();
  cJSON_AddBoolToObject(root, "Value", true);
  alpaca_add_error(root, kAlpacaSuccess, "");
  return alpaca_send_response(req, root, client_transaction_id);
}

static esp_err_t switch0_get_getswitch_handler(httpd_req_t *req)
{
  int32_t client_transaction_id = alpaca_get_client_transaction_id(req);
  if (!g_switch0_connected)
  {
    return alpaca_send_error_200(req, client_transaction_id, kAlpacaNotConnected, "Not connected");
  }

  char query[513];
  bool have_query = alpaca_read_query_once(req, query, sizeof(query));
  int32_t id;
  if (!alpaca_get_param_i32_from_query_or_body(have_query ? query : "", "", "Id", &id))
  {
    return alpaca_send_error_200(req, client_transaction_id, kAlpacaInvalidValue, "Invalid value");
  }
  volatile int *on = alpaca_switch_on_ptr(id);
  if (!on)
  {
    return alpaca_send_error_200(req, client_transaction_id, kAlpacaInvalidValue, "Invalid value");
  }

  cJSON *root = cJSON_CreateObject();
  cJSON_AddBoolToObject(root, "Value", (*on) ? true : false);
  alpaca_add_error(root, kAlpacaSuccess, "");
  return alpaca_send_response(req, root, client_transaction_id);
}

static esp_err_t switch0_put_setswitch_handler(httpd_req_t *req)
{
  int32_t client_transaction_id = alpaca_get_client_transaction_id(req);
  if (!g_switch0_connected)
  {
    return alpaca_send_error_200(req, client_transaction_id, kAlpacaNotConnected, "Not connected");
  }

  char query[513];
  char body[513];
  bool have_query = alpaca_read_query_once(req, query, sizeof(query));
  bool have_body = alpaca_read_body_once(req, body, sizeof(body));

  int32_t id;
  bool state;
  if (!alpaca_get_param_i32_from_query_or_body(have_query ? query : "", have_body ? body : "", "Id", &id))
  {
    return alpaca_send_error_200(req, client_transaction_id, kAlpacaInvalidValue, "Invalid value");
  }
  if (!alpaca_get_param_bool_from_query_or_body(have_query ? query : "", have_body ? body : "", "State", &state))
  {
    return alpaca_send_error_200(req, client_transaction_id, kAlpacaInvalidValue, "Invalid value");
  }

  volatile int *on = alpaca_switch_on_ptr(id);
  if (!on)
  {
    return alpaca_send_error_200(req, client_transaction_id, kAlpacaInvalidValue, "Invalid value");
  }
  *on = state ? 1 : 0;

  cJSON *root = cJSON_CreateObject();
  alpaca_add_error(root, kAlpacaSuccess, "");
  return alpaca_send_response(req, root, client_transaction_id);
}

static esp_err_t switch0_get_getswitchvalue_handler(httpd_req_t *req)
{
  int32_t client_transaction_id = alpaca_get_client_transaction_id(req);
  if (!g_switch0_connected)
  {
    return alpaca_send_error_200(req, client_transaction_id, kAlpacaNotConnected, "Not connected");
  }

  char query[513];
  bool have_query = alpaca_read_query_once(req, query, sizeof(query));
  int32_t id;
  if (!alpaca_get_param_i32_from_query_or_body(have_query ? query : "", "", "Id", &id))
  {
    return alpaca_send_error_200(req, client_transaction_id, kAlpacaInvalidValue, "Invalid value");
  }
  volatile int *p = alpaca_switch_power_ptr(id);
  if (!p)
  {
    return alpaca_send_error_200(req, client_transaction_id, kAlpacaInvalidValue, "Invalid value");
  }

  int val = *p;
  if (val < 0)
    val = 0;
  if (val > 100)
    val = 100;

  cJSON *root = cJSON_CreateObject();
  cJSON_AddNumberToObject(root, "Value", (double)val);
  alpaca_add_error(root, kAlpacaSuccess, "");
  return alpaca_send_response(req, root, client_transaction_id);
}

static esp_err_t switch0_put_setswitchvalue_handler(httpd_req_t *req)
{
  int32_t client_transaction_id = alpaca_get_client_transaction_id(req);
  if (!g_switch0_connected)
  {
    return alpaca_send_error_200(req, client_transaction_id, kAlpacaNotConnected, "Not connected");
  }

  char query[513];
  char body[513];
  bool have_query = alpaca_read_query_once(req, query, sizeof(query));
  bool have_body = alpaca_read_body_once(req, body, sizeof(body));

  int32_t id;
  double value;
  if (!alpaca_get_param_i32_from_query_or_body(have_query ? query : "", have_body ? body : "", "Id", &id))
  {
    return alpaca_send_error_200(req, client_transaction_id, kAlpacaInvalidValue, "Invalid value");
  }
  if (!alpaca_get_param_double_from_query_or_body(have_query ? query : "", have_body ? body : "", "Value", &value))
  {
    return alpaca_send_error_200(req, client_transaction_id, kAlpacaInvalidValue, "Invalid value");
  }

  volatile int *p = alpaca_switch_power_ptr(id);
  volatile int *on = alpaca_switch_on_ptr(id);
  if (!p || !on)
  {
    return alpaca_send_error_200(req, client_transaction_id, kAlpacaInvalidValue, "Invalid value");
  }

  int v = (int)std::lround(value);
  if (v < 0 || v > 100)
  {
    return alpaca_send_error_200(req, client_transaction_id, kAlpacaInvalidValue, "Invalid value");
  }

  *p = v;
  *on = (v > 0) ? 1 : 0;

  cJSON *root = cJSON_CreateObject();
  alpaca_add_error(root, kAlpacaSuccess, "");
  return alpaca_send_response(req, root, client_transaction_id);
}

static esp_err_t switch0_get_getswitchname_handler(httpd_req_t *req)
{
  int32_t client_transaction_id = alpaca_get_client_transaction_id(req);
  if (!g_switch0_connected)
  {
    return alpaca_send_error_200(req, client_transaction_id, kAlpacaNotConnected, "Not connected");
  }

  char query[513];
  bool have_query = alpaca_read_query_once(req, query, sizeof(query));
  int32_t id;
  if (!alpaca_get_param_i32_from_query_or_body(have_query ? query : "", "", "Id", &id) || !alpaca_switch_on_ptr(id))
  {
    return alpaca_send_error_200(req, client_transaction_id, kAlpacaInvalidValue, "Invalid value");
  }

  cJSON *root = cJSON_CreateObject();
  cJSON_AddStringToObject(root, "Value", alpaca_switch_name(id));
  alpaca_add_error(root, kAlpacaSuccess, "");
  return alpaca_send_response(req, root, client_transaction_id);
}

static esp_err_t switch0_get_getswitchdescription_handler(httpd_req_t *req)
{
  int32_t client_transaction_id = alpaca_get_client_transaction_id(req);
  if (!g_switch0_connected)
  {
    return alpaca_send_error_200(req, client_transaction_id, kAlpacaNotConnected, "Not connected");
  }

  char query[513];
  bool have_query = alpaca_read_query_once(req, query, sizeof(query));
  int32_t id;
  if (!alpaca_get_param_i32_from_query_or_body(have_query ? query : "", "", "Id", &id) || !alpaca_switch_on_ptr(id))
  {
    return alpaca_send_error_200(req, client_transaction_id, kAlpacaInvalidValue, "Invalid value");
  }

  cJSON *root = cJSON_CreateObject();
  cJSON_AddStringToObject(root, "Value", alpaca_switch_description(id));
  alpaca_add_error(root, kAlpacaSuccess, "");
  return alpaca_send_response(req, root, client_transaction_id);
}

static esp_err_t switch0_get_minswitchvalue_handler(httpd_req_t *req)
{
  int32_t client_transaction_id = alpaca_get_client_transaction_id(req);
  if (!g_switch0_connected)
  {
    return alpaca_send_error_200(req, client_transaction_id, kAlpacaNotConnected, "Not connected");
  }

  char query[513];
  bool have_query = alpaca_read_query_once(req, query, sizeof(query));
  int32_t id;
  if (!alpaca_get_param_i32_from_query_or_body(have_query ? query : "", "", "Id", &id) || !alpaca_switch_on_ptr(id))
  {
    return alpaca_send_error_200(req, client_transaction_id, kAlpacaInvalidValue, "Invalid value");
  }

  cJSON *root = cJSON_CreateObject();
  cJSON_AddNumberToObject(root, "Value", 0.0);
  alpaca_add_error(root, kAlpacaSuccess, "");
  return alpaca_send_response(req, root, client_transaction_id);
}

static esp_err_t switch0_get_maxswitchvalue_handler(httpd_req_t *req)
{
  int32_t client_transaction_id = alpaca_get_client_transaction_id(req);
  if (!g_switch0_connected)
  {
    return alpaca_send_error_200(req, client_transaction_id, kAlpacaNotConnected, "Not connected");
  }

  char query[513];
  bool have_query = alpaca_read_query_once(req, query, sizeof(query));
  int32_t id;
  if (!alpaca_get_param_i32_from_query_or_body(have_query ? query : "", "", "Id", &id) || !alpaca_switch_on_ptr(id))
  {
    return alpaca_send_error_200(req, client_transaction_id, kAlpacaInvalidValue, "Invalid value");
  }

  cJSON *root = cJSON_CreateObject();
  cJSON_AddNumberToObject(root, "Value", 100.0);
  alpaca_add_error(root, kAlpacaSuccess, "");
  return alpaca_send_response(req, root, client_transaction_id);
}

static esp_err_t switch0_get_switchstep_handler(httpd_req_t *req)
{
  int32_t client_transaction_id = alpaca_get_client_transaction_id(req);
  if (!g_switch0_connected)
  {
    return alpaca_send_error_200(req, client_transaction_id, kAlpacaNotConnected, "Not connected");
  }

  char query[513];
  bool have_query = alpaca_read_query_once(req, query, sizeof(query));
  int32_t id;
  if (!alpaca_get_param_i32_from_query_or_body(have_query ? query : "", "", "Id", &id) || !alpaca_switch_on_ptr(id))
  {
    return alpaca_send_error_200(req, client_transaction_id, kAlpacaInvalidValue, "Invalid value");
  }

  cJSON *root = cJSON_CreateObject();
  cJSON_AddNumberToObject(root, "Value", 1.0);
  alpaca_add_error(root, kAlpacaSuccess, "");
  return alpaca_send_response(req, root, client_transaction_id);
}

static esp_err_t switch0_put_setswitchname_handler(httpd_req_t *req)
{
  // Spec exists but we don't support renaming.
  int32_t client_transaction_id = alpaca_get_client_transaction_id(req);
  return alpaca_send_error_200(req, client_transaction_id, kAlpacaNotImplemented, "Not implemented");
}

// UDP discovery responder task: listens on ALPACA_UDP_PORT and replies with
// a small JSON payload containing IP and TCP port where the HTTP server is.
static void alpaca_udp_task(void *arg) {
  int sock = -1;
  (void)arg;

  sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
  if (sock < 0) {
    ESP_LOGE(TAG, "Failed to create UDP socket");
    vTaskDelete(NULL);
    return;
  }

  struct sockaddr_in servaddr;
  servaddr.sin_family = AF_INET;
  servaddr.sin_addr.s_addr = htonl(INADDR_ANY);
  servaddr.sin_port = htons(ALPACA_DISCOVERY_UDP_PORT);

  if (bind(sock, (struct sockaddr *)&servaddr, sizeof(servaddr)) < 0) {
    ESP_LOGE(TAG, "Failed to bind UDP socket to port %d", (int)ALPACA_DISCOVERY_UDP_PORT);
    close(sock);
    vTaskDelete(NULL);
    return;
  }

  ESP_LOGI(TAG, "Alpaca UDP discovery listening on port %d", (int)ALPACA_DISCOVERY_UDP_PORT);

  static const char kDiscoveryPrefix[] = "alpacadiscovery"; // bytes 0..14

  while (true) {
    uint8_t buf[512];
    struct sockaddr_in from;
    socklen_t fromlen = sizeof(from);
    int len = recvfrom(sock, buf, sizeof(buf), 0, (struct sockaddr *)&from, &fromlen);
    if (len < 0) {
      ESP_LOGW(TAG, "UDP recvfrom failed: %d", len);
      vTaskDelay(pdMS_TO_TICKS(1000));
      continue;
    }
    ESP_LOGD(TAG, "Discovery packet from %s:%d len=%d", inet_ntoa(from.sin_addr), ntohs(from.sin_port), len);

    // Validate message format:
    // bytes 0..14 = ASCII "alpacadiscovery"
    // byte 15 = ASCII version '1'
    if (len < 16)
    {
      continue;
    }

    if (memcmp(buf, kDiscoveryPrefix, 15) != 0)
    {
      continue;
    }
    if (buf[15] != (uint8_t)'1')
    {
      continue;
    }

    char resp[64];
    int r = snprintf(resp, sizeof(resp), "{\"AlpacaPort\":%u}", (unsigned)g_alpaca_http_port);
    if (r > 0)
    {
      (void)sendto(sock, resp, r, 0, (struct sockaddr *)&from, fromlen);
    }
  }

  close(sock);
  vTaskDelete(NULL);
}

esp_err_t alpaca_start(httpd_handle_t server, uint16_t alpaca_http_port) {

  if (alpaca_http_port != 0)
  {
    g_alpaca_http_port = alpaca_http_port;
  }

  if (server) {
    // Register minimal devices endpoint
    httpd_uri_t devices_uri = {};
    devices_uri.uri = "/api/v1/devices";
    devices_uri.method = HTTP_GET;
    devices_uri.handler = devices_get_handler;
    devices_uri.user_ctx = NULL;
    if (httpd_register_uri_handler(server, &devices_uri) != ESP_OK) {
      ESP_LOGW(TAG, "Failed to register /api/v1/devices handler");
    }

    // Alpaca Management API (required)
    httpd_uri_t mgmt_versions = {};
    mgmt_versions.uri = "/management/apiversions";
    mgmt_versions.method = HTTP_GET;
    mgmt_versions.handler = mgmt_apiversions_get_handler;
    mgmt_versions.user_ctx = NULL;
    if (httpd_register_uri_handler(server, &mgmt_versions) != ESP_OK)
    {
      ESP_LOGW(TAG, "Failed to register /management/apiversions handler");
    }

    httpd_uri_t mgmt_desc = {};
    mgmt_desc.uri = "/management/v1/description";
    mgmt_desc.method = HTTP_GET;
    mgmt_desc.handler = mgmt_description_get_handler;
    mgmt_desc.user_ctx = NULL;
    if (httpd_register_uri_handler(server, &mgmt_desc) != ESP_OK)
    {
      ESP_LOGW(TAG, "Failed to register /management/v1/description handler");
    }

    httpd_uri_t mgmt_devices = {};
    mgmt_devices.uri = "/management/v1/configureddevices";
    mgmt_devices.method = HTTP_GET;
    mgmt_devices.handler = mgmt_configureddevices_get_handler;
    mgmt_devices.user_ctx = NULL;
    if (httpd_register_uri_handler(server, &mgmt_devices) != ESP_OK)
    {
      ESP_LOGW(TAG, "Failed to register /management/v1/configureddevices handler");
    }

    // Alpaca Common Device API skeleton (switch/0)
    httpd_uri_t sw0_connected_get = {};
    sw0_connected_get.uri = "/api/v1/switch/0/connected";
    sw0_connected_get.method = HTTP_GET;
    sw0_connected_get.handler = switch0_get_connected_handler;
    if (httpd_register_uri_handler(server, &sw0_connected_get) != ESP_OK)
    {
      ESP_LOGW(TAG, "Failed to register /api/v1/switch/0/connected GET handler");
    }

    httpd_uri_t sw0_connected_put = {};
    sw0_connected_put.uri = "/api/v1/switch/0/connected";
    sw0_connected_put.method = HTTP_PUT;
    sw0_connected_put.handler = switch0_put_connected_handler;
    if (httpd_register_uri_handler(server, &sw0_connected_put) != ESP_OK)
    {
      ESP_LOGW(TAG, "Failed to register /api/v1/switch/0/connected PUT handler");
    }

    httpd_uri_t sw0_interfaceversion = {};
    sw0_interfaceversion.uri = "/api/v1/switch/0/interfaceversion";
    sw0_interfaceversion.method = HTTP_GET;
    sw0_interfaceversion.handler = switch0_get_interfaceversion_handler;
    if (httpd_register_uri_handler(server, &sw0_interfaceversion) != ESP_OK)
    {
      ESP_LOGW(TAG, "Failed to register /api/v1/switch/0/interfaceversion handler");
    }

    httpd_uri_t sw0_name = {};
    sw0_name.uri = "/api/v1/switch/0/name";
    sw0_name.method = HTTP_GET;
    sw0_name.handler = switch0_get_name_handler;
    if (httpd_register_uri_handler(server, &sw0_name) != ESP_OK)
    {
      ESP_LOGW(TAG, "Failed to register /api/v1/switch/0/name handler");
    }

    httpd_uri_t sw0_description = {};
    sw0_description.uri = "/api/v1/switch/0/description";
    sw0_description.method = HTTP_GET;
    sw0_description.handler = switch0_get_description_handler;
    if (httpd_register_uri_handler(server, &sw0_description) != ESP_OK)
    {
      ESP_LOGW(TAG, "Failed to register /api/v1/switch/0/description handler");
    }

    httpd_uri_t sw0_driverinfo = {};
    sw0_driverinfo.uri = "/api/v1/switch/0/driverinfo";
    sw0_driverinfo.method = HTTP_GET;
    sw0_driverinfo.handler = switch0_get_driverinfo_handler;
    if (httpd_register_uri_handler(server, &sw0_driverinfo) != ESP_OK)
    {
      ESP_LOGW(TAG, "Failed to register /api/v1/switch/0/driverinfo handler");
    }

    httpd_uri_t sw0_driverversion = {};
    sw0_driverversion.uri = "/api/v1/switch/0/driverversion";
    sw0_driverversion.method = HTTP_GET;
    sw0_driverversion.handler = switch0_get_driverversion_handler;
    if (httpd_register_uri_handler(server, &sw0_driverversion) != ESP_OK)
    {
      ESP_LOGW(TAG, "Failed to register /api/v1/switch/0/driverversion handler");
    }

    httpd_uri_t sw0_supportedactions = {};
    sw0_supportedactions.uri = "/api/v1/switch/0/supportedactions";
    sw0_supportedactions.method = HTTP_GET;
    sw0_supportedactions.handler = switch0_get_supportedactions_handler;
    if (httpd_register_uri_handler(server, &sw0_supportedactions) != ESP_OK)
    {
      ESP_LOGW(TAG, "Failed to register /api/v1/switch/0/supportedactions handler");
    }

    httpd_uri_t sw0_maxswitch = {};
    sw0_maxswitch.uri = "/api/v1/switch/0/maxswitch";
    sw0_maxswitch.method = HTTP_GET;
    sw0_maxswitch.handler = switch0_get_maxswitch_handler;
    if (httpd_register_uri_handler(server, &sw0_maxswitch) != ESP_OK)
    {
      ESP_LOGW(TAG, "Failed to register /api/v1/switch/0/maxswitch handler");
    }

    httpd_uri_t sw0_canwrite = {};
    sw0_canwrite.uri = "/api/v1/switch/0/canwrite";
    sw0_canwrite.method = HTTP_GET;
    sw0_canwrite.handler = switch0_get_canwrite_handler;
    if (httpd_register_uri_handler(server, &sw0_canwrite) != ESP_OK)
    {
      ESP_LOGW(TAG, "Failed to register /api/v1/switch/0/canwrite handler");
    }

    httpd_uri_t sw0_getswitch = {};
    sw0_getswitch.uri = "/api/v1/switch/0/getswitch";
    sw0_getswitch.method = HTTP_GET;
    sw0_getswitch.handler = switch0_get_getswitch_handler;
    if (httpd_register_uri_handler(server, &sw0_getswitch) != ESP_OK)
    {
      ESP_LOGW(TAG, "Failed to register /api/v1/switch/0/getswitch handler");
    }

    httpd_uri_t sw0_setswitch = {};
    sw0_setswitch.uri = "/api/v1/switch/0/setswitch";
    sw0_setswitch.method = HTTP_PUT;
    sw0_setswitch.handler = switch0_put_setswitch_handler;
    if (httpd_register_uri_handler(server, &sw0_setswitch) != ESP_OK)
    {
      ESP_LOGW(TAG, "Failed to register /api/v1/switch/0/setswitch handler");
    }

    httpd_uri_t sw0_getswitchvalue = {};
    sw0_getswitchvalue.uri = "/api/v1/switch/0/getswitchvalue";
    sw0_getswitchvalue.method = HTTP_GET;
    sw0_getswitchvalue.handler = switch0_get_getswitchvalue_handler;
    if (httpd_register_uri_handler(server, &sw0_getswitchvalue) != ESP_OK)
    {
      ESP_LOGW(TAG, "Failed to register /api/v1/switch/0/getswitchvalue handler");
    }

    httpd_uri_t sw0_setswitchvalue = {};
    sw0_setswitchvalue.uri = "/api/v1/switch/0/setswitchvalue";
    sw0_setswitchvalue.method = HTTP_PUT;
    sw0_setswitchvalue.handler = switch0_put_setswitchvalue_handler;
    if (httpd_register_uri_handler(server, &sw0_setswitchvalue) != ESP_OK)
    {
      ESP_LOGW(TAG, "Failed to register /api/v1/switch/0/setswitchvalue handler");
    }

    httpd_uri_t sw0_getswitchname = {};
    sw0_getswitchname.uri = "/api/v1/switch/0/getswitchname";
    sw0_getswitchname.method = HTTP_GET;
    sw0_getswitchname.handler = switch0_get_getswitchname_handler;
    if (httpd_register_uri_handler(server, &sw0_getswitchname) != ESP_OK)
    {
      ESP_LOGW(TAG, "Failed to register /api/v1/switch/0/getswitchname handler");
    }

    httpd_uri_t sw0_getswitchdescription = {};
    sw0_getswitchdescription.uri = "/api/v1/switch/0/getswitchdescription";
    sw0_getswitchdescription.method = HTTP_GET;
    sw0_getswitchdescription.handler = switch0_get_getswitchdescription_handler;
    if (httpd_register_uri_handler(server, &sw0_getswitchdescription) != ESP_OK)
    {
      ESP_LOGW(TAG, "Failed to register /api/v1/switch/0/getswitchdescription handler");
    }

    httpd_uri_t sw0_minswitchvalue = {};
    sw0_minswitchvalue.uri = "/api/v1/switch/0/minswitchvalue";
    sw0_minswitchvalue.method = HTTP_GET;
    sw0_minswitchvalue.handler = switch0_get_minswitchvalue_handler;
    if (httpd_register_uri_handler(server, &sw0_minswitchvalue) != ESP_OK)
    {
      ESP_LOGW(TAG, "Failed to register /api/v1/switch/0/minswitchvalue handler");
    }

    httpd_uri_t sw0_maxswitchvalue = {};
    sw0_maxswitchvalue.uri = "/api/v1/switch/0/maxswitchvalue";
    sw0_maxswitchvalue.method = HTTP_GET;
    sw0_maxswitchvalue.handler = switch0_get_maxswitchvalue_handler;
    if (httpd_register_uri_handler(server, &sw0_maxswitchvalue) != ESP_OK)
    {
      ESP_LOGW(TAG, "Failed to register /api/v1/switch/0/maxswitchvalue handler");
    }

    httpd_uri_t sw0_switchstep = {};
    sw0_switchstep.uri = "/api/v1/switch/0/switchstep";
    sw0_switchstep.method = HTTP_GET;
    sw0_switchstep.handler = switch0_get_switchstep_handler;
    if (httpd_register_uri_handler(server, &sw0_switchstep) != ESP_OK)
    {
      ESP_LOGW(TAG, "Failed to register /api/v1/switch/0/switchstep handler");
    }

    httpd_uri_t sw0_setswitchname = {};
    sw0_setswitchname.uri = "/api/v1/switch/0/setswitchname";
    sw0_setswitchname.method = HTTP_PUT;
    sw0_setswitchname.handler = switch0_put_setswitchname_handler;
    if (httpd_register_uri_handler(server, &sw0_setswitchname) != ESP_OK)
    {
      ESP_LOGW(TAG, "Failed to register /api/v1/switch/0/setswitchname handler");
    }

    // Register explicit dew strip ON/OFF endpoints for strips 1..3 and commands on/off
    const char *commands[] = {"on", "off"};
    for (int s = 1; s <= 3; ++s) {
      for (int c = 0; c < 2; ++c) {
        char uri[48];
        snprintf(uri, sizeof(uri), "/api/v1/dewstrip/%d/%s", s, commands[c]);
        httpd_uri_t h = {};
        h.uri = strdup(uri); // registered handler keeps pointer internally, strdup to keep storage
        h.method = HTTP_POST;
        h.handler = dew_strip_control_handler;
        h.user_ctx = NULL;
        if (httpd_register_uri_handler(server, &h) != ESP_OK) {
          ESP_LOGW(TAG, "Failed to register %s POST handler", uri);
        }
        httpd_uri_t hput = {};
        hput.uri = strdup(uri);
        hput.method = HTTP_PUT;
        hput.handler = dew_strip_control_handler;
        hput.user_ctx = NULL;
        if (httpd_register_uri_handler(server, &hput) != ESP_OK) {
          ESP_LOGW(TAG, "Failed to register %s PUT handler", uri);
        }
      }
    }
    // Also register a wildcard handler so numeric PWM commands like
    // /api/v1/dewstrip/1/75 are accepted (and other numeric values).
    httpd_uri_t h_any = {};
    h_any.uri = strdup("/api/v1/dewstrip/*");
    h_any.method = HTTP_POST;
    h_any.handler = dew_strip_control_handler;
    h_any.user_ctx = NULL;
    if (httpd_register_uri_handler(server, &h_any) != ESP_OK) {
      ESP_LOGW(TAG, "Failed to register wildcard dewstrip POST handler");
    }
    httpd_uri_t hput_any = {};
    hput_any.uri = strdup("/api/v1/dewstrip/*");
    hput_any.method = HTTP_PUT;
    hput_any.handler = dew_strip_control_handler;
    hput_any.user_ctx = NULL;
    if (httpd_register_uri_handler(server, &hput_any) != ESP_OK) {
      ESP_LOGW(TAG, "Failed to register wildcard dewstrip PUT handler");
    }
  } else {
    ESP_LOGW(TAG, "No HTTP server handle provided; skipping HTTP handler registration");
  }

  // Start UDP discovery task
  BaseType_t rc = xTaskCreate(alpaca_udp_task, "alpaca_udp", 4 * 1024, NULL, tskIDLE_PRIORITY + 5, NULL);
  if (rc != pdPASS) {
    ESP_LOGE(TAG, "Failed to create alpaca_udp_task");
    return ESP_FAIL;
  }

  ESP_LOGI(TAG, "Alpaca services started");
  return ESP_OK;
}
