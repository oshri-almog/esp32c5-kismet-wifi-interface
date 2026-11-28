#!/bin/sh
# End to end for Kismet's side of the Android app's RTL-SDR decoders, no phone or dongle needed:
# tools/sdr_replay.py connects to a throwaway Kismet container as the app does (a remote rtladsb or
# rtl433 source over the websocket) and replays JSON records from tests/sdr/, and the checks read
# what Kismet made of them through its REST API.
#
#     tests/sdr_e2e.sh [IMAGE]                     IMAGE default esp32c5-kismet:latest
#     PYTHON=python sh tests/sdr_e2e.sh IMAGE      Windows, Git Bash
#     SDR_KISMET=127.0.0.1:2724 sh tests/sdr_e2e.sh    a Kismet that is running already
#
# Needs docker, curl and a Python 3.10 or newer on the host with requirements.txt's packages (msgpack
# and websocket-client), which replays the records and reads Kismet's JSON (from standard input:
# Windows' Python cannot read Git Bash's /tmp). Each group of cases gets a new Kismet container,
# capped (--cpus, --memory), with no source of its own (no boards), a web login, logging off and the
# group's options in an override file; it is removed after, and its log checked for crashes and
# JSON errors.
#
# Environment:
#   PYTHON          python3 (Windows: python)
#   SDR_PORT        the host port Kismet's 2501 is published on, on 127.0.0.1 (default 2597)
#   SDR_NAME        the containers' names, SDR_NAME-GROUP (default esp32c5-sdr)
#   SDR_CPUS, SDR_MEMORY    each container's caps (default 2 and 4g)
#   BASELINE_IMAGE  an image without these phys (esp32c5-kismet:ngv, say): the cases that check that
#                   something stayed as it was compare against it; unset, those comparisons SKIP
#   SDR_GROUPS      the groups to run, separated by spaces or commas (default all)
#   SDR_KISMET      HOST:PORT of a Kismet that runs already, with the login below: no container is
#                   started, only the groups marked external run, the rest SKIP
#   SDR_USER, SDR_PASSWORD  the web login (default sdr / sdr-e2e)
#
# The groups: uat (external), uatcap and uatorder, aircraft (phy_adsb and its extension, UAT 978 MHz
# and 1090 MHz); sonde (external), sondetrack, sonderx, sondecap, sonde2 and sondeorder, radiosondes (the
# RADIOSONDE phy). Prints PASS, FAIL or SKIP for each check and ALL OK at the end, and exits with 0
# when every check passed, 1 otherwise.

set -u

# Git Bash on Windows rewrites arguments that look like POSIX paths; none here is one of this
# machine's (the files go to Python as relative paths, from the repository root)
export MSYS_NO_PATHCONV=1 MSYS2_ARG_CONV_EXCL='*'

HERE=$(cd "$(dirname "$0")/.." && pwd)
cd "$HERE" || exit 1
IMAGE=${1:-esp32c5-kismet:latest}
PYTHON=${PYTHON:-python3}
SDR_PORT=${SDR_PORT:-2597}
SDR_NAME=${SDR_NAME:-esp32c5-sdr}
SDR_CPUS=${SDR_CPUS:-2}
SDR_MEMORY=${SDR_MEMORY:-4g}
BASELINE_IMAGE=${BASELINE_IMAGE:-}
SDR_GROUPS=$(echo "${SDR_GROUPS:-all}" | tr ',' ' ')
SDR_KISMET=${SDR_KISMET:-}
SDR_USER=${SDR_USER:-sdr}
SDR_PASSWORD=${SDR_PASSWORD:-sdr-e2e}
# The image's entrypoint writes the web login from these at start
KISMET_USER=$SDR_USER KISMET_PASSWORD=$SDR_PASSWORD
export KISMET_USER KISMET_PASSWORD
# The receiver's (the phone's) GPS on every replayed record, unless a case says otherwise
RX_GPS=37.1,-122.2,30
if [ -n "$SDR_KISMET" ]; then KHOST=$SDR_KISMET; else KHOST=127.0.0.1:$SDR_PORT; fi
API=http://$KHOST
FAILED=0
WORK=$(mktemp -d)
CONTAINER=
GROUP=
LOGPID=

cleanup() {
    [ -n "$CONTAINER" ] && docker rm -f "$CONTAINER" > /dev/null 2>&1
    [ -n "$LOGPID" ] && kill "$LOGPID" 2> /dev/null
    rm -rf "$WORK"
}
trap cleanup EXIT
trap 'exit 1' INT TERM

# A failure is also kept as a file: expect() is mostly the end of a pipeline, which sh runs in a
# subshell, where FAILED=1 would be lost
check() {  # check NAME STATUS
    if [ "$2" -eq 0 ]; then echo "PASS $1"; else echo "FAIL $1"; FAILED=1; : > "$WORK/failed"; fi
}

skip() {  # skip NAME REASON
    echo "SKIP $1: $2"
}

# want GROUP [external]: is GROUP among SDR_GROUPS, and can it run here? With SDR_KISMET only the
# groups marked external do (they need no options and no fresh Kismet)
want() {
    case " $SDR_GROUPS " in
        *" all "* | *" $1 "*) ;;
        *) return 1 ;;
    esac
    if [ -n "$SDR_KISMET" ] && [ "${2:-}" != external ]; then
        skip "group $1" "needs a Kismet of its own (SDR_KISMET is set)"
        return 1
    fi
    echo "-- group $1"
    return 0
}

api() {  # api PATH [JSON]; 30 s at most, so that a Kismet that hangs fails the checks
    if [ $# -gt 1 ]; then
        curl -s -m 30 -u "$SDR_USER:$SDR_PASSWORD" --data-urlencode "json=$2" "$API$1"
    else
        curl -s -m 30 -u "$SDR_USER:$SDR_PASSWORD" "$API$1"
    fi
}

devices() {  # devices PHY [FIELDS-JSON]: the phy's devices; FIELDS-JSON a list of fields, or a whole request
    if [ $# -gt 1 ]; then
        case $2 in
            "["*) api "/devices/views/phy-$1/devices.json" "{\"fields\": $2}" ;;
            *) api "/devices/views/phy-$1/devices.json" "$2" ;;
        esac
    else
        api "/devices/views/phy-$1/devices.json"
    fi
}

wait_up() {  # until Kismet answers, a minute at most
    end=$(($(date +%s) + 60))
    while [ "$(date +%s)" -lt "$end" ]; do
        api /system/status.json 2> /dev/null | grep -q kismet.system.timestamp && return 0
        sleep 0.5
    done
    return 1
}

# start_image IMAGE GROUP [OPTION=VALUE ...]: a Kismet container for the group. The options go to
# an override file, which Kismet reads after all of its own config. Its log goes to
# $WORK/kismet-GROUP.log as it runs, so that a crash's is kept although --rm removes the container.
start_image() {
    image=$1 GROUP=$2
    shift 2
    CONTAINER=$SDR_NAME-$GROUP
    docker rm -f "$CONTAINER" > /dev/null 2>&1
    [ $# -gt 0 ] && echo "   options: $*"
    if ! docker run -d --rm --cpus="$SDR_CPUS" --memory="$SDR_MEMORY" --name "$CONTAINER" \
            -p "127.0.0.1:$SDR_PORT:2501" -e KISMET_USER -e KISMET_PASSWORD -e ESP32C5_WAIT=0 \
            --entrypoint sh "$image" -c \
            'printf "%s\n" "$@" > /tmp/sdr.conf; exec /usr/local/bin/esp32c5-kismet kismet --no-logging --override /tmp/sdr.conf' \
            sdr "$@" > /dev/null; then
        check "$GROUP: Kismet started ($image)" 1
        CONTAINER=
        return 1
    fi
    docker logs -f "$CONTAINER" > "$WORK/kismet-$GROUP.log" 2>&1 &
    LOGPID=$!
    if ! wait_up; then
        check "$GROUP: Kismet answers on $API" 1
        stop_kismet
        return 1
    fi
    return 0
}

start_kismet() {  # start_kismet GROUP [OPTION=VALUE ...]; with SDR_KISMET, the running one
    if [ -n "$SDR_KISMET" ]; then
        GROUP=$1
        wait_up || { check "$GROUP: Kismet answers on $API" 1; return 1; }
        return 0
    fi
    start_image "$IMAGE" "$@"
}

start_baseline() {  # start_baseline GROUP [OPTION=VALUE ...] on BASELINE_IMAGE; 1 when there is none
    [ -n "$BASELINE_IMAGE" ] && [ -z "$SDR_KISMET" ] || return 1
    start_image "$BASELINE_IMAGE" "$@"
}

# stop_kismet: Kismet has to have run through the group, its log must show no crash and no JSON
# error, and the container goes
stop_kismet() {
    if [ -n "$SDR_KISMET" ]; then
        api /system/status.json 2> /dev/null | grep -q kismet.system.timestamp
        check "Kismet ran through $GROUP" $?
        return 0
    fi
    [ -n "$CONTAINER" ] || return 0
    running=$(docker inspect -f '{{.State.Running}}' "$CONTAINER" 2> /dev/null)
    [ "$running" = true ]
    check "Kismet ran through $GROUP" $?
    docker stop -t 5 "$CONTAINER" > /dev/null 2>&1
    docker rm -f "$CONTAINER" > /dev/null 2>&1
    [ -n "$LOGPID" ] && wait "$LOGPID" 2> /dev/null
    LOGPID=
    if grep -n -e 'Segmentation fault' -e 'type_error' -e 'debug - error processing json' \
            "$WORK/kismet-$GROUP.log"; then
        check "$GROUP: no crash, type_error or JSON error in Kismet's log" 1
    else
        check "$GROUP: no crash, type_error or JSON error in Kismet's log" 0
    fi
    CONTAINER=
}

log_has() {  # log_has PATTERN: in the running group's Kismet log (grep -E)
    [ -n "$SDR_KISMET" ] && return 2
    grep -q -E "$1" "$WORK/kismet-$GROUP.log"
}

replay() {  # replay ARGS...: tools/sdr_replay.py into this Kismet, with the login
    "$PYTHON" tools/sdr_replay.py --connect "$KHOST" --user "$SDR_USER" --password "$SDR_PASSWORD" "$@" \
        2> "$WORK/replay.err"
    rc=$?
    [ $rc -eq 0 ] || sed 's/^/     /' "$WORK/replay.err"
    tail -n 1 "$WORK/replay.err" | sed 's/^/   /'
    return $rc
}

# The checks, in Python, on the JSON on standard input. In the expressions: D the JSON (None when it
# is not JSON); dev(mac) the device with that kismet.device.base.macaddr, or None; get(o, "a/b/c",
# default); freqs(d) the frequencies (kHz, ints) of its kismet.device.base.freq_khz_map; loc(d) its
# location (lat, lon, alt) or None; rloc(d) its reported location (R1) or None; aloc(d) rloc(d)
# where the device has a reported location (R1), else loc(d): the aircraft's or sonde's own
# position on either base; near(a, b, eps=1e-5, alt_eps=0.1); seen(d) the number of sources that
# saw it; n() the number of devices in D; ext(d, f), uat(d, f), sonde(d, f) the fields adsb.ext.f,
# adsb.ext.uat's adsb.uat.f and radiosonde.device.f of a device; strip(s) s without surrounding
# spaces; sonde_mac(key) the MAC address of a radiosonde's serial key; nopos(d) the device has no
# position of its own (cfe427074: no location; with SDR_REPORTED=1, a Kismet that keeps the
# receiver's position in the location and the aircraft's in the reported one: no reported location).
PYCHECK=$(cat <<'PY'
import json, os, sys
args = sys.argv[1:]
mode = args.pop(0) if args[:1] in (["--quiet"], ["--value"]) else ""
quiet = mode == "--quiet"
name, exprs = args[0], args[1:]
raw = sys.stdin.buffer.read().decode("utf-8", "replace")
try:
    D = json.loads(raw)
except ValueError:
    D = None

def get(o, path, default=None):
    for k in path.split("/"):
        if isinstance(o, dict) and k in o:
            o = o[k]
        elif isinstance(o, list) and k.isdigit() and int(k) < len(o):
            o = o[int(k)]
        else:
            return default
    return o

def devs():
    return D if isinstance(D, list) else []

def n():
    return len(devs())

def dev(mac):
    mac = mac.upper()
    for d in devs():
        if isinstance(d, dict) and str(d.get("kismet.device.base.macaddr", "")).upper() == mac:
            return d
    return None

def freqs(d):
    m = get(d, "kismet.device.base.freq_khz_map", {}) or {}
    return {int(float(k)) for k in m}

def _loc(d, field):
    last = get(d, field + "/kismet.common.location.last")
    if not isinstance(last, dict):
        return None
    p = last.get("kismet.common.location.geopoint")
    if not isinstance(p, list) or len(p) != 2 or (p[0] == 0 and p[1] == 0):
        return None
    return (p[1], p[0], last.get("kismet.common.location.alt", 0))

def loc(d):
    return _loc(d, "kismet.device.base.location")

def rloc(d):
    return _loc(d, "kismet.device.base.reported_location")

def aloc(d):
    return rloc(d) if isinstance(d, dict) and "kismet.device.base.reported_location" in d else loc(d)

def nopos(d):
    return isinstance(d, dict) and rloc(d) is None and \
        (os.environ.get("SDR_REPORTED") == "1" or loc(d) is None)

def near(a, b, eps=1e-5, alt_eps=0.1):
    if a is None or b is None:
        return False
    if isinstance(a, (int, float)) and isinstance(b, (int, float)):
        return abs(a - b) <= eps
    return all(abs(x - y) <= (eps if i < 2 else alt_eps) for i, (x, y) in enumerate(zip(a, b)))

def seen(d):
    s = get(d, "kismet.device.base.seenby")
    return len(s) if isinstance(s, (dict, list)) else 0

def ext(d, f, default=None):
    return get(d, "adsb.ext/adsb.ext." + f, default)

def uat(d, f, default=None):
    return get(d, "adsb.ext/adsb.ext.uat/adsb.uat." + f, default)

def sonde(d, f, default=None):
    return get(d, "radiosonde.device/radiosonde.device." + f, default)

def strip(s):
    return s.strip() if isinstance(s, str) else s

def sonde_mac(key):
    # radiosonde_records.h's mac_for_key: 0x52, then the top 40 bits of FNV-1a-64 of
    # "RADIOSONDE", a 0 byte and the serial key
    h = 0xcbf29ce484222325
    for c in b"RADIOSONDE\0" + key.encode():
        h = ((h ^ c) * 0x100000001b3) & 0xFFFFFFFFFFFFFFFF
    return ":".join("%02X" % b for b in [0x52] + [(h >> s) & 0xFF for s in (56, 48, 40, 32, 24)])

if mode == "--value":
    try:
        print(eval(exprs[0]))
    except Exception:
        print(None)
    sys.exit(0)

bad = 0
for e in exprs:
    try:
        ok = bool(eval(e))
        why = ""
    except Exception as x:
        ok, why = False, " (%s: %s)" % (type(x).__name__, x)
    if not ok:
        bad += 1
    if not quiet:
        print("%s %s: %s%s" % ("PASS" if ok else "FAIL", name, e, why))
if not quiet and bad and D is None:
    print("     (not JSON: %r)" % raw[:200])
sys.exit(1 if bad else 0)
PY
)

expect() {  # expect NAME 'PY-EXPR' ...: each expression on the JSON on standard input, PASS or FAIL
    "$PYTHON" -c "$PYCHECK" "$@" || { FAILED=1; : > "$WORK/failed"; }
}

# wait_expect NAME SECONDS 'SHELL-COMMAND' 'PY-EXPR' ...: runs the command every 0.5 s until every
# expression holds on its output or the time is up, then checks them on the last output. Kismet
# handles records on its own threads, after the replay has sent them: never a bare sleep.
wait_expect() {
    name=$1 secs=$2 cmd=$3
    shift 3
    end=$(($(date +%s) + secs))
    while :; do
        out=$(eval "$cmd")
        printf '%s' "$out" | "$PYTHON" -c "$PYCHECK" --quiet "$name" "$@" && break
        [ "$(date +%s)" -ge "$end" ] && break
        sleep 0.5
    done
    printf '%s' "$out" | expect "$name" "$@"
}

# value 'PY-EXPR': prints the expression's value on the JSON on standard input, with the same
# helpers (for a count or a status a later check compares with); "None" when it fails
value() {
    # Windows' Python ends its lines with CR LF, which $(...) would keep the CR of
    "$PYTHON" -c "$PYCHECK" --value value "$1" | tr -d '\r'
}

[ -f tools/sdr_replay.py ] || { echo "run from a checkout: tools/sdr_replay.py is missing"; exit 1; }
"$PYTHON" -c 'import msgpack, websocket' 2> /dev/null ||
    { echo "$PYTHON needs msgpack and websocket-client (python -m pip install -r requirements.txt)"; exit 1; }
if [ -z "$SDR_KISMET" ]; then
    docker image inspect "$IMAGE" > /dev/null 2>&1 || { echo "no image $IMAGE"; exit 1; }
    echo "image $IMAGE$([ -n "$BASELINE_IMAGE" ] && echo ", baseline $BASELINE_IMAGE")"
else
    echo "Kismet at $SDR_KISMET"
fi

# ---- uat978 and 1090 MHz cases (begin) ----
# Aircraft: the ADS-B phy and its extension (phy_adsb_ext.h). uat978 records (UAT 978 MHz) go into
# the same devices as 1090 MHz ADS-B for an ICAO address, and into devices of their own, never
# looked up in the ICAO database, for any other; each device says which links it was heard on.
# Source A is the 1090 MHz dongle, B the 978 MHz one, as the app announces them. The MACs are
# phy_adsb's icao_to_mac() of the address, or 02:NS:address:Ax for the other kinds of address.
SRC_A="--source rtladsb --serial 00000001 --channel 1090MHz"
SRC_B="--source rtladsb --serial 00000002 --channel 978MHz"
AC_A66EF1=F3:6E:05:02:5A:06 AC_A00002=02:00:A2:00:48:01 AC_4840D6=D6:40:5E:01:A8:04
AC_40621D=1F:62:BF:00:1A:02 AC_A8C2B1=B3:C2:1B:02:5A:06 AC_0ABCDE=DE:BC:A4:01:C0:05
AC_4B1814=16:18:77:00:2E:01 AC_C0FFEE=EE:FF:AD:02:35:08 AC_Q1_A66EF1=02:11:A6:6E:F1:A0
AC_A0630E=0E:63:11:01:A1:02 AC_Q1_D7E574=02:11:D7:E5:74:A0
AC_A1B2C3=C3:B2:16:02:64:06 AC_A12345=47:23:09:01:BF:02 AC_A54321=23:43:09:01:97:02
AC_B0B0B0=B2:B0:10:02:30:06
# The CPR position of the 40621d pair, as Kismet decodes it
CPR_BOX='52.24 <= aloc(d)[0] <= 52.28 and 3.90 <= aloc(d)[1] <= 3.95'
ADSB_STATUS=/phy/ADSB/ext/status.json

adsb_status() {  # the extension's counters
    api "$ADSB_STATUS"
}

# What U6 compares with the baseline: each aircraft's name, type, ICAO text, callsign and position
U6_SUMMARY='sorted((get(d, "kismet.device.base.macaddr"), get(d, "kismet.device.base.commonname"), get(d, "kismet.device.base.type"), get(d, "adsb.device/adsb.device.icao"), strip(get(d, "adsb.device/adsb.device.callsign")), tuple(round(x, 5) for x in (aloc(d) or ()))) for d in D)'

# U7's checks, from uat978_hostile.jsonl's "# expect" lines: the totals first (rejected_json,
# rejected_address, records taken, fields dropped), then one Python expression a line
HOSTILE_EXPECT=$(cat <<'PY'
import json, re, sys

def icao_mac(a):
    b0, b1, b2 = a & 0xff, (a >> 8) & 0xff, (a >> 16) & 0xff
    s = ((b0 + b1 + b2) & 0xffff) + ((4 * b0 + 3 * b1 + 2 * b2) << 16)
    return ":".join("%02X" % x for x in (b0 | 2, b1, s & 0xff, (s >> 8) & 0xff, (s >> 16) & 0xff, (s >> 24) & 0xff))

def bit(m, b):
    return 'not (int(uat(dev("%s"), "have", 0)) >> %d) & 1' % (m, b)

rj = ra = ok = dropped = 0
out = []
want = None
for line in open(sys.argv[1], encoding="utf-8"):
    line = line.rstrip("\n")
    if line.startswith("# expect "):
        want = line[len("# expect "):]
        continue
    if not line.strip() or line.startswith("#"):
        continue
    rec = json.loads(line)
    toks, status, flags = want.split(), None, {}
    for i, t in enumerate(toks):
        last = t.endswith(":")
        t = t[:-1] if last else t
        if i == 0:
            status = t
        elif "=" in t:
            flags[t.split("=", 1)[0]] = t.split("=", 1)[1]
        else:
            flags[t] = True
        if last:
            break
    text = rec["json"] if isinstance(rec["json"], str) else json.dumps(rec["json"])
    if status == "ok":
        ok += 1
        dropped += int(flags.get("dropped", 0))
        m = flags["mac"]
        out.append('dev("%s") is not None' % m)
        if "nopos" in flags:
            out.append('ext(dev("%s"), "position_via") == "" and %s' % (m, bit(m, 2)))
            # and the receiver's GPS (the replay's --gps) did not become the aircraft's position
            out.append('nopos(dev("%s"))' % m)
        for f, b in (("nocallsign", 21), ("nosquawk", 22), ("noemitter", 20), ("nonic", 3)):
            if f in flags:
                out.append(bit(m, b))
        if "noicaodb" in flags:
            out.append('strip(get(dev("%s"), "adsb.device/kismet.adsb.icao_record/adsb.icao.regid")) == "Unknown" and ext(dev("%s"), "icao") == 0' % (m, m))
        if flags.get("freqs"):
            out.append('freqs(dev("%s")) == {%s}' % (m, flags["freqs"]))
    else:
        if status == "rejected_json":
            rj += 1
        else:
            ra += 1
        a = re.search(r'"address": *"([0-9a-fA-F]{6})"', text)
        if a:
            n = int(a.group(1), 16)
            out.append('dev("%s") is None and dev("02:11:%02X:%02X:%02X:A0") is None' % (icao_mac(n), n >> 16, (n >> 8) & 0xff, n & 0xff))
print(rj, ra, ok, dropped)
print("\n".join(out))
PY
)

# kismet.ui.adsb_ext.js on standard input: every adsbUatRow() of the details is filtered on a bit
# of ADSB_UAT_HAVE (a row whose name has none is never shown: Math.pow(2, undefined) is NaN)
UI_ROWS_CHECK=$(cat <<'PY'
import re, sys
js = sys.stdin.buffer.read().decode("utf-8", "replace")
m = re.search(r"const ADSB_UAT_HAVE = \{(.*?)\};", js, re.S)
have = set(re.findall(r"(\w+):\s*\d+", m.group(1))) if m else set()
rows = re.findall(r"adsbUatRow\('(\w+)'", js)
missing = sorted(set(r for r in rows if r not in have))
print("   %d adsbUatRow rows, %d have bits%s" % (len(rows), len(have),
      ", no bit: " + ", ".join(missing) if missing else ""))
sys.exit(0 if rows and have and not missing else 1)
PY
)

if want uat external && start_kismet uat; then
    # A Kismet with a device's reported location (kismet-2026-10-R1 and its releases): nopos()
    if [ "$(api /system/status.json | value '".R" in str(get(D, "kismet.system.version", ""))')" = True ]; then
        SDR_REPORTED=1
    else
        SDR_REPORTED=0
    fi
    export SDR_REPORTED
    # U6: 1090 MHz as before, on a fresh Kismet: an identification and an even/odd position pair
    replay $SRC_A --gps "$RX_GPS" --tag 4840d6 --tag 40621d --hold 1 tests/sdr/adsb_1090.jsonl
    wait_expect "U6 1090 MHz ADS-B" 30 'devices ADSB' \
        "dev('$AC_4840D6') is not None and dev('$AC_40621D') is not None" \
        "get(dev('$AC_4840D6'), 'adsb.device/adsb.device.icao') == '4840d6'" \
        "strip(get(dev('$AC_4840D6'), 'adsb.device/adsb.device.callsign')) == 'KLM1023'" \
        "ext(dev('$AC_4840D6'), 'heard_via') == 1 and ext(dev('$AC_4840D6'), 'heard_via_names') == '1090'" \
        "ext(dev('$AC_4840D6'), 'address') == '4840d6' and ext(dev('$AC_4840D6'), 'address_namespace') == 'icao'" \
        "freqs(dev('$AC_4840D6')) == {1090000}" \
        "(lambda d: aloc(d) is not None and $CPR_BOX)(dev('$AC_40621D'))" \
        "ext(dev('$AC_40621D'), 'heard_via') == 1"
    U6_OURS=$(devices ADSB | value "$U6_SUMMARY")
    adsb_status | expect "U6 the 1090 MHz packets tagged" \
        'get(D, "adsb.ext.status.tagged_1090") == 3' 'get(D, "adsb.ext.status.records") == 0' \
        'get(D, "adsb.ext.status.max_devices") == 4096'

    # The web UI module is served and loaded
    api /js/kismet.ui.adsb_ext.js | grep -q "Heard via"
    check "the UI module kismet.ui.adsb_ext.js is served" $?
    api /dynamic.js | grep -q "kismet_ui_adsb_ext"
    check "the UI module is in dynamic.js" $?
    api /js/kismet.ui.adsb_ext.js | "$PYTHON" -c "$UI_ROWS_CHECK"
    check "every UAT row of the UI module's details has its have bit" $?

    # U1 (M4): the same ICAO address on 1090 MHz and on UAT is one aircraft
    replay $SRC_A --gps "$RX_GPS" --tag a66ef1 --hold 0.5 tests/sdr/adsb_1090.jsonl
    replay $SRC_B --gps "$RX_GPS" --tag ex1 --hold 1 tests/sdr/uat978.jsonl
    M=$AC_A66EF1
    wait_expect "U1 one aircraft heard on 1090 MHz and UAT" 30 'devices ADSB' \
        "dev('$M') is not None" \
        "len([d for d in D if ext(d, 'address') == 'a66ef1' and ext(d, 'address_namespace') == 'icao']) == 1" \
        "freqs(dev('$M')) >= {1090000, 978000}" \
        "ext(dev('$M'), 'heard_via') == 3 and ext(dev('$M'), 'heard_via_names') == '1090, UAT'" \
        "get(dev('$M'), 'adsb.device/adsb.device.icao') == 'a66ef1'" \
        "strip(get(dev('$M'), 'adsb.device/kismet.adsb.icao_record/adsb.icao.regid')) == '5130E'" \
        "strip(get(dev('$M'), 'adsb.device/adsb.device.callsign')) == 'N123AB'" \
        "seen(dev('$M')) == 2" \
        "near(aloc(dev('$M')), (37.453380, -122.096429, 304.8))" \
        "ext(dev('$M'), 'position_via') == 'UAT' and ext(dev('$M'), 'last_via') == 'UAT'" \
        "uat(dev('$M'), 'track_deg') == 146 and uat(dev('$M'), 'vert_rate_fpm') == -192 and uat(dev('$M'), 'gs_kt') == 118" \
        "uat(dev('$M'), 'address_type') == 'adsb_icao' and uat(dev('$M'), 'relay') == 'none'" \
        "ext(dev('$M'), 'last_direct_time') > 0 and ext(dev('$M'), 'last_relayed_time') == 0"
    # The receiver's GPS is not the aircraft's (cfe427074: the device's location is the aircraft's)
    devices ADSB | expect "U1 the receiver's position is not put on the aircraft" \
        "aloc(dev('$M')) is not None and not near(aloc(dev('$M')), (37.1, -122.2), 0.01)"
    # ... nor on one whose records have no position (b0b0b0: a call sign only), however often
    replay $SRC_B --gps "$RX_GPS" --tag nopos --hold 1 tests/sdr/uat978.jsonl
    wait_expect "U1 an aircraft without a position has none, not the receiver's" 30 'devices ADSB' \
        "dev('$AC_B0B0B0') is not None and uat(dev('$AC_B0B0B0'), 'packets') == 2" \
        "nopos(dev('$AC_B0B0B0'))" \
        "strip(get(dev('$AC_B0B0B0'), 'adsb.device/adsb.device.callsign')) == 'NOPOS1'"

    # U1b: UAT first, then 1090 MHz. a00002 is the first entry of Kismet's ICAO database, which
    # cfe427074's lookup never finds (an upstream bug, fixed in R1): 1A and a blimp on R1, unknown
    # and an airplane on cfe427074, by the same lookup on both links. U1c checks a record found on both.
    replay $SRC_B --gps "$RX_GPS" --tag ex1b --hold 0.5 tests/sdr/uat978.jsonl
    replay $SRC_A --gps "$RX_GPS" --tag a00002 --hold 1 tests/sdr/adsb_1090.jsonl
    M=$AC_A00002
    wait_expect "U1b one aircraft, UAT first" 30 'devices ADSB' \
        "dev('$M') is not None and ext(dev('$M'), 'heard_via') == 3" \
        "freqs(dev('$M')) >= {1090000, 978000}" \
        "(strip(get(dev('$M'), 'adsb.device/kismet.adsb.icao_record/adsb.icao.regid')), get(dev('$M'), 'kismet.device.base.type')) in (('1A', 'Blimp'), ('Unknown', 'Airplane'))" \
        "strip(get(dev('$M'), 'adsb.device/adsb.device.callsign')) == 'GOODYR1'" \
        "near(aloc(dev('$M')), (40.0, -75.0))" \
        "len([d for d in D if ext(d, 'address') == 'a00002']) == 1"

    # U1c: the same with an aircraft both bases find in the ICAO database: a0630e, 124FC, a Bell
    # UH-1H (type 6): the device type the record gives, from the UAT record, kept by 1090 MHz
    replay $SRC_B --gps "$RX_GPS" --tag ex1c --hold 0.5 tests/sdr/uat978.jsonl
    M=$AC_A0630E
    wait_expect "U1c the ICAO record, from UAT alone" 30 'devices ADSB' \
        "strip(get(dev('$M'), 'adsb.device/kismet.adsb.icao_record/adsb.icao.regid')) == '124FC'" \
        "get(dev('$M'), 'kismet.device.base.type') == 'Helicopter'" \
        "get(dev('$M'), 'adsb.device/adsb.device.icao') == 'a0630e' and ext(dev('$M'), 'heard_via') == 2"
    replay $SRC_A --gps "$RX_GPS" --tag a0630e --hold 1 tests/sdr/adsb_1090.jsonl
    wait_expect "U1c one aircraft, UAT first" 30 'devices ADSB' \
        "dev('$M') is not None and ext(dev('$M'), 'heard_via') == 3" \
        "freqs(dev('$M')) >= {1090000, 978000}" \
        "strip(get(dev('$M'), 'adsb.device/kismet.adsb.icao_record/adsb.icao.regid')) == '124FC'" \
        "get(dev('$M'), 'kismet.device.base.type') == 'Helicopter'" \
        "strip(get(dev('$M'), 'adsb.device/adsb.device.callsign')) == 'N124FC'" \
        "near(aloc(dev('$M')), (41.0, -74.0, 609.6))" \
        "len([d for d in D if ext(d, 'address') == 'a0630e']) == 1"

    # U2 (M4): a self-assigned address that happens to be a66ef1's is a device of its own, never
    # looked up in the ICAO database
    replay $SRC_B --gps "$RX_GPS" --tag nonicao --hold 1 tests/sdr/uat978.jsonl
    N=$AC_Q1_A66EF1
    wait_expect "U2 a non-ICAO address" 30 'devices ADSB' \
        "dev('$N') is not None" \
        "get(dev('$N'), 'adsb.device/adsb.device.icao') == '~a66ef1'" \
        "strip(get(dev('$N'), 'adsb.device/kismet.adsb.icao_record/adsb.icao.regid')) == 'Unknown'" \
        "get(dev('$N'), 'adsb.device/kismet.adsb.icao_record/adsb.icao.icao') == 0" \
        "ext(dev('$N'), 'address_namespace') == 'uat_other' and ext(dev('$N'), 'icao') == 0" \
        "ext(dev('$N'), 'heard_via') == 2 and freqs(dev('$N')) == {978000}" \
        "get(dev('$N'), 'kismet.device.base.commonname') == 'UAT ~a66ef1'" \
        "near(aloc(dev('$N')), (37.46, -122.09, 365.76))" \
        "strip(get(dev('$AC_A66EF1'), 'adsb.device/kismet.adsb.icao_record/adsb.icao.regid')) == '5130E'" \
        "near(aloc(dev('$AC_A66EF1')), (37.453380, -122.096429, 304.8))" \
        "ext(dev('$AC_A66EF1'), 'heard_via') == 3"

    # U3: TIS-B/ADS-R of an ICAO address (qualifier 2), with mode status
    replay $SRC_B --gps "$RX_GPS" --tag ex2 --hold 1 tests/sdr/uat978.jsonl
    M=$AC_A8C2B1
    wait_expect "U3 TIS-B/ADS-R of an ICAO address" 30 'devices ADSB' \
        "dev('$M') is not None" \
        "ext(dev('$M'), 'heard_via') == 16 and ext(dev('$M'), 'heard_via_names') == 'TIS-B/ADS-R'" \
        "near(aloc(dev('$M')), (37.5, -122.1, 1524.0))" \
        "ext(dev('$M'), 'position_via') == 'TIS-B/ADS-R' and ext(dev('$M'), 'last_relayed_time') > 0" \
        "uat(dev('$M'), 'tisb_site_id') == 3 and uat(dev('$M'), 'emitter_category_code') == 'A1'" \
        "uat(dev('$M'), 'relay') == 'tisb_or_adsr' and uat(dev('$M'), 'address_type') == 'tisb_icao'" \
        "uat(dev('$M'), 'callsign') == 'N123AB' and strip(get(dev('$M'), 'adsb.device/adsb.device.callsign')) == 'N123AB'" \
        "uat(dev('$M'), 'alt_secondary_geo_ft') == 5100" \
        "uat(dev('$M'), 'have') == sum(1 << b for b in (0, 1, 2, 3, 4, 6, 18, 20, 21, 23, 24, 25, 26, 27, 28, 29, 31, 32, 33, 34, 37, 38, 39))" \
        "uat(dev('$M'), 'have_last') == uat(dev('$M'), 'have')" \
        "uat(dev('$M'), 'uat_in') == 1 and uat(dev('$M'), 'es_in') == 0 and uat(dev('$M'), 'acas') == 1"

    # U2b: the contract's third example, a ground vehicle with a self-assigned address
    replay $SRC_B --gps "$RX_GPS" --tag ex3 --hold 1 tests/sdr/uat978.jsonl
    M=$AC_Q1_D7E574
    wait_expect "U2b a ground vehicle (example 3)" 30 'devices ADSB' \
        "dev('$M') is not None and get(dev('$M'), 'adsb.device/adsb.device.icao') == '~d7e574'" \
        "ext(dev('$M'), 'address_namespace') == 'uat_other' and ext(dev('$M'), 'heard_via') == 2" \
        "strip(get(dev('$M'), 'adsb.device/kismet.adsb.icao_record/adsb.icao.regid')) == 'Unknown'" \
        "get(dev('$M'), 'kismet.device.base.commonname') == 'UAT ~d7e574'" \
        "near(aloc(dev('$M')), (0.001802, -0.004334, 0.0))" \
        "[uat(dev('$M'), f) for f in ('airground', 'gs_kt', 'heading_deg', 'heading_ref', 'length_m', 'width_m', 'utc_coupled')] == ['ground', 12, 50, 'true', 15.0, 23.0, 1]" \
        "not (uat(dev('$M'), 'have') >> 17) & 1"

    # U3b: a record with every field, then a surface record of the same aircraft
    replay $SRC_B --gps "$RX_GPS" --tag every --tag ground --hold 1 tests/sdr/uat978.jsonl
    M=$AC_0ABCDE
    wait_expect "U3b every field" 30 'devices ADSB' \
        "dev('$M') is not None and uat(dev('$M'), 'packets') == 2" \
        "get(dev('$M'), 'adsb.device/adsb.device.icao') == 'abcde' and ext(dev('$M'), 'address') == '0abcde'" \
        "uat(dev('$M'), 'have') == (1 << 40) - 1" \
        "uat(dev('$M'), 'uat_in') == 1 and uat(dev('$M'), 'es_in') == 1" \
        "uat(dev('$M'), 'have_last') == sum(1 << b for b in (0, 1, 2, 3, 4, 6, 9, 11, 12, 15, 16, 17, 19))" \
        "[uat(dev('$M'), f) for f in ('payload_type', 'rs_errors', 'nic', 'alt_baro_ft', 'alt_geo_ft', 'airground', 'ns_vel_kt', 'ew_vel_kt', 'gs_kt', 'track_deg', 'heading_deg', 'heading_ref', 'vert_rate_fpm', 'vert_rate_src')] == [0, 0, 10, 25, 3600, 'ground', 100, -50, 12, 333, 270, 'true', 640, 'baro']" \
        "[uat(dev('$M'), f) for f in ('length_m', 'width_m', 'position_offset', 'tisb_site_id', 'utc_coupled', 'emitter_category', 'emitter_category_code', 'callsign', 'squawk')] == [25.0, 34.0, 1, 5, 1, 9, 'B1', 'GLD42', '1200']" \
        "[uat(dev('$M'), f) for f in ('emergency', 'uat_version', 'sil', 'transmit_mso', 'nac_p', 'nac_v', 'nic_baro', 'cdti', 'acas', 'acas_ra_active', 'ident', 'atc_services', 'ms_heading_ref', 'alt_secondary_baro_ft', 'alt_secondary_geo_ft')] == [1, 2, 3, 44, 10, 2, 1, 1, 0, 0, 1, 1, 'magnetic', 3510, 3650]" \
        "near((uat(dev('$M'), 'lat'), uat(dev('$M'), 'lon')), (36.51, -121.51))" \
        "uat(dev('$M'), 'address_qualifier') == 0 and uat(dev('$M'), 'address_type') == 'adsb_icao' and uat(dev('$M'), 'relay') == 'none'" \
        "near(aloc(dev('$M')), (36.51, -121.51, 7.62))" \
        "strip(get(dev('$M'), 'adsb.device/adsb.device.callsign')) == 'GLD42'"

    # U4: a relayed position (TIS-B/ADS-R) is held while the aircraft is heard directly
    replay $SRC_A --gps "$RX_GPS" --tag 40621d --hold 0.3 tests/sdr/adsb_1090.jsonl
    replay $SRC_B --gps "$RX_GPS" --tag relayed --hold 1 tests/sdr/uat978.jsonl
    M=$AC_40621D
    wait_expect "U4 a relayed position held" 30 'devices ADSB' \
        "ext(dev('$M'), 'heard_via') == 17 and ext(dev('$M'), 'last_relayed_time') > 0" \
        "(lambda d: aloc(d) is not None and $CPR_BOX)(dev('$M'))" \
        "ext(dev('$M'), 'position_via') == ''" \
        "uat(dev('$M'), 'lat') == 10.0"
    adsb_status | expect "U4 status" 'get(D, "adsb.ext.status.relayed_held") >= 1' \
        'get(D, "adsb.ext.status.positions_1090") >= 1'

    # U4b: the hold needs a direct POSITION in the 10 s before, not any direct hearing. An aircraft
    # heard on 1090 MHz without a position (a1b2c3's DF11 all-call reply, a12345's DF17
    # identification) takes its TIS-B/ADS-R position; a ground station's DF18 (a54321, control
    # field 2) is TIS-B, not the aircraft heard directly
    U4B_ST0=$(adsb_status | value '(get(D, "adsb.ext.status.relayed_held"), get(D, "adsb.ext.status.positions_1090"))')
    replay $SRC_A --gps "$RX_GPS" --tag heardonly --hold 0.3 tests/sdr/adsb_1090.jsonl
    replay $SRC_B --gps "$RX_GPS" --tag relayed2 --hold 1 tests/sdr/uat978.jsonl
    wait_expect "U4b relayed positions of aircraft heard directly without one" 30 'devices ADSB' \
        "near(aloc(dev('$AC_A1B2C3')), (33.1, -97.2, 914.4))" \
        "ext(dev('$AC_A1B2C3'), 'position_via') == 'TIS-B/ADS-R' and ext(dev('$AC_A1B2C3'), 'heard_via') == 17" \
        "ext(dev('$AC_A1B2C3'), 'last_direct_time') > 0" \
        "near(aloc(dev('$AC_A12345')), (37.6, -122.2, 1828.8))" \
        "ext(dev('$AC_A12345'), 'position_via') == 'TIS-B/ADS-R' and ext(dev('$AC_A12345'), 'heard_via') == 17" \
        "near(aloc(dev('$AC_A54321')), (37.7, -122.3, 2133.6))" \
        "ext(dev('$AC_A54321'), 'position_via') == 'TIS-B/ADS-R'" \
        "ext(dev('$AC_A54321'), 'heard_via') == 20 and ext(dev('$AC_A54321'), 'heard_via_names') == 'TIS-B, TIS-B/ADS-R'" \
        "ext(dev('$AC_A54321'), 'last_direct_time') == 0 and ext(dev('$AC_A54321'), 'last_relayed_time') > 0" \
        "freqs(dev('$AC_A54321')) == {1090000, 978000}"
    adsb_status | expect "U4b status: none held, no 1090 MHz position" \
        "get(D, 'adsb.ext.status.relayed_held') == $U4B_ST0[0]" \
        "get(D, 'adsb.ext.status.positions_1090') == $U4B_ST0[1]"

    # U5: phy_adsb's parsed-JSON path takes an ICAO address as a string and as a number
    U5_N0=$(devices ADSB '["kismet.device.base.key"]' | value 'n()')
    replay $SRC_A --gps "$RX_GPS" --tag str --tag num --tag bad --hold 1 tests/sdr/rtladsb_json.jsonl
    M=$AC_4B1814
    wait_expect "U5 the ICAO address of an RTLadsb record, string or number" 30 'devices ADSB' \
        "dev('$M') is not None and get(dev('$M'), 'kismet.device.base.packets.total') == 2" \
        "get(dev('$M'), 'adsb.device/adsb.device.icao') == '4b1814'" \
        "strip(get(dev('$M'), 'adsb.device/adsb.device.callsign')) == 'SWR123'" \
        "ext(dev('$M'), 'heard_via') == 1" \
        "n() == $U5_N0 + 1"
    if [ -n "$SDR_KISMET" ]; then
        skip "U5 Kismet's log" "not this script's Kismet (SDR_KISMET)"
    elif log_has 'type_error|error processing json'; then
        check "U5 no type_error or JSON error in Kismet's log" 1
    else
        check "U5 no type_error or JSON error in Kismet's log" 0
    fi

    # U9: other JSON types than uat978 (exact) are not the extension's: no device anywhere
    ALL0=$(api /devices/views/all/devices.json '{"fields": ["kismet.device.base.key"]}' | value 'n()')
    REC0=$(adsb_status | value 'get(D, "adsb.ext.status.records")')
    replay $SRC_B --gps "$RX_GPS" --tag unknown --tag 4840d6 --hold 1 tests/sdr/uat978.jsonl tests/sdr/adsb_1090.jsonl
    wait_expect "U9 (the 1090 MHz frame after them heard by B)" 30 'devices ADSB' "seen(dev('$AC_4840D6')) == 2"
    api /devices/views/all/devices.json '{"fields": ["kismet.device.base.key"]}' | expect "U9 unknown JSON types" "n() == $ALL0"
    adsb_status | expect "U9 status" "get(D, 'adsb.ext.status.records') == $REC0"

    # U7: hostile records; then a good one, which is still taken
    ST0=$(adsb_status | value '(get(D, "adsb.ext.status.rejected_json"), get(D, "adsb.ext.status.rejected_address"), get(D, "adsb.ext.status.fields_dropped"), get(D, "adsb.ext.status.records"))')
    N0=$(devices ADSB '["kismet.device.base.key"]' | value 'n()')
    "$PYTHON" -c "$HOSTILE_EXPECT" tests/sdr/uat978_hostile.jsonl > "$WORK/u7.expect"
    read -r U7_RJ U7_RA U7_OK U7_DROPPED < "$WORK/u7.expect"
    echo "   uat978_hostile.jsonl: $U7_RJ rejected_json, $U7_RA rejected_address, $U7_OK taken, $U7_DROPPED fields dropped"
    replay $SRC_B --gps "$RX_GPS" --tag hostile --interval 0.01 --hold 1 tests/sdr/uat978_hostile.jsonl
    replay $SRC_B --gps "$RX_GPS" --tag c0ffee --hold 1 tests/sdr/uat978.jsonl
    wait_expect "U7 a good record after the hostile ones is taken" 30 'devices ADSB' "dev('$AC_C0FFEE') is not None"
    set --
    while IFS= read -r e; do
        [ -n "$e" ] && set -- "$@" "$e"
    done <<EOF
$(tail -n +2 "$WORK/u7.expect")
EOF
    devices ADSB | expect "U7 hostile records" "$@" \
        "n() == $N0 + $U7_OK + 1"
    adsb_status | expect "U7 status" \
        "get(D, 'adsb.ext.status.rejected_json') - $ST0[0] == $U7_RJ" \
        "get(D, 'adsb.ext.status.rejected_address') - $ST0[1] == $U7_RA" \
        "get(D, 'adsb.ext.status.fields_dropped') - $ST0[2] == $U7_DROPPED" \
        "get(D, 'adsb.ext.status.records') - $ST0[3] == $U7_RJ + $U7_RA + $U7_OK + 1"
    stop_kismet

    # U6 and U5 against an image without the extension: 1090 MHz the same, and the RTLadsb record
    # with a string ICAO address refused there (the bug)
    if start_baseline uat-base; then
        replay $SRC_A --gps "$RX_GPS" --tag str --tag 4840d6 --tag 40621d --hold 1 tests/sdr/rtladsb_json.jsonl tests/sdr/adsb_1090.jsonl
        wait_expect "U6 baseline: the same 1090 MHz devices" 30 'devices ADSB' \
            "(lambda d: aloc(d) is not None and $CPR_BOX)(dev('$AC_40621D'))" \
            "$U6_SUMMARY == $U6_OURS"
        devices ADSB | expect "U5 baseline: a string ICAO address makes no device there (the bug)" \
            "dev('$AC_4B1814') is None"
        stop_kismet
    elif [ -z "$SDR_KISMET" ]; then
        skip "U6/U5 against the baseline" "BASELINE_IMAGE is not set"
    fi
fi

# U8: adsb_ext_max_devices caps the new aircraft the extension makes
if want uatcap && start_kismet uatcap adsb_ext_max_devices=20; then
    replay $SRC_B --gps "$RX_GPS" --tag cap --interval 0.01 --hold 1 tests/sdr/uat978.jsonl
    wait_expect "U8 all 50 records handled" 30 'adsb_status' 'get(D, "adsb.ext.status.records") == 50'
    U8_N=$(devices ADSB '["kismet.device.base.key"]' | value 'n()')
    echo "   $U8_N devices"
    adsb_status | expect "U8 the cap" \
        "20 <= $U8_N <= 22" \
        "get(D, 'adsb.ext.status.rejected_capped') == 50 - $U8_N" \
        "get(D, 'adsb.ext.status.max_devices') == 20"
    stop_kismet
fi
# U10: records done out of order (Kismet's packet threads can finish a newer one first): a value is
# taken only from a record no older than the one it came from. a12345 heard on UAT at T+20, then
# older: a TIS-B record of it (T), a direct UAT one elsewhere (T+5) and its 1090 MHz DF17 (T+10).
# override_remote_timestamp=false, so that Kismet keeps each record's time (its default takes its own)
if want uatorder && start_kismet uatorder override_remote_timestamp=false; then
    T=$(($(date +%s) - 120))
    U10_REC='"address":"a12345","icao":true,"payload_type":0,"freq_khz":978000,"rs_errors":0,"nic":9,"alt_geo_ft":1000,"airground":"airborne_subsonic"'
    {
        echo "{\"type\":\"uat978\",\"ts\":[$((T + 20)),0],\"json\":{$U10_REC,\"address_qualifier\":0,\"address_type\":\"adsb_icao\",\"relay\":\"none\",\"lat\":37.5,\"lon\":-122.0}}"
        echo '{"sleep":0.5}'
        echo "{\"type\":\"uat978\",\"ts\":[$T,0],\"json\":{$U10_REC,\"address_qualifier\":2,\"address_type\":\"tisb_icao\",\"relay\":\"tisb_or_adsr\",\"lat\":37.3,\"lon\":-122.4}}"
        echo "{\"type\":\"uat978\",\"ts\":[$((T + 5)),0],\"json\":{$U10_REC,\"address_qualifier\":0,\"address_type\":\"adsb_icao\",\"relay\":\"none\",\"lat\":37.2,\"lon\":-122.5}}"
    } | replay $SRC_B --gps "$RX_GPS" --hold 1 -
    check "U10: the UAT records replayed" $?
    echo "{\"type\":\"adsb\",\"ts\":[$((T + 10)),0],\"json\":{\"adsb\":\"*8DA12345203B1CB30428205AD44F;\"}}" |
        replay $SRC_A --gps "$RX_GPS" --hold 1 -
    check "U10: the 1090 MHz frame replayed" $?
    M=$AC_A12345
    wait_expect "U10 the newest record's values kept" 30 'devices ADSB' \
        "dev('$M') is not None and uat(dev('$M'), 'packets') == 3 and ext(dev('$M'), 'heard_via') == 1 | 2 | 16" \
        "ext(dev('$M'), 'last_via') == 'UAT'" "ext(dev('$M'), 'position_via') == 'UAT'" \
        "ext(dev('$M'), 'last_direct_time') == $T + 20" "ext(dev('$M'), 'last_relayed_time') == $T" \
        "uat(dev('$M'), 'last_time') == $T + 20" "uat(dev('$M'), 'address_qualifier') == 0" \
        "uat(dev('$M'), 'relay') == 'none'" \
        "near((uat(dev('$M'), 'lat'), uat(dev('$M'), 'lon')), (37.5, -122.0))" \
        "near(aloc(dev('$M')), (37.5, -122.0))"
    stop_kismet
fi
# ---- uat978 and 1090 MHz cases (end) ----
# ---- RADIOSONDE cases (begin) ----
# Radiosondes: the RADIOSONDE phy (phy_radiosonde.h). Its "RADIOSONDE" records come over an rtl433
# source, source S, as the app's radiosonde dongle offers it; phy_sensor keeps its "RTL433" ones.
# A sonde's MAC is made of its serial key (radiosonde_records.h, sonde_mac() below).
SRC_S="--source rtl433 --serial 00000003 --channel 404.850000MHz"
RS_FILE=tests/sdr/radiosonde.jsonl
RS_STATUS=/phy/RADIOSONDE/status.json
DS='dev("52:7C:8F:48:4E:2C")'          # S1234567, the RS41-SGP
DT='dev("52:6E:BA:5E:EA:33")'          # T2310123, the encrypted RS41-SGM
DI='dev("52:68:92:C3:17:E6")'          # IMET4-402.0-20261123T111820Z
DM20='dev("52:9B:75:0C:72:39")'        # M20-105-1-12345
DI5='dev("52:F6:DD:AA:B6:91")'         # IMET5-55667788
S1_MACS='["52:7C:8F:48:4E:2C", "52:6E:BA:5E:EA:33", "52:68:92:C3:17:E6", "52:80:F5:91:2C:FA", "52:9E:CD:75:E2:6F", "52:9B:75:0C:72:39", "52:F6:DD:AA:B6:91", "52:FE:E6:F2:43:63"]'
# The RFSENSOR devices of tests/sdr/rtl433.jsonl as phy_sensor makes them on a Kismet without the
# RADIOSONDE phy (esp32c5-kismet:ngv, cfe427074); with BASELINE_IMAGE they are taken from it live
RFSENSOR_SUMMARY='sorted((get(d, "kismet.device.base.macaddr"), get(d, "kismet.device.base.commonname"), get(d, "kismet.device.base.type")) for d in D)'
RFSENSOR_BASE="[('03:BF:BF:01:2C:08', 'RS41-S1234567', 'Sensor'), ('06:D2:0B:05:8F:22', 'Acurite-Tower-1234', 'Sensor')]"

sonde_status() {  # the phy's counters
    api "$RS_STATUS"
}

# S7's checks, from radiosonde_hostile.jsonl's "# expect" lines: a line of totals (records,
# rejected_json, rejected_serial, rejected_type, taken, fields dropped), then one Python expression
# a line for each record taken: its device is there, without the fields it dropped
RS_HOSTILE=$(cat <<'PY'
import json, sys

BITS = {"subtype": 0, "decoder": 1, "freq_hz": 2, "snr_db": 3, "frame": 4, "datetime": 5, "datetime_ref": 6,
        "lat": 7, "lon": 7, "alt_m": 8, "position_ref": 9, "vel_h_ms": 10, "vel_v_ms": 11, "heading_deg": 12,
        "temp_c": 13, "humidity_pct": 14, "pressure_hpa": 15, "sats": 16, "batt_v": 17, "burst_timer_s": 18,
        "encrypted": 19, "tx_freq_khz": 20, "serial_derived": 21}

def mac(key):
    h = 0xcbf29ce484222325
    for c in b"RADIOSONDE\0" + key.encode():
        h = ((h ^ c) * 0x100000001b3) & 0xFFFFFFFFFFFFFFFF
    return ":".join("%02X" % b for b in [0x52] + [(h >> s) & 0xFF for s in (56, 48, 40, 32, 24)])

n = {"ok": 0, "rejected_json": 0, "rejected_serial": 0, "rejected_type": 0}
dropped = 0
out = []
want = None
for line in open(sys.argv[1], encoding="utf-8"):
    line = line.rstrip("\n")
    if line.startswith("# expect "):
        want = line[len("# expect "):].split(" -- ")[0].split()
        continue
    if not line.strip() or line.startswith("#"):
        continue
    status, flags = want[0], dict(w.split("=", 1) for w in want[1:])
    n[status] += 1
    want = None
    if status != "ok":
        continue
    dropped += int(flags.get("dropped", 0))
    rec = json.loads(line)["json"]
    serial = (json.loads(rec) if isinstance(rec, str) else rec)["serial"]
    mask = 0
    for f in flags.get("missing", "").split(","):
        if f:
            mask |= 1 << BITS[f]
    out.append('dev("%s") is not None and not int(sonde(dev("%s"), "have", 0)) & %d' % (mac(serial), mac(serial), mask))
print(sum(n.values()), n["rejected_json"], n["rejected_serial"], n["rejected_type"], n["ok"], dropped)
print("\n".join(out))
PY
)

# 1000 records made from valid ones, each changed at random (bytes flipped, cut, spliced, JSON's
# own characters put in), as JSON Lines for sdr_replay.py's standard input
RS_FUZZ=$(cat <<'PY'
import json, random
r = random.Random(20261124)
seeds = [json.dumps(json.loads(l)["json"], separators=(",", ":")) for l in open("tests/sdr/radiosonde.jsonl", encoding="utf-8")
         if l.startswith('{"type":"RADIOSONDE","tag":"s1"')]
special = '{}[]",:\\0123456789.eE+-tfnul \x01\x7f'
for i in range(1000):
    s = list(r.choice(seeds))
    for _ in range(r.randint(1, 6)):
        k = r.randrange(5)
        if k == 0 and s:
            s[r.randrange(len(s))] = chr(r.randrange(32, 127))
        elif k == 1 and s:
            del s[r.randrange(len(s)):]
        elif k == 2:
            s.insert(r.randrange(len(s) + 1), r.choice(special))
        elif k == 3 and s:
            a = r.randrange(len(s)); s[a:a] = s[a:a + r.randint(1, 20)]
        else:
            s += list(r.choice(seeds)[r.randrange(40):])
    print(json.dumps({"type": "RADIOSONDE", "json": "".join(s)}))
PY
)

if want sonde external; then
    # S5a, with BASELINE_IMAGE: the RFSENSOR devices a Kismet without this phy makes of rtl433.jsonl,
    # and that it makes nothing of the RADIOSONDE records
    rfsensor_want=$RFSENSOR_BASE
    if start_baseline sonde-baseline; then
        replay $SRC_S --gps "$RX_GPS" --tag s5 tests/sdr/rtl433.jsonl
        check "S5a baseline: rtl433.jsonl replayed" $?
        replay $SRC_S --gps "$RX_GPS" --tag s1 "$RS_FILE"
        check "S5a baseline: the s1 sondes replayed" $?
        wait_expect "S5a baseline RFSENSOR" 20 'devices RFSENSOR' 'n() == 2'
        rfsensor_want=$(devices RFSENSOR | value "$RFSENSOR_SUMMARY")
        echo "   baseline RFSENSOR devices: $rfsensor_want"
        [ "$rfsensor_want" = "$RFSENSOR_BASE" ]
        check "S5a baseline: the RFSENSOR devices are the ones this script knows" $?
        api /devices/views/all/devices.json '{"fields": ["kismet.device.base.phyname"]}' |
            expect "S5a baseline: the sondes' records made nothing" 'n() == 2'
        stop_kismet
    else
        skip "S5a baseline" "BASELINE_IMAGE is not set (or SDR_KISMET is): RFSENSOR compared with what $RFSENSOR_BASE says"
    fi

    start_kismet sonde
    # The web UI module (the Radiosondes tab) is served and loaded
    api /js/kismet.ui.radiosonde.js | grep -q "Radiosondes"
    check "the UI module kismet.ui.radiosonde.js is served" $?
    api /dynamic.js | grep -q "kismet_ui_radiosonde"
    check "the radiosonde UI module is in dynamic.js" $?
    # S5a: the interim RFSENSOR record and an ordinary rtl_433 sensor go to phy_sensor as before
    replay $SRC_S --gps "$RX_GPS" --tag s5 tests/sdr/rtl433.jsonl
    check "S5a: rtl433.jsonl replayed" $?
    wait_expect "S5a RFSENSOR first" 20 'devices RFSENSOR' 'n() == 2' "$RFSENSOR_SUMMARY == $rfsensor_want"
    devices RADIOSONDE | expect "S5a: no RADIOSONDE device" 'n() == 0'
    sonde_status | expect "S5a: the phy's status" 'D["radiosonde.status.records"] == 0' \
        'D["radiosonde.status.location"] == "target"' 'D["radiosonde.status.max_devices"] == 1024' \
        'D["radiosonde.status.track_interval"] == 10'

    # S1: one sonde of each decoder, the device at the sonde's position (target)
    replay $SRC_S --gps "$RX_GPS" --tag s1 "$RS_FILE"
    check "S1: the s1 sondes replayed" $?
    wait_expect "S1 every type" 20 'devices RADIOSONDE' 'n() == 8' "all(dev(m) is not None for m in $S1_MACS)" \
        "all(sonde(dev(m), 'frames') == 1 for m in $S1_MACS)"
    devices RADIOSONDE | expect "S1 RS41-SGP" \
        "sonde($DS, 'serial') == 'S1234567'" "sonde($DS, 'serial_key') == 'S1234567'" \
        "sonde($DS, 'type') == 'RS41'" "sonde($DS, 'subtype') == 'RS41-SGP'" "sonde($DS, 'decoder') == 'rs41mod'" \
        "sonde($DS, 'freq_hz') == 405300054" "near(sonde($DS, 'snr_db'), 23.4)" "sonde($DS, 'frame') == 5052" \
        "sonde($DS, 'datetime') == '2026-11-23T11:32:18.999Z'" "sonde($DS, 'datetime_ref') == 'GPS'" \
        "near(sonde($DS, 'reported_lat'), 37.66937)" "near(sonde($DS, 'reported_lon'), -121.12117)" \
        "near(sonde($DS, 'reported_alt'), 28560.22311)" "sonde($DS, 'reported_time') > 0" \
        "sonde($DS, 'position_ref') == 'GPS'" "near(sonde($DS, 'vel_h'), 17.55852)" \
        "near(sonde($DS, 'vel_v'), 6.83796)" "near(sonde($DS, 'heading'), 267.70507)" \
        "near(sonde($DS, 'temp'), -54.3)" "near(sonde($DS, 'humidity'), 12.1)" "near(sonde($DS, 'pressure'), 15.02)" \
        "sonde($DS, 'weather_time') > 0" "sonde($DS, 'sats') == 8" "near(sonde($DS, 'batt'), 2.7)" \
        "sonde($DS, 'tx_freq_khz') == 405300" "sonde($DS, 'encrypted') == 0" "sonde($DS, 'burst_timer_time') == 0" \
        "near(sonde($DS, 'max_alt'), 28560.22311)" "sonde($DS, 'max_alt_time') > 0" \
        "len(sonde($DS, 'track')) == 1" "near(sonde($DS, 'track')[0]['radiosonde.track.alt'], 28560.22311)" \
        "sonde($DS, 'have') == sonde($DS, 'have_last') == ((1 << 18) - 1) | (1 << 20)" \
        "freqs($DS) == {405300}" "get($DS, 'kismet.device.base.channel') == '405.300MHz'" \
        "get($DS, 'kismet.device.base.type') == 'Radiosonde'" "get($DS, 'kismet.device.base.commonname') == 'S1234567'" \
        "get($DS, 'kismet.device.base.manuf') == 'RS41'" "get($DS, 'kismet.device.base.phyname') == 'RADIOSONDE'" \
        "near(loc($DS), (37.66937, -121.12117, 28560.2))" "rloc($DS) is None or near(rloc($DS), (37.66937, -121.12117))" \
        "near(sonde($DS, 'receiver_lat'), 37.1)" "near(sonde($DS, 'receiver_lon'), -122.2)" \
        "near(sonde($DS, 'receiver_alt'), 30)" "sonde($DS, 'receiver_time') > 0" "seen($DS) == 1"
    # A Kismet with a device's reported location (kismet-2026-10-R1 and its releases, whose version
    # says ".R"; not cfe427074): the sonde's position is there too, and the encrypted one has none
    if [ "$(api /system/status.json | value '".R" in str(get(D, "kismet.system.version", ""))')" = True ]; then
        devices RADIOSONDE | expect "S1 reported location (a release with reported locations)" \
            "near(rloc($DS), (37.66937, -121.12117, 28560.2))" "rloc($DT) is None" \
            "near(loc($DS), (37.66937, -121.12117, 28560.2))"
    fi
    devices RADIOSONDE | expect "S1 encrypted RS41-SGM" \
        "sonde($DT, 'encrypted') == 1" "near(sonde($DT, 'batt'), 2.9)" "sonde($DT, 'reported_time') == 0" \
        "loc($DT) is None" "rloc($DT) is None" "near(sonde($DT, 'receiver_lat'), 37.1)" \
        "len(sonde($DT, 'track')) == 0" "sonde($DT, 'max_alt_time') == 0" "freqs($DT) == {403000}"
    devices RADIOSONDE | expect "S1 iMet-4" \
        "sonde($DI, 'serial_derived') == 1" "sonde($DI, 'serial_key') == sonde($DI, 'serial') == 'IMET4-402.0-20261123T111820Z'" \
        "sonde($DI, 'position_ref') == 'MSL'" "sonde($DI, 'datetime') == '11:32:10Z'" "freqs($DI) == {401990}" \
        "near(loc($DI), (36.92, -122.29, 5432))" "get($DI, 'kismet.device.base.manuf') == 'IMET4'"
    devices RADIOSONDE | expect "S1 M20 and iMet-54" \
        "not sonde($DM20, 'have') & (1 << 16)" "near(sonde($DM20, 'pressure'), 300.25)" \
        "sonde($DI5, 'have') == (1 << 1) | (1 << 2) | (1 << 3) | (1 << 7) | (1 << 8) | (1 << 9) | (1 << 13) | (1 << 14)" \
        "get($DI5, 'kismet.device.base.manuf') == 'IMET54'"

    # S2: iMet-4 names: 1 s and 55.8 kHz from S1's is that sonde; 20 s later another; the frequency alone
    merged0=$(sonde_status | value 'D["radiosonde.status.imet4_merged"]')
    replay $SRC_S --gps "$RX_GPS" --tag s2 "$RS_FILE"
    check "S2: the s2 iMet-4 names replayed" $?
    wait_expect "S2 iMet-4 names" 20 'devices RADIOSONDE' 'n() == 10' \
        "sonde($DI, 'serial') == 'IMET4-402.0-20261123T111821Z'" \
        "sonde($DI, 'serial_key') == 'IMET4-402.0-20261123T111820Z'" "sonde($DI, 'frames') == 2" \
        "freqs($DI) == {401990, 402050}" \
        "sonde(dev(sonde_mac('IMET4-402.0-20261123T111840Z')), 'serial_key') == 'IMET4-402.0-20261123T111840Z'" \
        "sonde(dev('52:75:A3:57:D1:9E'), 'serial_key') == 'IMET4-402.0'" \
        "sonde(dev('52:75:A3:57:D1:9E'), 'serial') == 'IMET4-401994'"
    sonde_status | expect "S2: one name merged" "D['radiosonde.status.imet4_merged'] == $merged0 + 1"

    # S6: records of other types, "RADIOSONDE2" and "radiosonde", make nothing; S6000000 after them does
    all0=$(api /devices/views/all/devices.json '{"fields": ["kismet.device.base.key"]}' | value 'n()')
    records0=$(sonde_status | value 'D["radiosonde.status.records"]')
    replay $SRC_S --gps "$RX_GPS" --tag s6 "$RS_FILE"
    check "S6: the s6 records replayed" $?
    wait_expect "S6 other types" 20 'devices RADIOSONDE' "dev(sonde_mac('S6000000')) is not None"
    api /devices/views/all/devices.json | expect "S6: no device from another type" "n() == $all0 + 1" \
        "dev(sonde_mac('S6666666')) is None and dev(sonde_mac('S6666667')) is None"
    sonde_status | expect "S6: only S6000000 counted" "D['radiosonde.status.records'] == $records0 + 1"

    # S7: hostile and malformed records, then a valid one
    "$PYTHON" -c "$RS_HOSTILE" tests/sdr/radiosonde_hostile.jsonl | tr -d '\r' > "$WORK/rs-hostile.txt"
    read -r h_records h_json h_serial h_type h_ok h_dropped < "$WORK/rs-hostile.txt"
    echo "   radiosonde_hostile.jsonl: $h_records records, $h_json rejected_json, $h_serial rejected_serial, $h_type rejected_type, $h_ok taken with $h_dropped fields dropped"
    st0=$(sonde_status | value '[D["radiosonde.status." + k] for k in ("records", "rejected_json", "rejected_serial", "rejected_type", "fields_dropped", "rejected_capped")]')
    n0=$(devices RADIOSONDE '["kismet.device.base.key"]' | value 'n()')
    replay $SRC_S --gps "$RX_GPS" --interval 0.005 tests/sdr/radiosonde_hostile.jsonl
    check "S7: radiosonde_hostile.jsonl replayed" $?
    replay $SRC_S --gps "$RX_GPS" --tag s7 "$RS_FILE"
    check "S7: S7777777 replayed after them" $?
    set --
    while IFS= read -r e; do
        [ -n "$e" ] && set -- "$@" "$e"
    done <<EOF
$(tail -n +2 "$WORK/rs-hostile.txt")
EOF
    wait_expect "S7 hostile" 30 'devices RADIOSONDE' "dev(sonde_mac('S7777777')) is not None" \
        "n() == $n0 + $h_ok + 1" "$@"
    devices RADIOSONDE | expect "S7: snr_db and sats without an upper bound (radiosonde.md, 2026-11-24)" \
        "sonde(dev(sonde_mac('BAD016')), 'snr_db') == 120.0 and (int(sonde(dev(sonde_mac('BAD016')), 'have', 0)) >> 3) & 1" \
        "sonde(dev(sonde_mac('BAD050')), 'sats') == 70 and (int(sonde(dev(sonde_mac('BAD050')), 'have', 0)) >> 16) & 1"
    devices RADIOSONDE | expect "S7: the HTML subtype is kept as text, for the UI to escape" \
        "any(sonde(d, 'subtype') == '<img src=x onerror=alert(1)>' for d in D)"
    sonde_status | expect "S7: the counters add up to the file's" \
        "D['radiosonde.status.records'] == $st0[0] + $h_records + 1" \
        "D['radiosonde.status.rejected_json'] == $st0[1] + $h_json" \
        "D['radiosonde.status.rejected_serial'] == $st0[2] + $h_serial" \
        "D['radiosonde.status.rejected_type'] == $st0[3] + $h_type" \
        "D['radiosonde.status.fields_dropped'] == $st0[4] + $h_dropped" \
        "D['radiosonde.status.rejected_capped'] == $st0[5]"

    # S7b: 1000 records changed at random: nothing breaks, each one is counted
    records0=$(sonde_status | value 'D["radiosonde.status.records"]')
    "$PYTHON" -c "$RS_FUZZ" | replay $SRC_S --interval 0.002 -
    check "S7b: 1000 changed records replayed" $?
    wait_expect "S7b fuzzed records" 30 'sonde_status' "D['radiosonde.status.records'] == $records0 + 1000"
    api /system/status.json | expect "S7b: Kismet still answers" 'D is not None and "kismet.system.timestamp.sec" in D'

    # S5b: the RFSENSOR devices are still exactly those of S5a
    devices RFSENSOR | expect "S5b RFSENSOR after" 'n() == 2' "$RFSENSOR_SUMMARY == $rfsensor_want"
    log_has 'RADIOSONDE: radiosondes from the Android app' && log_has 'Detected new radiosonde S1234567 \(RS41\)'
    rc=$?
    [ $rc -eq 2 ] && skip "S1: Kismet's messages" "no log of an external Kismet" || check "S1: Kismet said it started the phy and found S1234567" $rc
    stop_kismet
fi

if want sondetrack; then
    # S3: a track point for each record (radiosonde_track_interval=0), the last 60 kept, max_alt the highest
    start_kismet sondetrack radiosonde_track_interval=0
    replay $SRC_S --gps "$RX_GPS" --interval 0.02 --tag s3 "$RS_FILE"
    check "S3: the s3 climb replayed" $?
    wait_expect "S3 track" 30 'devices RADIOSONDE' "sonde($DS, 'frames') == 101" "len(sonde($DS, 'track')) == 60" \
        "near(sonde($DS, 'track')[0]['radiosonde.track.alt'], 5100)" \
        "near(sonde($DS, 'track')[-1]['radiosonde.track.alt'], 500)" \
        "all(a['radiosonde.track.time'] <= b['radiosonde.track.time'] for a, b in zip(sonde($DS, 'track'), sonde($DS, 'track')[1:]))" \
        "near(sonde($DS, 'max_alt'), 10900)" "near(sonde($DS, 'reported_alt'), 500)" "near(loc($DS), (37.6, -121.2, 500))"
    sonde_status | expect "S3: the status" "D['radiosonde.status.track_interval'] == 0"
    stop_kismet
fi

if want sonderx; then
    # S4: radiosonde_location=receiver: the device where the receiver was, the sonde's position kept
    start_kismet sonderx radiosonde_location=receiver
    replay $SRC_S --gps "$RX_GPS" --tag s1 "$RS_FILE"
    check "S4: the s1 sondes replayed" $?
    wait_expect "S4 receiver mode" 20 'devices RADIOSONDE' 'n() == 8' "near(loc($DS), (37.1, -122.2, 30))" \
        "near(sonde($DS, 'reported_lat'), 37.66937)" "near(sonde($DS, 'reported_lon'), -121.12117)" \
        "near(loc($DT), (37.1, -122.2))" "sonde($DT, 'reported_time') == 0" \
        "rloc($DS) is None or near(rloc($DS), (37.66937, -121.12117))" "len(sonde($DS, 'track')) == 1"
    sonde_status | expect "S4: the status" "D['radiosonde.status.location'] == 'receiver'"
    log_has 'radiosonde_location=receiver'
    check "S4: Kismet said where the devices are" $?
    stop_kismet
fi

if want sondecap; then
    # S8: a flood of 2000 sondes against radiosonde_max_devices=100; and a radiosonde_location that is
    # neither, which is target with a message
    start_kismet sondecap radiosonde_max_devices=100 radiosonde_location=sideways
    replay $SRC_S --interval 0.002 --tag s8 "$RS_FILE"
    check "S8: 2000 sondes replayed" $?
    wait_expect "S8 flood" 60 'sonde_status' "D['radiosonde.status.records'] == 2000"
    ndev=$(devices RADIOSONDE '["kismet.device.base.key"]' | value 'n()')
    echo "   $ndev RADIOSONDE devices"
    [ "$ndev" -ge 100 ] && [ "$ndev" -le 102 ]
    check "S8: 100 to 102 devices (the cap is approximate)" $?
    sonde_status | expect "S8: the status" "D['radiosonde.status.rejected_capped'] == 2000 - $ndev" \
        "D['radiosonde.status.max_devices'] == 100" "D['radiosonde.status.location'] == 'target'"
    mem=$(docker stats --no-stream --format '{{.MemUsage}}' "$CONTAINER" | cut -d/ -f1 | tr -d ' ')
    echo "   memory $mem"
    printf '%s' "\"$mem\"" | expect "S8: memory under 1 GiB" \
        'isinstance(D, str) and (not D.endswith(("GiB", "GB", "TiB")) or float(D[:-3]) < 1.0)'
    [ "$(grep -c 'radiosondes are tracked (radiosonde_max_devices)' "$WORK/kismet-$GROUP.log")" -eq 1 ]
    check "S8: the cap said once" $?
    log_has 'radiosonde_location=sideways is not target or receiver'
    check "S8: a bad radiosonde_location is said" $?
    stop_kismet
fi

if want sonde2; then
    # S9: in another Kismet, one sonde from two decoders: the same device, the same MAC
    start_kismet sonde2
    replay $SRC_S --gps "$RX_GPS" --tag s9 "$RS_FILE"
    check "S9: the s9 records replayed" $?
    wait_expect "S9 restart" 20 'devices RADIOSONDE' 'n() == 1' "$DS is not None" "sonde($DS, 'frames') == 2" \
        "sonde($DS, 'decoder') == 'other'" "sonde($DS, 'subtype') == 'x'" \
        "len(sonde($DS, 'track')) == 1"
    stop_kismet
fi
if want sondeorder; then
    # S10: records done out of order (Kismet's packet threads can finish a newer one first): a value
    # is taken only from a record no older than the one it came from. S7654321 at T+20, then at T;
    # override_remote_timestamp=false, so that Kismet keeps each record's time (its default takes its own)
    start_kismet sondeorder override_remote_timestamp=false
    T=$(($(date +%s) - 120))
    S10_REC='"serial":"S7654321","type":"RS41","subtype":"RS41-SG","decoder":"rs41mod"'
    {
        echo "{\"type\":\"RADIOSONDE\",\"ts\":[$((T + 20)),0],\"gps\":{\"lat\":37.2,\"lon\":-122.3,\"alt\":10},\"json\":{$S10_REC,\"freq_hz\":405100000,\"snr_db\":30.0,\"frame\":200,\"lat\":37.5,\"lon\":-122.0,\"alt_m\":1000,\"temp_c\":-5.0}}"
        echo '{"sleep":0.5}'
        echo "{\"type\":\"RADIOSONDE\",\"ts\":[$T,0],\"gps\":{\"lat\":37.0,\"lon\":-122.6,\"alt\":20},\"json\":{$S10_REC,\"freq_hz\":403900000,\"snr_db\":10.0,\"frame\":180,\"lat\":37.3,\"lon\":-122.4,\"alt_m\":900,\"temp_c\":5.0}}"
    } | replay $SRC_S -
    check "S10: the two records replayed" $?
    D10="dev(sonde_mac('S7654321'))"
    wait_expect "S10 the newer record's values kept" 20 'devices RADIOSONDE' \
        "$D10 is not None and sonde($D10, 'frames') == 2" \
        "sonde($D10, 'freq_hz') == 405100000" "near(sonde($D10, 'snr_db'), 30.0)" "sonde($D10, 'frame') == 200" \
        "near(sonde($D10, 'temp'), -5.0)" \
        "near(sonde($D10, 'reported_lat'), 37.5)" "near(sonde($D10, 'reported_lon'), -122.0)" \
        "near(sonde($D10, 'reported_alt'), 1000)" "sonde($D10, 'reported_time') == $T + 20" \
        "near(sonde($D10, 'receiver_lat'), 37.2)" "near(sonde($D10, 'receiver_alt'), 10)" \
        "sonde($D10, 'receiver_time') == $T + 20" \
        "len(sonde($D10, 'track')) == 1" "near(sonde($D10, 'track')[0]['radiosonde.track.lat'], 37.5)" \
        "near(sonde($D10, 'max_alt'), 1000)" "near(loc($D10), (37.5, -122.0, 1000))"
    # S11: the default radiosonde_track_interval (10 s) with each record's own time: S7654322 at T,
    # T+5, T+12 and T+25 gives track points at T, T+12 and T+25 (T+5 is under 10 s after T)
    S11_REC='"serial":"S7654322","type":"RS41","subtype":"RS41-SG","decoder":"rs41mod","freq_hz":402500000'
    {
        for k in 0:0 5:1 12:2 25:3; do
            o=${k%%:*}; i=${k##*:}
            echo "{\"type\":\"RADIOSONDE\",\"ts\":[$((T + o)),0],\"json\":{$S11_REC,\"frame\":$((300 + i)),\"lat\":38.$i,\"lon\":-121.0,\"alt_m\":$((2000 + 100 * i))}}"
        done
    } | replay $SRC_S -
    check "S11: the four records replayed" $?
    D11="dev(sonde_mac('S7654322'))"
    wait_expect "S11 a track point each 10 s" 20 'devices RADIOSONDE' \
        "$D11 is not None and sonde($D11, 'frames') == 4" \
        "len(sonde($D11, 'track')) == 3" \
        "[p['radiosonde.track.time'] for p in sonde($D11, 'track')] == [$T, $T + 12, $T + 25]" \
        "[round(p['radiosonde.track.lat'], 5) for p in sonde($D11, 'track')] == [38.0, 38.2, 38.3]"
    stop_kismet
fi
# ---- RADIOSONDE cases (end) ----

echo
[ -f "$WORK/failed" ] && FAILED=1
if [ "$FAILED" -eq 0 ]; then
    echo "ALL OK"
    exit 0
fi
echo "FAILED"
exit 1
