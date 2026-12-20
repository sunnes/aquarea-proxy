# Device settings and the access token

The proxy keeps its own settings in flash: the Wi-Fi network, the password of the setup access point, the
access token and the MQTT broker. They are changed on the `/setup` page or with `scripts/aquarea.sh`, no
rebuild or flash needed. This page says what each secret is for, what happens on the first boot after
the upgrade, how to change each one, and how to get back in when the token is lost.

For what the proxy does when the Wi-Fi is gone, see [wifi-recovery.md](wifi-recovery.md).

## What is stored and where it is used

| Setting | Rules | Used for | Where else it lives |
|---|---|---|---|
| Wi-Fi network name and password | one network; open network needs an explicit choice | the proxy's connection to your router | flash only |
| Last channel and router address | written on every successful connect, cleared when the network is changed | [Wi-Fi recovery](wifi-recovery.md) | flash only |
| Setup access point password | 8-63 characters (WPA2), separate from the token | joining the fallback access point `ESP8266_AP` | flash only |
| Access token | 16-64 printable ASCII characters, no spaces, no `"` `'` or backtick | HTTP API, `/setup`, `/metrics`, OTA upload | `secrets.env` (`ACCESS_TOKEN`), `monitoring/aquarea_password`, aquarea-control (only in its database, sealed; you enter it on its Settings page) |
| MQTT broker address, port, user, password | address empty = MQTT off | MQTT ([mqtt-home-assistant.md](mqtt-home-assistant.md)) | flash only |
| `DEVICE_PASSWORD` | compiled into the firmware | initial token and initial access point password of a blank device | `secrets.env` |

Saved passwords are never shown back: `GET /api/config` only says whether each secret is set.

How the token is sent:

- Tools (the CLI, Prometheus, aquarea-control) send `Authorization: Bearer <token>`.
- Browsers log in with user `aquarea` and the token as the password (Basic), because they cannot send a
  bearer header.
- OTA upload uses the token as its password. The new password applies at once, without a restart.
  `pio run -e esp07_ota -t upload` reads `ACCESS_TOKEN` from `secrets.env` and falls back to
  `DEVICE_PASSWORD`.

All of it travels over plain HTTP; see [Limits and safety](../README.md#limits-and-safety).

## First boot after the upgrade

Nothing needs to be done, and nothing breaks:

- The Wi-Fi network saved by the old firmware is kept.
- `DEVICE_PASSWORD` becomes the initial access token and the initial access point password, so
  the CLI, Prometheus and the old logins keep working. The saved registers and the resync setting are
  untouched.
- If the saved settings block is damaged, the proxy falls back to the same: Wi-Fi from the old
  location if it is still there, token and access point password = `DEVICE_PASSWORD`.
- After this, `DEVICE_PASSWORD` is only the starting value of a blank device. Changing it in
  `secrets.env` and reflashing does not change a proxy that already has its settings.

Then check once, after upgrading:

- `scripts/aquarea.sh config` shows your network and the proxy is reachable.
- Prometheus is still `UP` (its job now sends the token as a bearer; see [monitoring](../monitoring/README.md)).
- Change the token (below) so it is no longer the password built into the firmware image.
- Change the access point password (`scripts/aquarea.sh ap-password`): it starts as `DEVICE_PASSWORD`,
  which is inside the firmware image too.

Going back: flashing an older firmware loses the settings block (older firmware commits only 512 bytes of
flash). Upgrading again then resets the token, access point password and MQTT to the `DEVICE_PASSWORD` defaults.

## Changing a setting

The CLI needs the current token (from `secrets.env` or `AQUAREA_TOKEN`). Every `config` write also sends
the header `X-Aquarea: 1`, which the proxy requires on `POST /api/config/*` (and on the control writes
such as `/api/power`) so that a web page on another site cannot change the settings with your browser's
saved login; the CLI and the `/setup` page do it for you, and your own scripts must too.

| Setting | `/setup` page | CLI |
|---|---|---|
| Show (no secrets) | the page loads the current values | `scripts/aquarea.sh config` |
| Wi-Fi | "Wi-Fi network" form | `scripts/aquarea.sh wifi <ssid>` (asks for the password; `wifi -o <ssid>` for an open network) |
| Access point password | "Access point password" form | `scripts/aquarea.sh ap-password` (asks twice) |
| Access token | "Access token" form | `scripts/aquarea.sh token [new]` |
| MQTT | "MQTT" form | `scripts/aquarea.sh mqtt <ip\|off> [port] [user]` (asks for the password) |

The CLI asks for passwords without echo and sends them as form fields in the request body, never in the
URL. `scripts/aquarea.sh -n ...` prints the curl commands with the token and passwords masked and
changes nothing. Each change is written to flash at once and noted on the telnet log (without the secret).

Rules per setting:

- **Wi-Fi.** The proxy goes offline for up to a minute while it connects to the new network. If it
  cannot, it opens `ESP8266_AP` after 1 minute, see [wifi-recovery.md](wifi-recovery.md). A Wi-Fi change clears the
  saved channel and router address. An empty password keeps the saved one only when the network name
  is unchanged. The network name has 1-32 characters, a password 8-64. An open network needs the "open network" box or `open=1` (the CLI's `-o`).
- **Access point password.** 8-63 characters (spaces allowed). A change applies the next time the access point opens
  (it is not closed and reopened for it).
- **Access token.** 16-64 printable ASCII characters; no spaces and none of `"` `'` backtick (the CLI and the build strip quotes from secrets). See the next section.
- **MQTT.** An empty port, user or password field means "keep what is saved". The broker address
  must be an IPv4 address (a name is not accepted); `off` switches MQTT off and keeps the other fields.
  A saved MQTT user cannot be cleared yet (only replaced).

A forgotten access point password is not a lockout: change it again with the token, or read it back:

```
GET /api/config/ap_password   ->   {"password":"<access point password>"}
```

Only the current token is accepted (as for every `/api/config` read). The answer carries `Cache-Control: no-store`
and the password is never written to the telnet log; an empty string means none is set. aquarea-control uses this for its Reveal button.

## Changing the token

```bash
scripts/aquarea.sh token            # a random 32-character token; or: scripts/aquarea.sh token <your token>
```

It does this, in order:

1. Sends the new token to the proxy (authenticated with the current one).
2. Checks that `GET /api/state` works with the **new** token. If not, it changes no file and
   prints the new token so it is not lost.
3. Writes `ACCESS_TOKEN=` into `secrets.env` (the previous file is kept as `secrets.env.bak`) and
   the token into `monitoring/aquarea_password`.

The old token stops working **at once**. The CLI ends with: "aquarea-control will ask for the new token: enter
it on the Connect to the proxy card."

Test: `scripts/test_token.sh` (local stub server, no real proxy).

Right after a change, everything that still holds the old token fails with 401 until it is updated:

- aquarea-control asks for the new token on its Connect to the proxy card; enter it there (the app keeps the token only in its database);
- let Prometheus pick up `monitoring/aquarea_password` (see [monitoring](../monitoring/README.md));
- anything else that calls the API (CLI via `ACCESS_TOKEN` in `secrets.env`, OTA, scripts, Home Assistant REST sensors) gets the new token.

Changing settings (`/api/config/*` writes) needs the current token. Nothing is lost if a tool is late: the new token is in `secrets.env`.

## Lost token: recovery by flash erase

There is no reset button and no "forgot token" mode. If the token is lost and `secrets.env` and
`monitoring/aquarea_password` do not have it, erase the flash over serial. This resets **all** settings (Wi-Fi,
access point password, token, MQTT) and the saved register values to the built-in values, so the proxy
starts like a new device: token and access point password = `DEVICE_PASSWORD` from the firmware you flash, and
`ESP8266_AP` opens (after 1 minute) for you to enter the Wi-Fi again.

```bash
pio run -e esp07 -t erase        # the ESP in flash mode on the USB-to-serial adapter
pio run -e esp07 -t upload       # flash the firmware again
```

Then join `ESP8266_AP` with `DEVICE_PASSWORD`, open `/setup` and set the Wi-Fi (the README install
step 4). The proxy is out of the signal path while it is being flashed, as for any firmware update over serial.
