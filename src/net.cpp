#include "net.h"

#include <WiFi.h>

#include "services.h"
#include "status.h"

namespace {

constexpr uint32_t WIFI_CONNECT_TIMEOUT_MS = 20000;
constexpr uint32_t WIFI_RETRY_INTERVAL_MS = 60000;     // while the setup hotspot is up
constexpr uint32_t WIFI_LOST_PORTAL_AFTER_MS = 180000;  // open hotspot if WiFi stays down this long
constexpr uint32_t WIFI_RECONNECT_INTERVAL_MS = 30000;
constexpr uint32_t INTERNET_RETRY_MS = 10000;
constexpr uint32_t NTP_TIMEOUT_MS = 20000;
constexpr uint32_t WEATHER_INTERVAL_MS = 120000;
constexpr uint32_t WEATHER_RETRY_MS = 30000;
constexpr uint32_t AIR_INTERVAL_MS = 15 * 60000;  // the source updates hourly
constexpr uint32_t AIR_RETRY_MS = 2 * 60000;
constexpr uint32_t QUAKE_INTERVAL_MS = 10 * 60000;
constexpr uint32_t QUAKE_RETRY_MS = 3 * 60000;
constexpr float QUAKE_SEARCH_KM = 300;     // only quakes close enough to feel are kept (see feltRadiusKm)
constexpr float QUAKE_MIN_MAG = 2.5;       // roughly where people start to feel them
constexpr int QUAKE_LOOKBACK_HOURS = 48;
constexpr time_t MIN_VALID_EPOCH = 1700000000;  // Nov 2023: anything earlier means "not synced"

Settings g_settings;
Location g_location;
volatile uint8_t g_lastDisconnectReason = 0;
volatile uint8_t g_authFailures = 0;  // handshake/auth rejections during the current attempt

// ---------------------------------------------------------------- helpers

const char* describeDisconnect(uint8_t reason) {
  switch (reason) {
    case WIFI_REASON_NO_AP_FOUND: return "network not found";
    case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY: return "security mode mismatch";
    case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD: return "security too weak/strong";
    case WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD: return "signal too weak";
    case WIFI_REASON_AUTH_FAIL:
    case WIFI_REASON_AUTH_EXPIRE:
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_MIC_FAILURE: return "wrong password?";
    case WIFI_REASON_ASSOC_FAIL:
    case WIFI_REASON_ASSOC_EXPIRE:
    case WIFI_REASON_ASSOC_TOOMANY: return "router refused";
    case WIFI_REASON_BEACON_TIMEOUT: return "signal lost";
    case 0: return "timed out";
    default: return "connection failed";
  }
}

bool isAuthFailure(uint8_t reason) {
  return reason == WIFI_REASON_AUTH_FAIL || reason == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
         reason == WIFI_REASON_HANDSHAKE_TIMEOUT || reason == WIFI_REASON_MIC_FAILURE;
}

// "Connected" means associated AND holding a real DHCP lease.
bool wifiUp() { return WiFi.status() == WL_CONNECTED && WiFi.localIP() != IPAddress(0, 0, 0, 0); }

void publishWifi() {
  bool up = wifiUp();
  String ip = up ? WiFi.localIP().toString() : String();
  int rssi = up ? WiFi.RSSI() : 0;
  status::update([&](SysStatus& s) {
    s.wifiConnected = up;
    strlcpy(s.ip, ip.c_str(), sizeof(s.ip));
    s.rssi = rssi;
    if (!up) s.internetOk = false;
  });
}

void onWifiEvent(WiFiEvent_t event, WiFiEventInfo_t info) {
  switch (event) {
    case ARDUINO_EVENT_WIFI_STA_DISCONNECTED:
      g_lastDisconnectReason = info.wifi_sta_disconnected.reason;
      if (isAuthFailure(g_lastDisconnectReason)) g_authFailures++;
      Serial.printf("[wifi] disconnected, reason %u (%s)\n", g_lastDisconnectReason,
                    describeDisconnect(g_lastDisconnectReason));
      break;
    case ARDUINO_EVENT_WIFI_STA_GOT_IP:
      Serial.printf("[wifi] got IP %s\n", WiFi.localIP().toString().c_str());
      break;
    case ARDUINO_EVENT_WIFI_AP_STACONNECTED:
      Serial.println("[wifi] device joined setup hotspot");
      break;
    default:
      break;
  }
}

// ---------------------------------------------------------------- hotspot

void startHotspot(const char* reason) {
  bool already = status::snapshot().apActive;
  if (!already) {
    Serial.printf("[wifi] starting setup hotspot (%s)\n", reason);
    WiFi.mode(WIFI_AP_STA);
    WiFi.softAP(net::AP_SSID);
  }
  status::update([&](SysStatus& s) {
    s.apActive = true;
    strlcpy(s.portalReason, reason, sizeof(s.portalReason));
  });
}

void stopHotspot() {
  if (!status::snapshot().apActive) return;
  Serial.println("[wifi] stopping setup hotspot");
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  status::update([](SysStatus& s) {
    s.apActive = false;
    s.portalReason[0] = '\0';
  });
}

// ---------------------------------------------------------------- WiFi

// Look for the saved network before trying to join it, so a network that no
// longer exists is reported as such instead of as a vague timeout.
// Returns RSSI, or 0 if not seen (hidden networks also show up as 0).
// Case-insensitive edit distance, capped: we only care whether it's <= 2.
int editDistance(const String& a, const String& b) {
  const int n = a.length(), m = b.length();
  if (abs(n - m) > 2 || n > 32 || m > 32) return 99;
  int prev[33], cur[33];
  for (int j = 0; j <= m; j++) prev[j] = j;
  for (int i = 1; i <= n; i++) {
    cur[0] = i;
    for (int j = 1; j <= m; j++) {
      int cost = tolower(a[i - 1]) == tolower(b[j - 1]) ? 0 : 1;
      cur[j] = min(min(prev[j] + 1, cur[j - 1] + 1), prev[j - 1] + cost);
    }
    memcpy(prev, cur, sizeof(int) * (m + 1));
  }
  return prev[m];
}

bool g_ssidSecured = false;  // from the last scan: does the saved network need a password?

int scanForSsid(const String& ssid) {
  status::setMessage("Scanning WiFi", "Looking for \"%s\"", ssid.c_str());
  int n = WiFi.scanNetworks(false, true);
  int best = 0;
  String close;
  int closeDist = 99;

  // Collect unique names, strongest first, for the settings page dropdown.
  char names[SysStatus::MAX_NEARBY][33];
  int rssis[SysStatus::MAX_NEARBY];
  int count = 0;
  for (int i = 0; i < n; i++) {
    String name = WiFi.SSID(i);
    int r = WiFi.RSSI(i);
    if (name == ssid && (best == 0 || r > best)) {
      best = r;
      g_ssidSecured = WiFi.encryptionType(i) != WIFI_AUTH_OPEN;
    }
    if (name.isEmpty()) continue;
    if (name != ssid) {
      int d = editDistance(name, ssid);
      if (d <= 2 && d < closeDist) {
        closeDist = d;
        close = name;
      }
    }
    int k;
    for (k = 0; k < count && strcmp(names[k], name.c_str()) != 0; k++) {}
    if (k < count) {
      if (r > rssis[k]) rssis[k] = r;
      continue;
    }
    if (count < SysStatus::MAX_NEARBY) {
      strlcpy(names[count], name.c_str(), 33);
      rssis[count++] = r;
    }
  }
  // Insertion sort by signal strength.
  for (int i = 1; i < count; i++) {
    for (int j = i; j > 0 && rssis[j] > rssis[j - 1]; j--) {
      std::swap(rssis[j], rssis[j - 1]);
      char tmp[33];
      memcpy(tmp, names[j], 33);
      memcpy(names[j], names[j - 1], 33);
      memcpy(names[j - 1], tmp, 33);
    }
  }
  if (best) close = "";  // exact match present, no hint needed
  status::update([&](SysStatus& s) {
    memcpy(s.nearby, names, sizeof(names[0]) * count);
    s.nearbyCount = count;
    strlcpy(s.closeMatch, close.c_str(), sizeof(s.closeMatch));
  });

  Serial.printf("[wifi] scan: %d networks, \"%s\" %s%s%s\n", n, ssid.c_str(),
                best ? String(best).c_str() : "not seen", close.length() ? ", similar: " : "", close.c_str());
  WiFi.scanDelete();
  return best;
}

// One connection attempt. On failure fills why.
bool connectWifi(char* why, size_t whyLen) {
  const String& ssid = g_settings.ssid;
  status::setStep(Step::Wifi, StepState::Active);

  int rssi = scanForSsid(ssid);
  if (rssi && g_ssidSecured && g_settings.pass.isEmpty()) {
    snprintf(why, whyLen, "\"%s\" needs a password", ssid.c_str());
    status::setStep(Step::Wifi, StepState::Failed);
    return false;
  }

  status::setMessage("Connecting to WiFi", "\"%s\"", ssid.c_str());
  g_lastDisconnectReason = 0;
  g_authFailures = 0;
  WiFi.disconnect(false, false);
  delay(100);
  WiFi.begin(ssid.c_str(), g_settings.pass.isEmpty() ? nullptr : g_settings.pass.c_str());

  uint32_t start = millis();
  while (millis() - start < WIFI_CONNECT_TIMEOUT_MS) {
    if (wifiUp()) {
      publishWifi();
      status::setStep(Step::Wifi, StepState::Done);
      Serial.printf("[wifi] connected to \"%s\", IP %s, RSSI %d\n", ssid.c_str(),
                    WiFi.localIP().toString().c_str(), WiFi.RSSI());
      return true;
    }
    uint32_t elapsed = (millis() - start) / 1000;
    if (WiFi.status() == WL_CONNECTED) {
      status::setDetail("\"%s\"  getting IP... %lus", ssid.c_str(), elapsed);
    } else if (rssi) {
      status::setDetail("\"%s\"  %ddBm  %lus", ssid.c_str(), rssi, elapsed);
    } else {
      status::setDetail("\"%s\" (not seen)  %lus", ssid.c_str(), elapsed);
    }
    // Mesh routers sometimes time out a handshake, so one rejection proves nothing;
    // three in one attempt almost always means the password is wrong.
    if (g_authFailures >= 3) break;
    delay(250);
  }

  uint8_t reason = g_lastDisconnectReason;
  WiFi.disconnect(false, false);
  publishWifi();
  String close = status::snapshot().closeMatch;
  if (rssi && g_ssidSecured && g_settings.pass.isEmpty()) {
    snprintf(why, whyLen, "\"%s\" needs a password", ssid.c_str());
  } else if (!rssi && close.length()) {
    snprintf(why, whyLen, "\"%s\" not found. Typo of \"%s\"?", ssid.c_str(), close.c_str());
  } else if (!rssi && (reason == 0 || reason == WIFI_REASON_NO_AP_FOUND || reason == 36)) {
    snprintf(why, whyLen, "\"%s\" not found", ssid.c_str());
  } else if (isAuthFailure(reason) && g_authFailures < 3) {
    snprintf(why, whyLen, "WiFi handshake failed");
  } else {
    snprintf(why, whyLen, "%s", describeDisconnect(reason));
  }
  status::setStep(Step::Wifi, StepState::Failed);
  return false;
}

// Keep trying the saved network; while it fails, run the setup hotspot.
void connectWifiOrPortal() {
  char why[72];
  int attempts = 0;
  while (!connectWifi(why, sizeof(why))) {
    Serial.printf("[wifi] failed: %s\n", why);
    if (++attempts == 1) {  // one quick retry before falling back to the setup hotspot
      status::setMessage("Retrying WiFi", "%s - trying again", why);
      delay(2000);
      continue;
    }
    startHotspot(why);
    status::update([&](SysStatus& s) {
      s.mode = Mode::Portal;
      s.nextRetryMs = millis() + WIFI_RETRY_INTERVAL_MS;
    });
    // Wait, but don't scan/retry while someone is connected to the hotspot:
    // a retry can change the radio channel and kick them off the setup page.
    while (true) {
      delay(500);
      SysStatus s = status::snapshot();
      if (WiFi.softAPgetStationNum() > 0) {
        status::update([](SysStatus& st) { st.nextRetryMs = millis() + WIFI_RETRY_INTERVAL_MS; });
        continue;
      }
      if ((int32_t)(millis() - s.nextRetryMs) >= 0) break;
    }
    status::update([](SysStatus& s) { s.mode = Mode::Booting; });
  }
  stopHotspot();
  status::update([](SysStatus& s) { s.mode = Mode::Booting; });
}

// ---------------------------------------------------------------- boot steps

void waitForInternet() {
  status::setStep(Step::Internet, StepState::Active);
  char err[48];
  while (true) {
    status::setMessage("Checking internet", "Router at %s", WiFi.gatewayIP().toString().c_str());
    if (services::checkInternet(err, sizeof(err))) break;
    status::setStep(Step::Internet, StepState::Failed);
    for (int i = INTERNET_RETRY_MS / 1000; i > 0; i--) {
      status::setMessage("No internet", "%s - retry in %ds", err, i);
      delay(1000);
      if (!wifiUp()) return;  // caller will notice and reconnect
    }
    status::setStep(Step::Internet, StepState::Active);
  }
  status::update([](SysStatus& s) { s.internetOk = true; });
  status::setStep(Step::Internet, StepState::Done);
}

// Apple's servers first; Google and the NTP pool if they don't answer.
#define NTP_SERVERS "time.apple.com", "time.google.com", "pool.ntp.org"

bool timeIsValid() { return time(nullptr) > MIN_VALID_EPOCH; }

void syncTime() {
  status::setStep(Step::Time, StepState::Active);
  configTime(0, 0, NTP_SERVERS);  // UTC; offset applied in UI
  while (true) {
    uint32_t start = millis();
    while (millis() - start < NTP_TIMEOUT_MS) {
      if (timeIsValid()) {
        status::update([](SysStatus& s) { s.timeValid = true; });
        status::setStep(Step::Time, StepState::Done);
        Serial.printf("[time] synced, epoch %ld\n", (long)time(nullptr));
        return;
      }
      status::setMessage("Syncing clock", "Asking time.apple.com... %lus", (millis() - start) / 1000);
      delay(250);
    }
    status::setStep(Step::Time, StepState::Failed);
    status::setMessage("Clock sync failed", "NTP not answering - retrying");
    configTime(0, 0, NTP_SERVERS);  // restart SNTP
    delay(2000);
    status::setStep(Step::Time, StepState::Active);
  }
}

void setUtcOffset(long offset) {
  status::update([&](SysStatus& s) { s.utcOffset = offset; });
  config::saveUtcOffset(offset);
}

void setCity(const String& city) {
  status::update([&](SysStatus& s) { strlcpy(s.city, city.c_str(), sizeof(s.city)); });
}

void resolveLocation() {
  status::setStep(Step::Location, StepState::Active);
  char err[48] = "";
  long offset = status::snapshot().utcOffset;

  if (g_location.valid) {
    status::setMessage("Location", "Using saved: %s", g_location.city.c_str());
    // Without a weather key, ip-api is our only source of the (DST-aware) UTC offset.
    if (g_settings.apiKey.isEmpty()) {
      Location tmp;
      if (services::locationFromIp(tmp, offset, err, sizeof(err))) setUtcOffset(offset);
    }
  } else {
    bool ok = false;
    if (!g_settings.zip.isEmpty()) {
      status::setMessage("Finding location", "Looking up ZIP %s", g_settings.zip.c_str());
      ok = services::locationFromZip(g_settings.zip, g_settings.apiKey, g_location, err, sizeof(err));
      if (!ok) Serial.printf("[loc] ZIP lookup failed: %s\n", err);
    }
    if (!ok) {
      status::setMessage("Finding location", "Estimating from IP address");
      ok = services::locationFromIp(g_location, offset, err, sizeof(err));
      if (ok) setUtcOffset(offset);
    }
    if (ok) {
      config::saveLocation(g_location);
    } else {
      Serial.printf("[loc] IP lookup failed: %s\n", err);
      status::setMessage("Location failed", "%s", err);
      status::setStep(Step::Location, StepState::Failed);
      delay(2000);
      return;  // retried from the steady-state loop
    }
  }
  setCity(g_location.city);
  Serial.printf("[loc] %s (%.4f, %.4f)\n", g_location.city.c_str(), g_location.lat, g_location.lon);
  status::setStep(Step::Location, StepState::Done);
}

// Returns true on success.
bool updateWeather(bool showProgress) {
  if (g_settings.apiKey.isEmpty()) {
    status::update([](SysStatus& s) { strlcpy(s.weatherError, "No API key set", sizeof(s.weatherError)); });
    return false;
  }
  if (!g_location.valid) {
    status::update([](SysStatus& s) { strlcpy(s.weatherError, "No location", sizeof(s.weatherError)); });
    return false;
  }
  if (showProgress) status::setMessage("Getting weather", "OpenWeatherMap for %s", g_location.city.c_str());

  Weather w;
  long offset = status::snapshot().utcOffset;
  char err[48] = "";
  bool ok = services::fetchWeather(g_location, g_settings.apiKey, w, offset, err, sizeof(err));
  if (ok) {
    setUtcOffset(offset);
    status::update([&](SysStatus& s) {
      s.weather = w;
      s.weatherError[0] = '\0';
    });
    Serial.printf("[wx] %.1fF %s, hi %.0f lo %.0f\n", w.tempF, w.main, w.highF, w.lowF);
  } else {
    status::update([&](SysStatus& s) { strlcpy(s.weatherError, err, sizeof(s.weatherError)); });
    Serial.printf("[wx] failed: %s\n", err);
  }
  return ok;
}

// Returns true on success. Failures only log: the AQI just shows "--".
bool updateAir() {
  if (g_settings.apiKey.isEmpty() || !g_location.valid) return false;
  int aqi = -1;
  float pm25 = -1;
  char err[48] = "";
  if (!services::fetchAirQuality(g_location, g_settings.apiKey, aqi, pm25, err, sizeof(err))) {
    Serial.printf("[air] failed: %s\n", err);
    return false;
  }
  status::update([&](SysStatus& s) {
    s.aqi = aqi;
    s.pm25 = pm25;
  });
  Serial.printf("[air] PM2.5 %.1f ug/m3 -> AQI %d\n", pm25, aqi);
  return true;
}

// Returns true on success. Failures only log: the earthquake screen just doesn't show.
bool updateQuakes() {
  if (!g_location.valid) return false;
  Quakes q;
  char err[48] = "";
  if (!services::fetchQuakes(g_location, QUAKE_SEARCH_KM, QUAKE_MIN_MAG, QUAKE_LOOKBACK_HOURS, q, err,
                             sizeof(err))) {
    Serial.printf("[quake] failed: %s\n", err);
    return false;
  }
  status::update([&](SysStatus& s) { s.quakes = q; });
  Serial.printf("[quake] %d close enough to feel in the last %dh\n", q.count, QUAKE_LOOKBACK_HOURS);
  for (int i = 0; i < q.count; i++) {
    Serial.printf("[quake]   M%.1f %s, %.0f km away, %ld felt\n", q.q[i].mag, q.q[i].place, q.q[i].distKm,
                  (long)q.q[i].felt);
  }
  return true;
}

void bootWeather() {
  status::setStep(Step::Weather, StepState::Active);
  if (g_settings.apiKey.isEmpty()) {
    status::setMessage("Weather skipped", "No OpenWeatherMap API key set");
    status::setStep(Step::Weather, StepState::Skipped);
    delay(1500);
    return;
  }
  if (updateWeather(true)) {
    status::setStep(Step::Weather, StepState::Done);
  } else {
    status::setStep(Step::Weather, StepState::Failed);
    status::setMessage("Weather failed", "%s", status::snapshot().weatherError);
    delay(2500);  // long enough to read
  }
}

// ---------------------------------------------------------------- steady state

void runForever() {
  uint32_t lastWeatherAttempt = millis();
  bool lastWeatherOk = status::snapshot().weather.valid;
  uint32_t lastAirAttempt = millis();
  bool lastAirOk = status::snapshot().aqi >= 0;
  uint32_t lastQuakeAttempt = millis();
  bool lastQuakeOk = status::snapshot().quakes.valid;
  uint32_t wifiLostAt = 0;
  uint32_t lastReconnect = 0;

  while (true) {
    delay(500);
    bool up = wifiUp();
    bool wasUp = status::snapshot().wifiConnected;
    if (up != wasUp) publishWifi();

    if (!up) {
      uint32_t now = millis();
      if (!wifiLostAt) {
        wifiLostAt = now;
        lastReconnect = now;
        Serial.println("[wifi] connection lost");
      }
      if (now - lastReconnect >= WIFI_RECONNECT_INTERVAL_MS && WiFi.softAPgetStationNum() == 0) {
        lastReconnect = now;
        Serial.println("[wifi] reconnecting");
        WiFi.disconnect(false, false);
        WiFi.begin(g_settings.ssid.c_str(), g_settings.pass.isEmpty() ? nullptr : g_settings.pass.c_str());
      }
      if (now - wifiLostAt >= WIFI_LOST_PORTAL_AFTER_MS) startHotspot("WiFi lost");
      continue;
    }

    if (wifiLostAt) {
      wifiLostAt = 0;
      stopHotspot();
      status::update([](SysStatus& s) { s.internetOk = true; });
      lastWeatherAttempt = millis() - WEATHER_INTERVAL_MS;  // refresh now
    }
    status::update([](SysStatus& s) { s.rssi = WiFi.RSSI(); });

    if (!g_location.valid && millis() - lastWeatherAttempt >= WEATHER_RETRY_MS) {
      resolveLocation();
      lastWeatherAttempt = millis() - WEATHER_INTERVAL_MS;
    }

    uint32_t interval = lastWeatherOk ? WEATHER_INTERVAL_MS : WEATHER_RETRY_MS;
    if (!g_settings.apiKey.isEmpty() && millis() - lastWeatherAttempt >= interval) {
      lastWeatherAttempt = millis();
      lastWeatherOk = updateWeather(false);
    }

    uint32_t airInterval = lastAirOk ? AIR_INTERVAL_MS : AIR_RETRY_MS;
    if (!g_settings.apiKey.isEmpty() && millis() - lastAirAttempt >= airInterval) {
      lastAirAttempt = millis();
      lastAirOk = updateAir();
    }

    if (millis() - lastQuakeAttempt >= (lastQuakeOk ? QUAKE_INTERVAL_MS : QUAKE_RETRY_MS)) {
      lastQuakeAttempt = millis();
      lastQuakeOk = updateQuakes();
    }
  }
}

void netTask(void*) {
  WiFi.onEvent(onWifiEvent);
  WiFi.persistent(false);    // credentials live in our own NVS namespace only
  WiFi.setAutoReconnect(false);  // reconnects are handled explicitly above
  WiFi.mode(WIFI_STA);
  WiFi.disconnect(false, true);  // drop any association/config the IDF kept from a previous run
  delay(100);
  WiFi.mode(WIFI_STA);
  WiFi.setHostname("vfd-clock");
  // Full TX power on the C3 causes supply droop (and flaky association on
  // some boards). 15 dBm is plenty for a nightstand.
  WiFi.setTxPower(WIFI_POWER_15dBm);

  if (!config::hasWifi(g_settings)) {
    status::setStep(Step::Wifi, StepState::Failed);
    startHotspot("No WiFi saved yet");
    status::update([](SysStatus& s) { s.mode = Mode::Portal; s.nextRetryMs = 0; });
    vTaskDelete(nullptr);  // the portal reboots the device once settings are saved
    return;
  }

  // Boot sequence. Each step loops on its own until it succeeds (or gives up
  // gracefully), so the screen always says what is being attempted.
  while (true) {
    connectWifiOrPortal();
    waitForInternet();
    if (wifiUp()) break;
    status::setStep(Step::Internet, StepState::Pending);
  }
  syncTime();
  resolveLocation();
  bootWeather();
  updateAir();
  updateQuakes();

  status::setMessage("Ready", "Settings: http://%s/", WiFi.localIP().toString().c_str());
  status::update([](SysStatus& s) { s.mode = Mode::Running; });
  runForever();
}

}  // namespace

namespace net {

void begin(const Settings& settings) {
  g_settings = settings;
  g_location = config::loadLocation();
  if (g_location.valid) setCity(g_location.city);
  status::update([](SysStatus& s) { s.utcOffset = config::loadUtcOffset(); });
  // 16 KB: the TLS handshake for HTTPS services needs several KB of stack.
  xTaskCreate(netTask, "net", 16384, nullptr, 1, nullptr);
}

}  // namespace net
