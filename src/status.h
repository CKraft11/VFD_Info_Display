// State shared between the network task (writer) and the UI loop (reader).
#pragma once

#include <Arduino.h>
#include <time.h>

enum class Step : uint8_t { Wifi, Internet, Time, Location, Weather, Count };
enum class StepState : uint8_t { Pending, Active, Done, Failed, Skipped };

constexpr int STEP_COUNT = static_cast<int>(Step::Count);

struct Weather {
  bool valid = false;
  uint32_t fetchedAtMs = 0;
  float tempF = 0, highF = 0, lowF = 0;
  float humidity = 0, windMph = 0;
  char main[16] = "";       // OpenWeatherMap "main" condition, e.g. "Clouds"
  char summary[160] = "";   // daily[0].summary
  time_t sunrise = 0, sunset = 0;

  // Next 12 hours, starting with the current hour.
  static constexpr int HOURS = 12;
  uint8_t hourCount = 0;
  time_t hourStart = 0;        // UTC timestamp of hour 0
  int16_t hourTempF[HOURS] = {};
  uint8_t hourPop[HOURS] = {};  // chance of precipitation, 0-100
};

enum class Mode : uint8_t {
  Booting,  // working through the boot steps; show the boot screen
  Portal,   // setup hotspot is up and we can't reach the saved network
  Running,  // main clock screen
};

struct SysStatus {
  Mode mode = Mode::Booting;
  StepState steps[STEP_COUNT] = {};
  char headline[40] = "Starting";
  char detail[72] = "";

  // WiFi / network
  bool wifiConnected = false;  // associated *and* has a DHCP address
  bool internetOk = false;
  char ip[16] = "";
  int rssi = 0;
  bool apActive = false;
  char portalReason[72] = "";  // why the setup hotspot is up
  uint32_t nextRetryMs = 0;    // when the network task will try the saved WiFi again

  // Results of the last WiFi scan, strongest first, for the settings page.
  static constexpr int MAX_NEARBY = 16;
  char nearby[MAX_NEARBY][33] = {};
  uint8_t nearbyCount = 0;
  char closeMatch[33] = "";  // a visible SSID that looks like a typo of the saved one

  // Time
  bool timeValid = false;
  long utcOffset = 0;

  // Data
  char city[48] = "";
  Weather weather;
  char weatherError[48] = "";
};

namespace status {

// Copy the whole struct under the lock (cheap: a few hundred bytes).
SysStatus snapshot();

// Run fn with exclusive access to the live status.
template <typename F>
void update(F fn);

void lock();
void unlock();
SysStatus& raw();

// Convenience helpers (each takes the lock).
void setStep(Step s, StepState st);
void setMessage(const char* headline, const char* detailFmt = nullptr, ...);
void setDetail(const char* fmt, ...);

}  // namespace status

template <typename F>
void status::update(F fn) {
  lock();
  fn(raw());
  unlock();
}
