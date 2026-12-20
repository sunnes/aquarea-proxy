#!/usr/bin/env bash
# Test of `aquarea.sh token` (file writing, notes, dry run) against a local stub server.
# Never touches the real proxy or secrets.env: it runs a copy of the script in a temp directory.
set -uo pipefail
# Nothing inherited from the caller may point this test at a real proxy.
unset AQUAREA_TOKEN AQUAREA_PASS AQUAREA_HOST ACCESS_TOKEN DEVICE_PASSWORD
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
T=$(mktemp -d); trap 'kill ${SRV:-0} 2>/dev/null; rm -rf "$T"' EXIT
mkdir -p "$T/scripts"; cp "$HERE/aquarea.sh" "$T/scripts/"
LOG="$T/log"; : > "$LOG"

cat > "$T/stub.py" <<'PY'
import http.server, sys
log = sys.argv[2]
class H(http.server.BaseHTTPRequestHandler):
    def _do(self):
        n = int(self.headers.get('Content-Length') or 0)
        body = self.rfile.read(n).decode()
        with open(log, 'a') as f:
            f.write("%s %s body=%s\n" % (self.command, self.path, body))
        out = b'{"ok":true}'
        self.send_response(200); self.send_header('Content-Length', str(len(out))); self.end_headers(); self.wfile.write(out)
    do_GET = do_POST = _do
    def log_message(self, *a): pass
s = http.server.HTTPServer(('127.0.0.1', 0), H)
open(sys.argv[1], 'w').write(str(s.server_port))
s.serve_forever()
PY
python3 -I "$T/stub.py" "$T/port" "$LOG" & SRV=$!
for _ in $(seq 50); do [ -s "$T/port" ] && break; sleep 0.1; done
PORT=$(cat "$T/port"); [ -n "$PORT" ] || { echo "stub did not start"; exit 1; }

FAIL=0
ok()  { echo "ok   - $1"; }
bad() { echo "FAIL - $1"; FAIL=1; }
NEW="test-new-token-placeholder"
run() {   # run args ; sets OUT and RC
  OUT=$(AQUAREA_HOST="127.0.0.1:$PORT" AQUAREA_TOKEN=test-old-token-placeholder bash "$T/scripts/aquarea.sh" "$@" 2>&1); RC=$?
}
printf 'OTHER_SETTING=x\nACCESS_TOKEN=old\n' > "$T/secrets.env"

run -y token "$NEW"
[ $RC = 0 ] && ok "token exits 0" || bad "token ($RC): $OUT"
grep -q "^POST /api/config/token body=token=$NEW\$" "$LOG" && ok "token sent to the proxy" || bad "request: $(cat "$LOG")"
grep -q "^ACCESS_TOKEN=$NEW\$" "$T/secrets.env" && grep -q '^OTHER_SETTING=x$' "$T/secrets.env" && ok "secrets.env updated, other lines kept" || bad "secrets.env: $(cat "$T/secrets.env")"
grep -q '^ACCESS_TOKEN=old$' "$T/secrets.env.bak" && ok "secrets.env.bak kept" || bad "no .bak"
[ "$(cat "$T/monitoring/aquarea_password")" = "$NEW" ] && ok "monitoring/aquarea_password written" || bad "aquarea_password"
grep -qi "deploy secret\|ESP_TOKEN" <<<"$OUT" && bad "mentions a deploy secret: $OUT" || ok "no deploy secret mentioned"
grep -q "Connect to the proxy card" <<<"$OUT" && ! grep -qi "10 minutes\|overlap" <<<"$OUT" && ok "paste hint" || bad "no paste hint: $OUT"
grep -q "AQUAREA_CONTROL\|adopt" <<<"$OUT" && bad "mentions the removed push" || ok "no push mentioned"

: > "$LOG"; cp "$T/secrets.env" "$T/before"
run -n token "$NEW"
[ $RC = 0 ] && grep -q "Connect to the proxy card" <<<"$OUT" && ! grep -q "$NEW" <<<"$OUT" && cmp -s "$T/secrets.env" "$T/before" && ok "dry run: masked, no file change" || bad "dry run ($RC): $OUT"

# argv: curl must not carry the token while running
cat > "$T/fakebin-curl" <<'SH'
#!/usr/bin/env bash
echo "$@" >> "$ARGV_LOG"
exec "$REAL_CURL" "$@"
SH
mkdir -p "$T/bin"; mv "$T/fakebin-curl" "$T/bin/curl"; chmod +x "$T/bin/curl"
export REAL_CURL="$(command -v curl)" ARGV_LOG="$T/argv"; : > "$ARGV_LOG"
PATH="$T/bin:$PATH" run -y token "$NEW"
[ -s "$ARGV_LOG" ] && ! grep -q "$NEW\|test-old-token" "$ARGV_LOG" && grep -q -- "-K -" "$ARGV_LOG" && ok "curl argv has no token, uses -K -" || bad "argv: $(cat "$ARGV_LOG")"

[ $FAIL = 0 ] && echo "PASS" || { echo "FAILED"; exit 1; }
