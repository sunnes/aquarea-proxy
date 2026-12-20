#pragma once

// Over-the-air upload. Owns the ArduinoOTA instance (the global one is switched off with
// NO_GLOBAL_ARDUINOOTA) because the core only accepts a password before begin(): changing it
// later means rebuilding the instance.
namespace Ota {
void begin(const char *password);
void handle();   // call from loop()
// Applies a new password. While an upload is running it is kept and applied from handle() once idle.
void setPassword(const char *password);
}
