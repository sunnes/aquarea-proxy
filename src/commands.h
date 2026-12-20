#pragma once
#include <Arduino.h>
#include "control.h"

// The one way to command the heat pump from a front end (HTTP, MQTT). Everything goes through
// Control (whitelist, limits, power-on guard, reset_error interval) and every outcome is recorded
// in the change log (changes.h).
namespace Commands {

enum Source : uint8_t { SRC_HTTP, SRC_MQTT };

// key: power, mode, quiet, heater, sync, reset_error, or a Control setting key.
// value: "1"/"0" (power, quiet, heater, sync), a mode name, "" (reset_error), an integer (setting).
// by: HTTP tag or nullptr (logged as source "http/<by>"; MQTT is logged as "mqtt").
// Records a Changes entry for every outcome. Old text = the current value as the register tracker
// shows it ("" if unknown, and for reset_error); new text = the value requested, in the same
// notation ("on"/"off", the mode name, "<n> C" for a setting).
// A malformed value or unknown key is answered {ok:false, refused:true} and nothing is sent.
// sync is not a Control call: Resync::setEnabled, answered {ok:true, message:"ok"}.
Control::Result run(Source src, const char *by, const char *key, const char *value);

}  // namespace Commands
