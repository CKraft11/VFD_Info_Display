// Reset-reason tracking, to tell power problems (brownouts) from firmware crashes.
#pragma once

#include <Arduino.h>

namespace diag {

struct ResetInfo {
  const char* name;     // short, e.g. "BROWNOUT"
  const char* meaning;  // one line for the screen
  bool abnormal;        // anything other than power-on / deliberate restart / flashing
};

// Call once at boot: reads the reason and updates the counters in NVS.
void begin();

ResetInfo lastReset();
uint32_t brownoutCount();
uint32_t crashCount();  // panics + watchdogs
uint32_t bootCount();

}  // namespace diag
