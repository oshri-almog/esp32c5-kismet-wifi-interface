#!/bin/sh
# End to end, drone Remote ID: a fake board (tools/fake_board.py --remote-id) -> kismet_cap_esp32c5 ->
# a real Kismet server (kismet-2026-10-R1 or later, whose phys decode Open Drone ID, ASTM F3411).
# The fake drone sends fixed test bytes, a Basic ID and a Location message at 0.5, 0.5: on Wi-Fi in a
# beacon's vendor element (channel 6), and in BTLE as legacy advertisements. Each must become a
# "Drone / UAV" device with the serial number and that position in its telemetry. Linux, no
# hardware; python3, standard library only (no curl, so it runs in the demo image as it is). Starts
# its own Kismet on port 2501 (RID_PORT changes it), which has to be free: the test stops first when
# something answers there already.
#
#     KISMET=/usr/bin/kismet tests/rid_e2e.sh
#     docker run --rm -v "$PWD:/repo:ro" --entrypoint sh esp32c5-kismet:demo /repo/tests/rid_e2e.sh
#
# CI runs the second form on each architecture's demo image (.github/workflows/docker.yml).
#
# Prints PASS or FAIL for each check and ALL OK at the end; exits with 1 on a failure.
set -u
KISMET=${KISMET:-kismet}
PYTHON=${PYTHON:-python3}
REPO=$(cd "$(dirname "$0")/.." && pwd)
WORK=$(mktemp -d)
PORT="$WORK/esp32c5-fake"
USER_PASS=rid:ridtest
API_PORT=${RID_PORT:-2501}
API=http://127.0.0.1:$API_PORT
FAILED=0

cleanup() {
    [ -n "${KPID:-}" ] && kill "$KPID" 2>/dev/null
    [ -n "${FPID:-}" ] && kill "$FPID" 2>/dev/null
    wait 2>/dev/null
    if [ "$FAILED" -ne 0 ]; then echo "logs kept in $WORK"; else rm -rf "$WORK"; fi
}
trap cleanup EXIT
trap 'exit 1' INT TERM

check() {  # check NAME CONDITION-EXIT-STATUS
    if [ "$2" -eq 0 ]; then echo "PASS $1"; else echo "FAIL $1"; FAILED=1; fi
}

mkdir -p "$WORK/home/.kismet"
printf 'httpd_username=%s\nhttpd_password=%s\n' "${USER_PASS%%:*}" "${USER_PASS#*:}" \
    > "$WORK/home/.kismet/kismet_httpd.conf"
# Kismet's own port setting; RID_PORT moves the server with it (Kismet reads an override file after
# all of its own config)
printf 'httpd_port=%s\n' "$API_PORT" > "$WORK/override-port.conf"

# fetch URL USER:PASS: the body on stdout; exits with 1 when nothing answers or the login fails
FETCH='
import base64, sys, urllib.request
req = urllib.request.Request(sys.argv[1])
req.add_header("Authorization", "Basic " + base64.b64encode(sys.argv[2].encode()).decode())
try:
    sys.stdout.write(urllib.request.urlopen(req, timeout=5).read().decode("utf-8", "replace"))
except Exception:
    sys.exit(1)
'
# The port has to be free, or the checks could read some other Kismet
if "$PYTHON" -c 'import socket, sys; s = socket.socket(); s.settimeout(1); sys.exit(0 if s.connect_ex(("127.0.0.1", int(sys.argv[1]))) == 0 else 1)' "$API_PORT"; then
    echo "FAIL port $API_PORT is in use already: stop what listens there, or set RID_PORT"
    FAILED=1; exit 1
fi

# uav_check MAC PHY: exit 0 when Kismet has MAC as a Drone / UAV of PHY with the fake's serial and a
# telemetry position within 0.001 degrees of 0.5, 0.5 at an altitude within 2 m of 120 m
UAV_CHECK='
import json, sys
mac, phy = sys.argv[1].upper(), sys.argv[2]
try:
    devs = json.load(sys.stdin)
except ValueError:
    sys.exit(2)
for d in devs:
    if d.get("kismet.device.base.macaddr", "").upper() != mac:
        continue
    u = d.get("uav.device") or {}
    hist = u.get("uav.telemetry_history") or []
    last = u.get("uav.telemetry.last_telem_loc") or {}
    locs = [h.get("uav.telemetry.location") or {} for h in hist] + [last.get("uav.telemetry.location") or {}]
    pos = any(l.get("kismet.common.location.geopoint") and
              abs(l["kismet.common.location.geopoint"][0] - 0.5) < 1e-3 and
              abs(l["kismet.common.location.geopoint"][1] - 0.5) < 1e-3 for l in locs)
    alts = [l.get("kismet.common.location.alt") for l in locs if l.get("kismet.common.location.geopoint")]
    alt = any(a is not None and abs(a - 120) < 2 for a in alts)
    rid = u.get("uav.remoteid") or {}
    serials = [str(u.get("uav.serialnumber", "")).strip(), str(rid.get("uav.remoteid.serial", "")).strip()]
    serial = serials[0] or serials[1]
    print("   %s %s type=%r serial=%r match=%r position_ok=%s altitudes=%r" % (mac, d.get("kismet.device.base.phyname"),
          d.get("kismet.device.base.type"), serial, u.get("uav.match_type"), pos, sorted(set(alts))))
    ok = (d.get("kismet.device.base.phyname") == phy and d.get("kismet.device.base.type") == "Drone / UAV"
          and "ESP32C5FAKERID000001" in serials and pos and alt)
    sys.exit(0 if ok else 1)
print("   %s: no such device" % mac)
sys.exit(1)
'

run_case() {  # run_case NAME BOARD-MODE DEFINITION MAC PHY
    echo "== $1"
    "$PYTHON" "$REPO/tools/fake_board.py" "$PORT" "$2" --remote-id > "$WORK/fake-$1.log" 2>&1 &
    FPID=$!
    for i in $(seq 1 20); do [ -e "$PORT" ] && break; sleep 0.25; done
    HOME="$WORK/home" "$KISMET" --homedir "$WORK/home" --no-ncurses --no-logging \
        --override "$WORK/override-port.conf" -c "$3" \
        > "$WORK/kismet-$1.log" 2>&1 &
    KPID=$!
    ok=1
    for i in $(seq 1 60); do
        if ! kill -0 "$KPID" 2>/dev/null; then
            echo "   Kismet exited early"; break
        fi
        if "$PYTHON" -c "$FETCH" "$API/devices/views/all/devices.json" "$USER_PASS" > "$WORK/devs-$1.json" 2>/dev/null \
            && "$PYTHON" -c "$UAV_CHECK" "$4" "$5" < "$WORK/devs-$1.json" > "$WORK/check-$1.txt"; then
            ok=0; break
        fi
        sleep 1
    done
    cat "$WORK/check-$1.txt" 2>/dev/null
    check "$1: $4 is a $5 Drone / UAV with its serial and position 0.5, 0.5, 120 m" $ok
    if [ "$ok" -ne 0 ]; then
        echo "   last lines of Kismet's log:"; tail -n 30 "$WORK/kismet-$1.log" | sed 's/^/     /'
        echo "   last lines of the fake board's log:"; tail -n 30 "$WORK/fake-$1.log" | sed 's/^/     /'
    fi
    kill "$KPID" 2>/dev/null; wait "$KPID" 2>/dev/null; KPID=
    kill "$FPID" 2>/dev/null; wait "$FPID" 2>/dev/null; FPID=
    sleep 1
}

run_case wifi WIFI "esp32c5:device=$PORT,mode=wifi,channel=6,channel_hop=false,name=fake-rid-wifi,type=esp32c5" \
    02:e5:c5:00:00:d1 IEEE802.11
run_case btle BLE "esp32c5:device=$PORT,mode=btle,name=fake-rid-btle,type=esp32c5" d1:00:00:c5:e5:5a BTLE

if [ "$FAILED" -eq 0 ]; then echo "ALL OK"; else echo "FAILED"; exit 1; fi
