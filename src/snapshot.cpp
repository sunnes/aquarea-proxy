#include "snapshot.h"
#include "control.h"
#include "registers.h"
#include "resync.h"

namespace Snapshot {

static void reg(Data::Reg &r, uint8_t n, bool isSigned, int div = 1) {
  r.known = Registers::known(n);
  r.value = 0;
  if (!r.known) return;
  uint8_t v = Registers::value(n);
  r.value = (isSigned ? (int)(int8_t)v : (int)v) / div;
}

static void watts(Data::Reg &r, uint8_t lo, uint8_t hi) {
  r.known = Registers::known(lo) || Registers::known(hi);
  r.value = r.known ? (int)Registers::value(hi) * 256 + Registers::value(lo) : 0;
}

void read(Data &d) {
  d.powerKnown = Registers::known(Control::REG_STATUS);
  d.powerOn = d.powerKnown && (Registers::value(Control::REG_STATUS) & 1);
  Registers::mode(d.mode, sizeof(d.mode));
  d.quietKnown = d.powerKnown;
  d.quiet = d.quietKnown && (Registers::value(Control::REG_STATUS) & Control::QUIET_BIT);
  d.heaterKnown = Registers::known(Control::REG_POWER);        // from the last command; flags do not show it
  d.heater = d.heaterKnown && (Registers::value(Control::REG_POWER) & Control::HEATER_BIT);
  reg(d.outdoor, 18, true);
  reg(d.flow, 19, true);
  reg(d.ret, 21, true);
  reg(d.tank, 22, true);
  reg(d.compHz, 23, false);
  reg(d.pumpSpeed, 35, false, 16);
  watts(d.heatW, 29, 30);
  watts(d.coolW, 31, 32);
  watts(d.tankW, 33, 34);
  d.defrostKnown = Registers::known(17);
  d.defrost = d.defrostKnown && Registers::value(17) == 64;
  d.errorRaw = Registers::known(20) ? Registers::value(20) : -1;
  d.lastErrorRaw = Registers::known(24) ? Registers::value(24) : -1;
  d.nSettings = 0;
  const size_t cap = sizeof(d.settings) / sizeof(d.settings[0]);
  for (size_t i = 0; const Control::Setting *s = Control::settingAt(i); i++) {
    if (d.nSettings >= cap) break;
    Data::Set &o = d.settings[d.nSettings++];
    o.key = s->key;
    o.known = Registers::known(s->reg);
    o.value = o.known ? (int)(int8_t)Registers::value(s->reg) : 0;
  }
  d.syncOn = Resync::enabled();
  d.syncState = Resync::stateName(Resync::status().state);
}

}  // namespace Snapshot
