# Wi-Fi recovery

The proxy sits in the signal path between the control panel and the heat pump, so it is **never restarted
because of Wi-Fi**: a restart would cut that link. Wi-Fi problems are handled by three rules, all
automatic, none needing a person (except a replaced router, see the end).

The radio is one: while the setup access point `ESP8266_AP` and the connection to the router both run, they
share one channel. A normal reconnect scans all channels and would knock the access point's clients off
every time, so the rules below keep the radio on one channel while the access point is open.

## The three rules

1. **Wi-Fi lost while running (no reboot).** Keep reconnecting forever. The access point does **not**
   open. If the network has been gone for 30 minutes, reset only the Wi-Fi part of the chip (not the
   ESP) and keep reconnecting; this repeats every 30 minutes.
2. **Boot, or a new network saved on `/setup`.** Try for 60 seconds. If not connected, open the access
   point **on the last known channel** (channel 1 if none was ever saved). A blank device (no network
   saved yet) takes the same 60 seconds before the access point opens.
3. **Access point open.**
   - Every 20 seconds, reconnect to the saved router **on the access point's channel and to the saved
     router address**, so the access point stays usable. This needs the channel and router address saved
     from an earlier successful connection.
   - Every 5 minutes, one full scan (about 2 seconds, the access point blinks). If it finds the network
     on **another channel**, or the router address is not known, the access point closes, the proxy tries
     for 60 seconds (rule 2), and the new channel is saved on success. If the attempt fails the access
     point opens again, on the new channel.
   - When connected, the access point closes and the proxy is back under rule 1.
   - A saved password that is wrong while the network is visible (a changed router password) is retried
     only on those rhythms, so the access point stays reachable to fix it on `/setup`; the access
     point closes for up to 60 seconds every 5 minutes while the wrong password is saved.

```mermaid
stateDiagram-v2
    [*] --> TRYING: boot, or a new network saved
    TRYING --> CONNECTED: connected
    TRYING --> AP: 60 s without a connection,<br/>open the AP on the last channel (1 if none)
    CONNECTED --> LOST: connection dropped
    LOST --> CONNECTED: reconnected (retries never stop, no AP)
    LOST --> LOST: every 30 min reset the Wi-Fi part only
    AP --> CONNECTED: connected, close the AP
    AP --> AP: every 20 s pinned reconnect<br/>(saved channel and router address)
    AP --> AP: every 5 min full scan
    AP --> TRYING: scan finds the network on another channel<br/>(or the router address is unknown):<br/>close the AP, try for 60 s
    AP --> TRYING: another network saved on /setup
    LOST --> TRYING: another network saved on /setup
    CONNECTED --> TRYING: another network saved on /setup
```

The ESP is never rebooted by any arrow of this diagram. Every wait services the serial bus, so panel and
heat pump keep talking through the proxy while it reconnects (`aquarea_loop_max_ms` shows the longest
loop pass).

## A 30-minute outage, minute by minute

Case 1: the router goes away for 30 minutes and the proxy is **not** rebooted.

| Time | What the proxy does |
|---|---|
| 0:00 | Connection drops. State LOST. No access point. Reconnect attempts start. |
| 0:00 - 0:15 | Keeps trying; the proxy keeps forwarding the panel traffic. |
| 0:15 | The router returns. The next reconnect attempt connects. |
| 0:15 | State CONNECTED, channel and router address saved again. Nothing else to do. |
| (30:00 if it had not returned) | Wi-Fi-only reset, attempts continue; the same every 30 minutes. |

Case 2: the router is down **and** the proxy is rebooted (power cut of both, for example).

| Time | What the proxy does |
|---|---|
| 0:00 | Boot. State TRYING for 60 seconds (rule 2). |
| 1:00 | Not connected: the access point opens on the last saved channel. Pinned reconnects every 20 s. |
| 6:00 and every 5 min | A full scan. The network is not there, so nothing changes. |
| 15:00 | The router returns on the same channel. The next pinned reconnect (within 20 s) connects. |
| 15:00 | The access point closes. State CONNECTED, back under rule 1. |

If the router returned on a **different** channel, the next scan (at most 5 minutes later) finds it,
closes the access point, tries for 60 seconds and saves the new channel.

## Why the access point uses the last channel

Because the one radio serves both, the access point and the reconnect must be on the same channel.
Putting the access point on the channel the router used last lets the pinned reconnect run without
leaving that channel, so the access point's clients are not knocked off while the proxy keeps looking
for the router. When the router comes back as it was, the proxy rejoins without anyone touching it.
The channel is not important for the access point itself (a phone finds it on any channel), so a
stale channel only means the next scan has to find the router somewhere else.

After a network change **without a reboot** the access point opens on the previous network's channel
(the state machine keeps it until the new network connects). Channel 1 is used only after a reboot with no
saved channel (a blank device, or a new network whose connect never succeeded).

The access point opens and closes only in a gap of the heat pump traffic (or after 5 s without replies), because switching the radio mode can stall the serial loop for up to 1 s; the open/close may therefore come one bus cycle late.

## Hidden networks

A hidden network is reconnected on its saved channel and router address, so rules 1 and 3 work for it.
**Finding** a hidden network on a *new* channel does not work: the scan looks for the name, which a hidden
network does not broadcast. If a hidden network changes its channel, the proxy stays in the access point
until you save the network again on `/setup` (or the router goes back to the old channel).

## Replacing the router

The proxy is not meant to follow a replaced router by itself. After you change the router or the Wi-Fi
network:

- If the name and password are the same, reboot the proxy (power cycle it). A boot connects without
  the old router address: it scans for the network and joins it wherever it is now.
- If the name or password changed, join `ESP8266_AP` and enter the new network on `/setup`
  (or use `scripts/aquarea.sh wifi <ssid>` while it is still reachable).

Saving a new network clears the saved channel and router address.

## Watching it

Metrics (see [monitoring](../monitoring/README.md)): `aquarea_wifi_connected`, `aquarea_wifi_ap_open`,
`aquarea_wifi_reconnects_total` (the `AquareaWifiFlapping` alert fires on more than 5 in an hour), `aquarea_wifi_channel`, `aquarea_wifi_rssi_dbm`. The telnet log notes
each step (`wifi: ...`). `scripts/aquarea.sh config` shows the current network, channel, and whether
the access point is open.
