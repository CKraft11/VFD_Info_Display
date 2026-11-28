# VFD nightstand clock

A bedside clock and weather display built on a Futaba GP1287 256x50 VFD driven by a
WeAct ESP32-C3 core board. Shows the time, date, current temperature, daily high/low,
humidity, wind and the day's forecast summary, dims itself at night based on
sunrise/sunset, and runs a short Game of Life screensaver every ten minutes.

## Hardware

| VFD signal | ESP32-C3 pin |
|------------|--------------|
| SCK        | GPIO4        |
| MOSI       | GPIO6        |
| CS         | GPIO7        |
| RESET      | GPIO20       |

## Building

PlatformIO project: `pio run -t upload`. Serial logs come out of the board's USB-C port
at 115200 baud (`pio device monitor`).

## Setup

No credentials are compiled in. On first boot (or whenever the saved WiFi can't be
reached) the clock opens a hotspot called **VFD-Clock-Setup**. Join it and the settings
page opens automatically (or browse to http://192.168.4.1). Enter:

- WiFi network and password (2.4 GHz)
- An [OpenWeatherMap](https://openweathermap.org/api/one-call-3) API key with One Call 3.0 access
- Optional ZIP code (otherwise location comes from your IP address)
- Day/night brightness and sunrise/sunset offsets

Once it's on your network the same page is at `http://<clock-ip>/`; the IP is shown on
screen at the end of boot.

## Boot screen

While starting up the display shows what it's doing ("Scanning WiFi", "Connecting to
WiFi", "Syncing clock", ...) with details and a five-step progress bar
(WIFI / INTERNET / TIME / LOCATION / WEATHER). Failures are spelled out: network not
found (with a "typo of ...?" hint), missing or wrong password, no internet, rejected API
key, and so on.

If the previous restart was a brownout, crash or watchdog reset, that's shown for a few
seconds at boot, and running counts are on the settings page. Repeated brownouts point
at the power supply rather than the firmware.

## Code layout

| File | Purpose |
|------|---------|
| `main.cpp` | Setup and UI loop (never blocks) |
| `net.cpp` | Network task: WiFi, internet check, NTP, location, weather refresh |
| `services.cpp` | HTTP calls to OpenWeatherMap and ip-api.com |
| `display.cpp` | Boot, setup and clock screens, screensaver |
| `portal.cpp` | Settings web page and captive DNS |
| `status.cpp` | State shared between the network task and the UI |
| `config.cpp` | Settings stored in NVS |
| `diag.cpp` | Reset-reason tracking |
