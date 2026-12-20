# aquarea

Firmware for an **ESP-07 (ESP8266)** that sits in-line on the serial link between the **control panel
(CP)** and the **heat pump (HP)** of a **Panasonic Aquarea**. It forwards the traffic between the two unchanged, decodes it, and
adds what the original system lacks:

- live view of every register on a telnet log, with changes and anomalies called out
- Prometheus metrics, a Grafana dashboard and alert rules
- MQTT with Home Assistant discovery: state, switches, mode, settings, and a log of who changed what
- an HTTP API and a CLI to read state, switch power and mode, reset errors and change a whitelisted
  set of temperature settings (heating curve, tank and cooling targets)

The panel keeps working as before. If the ESP loses power or crashes, see [Limits](#limits-and-safety).

## Contents

- [Tested with](#tested-with)
- [Architecture](#architecture)
  - [Where the proxy sits](#where-the-proxy-sits)
  - [Components](#components)
  - [How a change reaches the heat pump](#how-a-change-reaches-the-heat-pump)
- [Prerequisites](#prerequisites)
- [Install](#install)
- [Use](#use)
- [Limits and safety](#limits-and-safety)
- [License](#license)

## Tested with

| Part | Model |
|---|---|
| Indoor unit (hydromodule) | Panasonic Aquarea **WH-SXC12F9E8** |
| Outdoor unit | Panasonic Aquarea **WH-UX12FE8** |
| Control panel (the CP side of the link) | built into the indoor unit; spare-part no. CWA75C3689 |

| | |
|---|---|
| <img src="docs/images/control-panel.jpg" alt="Aquarea control panel on the wall" width="280"> | <img src="docs/images/esp-module-installed.jpg" alt="ESP module wired into the heat pump" width="280"> |
| The control panel (CP) of this installation. | The ESP module wired into the unit. |

Register meanings and setting limits were observed on this one installation. Other Aquarea models may
use different registers or ranges; check before writing anything to a different unit.

## Architecture

### Where the proxy sits

The proxy is **in the link**, not beside it. The serial line that originally ran straight from the
**control panel unit (CP)** to the **heat pump main board (HP)** is cut in two, and both halves are
wired to the ESP. From then on, the control panel unit and the main board each talk only to the ESP,
which forwards every byte unchanged in both directions.

```mermaid
flowchart TB
    subgraph before["Original: one direct serial link"]
        direction LR
        CP0["Control panel unit (CP)<br/>display and buttons<br/>sends the requests"]
        HP0["Heat pump main board (HP)<br/>runs the heat pump<br/>answers the requests"]
        CP0 <-->|"serial link<br/>960 baud, 8E1, inverted"| HP0
    end

    subgraph after["With the proxy: the link is cut and goes through the ESP"]
        direction LR
        CP1["Control panel unit (CP)"]
        ESP1["ESP-07 proxy<br/>forwards both ways,<br/>listens, adds its own requests"]
        HP1["Heat pump main board (HP)"]
        CP1 <-->|"CP-side line<br/>RX GPIO13, TX GPIO12"| ESP1
        ESP1 <-->|"HP-side line<br/>RX GPIO5, TX GPIO4"| HP1
    end

```

What this means in practice:

- The control panel unit is the one that asks (frames start with `0xAA`) and the main board answers
  (`0x55`). The proxy keeps that order and only sends a request of its own in an idle moment, after the
  main board has answered the panel.
- While the ESP is powered and running, the panel and the main board do not notice it.
- If the ESP loses power or crashes, **this is the point of interruption**: the panel and the main board
  lose their connection until the ESP is back. See [Limits and safety](#limits-and-safety).

### Components

```mermaid
flowchart LR
    CP["Control panel unit (CP)<br/>display and buttons,<br/>sends the requests"]
    HP["Heat pump main board (HP)<br/>runs the heat pump,<br/>answers the requests"]

    subgraph ESP["ESP-07 proxy"]
        direction TB
        SNF["Sniffer<br/>960 baud 8E1 inverted<br/>forwards both directions,<br/>frame ring buffer"]
        INJ["Request injection<br/>(own request in an idle slot)"]
        REG["Registers<br/>pairs request and reply,<br/>last value of every register,<br/>change and anomaly events"]
        PRO["Protocol<br/>4-byte frames, checksum,<br/>register names and decoding"]
        CTL["Control<br/>whitelist: power, mode, quiet, heater,<br/>reset error, settings with limits"]
        TEL["Telnet log :23"]
        API["HTTP API :80<br/>(access token)"]
        MET["Prometheus metrics<br/>/metrics"]
        MQ["MQTT client<br/>state, discovery, commands"]
        CHG["Change log<br/>(who changed what)"]
        WIFI["Wi-Fi, OTA update,<br/>setup access point"]
    end

    CP <-->|"CP-side line<br/>RX GPIO13, TX GPIO12"| SNF
    SNF <-->|"HP-side line<br/>RX GPIO5, TX GPIO4"| HP
    SNF --> REG
    REG --- PRO
    CTL --> INJ
    INJ --> SNF
    REG --> TEL
    REG --> API
    REG --> MET
    API --> CTL
    MQ --> CTL
    REG --> MQ
    REG --> CHG
    CHG --> API

    CLI["scripts/aquarea.sh"] --> API
    APP["aquarea-control<br/>(companion web app)"] --> API
    PROM["Prometheus"] --> MET
    PROM --> GRAF["Grafana dashboard<br/>and alerts"]
    BRK["MQTT broker"] <--> MQ
    HA["Home Assistant"] <--> BRK
    USER["Terminal (nc / telnet)"] --> TEL
    PIO["PlatformIO<br/>serial or OTA upload"] --> WIFI
```

### How a change reaches the heat pump

The proxy never sends anything on its own schedule. A write waits for a quiet moment on the bus, and the
heat pump's own echo is checked before the call reports success.

```mermaid
sequenceDiagram
    participant U as CLI / API client
    participant A as HTTP API
    participant C as Control (whitelist)
    participant S as Sniffer
    participant H as Heat pump

    U->>A: POST /api/set?k=tank_set&v=50 (Bearer token, X-Aquarea: 1)
    A->>C: setSetting(tank_set, 50)
    C->>C: key known? value inside its limits?
    C->>S: inject request (register, value)
    Note over S: waits until the panel's request has been answered,<br/>holds back the panel's next request
    S->>H: request
    H-->>S: reply with the stored value
    S-->>C: reply (not forwarded to the panel)
    C->>C: reply equals the value sent?
    C-->>A: ok / mismatch / timeout / no idle slot
    A-->>U: JSON result
```

Source layout:

| File | Role |
|---|---|
| `src/sniffer.*` | serial lines on both sides, forwarding, frame ring buffer, request injection |
| `src/protocol.*` | 4-byte frame format, checksum, register names, value decoding |
| `src/registers.*` | register table, request/reply pairing, change and anomaly events |
| `src/control.*` | the only way to write: whitelisted commands and settings with limits |
| `src/settings.*`, `src/settings_block.*` | device settings in flash (Wi-Fi, access point password, token, MQTT); upgrade from the old Wi-Fi bytes |
| `src/auth.*`, `src/auth_rules.*` | Bearer / Basic token check |
| `src/ota.*` | OTA update; its password follows the token |
| `src/wifi.*`, `src/wifi_fsm.*` | Wi-Fi driver and the pure recovery rules ([docs/wifi-recovery.md](docs/wifi-recovery.md)) |
| `src/setup_page.*`, `src/config_apply.*`, `src/config_rules.*` | `/setup` page, `GET /api/config`, `POST /api/config/*` and the input rules |
| `src/api.*` | HTTP endpoints (state, read, power, mode, quiet, heater, settings, set, reset error, errors, sync, metrics) |
| `src/commands.*`, `src/snapshot.*` | one command path and one state read shared by the HTTP API and MQTT |
| `src/changes.*` | RAM log of the last 16 changes and their source (`changes` in `/api/state`) |
| `src/mqtt.*`, `src/mqtt_logic.*`, `src/mqtt_format.*`, `src/command_parse.*` | MQTT client, its pure decision logic, Home Assistant discovery and topics, strict command parsing ([docs/mqtt-home-assistant.md](docs/mqtt-home-assistant.md)) |
| `src/resync.*` | optional resync of the heat pump to the last power/mode command after a power loss |
| `src/errors.*` | error code table of the service manual (16.4) and the known raw values of registers 20/24 |
| `src/metrics.*` | Prometheus text rendering |
| `src/loop_stat.*` | longest main loop pass (`aquarea_loop_max_ms`), and per loop section (`aquarea_loop_section_max_ms`) |
| `src/telnet_log.*` | telnet log on port 23 |
| `src/main.cpp` | main loop |
| `scripts/` | `aquarea.sh` CLI, `pio_secrets.py` build-time secret injection, `test_token.sh` (test of `token`, local stub only), `powercut-capture.sh` (records the bus and state across a power cut) |
| `monitoring/` | Prometheus config, alert rules, Grafana dashboards (Prometheus, and a PostgreSQL variation) |
| `test/` | host unit tests for the pure logic (`pio test -e native`) |
| `docs/` | [device settings and token](docs/device-settings.md), [Wi-Fi recovery](docs/wifi-recovery.md), [MQTT and Home Assistant](docs/mqtt-home-assistant.md) |

## Prerequisites

Hardware

- ESP-07 module (ESP8266, 1 MB flash) with a 3.3 V supply and a way to connect it to the CP and HP lines.
  Pins: CP receive GPIO13, CP transmit GPIO12, HP receive GPIO5, HP transmit GPIO4 (see `src/sniffer.h`).
  The line is 960 baud, 8E1, inverted; any level adaptation to the connector of that link is up to
  your wiring.
- A USB-to-serial adapter for the first flash (later updates can go over the air).

Software

- [PlatformIO Core](https://docs.platformio.org/en/latest/core/installation/) (needs Python 3). It
  downloads the ESP8266 toolchain on the first build.
- `curl` for the CLI, and `jq` for readable output (optional).
- `nc` or `telnet` to watch the log.
- Optional, for monitoring: Docker with Compose, and a Grafana you can import the dashboard into.
- Optional, for contributors: [`gitleaks`](https://github.com/gitleaks/gitleaks) and
  [`pre-commit`](https://pre-commit.com).

## Install

1. Get the code and create your local secrets file. It is gitignored and must never be committed.

   ```bash
   git clone <repository-url> aquarea && cd aquarea
   cp secrets.env.example secrets.env
   chmod 600 secrets.env
   $EDITOR secrets.env       # DEVICE_PASSWORD (8+ characters) and AQUAREA_HOST
   ```

   `DEVICE_PASSWORD` is compiled into the firmware and is the **initial** access token and setup access
   point password of a blank device; after the first boot the proxy keeps its own settings in flash (see
   [docs/device-settings.md](docs/device-settings.md)). `AQUAREA_HOST` is the proxy's address, used for OTA
   upload and by the CLI. `ACCESS_TOKEN` stays empty until you change the token. The build stops if
   `secrets.env` is missing or still holds the example value.

2. Build.

   ```bash
   pio run                   # builds both environments: esp07 (serial) and esp07_ota
   ```

3. First flash over serial (adapter connected, module in flash mode).

   ```bash
   pio run -e esp07 -t upload
   ```

4. Join your Wi-Fi. Until it has credentials, the proxy opens an access point named `ESP8266_AP`
   (password = `DEVICE_PASSWORD` at first, address `10.1.1.1`; it opens 1 minute after boot when there is
   no connection). Connect to it, open `/setup` on that address (log in as `aquarea` with the access token,
   which is `DEVICE_PASSWORD` at first), enter your network's name and password, and the module connects at
   once (no restart); if that fails, the access point opens again after 1 minute. Give it a fixed address
   in your router and put that address into `AQUAREA_HOST`. The same page changes the access point
   password, the access token and the MQTT broker later; then run `scripts/aquarea.sh token` to replace the
   built-in password with a random token. What happens when the Wi-Fi goes away: [docs/wifi-recovery.md](docs/wifi-recovery.md).

5. Later updates over the air.

   ```bash
   pio run -e esp07_ota -t upload      # address and password come from secrets.env
   ```

## Use

```bash
scripts/aquarea.sh help            # all commands
scripts/aquarea.sh test            # read-only health checks, safe at any time
scripts/aquarea.sh status          # power, mode, temperatures, errors
scripts/aquarea.sh errors H62      # an error code: title, detection rule, what to check
scripts/aquarea.sh sync on          # resync after a power loss (off by default; sync shows its state)
scripts/aquarea.sh state           # every register; changeable ones show their "set key"
scripts/aquarea.sh settings        # the changeable settings: value, limits, age
scripts/aquarea.sh set tank_set 50 # change one (asks first; -y skips, -n prints only)
scripts/aquarea.sh quiet on         # quiet mode on/off (outdoor fan slower), keeps on/off and mode
scripts/aquarea.sh heater on        # heater switch: allow the 3 kW backup heater in heating
nc <AQUAREA_HOST> 23               # live decoded bus log
```

Device settings (see [docs/device-settings.md](docs/device-settings.md)):

```bash
scripts/aquarea.sh config           # network, channel, MQTT (no secrets)
scripts/aquarea.sh wifi <ssid>      # another Wi-Fi network (asks for the password)
scripts/aquarea.sh ap-password      # password of the setup access point
scripts/aquarea.sh mqtt <ip|off> [port] [user]
scripts/aquarea.sh token            # new random access token: checked, saved to secrets.env
scripts/aquarea.sh -n token         # dry run: the curl commands with the secrets masked
```

MQTT and Home Assistant ([docs/mqtt-home-assistant.md](docs/mqtt-home-assistant.md)): set the broker with
`scripts/aquarea.sh mqtt <broker-ip> 1883 <user>`; the entities appear under the device "Aquarea". Commands
from Home Assistant go through the same limits and guards as the HTTP API. `GET /api/state` also lists
the last changes and their source (`"changes"`); writes accept an optional `by=<tag>`.

The CLI reads `AQUAREA_HOST` and the token (`ACCESS_TOKEN`, else `DEVICE_PASSWORD`) from `secrets.env`; the
environment variables `AQUAREA_HOST` and `AQUAREA_TOKEN` (alias `AQUAREA_PASS`) override them.

aquarea-control, the companion web app, is a separate project and another client of this API: it sends the
token as a Bearer and its writes with `by=aquarea-control`, shows the changes made outside it (`"changes"`),
and its Settings -> Proxy tab shows and changes the Wi-Fi, access point password, MQTT and the token (also
the rotation). After
`scripts/aquarea.sh token`, aquarea-control asks for the new token on its Connect to the proxy card; see
[docs/device-settings.md](docs/device-settings.md#changing-the-token). Its own
documentation covers the rest.

Two details about settings:

- Settings are never read from the heat pump. On registers from 128 up a request with value 0 is a
  write of 0, not a read (seen on 131, 135 and 138), so the proxy only shows the values the panel sends
  on the bus. The panel sends a setting when it is changed on the panel, and most of them again when the
  link comes back after an ESP restart (not reliably all of them). Once seen, the values
  are kept in flash (the EEPROM sector, next to the Wi-Fi settings) and in RTC memory, so they survive
  restarts and power loss; `state` shows them as "restored at boot" until the panel sends them again.
  Flash is written only when a setting changes: the first change at once, later ones at most once per
  10 minutes (a tuning session on the panel costs two writes), in the gap after a heat pump reply.
- Only keys in the whitelist can be changed, each within its own limits (`src/control.cpp`). There is
  deliberately no "write any register". The limits are the control panel ranges from the Panasonic
  service manual for WH-SDC03E3E5 / WH-SDC05E3E5 (order no. PAPAMY1209153CE):

  | key | meaning | range |
  |---|---|---|
  | `low_outdoor`, `high_outdoor` | heating curve outdoor points | -15..15 C, low below high |
  | `flow_low`, `flow_high` | flow temperature at those points | 25..55 C, `flow_low` >= `flow_high` |
  | `heat_off_outdoor` | heating stops above this outdoor temperature | 5..35 C |
  | `backup_on` | backup heater allowed below this outdoor temperature | -15..20 C |
  | `cool_set` | cooling flow temperature | 5..20 C |
  | `tank_set` | hot water target (above 51 C only with the tank booster heater) | 40..75 C |
  | `heat_shift` | heat curve shift | -5..5 C |

- Timing guards protect the compressor and the error lockout (service manual 13.1.1 and 16.4). A refused
  command sends nothing and answers HTTP 409 with `"refused":true` and the seconds to wait:
  - power ON is refused for 3 minutes after a power OFF sent through the proxy (the compressor does not
    restart sooner anyway); power OFF is never refused;
  - mode changes are not limited (the panel allows them at any time);
  - `reset_error` works once per 30 minutes, so a script cannot hide a repeating protection fault
    (F16, F20, F23, ... lock out only after several occurrences within 20-30 minutes). H76, the panel
    link error, is exempt. H62 (water flow) needs a power cycle of the indoor unit; a reset does not clear it.

Errors: registers 20 (current) and 24 (last) hold a raw byte. `GET /api/errors` returns both
decoded and the whole error code table of the service manual (16.4: code, title, detection rule,
locations to verify); `GET /api/errors?code=H76` returns one code, and `/api/state` has the decoded pair
under `"error"`. How the raw byte maps to a code is not documented; only the values seen so far are
known (0 = none, 38 = H72, 156 = H76). Any other value is reported as `"code":null` with its raw value:
read the code off the control panel, then in `RAW` in `src/errors.cpp` uncomment that code's
prepared row and put the raw value in it.

Resync after a power loss (off by default, `POST /api/sync?on=1`, kept in flash): after a power cut the
panel re-sends its own power/mode about 5 s after boot, which need not be the last command (tested: the
pump was OFF with quiet, the panel sent ON tank and the pump started). The last power/mode command
(register 144: power, mode, quiet, heater) is kept in flash, and a panel write of 144 in the first
minute after boot reaches the pump but does not replace it (`saved_command` in `GET /api/sync`). When
the option is on, the proxy compares the saved command with the status flags (register 27) and, if they
differ for 2 minutes (30 s in the first 5 minutes after boot), sends it again: at most 3 times,
10 minutes apart, never while an error is active, and the power-on guard (3 min after power off) still
applies. Only the power bit, and the quiet bit while running, are compared: the status mode bits show
what the heat pump is doing right now, not the chosen mode, so a mode alone is never re-sent (it is
restored together with the power bit). `GET /api/sync` and `"sync"` in `/api/state` show the state
(`in_sync`, `mismatch`, `gave_up`, `error_active`, `waiting`, `off`); every step goes to the telnet log.

Monitoring (Prometheus, Grafana, alerts): see [monitoring/README.md](monitoring/README.md).

## Limits and safety

- The proxy is in the signal path. A crash or power loss of the ESP interrupts the connection between the
  control panel unit and the heat pump main board until it restarts; a bypass is not part of this design.
- The HTTP API needs the access token (16-64 characters, changeable without a rebuild): tools send
  `Authorization: Bearer <token>`, browsers log in as user `aquarea` with the token. It is plain HTTP, and
  the telnet log on port 23 has no authentication. Keep the proxy on a trusted network segment, and put TLS
  in front if you expose the API further. OTA upload uses the same token.
- Changing a token makes the old one invalid at once. Every write (`POST /api/config/*` and the control
  writes `/api/power`, `/api/mode`, `/api/quiet`, `/api/heater`, `/api/set`, `/api/reset_error`,
  `POST /api/sync`) also needs the header `X-Aquarea: 1`, else 403, so that a page on another site cannot
  use your browser's saved login (the CLI, `/setup` and aquarea-control send it). Reads need only the token.
- The `/setup` page asks for the same login, but over plain HTTP like everything else here, so the Wi-Fi
  password you enter travels unencrypted on the local network.
- The firmware image contains `DEVICE_PASSWORD` (the initial token of a blank device); treat built
  binaries like secrets, and change the token after the first boot.
- A lost token is recovered with a serial flash erase, see [docs/device-settings.md](docs/device-settings.md).
- Register meanings come from observing a single installation. Settings limits follow the service
  manual for WH-SDC03/05E3E5; check them against your own unit's manual before widening them.

## License

See [LICENSE](LICENSE).
