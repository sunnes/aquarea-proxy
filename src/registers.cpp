#include "registers.h"
#include "protocol.h"
#include <coredecls.h>   // crc32
#include <EEPROM.h>

namespace Registers {

static uint8_t  val[256];
static uint32_t updated[256];          // 0 = unknown
static Stats st;
static bool fromRtc[256];              // restored from RTC memory, not yet seen on the bus

static struct {
  bool     active;
  uint8_t  reg, val;
  bool     own;
  uint32_t ts;
} pending;

// Power is split over two registers (low byte, high byte), in watts.
static bool powerPair(uint8_t reg, uint8_t &lo, uint8_t &hi) {
  switch (reg) {
    case 29: case 30: lo = 29; hi = 30; return true;
    case 31: case 32: lo = 31; hi = 32; return true;
    case 33: case 34: lo = 33; hi = 34; return true;
    default: return false;
  }
}

// Write-only command registers: a read returns 0, so a read reply says nothing about the
// last written value and must not overwrite it (144 = power control, 129 = reset error).
static bool writeOnly(uint8_t reg) { return reg == 144 || reg == 129; }

bool isHighByte(uint8_t reg) { return reg == 30 || reg == 32 || reg == 34; }

const char *name(uint8_t reg) {
  switch (reg) {
    case 29: case 30: return "heat power";
    case 31: case 32: return "cool power";
    case 33: case 34: return "tank power";
    case 255: return "no-data reply";
    default: {
      const char *n = Protocol::regName(reg);
      return n ? n : "unknown";
    }
  }
}

// Decode `reg`, pretending register `ovr` holds `ovrVal` (so we can describe old/new values).
static void textWith(uint8_t reg, uint8_t ovr, uint8_t ovrVal, char *buf, size_t n) {
  uint8_t lo, hi;
  if (powerPair(reg, lo, hi)) {
    uint8_t l = (lo == ovr) ? ovrVal : val[lo];
    uint8_t h = (hi == ovr) ? ovrVal : val[hi];
    snprintf(buf, n, "%u W", (unsigned)h * 256u + l);
    return;
  }
  Protocol::describe(reg, reg == ovr ? ovrVal : val[reg], buf, n);
}

void text(uint8_t reg, char *buf, size_t n) { textWith(reg, reg, val[reg], buf, n); }

bool known(uint8_t reg) { return updated[reg] != 0; }
uint8_t value(uint8_t reg) { return val[reg]; }
uint32_t updatedMs(uint8_t reg) { return updated[reg]; }
// updated[] is stamped with millis() | 1, which can be 1 ms ahead of 'now': never underflow.
uint32_t ageSeconds(uint8_t reg, uint32_t nowMs) {
  uint32_t u = updated[reg];
  return nowMs >= u ? (nowMs - u) / 1000 : 0;
}
const Stats &stats() { return st; }

void mode(char *buf, size_t n) {
  uint8_t v = 0;
  bool fromCmd = known(144);
  if (fromCmd) v = val[144];
  else if (known(27)) v = val[27] & ~32;       // the status flags have no auto bit
  else { snprintf(buf, n, "unknown"); return; }
  size_t len = 0;
  buf[0] = '\0';
  const struct { uint8_t bit; const char *name; } parts[] = {{2, "heat"}, {4, "cool"}, {32, "auto"}, {16, "tank"}};
  for (const auto &p : parts) {
    if (!(v & p.bit)) continue;
    len += snprintf(buf + len, n - len, "%s%s", len ? "+" : "", p.name);
    if (len >= n) { len = n - 1; break; }      // truncated: snprintf returned the length it wanted
  }
  if (!len) snprintf(buf, n, "unknown");
}

// ---- Saved copy of the settings (see registers.h) ----
// Two copies of the same block:
//  - RTC memory (RAM, survives a software restart), written on every change;
//  - the EEPROM sector in flash (survives a power loss), written right after a heat pump reply (the bus
//    is idle until the next request): the first change is saved at once, later ones at most once per
//    FLASH_INTERVAL_MS, so a tuning session on the panel costs two flash writes, not one per step.
// User RTC memory is 512 bytes. eboot keeps its OTA command at 0x60001200 (128 bytes, the
// documentation puts it in the first 128 user bytes), so the RTC block uses the last 128 bytes.
// 144 (power/mode/switch command, write-only) is the desired state the resync (resync.h) restores
// after a power loss, so a change of it is written to flash at once, not after FLASH_INTERVAL_MS.
static const uint8_t KEPT[] = {130, 131, 132, 133, 134, 135, 136, 137, 138,   // settings
                               177, 192, 193, 194, 195, 196, 197, 198, 199, 200,   // config
                               144};                                               // command
static const size_t NKEPT = sizeof(KEPT);
static const uint32_t RTC_OFFSET = 96;            // in 4-byte blocks: bytes 384..511
static const uint32_t RTC_MAGIC = 0x41515232;     // "AQR2"; change when KEPT changes
static const int EEPROM_OFFSET = 256;             // settings block at 512 (settings.cpp); the old Wi-Fi bytes 0..113 are left as is
static const uint32_t FLASH_INTERVAL_MS = 10UL * 60 * 1000;   // at most one flash write per 10 min
static const uint32_t FLASH_GAP_MS = 15;          // write at most this long after a heat pump reply
struct RtcBlock {
  uint32_t magic;
  uint8_t  val[NKEPT];
  uint8_t  known[(NKEPT + 7) / 8];
  uint8_t  pad[(4 - (NKEPT + (NKEPT + 7) / 8) % 4) % 4];
  uint32_t crc;                                   // crc32 of everything before it
};
static_assert(sizeof(RtcBlock) % 4 == 0 && sizeof(RtcBlock) <= 128, "RTC block size");
static_assert(EEPROM_OFFSET + sizeof(RtcBlock) <= 512, "EEPROM block size");

static bool flashDirty, flashSaved;              // flashSaved: written at least once since boot
static bool flashUrgent;                         // 144 changed: write at the next bus gap

// The saved command (register 144), kept apart from val[144] (the last value the heat pump got).
// After a power cut the panel re-sends its own power/mode within seconds of boot, and that is not
// the last command (observed: saved OFF tank quiet, panel wrote ON tank). So while a saved command
// exists, panel writes of 144 in the first BOOT_WINDOW_MS after boot still reach the heat pump but
// do not replace the saved command; the resync (resync.h) can then restore it. Commands sent by
// this proxy always replace it (commandSent).
static const uint32_t BOOT_WINDOW_MS = 60UL * 1000;
static uint8_t cmdSaved;
static bool cmdKnown;
static uint32_t lastSaveMs, lastReplyMs;

static int keptIndex(uint8_t reg) {
  for (size_t i = 0; i < NKEPT; i++) if (KEPT[i] == reg) return (int)i;
  return -1;
}

static void makeBlock(RtcBlock &b) {
  memset(&b, 0, sizeof(b));
  b.magic = RTC_MAGIC;
  for (size_t i = 0; i < NKEPT; i++) {
    bool isCmd = KEPT[i] == 144;
    b.val[i] = isCmd ? cmdSaved : val[KEPT[i]];
    if (isCmd ? cmdKnown : updated[KEPT[i]] != 0) b.known[i / 8] |= (uint8_t)(1u << (i % 8));
  }
  b.crc = crc32(&b, offsetof(RtcBlock, crc));
}

static bool blockValid(const RtcBlock &b) {
  return b.magic == RTC_MAGIC && b.crc == crc32(&b, offsetof(RtcBlock, crc));
}

static void loadBlock(const RtcBlock &b) {
  for (size_t i = 0; i < NKEPT; i++) {
    if (!(b.known[i / 8] & (1u << (i % 8)))) continue;
    uint8_t reg = KEPT[i];
    val[reg] = b.val[i];
    updated[reg] = millis() | 1;
    fromRtc[reg] = true;
    if (reg == 144) { cmdSaved = b.val[i]; cmdKnown = true; }
  }
}

// The block before 144 was kept ("AQR1": the first 19 registers of KEPT). Read once after the
// upgrade so the saved settings are not lost (they cannot be read from the heat pump).
static const uint32_t RTC_MAGIC_V1 = 0x41515231;
static const size_t NKEPT_V1 = 19;
struct RtcBlockV1 {
  uint32_t magic;
  uint8_t  val[NKEPT_V1];
  uint8_t  known[(NKEPT_V1 + 7) / 8];
  uint8_t  pad[(4 - (NKEPT_V1 + (NKEPT_V1 + 7) / 8) % 4) % 4];
  uint32_t crc;
};
static_assert(NKEPT_V1 < NKEPT, "KEPT only grows at the end");

static bool loadBlockV1(const RtcBlockV1 &b) {
  if (b.magic != RTC_MAGIC_V1 || b.crc != crc32(&b, offsetof(RtcBlockV1, crc))) return false;
  for (size_t i = 0; i < NKEPT_V1; i++) {
    if (!(b.known[i / 8] & (1u << (i % 8)))) continue;
    val[KEPT[i]] = b.val[i];
    updated[KEPT[i]] = millis() | 1;
    fromRtc[KEPT[i]] = true;
  }
  return true;
}

static void saveKept(bool urgent) {
  RtcBlock b;
  makeBlock(b);
  ESP.rtcUserMemoryWrite(RTC_OFFSET, (uint32_t *)&b, sizeof(b));
  flashDirty = true;
  if (urgent) flashUrgent = true;
}

// After every update of a register: keep the saved copies current, clear the "restored" mark.
static void noteUpdate(uint8_t reg, bool changed) {
  fromRtc[reg] = false;
  if (reg == 144) {
    if (cmdKnown && millis() < BOOT_WINDOW_MS) return;   // the panel's resync after boot: not kept
    if (cmdKnown && cmdSaved == val[144]) return;
    cmdSaved = val[144];
    cmdKnown = true;
    saveKept(true);
    return;
  }
  if (changed && keptIndex(reg) >= 0) saveKept(false);
}

bool commandKnown() { return cmdKnown; }
uint8_t command() { return cmdSaved; }
void commandSent(uint8_t v) {
  if (cmdKnown && cmdSaved == v) return;
  cmdSaved = v;
  cmdKnown = true;
  saveKept(true);
}

// Flash first (survives a power loss), then RTC on top (newer: it is written on every change,
// flash at most once per FLASH_INTERVAL_MS). If the result differs from flash, flash is rewritten.
void restore() {
  RtcBlock b;
  RtcBlockV1 v1;
  EEPROM.get(EEPROM_OFFSET, b);
  if (blockValid(b)) {
    loadBlock(b);
  } else {
    EEPROM.get(EEPROM_OFFSET, v1);
    loadBlockV1(v1);
  }
  if (ESP.rtcUserMemoryRead(RTC_OFFSET, (uint32_t *)&b, sizeof(b)) && blockValid(b)) loadBlock(b);
  else if (ESP.rtcUserMemoryRead(RTC_OFFSET, (uint32_t *)&v1, sizeof(v1))) loadBlockV1(v1);
  RtcBlock now, stored;
  makeBlock(now);
  EEPROM.get(EEPROM_OFFSET, stored);
  if (memcmp(&now, &stored, sizeof(now)) != 0) {
    for (size_t i = 0; i < NKEPT; i++) if (updated[KEPT[i]]) { flashDirty = true; break; }
  }
}

bool busGap() { return millis() - lastReplyMs <= FLASH_GAP_MS; }
uint32_t msSinceReply() { return millis() - lastReplyMs; }

void persist() {
  if (!flashDirty) return;
  uint32_t now = millis();
  if (flashSaved && !flashUrgent && now - lastSaveMs < FLASH_INTERVAL_MS) return;
  if (!busGap()) return;                             // wait for the gap after the next reply
  RtcBlock b, stored;
  makeBlock(b);
  EEPROM.get(EEPROM_OFFSET, stored);
  flashDirty = false;
  flashUrgent = false;
  if (memcmp(&b, &stored, sizeof(b)) == 0) return;   // changed back: nothing to write
  EEPROM.put(EEPROM_OFFSET, b);
  EEPROM.commit();
  flashSaved = true;
  lastSaveMs = now;
}

bool restored(uint8_t reg) { return fromRtc[reg]; }

static void emit(EventFn cb, const Event &e) { if (cb) cb(e); }

// Store a value and report NEW / CHANGED.
static void store(uint8_t reg, uint8_t v, uint32_t ts, uint16_t latency, EventFn cb) {
  Event e = {};
  e.ts_ms = ts; e.reg = reg; e.latencyMs = latency;
  bool had = known(reg);
  bool changed = had && val[reg] != v;
  if (!had || changed) {
    if (had) textWith(reg, reg, val[reg], e.oldText, sizeof(e.oldText));
    textWith(reg, reg, v, e.newText, sizeof(e.newText));
    e.kind = had ? EV_CHANGED : EV_NEW;
  }
  val[reg] = v;
  updated[reg] = millis() | 1;     // never 0
  noteUpdate(reg, !had || changed);
  if (!had || changed) emit(cb, e);
}

static void handleRequest(const uint8_t *d, uint32_t ts, bool own, EventFn cb) {
  if (pending.active) {            // previous request was never answered
    st.noreply++;
    Event e = {};
    e.ts_ms = ts; e.kind = EV_NOREPLY; e.reg = pending.reg;
    emit(cb, e);
  }
  pending.active = true;
  pending.reg = d[1];
  pending.val = d[2];
  pending.ts = ts;
  pending.own = own;
}

static void handleReply(const uint8_t *d, uint32_t ts, EventFn cb) {
  uint8_t reg = d[1], v = d[2];
  lastReplyMs = millis();

  if (reg == 255 && v == 0) {      // "no data" answer
    st.naks++;
    Event e = {};
    e.ts_ms = ts; e.kind = EV_NAK; e.reg = pending.active ? pending.reg : 255;
    emit(cb, e);
    pending.active = false;
    return;
  }

  uint32_t lat = pending.active ? ts - pending.ts : 0;
  uint16_t latency = lat > 65535 ? 65535 : (uint16_t)lat;

  if (!pending.active || pending.reg != reg) {
    st.unmatched++;
    Event e = {};
    e.ts_ms = ts; e.kind = EV_UNMATCHED; e.reg = reg; e.otherReg = pending.active ? pending.reg : 0;
    emit(cb, e);
    if (!writeOnly(reg)) store(reg, v, ts, 0, cb);   // the data itself is still valid
    pending.active = false;
    return;
  }

  st.txn++;
  if (pending.val != 0) {          // panel wrote a value; HP echoes what it stored
    st.sets++;
    Event e = {};
    e.ts_ms = ts; e.kind = EV_SET; e.reg = reg; e.latencyMs = latency;
    e.mismatch = (v != pending.val);
    e.own = pending.own;
    e.hadOld = known(reg); e.oldVal = val[reg]; e.askedVal = pending.val;
    if (known(reg)) textWith(reg, reg, val[reg], e.oldText, sizeof(e.oldText));
    else snprintf(e.oldText, sizeof(e.oldText), "?");
    textWith(reg, reg, v, e.newText, sizeof(e.newText));
    if (e.mismatch) {              // oldText becomes "what the panel asked for"
      textWith(reg, reg, pending.val, e.oldText, sizeof(e.oldText));
    }
    bool changedSet = !known(reg) || val[reg] != v;
    val[reg] = v;
    updated[reg] = millis() | 1;
    noteUpdate(reg, changedSet);
    emit(cb, e);
  } else if (!writeOnly(reg)) {
    store(reg, v, ts, latency, cb);
  }
  pending.active = false;
}

void feed(const Sniffer::Frame &f, EventFn cb) {
  size_t chunks = Protocol::validChunks(f.data, f.len);
  for (size_t c = 0; c < chunks; c++) {
    const uint8_t *d = f.data + c * Protocol::FRAME_LEN;
    if (d[0] == Protocol::START_REQ) handleRequest(d, f.ts_ms, f.synthetic, cb);
    else handleReply(d, f.ts_ms, cb);
  }
}

}  // namespace Registers
