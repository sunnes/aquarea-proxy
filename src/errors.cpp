#include "errors.h"
#include <string.h>
#include <strings.h>

namespace Errors {

// Service manual WH-SDC03/05E3E5, 16.4 Error Codes Table.
// One row per line: code|abnormality or protection control|abnormality judgement|locations to verify
// Kept in flash (PROGMEM): on the ESP8266 plain const strings would sit in RAM.
static const char TABLE[] PROGMEM =
  "H00|No abnormality detected||\n"
  "H12|Indoor/Outdoor capacity unmatched|90s after power supply|Indoor/outdoor connection wire; Indoor/outdoor PCB; Specification and combination table in catalogue\n"
  "H15|Outdoor compressor temperature sensor abnormality|Continue for 5 sec.|Compressor temperature sensor (defective or disconnected)\n"
  "H23|Indoor refrigerant liquid temperature sensor abnormality|Continue for 5 sec.|Refrigerant liquid temperature sensor (defective or disconnected)\n"
  "H42|Compressor low pressure abnormality||Outdoor pipe temperature sensor; Clogged expansion valve or strainer; Insufficient refrigerant; Outdoor PCB; Compressor\n"
  "H62|Water flow switch abnormality|Continue for 1 min.|Water flow switch\n"
  "H64|Refrigerant high pressure abnormality|Continue for 5 sec.|Outdoor high pressure sensor (defective or disconnected)\n"
  "H70|Back-up heater OLP abnormality|Continue for 60 sec.|Back-up heater OLP (Disconnection or activated)\n"
  "H72|Tank sensor abnormal|Continue for 5 sec.|Tank sensor\n"
  "H76|Indoor - control panel communication abnormality||Indoor - control panel (defective or disconnected)\n"
  "H90|Indoor/outdoor abnormal communication|> 1 min after starting operation|Internal/external cable connections; Indoor/Outdoor PCB\n"
  "H91|Tank heater OLP abnormality|Continue for 60 sec.|Tank heater OLP (Disconnection or activated)\n"
  "H95|Indoor/Outdoor wrong connection||Indoor/Outdoor supply voltage\n"
  "H98|Outdoor high pressure overload protection||Outdoor high pressure sensor; Water pump or water leakage; Clogged expansion valve or strainer; Excess refrigerant; Outdoor PCB\n"
  "H99|Indoor heat exchanger freeze prevention||Indoor heat exchanger; Refrigerant shortage\n"
  "F12|Pressure switch activate|4 times occurrence within 20 minutes|Pressure switch\n"
  "F14|Outdoor compressor abnormal revolution|4 times occurrence within 20 minutes|Outdoor compressor\n"
  "F15|Outdoor fan motor lock abnormality|2 times occurrence within 30 minutes|Outdoor PCB; Outdoor fan motor\n"
  "F16|Total running current protection|3 times occurrence within 20 minutes|Excess refrigerant; Outdoor PCB\n"
  "F20|Outdoor compressor overheating protection|4 times occurrence within 30 minutes|Compressor tank temperature sensor; Clogged expansion valve or strainer; Insufficient refrigerant; Outdoor PCB; Compressor\n"
  "F22|IPM (power transistor) overheating protection|3 times occurrence within 30 minutes|Improper heat exchange; IPM (Power transistor)\n"
  "F23|Outdoor Direct Current (DC) peak detection|7 times occurrence continuously|Outdoor PCB; Compressor\n"
  "F24|Refrigeration cycle abnormality|2 times occurrence within 20 minutes|Insufficient refrigerant; Outdoor PCB; Compressor low compression\n"
  "F25|Cooling/Heating cycle changeover abnormality|4 times occurrence within 30 minutes|4-way valve; V-coil\n"
  "F27|Pressure switch abnormality|Continue for 1 min.|Pressure switch\n"
  "F36|Outdoor air temperature sensor abnormality|Continue for 5 sec.|Outdoor air temperature sensor (defective or disconnected)\n"
  "F37|Indoor water inlet temperature sensor abnormality|Continue for 5 sec.|Water inlet temperature sensor (defective or disconnected)\n"
  "F40|Outdoor discharge pipe temperature sensor abnormality|Continue for 5 sec.|Outdoor discharge pipe temperature sensor (defective or disconnected)\n"
  "F41|PFC control|4 times occurrence within 10 minutes|Voltage at PFC\n"
  "F42|Outdoor heat exchanger temperature sensor abnormality|Continue for 5 sec.|Outdoor heat exchanger temperature sensor (defective or disconnected)\n"
  "F43|Outdoor defrost sensor abnormality|Continue for 5 sec.|Outdoor defrost sensor (defective or disconnected)\n"
  "F45|Indoor water outlet temperature sensor abnormality|Continue for 5 sec.|Water outlet temperature sensor (defective or disconnected)\n"
  "F46|Outdoor Current Transformer open circuit||Insufficient refrigerant; Outdoor PCB; Compressor low\n"
  "F48|Outdoor EVA outlet temperature sensor abnormality|Continue for 5 sec.|Outdoor EVA outlet temperature sensor (defective or disconnected)\n"
  "F49|Outdoor bypass outlet temperature sensor abnormality|Continue for 5 sec.|Outdoor bypass outlet temperature sensor (defective or disconnected)\n"
  "F95|Cooling high pressure overload protection||Outdoor high pressure sensor; Water pump or water leakage; Clogged expansion valve or strainer; Excess refrigerant; Outdoor PCB\n";

// Raw values of registers 20/24 seen on the bus, with the code the panel showed at the time.
// The commented-out rows are the codes whose raw value is not known yet. To fill one in: when the
// code shows on the panel display, take the raw value of register 20 (/api/state, "error" -> "raw",
// or the telnet log), put it in place of RAW and uncomment the row. Keep the raw values unique.
static const struct { uint8_t raw; char code[4]; } RAW[] = {
  {0, "H00"},
  {38, "H72"},
  {156, "H76"},
  // not seen yet:
  // {RAW, "H12"},
  // {RAW, "H15"},
  // {RAW, "H23"},
  // {RAW, "H42"},
  // {RAW, "H62"},
  // {RAW, "H64"},
  // {RAW, "H70"},
  // {RAW, "H90"},
  // {RAW, "H91"},
  // {RAW, "H95"},
  // {RAW, "H98"},
  // {RAW, "H99"},
  // {RAW, "F12"},
  // {RAW, "F14"},
  // {RAW, "F15"},
  // {RAW, "F16"},
  // {RAW, "F20"},
  // {RAW, "F22"},
  // {RAW, "F23"},
  // {RAW, "F24"},
  // {RAW, "F25"},
  // {RAW, "F27"},
  // {RAW, "F36"},
  // {RAW, "F37"},
  // {RAW, "F40"},
  // {RAW, "F41"},
  // {RAW, "F42"},
  // {RAW, "F43"},
  // {RAW, "F45"},
  // {RAW, "F46"},
  // {RAW, "F48"},
  // {RAW, "F49"},
  // {RAW, "F95"},
};

// Next '\n' in the flash table at or after p, nullptr at the end (there is no strchr_P on the ESP8266).
static PGM_P nextLine(PGM_P p) {
  for (char c; (c = (char)pgm_read_byte(p)) != 0; p++)
    if (c == '\n') return p;
  return nullptr;
}

// Copies row i (0-based) into out and splits it at '|'.
bool at(size_t i, Row &out) {
  PGM_P p = TABLE;
  for (size_t row = 0; row < i; row++) {
    PGM_P nl = nextLine(p);
    if (!nl) return false;
    p = nl + 1;
  }
  if (pgm_read_byte(p) == 0) return false;
  size_t n = 0;
  for (char c; n + 1 < sizeof(out.buf) && (c = (char)pgm_read_byte(p + n)) != '\n' && c != 0; n++) out.buf[n] = c;
  out.buf[n] = 0;
  char *field[4] = {out.buf, out.buf + n, out.buf + n, out.buf + n};   // missing fields -> ""
  char *s = out.buf;
  for (int f = 1; f < 4; f++) {
    char *bar = strchr(s, '|');
    if (!bar) break;
    *bar = 0;
    s = field[f] = bar + 1;
  }
  out.info = {field[0], field[1], field[2], field[3]};
  return true;
}

size_t count() {
  size_t n = 0;
  for (PGM_P p = TABLE; (p = nextLine(p)) != nullptr; p++) n++;
  return n;
}

bool find(const char *code, Row &out) {
  if (!code || strlen(code) != 3) return false;
  for (size_t i = 0; at(i, out); i++)
    if (strcasecmp(out.info.code, code) == 0) return true;
  return false;
}

const char *rawToCode(uint8_t raw) {
  for (const auto &r : RAW)
    if (r.raw == raw) return r.code;
  return nullptr;
}

int rawFor(const char *code) {
  for (const auto &r : RAW)
    if (strcasecmp(r.code, code) == 0) return r.raw;
  return -1;
}

}  // namespace Errors
