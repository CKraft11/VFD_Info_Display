// Blocking HTTP calls to the web services. Only called from the network task.
#pragma once

#include "config.h"
#include "status.h"

namespace services {

// DNS lookup of a well-known host: tells "WiFi up but no internet" apart.
bool checkInternet(char* err, size_t errLen);

// OpenWeatherMap geocoding. zip may include ",CC"; defaults to US.
bool locationFromZip(const String& zip, const String& apiKey, Location& out, char* err, size_t errLen);

// ip-api.com. Also returns the current UTC offset (DST-aware).
bool locationFromIp(Location& out, long& utcOffset, char* err, size_t errLen);

// OpenWeatherMap One Call 3.0.
bool fetchWeather(const Location& loc, const String& apiKey, Weather& out, long& utcOffset,
                  char* err, size_t errLen);

// OpenWeatherMap Air Pollution API. aqi is on the US EPA 0-500 scale, from PM2.5.
bool fetchAirQuality(const Location& loc, const String& apiKey, int& aqi, float& pm25, char* err, size_t errLen);

// USGS earthquake catalogue: quakes of at least minMag within radiusKm in the last
// lookbackHours, newest first (up to Quakes::MAX). No API key needed.
bool fetchQuakes(const Location& loc, float radiusKm, float minMag, int lookbackHours, Quakes& out,
                 char* err, size_t errLen);

}  // namespace services
