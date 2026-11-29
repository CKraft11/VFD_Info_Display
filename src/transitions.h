// Animated transitions between two screens.
//
// Frames are 256x50, 1 bit per pixel, rows of 32 bytes, most significant bit on the
// left (see display::renderTo). Both screens are rendered fresh for every frame, so
// clocks keep ticking while they move.
#pragma once

#include <stdint.h>

namespace fx {

enum class Effect : uint8_t {
  Push,      // the new screen shoves the old one sideways, with a glowing seam
  Scan,      // a bright scan bar sweeps across, leaving the new screen behind it
  Blinds,    // venetian blinds: each slat flips in turn, top to bottom
  Melt,      // columns of the old screen slide off the bottom at different speeds
  Dissolve,  // ordered-dither crossfade, like phosphor warming up
  Glitch,    // torn, shifted scanlines that settle on the new screen (alerts)
  Crt,       // old TV switching off to a line and a dot, then on again (night)
  Sunrise,   // a dithered horizon rises up the screen (end of night)
  Shake,     // the screen rumbles, cracks, and the new one lands (earthquakes)
  Count
};

const char* name(Effect e);
uint32_t durationMs(Effect e);

// Write the frame at progress t (0..1) into out. reverse plays the effect in the
// opposite direction (used when an interlude hands back to the main screen).
// seed varies glitch noise from frame to frame.
void compose(Effect e, float t, bool reverse, const uint8_t* from, const uint8_t* to, uint8_t* out, uint32_t seed);

}  // namespace fx
