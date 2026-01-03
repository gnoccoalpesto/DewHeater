#pragma once

#include "config.h"
#include "dew_debugger.h"
#include "dew_control.h"
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#ifdef __cplusplus
extern "C" {
#endif

void start_dew_debugger(void);

#ifdef __cplusplus
}
#endif
