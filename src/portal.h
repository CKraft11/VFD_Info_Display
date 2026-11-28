// Settings web page. Served on the setup hotspot (192.168.4.1, with a captive
// DNS so phones open it automatically) and on the home network IP.
#pragma once

#include "config.h"

namespace portal {

void begin(const Settings& current);
void loop();  // call often from the main loop

// True once settings were saved and the device should restart.
bool restartRequested();

}  // namespace portal
