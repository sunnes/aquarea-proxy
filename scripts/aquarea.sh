#!/usr/bin/env bash
# Command line tester for the Aquarea proxy HTTP API.
# Usage: scripts/aquarea.sh [-y] [-n] <command> [args]      (see "help")
set -uo pipefail

# Settings: environment variables win, else secrets.env in the repo root (gitignored,
# see secrets.env.example). There are no built-in defaults.
SECRETS_FILE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)/secrets.env"
secret() {   # secret KEY -> value from secrets.env (nothing if missing); the file is parsed, not sourced
  [ -r "$SECRETS_FILE" ] || return 0
  sed -n "s/^$1=//p" "$SECRETS_FILE" | head -1 | tr -d "\"'"
}
HOST="${AQUAREA_HOST:-$(secret AQUAREA_HOST)}"
# The access token: AQUAREA_TOKEN (alias AQUAREA_PASS) wins, else ACCESS_TOKEN, else DEVICE_PASSWORD
# (the token a device has until the first 'token' change).
TOKEN="${AQUAREA_TOKEN:-${AQUAREA_PASS:-$(secret ACCESS_TOKEN)}}"
[ -n "$TOKEN" ] || TOKEN="$(secret DEVICE_PASSWORD)"
REPO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
YES=0                                      # -y : do not ask before changing anything
DRY=0                                      # -n : only print the curl commands

usage() {
  cat <<USAGE
Aquarea proxy tester  (host: ${HOST:-not set})

  status                compact summary: power, mode, temperatures, power draw, errors
  state                 power, control status and all decoded registers; the last column
                        shows the key to use with 'set' for changeable settings
  metrics [text]        the Prometheus metrics (optionally only lines containing <text>)
  read <reg>            read one status register (< 128) from the heat pump; registers from 128
                        up are refused, because there a request with value 0 writes 0
  on | off              heating on / off          (changes the heat pump!)
  mode <name>           operating mode, keeps on/off. Names: heat cool auto tank
                        heat+tank cool+tank auto+tank   ('auto' is inferred, see notes)
  quiet on|off          quiet mode (outdoor fan slower), keeps on/off and mode  (changes the heat pump!)
  heater on|off         heater switch: allow the 3 kW backup heater in heating  (changes the heat pump!)
  sync [on|off]         resync to the last command after a power loss: show, or enable/disable
  settings              settable temperatures as last seen on the bus: value, limits, age
  set <key> <value>     change a setting (see 'state'/'settings' for keys), e.g. set tank_set 50 (changes the heat pump!)
  errors [code]         current/last error and the service manual error table; with a code
                        (e.g. errors H62) its detection rule and what to check
  reset-error           clear the error           (changes the heat pump!)
  test                  read-only checks, safe to run any time
  test-power            guided cycle: ON -> verify -> OFF -> verify (asks first)
  test-mode [name]      guided: switch to <name> (default: heat<->tank), verify, switch back
  test-modes            guided: walk through ALL modes and restore the start mode (unit must be OFF)
  config                show the device settings (no secrets): Wi-Fi network, channel, MQTT
  wifi [-o] <ssid>      join another Wi-Fi network (asks for the password; -o: open network, no password)
  ap-password           change the password of the setup access point (asks twice)
  mqtt <ip|off> [port] [user]
                        MQTT broker; asks for the password (empty = unchanged); 'off' switches MQTT off
  token [new]           change the access token (random if not given), check it, save it to secrets.env
                        and monitoring/aquarea_password; the old one stops working at once;
                        aquarea-control then asks for the new token
  help

Options:  -y  skip confirmations     -n  dry run (print the curl commands only, secrets masked)
Config:   AQUAREA_HOST  AQUAREA_TOKEN  (env, or AQUAREA_HOST / ACCESS_TOKEN in secrets.env;
          DEVICE_PASSWORD is used while no ACCESS_TOKEN is set; AQUAREA_PASS is an alias of AQUAREA_TOKEN)

Examples:
  scripts/aquarea.sh test
  scripts/aquarea.sh read 144
  scripts/aquarea.sh set flow_low 38
  scripts/aquarea.sh on
  scripts/aquarea.sh mode heat+tank
  AQUAREA_HOST=aquarea.local scripts/aquarea.sh state
USAGE
}

have_jq() { command -v jq >/dev/null 2>&1; }

# api METHOD PATH [curl args...] -> prints the body, sets API_CODE and API_BODY, returns 0 on HTTP 2xx
# Every POST carries the X-Aquarea header (the proxy refuses control and config writes without it, a
# guard against cross-site forms). Control writes get by=cli; /api/config/* takes form fields as extra
# "name=value" args (never in the URL).
API_CODE=""; API_BODY=""
# Secrets never go on the curl command line (visible in ps): the Authorization header and the form
# fields are passed in a curl config on stdin (curl -K -).
cq() {   # quote a value for curl's config syntax
  local v="${1//\\/\\\\}"; v="${v//\"/\\\"}"; v="${v//$'\n'/\\n}"; v="${v//$'\r'/\\r}"
  printf '"%s"' "$v"
}
mask_fields() {   # print "name=value" fields, hiding the value of any *password / *token field
  local a
  for a in "$@"; do
    case "$a" in
      *password*=*|*token*=*) printf " --data-urlencode '%s=***'" "${a%%=*}" ;;
      *) printf " --data-urlencode '%s'" "$a" ;;
    esac
  done
}
api() {   # api METHOD PATH [name=value ...]  (the fields are sent as an urlencoded form body)
  local method="$1" path="$2"; shift 2
  local cfg xh=""
  cfg="header = $(cq "Authorization: Bearer $TOKEN")"
  if [ "$method" = POST ]; then cfg+=$'\n'"header = \"X-Aquarea: 1\""; xh=" -H 'X-Aquarea: 1'"; fi
  case "$path" in
    /api/config/*) ;;
    /api/*) if [ "$method" = POST ]; then case "$path" in *\?*) path="$path&by=cli" ;; *) path="$path?by=cli" ;; esac; fi ;;
  esac
  local f
  for f in "$@"; do cfg+=$'\n'"data-urlencode = $(cq "$f")"; done
  local url="http://$HOST$path"
  if [ "$DRY" = 1 ]; then
    echo "curl -sS --max-time 10 -H 'Authorization: Bearer ***'$xh$(mask_fields "$@") -X $method '$url'"
    API_CODE=200; API_BODY='{}'
    return 0
  fi
  local resp
  if ! resp=$(curl -sS --max-time "${API_TIMEOUT:-10}" -K - -X "$method" -w $'\n%{http_code}' "$url" 2>&1 <<<"$cfg"); then
    echo "request failed: $resp" >&2
    API_CODE=000; API_BODY=""
    return 1
  fi
  API_CODE="${resp##*$'\n'}"
  API_BODY="${resp%$'\n'*}"
  case "$API_CODE" in
    2??) return 0 ;;
    401) echo "HTTP 401: wrong access token (AQUAREA_TOKEN, ACCESS_TOKEN or DEVICE_PASSWORD in secrets.env)" >&2; return 1 ;;
    *)   return 1 ;;
  esac
}

pretty() { if have_jq; then jq -c . <<<"$1" 2>/dev/null || echo "$1"; else echo "$1"; fi; }

confirm() {
  [ "$YES" = 1 ] && return 0
  [ "$DRY" = 1 ] && return 0
  local ans
  read -r -p "$1 [y/N] " ans
  [ "$ans" = "y" ] || [ "$ans" = "Y" ]
}

power_state() {   # prints on / off / unknown
  api GET /api/state >/dev/null 2>&1 || { echo unknown; return; }
  local p
  p=$(sed -n 's/.*"power": *"\([a-z]*\)".*/\1/p' <<<"$API_BODY")
  echo "${p:-unknown}"
}

cmd_state() {
  api GET /api/state || { echo "$API_BODY"; return 1; }
  [ "$DRY" = 1 ] && return 0
  if have_jq; then
    jq -r '"uptime \(.uptime_s)s  power \(.power // "?")  quiet \(if .quiet == null then "?" else .quiet end)  heater \(if .heater == null then "?" else .heater end)  forwarding \(.forwarding)  control \(.control.state)",
           "txn \(.stats.txn)  sets \(.stats.sets)  nak \(.stats.naks)  noreply \(.stats.noreply)  unmatched \(.stats.unmatched)"' <<<"$API_BODY"
    echo
    jq -r '.registers | to_entries | sort_by(.key|tonumber)[] |
           "#\(.key)\t\(.value.name)\t\(.value.text)\t(raw \(.value.raw), \(if .value.restored then "restored at boot" else "\(.value.age_s)s ago" end))\t\(if .value.set_key then "set key: \(.value.set_key)" else "" end)"' <<<"$API_BODY" | column -t -s $'\t'
  else
    echo "$API_BODY"
  fi
}

cmd_metrics() {
  local url="http://$HOST/metrics" out
  if [ "$DRY" = 1 ]; then echo "curl -sS --max-time 10 -H \"Authorization: Bearer ***\" '$url'"; return 0; fi
  if ! out=$(curl -sS --max-time 10 -K - -f "$url" 2>&1 <<<"header = $(cq "Authorization: Bearer $TOKEN")"); then
    echo "request failed: $out" >&2; return 1
  fi
  if [ -n "${1:-}" ]; then grep -- "$1" <<<"$out" | grep -v '^#' || true; else echo "$out"; fi
}

cmd_read() {
  local reg="${1:-}"
  [[ "$reg" =~ ^[0-9]+$ ]] && [ "$reg" -le 254 ] || { echo "usage: read <reg 0..254>" >&2; return 2; }
  api GET "/api/read?reg=$reg"; local rc=$?
  pretty "$API_BODY"; return $rc
}

cmd_change() {   # cmd_change "<question>" METHOD PATH
  confirm "$1" || { echo "cancelled"; return 1; }
  api POST "$3"; local rc=$?
  pretty "$API_BODY"
  if [ "$API_CODE" = 409 ]; then echo "REFUSED by a safety rule, nothing was sent (see message)" >&2
  elif [ $rc -ne 0 ]; then echo "FAILED (HTTP $API_CODE)" >&2; fi
  return $rc
}

stat_of() { sed -n 's/.*"'"$1"'": *\([0-9][0-9]*\).*/\1/p' <<<"$API_BODY"; }

PASS_N=0; FAIL_N=0
check() {   # check "<name>" <exit code>
  if [ "$2" -eq 0 ]; then echo "  PASS  $1"; PASS_N=$((PASS_N+1)); else echo "  FAIL  $1"; FAIL_N=$((FAIL_N+1)); fi
}

cmd_test() {
  echo "Read-only checks against $HOST"
  api GET /api/state >/dev/null; check "GET /api/state answers (HTTP $API_CODE)" $?
  local n; n=$(grep -o '"name"' <<<"$API_BODY" | wc -l | tr -d ' ')
  [ "${n:-0}" -ge 10 ]; check "register table has entries ($n known)" $?
  grep -Eq '"forwarding": ?true' <<<"$API_BODY"; check "forwarding is on" $?
  local b_txn b_nr b_nak b_um a_txn a_nr a_nak a_um
  b_txn=$(stat_of txn); b_nr=$(stat_of noreply); b_nak=$(stat_of naks); b_um=$(stat_of unmatched)
  echo "        watching the bus for 5 s ..."
  sleep 5
  api GET /api/state >/dev/null
  a_txn=$(stat_of txn); a_nr=$(stat_of noreply); a_nak=$(stat_of naks); a_um=$(stat_of unmatched)
  [ "${a_txn:-0}" -gt "${b_txn:-0}" ]; check "bus is alive: transactions ${b_txn:-?} -> ${a_txn:-?} in 5 s" $?
  [ "${a_nr:-1}" = "${b_nr:-0}" ] && [ "${a_nak:-1}" = "${b_nak:-0}" ] && [ "${a_um:-1}" = "${b_um:-0}" ]
  check "no unanswered / NAK / unmatched in 5 s (lifetime: noreply=${a_nr:-?} naks=${a_nak:-?} unmatched=${a_um:-?})" $?
  local reg
  for reg in 27 144 18; do
    api GET "/api/read?reg=$reg" >/dev/null; local rc=$?
    echo "        read #$reg -> $(tr -d '\n' <<<"$API_BODY")"
    check "read register $reg through the proxy" $rc
  done
  echo "Result: $PASS_N passed, $FAIL_N failed"
  [ "$FAIL_N" -eq 0 ]
}

wait_power() {   # wait_power on|off  (up to 15 s)
  local want="$1" i s
  for i in $(seq 1 15); do
    s=$(power_state)
    echo "        t+${i}s power: $s"
    [ "$s" = "$want" ] && return 0
    sleep 1
  done
  return 1
}

cmd_test_power() {
  local start; start=$(power_state)
  echo "Current power state: $start"
  [ "$start" = "unknown" ] && { echo "cannot read the power state, aborting"; return 1; }
  confirm "Cycle heating ON, verify, then OFF (starting from $start)?" || { echo "cancelled"; return 1; }
  if [ "$start" = "off" ]; then
    api POST "/api/power?on=1"; check "power ON accepted: $(tr -d '\n' <<<"$API_BODY")" $?
    wait_power on; check "status flag shows ON" $?
    confirm "Turn heating OFF again?" && { api POST "/api/power?on=0"; check "power OFF accepted: $(tr -d '\n' <<<"$API_BODY")" $?; wait_power off; check "status flag shows OFF" $?; }
  else
    api POST "/api/power?on=0"; check "power OFF accepted: $(tr -d '\n' <<<"$API_BODY")" $?
    wait_power off; check "status flag shows OFF" $?
    # The proxy refuses power ON for 3 minutes after its own power OFF (compressor restart delay).
    confirm "Turn heating ON again (waits 3 min for the compressor restart delay)?" && { echo "        waiting 185 s"; [ "$DRY" = 1 ] || sleep 185; api POST "/api/power?on=1"; check "power ON accepted: $(tr -d '\n' <<<"$API_BODY")" $?; wait_power on; check "status flag shows ON" $?; }
  fi
  echo "Result: $PASS_N passed, $FAIL_N failed"
  [ "$FAIL_N" -eq 0 ]
}

MODES="heat cool auto tank heat+tank cool+tank auto+tank"

norm_mode() { tr '_ ' '++' <<<"$1"; }                     # heat_tank / "heat tank" -> heat+tank
valid_mode() { local m; for m in $MODES; do [ "$m" = "$1" ] && return 0; done; return 1; }

mode_state() {   # last commanded/known mode: heat / tank / heat+tank / ... / unknown
  api GET /api/state >/dev/null 2>&1 || { echo unknown; return; }
  local m
  m=$(sed -n 's/.*"mode": *"\([a-z+]*\)".*/\1/p' <<<"$API_BODY")
  echo "${m:-unknown}"
}

# Register 27 (status flags) shows what the heat pump really does: bit 2 heat, 4 cool, 16 tank.
# 'auto' has no flag bit, so for auto modes only "heat and cool bits are clear" can be verified.
expected_flags() {   # expected_flags <mode> -> expected value of (flags & 22)
  local e=0
  case "$1" in *heat*) e=$((e | 2)) ;; esac
  case "$1" in *cool*) e=$((e | 4)) ;; esac
  case "$1" in *tank*) e=$((e | 16)) ;; esac
  echo "$e"
}

wait_mode() {   # wait_mode <mode>  (up to 15 s, polls the status flags)
  local want i f
  want=$(expected_flags "$1")
  for i in $(seq 1 15); do
    api GET /api/state >/dev/null 2>&1
    f=$(sed -n 's/.*"flags": *\([0-9][0-9]*\).*/\1/p' <<<"$API_BODY")
    echo "        t+${i}s command: $(sed -n 's/.*"mode": *"\([a-z+]*\)".*/\1/p' <<<"$API_BODY")  flags: ${f:-?}"
    if [ -n "$f" ] && [ $((f & 22)) -eq "$want" ]; then return 0; fi
    sleep 1
  done
  return 1
}

cmd_status() {
  api GET /api/state || { echo "$API_BODY"; return 1; }
  [ "$DRY" = 1 ] && return 0
  if ! have_jq; then echo "$API_BODY"; return 0; fi
  jq -r '
    def r(k): (.registers[k].text // "?");
    def e(x): if x == null then "?" elif x.code == null then x.title else "\(x.code) \(x.title)" end;
    "power:       \((.power // "?") | ascii_upcase)   mode: \(.mode // "?")   (status flags raw \(.flags // "?"))   forwarding: \(.forwarding)",
    "temperature: outdoor \(r("18"))  |  flow \(r("19"))  |  return \(r("21"))  |  tank \(r("22"))",
    "heat pump:   compressor \(r("23"))  |  pump \(r("35"))  |  defrost \(r("17"))",
    "power draw:  heating \(r("29"))  |  tank \(r("33"))  |  cooling \(r("31"))",
    "errors:      current \(e(.error.current))  |  last \(e(.error.last))",
    "bus:         \(.stats.txn) transactions, \(.stats.noreply) unanswered, \(.stats.naks) NAK, uptime \(.uptime_s)s"
  ' <<<"$API_BODY"
}

cmd_errors() {   # errors [code]: the error code table, or one code with what to check
  local path=/api/errors
  if [ -n "${1:-}" ]; then
    [[ "$1" =~ ^[HhFf][0-9][0-9]$ ]] || { echo "usage: errors [code], e.g. errors H76" >&2; return 2; }
    path="/api/errors?code=$1"
  fi
  api GET "$path" || { pretty "$API_BODY"; return 1; }
  [ "$DRY" = 1 ] && return 0
  if ! have_jq; then echo "$API_BODY"; return 0; fi
  if [ -n "${1:-}" ]; then
    jq -r '"\(.code)  \(.title)", "judgement: \(if .judgement == "" then "-" else .judgement end)", "check:", (.check[] | "  - \(.)")' <<<"$API_BODY"
  else
    jq -r 'def e(x): if x == null then "?" elif x.code == null then x.title else "\(x.code) \(x.title)" end;
           "current: \(e(.current))", "last:    \(e(.last))", ""' <<<"$API_BODY"
    jq -r '.table[] | "\(.code)\t\(.title)\t\(if .judgement == "" then "-" else .judgement end)"' <<<"$API_BODY" | column -t -s $'\t'
  fi
}

cmd_mode() {
  local m
  m=$(norm_mode "${1:-}")
  if ! valid_mode "$m"; then echo "usage: mode <$(sed 's/ /|/g' <<<"$MODES")>" >&2; return 2; fi
  cmd_change "Switch operating mode to $m (current: $(mode_state))?" POST "/api/mode?m=${m//+/%2B}"
}

cmd_settings() {
  local path=/api/settings
  if [ "${1:-}" = "-r" ]; then echo "settings -r was removed: reading a setting writes 0 to it" >&2; return 2; fi
  api GET "$path" || { echo "$API_BODY"; return 1; }
  [ "$DRY" = 1 ] && return 0
  if have_jq; then
    jq -r '.settings | to_entries[] |
      "\(.key)\t#\(.value.reg)\t\(.value.text)\t(\(.value.min)..\(.value.max))\t\(if .value.age_s then "\(.value.age_s)s ago" else "never read" end)\(if .value.error then "  ERROR: \(.value.error)" else "" end)"' \
      <<<"$API_BODY" | column -t -s $'\t'
  else echo "$API_BODY"; fi
}

cmd_set() {
  local k="${1:-}" v="${2:-}"
  [[ "$k" =~ ^[a-z_]+$ ]] && [[ "$v" =~ ^-?[0-9]+$ ]] || { echo "usage: set <key> <integer C>   (keys: see 'settings')" >&2; return 2; }
  cmd_change "Set $k = $v?" POST "/api/set?k=$k&v=$v"
}

cmd_test_mode() {   # test-mode [target]
  local start target
  start=$(mode_state)
  echo "Current mode: $start   power: $(power_state)"
  if [ -n "${1:-}" ]; then
    target=$(norm_mode "$1")
    valid_mode "$target" || { echo "unknown mode: $1" >&2; return 2; }
  else
    case "$start" in
      heat) target=tank ;;
      tank) target=heat ;;
      *) echo "current mode is '$start': pass a target mode, e.g. test-mode heat" >&2; return 1 ;;
    esac
  fi
  confirm "Switch mode $start -> $target, verify, then switch back?" || { echo "cancelled"; return 1; }
  api POST "/api/mode?m=${target//+/%2B}"; check "mode $target accepted: $(tr -d '\n' <<<"$API_BODY")" $?
  wait_mode "$target"; check "status flags match $target" $?
  if [ "$start" != "unknown" ] && confirm "Switch back to $start?"; then
    api POST "/api/mode?m=${start//+/%2B}"; check "mode $start accepted: $(tr -d '\n' <<<"$API_BODY")" $?
    wait_mode "$start"; check "status flags match $start" $?
  fi
  echo "Result: $PASS_N passed, $FAIL_N failed"
  [ "$FAIL_N" -eq 0 ]
}

cmd_test_modes() {
  local start p m
  p=$(power_state)
  if [ "$p" != "off" ]; then echo "heating must be OFF for test-modes (power: $p). Run: $0 off" >&2; return 1; fi
  start=$(mode_state)
  echo "Start mode: $start (power off). Will visit: $MODES"
  confirm "Walk through all modes and restore '$start'?" || { echo "cancelled"; return 1; }
  for m in $MODES; do
    api POST "/api/mode?m=${m//+/%2B}"; check "mode $m accepted" $?
    wait_mode "$m"; check "status flags match $m" $?
  done
  if valid_mode "$start"; then
    api POST "/api/mode?m=${start//+/%2B}"; check "restored $start" $?
    wait_mode "$start"; check "status flags match $start" $?
  else
    echo "start mode '$start' is not restorable by name; leaving the last tested mode set"
  fi
  echo "Result: $PASS_N passed, $FAIL_N failed"
  [ "$FAIL_N" -eq 0 ]
}

# Prompts. In a dry run nothing is asked and the values are placeholders.
ask_secret() {   # ask_secret "<prompt>" VARNAME
  if [ "$DRY" = 1 ]; then printf -v "$2" '%s' "***"; return 0; fi
  local v; read -r -s -p "$1: " v; echo
  printf -v "$2" '%s' "$v"
}

cmd_config() {
  api GET /api/config || { pretty "$API_BODY"; return 1; }
  [ "$DRY" = 1 ] && return 0
  pretty "$API_BODY"
}

cmd_config_post() {   # cmd_config_post "<question>" ENDPOINT field=value...
  local q="$1" ep="$2"; shift 2
  confirm "$q" || { echo "cancelled"; return 1; }
  api POST "/api/config/$ep" "$@"; local rc=$?
  pretty "$API_BODY"
  [ $rc -ne 0 ] && echo "FAILED (HTTP $API_CODE)" >&2
  return $rc
}

cmd_wifi() {   # wifi [-o] <ssid>
  local open=0
  [ "${1:-}" = "-o" ] && { open=1; shift; }
  local ssid="${1:-}" pw=""
  [ -n "$ssid" ] || { echo "usage: wifi [-o] <ssid>   (-o: open network, no password)" >&2; return 2; }
  if [ "$open" = 0 ]; then ask_secret "Wi-Fi password for '$ssid' (empty = keep the saved one, only if the name is unchanged)" pw; fi
  local f=("ssid=$ssid" "password=$pw")
  [ "$open" = 1 ] && f+=("open=1")
  cmd_config_post "Join '$ssid'? The proxy is offline for up to a minute; if the network or password is wrong it opens the ESP8266_AP access point after 1 minute." wifi "${f[@]}"
}

cmd_ap_password() {
  local p1 p2
  ask_secret "New access point password (8-63 characters)" p1
  ask_secret "Again" p2
  [ "$p1" = "$p2" ] || { echo "the two entries differ, nothing sent" >&2; return 1; }
  cmd_config_post "Change the access point password (applies the next time the access point opens)?" ap_password "password=$p1"
}

cmd_mqtt() {   # mqtt <ip|off> [port] [user]
  local host="${1:-}" port="${2:-}" user="${3:-}" pw=""
  [ -n "$host" ] || { echo "usage: mqtt <ip|off> [port] [user]" >&2; return 2; }
  if [ "$host" = off ]; then
    cmd_config_post "Switch MQTT off?" mqtt "host="
    return
  fi
  ask_secret "MQTT password (empty = unchanged)" pw
  local f=("host=$host" "port=$port" "user=$user" "password=$pw")
  cmd_config_post "Use the MQTT broker $host? (MQTT reconnects at once)" mqtt "${f[@]}"
}

paste_hint() { echo "aquarea-control will ask for the new token: enter it on the Connect to the proxy card."; }

cmd_token() {   # token [new]
  local new="${1:-}"
  if [ -z "$new" ]; then
    command -v openssl >/dev/null 2>&1 || { echo "openssl not found: give the new token as an argument" >&2; return 2; }
    new=$(openssl rand -base64 32 | tr -d '/+=' | cut -c1-32)
  else
    echo "Note: a token given on the command line stays in your shell history; 'token' without an argument makes a random one." >&2
    # Same rules as the device (16-64 printable ASCII, no spaces), and no quote characters: secret() strips them.
    [[ "$new" =~ ^[\!-\~]{16,64}$ ]] && [[ "$new" != *[\"\'\`]* ]] || { echo "the token must be 16-64 printable ASCII characters, no spaces and no quote characters" >&2; return 2; }
  fi
  confirm "Change the access token? The old one stops working at once; the CLI, Prometheus and aquarea-control must get the new one." || { echo "cancelled"; return 1; }
  local hint="New token (keep it): $new
The old token no longer works once the proxy applied the new one. If the proxy
applied the new token, set it again with the NEW token: AQUAREA_TOKEN=<new token> $0 token <another token>
If it did not (the old token still works as the current one): AQUAREA_TOKEN=<old token> $0 token <new token>"
  if ! api POST /api/config/token "token=$new"; then
    pretty "$API_BODY"
    case "$API_CODE" in
      4??) echo "REFUSED (HTTP $API_CODE), the token was not changed, nothing saved locally" >&2; return 1 ;;
      *)   echo "FAILED (HTTP $API_CODE): the proxy may have applied the token anyway." >&2; echo "$hint" >&2; return 1 ;;
    esac
  fi
  pretty "$API_BODY"
  if [ "$DRY" = 1 ]; then
    echo "(dry run) next: check GET /api/state with the new token; write ACCESS_TOKEN=*** to secrets.env (copy: secrets.env.bak) and monitoring/aquarea_password."
    paste_hint
    return 0
  fi
  # The device applies a new token right after answering; give it a moment, then prove it works.
  local i ok=1
  for i in 1 2 3 4 5; do
    sleep 1
    if TOKEN="$new" api GET /api/state >/dev/null 2>&1; then ok=0; break; fi
  done
  if [ $ok -ne 0 ]; then
    echo "The new token did not work on GET /api/state. Files NOT changed." >&2
    echo "$hint" >&2
    return 1
  fi
  local tmp ppath="$REPO_DIR/monitoring/aquarea_password"
  if ! {
    tmp=$(mktemp "$SECRETS_FILE.XXXXXX") && chmod 600 "$tmp" &&
    if [ -f "$SECRETS_FILE" ]; then
      cp -p "$SECRETS_FILE" "$SECRETS_FILE.bak" &&
      if grep -q '^ACCESS_TOKEN=' "$SECRETS_FILE"; then
        T="$new" awk '/^ACCESS_TOKEN=/ { print "ACCESS_TOKEN=" ENVIRON["T"]; next } 1' "$SECRETS_FILE" > "$tmp"
      else
        { cat "$SECRETS_FILE"; echo "ACCESS_TOKEN=$new"; } > "$tmp"
      fi
    else
      echo "ACCESS_TOKEN=$new" > "$tmp"
    fi &&
    mv "$tmp" "$SECRETS_FILE" &&
    mkdir -p "$REPO_DIR/monitoring" &&
    # Not secret from the point of view of the Prometheus container (user nobody) that mounts it: 0644.
    # The file is gitignored and local.
    printf '%s' "$new" > "$ppath" && chmod 644 "$ppath"
  }; then
    [ -n "${tmp:-}" ] && rm -f "$tmp"
    echo "Token changed on the proxy, but writing the local files failed." >&2
    echo "$hint" >&2
    return 1
  fi
  echo "Token changed and checked. Written: secrets.env (previous copy: secrets.env.bak) and monitoring/aquarea_password."
  echo "The old token no longer works."
  echo "Prometheus: restart or reload it so it reads monitoring/aquarea_password again."
  paste_hint
}

while getopts "yn" opt; do
  case "$opt" in y) YES=1 ;; n) DRY=1 ;; *) usage; exit 2 ;; esac
done
shift $((OPTIND - 1))

case "${1:-help}" in
  help|-h|--help) ;;
  *) if [ -z "$HOST" ] || { [ -z "$TOKEN" ] && [ "$DRY" != 1 ]; }; then
       echo "AQUAREA_HOST / access token not set: create secrets.env (see secrets.env.example) or export AQUAREA_HOST and AQUAREA_TOKEN" >&2
       exit 2
     fi ;;
esac

case "${1:-help}" in
  status)       cmd_status ;;
  state)        cmd_state ;;
  metrics)      shift; cmd_metrics "${1:-}" ;;
  read)         shift; cmd_read "${1:-}" ;;
  on)           cmd_change "Turn heating ON?" POST "/api/power?on=1" ;;
  off)          cmd_change "Turn heating OFF?" POST "/api/power?on=0" ;;
  mode)         shift; cmd_mode "${1:-}" ;;
  quiet)        shift
                case "${1:-}" in
                  on)  cmd_change "Turn quiet mode ON?" POST "/api/quiet?on=1" ;;
                  off) cmd_change "Turn quiet mode OFF?" POST "/api/quiet?on=0" ;;
                  *)   echo "usage: quiet on|off" >&2; exit 2 ;;
                esac ;;
  heater)       shift
                case "${1:-}" in
                  on)  cmd_change "Allow the backup heater (heater switch ON)?" POST "/api/heater?on=1" ;;
                  off) cmd_change "Disallow the backup heater (heater switch OFF)?" POST "/api/heater?on=0" ;;
                  *)   echo "usage: heater on|off" >&2; exit 2 ;;
                esac ;;
  sync)         shift
                case "${1:-}" in
                  "")  api GET "/api/sync"; pretty "$API_BODY" ;;
                  on)  cmd_change "Enable the resync (re-send the last command when the heat pump differs)?" POST "/api/sync?on=1" ;;
                  off) cmd_change "Disable the resync?" POST "/api/sync?on=0" ;;
                  *)   echo "usage: sync [on|off]" >&2; exit 2 ;;
                esac ;;
  settings)     shift; cmd_settings "${1:-}" ;;
  set)          shift; cmd_set "${1:-}" "${2:-}" ;;
  errors)       shift; cmd_errors "${1:-}" ;;
  reset-error)  cmd_change "Reset the heat pump error?" POST "/api/reset_error" ;;
  config)       cmd_config ;;
  wifi)         shift; cmd_wifi "$@" ;;
  ap-password)  cmd_ap_password ;;
  mqtt)         shift; cmd_mqtt "${1:-}" "${2:-}" "${3:-}" ;;
  token)        shift; cmd_token "${1:-}" ;;
  test)         cmd_test ;;
  test-power)   cmd_test_power ;;
  test-mode)    shift; cmd_test_mode "${1:-}" ;;
  test-modes)   cmd_test_modes ;;
  help|-h|--help) usage ;;
  *)            echo "unknown command: $1" >&2; usage; exit 2 ;;
esac
