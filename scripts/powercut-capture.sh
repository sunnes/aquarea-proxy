#!/usr/bin/env bash
# Record what happens on the bus across a power cut, for the register 144 question:
# after power returns, does the panel write 144 itself, and with which value?
#
# Usage: scripts/powercut-capture.sh [outdir]      stop with Ctrl-C
# Writes <outdir>/telnet.log (the telnet event log, reconnected automatically) and
# <outdir>/state.log (one line every 3 s: uptime, register 144 and 27 with age and "restored").
# Settings as for scripts/aquarea.sh: AQUAREA_HOST, and the access token AQUAREA_TOKEN (alias AQUAREA_PASS),
# else ACCESS_TOKEN, else DEVICE_PASSWORD from secrets.env.
set -u
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
secret() { [ -f "$ROOT/secrets.env" ] || return 0; sed -n "s/^$1=//p" "$ROOT/secrets.env" | head -1 | tr -d "\"'"; }
HOST="${AQUAREA_HOST:-$(secret AQUAREA_HOST)}"
TOKEN="${AQUAREA_TOKEN:-${AQUAREA_PASS:-$(secret ACCESS_TOKEN)}}"
[ -n "$TOKEN" ] || TOKEN="$(secret DEVICE_PASSWORD)"
[ -n "$HOST" ] && [ -n "$TOKEN" ] || { echo "AQUAREA_HOST / access token not set (secrets.env)" >&2; exit 1; }
command -v jq >/dev/null || { echo "jq is required" >&2; exit 1; }
OUT="${1:-powercut-$(date +%Y%m%d-%H%M%S)}"
mkdir -p "$OUT"
echo "capturing to $OUT/ (Ctrl-C to stop)"

ts() { while IFS= read -r l; do printf '%s %s\n' "$(date +%H:%M:%S)" "${l%$'\r'}"; done; }

# telnet log, reconnecting while the proxy is down
( while true; do
    nc -d "$HOST" 23 2>/dev/null | ts >>"$OUT/telnet.log"
    echo "$(date +%H:%M:%S) -- telnet disconnected" >>"$OUT/telnet.log"
    sleep 1
  done ) &
TPID=$!
trap 'kill $TPID 2>/dev/null; pkill -P $TPID 2>/dev/null; echo; echo "saved in $OUT/"; exit 0' INT TERM

# state poll
while true; do
  # the token goes in a curl config on stdin, not on the command line (visible in ps)
  j=$(curl -s --max-time 3 -K - "http://$HOST/api/state" <<<"header = \"Authorization: Bearer ${TOKEN//\\/\\\\}\"")
  if [ -n "$j" ]; then
    line=$(jq -r 'def r(k): if .registers[k] then "\(.registers[k].text) age=\(.registers[k].age_s)s\(if .registers[k].restored then " RESTORED" else "" end)" else "unknown" end;
                  "up=\(.uptime_s)s  #144 \(r("144"))  |  #27 \(r("27"))  |  #20 \(r("20"))  |  sync=\(.sync.state)"' <<<"$j" 2>/dev/null)
  else
    line="-- no answer"
  fi
  echo "$(date +%H:%M:%S) $line" | tee -a "$OUT/state.log"
  sleep 3
done
