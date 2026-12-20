# Monitoring the Aquarea proxy with Prometheus and Grafana

The proxy serves Prometheus metrics at `http://<proxy-ip>/metrics` (access token as a Bearer
token: `ACCESS_TOKEN` from `secrets.env`, or `DEVICE_PASSWORD` until the token has been changed).
Quick look from a terminal:

```bash
scripts/aquarea.sh metrics               # everything
scripts/aquarea.sh metrics temperature   # only the lines containing "temperature"
```

## 1. Prometheus

First set the proxy address in [prometheus.yml](prometheus.yml) (`targets`) and give Prometheus the
access token through a gitignored file (it is never written into the config). Before the first token
change, the token is `DEVICE_PASSWORD`:

```bash
sed -n 's/^DEVICE_PASSWORD=//p' secrets.env | tr -d '\n' > monitoring/aquarea_password   # from the repo root
```

`monitoring/aquarea_password` is a gitignored local file; the Prometheus container runs as user `nobody`, so
the file must stay readable by it (the CLI writes it with mode 0644, unlike `secrets.env`, which stays 0600).

`scripts/aquarea.sh token` writes this file itself (with the new token) every time it changes the
token. The old token stops working at once. Prometheus re-reads the credentials file, but if the
target goes `DOWN` with a 401, reload it, or with the compose file run
`docker compose restart prometheus`.

Already have one? Copy the `aquarea` job from [prometheus.yml](prometheus.yml) into your config
and reload. Otherwise run the one in [docker-compose.yml](docker-compose.yml):

```bash
cd monitoring && docker compose up -d      # Prometheus on http://localhost:9090
```

Check **Status > Targets**: the `aquarea` job must be `UP`. Query `aquarea_outdoor_temperature_celsius`
to see the first value. Optional alert rules: [alerts.yml](alerts.yml) (`rule_files: ["alerts.yml"]`): `AquareaProxyDown` (no scrape for 2 minutes), `AquareaNoBusData` (no fresh value from the heat pump for a minute), `AquareaHeatPumpError` (names the error code and title), `AquareaBusProblems` (more than 5 NAK / unanswered / unmatched in 15 minutes), `AquareaProxyRebooted`, `AquareaMqttDown` (`aquarea_mqtt_connected` is 0 for 10 minutes; quiet while MQTT is off), `AquareaLowMemory` (free heap below 12000 bytes for 10 minutes), `AquareaWifiFlapping` (more than 5 Wi-Fi reconnects in an hour) and `AquareaLoopSlow` (`aquarea_loop_max_ms` above 100 ms for 5 minutes). There is no "access point open" alert: the access point is open only while the proxy cannot be scraped, so `AquareaProxyDown` covers it.

## 2. Grafana data source

In Grafana: **Connections > Data sources > Add > Prometheus**, URL = where Grafana reaches Prometheus
(for example `http://prometheus:9090`). With file provisioning use
[grafana-datasource.yml](grafana-datasource.yml).

## 3. Import the dashboard

**Dashboards > New > Import > Upload JSON file** and choose
[aquarea-dashboard.json](aquarea-dashboard.json). The `Data source` and `Job` drop-downs at the top pick
your Prometheus and the `aquarea` job. For file provisioning, copy the JSON into the folder of your
dashboards provider (as with your other dashboards).

## Metrics

| Metric | Meaning |
|---|---|
| `aquarea_power_on`, `aquarea_mode_info{mode}`, `aquarea_status_flags` | on/off, operating mode, raw flags |
| `aquarea_quiet_on`, `aquarea_heater_switch_on` | quiet mode (status flags), heater switch (last command, register 144) |
| `aquarea_resync_enabled`, `aquarea_resync_mismatch`, `aquarea_resync_gave_up`, `aquarea_resync_sent_total` | resync after a power loss (see the [README](../README.md#use)) |
| `aquarea_{outdoor,flow,return,tank}_temperature_celsius` | temperatures |
| `aquarea_compressor_frequency_hertz`, `aquarea_pump_speed_level`, `aquarea_defrost_active` | heat pump activity |
| `aquarea_power_watts{circuit}` | electric power: heating, cooling, tank |
| `aquarea_error_code{kind}` | current / last error, raw byte (0 = none, 156 = H76, 38 = H72) |
| `aquarea_error_info{kind,code,title}` | the same error decoded (code `unknown` for a raw value not mapped yet) |
| `aquarea_setting_celsius{setting}` | settings stored in the heat pump (tank target, cool set, ...) |
| `aquarea_register_raw{register,name}` | every register seen, raw (also the not-yet-understood ones) |
| `aquarea_bus_*_total` | bus health counters: bytes, valid frames, forwarded bytes, transactions, sets, NAK, no reply, unmatched, serial overflow, dropped frames |
| `aquarea_forwarding_enabled` | 1 while the proxy forwards between panel and heat pump |
| `aquarea_data_age_seconds` | age of the freshest value; large = no traffic from the heat pump |
| `aquarea_mqtt_connected`, `aquarea_mqtt_reconnects_total`, `aquarea_mqtt_commands_total{result}` | MQTT link and commands (`ok`, `refused`, `failed`, `busy`, `rejected`); omitted while MQTT is off, see [MQTT](../docs/mqtt-home-assistant.md) |
| `aquarea_loop_max_ms` | longest main loop pass in the last 1-2 minutes (alert above 100 ms) |
| `aquarea_loop_section_max_ms{section}` | the same per loop section (`ota`, `http`, `bus`, `wifi`, `setup`, `telnet`, `persist`, `settings`, `resync`, `mqtt`): shows which part makes a pass slow |
| `aquarea_wifi_connected`, `aquarea_wifi_ap_open`, `aquarea_wifi_reconnects_total`, `aquarea_wifi_channel` | Wi-Fi link, setup access point, reconnects since boot, channel (0 = none); see [Wi-Fi recovery](../docs/wifi-recovery.md) |
| `aquarea_uptime_seconds`, `aquarea_free_heap_bytes`, `aquarea_wifi_rssi_dbm` | the proxy itself (RSSI omitted while there is no signal value) |

Notes:
- Values change slowly and the panel polls each register about every 4 s, so a 15 s scrape interval is plenty.
- The counters restart from 0 when the proxy reboots; Prometheus handles that in `rate()` and `increase()`.
- A scrape takes a few milliseconds of the proxy's time; the bus keeps being served between the chunks of the answer.
