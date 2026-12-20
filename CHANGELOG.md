# Changelog

Each release has a section named after its version tag, for example `## v0.1.0`.

## Unreleased

- Control writes (`/api/power`, `/api/mode`, `/api/quiet`, `/api/heater`, `/api/set`, `/api/reset_error`,
  `POST /api/sync`) need the header `X-Aquarea: 1` like `/api/config/*` (403 without it), so a form on
  another site cannot switch the heat pump with the browser's saved login. The CLI sends it on every POST;
  aquarea-control sends it on every write. Reads are unchanged. Upgrade aquarea-control (and your own
  scripts) before flashing: older clients get 403 on every control write from this firmware.
- The 3-minute compressor restart delay after a power OFF now also holds back mode, quiet and heater
  changes that would carry power ON (the status flags still show ON for about 5 s after an OFF, so such a
  change could restart the compressor at once). They are refused with the remaining wait, as power ON is.
  This also holds when the panel switched the pump back ON within those 3 minutes: mode, quiet and heater
  changes from the proxy then wait until the delay ends.
- `aquarea_loop_section_max_ms{section=...}`: the longest time of each main loop section in the last 1-2
  minutes (ota, http, bus, wifi, setup, telnet, persist, settings, resync, mqtt), to find what makes
  `aquarea_loop_max_ms` slow.
- A changed access token stops the old one at once: the 10-minute overlap is gone. `scripts/aquarea.sh token`
  ends with "aquarea-control will ask for the new token: enter it on the Connect to the proxy card." Right
  after a change Prometheus, the CLI and OTA fail until their files are updated. Test: `scripts/test_token.sh`
- `GET /api/config/ap_password` returns the access point password (`{"password":"..."}`, current token only,
  `Cache-Control: no-store`, never logged)
- `scripts/powercut-capture.sh` uses the access token (`AQUAREA_TOKEN`, else `ACCESS_TOKEN`, else
  `DEVICE_PASSWORD`) as a Bearer; it still sent `DEVICE_PASSWORD` and stopped working once the token was changed
- Docs brought up to date: all metrics and alerts in `monitoring/README.md`, aquarea-control as an API client
  in the README, the CLI's `token` answers, `test/README`

## v0.2.0

- MQTT and Home Assistant: state, discovery (device "Aquarea"), and commands for power, mode, quiet,
  heater, resync, reset error and every setting, as plain-text topics under `aquarea/`. Commands take
  exact payloads only, retained ones are ignored, and they pass through the same limits and guards as
  HTTP (at most 4 queued, more answered `busy`; commands queued at a disconnect are dropped). Broker
  down never stalls the bus: reconnect 5 s doubling to 5 min, 10 s CONNECT timeout, last will
  `aquarea/status`. Set with `scripts/aquarea.sh mqtt <ip>` or `/setup`; broker access rules for the
  Home Assistant add-on in [docs/mqtt-home-assistant.md](docs/mqtt-home-assistant.md). New metrics
  `aquarea_mqtt_connected`, `aquarea_mqtt_reconnects_total`, `aquarea_mqtt_commands_total{result}`;
  alert `AquareaMqttDown` (not connected for 10 minutes)
- Change log: `GET /api/state` gains `"changes"` (last 16, oldest first, with source `panel`, `resync`,
  `http`, `http/<by>` or `mqtt`; repeats within 5 minutes folded with a count; a panel write the heat
  pump answered differently is `failed`; a panel write is recorded only when it changes the value or the heat pump answers differently, so the boot re-push of unchanged settings is not logged; a panel or resync write of register 144 is one entry per changed field, `power`, `mode`, `quiet`, `heater`, with the same texts as HTTP and MQTT). `/api/state` is now sent in chunks. Writes accept an optional
  `by=<tag>` (invalid: 400); the CLI sends `by=cli`
- A value the heat pump cannot take (0 where it is a query, out of range) is recorded and reported over MQTT as `refused`, not `failed`; the HTTP answer is unchanged. `aquarea/state/mode` is published only for the 7 modes. MQTT library versions are pinned in `platformio.ini`
- Tested: the host unit tests and the build pass; the checks on the real heat pump (Home Assistant
  entities and commands, broker failures, retained command, 24 h soak) are still pending
- Device settings in flash, changeable without a rebuild: Wi-Fi network, setup access point password
  (separate, 8-63 characters), access token (16-64) and MQTT broker fields. `/setup` replaces `/wifi`;
  `GET /api/config`, `POST /api/config/{wifi,ap_password,token,mqtt}` (a POST needs the header
  `X-Aquarea: 1`); CLI `config`, `wifi`, `ap-password`, `mqtt`, `token`. On upgrade the old Wi-Fi is kept
  and `DEVICE_PASSWORD` is the first token and access point password. A lost token needs a serial
  flash erase ([docs/device-settings.md](docs/device-settings.md))
- Access token: `Authorization: Bearer` (browsers: Basic, user `aquarea`); OTA uses it too, changed at
  runtime. The old token works 10 minutes after a change (RAM only, a reboot ends it). The CLI uses
  `ACCESS_TOKEN` from `secrets.env` (else `DEVICE_PASSWORD`) or `AQUAREA_TOKEN`; writes add `by=cli`.
  Prometheus now needs `authorization: Bearer` with the token file instead of `basic_auth`
- Only the current token can change settings (`/api/config/*`), not the old one during its 10 minutes;
  a token has no quote characters (`"`, `'`, backtick)
- Wi-Fi recovery without ever restarting the ESP: a lost connection is retried forever (Wi-Fi-only
  reset every 30 min); after a boot or a new network the access point opens after 60 s on the last
  channel and keeps retrying the router there every 20 s, with a full scan every 5 min
  ([docs/wifi-recovery.md](docs/wifi-recovery.md)). New metrics `aquarea_wifi_connected`,
  `aquarea_wifi_ap_open`, `aquarea_wifi_reconnects_total`, `aquarea_wifi_channel`,
  `aquarea_loop_max_ms` (longest main loop pass in the last 1-2 minutes, without Control's bus-servicing
  waits); alerts `AquareaWifiFlapping` (more than 5 reconnects in an hour) and `AquareaLoopSlow`
  (loop pass above 100 ms for 5 minutes)
- Optional resync after a power loss (off by default): the last power/mode command (register 144) is
  kept in flash, and when the status flags show a different power (or quiet) state for 2 minutes the
  command is sent again (at most 3 times, 10 min apart, not while an error is active).
  `GET/POST /api/sync[?on=1|0]`, `"sync"` in `/api/state`, CLI `sync [on|off]`, metrics
  `aquarea_resync_*`. The saved block grows by one register; the old one is read once on upgrade.
  After a power cut the panel re-sends its own command (tested: ON tank over a saved OFF); a panel
  write of 144 in the first minute after boot is therefore not kept as the saved command
- `scripts/powercut-capture.sh`: record the bus and state across a power cut

- Error codes: the full table of the service manual (16.4, H00..F95) with title, detection rule and
  locations to verify. `GET /api/errors[?code=H76]`, `/api/state` `"error"` (current/last decoded), CLI
  `errors [code]`, metric `aquarea_error_info{kind,code,title}`; the error alert names the code. Raw
  values other than 0, 38 (H72) and 156 (H76) are still unknown and reported as such

- Settings limits from the Panasonic service manual (WH-SDC03/05E3E5): heating curve outdoor points
  -15..15 C, flow temperatures 25..55 C, backup heater -15..20 C, cooling 5..20 C
- Heating curve writes that would fold the curve are refused (low outdoor point must stay below the high
  one, the colder point must not get the cooler flow)
- Timing guards: power ON waits 3 minutes after a power OFF, error reset at most once per 30 minutes
  (H76 exempt); mode changes are not limited, as on the panel
- Reads of registers from 128 up are refused and `settings -r` is removed: there a request with value 0
  writes 0 (it set `high_outdoor` and `backup_on` to 0)
- Settings and config registers (130..138, 177, 192..200) are kept in flash (EEPROM sector) and RTC
  memory and restored at boot, also after a power loss, so Prometheus keeps reporting them; `/api/state`
  marks them `"restored":true` until the panel sends them again. Flash is written only when a value
  changes: the first change at once, then at most once per 10 minutes
- Quiet mode: `POST /api/quiet?on=1|0`, CLI `quiet on|off` (register 144 bit 64, captured from the
  panel; OFF/ON keeps it, as on the panel); `/api/state` has `"quiet"`, metrics `aquarea_quiet_on`
- Heater switch (allow the backup heater): `POST /api/heater?on=1|0`, CLI `heater on|off` (register 144
  bit 128, captured from the panel); `/api/state` has `"heater"`, metrics `aquarea_heater_switch_on`
- Refused commands answer HTTP 409 with `"refused":true`; the CLI shows them as REFUSED

## v0.1.0

First public release.

- In-line proxy between an Aquarea heat pump and its remote panel, forwarding both directions unchanged
- Register decoding with a live telnet log (changes, writes, anomalies)
- Prometheus metrics, Grafana dashboard and alert rules
- HTTP API and CLI: state, power, operating mode, reset error
- Whitelisted temperature settings (heating curve, heat curve shift, tank and cooling targets) with limits
- Secrets kept out of the repository: `secrets.env` injected at build time, `gitleaks` guard
