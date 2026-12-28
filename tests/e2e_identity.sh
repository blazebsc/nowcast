#!/usr/bin/env bash
# End-to-end: a player that only identifies itself through a media-players
# identity matcher (experimental.lin_mpris_identity, service+identity) must be
# resolved to its well-known display name from a players.json fixture.
set -euo pipefail
if [ -z "${MP_E2E_INSIDE:-}" ] && command -v dbus-run-session >/dev/null 2>&1; then
    export MP_E2E_INSIDE=1
    exec dbus-run-session -- "$0" "$@"
fi
unset MP_E2E_INSIDE
BIN="$1"
SRC="$2"
TMP=$(mktemp -d /tmp/mp-e2e-id.XXXXXX)
FP=""
APP=""
cleanup() {
    [ -n "$APP" ] && kill "$APP" 2>/dev/null || true
    [ -n "$FP" ] && kill "$FP" 2>/dev/null || true
    wait 2>/dev/null || true
    rm -rf "$TMP"
}
trap cleanup EXIT
export NOWCAST_CONFIG_DIR="$TMP/cfg"
export NOWCAST_DISABLE_DISCORD=1
export NOWCAST_PLAYERS_URL=off
export HOME="$TMP/home"
mkdir -p "$HOME" "$NOWCAST_CONFIG_DIR"

cat > "$NOWCAST_CONFIG_DIR/players.json" <<'JSON'
{"version":3,"latest":true,"players":[
  {"id":"fixture","name":"Fixture Player","url":"https://example.com",
   "sources":{"web_domain":["example.com"]},
   "experimental":{"lin_mpris_identity":[{"service":"fixtureplayer","identity":"fixtureplayer"}]},
   "extra":{"discord_application_id":"999"}}
],"icons":{}}
JSON

python3 "$SRC/tools/fake_mpris_player.py" \
    --bus-suffix fixtureplayer --identity fixtureplayer \
    --title "Identity Song" --artist "Tester" --album "Identity Album" \
    --cycle-seconds 600 >"$TMP/fake.log" 2>&1 &
FP=$!
sleep 1

QT_QPA_PLATFORM=offscreen QT_FORCE_STDERR_LOGGING=1 "$BIN" >"$TMP/app.log" 2>&1 &
APP=$!
for i in $(seq 1 80); do
    [ -f "$NOWCAST_CONFIG_DIR/port.txt" ] && break
    sleep 0.25
done
PORT=$(cat "$NOWCAST_CONFIG_DIR/port.txt")

python3 - "$PORT" "$TMP/app.log" <<'PY'
import json, sys, time, urllib.request
port, logpath = sys.argv[1], sys.argv[2]
base = f"http://127.0.0.1:{port}"
deadline = time.time() + 20
last = None
while time.time() < deadline:
    try:
        s = json.load(urllib.request.urlopen(base + "/status", timeout=2))
        last = s
        m = s.get("media", {})
        if m.get("title") == "Identity Song" and m.get("playing") is True:
            assert m.get("player") == "Fixture Player", f"identity lookup not applied: {m!r}"
            print("identity e2e ok:", json.dumps(m))
            sys.exit(0)
    except AssertionError:
        raise
    except Exception as exc:
        last = str(exc)
    time.sleep(0.5)
print("identity e2e FAILED, last status:", last, file=sys.stderr)
print(open(logpath).read()[-3000:], file=sys.stderr)
sys.exit(1)
PY
