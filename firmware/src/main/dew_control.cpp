#include "dew_control.h"

// mock ON/OFF state dew strips
volatile int dew_strip1_on = 0;
volatile int dew_strip2_on = 0;
volatile int dew_strip3_on = 0;

// mock pwm power
volatile int dew_strip1_power_percent = 0;
volatile int dew_strip2_power_percent = 0;
volatile int dew_strip3_power_percent = 0;
