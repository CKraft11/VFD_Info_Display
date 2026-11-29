#include "transitions.h"

#include <math.h>
#include <string.h>

namespace fx {
namespace {

constexpr int W = 256, H = 50, STRIDE = W / 8;

inline bool px(const uint8_t* f, int x, int y) {
  if (x < 0 || x >= W || y < 0 || y >= H) return false;
  return f[y * STRIDE + (x >> 3)] & (0x80 >> (x & 7));
}

inline void lit(uint8_t* f, int x, int y) {
  if (x < 0 || x >= W || y < 0 || y >= H) return;
  f[y * STRIDE + (x >> 3)] |= 0x80 >> (x & 7);
}

inline void put(uint8_t* f, int x, int y, bool on) {
  if (on) lit(f, x, y);
}

inline float clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }
inline float easeInOut(float t) { return t < 0.5f ? 4 * t * t * t : 1 - powf(-2 * t + 2, 3) / 2; }
inline float easeIn(float t) { return t * t; }
inline float easeOut(float t) { return 1 - (1 - t) * (1 - t); }

// 8x8 Bayer matrix: thresholds 0..63 spread evenly, for dithered blends.
const uint8_t BAYER[8][8] = {
    {0, 32, 8, 40, 2, 34, 10, 42},  {48, 16, 56, 24, 50, 18, 58, 26}, {12, 44, 4, 36, 14, 46, 6, 38},
    {60, 28, 52, 20, 62, 30, 54, 22}, {3, 35, 11, 43, 1, 33, 9, 41},  {51, 19, 59, 27, 49, 17, 57, 25},
    {15, 47, 7, 39, 13, 45, 5, 37},  {63, 31, 55, 23, 61, 29, 53, 21},
};

uint32_t hash(uint32_t v) {
  v ^= v >> 16;
  v *= 0x7feb352d;
  v ^= v >> 15;
  v *= 0x846ca68b;
  v ^= v >> 16;
  return v;
}

void push(float t, bool rev, const uint8_t* a, const uint8_t* b, uint8_t* o) {
  const int GAP = 5;  // dark gap between the screens, with a glowing seam down the middle
  int off = (int)lroundf(easeInOut(t) * (W + GAP));
  for (int y = 0; y < H; y++) {
    for (int x = 0; x < W; x++) {
      if (!rev) {  // strip [a | gap | b] slides left
        int s = x + off;
        if (s < W) put(o, x, y, px(a, s, y));
        else if (s >= W + GAP) put(o, x, y, px(b, s - W - GAP, y));
        else if (s == W + GAP / 2 && (y & 1)) lit(o, x, y);
      } else {  // strip [b | gap | a] slides right
        int s = x - off;
        if (s >= 0) put(o, x, y, px(a, s, y));
        else if (s < -GAP) put(o, x, y, px(b, s + W + GAP, y));
        else if (s == -GAP / 2 - 1 && (y & 1)) lit(o, x, y);
      }
    }
  }
}

void scan(float t, bool rev, const uint8_t* a, const uint8_t* b, uint8_t* o) {
  float p = easeInOut(t) * (W + 10) - 5;  // bar position along the sweep
  for (int x = 0; x < W; x++) {
    int along = rev ? W - 1 - x : x;
    float d = along - p;
    for (int y = 0; y < H; y++) {
      if (d < -3) {
        put(o, x, y, px(b, x, y));
      } else if (d < 0) {
        put(o, x, y, px(b, x, y) || ((x + y) % 3 == 0));  // afterglow sparkle
      } else if (d < 2) {
        lit(o, x, y);  // the bar
      } else {
        put(o, x, y, px(a, x, y));
      }
    }
  }
}

void blinds(float t, bool rev, const uint8_t* a, const uint8_t* b, uint8_t* o) {
  const int SLAT = 5, SLATS = H / SLAT;
  for (int y = 0; y < H; y++) {
    int k = y / SLAT, r = y % SLAT;
    if (rev) {
      k = SLATS - 1 - k;
      r = SLAT - 1 - r;
    }
    float lt = clamp01((t - k * 0.05f) / 0.5f);
    float edge = lt * SLAT;
    bool shown = r < edge;
    bool rim = lt > 0 && lt < 1 && r == (int)edge;
    for (int x = 0; x < W; x++) {
      if (rim) {
        lit(o, x, y);
      } else {
        put(o, x, y, px(shown ? b : a, x, y));
      }
    }
  }
}

void melt(float t, bool rev, const uint8_t* a, const uint8_t* b, uint8_t* o) {
  for (int x = 0; x < W; x++) {
    // Each pair of columns waits a little before falling; neighbours wait similar amounts.
    int c = x / 2;
    float delay = ((hash(c) % 100) / 100.0f * 0.5f + (hash(c / 4 + 999) % 100) / 100.0f) * 0.25f;
    float u = clamp01((t - delay) / (1 - 0.375f));
    int drop = (int)(easeIn(u) * (H + 2));
    for (int y = 0; y < H; y++) {
      int sy = rev ? y + drop : y - drop;  // rev: the old screen rises off the top instead
      bool fromA = sy >= 0 && sy < H;
      put(o, x, y, fromA ? px(a, x, sy) : px(b, x, y));
    }
  }
}

void dissolve(float t, const uint8_t* a, const uint8_t* b, uint8_t* o) {
  int thr = (int)(t * 64);
  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++) put(o, x, y, px(BAYER[y & 7][x & 7] < thr ? b : a, x, y));
}

void glitch(float t, const uint8_t* a, const uint8_t* b, uint8_t* o, uint32_t seed) {
  if (t > 0.85f) {
    memcpy(o, b, STRIDE * H);
    return;
  }
  float strength = sinf((float)M_PI * clamp01(t / 0.85f));
  uint32_t rng = hash(seed);
  int y = 0;
  while (y < H) {
    rng = hash(rng);
    int h = 1 + rng % 6;
    bool useB = (rng >> 8) % 100 < t * 115;
    int shift = (int)((((int)((rng >> 16) % 25)) - 12) * strength);
    bool invert = ((rng >> 24) % 100) < 10 * strength;
    bool dropout = ((rng >> 4) % 100) < 6 * strength;
    const uint8_t* src = useB ? b : a;
    for (int yy = y; yy < y + h && yy < H; yy++) {
      if (dropout) continue;
      for (int x = 0; x < W; x++) {
        bool on = px(src, x - shift, yy);
        put(o, x, yy, invert ? !on : on);
      }
    }
    y += h;
  }
}

// Vertical squash of f around the centre row; scale 1 = normal, near 0 = a bright line.
void squash(const uint8_t* f, float scale, uint8_t* o) {
  const float cy = 24.5f;
  if (scale < 0.06f) {
    for (int x = 0; x < W; x++) {
      lit(o, x, 24);
      lit(o, x, 25);
    }
    return;
  }
  for (int y = 0; y < H; y++) {
    int sy = (int)floorf(cy + (y - cy) / scale + 0.5f);
    if (sy < 0 || sy >= H) continue;
    for (int x = 0; x < W; x++) put(o, x, y, px(f, x, sy));
  }
}

void crt(float t, const uint8_t* a, const uint8_t* b, uint8_t* o) {
  if (t < 0.35f) {
    squash(a, 1 - easeIn(t / 0.35f), o);
  } else if (t < 0.5f) {
    float half = (1 - easeOut((t - 0.35f) / 0.15f)) * 128;  // the line shrinks to a dot
    for (int x = 0; x < W; x++)
      if (fabsf(x - 127.5f) < half + 1) {
        lit(o, x, 24);
        lit(o, x, 25);
      }
  } else if (t < 0.6f) {
    if (t < 0.56f) {  // the dot lingers, then goes out
      for (int y = 23; y <= 26; y++)
        for (int x = 126; x <= 129; x++) lit(o, x, y);
    }
  } else {
    squash(b, easeOut((t - 0.6f) / 0.4f), o);
  }
}

void sunrise(float t, const uint8_t* a, const uint8_t* b, uint8_t* o) {
  const int BAND = 10;  // dithered horizon, densest at the bottom
  float h = H - easeInOut(t) * (H + BAND);
  for (int y = 0; y < H; y++) {
    float depth = y - h;
    for (int x = 0; x < W; x++) {
      bool fromB;
      if (depth < 0) {
        fromB = false;
      } else if (depth < BAND) {
        fromB = BAYER[y & 7][x & 7] < depth * 64 / BAND;
      } else {
        fromB = true;
      }
      put(o, x, y, px(fromB ? b : a, x, y));
      if (depth >= 0 && depth < 1) lit(o, x, y);  // the horizon line itself
    }
  }
}

void shake(float t, const uint8_t* a, const uint8_t* b, uint8_t* o, uint32_t seed) {
  // The rumble builds on the old screen, a crack runs down the middle, then the new
  // screen lands and the shaking dies away.
  const float SWITCH = 0.45f;
  const uint8_t* f = t < SWITCH ? a : b;
  float amp = t < SWITCH ? 1 + 6 * (t / SWITCH) : 7 * expf(-(t - SWITCH) * 7);
  uint32_t r = hash(seed * 7 + 1);
  int dx = (int)lroundf(((int)(r % 201) - 100) / 100.0f * amp);
  int dy = (int)lroundf(((int)((r >> 8) % 201) - 100) / 100.0f * amp * 0.3f);
  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++) put(o, x, y, px(f, x - dx, y - dy));
  if (t > SWITCH - 0.1f && t < SWITCH + 0.06f) {
    uint32_t c = hash(4242);  // same crack every time
    int x = 120 + c % 16;
    for (int y = 0; y < H; y++) {
      c = hash(c);
      int step = (int)(c % 5) - 2;
      for (int k = 0; k <= abs(step); k++) lit(o, x + (step < 0 ? -k : k), y);
      x += step;
    }
  }
}

}  // namespace

const char* name(Effect e) {
  static const char* names[] = {"push", "scan", "blinds", "melt", "dissolve", "glitch", "crt", "sunrise", "shake"};
  return (uint8_t)e < (uint8_t)Effect::Count ? names[(uint8_t)e] : "?";
}

uint32_t durationMs(Effect e) {
  switch (e) {
    case Effect::Push: return 550;
    case Effect::Scan: return 700;
    case Effect::Blinds: return 750;
    case Effect::Melt: return 1100;
    case Effect::Dissolve: return 700;
    case Effect::Glitch: return 550;
    case Effect::Crt: return 1300;
    case Effect::Sunrise: return 1600;
    case Effect::Shake: return 1100;
    default: return 500;
  }
}

void compose(Effect e, float t, bool reverse, const uint8_t* from, const uint8_t* to, uint8_t* out, uint32_t seed) {
  t = clamp01(t);
  memset(out, 0, STRIDE * H);
  switch (e) {
    case Effect::Push: push(t, reverse, from, to, out); break;
    case Effect::Scan: scan(t, reverse, from, to, out); break;
    case Effect::Blinds: blinds(t, reverse, from, to, out); break;
    case Effect::Melt: melt(t, reverse, from, to, out); break;
    case Effect::Dissolve: dissolve(t, from, to, out); break;
    case Effect::Glitch: glitch(t, from, to, out, seed); break;
    case Effect::Crt: crt(t, from, to, out); break;
    case Effect::Sunrise: sunrise(t, from, to, out); break;
    case Effect::Shake: shake(t, from, to, out, seed); break;
    default: memcpy(out, to, STRIDE * H); break;
  }
}

}  // namespace fx
