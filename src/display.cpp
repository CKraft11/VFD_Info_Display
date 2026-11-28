#include "display.h"

#include <SPI.h>
#include <U8g2lib.h>
#include <sys/time.h>

#include "icons.h"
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

// Text in the top-right corner: holds static, scrolls left off-screen, then back in from the right.
struct Scroller {
  static constexpr int X = 191, CLIP_W = W - X;
  static constexpr uint32_t HOLD_MS = 5000, LEFT_MS = 15000, IN_MS = 5000;
  String text;
  uint32_t phaseStart = 0;
  uint32_t lastDraw = 0;

  void draw(const String& t, int y) {
    uint32_t now = millis();
    // Restart the cycle when the text changes or we haven't been drawn for a
    // while (e.g. the screensaver just ended).
    if (t != text || now - lastDraw > 1000) {
      text = t;
      phaseStart = now;
    }
    lastDraw = now;

    int width = u8g2.getStrWidth(text.c_str());
    int x = X;
    if (width > CLIP_W) {
      uint32_t e = now - phaseStart;
      if (e >= HOLD_MS + LEFT_MS + IN_MS) {
        phaseStart = now;
      } else if (e >= HOLD_MS + LEFT_MS) {
        float p = (e - HOLD_MS - LEFT_MS) / (float)IN_MS;
        x = W - (int)(CLIP_W * p);
      } else if (e >= HOLD_MS) {
        float p = (e - HOLD_MS) / (float)LEFT_MS;
        x = X - (int)(width * p);
      }
    }
    u8g2.setClipWindow(X, 0, W, 50);
    u8g2.drawStr(x, y, text.c_str());
    u8g2.setMaxClipWindow();
  }
};

Scroller g_scroller;

void drawDegreeF(int x, int baseline, int circleY, int r) {
  u8g2.drawCircle(x, circleY, r);
  u8g2.drawStr(x + 4, baseline, "F");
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

  char hh[3], mm[3], ss[3], ampm[3], monthDay[8], day[3];
  strftime(hh, sizeof(hh), "%I", &t);
  strftime(mm, sizeof(mm), "%M", &t);
  strftime(ss, sizeof(ss), "%S", &t);
  strftime(ampm, sizeof(ampm), "%p", &t);
  strftime(monthDay, sizeof(monthDay), "%m %a", &t);
  strftime(day, sizeof(day), "%d", &t);

  const Weather& wx = s.weather;
  u8g2.clearBuffer();

  // Time HH:MM:SS
  u8g2.setFont(u8g2_font_profont29_tr);
  int colonW = u8g2.getStrWidth(":");
  int x = 59;
  u8g2.drawStr(x, 22, hh);
  x += u8g2.getStrWidth(hh) + 2;
  if (colonOn) u8g2.drawStr(x, 22, ":");
  x += colonW + 2;
  u8g2.drawStr(x, 22, mm);
  x += u8g2.getStrWidth(mm) + 2;
  if (colonOn) u8g2.drawStr(x, 22, ":");
  x += colonW + 2;
  u8g2.drawStr(x, 22, ss);

  // Current temperature, with tightened kerning around the decimal point.
  u8g2.setFont(u8g2_font_profont17_tr);
  if (!wx.valid) {
    u8g2.drawStr(86, 43, "--");
    drawDegreeF(86 + u8g2.getStrWidth("--") + 3, 43, 33, 2);
  } else if (wx.tempF >= 0 && wx.tempF < 100) {
    char str[8];
    snprintf(str, sizeof(str), "%.1f", wx.tempF);
    char* dot = strchr(str, '.');
    char frac[2] = {dot ? dot[1] : '0', '\0'};
    if (dot) *dot = '\0';
    int tx = 86;
    u8g2.drawStr(tx, 43, str);
    tx += u8g2.getStrWidth(str) - 1;
    u8g2.drawStr(tx, 43, ".");
    tx += u8g2.getStrWidth(".") - 1;
    u8g2.drawStr(tx, 43, frac);
    tx += u8g2.getStrWidth(frac) + 3;
    drawDegreeF(tx, 43, 33, 2);
  } else {
    char str[8];
    snprintf(str, sizeof(str), "%.0f", wx.tempF);
    u8g2.drawStr(86, 43, str);
    drawDegreeF(86 + u8g2.getStrWidth(str), 43, 33, 2);
  }

  if (wx.valid) {
    int iw, ih;
    const unsigned char* icon = pickIcon(wx.main, iw, ih);
    u8g2.drawXBM(169, 30, iw, ih, icon);
  }
  u8g2.drawXBM(74, 30, 16, 16, icon_temperature);

  // AM/PM badge
  u8g2.drawBox(56, 26, 21, 21);
  u8g2.setDrawColor(2);
  u8g2.drawStr(58, 42, ampm);
  u8g2.setDrawColor(1);
  u8g2.drawLine(58, 26, 184, 26);

  // High / low
  char hi[8] = "--", lo[8] = "--";
  bool showUnits = !wx.valid;
  if (wx.valid) {
    snprintf(hi, sizeof(hi), "%.0f", wx.highF);
    snprintf(lo, sizeof(lo), "%.0f", wx.lowF);
    showUnits = !(wx.highF >= 100 || wx.highF <= -10 || wx.lowF >= 100 || wx.lowF <= -10);
  }
  u8g2.setFont(u8g2_font_profont11_tr);
  u8g2.drawXBM(134, 29, 5, 7, icon_arrow_up);
  u8g2.drawStr(141, 36, hi);
  if (showUnits) {
    int hx = 141 + u8g2.getStrWidth(hi) + 3;
    u8g2.drawCircle(hx, 29, 1);
    u8g2.drawStr(hx + 4, 36, "F");
  }
  u8g2.drawXBM(134, 40, 5, 7, icon_arrow_down);
  u8g2.drawStr(141, 47, lo);
  if (showUnits) {
    int lx = 141 + u8g2.getStrWidth(lo) + 3;
    u8g2.drawCircle(lx, 40, 1);
    u8g2.drawStr(lx + 4, 47, "F");
  }

  // Calendar block
  u8g2.drawFrame(3, 3, 50, 44);
  u8g2.drawBox(3, 3, 50, 13);
  u8g2.setDrawColor(2);
  u8g2.setFont(u8g2_font_profont29_tr);
  u8g2.drawStr(12, 40, day);
  u8g2.setFont(u8g2_font_profont12_tr);
  u8g2.drawStr(10, 14, monthDay);
  u8g2.setDrawColor(1);

  // Right column: status/summary ticker, humidity, wind
  u8g2.setFont(u8g2_font_profont15_tr);
  String ticker;
  if (!s.wifiConnected) {
    ticker = s.apActive ? String("WiFi lost - fix at hotspot ") + net::AP_SSID : "WiFi lost - reconnecting...";
  } else if (!wx.valid) {
    ticker = String(s.city[0] ? s.city : "Weather") + ": " + (s.weatherError[0] ? s.weatherError : "loading...");
  } else {
    ticker = String(s.city) + ", " + wx.summary;
  }
  g_scroller.draw(ticker, 12);

  char hum[8] = "--%", wind[10] = "--mph";
  if (wx.valid) {
    snprintf(hum, sizeof(hum), "%.0f%%", wx.humidity);
    snprintf(wind, sizeof(wind), "%.0fmph", wx.windMph);
  }
  u8g2.drawXBM(197, 15, 11, 16, icon_humidity);
  u8g2.drawStr(216, 28, hum);
  u8g2.drawXBM(195, 32, 15, 16, icon_wind);
  u8g2.drawStr(216, 45, wind);

  u8g2.sendBuffer();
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
