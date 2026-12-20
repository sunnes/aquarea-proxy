#pragma once
#include <Arduino.h>

// A copy of the heat pump state for the front ends (HTTP /api/state, MQTT). Values come from the
// register tracker only; nothing is read from the heat pump.
namespace Snapshot {

struct Data {                    // a field is "known" only if its flag is set
  bool powerKnown; bool powerOn; char mode[16];
  bool quietKnown, quiet, heaterKnown, heater;
  struct Reg { bool known; int value; } outdoor, flow, ret, tank, compHz, pumpSpeed, heatW, coolW, tankW;
  bool defrostKnown, defrost;
  int errorRaw, lastErrorRaw;    // -1 = unknown
  struct Set { const char *key; bool known; int value; } settings[12]; size_t nSettings;
  bool syncOn; const char *syncState;
};

// outdoor/flow/ret/tank: signed degrees C (registers 18, 19, 21, 22); compHz: Hz (23); pumpSpeed:
// level, register 35 / 16; heatW/coolW/tankW: watts (low + high byte, 29/30, 31/32, 33/34; known if
// either byte is); defrost: register 17 == 64; settings: the Control whitelist, signed degrees C.
// Not the source of /api/state except power, quiet and heater: it keeps its own mode, error,
// registers and sync parts (raw values, texts and ages, which Snapshot does not carry).
// mode is cut to 15 characters (all four mode bits at once would be longer; never observed).
void read(Data &d);

}  // namespace Snapshot
