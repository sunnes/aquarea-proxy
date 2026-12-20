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

(Metrics in PostgreSQL instead of Prometheus: see [the variation](#variation-metrics-in-postgresql) below.)

**Dashboards > New > Import > Upload JSON file** and choose
[aquarea-dashboard.json](aquarea-dashboard.json). The `Data source` and `Job` drop-downs at the top pick
your Prometheus and the `aquarea` job. For file provisioning, copy the JSON into the folder of your
dashboards provider (as with your other dashboards).

## What the dashboard shows

[aquarea-dashboard.json](aquarea-dashboard.json) over a day of a running installation (Grafana's kiosk mode;
left in a desktop browser, right on a phone, where the panels stack in the same order):

<p>
<img src="../docs/images/grafana-dashboard-desktop.png" alt="The Aquarea Grafana dashboard over 24 hours in a desktop browser" width="640">
<img src="../docs/images/grafana-dashboard-mobile.png" alt="The same dashboard on a phone" width="160">
</p>

The pictures come from the same panels running over a PostgreSQL copy of the scraped metrics (one row per
series per scrape, `rate()` and `increase()` taken from consecutive samples); with Prometheus the panels and
values are the same.

| Panel | Shows | What to look for |
|---|---|---|
| **Power**, **Mode**, **Compressor** | on/off, the current mode (`aquarea_mode_info`), the compressor frequency | Mode is the label of the series whose value is 1. |
| **Current error**, **Last error** | the error byte, decoded for the common codes (H76, H72) | The current error turns red while a fault is active; the last error stays until a reset or another error. |
| **Data age** | seconds since the freshest value from the heat pump | A few seconds normally; large means no traffic on the bus (the `AquareaNoBusData` alert). |
| **Temperatures** | outdoor, flow, return, tank | Flow above return while the compressor runs; the tank rising during a tank cycle. |
| **Power draw** | electric power by circuit: heating, cooling, tank | Which circuit the heat pump works for, and when. |
| **Compressor frequency and pump level** | compressor Hz (left axis), pump speed level (right axis) | Compressor starts, stops and modulation; the circulation pump speed level. |
| **Settings stored in the heat pump** | the tank target, the cool set temp, the backup heater threshold | Flat lines; a step is a setting change (panel, Home Assistant or the app). |
| **Bus transactions per second** | request/answer pairs between the panel and the heat pump | Steady (about 5.5/s here); a dip is a pause in the panel's polling. |
| **Bus problems (count per interval)** | NAK, no reply, unmatched, serial overflow per side, dropped frames | Occasional single spikes are normal; a run of them is the `AquareaBusProblems` alert. |
| **Forwarded bytes per second** | bytes forwarded in each direction | Both directions flat and similar; zero means the proxy stopped forwarding. |
| **Proxy health: free heap and Wi-Fi** | free heap (left axis), Wi-Fi RSSI (right axis) | Free heap staying above 12000 bytes (`AquareaLowMemory`); RSSI around -40 to -50 dBm is a good link. |
| **Uptime** | seconds since the proxy booted | A drop to zero is a reboot (`AquareaProxyRebooted`); the counters restart from 0 then. |

## Variation: metrics in PostgreSQL

Without a Prometheus server, any scraper that reads `/metrics` and stores one row per series per scrape in
PostgreSQL works too. [aquarea-dashboard-postgres.json](aquarea-dashboard-postgres.json) is a second dashboard
for that case, built around temperatures: the current values as tiles, all temperatures together and one by
one, the settings stored in the heat pump, power by circuit, the compressor, power on and defrost, Wi-Fi and
data age, and an errors timeline. It expects this table, with the proxy's rows under `source = 'aquarea'`:

```sql
CREATE TABLE samples (
    time   timestamptz      NOT NULL,
    source text             NOT NULL,   -- the scrape target's name: 'aquarea'
    metric text             NOT NULL,   -- e.g. aquarea_tank_temperature_celsius
    labels jsonb            NOT NULL DEFAULT '{}',   -- e.g. {"kind": "current"}
    value  double precision NOT NULL
);
CREATE INDEX samples_source_metric_time ON samples (source, metric, time DESC);
```

Add a **PostgreSQL** data source for that database with the UID `prometheus-postgres` (the dashboard names it
directly), or import a copy with your UID:

```bash
sed 's/"prometheus-postgres"/"your-datasource-uid"/g' monitoring/aquarea-dashboard-postgres.json > /tmp/aquarea-pg.json
```

Grafana's user for that data source needs only `SELECT` on `samples`. A 30 s scrape interval is enough for
these panels; keep the table small with a periodic `DELETE FROM samples WHERE time < now() - interval '90 days'`.

<p>
<img src="../docs/images/grafana-postgres-dashboard-desktop.png" alt="The PostgreSQL variation of the Aquarea dashboard over 24 hours in a desktop browser" width="640">
<img src="../docs/images/grafana-postgres-dashboard-mobile.png" alt="The same dashboard on a phone" width="160">
</p>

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
