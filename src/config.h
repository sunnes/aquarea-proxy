#pragma once
// DEVICE_PASSWORD is injected at build time from secrets.env (scripts/pio_secrets.py).
// It is only the initial access token and access point password of a blank device (later changed in
// settings, see settings.h), and the fallback OTA upload password until the first token is set.
// HTTP user name for the API and the /setup page.
constexpr const char *API_USER = "aquarea";

#ifndef DEVICE_PASSWORD
#error "DEVICE_PASSWORD is not defined: build with PlatformIO and create secrets.env (see secrets.env.example)"
#endif

// Firmware version from the VERSION file (scripts/pio_secrets.py).
#ifndef AQUAREA_VERSION
#define AQUAREA_VERSION "dev"
#endif
