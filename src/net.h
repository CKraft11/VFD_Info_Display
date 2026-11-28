// Network task: runs the boot sequence (WiFi -> internet -> time -> location ->
// weather), then keeps WiFi up and the weather fresh. Publishes progress via status.
#pragma once

#include "config.h"

namespace net {

constexpr const char* AP_SSID = "VFD-Clock-Setup";

void begin(const Settings& settings);

}  // namespace net
