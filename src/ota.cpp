#include "ota.h"
#include <ArduinoOTA.h>
#include <string.h>

namespace Ota {

static ArduinoOTAClass *ota = nullptr;
static char password[65] = "";
static bool busy = false;      // an upload is running
static bool pending = false;   // a new password waits for the upload to finish

static void create() {
  ota = new ArduinoOTAClass();
  ota->setHostname("aquarea");
  ota->setPassword(password);
  ota->onStart([]() { busy = true; });
  ota->onEnd([]() { busy = false; });
  ota->onError([](ota_error_t) { busy = false; });
  ota->begin();
}

static void rebuild() {
  if (ota) {
    ota->end();     // also stops mDNS; begin() starts it again
    delete ota;
  }
  create();
}

void begin(const char *pw) {
  strncpy(password, pw ? pw : "", sizeof(password) - 1);
  password[sizeof(password) - 1] = 0;
  create();
}

void setPassword(const char *pw) {
  strncpy(password, pw ? pw : "", sizeof(password) - 1);
  password[sizeof(password) - 1] = 0;
  if (busy) pending = true;
  else rebuild();
}

void handle() {
  if (pending && !busy) {
    pending = false;
    rebuild();
  }
  if (ota) ota->handle();
}

}  // namespace Ota
