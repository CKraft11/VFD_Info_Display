// Everything drawn on the 256x50 GP1287 VFD.
#pragma once

#include "status.h"

namespace display {

void begin(uint8_t brightness);
void setBrightness(uint8_t level);

// Full-screen message, e.g. the reset-reason notice or "Saved, rebooting".
void drawNotice(const char* title, const char* line1, const char* line2 = nullptr);

void drawBoot(const SysStatus& s);
void drawPortal(const SysStatus& s, int hotspotClients, const char* savedSsid);
// face: 0 geometric digits, 1 flip cards (Settings::clockFace)
void drawClock(const SysStatus& s, int face);

// Forecast and moment screens (see main.cpp for when each is shown).
void drawHourly(const SysStatus& s);
void drawWeek(const SysStatus& s);
void drawMorning(const SysStatus& s);
void drawAlert(const SysStatus& s);
void drawNight(const SysStatus& s);
// Recent earthquakes nearby (USGS); pages through them if there are several.
void drawQuake(const SysStatus& s);

// Off-screen rendering, for transitions. A frame is 256x50, 1 bit per pixel, rows of
// 32 bytes, most significant bit on the left.
constexpr int FRAME_BYTES = 256 / 8 * 50;
// While set, screens leave their finished frame here instead of showing it; nullptr to stop.
void renderTo(uint8_t* frame);
void showFrame(const uint8_t* frame);
// Copy the last frame drawn (e.g. the screensaver) so a transition can start from it.
void grabFrame(uint8_t* frame);

// Write the last frame to out as a PBM image (debug: send 's' over USB serial).
void screenshot(Print& out);

// Game of Life screensaver.
void screensaverStart();
void screensaverStep();

}  // namespace display
