#include "services.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>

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
  WiFiClient client;
  HTTPClient http;
  http.setConnectTimeout(CONNECT_TIMEOUT_MS);
  http.setTimeout(READ_TIMEOUT_MS);
  http.useHTTP10(true);  // no chunked encoding, so the body can be streamed into the parser
  if (!http.begin(client, url)) {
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
  JsonObject hour = filter["hourly"][0].to<JsonObject>();
  hour["dt"] = true;
  hour["temp"] = true;
  hour["pop"] = true;

  char url[256];
  snprintf(url, sizeof(url),
           "http://api.openweathermap.org/data/3.0/onecall?lat=%.4f&lon=%.4f"
           "&exclude=minutely,alerts&units=metric&appid=%s",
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
  JsonArray hourly = doc["hourly"];
  w.hourStart = hourly[0]["dt"] | 0L;
  for (JsonObject h : hourly) {
    if (w.hourCount >= Weather::HOURS) break;
    w.hourTempF[w.hourCount] = lroundf(cToF(h["temp"] | 0.0f));
    w.hourPop[w.hourCount] = constrain(lroundf((h["pop"] | 0.0f) * 100), 0, 100);
    w.hourCount++;
  }
  out = w;

  if (doc["timezone_offset"].is<long>()) utcOffset = doc["timezone_offset"];
  return true;
}

}  // namespace services
