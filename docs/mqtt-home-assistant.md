# MQTT and Home Assistant

The proxy can publish its state to an MQTT broker and take commands from it. Home Assistant finds the
heat pump by itself (MQTT discovery) and shows it as one device, "Aquarea" (Panasonic, WH-SXC12F9E8).
MQTT is a second front end next to the HTTP API: both go through the same `Commands` and `Control`
code, so the same limits and timing guards apply.

MQTT is off until a broker address is set. With it off nothing below happens and the MQTT metrics are
not exported.

## Setup

1. Run a broker that Home Assistant uses, for example the Mosquitto add-on. The proxy takes the broker's
   **IP address** (no DNS name), default port 1883, plain TCP without TLS.
2. In Home Assistant create a user for the proxy, for example `aquarea-proxy` (the add-on's login list).
3. Give the proxy the broker (it asks for the password):

   ```bash
   scripts/aquarea.sh mqtt <broker-ip> 1883 aquarea-proxy
   ```

   or fill in the MQTT fields on the proxy's `/setup` page. The proxy connects at once. Switch it off
   again with `scripts/aquarea.sh mqtt off`. See [device-settings.md](device-settings.md).
4. Add the access rules below to the broker.
5. The entities appear in Home Assistant under the device "Aquarea". If they do not, check the proxy's
   telnet log (`nc <proxy-ip> 23`) for `mqtt:` lines.

### Broker access rules

Only Home Assistant may send commands. The proxy's own user must not be able to write `aquarea/set/#`,
and nobody else may. This is an **example to adapt**, for the Home Assistant Mosquitto add-on.

**Warning: once an `acl_file` is active, Mosquitto denies every user that is not listed.** Home Assistant's
own MQTT user and every other client (other add-ons, Zigbee bridges, ...) lose access unless the file
grants it. Write the whole file before restarting the add-on, and keep the add-on log open.

```
# Home Assistant itself and the add-ons that use MQTT: everything
user homeassistant
topic readwrite #

user addons
topic readwrite #

# the proxy: writes aquarea/# except aquarea/set/#, reads the commands and Home Assistant's status
user aquarea-proxy
topic write aquarea/status
topic write aquarea/state/#
topic write aquarea/result
topic write homeassistant/+/aquarea/#
topic read aquarea/set/#
topic read homeassistant/status

# other tools that only watch (add one block per user)
user <read-only-user>
topic read aquarea/#
topic read homeassistant/#
```

Only the users with `readwrite #` can write `aquarea/set/#`. Keep your other users' lines too: a user not
in the file gets nothing.

Loading it in the add-on:

1. Add-on **Configuration**, option `customize`: `active: true`, `folder: mosquitto`.
2. Save the ACL above as `/share/mosquitto/aquarea.acl`.
3. Create `/share/mosquitto/aquarea.conf` containing `acl_file /share/mosquitto/aquarea.acl`.
4. Restart the add-on.

Check it:

- The add-on log shows denied publishes and subscribes (a typo shows up as Home Assistant or the proxy
  being denied).
- `mosquitto_pub -h <broker-ip> -u <read-only-user> -P <password> -t aquarea/set/power -m OFF` must be
  refused (no change at the heat pump; the broker drops it), and the same as `aquarea-proxy` must be too.
- Home Assistant still shows the Aquarea entities and can change them.

The exact syntax and user names depend on your broker and add-on version. The access token protects the
HTTP API; the broker rules protect the MQTT side, and the proxy itself cannot tell who published a command.

## Topics

`aquarea` is the fixed prefix. Values are plain text, so any MQTT tool can read them.
Payloads of state topics are retained, QoS 0.

| Topic | Payload |
|---|---|
| `aquarea/status` | `online` / `offline` (retained; `offline` is the last will) |
| `aquarea/state/power` | `ON` / `OFF` (what the heat pump does, from its status flags) |
| `aquarea/state/mode` | `heat`, `cool`, `tank`, `heat+tank`, `cool+tank`, `auto`, `auto+tank` |
| `aquarea/state/quiet`, `heater` | `ON` / `OFF` |
| `aquarea/state/<setting key>` | integer °C; not published until the value is known. Keys: `low_outdoor`, `high_outdoor`, `flow_low`, `flow_high`, `heat_off_outdoor`, `backup_on`, `cool_set`, `tank_set`, `heat_shift` |
| `aquarea/state/outdoor_temp`, `flow_temp`, `return_temp`, `tank_temp` | integer °C |
| `aquarea/state/compressor_hz`, `pump_speed` | integer |
| `aquarea/state/heat_power_w`, `cool_power_w`, `tank_power_w` | integer W |
| `aquarea/state/defrost` | `ON` / `OFF` |
| `aquarea/state/error`, `last_error` | code (`H76`), `none`, or `raw <n>` for a value not in the table |
| `aquarea/state/sync` | `ON` / `OFF` (resync after a power loss enabled) |
| `aquarea/state/sync_state` | `in_sync`, `mismatch`, ... as in `/api/sync` |
| `aquarea/state/last_change` | JSON of the newest [change log](#the-change-log) entry, `{}` before the first |
| `aquarea/result` | JSON answer to each command, not retained: `{"key":"tank_set","value":"50","ok":true,"refused":false,"message":"..."}` |
| `aquarea/set/<key>` | commands, below |

Publishing rules:

- A topic is published when its value changes, at most once every 10 s per topic. `power`, `mode`,
  the switches, the errors and `last_change` go out at once.
- Everything is published again after every (re)connect, when Home Assistant announces `online` on
  `homeassistant/status` (after its restart), and every 10 minutes.
- A value that becomes unknown is not published, so Home Assistant keeps the last one; if the proxy is
  gone, `aquarea/status` turns every entity unavailable.
- Publishing pauses while free heap is below 8 KB (a line in the telnet log, at most one a minute).

## Entities

Home Assistant gets them from retained config messages under
`homeassistant/<component>/aquarea/<key>/config`, published at connect and again when Home Assistant
says `online`. All use `aquarea/status` for availability.

| Component | Entities |
|---|---|
| switch | Power, Quiet mode, Backup heater, Resync (a configuration entity) |
| select | Mode (all seven modes) |
| number | every whitelisted setting, with the limits of `Control`, step 1, °C, entered in a box |
| button | Reset error |
| sensor | outdoor, flow, return and tank temperature; compressor frequency; pump speed; heating, cooling and tank power (W); error; last error; sync state; last change (diagnostic) |
| binary_sensor | Defrost |

Notes:

- `heat_shift` has the unit °C but no temperature device class: it is a shift, and Home Assistant
  would convert it between °C and °F like an absolute temperature.
- The "last change" sensor shows `source key new` (for example `panel tank_set 50`); the whole entry is
  in its attributes. The topic carries `{}` until the first change; the sensor then shows nothing (unknown), because its template reads `source`, `key` and `new`.
- The cross-checks between the heating-curve values (`flow_low` not above `flow_high`, `low_outdoor`
  below `high_outdoor`) are not known to Home Assistant. The proxy refuses a bad value and says so on
  `aquarea/result` and in the telnet log.

## Commands

Publish to `aquarea/set/<key>`. The payload must be exactly one of:

| Key | Payload |
|---|---|
| `power`, `quiet`, `heater`, `sync` (resync; the key is `sync`) | `ON` or `OFF` |
| `mode` | one of the seven mode names above |
| `reset_error` | `PRESS` |
| a setting key (`tank_set`, `heat_shift`, ...) | an integer, `-?[0-9]{1,3}`: no space, no `+`, no decimals |

### Command safety

- **Exact payloads only.** `on`, ` 50`, `50.0`, an empty payload, 64 bytes or more, an unknown key, or
  `PRESS` on a setting are rejected: the reason goes to `aquarea/result` and the telnet log and nothing
  is sent to the heat pump.
- **Retained messages on `aquarea/set/#` are ignored** (answered as rejected with the text `retained ignored`, logged), so an old
  retained command cannot run again after every reconnect. The proxy connects with a clean session
  and QoS 0, so the broker holds nothing for it while it is away.
- **Limits and guards are `Control`'s, the same as HTTP**: the whitelist, each setting's range, the
  heating-curve cross-checks, the 3-minute guard on switching power on after off, and 30 minutes between
  error resets. A refusal is reported on `aquarea/result` with `"refused":true`.
- **0 °C cannot be written to `low_outdoor`, `high_outdoor` and `backup_on`.** The protocol reads a request of 0
  as a query, so `Control` refuses 0 for those settings (`heat_shift` is the exception: 0 is a
  real write there). Home Assistant still offers 0 inside their range, but writing it is answered
  `"refused":true`, logged as `refused` and counted as `refused`; nothing is sent. (Over HTTP the same
  request is still answered 502 as before.)
- **At most 4 commands wait in the queue.** More are dropped and answered `busy`. Commands still queued
  when the connection drops are dropped too (counted as busy and logged), never run later.

```mermaid
sequenceDiagram
    participant HA as Home Assistant
    participant B as Broker
    participant M as Mqtt (callback)
    participant Q as Queue (4)
    participant L as Mqtt::poll in loop()
    participant K as Commands
    participant C as Control
    participant H as Heat pump

    HA->>B: aquarea/set/tank_set = 50
    B->>M: message (not retained)
    M->>Q: copy, nothing else
    L->>Q: take one entry per loop pass
    L->>L: strict parse (exact payload)
    L->>K: run(mqtt, tank_set, 50)
    K->>C: setSetting (limits, guards)
    C->>H: request in an idle slot, check the echo
    H-->>C: reply
    C-->>K: ok / refused / failed
    K-->>L: result, logged as source "mqtt" in the change log
    L->>B: aquarea/result {"ok":true,...}
    L->>B: aquarea/state/tank_set = 50 (when the register is read back)
    B->>HA: result and new state
```

## The change log

The proxy keeps the last 16 changes in RAM, with their source: settings, power, mode, quiet, heater, `sync`
(the resync switch), `reset_error`, and also the attempts that were refused or failed (see `result`).
They are in `GET /api/state` as `"changes":[...]`, oldest first, so a client such as aquarea-control sees
what was changed outside it. The newest one is also `aquarea/state/last_change`. A reboot empties the log.

```json
{"seq":12,"age_s":30,"source":"mqtt","key":"tank_set","old":"45","new":"50","result":"ok","count":1}
```

| Source | Meaning |
|---|---|
| `panel` | the control panel wrote it (seen on the bus). A panel write of register 144 is logged as one entry per field that changed, keyed `power`, `mode`, `quiet`, `heater`, with the same text as HTTP and MQTT use (`on`/`off`, or a mode name such as `heat+tank`); other panel writes use the setting key, `reset_error` or `reg<N>`. A panel write is recorded only when it changes the value or the heat pump answers differently: the boot-time re-push of unchanged settings, and a first sighting with an unknown old value, are not recorded |
| `mqtt` | a command from Home Assistant, as `power`, `mode`, `quiet`, `heater`, `sync`, `reset_error` or the setting key |
| `http`, `http/<by>` | the HTTP API; a write can carry `by=<tag>` (1-16 characters of `a-z 0-9 -`, otherwise 400). The CLI sends `by=cli`; shown as `http/cli` |
| `resync` | the resync after a power loss: one entry per field the re-sent command changes relative to the status the heat pump shows (`power`, `mode`, `quiet`, `heater`) |

Repeats of the same change (same source, key, new value, result) within 5 minutes fold into one entry
with a `count`. A panel write that the heat pump answered differently is logged with result `failed`:
`old` is what the panel asked for, `new` what the heat pump answered; this is decided per field, so a panel write
of register 144 where only quiet was answered differently gives `failed` for `quiet` only. Results are `ok`, `refused`
(a rule stopped it and nothing was sent, including a value outside the range or 0 where 0 is not writable) and `failed`
(sent, the bus exchange did not succeed). The same control has one key and one text whatever the source, so a panel
and a Home Assistant change of `power` fold and compare. The telnet log gets one `change:` line for each HTTP
change and `mqtt:` lines for MQTT ones.
`/api/state` is sent in chunks because of the longer answer; its other fields are unchanged.

## When the broker is down

The heat pump does not depend on MQTT. Connecting and sending never wait inside `loop()`, so the bus
keeps being forwarded and answered; `aquarea_loop_max_ms` is meant to stay under 100 ms (`AquareaLoopSlow` alerts above that).

- Reconnect attempts: after 5 s, doubling to 5 minutes, each wait +-20 % (random). A connection that
  stayed up for 60 s resets the wait to 5 s when it drops (a broker restart is retried after 5 s); a
  shorter one keeps doubling. A Wi-Fi reconnect or new MQTT settings also start again at 5 s.
- A broker that accepts the TCP connection but never answers CONNECT is given up after 10 s.
- Commands queued at a disconnect are dropped. States are published in full on the next connect.
- While disconnected, Home Assistant shows the entities as unavailable (`aquarea/status` = `offline`,
  from the broker's last will).

## Monitoring

| Metric | Meaning |
|---|---|
| `aquarea_mqtt_connected` | 1 while connected |
| `aquarea_mqtt_reconnects_total` | reconnects since boot (not the first connect) |
| `aquarea_mqtt_commands_total{result}` | `ok`, `refused`, `failed`, `busy` (queue full or dropped), `rejected` (malformed or retained) |
| `aquarea_loop_max_ms` | longest main loop pass in the last 1-2 minutes |
| `aquarea_loop_section_max_ms{section=…}` | the same per loop section: ota, http, bus, wifi, setup, telnet, persist, settings, resync, mqtt |

The MQTT metrics are omitted while MQTT is off. Alerts in [monitoring/alerts.yml](../monitoring/alerts.yml):
`AquareaMqttDown` (not connected for 10 minutes), `AquareaLoopSlow`, `AquareaLowMemory`.

## Limits

- The client id is `aquarea`; with two proxies on one broker the second would knock out the first.
- No TLS and no DNS: the broker is an IP address on your network, like the HTTP API.
