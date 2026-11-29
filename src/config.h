// Persistent user settings (stored in NVS under the "config" namespace).
#pragma once

#include <Arduino.h>

struct Settings {
  String ssid;
  String pass;
  String zip;
  String apiKey;
  int dayBrightness = 255;
  int nightBrightness = 26;
  int sunriseOffsetMin = 0;  // +delay / -advance the switch to day brightness
  int sunsetOffsetMin = 0;   // +delay / -advance the switch to night brightness
  int clockFace = 0;         // ClockFace: 0 geometric digits, 1 flip cards
  int nightStartMin = 22 * 60;  // night screen from (minute of day)...
  int nightEndMin = 6 * 60;     // ...until
  int morningLenMin = 180;      // morning briefing is the main screen this long after; 0 = off
};

// Cached location, resolved once from ZIP or IP and reused across boots.
struct Location {
  bool valid = false;
  float lat = 0;
  float lon = 0;
  String city;
};

namespace config {

void load(Settings& out);
void save(const Settings& s);

bool hasWifi(const Settings& s);

Location loadLocation();
void saveLocation(const Location& loc);
void clearLocation();

// Last known UTC offset (seconds), so the clock is right before weather loads.
long loadUtcOffset();
void saveUtcOffset(long seconds);

int clampBrightness(int v);
int clampOffsetMinutes(int v);

}  // namespace config
