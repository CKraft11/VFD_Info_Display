// VFD nightstand clock: ESP32-C3 + Futaba GP1287 256x50 VFD.
//
// Two tasks:
//   - net task (net.cpp): WiFi, internet check, NTP, location, weather. Blocking
//     calls live there, and it reports progress through `status`.
//   - Arduino loop (this file): web settings page and drawing. Never blocks, so
//     the display keeps animating and the clock keeps ticking during network work.

#include <Arduino.h>
#include <WiFi.h>

#include "config.h"
#include "diag.h"
#include "display.h"
#include "net.h"
#include "portal.h"
#include "status.h"

namespace {

constexpr uint32_t READY_SCREEN_MS = 2500;
constexpr uint32_t SCREENSAVER_MS = 20000;
constexpr uint32_t LIFE_STEP_MS = 120;
constexpr int SCREENSAVER_EVERY_MIN = 10;
constexpr uint8_t MIN_BOOT_BRIGHTNESS = 20;

Settings g_settings;
uint32_t g_readyUntil = 0;
bool g_wasRunning = false;

bool g_saverActive = false;
uint32_t g_saverStart = 0, g_saverLastStep = 0;
int g_saverLastSlot = -1;

int mod86400(long v) {
  v %= 86400;
  return v < 0 ? v + 86400 : v;
}

// Day/night brightness from today's sunrise/sunset (compared as time of day, so
// slightly stale weather still works). Falls back to 07:00 / 19:00.
uint8_t targetBrightness(const SysStatus& s) {
  long now = time(nullptr) + s.utcOffset;
  long sunrise = s.weather.valid && s.weather.sunrise ? s.weather.sunrise + s.utcOffset : 7 * 3600;
  long sunset = s.weather.valid && s.weather.sunset ? s.weather.sunset + s.utcOffset : 19 * 3600;
  int t = mod86400(now);
  int rise = mod86400(sunrise + g_settings.sunriseOffsetMin * 60L);
  int set = mod86400(sunset + g_settings.sunsetOffsetMin * 60L);
  bool day;
  if (rise == set) {
    day = true;
  } else if (rise < set) {
    day = t >= rise && t < set;
  } else {
    day = t >= rise || t < set;
  }
  return day ? g_settings.dayBrightness : g_settings.nightBrightness;
}

// Run the screensaver for 20 s at every 10-minute mark.
bool screensaverTick(const SysStatus& s) {
  uint32_t now = millis();
  if (g_saverActive) {
    if (now - g_saverStart >= SCREENSAVER_MS) {
      g_saverActive = false;
      return false;
    }
    if (now - g_saverLastStep >= LIFE_STEP_MS) {
      g_saverLastStep = now;
      display::screensaverStep();
    }
    return true;
  }

  time_t local = time(nullptr) + s.utcOffset;
  struct tm t;
  gmtime_r(&local, &t);
  int slot = t.tm_hour * 60 + t.tm_min;
  if (t.tm_min % SCREENSAVER_EVERY_MIN == 0 && t.tm_sec < 2 && slot != g_saverLastSlot) {
    g_saverLastSlot = slot;
    g_saverActive = true;
    g_saverStart = g_saverLastStep = now;
    display::screensaverStart();
    return true;
  }
  return false;
}

}  // namespace

void setup() {
  Serial.begin(115200);
  Serial.setTxTimeoutMs(0);  // never stall if USB is attached but nobody is reading
  // Give a USB host up to 1.5 s to open the port so the boot log isn't lost.
  // With a plain USB charger this just times out.
  for (uint32_t t = millis(); !Serial && millis() - t < 1500;) delay(10);
  Serial.println("\n=== VFD clock starting ===");
  randomSeed(esp_random());

  diag::begin();
  config::load(g_settings);

  // Start dim: this sits on a nightstand and may reboot at 3am.
  display::begin(max<uint8_t>(g_settings.nightBrightness, MIN_BOOT_BRIGHTNESS));

  diag::ResetInfo rst = diag::lastReset();
  if (rst.abnormal) {
    char title[40], counts[48];
    snprintf(title, sizeof(title), "Restarted: %s", rst.name);
    snprintf(counts, sizeof(counts), "%u brownouts, %u crashes in %u boots", diag::brownoutCount(),
             diag::crashCount(), diag::bootCount());
    display::drawNotice(title, rst.meaning, counts);
    delay(3000);
  }

  status::setMessage("Starting", "Firmware up, starting WiFi");
  WiFi.mode(WIFI_STA);  // brings up the network stack before the web server binds
  portal::begin(g_settings);
  net::begin(g_settings);
}

void loop() {
  portal::loop();

  // USB debug console: 's' dumps the frame currently on the display.
  while (Serial.available()) {
    if (Serial.read() == 's') display::screenshot(Serial);
  }

  if (portal::restartRequested()) {
    display::drawNotice("Settings saved", "Restarting...");
    delay(500);
    ESP.restart();
  }

  SysStatus s = status::snapshot();

  switch (s.mode) {
    case Mode::Booting:
      display::drawBoot(s);
      break;

    case Mode::Portal:
      display::drawPortal(s, WiFi.softAPgetStationNum(), g_settings.ssid.c_str());
      break;

    case Mode::Running:
      if (!g_wasRunning) {
        g_wasRunning = true;
        g_readyUntil = millis() + READY_SCREEN_MS;
      }
      if ((int32_t)(millis() - g_readyUntil) < 0) {
        display::drawBoot(s);  // "Ready - Settings: http://<ip>/"
        break;
      }
      display::setBrightness(targetBrightness(s));
      if (!screensaverTick(s)) display::drawClock(s);
      break;
  }

  delay(20);
}
