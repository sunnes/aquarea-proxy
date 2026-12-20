#pragma once
#include <Arduino.h>

// Error codes of the heat pump, from the Panasonic service manual WH-SDC03/05E3E5, 16.4
// "Error Codes Table" (H00 ... F95), with the manual's own wording.
//
// Registers 20 (current error) and 24 (last error) carry a raw byte, not the code. The mapping from
// raw byte to code is not documented and only the values seen on this installation are known
// (rawToCode below). An unknown raw value is reported as such; add it to the raw table in
// errors.cpp once its code is known (read it off the control panel display).
namespace Errors {

// One row of the table. The strings point into the caller's Row buffer (the table itself lives in flash).
struct Info {
  const char *code;        // "H76"
  const char *title;       // "Indoor - control panel communication abnormality"
  const char *judgement;   // "Continue for 5 sec." ("" where the manual has a dash)
  const char *check;       // primary locations to verify, separated by "; "
};

struct Row {
  char buf[256];
  Info info;
};

size_t count();                                  // rows in the table
bool at(size_t i, Row &out);                     // false past the end
bool find(const char *code, Row &out);           // by code, case-insensitive ("h76" works)

const char *rawToCode(uint8_t raw);              // "H76" for 156, nullptr if the raw value is unknown
int rawFor(const char *code);                    // raw byte for a code, -1 if not known

}  // namespace Errors
