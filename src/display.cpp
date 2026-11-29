#include "display.h"

#include <SPI.h>
#include <U8g2lib.h>
#include <sys/time.h>

#include "icons.h"
#include "icons_small.h"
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

// ---------------------------------------------------------------- frames
// A frame is the screen as 256x50, 1 bit per pixel, rows of 32 bytes, MSB on the left.
// The u8g2 buffer is vertical bytes (8 rows each) in panel orientation, and the panel
// is mounted upside down, so screen (x, y) is panel (255 - x, 49 - y).

uint8_t* g_target = nullptr;  // set by renderTo(): finished frames land here, not on the glass

inline bool panelPixel(const uint8_t* buf, int x, int y) {
  int nx = 255 - x, ny = 49 - y;
  return (buf[(ny >> 3) * 256 + nx] >> (ny & 7)) & 1;
}

void bufferToFrame(uint8_t* frame) {
  const uint8_t* buf = u8g2.getBufferPtr();
  for (int y = 0; y < 50; y++) {
    uint8_t* row = frame + y * 32;
    for (int bx = 0; bx < 32; bx++) {
      uint8_t v = 0;
      for (int b = 0; b < 8; b++) v = (v << 1) | panelPixel(buf, bx * 8 + b, y);
      row[bx] = v;
    }
  }
}

void frameToBuffer(const uint8_t* frame) {
  uint8_t* buf = u8g2.getBufferPtr();
  memset(buf, 0, 8 * u8g2.getBufferTileHeight() * u8g2.getBufferTileWidth());
  for (int y = 0; y < 50; y++) {
    int ny = 49 - y;
    uint8_t* panelRow = buf + (ny >> 3) * 256;
    uint8_t bit = 1 << (ny & 7);
    const uint8_t* row = frame + y * 32;
    for (int x = 0; x < 256; x++)
      if (row[x >> 3] & (0x80 >> (x & 7))) panelRow[255 - x] |= bit;
  }
}

// Every screen ends with this instead of sendBuffer().
void present() {
  if (g_target) {
    bufferToFrame(g_target);
  } else {
    u8g2.sendBuffer();
  }
}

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

// ---- flip-clock face: dark digits on lit cards with a hinge line across the middle

constexpr int FLIP_W = 20, FLIP_H = 35;            // hour/minute cards
constexpr int FLIP_X[4] = {2, 24, 54, 76};         // H H : M M

void flipCard(int x, int y, int w, int h, int r, const VfdFont& f, char digit, int glyphW) {
  // Outlined card with a lit digit, so it keeps the VFD's glow-on-black look.
  u8g2.drawRFrame(x, y, w, h, r);
  if (digit != ' ') {
    char str[2] = {digit, 0};
    int baseline = y + (h - f.ascent) / 2 + f.ascent;
    drawText(f, x + (w - glyphW) / 2, baseline, str);
  }
  // Hinge: a dark gap through the digit, with the frame broken and tabbed at both sides.
  int mid = y + h / 2;
  u8g2.setDrawColor(0);
  u8g2.drawHLine(x, mid, w);
  u8g2.setDrawColor(1);
  u8g2.drawPixel(x + 1, mid - 1);
  u8g2.drawPixel(x + 1, mid + 1);
  u8g2.drawPixel(x + w - 2, mid - 1);
  u8g2.drawPixel(x + w - 2, mid + 1);
  // The next flaps peeking out underneath.
  u8g2.drawHLine(x + r, y + h, w - 2 * r);
}

void drawFlipTime(const struct tm& t, bool colonOn) {
  int h12 = t.tm_hour % 12;
  if (!h12) h12 = 12;
  char d[5] = {h12 >= 10 ? (char)('0' + h12 / 10) : ' ', (char)('0' + h12 % 10),
               (char)('0' + t.tm_min / 10), (char)('0' + t.tm_min % 10), 0};
  for (int i = 0; i < 4; i++) flipCard(FLIP_X[i], 0, FLIP_W, FLIP_H, 3, vfd_flip, d[i], 12);
  if (colonOn) {
    u8g2.drawBox(47, 11, 3, 3);
    u8g2.drawBox(47, 22, 3, 3);
  }
  char ss[3] = {(char)('0' + t.tm_sec / 10), (char)('0' + t.tm_sec % 10), 0};
  drawText(vfd_m, 101, 17, ss);
  drawText(vfd_s, 101, 35, t.tm_hour < 12 ? "AM" : "PM");
}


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
  present();
}


// ---------------------------------------------------------------- forecast screens: helpers

constexpr int COL_DIV = 52;  // divider after the mini clock on the hourly/week screens

const unsigned char* icon9(uint8_t code) {
  bool night = code & WX_NIGHT;
  switch (code & ~WX_NIGHT) {
    case WX_CLEAR: return night ? icon9_clear_n : icon9_clear;
    case WX_PARTLY: return night ? icon9_partly_n : icon9_partly;
    case WX_CLOUD: return icon9_cloud;
    case WX_RAIN: return icon9_rain;
    case WX_STORM: return icon9_storm;
    case WX_SNOW: return icon9_snow;
    case WX_FOG: return icon9_fog;
    default: return nullptr;
  }
}

void drawIcon9(uint8_t code, int x, int y) {
  const unsigned char* bits = icon9(code);
  if (bits) u8g2.drawXBM(x, y, 9, 9, bits);
}

struct Now {
  struct tm t;
  time_t utc;
  bool colonOn;
};

Now localNow(const SysStatus& s) {
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  Now n;
  n.utc = tv.tv_sec;
  n.colonOn = tv.tv_usec < 500000;
  time_t local = n.utc + s.utcOffset;
  gmtime_r(&local, &n.t);
  return n;
}

// "4:45P"
void shortTime(time_t utc, long offset, char* out, size_t len) {
  time_t local = utc + offset;
  struct tm t;
  gmtime_r(&local, &t);
  int h = t.tm_hour % 12;
  snprintf(out, len, "%d:%02d%c", h ? h : 12, t.tm_min, t.tm_hour < 12 ? 'A' : 'P');
}

// Small "h:mm" in the 9x16 digits. Returns the x after it.
int drawSmallClock(const struct tm& t, bool colonOn, int x, int baseline) {
  char hh[3], mm[3];
  int h = t.tm_hour % 12;
  snprintf(hh, sizeof(hh), "%d", h ? h : 12);
  snprintf(mm, sizeof(mm), "%02d", t.tm_min);
  x = drawText(vfd_m, x, baseline, hh);
  if (colonOn) drawText(vfd_m, x, baseline, ":");
  x += glyphFor(vfd_m, ':')->adv;
  return drawText(vfd_m, x, baseline, mm);
}

// Left column of the hourly and week screens: time and two short lines.
void miniClockColumn(const Now& now, const char* line1, const char* line2) {
  drawSmallClock(now.t, now.colonOn, 3, 17);
  drawText(vfd_s, 3, 30, line1);
  drawText(vfd_s, 3, 40, line2);
  dottedVLine(COL_DIV, 2, 47);
}

// Summarise rain in the next hours: "RAIN 3-6P", "RAIN 30%" or "DRY 12H".
void rainSummary(const Weather& wx, long offset, char* out, size_t len, bool words = false) {
  int n = wx.hourCount, start = -1, end = -1, peak = 0;
  for (int i = 0; i < n; i++) {
    peak = max<int>(peak, wx.hourPop[i]);
    if (wx.hourPop[i] >= 50) {
      if (start < 0) start = i;
      end = i;
    } else if (start >= 0) {
      break;
    }
  }
  if (start >= 0) {
    char a[6], b[6];
    hourLabel(wx.hourStart + start * 3600, offset, a, sizeof(a));
    hourLabel(wx.hourStart + (end + 1) * 3600, offset, b, sizeof(b));
    int p = 0;
    for (int i = start; i <= end; i++) p = max<int>(p, wx.hourPop[i]);
    if (words) {
      snprintf(out, len, "Rain %sM-%sM (%d%%)", a, b, p);
    } else {
      snprintf(out, len, "RAIN %s-%s", a, b);
    }
  } else if (peak >= 20) {
    snprintf(out, len, words ? "Chance of rain %d%%" : "RAIN %d%%", peak);
  } else {
    snprintf(out, len, words ? "No rain next %dh" : "DRY %dH", n);
  }
}

// Moon phase: 0 new, 0.25 first quarter (right half lit), 0.5 full, 0.75 last quarter.
void drawMoon(int cx, int cy, int r, float p) {
  u8g2.drawCircle(cx, cy, r);
  if (p < 0) return;
  float k = cosf(2 * PI * p);
  for (int dy = -r; dy <= r; dy++) {
    float w = sqrtf((float)(r * r - dy * dy));
    float a = p <= 0.5f ? w * k : -w;
    float b = p <= 0.5f ? w : -w * k;
    for (int dx = (int)ceilf(a); dx <= (int)floorf(b); dx++) u8g2.drawPixel(cx + dx, cy + dy);
  }
}

Marquee g_alertMarquee;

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
  present();
}

void drawBoot(const SysStatus& s) {
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_profont17_tr);
  drawFitted(2, 14, s.headline, 230);
  if (s.mode == Mode::Booting) drawSpinner(248, 7);
  u8g2.setFont(u8g2_font_profont12_tr);
  drawFitted(2, 29, s.detail, W - 4);
  drawStepBar(s);
  present();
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
  present();
}

void drawClock(const SysStatus& s, int face) {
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
  if (face == 1) {
    drawFlipTime(t, colonOn);
  } else {
  // Positions come from the full "h:mm" string so the blinking colon never shifts anything.
  int x = TIME_RIGHT - textWidth(vfd_xl, hhmm);
  x = drawText(vfd_xl, x, 35, hh);
  int colonX = x;
  x += glyphFor(vfd_xl, ':')->adv;
  if (colonOn) drawText(vfd_xl, colonX, 35, ":");
  drawText(vfd_xl, x, 35, mm);

  drawText(vfd_m, TIME_RIGHT + 7, 17, ss);
  drawText(vfd_s, TIME_RIGHT + 7, 35, t.tm_hour < 12 ? "AM" : "PM");
  }
  drawText(vfd_s, 4, 46, date);
  // Next sunrise or sunset, right-aligned under the seconds. The WiFi icon takes
  // this spot only when WiFi is down (the banner on the right explains it).
  if (!s.wifiConnected) {
    wifiGlyph(113, 46, false);
  } else if (wx.valid && wx.sunrise && wx.sunset) {
    time_t nowUtc = tv.tv_sec;
    bool setNext = nowUtc >= wx.sunrise && nowUtc < wx.sunset;
    time_t when = setNext ? wx.sunset : (nowUtc < wx.sunrise ? wx.sunrise : wx.sunriseTomorrow);
    if (when) {
      time_t lt = when + s.utcOffset;
      struct tm st;
      gmtime_r(&lt, &st);
      int sh = st.tm_hour % 12;
      // "SET 4:45PM", or "SET 4:45P" if the full form would run into the date.
      char sun[16];
      int dateEnd = 4 + textWidth(vfd_s, date), sunX = 0;
      for (int full = 1; full >= 0; full--) {
        snprintf(sun, sizeof(sun), "%s %d:%02d%c%s", setNext ? "SET" : "RISE", sh ? sh : 12, st.tm_min,
                 st.tm_hour < 12 ? 'A' : 'P', full ? "M" : "");
        sunX = 120 - textWidth(vfd_s, sun);
        if (sunX - 11 >= dateEnd + 5) break;  // the horizon icon sits 11 px left of the text
      }
      drawText(vfd_s, sunX, 46, sun);
      u8g2.drawXBM(sunX - 11, 41, 9, 5, icon_sun_horizon);
    }
  }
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
  u8g2.drawXBM(201, 2, 5, 7, icon_drop_small);
  drawText(vfd_s, 209, 8, hum);
  u8g2.drawXBM(200, 14, 7, 5, icon_wind_small);
  drawText(vfd_s, 209, 18, wind);

  // Air quality: US AQI from PM2.5, highlighted above 100 (unhealthy for sensitive groups).
  drawTextRight(vfd_s, W - 2, 8, "AQI");
  char aq[6] = "--";
  if (s.aqi >= 0) snprintf(aq, sizeof(aq), "%d", s.aqi);
  int aqW = textWidth(vfd_s, aq);
  if (s.aqi > 100) {
    u8g2.drawBox(W - 4 - aqW, 12, aqW + 4, 8);
    u8g2.setDrawColor(0);
    drawText(vfd_s, W - 2 - aqW, 18, aq);
    u8g2.setDrawColor(1);
  } else {
    drawText(vfd_s, W - 2 - aqW, 18, aq);
  }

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
      int bh = (wx.hourPop[i] * 6 + 50) / 100;  // rain-chance bar, up to 6 px, y 34..39
      if (wx.hourPop[i] >= 10 && bh == 0) bh = 1;
      if (bh) u8g2.drawBox(px - 2, 40 - bh, 4, bh);
    }

    // Labels with the temperature at each point: "NOW 69 ... 6PM 62 ... 11PM 56".
    // Falls back to "6P" / "11P" if the full labels would crowd each other.
    char first[14], midHr[6], lastHr[6], midLbl[16], lastLbl[16];
    snprintf(first, sizeof(first), "NOW %d", wx.hourTempF[0]);
    int mid = n / 2, midX = x0 + colW * mid + 5;
    hourLabel(wx.hourStart + mid * 3600, s.utcOffset, midHr, sizeof(midHr));
    hourLabel(wx.hourStart + (n - 1) * 3600, s.utcOffset, lastHr, sizeof(lastHr));
    for (int full = 1; full >= 0; full--) {
      snprintf(midLbl, sizeof(midLbl), "%s%s %d", midHr, full ? "M" : "", wx.hourTempF[mid]);
      snprintf(lastLbl, sizeof(lastLbl), "%s%s %d", lastHr, full ? "M" : "", wx.hourTempF[n - 1]);
      int midW = textWidth(vfd_s, midLbl);
      int gapLeft = (midX - midW / 2) - (x0 + textWidth(vfd_s, first));
      int gapRight = (W - 2 - textWidth(vfd_s, lastLbl)) - (midX - midW / 2 + midW);
      if (gapLeft >= 6 && gapRight >= 6) break;
    }
    drawText(vfd_s, x0, 46, first);
    drawTextCenter(vfd_s, midX, 46, midLbl);
    drawTextRight(vfd_s, W - 2, 46, lastLbl);
  }

  present();
}

// ---------------------------------------------------------------- next 12 hours

void drawHourly(const SysStatus& s) {
  Now now = localNow(s);
  const Weather& wx = s.weather;
  char rain[16];
  rainSummary(wx, s.utcOffset, rain, sizeof(rain));
  u8g2.clearBuffer();
  miniClockColumn(now, "HOURLY", rain);

  // 7 columns of 28 px: wide enough gaps that neighbouring temperatures read apart.
  const int x0 = COL_DIV + 3, colW = 28;
  int n = min<int>(wx.hourCount, (W - x0) / colW);
  for (int i = 0; i < n; i++) {
    int cx = x0 + colW * i + colW / 2;
    char lbl[6];
    if (i == 0) {
      u8g2.drawBox(cx - colW / 2, 0, colW, 8);
      u8g2.setDrawColor(0);
      drawTextCenter(vfd_s, cx, 6, "NOW");
      u8g2.setDrawColor(1);
    } else {
      hourLabel(wx.hourStart + i * 3600, s.utcOffset, lbl, sizeof(lbl));
      drawTextCenter(vfd_s, cx, 6, lbl);
    }
    drawIcon9(wx.hourIcon[i], cx - 4, 10);
    snprintf(lbl, sizeof(lbl), "%d", wx.hourTempF[i]);
    drawTextCenter(vfd_m, cx, 36, lbl);
    int bh = (wx.hourPop[i] * 6 + 50) / 100;  // rain chance, up to 6 px
    if (wx.hourPop[i] >= 10 && bh == 0) bh = 1;
    if (bh) u8g2.drawBox(cx - 4, 44 - bh, 8, bh);
    if (wx.hourPop[i] >= 30) {
      snprintf(lbl, sizeof(lbl), "%d", wx.hourPop[i]);
      drawTextCenter(vfd_s, cx, 50, lbl);
    }
  }
  present();
}

// ---------------------------------------------------------------- week ahead

void drawWeek(const SysStatus& s) {
  Now now = localNow(s);
  const Weather& wx = s.weather;
  int n = wx.dayCount;
  int tmin = 999, tmax = -999, coldest = 0;
  for (int i = 0; i < n; i++) {
    tmin = min<int>(tmin, wx.dayLoF[i]);
    tmax = max<int>(tmax, wx.dayHiF[i]);
    if (wx.dayLoF[i] < wx.dayLoF[coldest]) coldest = i;
  }
  char dayName[7][4];
  for (int i = 0; i < n; i++) {
    time_t local = wx.dayDt[i] + s.utcOffset;
    struct tm t;
    gmtime_r(&local, &t);
    strftime(dayName[i], sizeof(dayName[i]), "%a", &t);
    for (char* p = dayName[i]; *p; p++) *p = toupper(*p);
  }
  char low[16] = "";
  if (n) snprintf(low, sizeof(low), "LOW %d %s", wx.dayLoF[coldest], dayName[coldest]);

  u8g2.clearBuffer();
  miniClockColumn(now, "7 DAYS", low);

  const int x0 = COL_DIV + 3, colW = (W - x0) / max(n, 1), top = 22, bot = 48;
  int range = max(tmax - tmin, 1);
  for (int i = 0; i < n; i++) {
    int cx = x0 + colW * i + colW / 2;
    if (i == 0) {
      u8g2.drawBox(cx - colW / 2 + 1, 0, colW - 2, 8);
      u8g2.setDrawColor(0);
      drawTextCenter(vfd_s, cx, 6, dayName[i]);
      u8g2.setDrawColor(1);
    } else {
      drawTextCenter(vfd_s, cx, 6, dayName[i]);
    }
    drawIcon9(wx.dayIcon[i], cx - 4, 10);

    // High/low as a bar on a scale shared by the whole week.
    int yHi = bot - (wx.dayHiF[i] - tmin) * (bot - top) / range;
    int yLo = bot - (wx.dayLoF[i] - tmin) * (bot - top) / range;
    if (yLo - yHi < 11) yLo = min(bot, yHi + 11);  // room for both labels
    if (yLo - yHi < 11) yHi = yLo - 11;
    u8g2.drawRBox(cx - 7, yHi, 3, yLo - yHi + 1, 1);
    char t[6];
    snprintf(t, sizeof(t), "%d", wx.dayHiF[i]);
    drawText(vfd_s, cx - 2, yHi + 5, t);
    snprintf(t, sizeof(t), "%d", wx.dayLoF[i]);
    drawText(vfd_s, cx - 2, yLo + 1, t);
  }
  present();
}

// ---------------------------------------------------------------- morning briefing

void drawMorning(const SysStatus& s) {
  Now now = localNow(s);
  const Weather& wx = s.weather;
  u8g2.clearBuffer();

  // Left: time, date, and the sun's progress along a dotted arc.
  int x = drawSmallClock(now.t, now.colonOn, 3, 17);
  drawText(vfd_s, x + 3, 17, now.t.tm_hour < 12 ? "AM" : "PM");
  char date[16];
  strftime(date, sizeof(date), "%a %b %d", &now.t);
  for (char* p = date; *p; p++) *p = toupper(*p);
  drawText(vfd_s, 3, 27, date);
  const int ax0 = 5, ax1 = 64, horizon = 47, peak = 11;
  for (int ax = ax0; ax <= ax1; ax += 2) {
    float f = (ax - ax0) / (float)(ax1 - ax0);
    u8g2.drawPixel(ax, horizon - (int)lroundf(peak * sinf(PI * f)));
  }
  u8g2.drawHLine(2, horizon + 1, 66);
  if (wx.sunrise && wx.sunset) {
    float f = (now.utc - wx.sunrise) / (float)(wx.sunset - wx.sunrise);
    f = constrain(f, 0.0f, 1.0f);
    int sx = ax0 + (int)lroundf(f * (ax1 - ax0));
    int sy = horizon - (int)lroundf(peak * sinf(PI * f));
    u8g2.drawDisc(sx, sy, 2);
  }
  dottedVLine(71, 2, 47);

  // Right: greeting and sunset on one small row, then temperature trend and rain
  // in the large font. Rows: small caps 2..6, line 1 caps 11..24 (descenders to 27),
  // line 2 caps 30..43 (descenders to 46).
  const int rx = 75, line1 = 24, line2 = 43;
  const char* greet = now.t.tm_hour < 12 ? "GOOD MORNING" : "TODAY";
  drawText(vfd_s, rx, 6, greet);
  if (wx.sunrise && wx.sunset) {
    char set[8], sun[40];
    shortTime(wx.sunset, s.utcOffset, set, sizeof(set));
    long mins = (wx.sunset - wx.sunrise) / 60;
    int room = W - 2 - (rx + textWidth(vfd_s, greet) + 10);
    snprintf(sun, sizeof(sun), "SUNSET %s  %ldH %ldM DAYLIGHT", set, mins / 60, mins % 60);
    if (textWidth(vfd_s, sun) > room) snprintf(sun, sizeof(sun), "SET %s  %ldH %ldM DAY", set, mins / 60, mins % 60);
    if (textWidth(vfd_s, sun) > room) snprintf(sun, sizeof(sun), "SUNSET %s", set);
    drawTextRight(vfd_s, W - 2, 6, sun);
  }
  char line[48];
  if (wx.hourCount >= 2) {
    // Warmest and coolest of the next hours; whichever moves more than a degree tells the story.
    int hi = 0, lo = 0, now0 = wx.hourTempF[0];
    for (int i = 1; i < wx.hourCount; i++) {
      if (wx.hourTempF[i] > wx.hourTempF[hi]) hi = i;
      if (wx.hourTempF[i] < wx.hourTempF[lo]) lo = i;
    }
    char when[6];
    int target = wx.hourTempF[hi] > now0 + 1 ? hi : (wx.hourTempF[lo] < now0 - 1 ? lo : -1);
    if (target > 0) {
      hourLabel(wx.hourStart + target * 3600, s.utcOffset, when, sizeof(when));
      snprintf(line, sizeof(line), "%d" VFD_DEG " now, %d" VFD_DEG " by %sM", now0, wx.hourTempF[target], when);
      if (textWidth(vfd_l, line) > W - rx - 15) {
        snprintf(line, sizeof(line), "%d" VFD_DEG ", %d" VFD_DEG " by %sM", now0, wx.hourTempF[target], when);
      }
    } else {
      snprintf(line, sizeof(line), "Steady around %d" VFD_DEG, now0);
    }
  } else {
    snprintf(line, sizeof(line), "%.0f" VFD_DEG " now", wx.tempF);
  }
  drawIcon9(wx.hourCount ? wx.hourIcon[0] : WX_NONE, rx, line1 - 11);
  drawText(vfd_l, rx + 13, line1, line);

  char rain[32];
  rainSummary(wx, s.utcOffset, rain, sizeof(rain), true);
  bool wet = strncmp(rain, "No rain", 7) != 0;
  drawIcon9(wet ? WX_RAIN : WX_CLEAR, rx, line2 - 11);
  drawText(vfd_l, rx + 13, line2, rain);
  present();
}

// ---------------------------------------------------------------- weather alert

void drawAlert(const SysStatus& s) {
  Now now = localNow(s);
  const Weather& wx = s.weather;
  u8g2.clearBuffer();

  // Lit banner with the event name and when it ends.
  u8g2.drawBox(0, 0, W, 11);
  u8g2.setDrawColor(0);
  char until[24] = "";
  if (wx.alertEnd) {
    char tm[8], day[4];
    shortTime(wx.alertEnd, s.utcOffset, tm, sizeof(tm));
    time_t local = wx.alertEnd + s.utcOffset;
    struct tm et;
    gmtime_r(&local, &et);
    strftime(day, sizeof(day), "%a", &et);
    for (char* p = day; *p; p++) *p = toupper(*p);
    snprintf(until, sizeof(until), "UNTIL %s %s", tm, day);
  }
  int untilX = W - 3 - textWidth(vfd_s, until);
  drawText(vfd_s, untilX, 8, until);
  String event = String("! ") + wx.alertEvent;
  event.toUpperCase();
  u8g2.setClipWindow(0, 0, untilX - 6, 11);
  drawText(vfd_s, 3, 8, event.c_str());
  u8g2.setMaxClipWindow();
  u8g2.setDrawColor(1);

  // Left: the time. Right: the alert text scrolling, and who issued it.
  drawSmallClock(now.t, now.colonOn, 3, 33);
  char date[16];
  strftime(date, sizeof(date), "%a %b %d", &now.t);
  for (char* p = date; *p; p++) *p = toupper(*p);
  drawText(vfd_s, 3, 45, date);
  dottedVLine(COL_DIV + 4, 14, 47);

  const int rx = COL_DIV + 9;
  g_alertMarquee.draw(vfd_l, String(wx.alertText[0] ? wx.alertText : wx.alertEvent), rx, W - 2, 31);
  String sender = wx.alertSender;
  sender.toUpperCase();
  drawText(vfd_s, rx, 46, sender.c_str());
  if (wx.alertCount > 1) {
    char c[8];
    snprintf(c, sizeof(c), "1/%d", wx.alertCount);
    drawTextRight(vfd_s, W - 2, 46, c);
  }
  present();
}

}  // namespace display

namespace {

// ---------------------------------------------------------------- earthquakes

Marquee g_quakeMarquee;

const char* compass8(int deg) {
  static const char* names[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
  return names[((deg + 22) % 360) / 45];
}

uint32_t noiseHash(uint32_t v) {
  v ^= v >> 16;
  v *= 0x7feb352d;
  v ^= v >> 15;
  v *= 0x846ca68b;
  v ^= v >> 16;
  return v;
}

// A seismograph trace scrolling left: background tremor, then a burst whose size
// follows the magnitude, decaying away. The burst comes round once per sweep.
void drawSeismogram(int x0, int x1, int mid, float mag, uint32_t ms) {
  int amp = constrain((int)lroundf((mag - 1.0f) * 1.7f), 3, 5);
  int period = x1 - x0 + 30;
  int scroll = ms / 35;  // ~28 px/s
  int prevY = mid;
  for (int x = x0; x <= x1; x++) {
    int k = x + scroll;
    int ph = k % period;
    float env = ph < 24 ? 0.0f : expf(-(ph - 24) / 20.0f);
    float n = ((int)(noiseHash(k) % 2001) - 1000) / 1000.0f;  // -1..1
    int y = mid + (int)lroundf(n * (0.7f + env * amp));
    if (x > x0) u8g2.drawLine(x - 1, prevY, x, y);
    prevY = y;
  }
}

}  // namespace

namespace display {

void drawQuake(const SysStatus& s) {
  Now now = localNow(s);
  const Quakes& qs = s.quakes;
  u8g2.clearBuffer();

  // Several quakes: page through them across the 10 seconds this screen is up.
  int page = qs.count > 1 ? (now.t.tm_sec % 10) * qs.count / 10 : 0;
  const Quake* q = qs.count ? &qs.q[page] : nullptr;

  // Lit banner: what, and how long ago.
  u8g2.drawBox(0, 0, W, 11);
  u8g2.setDrawColor(0);
  char right[24] = "";
  if (q) {
    long mins = (long)(now.utc - q->time) / 60;
    char ago[12];
    if (mins < 1) snprintf(ago, sizeof(ago), "JUST NOW");
    else if (mins < 60) snprintf(ago, sizeof(ago), "%ldM AGO", mins);
    else if (mins < 48 * 60) snprintf(ago, sizeof(ago), "%ldH AGO", mins / 60);
    else snprintf(ago, sizeof(ago), "%ldD AGO", mins / 1440);
    if (qs.count > 1) {
      snprintf(right, sizeof(right), "%d/%d  %s", page + 1, qs.count, ago);
    } else {
      snprintf(right, sizeof(right), "%s", ago);
    }
  }
  drawTextRight(vfd_s, W - 3, 8, right);
  drawText(vfd_s, 3, 8, "! EARTHQUAKE");
  u8g2.setDrawColor(1);

  // Left: the time, like the other screens.
  drawSmallClock(now.t, now.colonOn, 3, 33);
  char date[16];
  strftime(date, sizeof(date), "%a %b %d", &now.t);
  for (char* p = date; *p; p++) *p = toupper(*p);
  drawText(vfd_s, 3, 45, date);
  dottedVLine(COL_DIV + 4, 14, 47);

  const int rx = COL_DIV + 9;
  if (!q) {
    drawText(vfd_l, rx, 31, "No recent quakes nearby");
    present();
    return;
  }

  // Magnitude, large; beside it where and when.
  char mag[8];
  snprintf(mag, sizeof(mag), "M%.1f", q->mag);
  int magW = textWidth(vfd_l, mag);
  drawText(vfd_l, rx, 28, mag);
  int px = rx + magW + 7;
  String place = q->place;
  place.toUpperCase();
  g_quakeMarquee.draw(vfd_s, place, px, W - 2, 19);
  time_t lt = q->time + s.utcOffset;
  struct tm qt;
  gmtime_r(&lt, &qt);
  char day[4], when[20], tm[8];
  strftime(day, sizeof(day), "%a", &qt);
  for (char* p = day; *p; p++) *p = toupper(*p);
  shortTime(q->time, s.utcOffset, tm, sizeof(tm));
  snprintf(when, sizeof(when), "%s %s", day, tm);
  drawText(vfd_s, px, 28, when);

  drawSeismogram(rx, W - 2, 36, q->mag, millis());

  // Distance and direction from here, depth, and how many people felt it.
  float mi = q->distKm * 0.621371f, deepMi = q->depthKm * 0.621371f;
  char dist[24], deep[16], felt[20] = "";
  snprintf(dist, sizeof(dist), "%.0f MI %s OF YOU", mi, compass8(q->bearingDeg));
  if (mi < 1) snprintf(dist, sizeof(dist), "RIGHT HERE");
  snprintf(deep, sizeof(deep), "%.0f MI DEEP", deepMi < 1 ? 1 : deepMi);
  if (q->felt > 0) snprintf(felt, sizeof(felt), "%ld FELT IT", (long)q->felt);
  char line[64];
  snprintf(line, sizeof(line), "%s  %s%s%s", dist, deep, felt[0] ? "  " : "", felt);
  if (textWidth(vfd_s, line) > W - 2 - rx) snprintf(line, sizeof(line), "%s  %s", dist, felt[0] ? felt : deep);
  if (textWidth(vfd_s, line) > W - 2 - rx) snprintf(line, sizeof(line), "%s", dist);
  drawText(vfd_s, rx, 48, line);
  present();
}

// ---------------------------------------------------------------- night

void drawNight(const SysStatus& s) {
  Now now = localNow(s);
  const Weather& wx = s.weather;
  // Drift a pixel or two each minute so nothing burns into the phosphor.
  long minute = now.utc / 60;
  int dx = (int)(minute % 5) - 2, dy = (int)((minute / 5) % 3) - 1;

  u8g2.clearBuffer();
  char hhmm[6];
  int h = now.t.tm_hour % 12;
  snprintf(hhmm, sizeof(hhmm), "%d:%02d", h ? h : 12, now.t.tm_min);
  drawTextCenter(vfd_xl, 118 + dx, 35 + dy, hhmm);  // steady colon: no blinking at night

  char line[40] = "";
  int low = 999;
  for (int i = 0; i < wx.hourCount; i++) low = min<int>(low, wx.hourTempF[i]);
  time_t rise = now.utc < wx.sunrise ? wx.sunrise : wx.sunriseTomorrow;
  char riseStr[8] = "";
  if (rise) shortTime(rise, s.utcOffset, riseStr, sizeof(riseStr));
  if (wx.valid && low != 999) {
    snprintf(line, sizeof(line), "LOW %d   RISE %s", low, riseStr);
  } else if (riseStr[0]) {
    snprintf(line, sizeof(line), "RISE %s", riseStr);
  }
  drawTextCenter(vfd_s, 118 + dx, 47 + dy, line);

  if (wx.moonPhase >= 0) drawMoon(236 + dx, 18 + dy, 8, wx.moonPhase);
  present();
}

void renderTo(uint8_t* frame) { g_target = frame; }

void showFrame(const uint8_t* frame) {
  frameToBuffer(frame);
  u8g2.sendBuffer();
}

void grabFrame(uint8_t* frame) { bufferToFrame(frame); }

void screenshot(Print& out) {
  out.println("PBM_BEGIN");
  u8g2.writeBufferPBM(out);
  out.println("PBM_END");
}

void screensaverStart() {
  // Seed from the frame on screen so the clock digits themselves come alive,
  // with a light sprinkle of noise to keep things going.
  const uint8_t* buf = u8g2.getBufferPtr();
  int alive = 0;
  for (int r = 0; r < LIFE_ROWS; r++) {
    for (int c = 0; c < LIFE_COLS; c++) {
      int x = c * CELL, y = r * CELL;
      bool on = panelPixel(buf, x, y) || panelPixel(buf, x + 1, y) || panelPixel(buf, x, y + 1) ||
                panelPixel(buf, x + 1, y + 1);
      life[r][c] = on || random(100) < 3;
      alive += life[r][c];
    }
  }
  if (alive < 40) lifeRandomize();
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
