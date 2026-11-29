#include "config.h"

#include <Preferences.h>
#include <climits>

// Key names match the original firmware so existing settings survive the update.
static const char* NS = "config";

namespace config {

int clampBrightness(int v) { return constrain(v, 0, 255); }
int clampOffsetMinutes(int v) { return constrain(v, -720, 720); }

void load(Settings& out) {
  Preferences p;
  p.begin(NS, true);
  out.ssid = p.getString("ssid", "");
  out.pass = p.getString("pass", "");
  out.zip = p.getString("zip", "");
  out.apiKey = p.getString("apiKey", "");
  out.dayBrightness = clampBrightness(p.getInt("dayBright", 255));
  out.nightBrightness = clampBrightness(p.getInt("nightBright", 26));
  out.sunriseOffsetMin = clampOffsetMinutes(p.getInt("sunriseOffset", 0));
  out.sunsetOffsetMin = clampOffsetMinutes(p.getInt("sunsetOffset", 0));
  out.clockFace = constrain(p.getInt("face", 0), 0, 1);
  out.nightStartMin = constrain(p.getInt("nightStart", 22 * 60), 0, 1439);
  out.nightEndMin = constrain(p.getInt("nightEnd", 6 * 60), 0, 1439);
  out.morningLenMin = constrain(p.getInt("morningLen", 180), 0, 720);
  p.end();
}

void save(const Settings& s) {
  Preferences p;
  p.begin(NS, false);
  p.putString("ssid", s.ssid);
  p.putString("pass", s.pass);
  p.putString("zip", s.zip);
  p.putString("apiKey", s.apiKey);
  p.putInt("dayBright", clampBrightness(s.dayBrightness));
  p.putInt("nightBright", clampBrightness(s.nightBrightness));
  p.putInt("sunriseOffset", clampOffsetMinutes(s.sunriseOffsetMin));
  p.putInt("sunsetOffset", clampOffsetMinutes(s.sunsetOffsetMin));
  p.putInt("face", constrain(s.clockFace, 0, 1));
  p.putInt("nightStart", constrain(s.nightStartMin, 0, 1439));
  p.putInt("nightEnd", constrain(s.nightEndMin, 0, 1439));
  p.putInt("morningLen", constrain(s.morningLenMin, 0, 720));
  p.end();
}

bool hasWifi(const Settings& s) { return s.ssid.length() > 0; }

Location loadLocation() {
  Location loc;
  Preferences p;
  p.begin(NS, true);
  if (p.isKey("lat") && p.isKey("lon")) {
    loc.lat = p.getFloat("lat", 0);
    loc.lon = p.getFloat("lon", 0);
    loc.city = p.getString("city", "");
    loc.valid = !(loc.lat == 0 && loc.lon == 0);
  }
  p.end();
  return loc;
}

void saveLocation(const Location& loc) {
  Preferences p;
  p.begin(NS, false);
  p.putFloat("lat", loc.lat);
  p.putFloat("lon", loc.lon);
  p.putString("city", loc.city);
  p.end();
}

void clearLocation() {
  Preferences p;
  p.begin(NS, false);
  p.remove("lat");
  p.remove("lon");
  p.remove("city");
  p.end();
}

long loadUtcOffset() {
  Preferences p;
  p.begin(NS, true);
  long v = p.getLong("utcOffset", -6 * 3600);  // US Central until weather says otherwise
  p.end();
  return v;
}

void saveUtcOffset(long seconds) {
  Preferences p;
  p.begin(NS, false);
  if (p.getLong("utcOffset", LONG_MIN) != seconds) p.putLong("utcOffset", seconds);
  p.end();
}

}  // namespace config
