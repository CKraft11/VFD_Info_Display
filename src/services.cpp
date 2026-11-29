#include "services.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <math.h>

#include <memory>
#include <utility>

namespace {

constexpr uint16_t CONNECT_TIMEOUT_MS = 5000;
constexpr uint16_t READ_TIMEOUT_MS = 8000;

// Describe a non-200 result in a few words that fit on the display.
void describeHttpError(int code, char* err, size_t errLen) {
  switch (code) {
    case 401: snprintf(err, errLen, "API key rejected (401)"); break;
    case 404: snprintf(err, errLen, "Not found (404)"); break;
    case 429: snprintf(err, errLen, "Rate limited (429)"); break;
    default:
      if (code < 0) {
        snprintf(err, errLen, "%s", HTTPClient::errorToString(code).c_str());
      } else {
        snprintf(err, errLen, "HTTP error %d", code);
      }
  }
}

// GET url and parse the JSON body (optionally filtered) into doc.
bool getJson(const String& url, JsonDocument& doc, const JsonDocument* filter, char* err, size_t errLen,
             int* httpCodeOut = nullptr) {
  // HTTPS for services that require it. Certificates aren't checked (there's no CA
  // bundle on the board); only public, read-only data is fetched this way.
  // The TLS client is large, so it lives on the heap and only when needed.
  std::unique_ptr<WiFiClient> client;
  if (url.startsWith("https://")) {
    auto secure = new WiFiClientSecure();
    secure->setInsecure();
    client.reset(secure);
  } else {
    client.reset(new WiFiClient());
  }
  HTTPClient http;
  http.setConnectTimeout(CONNECT_TIMEOUT_MS);
  http.setTimeout(READ_TIMEOUT_MS);
  http.useHTTP10(true);  // no chunked encoding, so the body can be streamed into the parser
  if (!http.begin(*client, url)) {
    snprintf(err, errLen, "Bad URL");
    return false;
  }
  int code = http.GET();
  if (httpCodeOut) *httpCodeOut = code;
  if (code != HTTP_CODE_OK) {
    describeHttpError(code, err, errLen);
    http.end();
    return false;
  }
  DeserializationError de = filter
      ? deserializeJson(doc, http.getStream(), DeserializationOption::Filter(*filter))
      : deserializeJson(doc, http.getStream());
  http.end();
  if (de) {
    snprintf(err, errLen, "Bad JSON: %s", de.c_str());
    return false;
  }
  return true;
}

float cToF(float c) { return c * 9.0f / 5.0f + 32.0f; }

// OpenWeatherMap icon code ("01d", "10n", ...) -> WxIcon | WX_NIGHT.
uint8_t iconFromCode(const char* code) {
  if (!code || strlen(code) < 3) return WX_NONE;
  int n = atoi(code);
  uint8_t icon = n == 1 ? WX_CLEAR : n == 2 ? WX_PARTLY : (n == 3 || n == 4) ? WX_CLOUD
               : (n == 9 || n == 10) ? WX_RAIN : n == 11 ? WX_STORM : n == 13 ? WX_SNOW
               : n == 50 ? WX_FOG : WX_CLOUD;
  return icon | (code[2] == 'n' ? WX_NIGHT : 0);
}

// US EPA AQI for a PM2.5 concentration (ug/m3), 2024 breakpoints.
int usAqiFromPm25(float c) {
  struct Band { float cLo, cHi; int iLo, iHi; };
  static const Band bands[] = {
      {0.0f, 9.0f, 0, 50},        {9.1f, 35.4f, 51, 100},     {35.5f, 55.4f, 101, 150},
      {55.5f, 125.4f, 151, 200},  {125.5f, 225.4f, 201, 300}, {225.5f, 325.4f, 301, 500},
  };
  c = floorf(c * 10) / 10;  // EPA truncates to one decimal
  for (const Band& b : bands) {
    if (c <= b.cHi) return lroundf((b.iHi - b.iLo) / (b.cHi - b.cLo) * (max(c, b.cLo) - b.cLo) + b.iLo);
  }
  return 500;
}

}  // namespace

namespace services {

bool checkInternet(char* err, size_t errLen) {
  IPAddress ip;
  if (WiFi.hostByName("pool.ntp.org", ip) == 1 && ip != IPAddress(0, 0, 0, 0)) return true;
  if (WiFi.hostByName("api.openweathermap.org", ip) == 1 && ip != IPAddress(0, 0, 0, 0)) return true;
  snprintf(err, errLen, "DNS lookups failing");
  return false;
}

bool locationFromZip(const String& zip, const String& apiKey, Location& out, char* err, size_t errLen) {
  if (apiKey.isEmpty()) {
    snprintf(err, errLen, "ZIP lookup needs API key");
    return false;
  }
  String q = zip;
  q.trim();
  if (q.indexOf(',') < 0) q += ",US";
  JsonDocument doc;
  if (!getJson("http://api.openweathermap.org/geo/1.0/zip?zip=" + q + "&appid=" + apiKey, doc, nullptr, err,
               errLen)) {
    return false;
  }
  if (!doc["lat"].is<float>() || !doc["lon"].is<float>()) {
    snprintf(err, errLen, "ZIP not recognised");
    return false;
  }
  out.lat = doc["lat"];
  out.lon = doc["lon"];
  out.city = doc["name"] | "";
  out.valid = true;
  return true;
}

bool locationFromIp(Location& out, long& utcOffset, char* err, size_t errLen) {
  JsonDocument doc;
  if (!getJson("http://ip-api.com/json/?fields=status,message,city,lat,lon,offset", doc, nullptr, err, errLen)) {
    return false;
  }
  if (strcmp(doc["status"] | "", "success") != 0) {
    snprintf(err, errLen, "IP lookup: %s", doc["message"] | "failed");
    return false;
  }
  out.lat = doc["lat"];
  out.lon = doc["lon"];
  out.city = doc["city"] | "";
  out.valid = true;
  utcOffset = doc["offset"] | utcOffset;
  return true;
}

bool fetchWeather(const Location& loc, const String& apiKey, Weather& out, long& utcOffset, char* err,
                  size_t errLen) {
  // Keep only the fields we draw: the full One Call response is ~10 KB.
  JsonDocument filter;
  filter["timezone_offset"] = true;
  JsonObject cur = filter["current"].to<JsonObject>();
  cur["temp"] = true;
  cur["humidity"] = true;
  cur["wind_speed"] = true;
  cur["sunrise"] = true;
  cur["sunset"] = true;
  cur["weather"][0]["main"] = true;
  JsonObject day = filter["daily"][0].to<JsonObject>();
  day["temp"]["min"] = true;
  day["temp"]["max"] = true;
  day["summary"] = true;
  day["sunrise"] = true;
  day["sunset"] = true;
  day["dt"] = true;
  day["moon_phase"] = true;
  day["weather"][0]["icon"] = true;
  JsonObject hour = filter["hourly"][0].to<JsonObject>();
  hour["dt"] = true;
  hour["temp"] = true;
  hour["pop"] = true;
  hour["weather"][0]["icon"] = true;
  JsonObject alert = filter["alerts"][0].to<JsonObject>();
  alert["event"] = true;
  alert["sender_name"] = true;
  alert["end"] = true;
  alert["description"] = true;

  char url[256];
  snprintf(url, sizeof(url),
           "http://api.openweathermap.org/data/3.0/onecall?lat=%.4f&lon=%.4f"
           "&exclude=minutely&units=metric&appid=%s",
           loc.lat, loc.lon, apiKey.c_str());

  JsonDocument doc;
  int code = 0;
  if (!getJson(url, doc, &filter, err, errLen, &code)) {
    if (code == 401) snprintf(err, errLen, "Key rejected (needs One Call 3.0)");
    return false;
  }

  JsonObject current = doc["current"];
  JsonObject today = doc["daily"][0];
  if (current.isNull() || !current["temp"].is<float>()) {
    snprintf(err, errLen, "Weather data incomplete");
    return false;
  }

  Weather w;
  w.valid = true;
  w.fetchedAtMs = millis();
  w.tempF = cToF(current["temp"]);
  w.highF = cToF(today["temp"]["max"] | (float)current["temp"]);
  w.lowF = cToF(today["temp"]["min"] | (float)current["temp"]);
  w.humidity = current["humidity"] | 0.0f;
  w.windMph = (current["wind_speed"] | 0.0f) * 2.237f;
  strlcpy(w.main, current["weather"][0]["main"] | "", sizeof(w.main));
  strlcpy(w.summary, today["summary"] | "", sizeof(w.summary));
  w.sunrise = current["sunrise"] | (today["sunrise"] | 0L);
  w.sunset = current["sunset"] | (today["sunset"] | 0L);
  w.sunriseTomorrow = doc["daily"][1]["sunrise"] | 0L;
  JsonArray hourly = doc["hourly"];
  w.hourStart = hourly[0]["dt"] | 0L;
  for (JsonObject h : hourly) {
    if (w.hourCount >= Weather::HOURS) break;
    w.hourTempF[w.hourCount] = lroundf(cToF(h["temp"] | 0.0f));
    w.hourPop[w.hourCount] = constrain(lroundf((h["pop"] | 0.0f) * 100), 0, 100);
    w.hourIcon[w.hourCount] = iconFromCode(h["weather"][0]["icon"]);
    w.hourCount++;
  }
  for (JsonObject d : doc["daily"].as<JsonArray>()) {
    if (w.dayCount >= Weather::DAYS) break;
    w.dayDt[w.dayCount] = d["dt"] | 0L;
    w.dayHiF[w.dayCount] = lroundf(cToF(d["temp"]["max"] | 0.0f));
    w.dayLoF[w.dayCount] = lroundf(cToF(d["temp"]["min"] | 0.0f));
    w.dayIcon[w.dayCount] = iconFromCode(d["weather"][0]["icon"]) & ~WX_NIGHT;
    w.dayCount++;
  }
  w.moonPhase = today["moon_phase"] | -1.0f;

  JsonArray alerts = doc["alerts"];
  w.alertCount = alerts.size();
  if (w.alertCount) {
    JsonObject a = alerts[0];
    strlcpy(w.alertEvent, a["event"] | "Weather alert", sizeof(w.alertEvent));
    strlcpy(w.alertSender, a["sender_name"] | "", sizeof(w.alertSender));
    strlcpy(w.alertText, a["description"] | "", sizeof(w.alertText));
    for (char* p = w.alertText; *p; p++) {
      if (*p == '\n' || *p == '\r' || *p == '\t') *p = ' ';
    }
    w.alertEnd = a["end"] | 0L;
  }
  out = w;

  if (doc["timezone_offset"].is<long>()) utcOffset = doc["timezone_offset"];
  return true;
}

bool fetchAirQuality(const Location& loc, const String& apiKey, int& aqi, float& pm25, char* err, size_t errLen) {
  char url[200];
  snprintf(url, sizeof(url), "http://api.openweathermap.org/data/2.5/air_pollution?lat=%.4f&lon=%.4f&appid=%s",
           loc.lat, loc.lon, apiKey.c_str());
  JsonDocument filter;
  filter["list"][0]["components"]["pm2_5"] = true;
  JsonDocument doc;
  if (!getJson(url, doc, &filter, err, errLen)) return false;
  JsonVariant v = doc["list"][0]["components"]["pm2_5"];
  if (!v.is<float>()) {
    snprintf(err, errLen, "No PM2.5 reading");
    return false;
  }
  pm25 = v.as<float>();
  aqi = usAqiFromPm25(pm25);
  return true;
}

float feltRadiusKm(float mag) { return powf(10, 0.45f * mag + 0.055f); }

// One USGS query; appends quakes to list (up to cap) with distance and bearing from loc.
bool queryQuakes(const Location& loc, float radiusKm, float minMag, const char* start, int limit, Quake* list,
                 int& n, int cap, char* err, size_t errLen) {
  char url[300];
  snprintf(url, sizeof(url),
           "https://earthquake.usgs.gov/fdsnws/event/1/query?format=geojson&latitude=%.3f&longitude=%.3f"
           "&maxradiuskm=%.0f&minmagnitude=%.1f&starttime=%s&orderby=time&limit=%d",
           loc.lat, loc.lon, radiusKm, minMag, start, limit);
  JsonDocument filter;
  JsonObject p = filter["features"][0]["properties"].to<JsonObject>();
  for (const char* k : {"mag", "place", "time", "felt"}) p[k] = true;
  filter["features"][0]["geometry"]["coordinates"] = true;
  JsonDocument doc;
  if (!getJson(url, doc, &filter, err, errLen)) return false;

  const float R = 6371, rad = (float)M_PI / 180;
  float lat1 = loc.lat * rad;
  for (JsonObject f : doc["features"].as<JsonArray>()) {
    if (n >= cap) break;
    Quake& e = list[n++];
    JsonObject pr = f["properties"];
    e.mag = pr["mag"] | 0.0f;
    strlcpy(e.place, pr["place"] | "", sizeof(e.place));
    e.time = (time_t)(pr["time"].as<long long>() / 1000);
    e.felt = pr["felt"] | 0;  // null when nobody reported
    JsonArray c = f["geometry"]["coordinates"];
    float lon2 = (c[0] | 0.0f) * rad, lat2 = (c[1] | 0.0f) * rad;
    e.depthKm = c[2] | 0.0f;
    float dLat = lat2 - lat1, dLon = lon2 - loc.lon * rad;
    float a = sinf(dLat / 2) * sinf(dLat / 2) + cosf(lat1) * cosf(lat2) * sinf(dLon / 2) * sinf(dLon / 2);
    e.distKm = 2 * R * asinf(sqrtf(a));
    float b = atan2f(sinf(dLon) * cosf(lat2), cosf(lat1) * sinf(lat2) - sinf(lat1) * cosf(lat2) * cosf(dLon));
    e.bearingDeg = ((int)lroundf(b / rad) + 360) % 360;
  }
  return true;
}

bool fetchQuakes(const Location& loc, float searchKm, float minMag, int lookbackHours, Quakes& out,
                 char* err, size_t errLen) {
  time_t since = time(nullptr) - lookbackHours * 3600L;
  struct tm t;
  gmtime_r(&since, &t);
  char start[24];
  strftime(start, sizeof(start), "%Y-%m-%dT%H:%M:%S", &t);

  // Two small queries instead of one large one: small quakes close by, and the rarer
  // bigger ones that can be felt from farther away. M3.5's felt range is ~42 km, so the
  // first query covers everything below that.
  const float BIG = 3.5f;
  const int CAP = 16;
  Quake found[CAP];
  int n = 0;
  if (!queryQuakes(loc, feltRadiusKm(BIG), minMag, start, 8, found, n, CAP, err, errLen)) return false;
  if (!queryQuakes(loc, searchKm, BIG, start, 8, found, n, CAP, err, errLen)) return false;

  // Newest first, drop the second copy of quakes both queries returned, and keep only
  // those close enough to feel.
  for (int i = 1; i < n; i++)
    for (int j = i; j > 0 && found[j].time > found[j - 1].time; j--) std::swap(found[j], found[j - 1]);
  Quakes q;
  q.valid = true;
  for (int i = 0; i < n && q.count < Quakes::MAX; i++) {
    if (i && found[i].time == found[i - 1].time && found[i].mag == found[i - 1].mag) continue;
    if (found[i].distKm <= feltRadiusKm(found[i].mag)) q.q[q.count++] = found[i];
  }
  out = q;
  return true;
}

}  // namespace services
