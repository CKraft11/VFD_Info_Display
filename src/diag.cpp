#include "diag.h"

#include <Preferences.h>
#include <esp_system.h>

namespace {
diag::ResetInfo g_info{"UNKNOWN", "", false};
uint32_t g_brownouts = 0, g_crashes = 0, g_boots = 0;
}  // namespace

namespace diag {

void begin() {
  esp_reset_reason_t r = esp_reset_reason();
  switch (r) {
    case ESP_RST_POWERON: g_info = {"POWER ON", "Normal power-up", false}; break;
    case ESP_RST_SW: g_info = {"RESTART", "Restarted by firmware", false}; break;
    case ESP_RST_EXT: g_info = {"RESET PIN", "Reset button / USB reset", false}; break;
    case ESP_RST_USB: g_info = {"USB", "Reset over USB", false}; break;
    case ESP_RST_DEEPSLEEP: g_info = {"WAKE", "Woke from sleep", false}; break;
    case ESP_RST_BROWNOUT:
      g_info = {"BROWNOUT", "Supply voltage dipped - check 5V power", true};
      break;
    case ESP_RST_PANIC: g_info = {"CRASH", "Firmware crashed (panic)", true}; break;
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT: g_info = {"WATCHDOG", "Firmware hung (watchdog)", true}; break;
    default: g_info = {"UNKNOWN", "Unknown reset cause", true}; break;
  }

  Preferences p;
  p.begin("diag", false);
  g_boots = p.getUInt("boots", 0) + 1;
  g_brownouts = p.getUInt("brownouts", 0);
  g_crashes = p.getUInt("crashes", 0);
  p.putUInt("boots", g_boots);
  if (r == ESP_RST_BROWNOUT) p.putUInt("brownouts", ++g_brownouts);
  if (r == ESP_RST_PANIC || r == ESP_RST_INT_WDT || r == ESP_RST_TASK_WDT || r == ESP_RST_WDT) {
    p.putUInt("crashes", ++g_crashes);
  }
  p.end();

  Serial.printf("[diag] reset reason: %s (%d) - %s. boots=%u brownouts=%u crashes=%u\n", g_info.name, (int)r,
                g_info.meaning, g_boots, g_brownouts, g_crashes);
}

ResetInfo lastReset() { return g_info; }
uint32_t brownoutCount() { return g_brownouts; }
uint32_t crashCount() { return g_crashes; }
uint32_t bootCount() { return g_boots; }

}  // namespace diag
