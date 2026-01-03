#pragma once

#define DEBUG 1

#include "defaults.h"

// Device info
#define DEVICENAME          "dew_controller"
#define VERSION             "1.0.0"
static const char *TAG = DEVICENAME;

// WiFi config
#define HOSTNAME             DEVICENAME
#define TCP_PORT             3117
//#define ESP_DRD_USE_EEPROM   false //true
//#define DRD_TIMEOUT          3
//#define DRD_ADDRESS          0
//#define ESP_DRD_USE_SPIFFS   false //true

// ASCOM Alpaca
// TODO move in alpaca.h
#define ALPACA_UDP_PORT     32227
#define ALPACA_TCP_PORT     80

// Optional: hardcode a stable Alpaca UniqueID (UUID string recommended).
// If defined and non-empty, it will be used for /management/v1/configureddevices.
// Example: #define ALPACA_UNIQUE_ID "4ba587e4-3530-45d6-b057-fb2e639b0be9"
// Leave undefined to auto-generate once and persist in NVS.
// #define ALPACA_UNIQUE_ID ""
