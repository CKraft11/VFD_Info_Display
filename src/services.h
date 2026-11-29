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

// Rough distance out to which a quake of this magnitude is usually felt:
// M2.5 ~15 km, M3 ~25 km, M4 ~70 km, M5 ~200 km.
float feltRadiusKm(float mag);

// USGS earthquake catalogue: quakes of at least minMag in the last lookbackHours that
// were close enough to feel (feltRadiusKm, searched out to searchKm), newest first
// (up to Quakes::MAX). No API key needed.
bool fetchQuakes(const Location& loc, float searchKm, float minMag, int lookbackHours, Quakes& out,
                 char* err, size_t errLen);

}  // namespace services
