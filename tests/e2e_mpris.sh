#!/usr/bin/env bash
# End-to-end: fake MPRIS player (Apple Music identity) → headless app →
# local HTTP API /status must show the playing track with the embedded preset
# edit applied ("Dance Monkey - Single" → "Dance Monkey").
set -euo pipefail
# Always isolate the session bus so the test neither sees the user's real
# players nor registers fake ones on the real session.
if [ -z "${MP_E2E_INSIDE:-}" ] && command -v dbus-run-session >/dev/null 2>&1; then
    export MP_E2E_INSIDE=1
    exec dbus-run-session -- "$0" "$@"
fi
unset MP_E2E_INSIDE
BIN="$1"
SRC="$2"
TMP=$(mktemp -d /tmp/mp-e2e.XXXXXX)
FP=""
APP=""
GHOST=""
cleanup() {
    [ -n "$APP" ] && kill "$APP" 2>/dev/null || true
    [ -n "$FP" ] && kill "$FP" 2>/dev/null || true
    [ -n "$GHOST" ] && kill "$GHOST" 2>/dev/null || true
    wait 2>/dev/null || true
    rm -rf "$TMP"
}
trap cleanup EXIT
export NOWCAST_CONFIG_DIR="$TMP/cfg"
export NOWCAST_DISABLE_DISCORD=1
export HOME="$TMP/home"
mkdir -p "$HOME" "$NOWCAST_CONFIG_DIR"

python3 "$SRC/tools/fake_mpris_player.py" \
    --bus-suffix apple-music --identity "Apple Music" \
    --title "Dance Monkey" --artist "Tones And I" \
    --album "Dance Monkey - Single" --cycle-seconds 600 \
    >"$TMP/fake.log" 2>&1 &
FP=$!
# playerctld is an aggregator that mirrors other players; it must be ignored
python3 "$SRC/tools/fake_mpris_player.py" \
    --bus-suffix playerctld --identity "Ghost" \
    --title "Ghost Track" --artist "Nobody" \
    --album "Ghost Album" --cycle-seconds 600 \
    >"$TMP/ghost.log" 2>&1 &
GHOST=$!
sleep 1

QT_QPA_PLATFORM=offscreen QT_FORCE_STDERR_LOGGING=1 "$BIN" >"$TMP/app.log" 2>&1 &
APP=$!

for i in $(seq 1 80); do
    [ -f "$NOWCAST_CONFIG_DIR/port.txt" ] && break
    sleep 0.25
done
if [ ! -f "$NOWCAST_CONFIG_DIR/port.txt" ]; then
    echo "no port.txt; app log:" >&2
    cat "$TMP/app.log" >&2
    exit 1
fi
PORT=$(cat "$NOWCAST_CONFIG_DIR/port.txt")

python3 - "$PORT" "$TMP/app.log" <<'PY'
import json, sys, time, urllib.request
port, logpath = sys.argv[1], sys.argv[2]
base = f"http://127.0.0.1:{port}"
assert urllib.request.urlopen(base + "/ping", timeout=2).read().strip() == b"nowcast"
deadline = time.time() + 25
last = None
while time.time() < deadline:
    try:
        s = json.load(urllib.request.urlopen(base + "/status", timeout=2))
        last = s
        m = s.get("media", {})
        if (m.get("title") == "Dance Monkey" and m.get("artist") == "Tones And I"
                and m.get("playing") is True):
            assert m.get("album") == "Dance Monkey", f"preset edit not applied: {m!r}"
            print("e2e ok:", json.dumps(m))
            sys.exit(0)
    except AssertionError:
        raise
    except Exception as exc:
        last = str(exc)
    time.sleep(0.5)
print("e2e FAILED, last status:", last, file=sys.stderr)
print(open(logpath).read()[-3000:], file=sys.stderr)
sys.exit(1)
PY

# Single-instance behavior: launching again must hand off to the running app.
OUT=$("$BIN" 2>&1 || true)
echo "$OUT" | grep -q "Opening existing app instance, exiting"
echo "single-instance ok"
