# VFD Nightstand Clock

A bedside clock and weather station on a 256×50 Futaba vacuum fluorescent display, driven by an ESP32-C3. It shows the time, weather, an hourly and weekly forecast, air quality, sunrise and sunset, weather alerts and nearby earthquakes. It moves between screens with animated transitions and dims itself at night.

![Home screen](docs/media/home.png)

![Transitions between screens](docs/media/all.gif)

*Every image here is a capture of the real display's frame buffer, taken over USB.*

---

## Screens

There are no buttons. The clock picks the screen from the time of day:

| When | Main screen | Every minute, from :30 to :40 |
|---|---|---|
| Daytime and evening | **Home** | One forecast screen, taking turns: hourly, week, any weather alert, any recent earthquake |
| After night ends (3 hours by default) | **Morning briefing** | The same rotation, plus the home screen |
| Night (10 PM to 6 AM by default) | **Night** (dim, nothing else) | None |

A Game of Life screensaver runs for 20 seconds every ten minutes during the day. It starts from the pixels on screen, so the clock digits themselves come alive.

### Home
![Home](docs/media/home.png)

- Time and date, plus the next sunrise or sunset.
- Current conditions, today's high and low, humidity, wind, and the US AQI from PM2.5 (highlighted above 100).
- A temperature trace for the next 12 hours. Rain chance appears as bars under the trace, and only when rain is possible.

### Hourly
![Hourly](docs/media/hourly.png)

The next 7 hours, each with its time, icon and temperature. Rain chance appears as a bar, with a percentage once it reaches 30%. The left column sums up the next 12 hours, for example "DRY 12H" or "RAIN 3P-6P".

### Week
![Week](docs/media/week.png)

One column per day with its icon and a high/low bar. All the bars share one scale, so warm and cold days stand out. The left column gives the week's coldest night.

### Morning briefing
![Morning briefing](docs/media/morning.png)

- Where the temperature is heading ("63° now, 71° by 2PM").
- Whether rain is coming.
- Sunset time and day length.
- A dot shows the sun's position along its arc.

### Weather alert
![Weather alert](docs/media/alert.png)

Shown while a weather service alert is active (from OpenWeatherMap). It gives the alert name, when it ends, the scrolling description, and the office that issued it.

### Earthquakes
![Earthquake](docs/media/quake.png)

![Earthquake screen, live](docs/media/quake_live.gif)

This screen covers quakes from the last 48 hours, from the USGS catalogue, that were close enough to feel. The range grows with magnitude: about 15 km for M2.5, 25 km for M3, 70 km for M4 and 200 km for M5. For each one it shows:
- magnitude, place, and local time;
- distance and direction from you;
- depth;
- how many people reported feeling it.

The seismograph trace scrolls live, and its spikes scale with the magnitude. If there are several quakes, the screen pages through them. It slides in with its own shake transition:

![Shake transition](docs/media/shake.gif)

### Night
![Night](docs/media/night.png)

- A dim, steady clock: no blinking colon, no animation.
- Tonight's low and the next sunrise.
- The moon drawn at its real phase.
- The display shifts by a pixel or two every minute so nothing burns in.

Night starts with an old-TV switch-off and ends with a sunrise:

![CRT switch-off](docs/media/crt.gif) ![Sunrise](docs/media/sunrise.gif)

### Boot
![Connecting](docs/media/boot_wifi.png)
![Getting weather](docs/media/boot_weather.png)

While starting, the clock says what it's doing, with a five-step progress bar (WiFi, internet, time, location, weather). When something fails it says what went wrong:
- the network wasn't found (with a "did you mean …?" hint for typos);
- the password is wrong or missing;
- there's no internet;
- the API key was rejected.

If the last restart was a crash or a brownout (power dip), it says so for a few seconds, and running counts appear on the settings page.

---

## Hardware

| Part | Notes |
|---|---|
| Futaba GP1287AI 256×50 VFD module | The module with its own driver board and SPI header (sold as "GP1287", 256x50 VFD) |
| WeAct Studio ESP32-C3 core board | Any ESP32-C3 should work, but the pins below are for this board |
| USB-C power supply | 5 V, at least 1 A. A weak supply shows up as brownout restarts |

### Wiring

| VFD module | ESP32-C3 |
|---|---|
| SCK / CLK | GPIO4 |
| MOSI / DIN | GPIO6 |
| CS | GPIO7 |
| RESET | GPIO20 |
| VCC | 5V |
| GND | GND |

The firmware draws the screen upside down (U8g2 rotation `R2`) to suit how the display is mounted in my enclosure. If your text comes out inverted, change `U8G2_R2` to `U8G2_R0` in `src/display.cpp`.

---

## Setup

### 1. Get an OpenWeatherMap API key

1. Create a free account at [openweathermap.org](https://openweathermap.org/).
2. Subscribe to [One Call API 3.0](https://openweathermap.org/api/one-call-3). The "One Call by Call" plan includes 1,000 free calls a day; it asks for a card, but you can set a daily limit of 1,000 so it never charges. The clock uses about 720 calls a day (one every 2 minutes).
3. Copy your API key from the account page. A new key can take an hour or two to start working. Until then the clock shows **"API key rejected (401)"**.

Air quality uses the same key.

### 2. Flash the firmware

You need [PlatformIO](https://platformio.org/), either the VS Code extension or the command line tool.

```sh
git clone https://github.com/CKraft11/VFD_Info_Display.git
cd VFD_Info_Display
pio run -t upload
```

Plug the board in over USB-C first. PlatformIO finds the port on its own; add `--upload-port COM10` (or `/dev/ttyACM0`) if you have several devices. Logs come out of the same port:

```sh
pio device monitor
```

### 3. Connect it to WiFi

No passwords or keys are compiled into the firmware. On first boot, or whenever the saved WiFi can't be reached for a while, the clock opens a hotspot:

1. Join the WiFi network **VFD-Clock-Setup** from your phone or laptop.
2. The settings page should open on its own. If it doesn't, go to **http://192.168.4.1**.
3. Fill it in and press **Save and restart**.

Once the clock is on your network, the same page is at `http://<clock-ip>/`. The address is shown at the end of the boot sequence. The bottom of the page shows the clock's status: WiFi signal, last update, restarts and free memory.

<img src="docs/media/settings.png" alt="Settings page" width="360">

Saved passwords and the API key are never sent back to the page. Leave those fields blank to keep what's saved.

| Setting | What it does |
|---|---|
| Network name / Password | Your WiFi. It must be **2.4 GHz**, because the ESP32-C3 has no 5 GHz radio. Leave the password blank to keep the saved one, or tick "open network". Nearby networks are suggested as you type |
| OpenWeatherMap API key | From step 1. Once saved, only its last 4 characters are shown |
| ZIP code | Optional. US ZIP, or `ZIP,CC` elsewhere (for example `SW1A,GB`). Blank means locate by IP address |
| Brightness: Day / Night | 0–255. The switch happens at sunrise and sunset |
| Sunrise / Sunset offset | Minutes to shift those switch times, for example to dim 30 minutes before sunset |
| Clock style | Geometric digits (default) or flip cards |
| Night screen from / until | When the dim night screen takes over |
| Morning briefing | How long the morning briefing stays the main screen once night ends: off, 30 minutes, or 1 to 6 hours |

---

## Data sources

| What | Where from | Key needed |
|---|---|---|
| Weather, hourly and daily forecast, alerts, moon phase | [OpenWeatherMap One Call 3.0](https://openweathermap.org/api/one-call-3) | Yes |
| Air quality (PM2.5 → US AQI) | [OpenWeatherMap Air Pollution](https://openweathermap.org/api/air-pollution) | Same key |
| Location and time zone (when no ZIP is set) | [ip-api.com](https://ip-api.com/) | No |
| Earthquakes | [USGS earthquake catalogue](https://earthquake.usgs.gov/fdsnws/event/1/) | No |
| Time | NTP: `time.apple.com`, then `time.google.com` and `pool.ntp.org` | No |

---

## Customizing

- **Fonts** are plain-text pixel grids in `fonts/*.txt`; `#` is a lit pixel. Edit a glyph, then run `python tools/fonts/build_fonts.py` to regenerate `src/vfd_fonts.{h,cpp}`.
- **Weather icons** are ASCII grids in `tools/icons/draw_icons.py`. Run it to regenerate `src/icons_small.h`.
- **Earthquake range:** `QUAKE_MIN_MAG` and `QUAKE_LOOKBACK_HOURS` are in `src/net.cpp`, and the felt-distance curve is `feltRadiusKm()` in `src/services.cpp`.
- **Timing:**
  - the rotation timing (`INTERLUDE_START_SEC`, `INTERLUDE_LEN_SEC`) and the morning window are in `src/main.cpp`;
  - the transition effects are in `src/transitions.cpp`.

### USB debug console

Open the serial monitor at 115200 baud and type:

| Key | Action |
|---|---|
| `s` | Dump the current frame as a PBM image |
| `1`–`7` | Show home / hourly / week / morning / alert / night / earthquake for a minute |
| `0` | Back to automatic screens |
| `t` | Play the next transition effect |
| `m` | Slow motion (8×) for transitions |
| `f` | Switch the clock style (saved) |
| `a` | Toggle a sample weather alert, labelled DEMO |

---

## Troubleshooting

| On screen | Meaning |
|---|---|
| `"MyWifi" not found` | The saved network isn't visible. Check for a typo (the clock adds `Typo of "…"?` when a nearby name is close) and make sure the network is 2.4 GHz |
| `"MyWifi" needs a password` | The network is secured but no password is saved |
| `wrong password?` | The router rejected the password three times in a row |
| `No internet` | Connected to WiFi, but DNS lookups fail |
| `API key rejected (401)` | The key is wrong, not subscribed to One Call 3.0, or too new to work yet |
| `WEATHER UPDATE FAILED` / `UPDATED 20 MIN AGO` | The last update failed, so the numbers on screen are getting old |
| `Restarted: BROWNOUT` | The supply voltage dipped. Try a better USB power supply or cable |

---

## Code layout

| File | Purpose |
|---|---|
| `src/main.cpp` | Setup, screen scheduling, transitions and the debug console. The UI loop never blocks |
| `src/net.cpp` | Network task: WiFi, internet check, NTP, location, and refreshing the weather, air quality and earthquake data |
| `src/services.cpp` | HTTP(S) requests to OpenWeatherMap, ip-api.com and the USGS |
| `src/display.cpp` | Every screen, plus the screensaver |
| `src/transitions.cpp` | Transition effects (push, scan, blinds, melt, dissolve, glitch, CRT, sunrise, shake) |
| `src/portal.cpp` | Settings web page and captive-portal DNS |
| `src/status.cpp` | State shared between the network task and the UI |
| `src/config.cpp` | Settings saved in flash (NVS) |
| `src/diag.cpp` | Reset-reason and crash tracking |
| `fonts/`, `tools/` | Font and icon sources and their generators |

## Credits

- [U8g2](https://github.com/olikraus/u8g2) by olikraus, the display driver
- [ArduinoJson](https://arduinojson.org/) by Benoît Blanchon
- [VT323](https://fonts.google.com/specimen/VT323) by Peter Hull and [Silkscreen](https://fonts.google.com/specimen/Silkscreen) by Jason Kottke, both under the SIL Open Font License (see `fonts/OFL-*.txt`). The clock digits were drawn for this project.
