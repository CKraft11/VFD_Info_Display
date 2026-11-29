// VFD nightstand clock: ESP32-C3 + Futaba GP1287 256x50 VFD.
//
// Two tasks:
//   - net task (net.cpp): WiFi, internet check, NTP, location, weather. Blocking
//     calls live there, and it reports progress through `status`.
//   - Arduino loop (this file): web settings page and drawing. Never blocks, so
//     the display keeps animating and the clock keeps ticking during network work.
//
// There are no buttons: which screen shows is decided by the time of day (see pickScene).

#include <Arduino.h>
#include <WiFi.h>

#include "config.h"
#include "diag.h"
#include "display.h"
#include "net.h"
#include "portal.h"
#include "status.h"
#include "transitions.h"

namespace {

constexpr uint32_t READY_SCREEN_MS = 2500;
constexpr uint32_t SCREENSAVER_MS = 20000;
constexpr uint32_t LIFE_STEP_MS = 120;
constexpr int SCREENSAVER_EVERY_MIN = 10;
constexpr int INTERLUDE_START_SEC = 30;  // each minute, a forecast screen replaces home...
constexpr int INTERLUDE_LEN_SEC = 10;    // ...for this long
constexpr int MORNING_WINDOW_MIN = 180;  // morning briefing rotates in for 3 h after night ends
constexpr uint32_t FORCED_SCENE_MS = 60000;
constexpr uint8_t MIN_BOOT_BRIGHTNESS = 20;

enum class Scene : uint8_t { Home, Hourly, Week, Morning, Alert, Night, Quake, Count };

Settings g_settings;
uint32_t g_readyUntil = 0;
bool g_wasRunning = false;

bool g_saverActive = false;
uint32_t g_saverStart = 0, g_saverLastStep = 0;
int g_saverLastSlot = -1;

int g_forcedScene = -1;  // debug: USB '1'..'7' pins a scene for a minute
uint32_t g_forcedAt = 0;

// ---- transitions between scenes
// Forecast interludes take turns with these, and play them in reverse on the way back.
const fx::Effect INTERLUDE_FX[] = {fx::Effect::Push, fx::Effect::Scan, fx::Effect::Blinds, fx::Effect::Melt,
                                   fx::Effect::Dissolve};
constexpr int INTERLUDE_FX_COUNT = sizeof(INTERLUDE_FX) / sizeof(INTERLUDE_FX[0]);

Scene g_shown = Scene::Count;  // what is on the glass (Count: nothing yet)
struct Transition {
  bool active = false;
  bool frozenFrom = false;  // 'from' is a still frame (the screensaver), not a live scene
  Scene from = Scene::Home, to = Scene::Home;
  fx::Effect effect = fx::Effect::Push;
  bool reverse = false;
  uint32_t start = 0, duration = 0;
} g_tx;
fx::Effect g_lastInterludeFx = fx::Effect::Push;
int g_nextInterludeFx = 0;
int g_demoFx = -1;          // debug 't': play this effect on the next change
uint32_t g_slowMotion = 1;  // debug 'm': stretch transitions 8x to watch them
uint8_t g_frameA[display::FRAME_BYTES], g_frameB[display::FRAME_BYTES], g_frameOut[display::FRAME_BYTES];

int mod86400(long v) {
  v %= 86400;
  return v < 0 ? v + 86400 : v;
}

// Is minute-of-day m inside [start, end)? The range may wrap past midnight.
bool inWindow(int m, int start, int end) {
  if (start == end) return false;
  return start < end ? (m >= start && m < end) : (m >= start || m < end);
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

// Which screen to show now:
//   - night hours: the night screen only
//   - for 3 h after night ends: the morning briefing, with the interlude cycling
//     through the clock and the forecast screens
//   - otherwise the clock, with a 10 s interlude each minute cycling through the
//     forecast screens (and any alert)
Scene pickScene(const SysStatus& s) {
  if (g_forcedScene >= 0) {
    if (millis() - g_forcedAt < FORCED_SCENE_MS) return (Scene)g_forcedScene;
    g_forcedScene = -1;
  }
  time_t local = time(nullptr) + s.utcOffset;
  struct tm t;
  gmtime_r(&local, &t);
  int m = t.tm_hour * 60 + t.tm_min;
  if (inWindow(m, g_settings.nightStartMin, g_settings.nightEndMin)) return Scene::Night;

  const Weather& wx = s.weather;
  bool morning = wx.valid &&
                 inWindow(m, g_settings.nightEndMin, (g_settings.nightEndMin + MORNING_WINDOW_MIN) % 1440);
  Scene primary = morning ? Scene::Morning : Scene::Home;
  if (wx.valid && t.tm_sec >= INTERLUDE_START_SEC && t.tm_sec < INTERLUDE_START_SEC + INTERLUDE_LEN_SEC) {
    Scene list[5];
    int n = 0;
    if (wx.alertCount) list[n++] = Scene::Alert;
    if (s.quakes.count) list[n++] = Scene::Quake;
    if (morning) list[n++] = Scene::Home;
    if (wx.hourCount >= 2) list[n++] = Scene::Hourly;
    if (wx.dayCount >= 2) list[n++] = Scene::Week;
    if (n) return list[(local / 60) % n];
  }
  return primary;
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

void renderScene(Scene sc, const SysStatus& s) {
  switch (sc) {
    case Scene::Hourly: display::drawHourly(s); break;
    case Scene::Week: display::drawWeek(s); break;
    case Scene::Morning: display::drawMorning(s); break;
    case Scene::Alert: display::drawAlert(s); break;
    case Scene::Night: display::drawNight(s); break;
    case Scene::Quake: display::drawQuake(s); break;
    default: display::drawClock(s, g_settings.clockFace); break;
  }
}

bool isMainScene(Scene sc) { return sc == Scene::Home || sc == Scene::Morning; }

// Pick an effect that suits the moment.
void startTransition(Scene from, Scene to, bool frozenFrom = false, int effect = -1) {
  fx::Effect e;
  bool reverse = false;
  if (effect >= 0) {
    e = (fx::Effect)effect;
  } else if (g_demoFx >= 0) {
    e = (fx::Effect)g_demoFx;
    g_demoFx = -1;
  } else if (frozenFrom) {
    e = fx::Effect::Dissolve;  // the screensaver settles back into the clock
  } else if (to == Scene::Night) {
    e = fx::Effect::Crt;  // switching off for the night
  } else if (from == Scene::Night) {
    e = fx::Effect::Sunrise;
  } else if (to == Scene::Quake || from == Scene::Quake) {
    e = fx::Effect::Shake;
  } else if (to == Scene::Alert || from == Scene::Alert) {
    e = fx::Effect::Glitch;
  } else if (isMainScene(to)) {
    e = g_lastInterludeFx;  // back the way we came
    reverse = true;
  } else {
    e = INTERLUDE_FX[g_nextInterludeFx];
    g_nextInterludeFx = (g_nextInterludeFx + 1) % INTERLUDE_FX_COUNT;
    g_lastInterludeFx = e;
  }
  g_tx.active = true;
  g_tx.frozenFrom = frozenFrom;
  g_tx.from = from;
  g_tx.to = to;
  g_tx.effect = e;
  g_tx.reverse = reverse;
  g_tx.start = millis();
  g_tx.duration = fx::durationMs(e) * g_slowMotion;
  Serial.printf("[ui] %s%s: scene %d -> %d\n", fx::name(e), reverse ? " (reverse)" : "", (int)from, (int)to);
}

// Draw one frame of the running transition. Returns false once it has finished.
bool transitionTick(const SysStatus& s) {
  float t = (millis() - g_tx.start) / (float)g_tx.duration;
  if (t >= 1) {
    g_tx.active = false;
    g_shown = g_tx.to;
    return false;
  }
  if (!g_tx.frozenFrom) {
    display::renderTo(g_frameA);
    renderScene(g_tx.from, s);
  }
  display::renderTo(g_frameB);
  renderScene(g_tx.to, s);
  display::renderTo(nullptr);
  fx::compose(g_tx.effect, t, g_tx.reverse, g_frameA, g_frameB, g_frameOut, millis() / 45);
  display::showFrame(g_frameOut);
  return true;
}

// Debug: put a clearly-labelled sample alert in place so the alert screen can be checked.
void toggleDemoAlert() {
  status::update([](SysStatus& s) {
    Weather& w = s.weather;
    if (w.alertCount && strcmp(w.alertSender, "VFD CLOCK (DEMO)") == 0) {
      w.alertCount = 0;
      Serial.println("[ui] demo alert off");
      return;
    }
    w.alertCount = 1;
    strlcpy(w.alertEvent, "Demo Alert", sizeof(w.alertEvent));
    strlcpy(w.alertSender, "VFD CLOCK (DEMO)", sizeof(w.alertSender));
    strlcpy(w.alertText, "This is a test of the alert screen. Real alerts come from the weather service.",
            sizeof(w.alertText));
    w.alertEnd = time(nullptr) + 3 * 3600;
    Serial.println("[ui] demo alert on (cleared by the next weather update, or 'a' again)");
  });
}

// USB debug console:
//   s  dump the current frame (PBM)      f  switch clock face (saved)
//   1-7 show home/hourly/week/morning/alert/night/earthquake for a minute, 0 back to automatic
//   a  toggle a sample alert
//   t  play the next transition effect (switches to hourly or week for a minute)
//   m  slow motion on/off for transitions (8x)
void handleSerial() {
  while (Serial.available()) {
    int c = Serial.read();
    if (c == 's') display::screenshot(Serial);
    if (c == 'f') {
      g_settings.clockFace = (g_settings.clockFace + 1) % 2;
      config::save(g_settings);
      Serial.printf("[ui] clock face %d\n", g_settings.clockFace);
    }
    if (c >= '1' && c <= '7') {
      g_forcedScene = c - '1';
      g_forcedAt = millis();
      Serial.printf("[ui] showing scene %d for a minute\n", g_forcedScene);
    }
    if (c == '0') {
      g_forcedScene = -1;
      Serial.println("[ui] automatic scenes");
    }
    if (c == 'a') toggleDemoAlert();
    if (c == 't') {
      static int next = 0;
      g_demoFx = next;
      next = (next + 1) % (int)fx::Effect::Count;
      g_forcedScene = (int)(g_shown == Scene::Hourly ? Scene::Week : Scene::Hourly);
      g_forcedAt = millis();
      Serial.printf("[ui] next transition: %s\n", fx::name((fx::Effect)g_demoFx));
    }
    if (c == 'm') {
      g_slowMotion = g_slowMotion == 1 ? 8 : 1;
      Serial.printf("[ui] transitions at 1/%lu speed\n", (unsigned long)g_slowMotion);
    }
  }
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
  handleSerial();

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

    case Mode::Running: {
      if (!g_wasRunning) {
        g_wasRunning = true;
        g_readyUntil = millis() + READY_SCREEN_MS;
      }
      if ((int32_t)(millis() - g_readyUntil) < 0) {
        display::drawBoot(s);  // "Ready - Settings: http://<ip>/"
        break;
      }
      Scene scene = pickScene(s);
      display::setBrightness(scene == Scene::Night ? g_settings.nightBrightness : targetBrightness(s));
      if (scene == Scene::Night) g_saverActive = false;  // no Game of Life lighting up the room at night

      // A transition runs to the end; a newer scene change waits for it.
      if (g_tx.active && transitionTick(s)) {
        delay(5);
        return;
      }

      if (g_saverActive) {
        if (screensaverTick(s)) break;
        // Screensaver just ended: settle from its last frame into the screen.
        display::grabFrame(g_frameA);
        startTransition(g_shown, scene, true);
        transitionTick(s);
        return;
      }
      if (scene != g_shown) {
        if (g_shown == Scene::Count) {
          // First screen after boot: sweep in over the "Ready" screen.
          display::grabFrame(g_frameA);
          startTransition(scene, scene, true, (int)fx::Effect::Scan);
          transitionTick(s);
          return;
        } else {
          startTransition(g_shown, scene);
          transitionTick(s);
          return;
        }
      }
      if (isMainScene(scene) && screensaverTick(s)) break;
      renderScene(scene, s);
      break;
    }
  }

  delay(20);
}
