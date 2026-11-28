#include "display.h"

#include <SPI.h>
#include <U8g2lib.h>
#include <sys/time.h>

#include "icons.h"
#include "vfd_fonts.h"
#include "net.h"

namespace {

// WeAct ESP32-C3 core board wiring: SCK=GPIO4, MOSI=GPIO6 (hardware SPI defaults), CS=GPIO7, RST=GPIO20.
constexpr uint8_t PIN_CS = 7;
constexpr uint8_t PIN_RESET = 20;
constexpr int W = 256;

// Mounted upside down, hence R2.
U8G2_GP1287AI_256X50_F_4W_HW_SPI u8g2(U8G2_R2, PIN_CS, U8X8_PIN_NONE, PIN_RESET);

uint8_t g_brightness = 255;

void centered(int y, const char* text) {
  int w = u8g2.getStrWidth(text);
  u8g2.drawStr((W - w) / 2, y, text);
}

void rightAligned(int xRight, int y, const char* text) {
  u8g2.drawStr(xRight - u8g2.getStrWidth(text), y, text);
}

// Draw text, truncating with ".." if it would pass maxWidth.
void drawFitted(int x, int y, const char* text, int maxWidth) {
  if (u8g2.getStrWidth(text) <= maxWidth) {
    u8g2.drawStr(x, y, text);
    return;
  }
  char buf[96];
  strlcpy(buf, text, sizeof(buf));
  int len = strlen(buf);
  while (len > 0) {
    buf[--len] = '\0';
    char tmp[100];
    snprintf(tmp, sizeof(tmp), "%s..", buf);
    if (u8g2.getStrWidth(tmp) <= maxWidth) {
      u8g2.drawStr(x, y, tmp);
      return;
    }
  }
}

// 8-dot spinner centred at (cx, cy).
void drawSpinner(int cx, int cy) {
  static const int8_t pts[8][2] = {{0, -5}, {4, -4}, {5, 0}, {4, 4}, {0, 5}, {-4, 4}, {-5, 0}, {-4, -4}};
  int head = (millis() / 100) % 8;
  for (int i = 0; i < 8; i++) {
    int x = cx + pts[i][0], y = cy + pts[i][1];
    if (i == head) {
      u8g2.drawDisc(x, y, 1);
    } else if (i == (head + 7) % 8) {
      u8g2.drawBox(x, y, 2, 1);
    } else {
      u8g2.drawPixel(x, y);
    }
  }
}

// Row of boot-step cells along the bottom of the screen.
void drawStepBar(const SysStatus& s) {
  static const char* labels[STEP_COUNT] = {"WIFI", "INTERNET", "TIME", "LOCATION", "WEATHER"};
  const int y = 36, h = 14, cellW = W / STEP_COUNT;
  bool blink = (millis() / 400) % 2;
  u8g2.setFont(u8g2_font_profont10_tr);
  for (int i = 0; i < STEP_COUNT; i++) {
    int x = i * cellW + 1, w = cellW - 2;
    char label[12];
    StepState st = s.steps[i];
    snprintf(label, sizeof(label), st == StepState::Failed ? "!%s" : "%s", labels[i]);
    int tx = x + (w - u8g2.getStrWidth(label)) / 2, ty = y + 10;

    switch (st) {
      case StepState::Pending:
        u8g2.drawHLine(x, y + h - 1, w);
        u8g2.drawStr(tx, ty, label);
        break;
      case StepState::Active:
        u8g2.drawFrame(x, y, w, h);
        if (blink) u8g2.drawBox(x + 2, y + 2, w - 4, h - 4);
        u8g2.setDrawColor(2);
        u8g2.drawStr(tx, ty, label);
        u8g2.setDrawColor(1);
        break;
      case StepState::Done:
        u8g2.drawBox(x, y, w, h);
        u8g2.setDrawColor(0);
        u8g2.drawStr(tx, ty, label);
        u8g2.setDrawColor(1);
        break;
      case StepState::Failed:
        u8g2.drawFrame(x, y, w, h);
        u8g2.drawFrame(x + 1, y + 1, w - 2, h - 2);
        u8g2.drawStr(tx, ty, label);
        break;
      case StepState::Skipped:
        u8g2.drawFrame(x, y, w, h);
        u8g2.drawStr(tx, ty, label);
        u8g2.drawHLine(tx - 1, y + h / 2, u8g2.getStrWidth(label) + 2);
        break;
    }
  }
}

// ---------------------------------------------------------------- clock

const unsigned char* pickIcon(const char* main, int& w, int& h) {
  w = 17;
  h = 16;
  if (strcmp(main, "Clouds") == 0) return icon_cloud_sunny;
  if (strcmp(main, "Rain") == 0 || strcmp(main, "Drizzle") == 0) return icon_cloud_rain;
  if (strcmp(main, "Thunderstorm") == 0) return icon_cloud_lightning;
  w = 15;
  if (strcmp(main, "Snow") == 0) return icon_frost;
  return icon_sun;  // Clear, plus mist/haze/etc.
}

// Home screen layout
constexpr int TIME_RIGHT = 94;        // the big time is right-aligned to this x
constexpr int DIVIDER_X = 124;        // dotted line between clock and weather
constexpr uint32_t STALE_AFTER_MIN = 15;  // weather older than this is flagged

// ---- VFD fonts (see fonts/*.txt and tools/fonts/build_fonts.py)

const VfdGlyph* glyphFor(const VfdFont& f, char c) {
  uint8_t u = (uint8_t)c;
  if (u < 32 || u > 127) u = '?';
  return &f.glyphs[u - 32];
}

// Width from the pen start to the right edge of the last lit pixel.
int textWidth(const VfdFont& f, const char* s) {
  int pen = 0, right = 0;
  for (; *s; s++) {
    const VfdGlyph* g = glyphFor(f, *s);
    if (g->w) right = pen + g->x + g->w;
    pen += g->adv;
  }
  return right;
}

// Draws in the current draw colour (so it also works on inverted bars). Returns the pen x after the text.
int drawText(const VfdFont& f, int x, int baseline, const char* s) {
  for (; *s; s++) {
    const VfdGlyph* g = glyphFor(f, *s);
    if (g->w) u8g2.drawXBM(x + g->x, baseline - g->top, g->w, g->h, f.bits + g->offset);
    x += g->adv;
  }
  return x;
}

int drawTextRight(const VfdFont& f, int xRight, int baseline, const char* s) {
  return drawText(f, xRight - textWidth(f, s), baseline, s);
}

int drawTextCenter(const VfdFont& f, int cx, int baseline, const char* s) {
  return drawText(f, cx - textWidth(f, s) / 2, baseline, s);
}

// Text that doesn't fit its box: holds, scrolls left until the end is visible, holds, jumps back.
struct Marquee {
  static constexpr uint32_t HOLD_MS = 3000, PX_PER_S = 20;
  String text;
  uint32_t start = 0, lastDraw = 0;

  void draw(const VfdFont& f, const String& t, int x0, int x1, int baseline) {
    uint32_t now = millis();
    if (t != text || now - lastDraw > 1000) {  // new text, or we're back from the screensaver
      text = t;
      start = now;
    }
    lastDraw = now;
    int overflow = textWidth(f, text.c_str()) - (x1 - x0);
    int offset = 0;
    if (overflow > 0) {
      uint32_t scrollMs = overflow * 1000 / PX_PER_S;
      uint32_t e = now - start;
      if (e >= 2 * HOLD_MS + scrollMs) {
        start = now;
      } else if (e > HOLD_MS) {
        offset = min<int>(overflow, (e - HOLD_MS) * PX_PER_S / 1000);
      }
    }
    u8g2.setClipWindow(x0, 0, x1, 50);
    drawText(f, x0 - offset, baseline, text.c_str());
    u8g2.setMaxClipWindow();
  }
};

Marquee g_bannerMarquee;

void dottedVLine(int x, int y0, int y1) {
  for (int y = y0; y <= y1; y += 2) u8g2.drawPixel(x, y);
}

void dottedHLine(int x0, int x1, int y, int step = 2) {
  for (int x = x0; x <= x1; x += step) u8g2.drawPixel(x, y);
}

void arrowGlyph(int x, int y, bool up) {  // 5x3 chevron, top-left at (x, y)
  if (up) {
    u8g2.drawLine(x, y + 2, x + 2, y);
    u8g2.drawLine(x + 2, y, x + 4, y + 2);
  } else {
    u8g2.drawLine(x, y, x + 2, y + 2);
    u8g2.drawLine(x + 2, y + 2, x + 4, y);
  }
}

// Two arcs and a dot, bottom-centre at (cx, by). Slashed when disconnected.
void wifiGlyph(int cx, int by, bool connected) {
  u8g2.drawCircle(cx, by, 5, U8G2_DRAW_UPPER_LEFT | U8G2_DRAW_UPPER_RIGHT);
  u8g2.drawCircle(cx, by, 3, U8G2_DRAW_UPPER_LEFT | U8G2_DRAW_UPPER_RIGHT);
  u8g2.drawPixel(cx, by);
  if (!connected) u8g2.drawLine(cx - 5, by + 1, cx + 5, by - 6);
}

// Local hour label like "4P" / "10A" for a UTC timestamp.
void hourLabel(time_t utc, long offset, char* out, size_t len) {
  time_t local = utc + offset;
  struct tm t;
  gmtime_r(&local, &t);
  int h = t.tm_hour % 12;
  snprintf(out, len, "%d%c", h ? h : 12, t.tm_hour < 12 ? 'A' : 'P');
}

// ---------------------------------------------------------------- Game of Life

constexpr int LIFE_COLS = 128, LIFE_ROWS = 25, CELL = 2;
bool life[LIFE_ROWS][LIFE_COLS];
bool lifeNext[LIFE_ROWS][LIFE_COLS];

void lifeRandomize() {
  for (auto& row : life)
    for (bool& c : row) c = random(100) < 35;
}

void lifeDraw() {
  u8g2.clearBuffer();
  for (int r = 0; r < LIFE_ROWS; r++)
    for (int c = 0; c < LIFE_COLS; c++)
      if (life[r][c]) u8g2.drawBox(c * CELL, r * CELL, CELL, CELL);
  u8g2.sendBuffer();
}

}  // namespace

namespace display {

void begin(uint8_t brightness) {
  u8g2.begin();
  u8g2.setFontMode(1);
  u8g2.setBitmapMode(1);
  g_brightness = brightness;
  u8g2.setContrast(brightness);
}

void setBrightness(uint8_t level) {
  if (level == g_brightness) return;
  g_brightness = level;
  u8g2.setContrast(level);
}

void drawNotice(const char* title, const char* line1, const char* line2) {
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_profont17_tr);
  centered(15, title);
  u8g2.setFont(u8g2_font_profont12_tr);
  if (line1) centered(32, line1);
  if (line2) centered(46, line2);
  u8g2.sendBuffer();
}

void drawBoot(const SysStatus& s) {
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_profont17_tr);
  drawFitted(2, 14, s.headline, 230);
  if (s.mode == Mode::Booting) drawSpinner(248, 7);
  u8g2.setFont(u8g2_font_profont12_tr);
  drawFitted(2, 29, s.detail, W - 4);
  drawStepBar(s);
  u8g2.sendBuffer();
}

void drawPortal(const SysStatus& s, int clients, const char* savedSsid) {
  char buf[80];
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_profont17_tr);
  u8g2.drawStr(2, 14, "WiFi Setup");
  int titleW = u8g2.getStrWidth("WiFi Setup");

  // Top right: short reason if it fits; otherwise it rotates on the bottom line.
  u8g2.setFont(u8g2_font_profont10_tr);
  int maxW = W - titleW - 12;
  bool reasonFits = s.portalReason[0] && u8g2.getStrWidth(s.portalReason) <= maxW;
  if (reasonFits) rightAligned(W - 2, 9, s.portalReason);

  u8g2.setFont(u8g2_font_profont12_tr);
  snprintf(buf, sizeof(buf), "1. Join WiFi \"%s\"", net::AP_SSID);
  u8g2.drawStr(2, 27, buf);
  u8g2.drawStr(2, 39, "2. Open http://192.168.4.1");

  u8g2.setFont(u8g2_font_profont10_tr);
  bool showReason = s.portalReason[0] && !reasonFits && (millis() / 3000) % 2 == 0;
  if (showReason) {
    strlcpy(buf, s.portalReason, sizeof(buf));
  } else if (clients > 0) {
    snprintf(buf, sizeof(buf), "Phone connected - waiting for settings");
  } else if (savedSsid && savedSsid[0] && s.nextRetryMs) {
    int32_t left = (int32_t)(s.nextRetryMs - millis()) / 1000;
    if (left > 0) {
      snprintf(buf, sizeof(buf), "Retrying \"%s\" in %lds", savedSsid, (long)left);
    } else {
      snprintf(buf, sizeof(buf), "Retrying \"%s\" now...", savedSsid);
    }
  } else {
    buf[0] = '\0';
  }
  drawFitted(2, 49, buf, W - 4);
  u8g2.sendBuffer();
}

void drawClock(const SysStatus& s) {
  // Local time = UTC from NTP + offset reported by the weather/IP service.
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  time_t local = tv.tv_sec + s.utcOffset;
  struct tm t;
  gmtime_r(&local, &t);
  bool colonOn = tv.tv_usec < 500000;

  char hh[3], mm[3], ss[3], hhmm[6], date[16];
  int h12 = t.tm_hour % 12;
  snprintf(hh, sizeof(hh), "%d", h12 ? h12 : 12);
  snprintf(mm, sizeof(mm), "%02d", t.tm_min);
  snprintf(ss, sizeof(ss), "%02d", t.tm_sec);
  snprintf(hhmm, sizeof(hhmm), "%s:%s", hh, mm);
  strftime(date, sizeof(date), "%a %b %d", &t);
  for (char* p = date; *p; p++) *p = toupper(*p);

  const Weather& wx = s.weather;
  uint32_t ageMin = wx.valid ? (millis() - wx.fetchedAtMs) / 60000 : 0;
  bool stale = wx.valid && (!s.wifiConnected || ageMin >= STALE_AFTER_MIN);

  u8g2.clearBuffer();

  // ---- left: time, seconds, AM/PM, date
  // Positions come from the full "h:mm" string so the blinking colon never shifts anything.
  int x = TIME_RIGHT - textWidth(vfd_xl, hhmm);
  x = drawText(vfd_xl, x, 35, hh);
  int colonX = x;
  x += glyphFor(vfd_xl, ':')->adv;
  if (colonOn) drawText(vfd_xl, colonX, 35, ":");
  drawText(vfd_xl, x, 35, mm);

  drawText(vfd_m, TIME_RIGHT + 7, 17, ss);
  drawText(vfd_s, TIME_RIGHT + 7, 35, t.tm_hour < 12 ? "AM" : "PM");
  drawText(vfd_s, 4, 46, date);
  wifiGlyph(113, 46, s.wifiConnected);
  dottedVLine(DIVIDER_X, 3, 47);

  // ---- right, top row: conditions now
  if (wx.valid) {
    int iw, ih;
    const unsigned char* icon = pickIcon(wx.main, iw, ih);
    u8g2.drawXBM(129, 2, iw, ih, icon);
  }
  char temp[8] = "--";
  if (wx.valid) snprintf(temp, sizeof(temp), "%.0f", wx.tempF);
  int tempEnd = 149 + textWidth(vfd_m, temp);
  drawText(vfd_m, 149, 18, temp);
  u8g2.drawCircle(tempEnd + 3, 4, 2);  // degree sign
  tempEnd += 6;

  char hi[6] = "--", lo[6] = "--", hum[8] = "--%", wind[10] = "--MPH";
  if (wx.valid) {
    snprintf(hi, sizeof(hi), "%.0f", wx.highF);
    snprintf(lo, sizeof(lo), "%.0f", wx.lowF);
    snprintf(hum, sizeof(hum), "%.0f%%", wx.humidity);
    snprintf(wind, sizeof(wind), "%.0fMPH", wx.windMph);
  }
  int hx = max(180, tempEnd + 3);
  arrowGlyph(hx, 5, true);
  drawText(vfd_s, hx + 7, 8, hi);
  arrowGlyph(hx, 15, false);
  drawText(vfd_s, hx + 7, 18, lo);
  u8g2.drawXBM(206, 2, 5, 7, icon_drop_small);
  drawText(vfd_s, 214, 8, hum);
  u8g2.drawXBM(205, 14, 7, 5, icon_wind_small);
  drawText(vfd_s, 214, 18, wind);

  // ---- right, bottom: next 12 hours, or a status banner when that can't be trusted
  String banner;
  if (!s.wifiConnected) {
    banner = s.apActive ? String("WIFI LOST - SETUP: ") + net::AP_SSID : "WIFI LOST - RETRYING";
  } else if (!wx.valid) {
    banner = s.weatherError[0] ? String(s.weatherError) : "LOADING WEATHER...";
  } else if (stale) {
    banner = s.weatherError[0] ? String(s.weatherError) : "WEATHER UPDATE FAILED";
  }

  if (stale) {
    dottedHLine(129, 252, 22);
    char ago[32];
    snprintf(ago, sizeof(ago), "UPDATED %lu MIN AGO", (unsigned long)ageMin);
    drawText(vfd_s, 129, 30, ago);
  }

  if (banner.length()) {
    u8g2.drawBox(128, 35, W - 128, 13);
    u8g2.setDrawColor(0);
    g_bannerMarquee.draw(vfd_s, banner, 131, W - 3, 44);
    u8g2.setDrawColor(1);
  } else if (wx.hourCount >= 2) {
    const int n = wx.hourCount, x0 = 130, colW = 10;
    int tmin = wx.hourTempF[0], tmax = tmin;
    for (int i = 1; i < n; i++) {
      tmin = min<int>(tmin, wx.hourTempF[i]);
      tmax = max<int>(tmax, wx.hourTempF[i]);
    }
    int range = max(tmax - tmin, 4);  // keep a flat day looking flat
    int prevX = 0, prevY = 0;
    for (int i = 0; i < n; i++) {
      int px = x0 + colW * i + 5;
      int py = 31 - (wx.hourTempF[i] - tmin) * 8 / range;  // temperature trace, y 23..31
      if (i) u8g2.drawLine(prevX, prevY, px, py);
      prevX = px;
      prevY = py;
      int bh = (wx.hourPop[i] * 7 + 50) / 100;  // rain-chance bar, up to 7 px, y 35..41
      if (wx.hourPop[i] >= 10 && bh == 0) bh = 1;
      if (bh) u8g2.drawBox(px - 2, 42 - bh, 4, bh);
    }

    // Labels with the temperature at each point: "NOW 69 ... 6P 62 ... 11P 56"
    char hr[6], lbl[14];
    snprintf(lbl, sizeof(lbl), "NOW %d", wx.hourTempF[0]);
    drawText(vfd_s, x0, 49, lbl);
    int mid = n / 2;
    hourLabel(wx.hourStart + mid * 3600, s.utcOffset, hr, sizeof(hr));
    snprintf(lbl, sizeof(lbl), "%s %d", hr, wx.hourTempF[mid]);
    drawTextCenter(vfd_s, x0 + colW * mid + 5, 49, lbl);
    hourLabel(wx.hourStart + (n - 1) * 3600, s.utcOffset, hr, sizeof(hr));
    snprintf(lbl, sizeof(lbl), "%s %d", hr, wx.hourTempF[n - 1]);
    drawTextRight(vfd_s, W - 2, 49, lbl);
  }

  u8g2.sendBuffer();
}

void screenshot(Print& out) {
  out.println("PBM_BEGIN");
  u8g2.writeBufferPBM(out);
  out.println("PBM_END");
}

void screensaverStart() {
  lifeRandomize();
  lifeDraw();
}

void screensaverStep() {
  bool changed = false, anyAlive = false;
  for (int r = 0; r < LIFE_ROWS; r++) {
    for (int c = 0; c < LIFE_COLS; c++) {
      int n = 0;
      for (int dr = -1; dr <= 1; dr++)
        for (int dc = -1; dc <= 1; dc++)
          if ((dr || dc) && life[(r + dr + LIFE_ROWS) % LIFE_ROWS][(c + dc + LIFE_COLS) % LIFE_COLS]) n++;
      bool cur = life[r][c];
      bool next = cur ? (n == 2 || n == 3) : (n == 3);
      lifeNext[r][c] = next;
      anyAlive |= next;
      changed |= next != cur;
    }
  }
  if (!changed || !anyAlive) {
    lifeRandomize();
  } else {
    memcpy(life, lifeNext, sizeof(life));
  }
  lifeDraw();
}

}  // namespace display
