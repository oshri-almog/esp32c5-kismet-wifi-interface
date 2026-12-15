#!/bin/sh
# End to end: a fake board (tools/fake_board.py) -> kismet_cap_esp32c5 -> a real Kismet server,
# checking what Kismet reports through its REST API. Linux, no hardware needed; python3 (standard
# library only) and curl, and openssl for the TLS cases.
#
#     tests/kismet_e2e.sh                 Kismet on the PATH, patched with kismet/add-to-kismet.sh
#     KISMET=~/kismet-install/bin/kismet tests/kismet_e2e.sh
#
# KISMET has to be an installed kismet, with kismet_cap_esp32c5 next to it: Kismet starts its
# helpers from the bin directory it was configured with, not from the one it runs from. The remote
# case runs the kismet_cap_esp32c5 next to KISMET too, or the one HELPER names, and the remote
# helpers reach Kismet through a relay of its own on a free port of 127.0.0.1. It starts its own
# Kismet on port 2501, with a login in a temporary --homedir and logging off (two cases log a kismetdb
# to that directory), so stop any other Kismet first. Prints PASS or FAIL for each check and ALL OK at the end; on a failure it keeps the
# logs, says where, and exits with 1. More on the wiki page Development-and-Testing.
#
# The cases: each radio, and each device's frequency; a damaged record every 50; frames whose
# payload holds the whole restart signature (anyone on the air can send one); a board that restarts
# its stream in place; a radio switch that reboots the board with the port staying open (as the
# real board does) and one where the port goes away (--vanish); an 802.15.4 source named
# esp32c5zigbee-<port>; channel= with channel_hop=false; a second source on a board in use; BTLE,
# set to channel 38 and reported on 37, and refused channel 40; BTLE from older firmware; firmware
# without the radio asked for (--lacks), which has to be said once, never "capturing", and end in
# the helper's 15 s reason in Kismet's log; ITS-G5 as esp32c5its-<port>, from a board that boots in
# Wi-Fi: Kismet offered 180 alone (which it still hops, its one channel over and over), the board
# told 180 with START and not again for Kismet's hops, the stations on 180 decoded by the ITSG5 phy
# (patched in by add-to-kismet.sh) one device each by MAC, with the station ID, type, device type and name,
# message counts, position, heading, DENM cause, signer, size, role, header type and mobility the V2X tab shows,
# and by dot11 as well (itsg5_hide_dot11
# is off by default), the frame that is no GeoNetworking left to dot11, nothing from 176; ITS-G5
# with channels="176,180", hopping both, then a set to 184 taken and one to 36 refused; ITS-G5 with
# channel=176, offered 176 alone, so the board stays there and never goes to 180; ITS-G5 logged to
# a kismetdb with itsg5_log_data=false, no ITSG5 data rows and the stations' packets logged all the
# same; ITS-G5 logged with dot11_ap_only_survey=true, the stations ITSG5 devices and not dot11's,
# their packets logged as ITSG5 with an ITSG5 data row each, the demo car's DENMs and CAMs giving it
# the same speed, the rows' station IDs and DENM cause right; ITS-G5 logged with itsg5_hide_dot11=true, the same,
# the packets to the frames' receiver, the frame that is no GeoNetworking still dot11's; 40 ITS-G5 stations replayed from a pcap at full speed on 8 packet threads, each
# station's last message, position, altitude, speed and heading from the newest packet that gave
# them; a forwarded packet that leaves its transmitter's position, station ID and type alone, one that is its own
# and moves it, a roadside unit, one that sends no CAM and is one by its GeoNetworking address, a position without a
# valid heading, and the stations' channel from their frequency; the same pcap replayed by two sources at once,
# each station counted as with one and seen by both; the station's frames in its dot11 device's and its ITSG5
# device's packet streams; ITS-G5 on firmware without it (--lacks ITS), Wi-Fi's link type refused, said with what the board lacks, and
# the helper's 15 s reason saying so too; the NGV (802.11bd) detector: ngv=on, START asking for it, the board's
# FCS-failed frames counted per source and frequency at /phy/ITSG5/ngv_activity.json, the NGV PPDUs among them
# matched and the frames that are none not, no device from any of them, the station whose frames carry
# Duration/ID 2 NGV capable and the one with 0 not, one NGVACTIVITY alert and ITSG5NGV rows in kismetdb; ngv=all,
# the short and other-rate frames counted too, every FCS-failed frame once; ngv=off, nothing passed on; ngv=on on
# firmware without the detector (--lacks NGV), said once, capturing all the same; ngv=maybe and ngv=on with Wi-Fi
# refused; the test vectors replayed from a pcap, every count exact, and a frame on 5180 MHz not counted; the same
# with itsg5_ngv_detect=false, nothing looked at, with itsg5_ngv_alert=false, counted but no alert, and with
# itsg5_log_data=false, counted but no ITSG5NGV row in a kismetdb; their
# NGVACTIVITY alert held back by its rate limit and raised at a later match; ITS-G5 frames in EPD framing, no sign
# of an NGV station by themselves (the Duration/ID rule applies to them as to LLC/SNAP ones, and to group-addressed
# frames alone); stations and NGV PPDUs replayed newest first on 8 packet threads, the last Duration/ID and NGV-SIG
# the newest's (0 after 2 too) and the first NGV time the oldest's, a station's DENM cause and time its newest
# DENM's, and a record's last FCS-failed time its newest PPDU's; the test vectors cut short by the board, matched by their
# original length; this machine's clock set +8 s and then
# -3600 s while a board that keeps the time START gave (--firmware-clock) captures, on a clock only Kismet and its
# helper see (an LD_PRELOAD shim built here; skipped without a C compiler), each step said once and kismetdb's
# packet times following it, with one START; remote capture over the websocket (--connect, with
# retry, started with SIGHUP ignored as nohup does), through a relay that logs the head of every
# request: the login, from KISMET_CAP_USER and KISMET_CAP_PASSWORD, whose password holds '&', a
# space and %41, in an Authorization header and nowhere in the request line, the Host and Origin
# headers with the port, the first packet within 3 s and more every second after, a channel set
# without an empty "INFO: " line, no libwebsockets notices, SIGHUP ignored, a second remote helper
# on the same board refused, close_source.cmd followed by a reconnect, and kill -TERM ending the
# capture process with the helper; an API key, in Kismet's session cookie and not in the request
# line; a login and an API key too long for the request's headers, each refused with a reason
# instead of cut short; a websocket answered with a redirect -- to another host, to another port,
# to https://, to a path on the same server, with no Location, echoing the request's query with the
# login in it, with control bytes, and over TLS -- which must not be followed, nor where it points
# connected to (the login would go along), said with the status and where it points, up to its
# query and with control bytes percent-encoded; over TLS through a relay of its own with only
# --ssl-certificate, which implies --ssl, the login in the Basic header, the Host header with the
# port and TLS's server name without it (TLS needs openssl, and is skipped without it); no
# libwebsockets queue warnings on a connection in a network namespace of its own with 200 routes
# (as root, or where user namespaces are allowed; skipped otherwise); a bare esp32c5 with no board
# plugged in, which Kismet has to hand to the helper (and retry) rather than give up on with
# "Unable to find driver" -- skipped when an Espressif USB-Serial-JTAG device is plugged in.
#
# Every source but that last case's is given its type, type=esp32c5 (or type=pcapfile): Kismet
# probes a definition without one, and the probe now and then crashes Kismet as it starts (an
# upstream race, fixed after the Kismet version the image builds). A Kismet that ends by itself
# during a case fails the run, which says how it ended and prints the end of its log.

set -u

HERE=$(cd "$(dirname "$0")/.." && pwd)
KISMET=${KISMET:-kismet}
HELPER=${HELPER:-$(dirname "$(command -v "$KISMET")")/kismet_cap_esp32c5}
PORT=/tmp/esp32c5-e2e
# The web login. Its password holds what a websocket login in the URI's query could not: '&', which
# Kismet splits the decoded query at, a space, and %41, which it decodes to "A"
USER_PASS='e2e:e2e &pass%41word'
API=http://localhost:2501
WORK=$(mktemp -d)
FAILED=0

cleanup() {
    [ -n "${KPID:-}" ] && kill "$KPID" 2>/dev/null
    [ -n "${FPID:-}" ] && kill "$FPID" 2>/dev/null
    [ -n "${HPID:-}" ] && kill "$HPID" 2>/dev/null
    [ -n "${CPID:-}" ] && kill "$CPID" 2>/dev/null
    [ -n "${RPID:-}" ] && kill "$RPID" 2>/dev/null
    [ -n "${TPID:-}" ] && kill "$TPID" 2>/dev/null
    [ -n "${XPID:-}" ] && kill "$XPID" 2>/dev/null
    # shellcheck disable=SC2086
    [ -n "${SPID:-}" ] && kill $SPID 2>/dev/null
    wait 2>/dev/null
    rm -rf "$WORK" "$PORT"
}
trap cleanup EXIT INT TERM

check() {  # check NAME CONDITION-EXIT-STATUS
    if [ "$2" -eq 0 ]; then echo "PASS $1"; else echo "FAIL $1"; FAILED=1; fi
}

# Kismet asks for a login on first start unless one is configured. It finds kismet_httpd.conf under
# %h/.kismet, and %h is the passwd entry's home, not $HOME, so it is pointed here with --homedir.
mkdir -p "$WORK/home/.kismet"
printf 'httpd_username=%s\nhttpd_password=%s\n' "${USER_PASS%%:*}" "${USER_PASS#*:}" \
    > "$WORK/home/.kismet/kismet_httpd.conf"

api() {  # api PATH [JSON-FILTER]
    if [ $# -gt 1 ]; then
        curl -s -u "$USER_PASS" --data-urlencode "json=$2" "$API$1"
    else
        curl -s -u "$USER_PASS" "$API$1"
    fi
}

# The pseudo-terminal behind $PORT, as a name under /dev (pts/3): esp32c5-<that> names the port
tty_name() {
    readlink -f "$PORT" | sed 's|^/dev/||'
}

# What Kismet is told about logging: nothing is logged, but in a case that log_case() set up
LOGGING=--no-logging

start_kismet() {  # start_kismet CASE [DEFINITION]   without one Kismet has no source of its own
    if [ $# -gt 1 ]; then
        echo "   source $2"
        HOME="$WORK/home" "$KISMET" --homedir "$WORK/home" --no-ncurses $LOGGING \
            -c "$2" > "$WORK/kismet-$1.log" 2>&1 &
    else
        HOME="$WORK/home" "$KISMET" --homedir "$WORK/home" --no-ncurses $LOGGING \
            > "$WORK/kismet-$1.log" 2>&1 &
    fi
    KPID=$!
}

# The next Kismet logs a kismetdb, $WORK/db-CASE-<date>-<n>.kismet, with the options given set in
# an override file, which Kismet reads after all of its own config. LOGGING=--no-logging ends it.
log_case() {  # log_case CASE [OPTION=VALUE...]
    name=$1
    shift
    printf '%s\n' "$@" > "$WORK/override-$name.conf"
    LOGGING="--override $WORK/override-$name.conf --log-types=kismet --log-prefix=$WORK --log-title=db-$name"
}

db_count() {  # db_count CASE SQL   the number SQL gives in the kismetdb of CASE; -1 when there is none
    python3 -c '
import glob, sqlite3, sys
paths = sorted(glob.glob(sys.argv[1] + "-*.kismet"))
print(sqlite3.connect(paths[-1]).execute(sys.argv[2]).fetchone()[0] if paths else -1)
' "$WORK/db-$1" "$2"
}

wait_kismet() {  # until Kismet answers, at most a minute
    for i in $(seq 1 120); do
        curl -sf -o /dev/null -u "$USER_PASS" "$API/system/status.json" && return 0
        sleep 0.5
    done
    return 1
}

# The source is given type=esp32c5, as the image gives the boards it finds: a definition without
# it is probed, which can crash Kismet (see the top); the case with a bare esp32c5 is the probe's
start_case() {  # start_case CASE DEFINITION [FAKE-OPTIONS]   @TTY@ in DEFINITION is the port's name
    case=$1 definition=$2
    shift 2
    python3 "$HERE/tools/fake_board.py" "$PORT" "$@" > "$WORK/fake-$case.log" 2>&1 &
    FPID=$!
    sleep 1
    TTY=$(tty_name)
    start_kismet "$case" "$(echo "$definition,type=esp32c5" | sed "s|@TTY@|$TTY|g")"
}

# Kismet ends only when a case stops it, so one that ended by itself (a crash, most likely) fails
# the run: this says so, with its exit status or the signal that ended it, and the end of its log.
# A FAIL line only: while Kismet runs it prints nothing, and the PASS count stays the same. One
# that runs but does not answer may be on its way out (a crash handler prints a backtrace first,
# which takes seconds), and is given 15 s to end.
kismet_alive() {  # kismet_alive CASE
    [ -n "${KPID:-}" ] || return 0
    if alive "$KPID" && ! curl -sf -m 5 -o /dev/null -u "$USER_PASS" "$API/system/status.json"; then
        for i in $(seq 1 30); do alive "$KPID" || break; sleep 0.5; done
        alive "$KPID" && echo "   Kismet runs, but does not answer on $API"
    fi
    alive "$KPID" && return 0
    wait "$KPID"
    kstatus=$?
    KPID=
    if [ "$kstatus" -gt 128 ]; then
        how="killed by signal $((kstatus - 128)) (SIG$(kill -l $((kstatus - 128))))"
    else
        how="exit status $kstatus"
    fi
    echo "   Kismet is no longer running: $how. The end of its log:"
    tail -n 5 "$WORK/kismet-$1.log" | sed 's/^/     /'
    check "Kismet ran through the $1 case" 1
    return 1
}

finish_case() {  # finish_case CASE
    kismet_alive "$1"
    api /datasource/all_sources.json > "$WORK/sources-$1.json"
    api /devices/views/all/devices.json \
        '{"fields": ["kismet.device.base.phyname", "kismet.device.base.name", "kismet.device.base.commonname", "kismet.device.base.macaddr", "kismet.device.base.channel", "kismet.device.base.frequency"]}' \
        > "$WORK/devices-$1.json"

    if [ -n "${KPID:-}" ]; then kill "$KPID" 2>/dev/null; wait "$KPID" 2>/dev/null; KPID=; fi
    if [ -n "${FPID:-}" ]; then kill "$FPID" 2>/dev/null; wait "$FPID" 2>/dev/null; FPID=; fi
    sleep 2
}

# The Espressif USB-Serial-JTAG devices plugged into this machine, which a bare esp32c5 would open
espressif_ttys() {
    for d in /sys/class/tty/ttyACM* /sys/class/tty/ttyUSB*; do
        [ -e "$d/device" ] || continue
        usb=$(readlink -f "$d/device")/..
        if [ "$(cat "$usb/idVendor" 2>/dev/null)" = 303a ] && [ "$(cat "$usb/idProduct" 2>/dev/null)" = 1001 ]; then
            echo "${d##*/}"
        fi
    done
}

run_case() {  # run_case CASE SECONDS DEFINITION [FAKE-OPTIONS]
    case=$1 seconds=$2 definition=$3
    shift 3
    start_case "$case" "$definition" "$@"
    sleep "$seconds"
    finish_case "$case"
}

# The Python below sees: s, the source named fake-CASE; sources, devices, names, phys, macs; and
# freqs and phymacs, each phy's device frequencies in kHz and MACs
PYLOAD='
import json, sys
def load(path):  # a refused login or a Kismet that is not up answers with something else
    try:
        return json.load(open(path))
    except ValueError:
        return None
sources = load(sys.argv[1])
devices = load(sys.argv[2]) or []
if sources is None:
    print("   no JSON from Kismet in %s" % sys.argv[1])
    sources = []
src = [s for s in sources if s.get("kismet.datasource.name") == "fake-" + sys.argv[3]]
s = src[0] if src else {}
names = {d.get("kismet.device.base.commonname") or d.get("kismet.device.base.name") or "" for d in devices}
phys = {d.get("kismet.device.base.phyname") for d in devices}
macs = {d.get("kismet.device.base.macaddr") for d in devices}
freqs, phymacs = {}, {}
for d in devices:
    freqs.setdefault(d.get("kismet.device.base.phyname"), set()).add(d.get("kismet.device.base.frequency"))
    phymacs.setdefault(d.get("kismet.device.base.phyname"), set()).add(d.get("kismet.device.base.macaddr"))
'

report() {  # report CASE
    python3 -c "$PYLOAD"'
print("   source: running=%s error=%r packets=%s hopping=%s channel=%r interface=%r capif=%r" % (
    s.get("kismet.datasource.running"), s.get("kismet.datasource.error_reason"),
    s.get("kismet.datasource.num_packets"), s.get("kismet.datasource.hopping"),
    s.get("kismet.datasource.channel"), s.get("kismet.datasource.interface"),
    s.get("kismet.datasource.capture_interface")))
print("   phys: %s" % ", ".join(str(p) for p in sorted(phys, key=str)))
print("   names: %s" % ", ".join(repr(n) for n in sorted(names) if n))
print("   device frequencies (kHz): %s" % "; ".join("%s %s" % (p, sorted(f, key=str)) for p, f in sorted(freqs.items(), key=str)))
' "$WORK/sources-$1.json" "$WORK/devices-$1.json" "$1"
}

has() {  # has CASE PYTHON-EXPRESSION
    python3 -c "$PYLOAD"'
sys.exit(0 if eval(sys.argv[4]) else 1)
' "$WORK/sources-$1.json" "$WORK/devices-$1.json" "$1" "$2"
}

logged() {  # logged CASE TEXT   (in Kismet's output)
    grep -qF -- "$2" "$WORK/kismet-$1.log"
}

faked() {  # faked CASE TEXT     (in the fake board's output)
    grep -qF -- "$2" "$WORK/fake-$1.log"
}

src() {  # src NAME FIELD    one field of the source called NAME, now
    api /datasource/all_sources.json | python3 -c '
import json, sys
try:
    sources = json.load(sys.stdin)
except ValueError:
    sources = []
print(next((s.get(sys.argv[2]) for s in sources if s.get("kismet.datasource.name") == sys.argv[1]), ""))
' "$1" "$2"
}

children_of() {  # children_of PID
    python3 -c '
import os, sys
for p in os.listdir("/proc"):
    try:
        if p.isdigit() and open("/proc/%s/stat" % p).read().rsplit(")", 1)[1].split()[1] == sys.argv[1]:
            print(p)
    except (OSError, IndexError):
        pass
' "$1"
}

lock_holders() {  # lock_holders PATH   the pids holding a flock on the node PATH leads to
    python3 -c '
import os, sys
st = os.stat(sys.argv[1])
want = "%02x:%02x:%d" % (os.major(st.st_dev), os.minor(st.st_dev), st.st_ino)
for line in open("/proc/locks"):
    f = line.split()
    if len(f) > 5 and f[1] == "FLOCK" and f[5] == want:
        print(f[4])
' "$1" | tr '\n' ' '
}

alive() {  # alive PID...   every one of them is running; not a zombie, which kill -0 would count
    [ $# -gt 0 ] || return 1
    for p in "$@"; do
        state=$(sed 's/.*) \(.\).*/\1/' "/proc/$p/stat" 2>/dev/null) || return 1
        [ -n "$state" ] && [ "$state" != Z ] || return 1
    done
}

ms_since() {  # ms_since NANOSECONDS   from date +%s%N
    echo $(( ($(date +%s%N) - $1) / 1000000 ))
}

# A relay between the remote helpers and Kismet (2501) that writes the head of every request it
# passes on -- request line and headers, after a line "== connection N" -- to LOG, and then
# passes everything on as it is. It takes a free port of 127.0.0.1, and the same one of ::1 where
# there is one (localhost may be either), and writes it to PORTFILE. Given a certificate and its
# key, it speaks TLS, and the "== connection" line names the server name (SNI) the client sent.
relay() {  # relay LOG PORTFILE [CERTIFICATE KEY]
    python3 -c '
import socket, ssl, sys, threading
log, portfile = sys.argv[1], sys.argv[2]
ctx = None
names = {}  # the server name each TLS connection asked for, by its socket
if len(sys.argv) > 4:
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.load_cert_chain(sys.argv[3], sys.argv[4])
    ctx.sni_callback = lambda s, name, c: names.__setitem__(id(s), name)
count = [0]
def pipe(a, b):
    try:
        while True:
            data = a.recv(65536)
            if not data:
                break
            b.sendall(data)
    except OSError:
        pass
    for s in (a, b):
        try:
            s.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
def serve(client):
    if ctx:
        try:
            client = ctx.wrap_socket(client, server_side=True)
        except OSError as e:
            with open(log, "ab") as f:
                f.write(b"== a TLS handshake that failed: %s\n" % repr(e).encode())
            return client.close()
    head = b""
    while b"\r\n\r\n" not in head:
        data = client.recv(65536)
        if not data:
            return client.close()
        head += data
    count[0] += 1
    tls = b" (TLS, server name %r)" % (names.pop(id(client), None),) if ctx else b""
    with open(log, "ab") as f:
        f.write(b"== connection %d%s\n" % (count[0], tls) + head.split(b"\r\n\r\n")[0].replace(b"\r", b"") + b"\n")
    upstream = socket.create_connection(("127.0.0.1", 2501))
    upstream.sendall(head)
    threading.Thread(target=pipe, args=(upstream, client), daemon=True).start()
    pipe(client, upstream)
def accept(server):
    while True:
        threading.Thread(target=serve, args=(server.accept()[0],), daemon=True).start()
server = socket.socket()
server.bind(("127.0.0.1", 0))
server.listen(16)
port = server.getsockname()[1]
try:
    server6 = socket.socket(socket.AF_INET6)
    server6.bind(("::1", port))
    server6.listen(16)
    threading.Thread(target=accept, args=(server6,), daemon=True).start()
except OSError:
    pass
open(portfile, "w").write(str(port))
accept(server)
' "$@" > "$1.out" 2>&1 &
    RELAY_PID=$!
    for i in $(seq 1 50); do [ -s "$2" ] && break; sleep 0.1; done
}

start_relay() {  # the plain relay, on port RELAY
    relay "$WORK/requests.log" "$WORK/relay.port"
    RPID=$RELAY_PID
    RELAY=$(cat "$WORK/relay.port")
}

# The value of the Basic Authorization header in the request heads FILE, decoded
basic_login() {  # basic_login FILE
    python3 -c '
import base64, sys
for line in open(sys.argv[1], encoding="latin-1"):
    name, _, value = line.rstrip("\n").partition(": ")
    if name.lower() == "authorization" and value.startswith("Basic "):
        print(base64.b64decode(value[6:]).decode("utf-8", "replace"))
        break
' "$1"
}

echo "== Wi-Fi: 2.4 and 5 GHz, Kismet hopping, a damaged record every 50"
run_case wifi 30 "esp32c5:device=$PORT,mode=wifi,name=fake-wifi" WIFI --garble 50
report wifi
has wifi 's.get("kismet.datasource.running") == 1'; check "wifi source running" $?
has wifi '"IEEE802.11" in phys'; check "wifi frames decoded as 802.11" $?
has wifi '"ESP32C5-FAKE-24" in names'; check "2.4 GHz access point seen" $?
has wifi '"ESP32C5-FAKE-5LOW" in names and "ESP32C5-FAKE-5HIGH" in names'; check "5 GHz access points seen (hopping works)" $?
has wifi 'freqs.get("IEEE802.11") == {2437000, 5180000, 5745000}'; check "their frequencies: 2437000, 5180000 and 5745000 kHz (channels 6, 36, 149)" $?
logged wifi "lost sync (damaged PCAP record)"; check "damaged record noticed" $?
has wifi 's.get("kismet.datasource.num_packets", 0) > 50'; check "capture continues after resync" $?

echo "== Wi-Fi: every 7th frame holds the restart signature in its SSID and a vendor element"
run_case inject 25 "esp32c5:device=$PORT,name=fake-inject" WIFI --inject 7
report inject
has inject 's.get("kismet.datasource.running") == 1'; check "source running with the injected frames" $?
faked inject "injected a frame holding the restart signature"; check "the fake sent injected frames" $?
! logged inject "lost sync"; check "no sync lost to a frame's payload" $?
! logged inject "restarted the stream"; check "no stream restart read from a frame's payload" $?
has inject '"02:E5:C5:00:00:99" in macs'; check "the injected frame reached Kismet (its BSSID seen)" $?
has inject 'any(n.startswith("FAKE-INJECT") for n in names)'; check "the injected frame's SSID is seen" $?
has inject '"ESP32C5-FAKE-24" in names'; check "the other frames are seen too" $?

echo "== Wi-Fi: the board restarts its stream in place every 40 records"
run_case restart 40 "esp32c5:device=$PORT,name=fake-restart" WIFI --restart-every 40
report restart
has restart 's.get("kismet.datasource.running") == 1'; check "source running through the restarts" $?
faked restart "after a record cut short"; check "the fake cut a record short" $?
logged restart "lost sync (the board restarted the stream)"; check "a restart at a record boundary noticed" $?
# Only a restart that cut a record short, seen by a helper in sync, gives this: the header read
# where the cut record claimed to end is misaligned, and never a valid one (its ts_usec comes
# from the radiotap header, 00 00 10 00, 1048576). The fake counts from each START, so the cut
# lands in a stream the helper is reading.
logged restart "lost sync (damaged PCAP record)"; check "a restart after a record cut short noticed" $?
has restart 's.get("kismet.datasource.num_packets", 0) > 100'; check "capture resumes after each restart" $?

echo "== 802.15.4 as esp32c5zigbee-<port>: the board boots in Wi-Fi and reboots, its port staying open"
run_case zigbee 30 "esp32c5zigbee-@TTY@:name=fake-zigbee" WIFI
report zigbee
faked zigbee "MODE 802154: rebooting"; check "the name asks for 802.15.4" $?
faked zigbee "rebooted in 802154 mode, the port stayed open"; check "board rebooted in place" $?
! faked zigbee "rebooting, lost: START"; check "no START lost in the reboot" $?
has zigbee 's.get("kismet.datasource.running") == 1'; check "zigbee source running after the reboot" $?
has zigbee '"802.15.4" in phys'; check "frames decoded as 802.15.4" $?
has zigbee 'freqs.get("802.15.4") == {2425000, 2475000}'; check "device frequencies 2425000 and 2475000 kHz (channels 15 and 25)" $?
has zigbee "s.get('kismet.datasource.interface') == 'esp32c5zigbee-$TTY'"; check "interface is esp32c5zigbee-$TTY" $?
has zigbee "s.get('kismet.datasource.capture_interface') == 'esp32c5-$TTY'"; check "capture interface is the port as --list names it (esp32c5-$TTY)" $?

echo "== 802.15.4 with --vanish: the port goes away in the reboot and comes back as another"
run_case vanish 30 "esp32c5:device=$PORT,mode=zigbee,name=fake-vanish" WIFI --vanish
report vanish
faked vanish "rebooting, the port goes away"; check "board rebooted and its port went away" $?
has vanish 's.get("kismet.datasource.running") == 1'; check "zigbee source running on the new port" $?
has vanish '"802.15.4" in phys'; check "frames decoded as 802.15.4 after the port came back" $?

echo "== Wi-Fi locked with channel=36,channel_hop=false; a second source on the same board"
start_case lock "esp32c5:device=$PORT,channel=36,channel_hop=false,name=fake-lock" WIFI
sleep 12
code=$(curl -s -o "$WORK/second.json" -w '%{http_code}' -u "$USER_PASS" \
    --data-urlencode "json={\"definition\": \"esp32c5-$TTY:name=fake-second,type=esp32c5\"}" "$API/datasource/add_source.cmd")
echo "   second source on esp32c5-$TTY: HTTP $code"
sleep 10
finish_case lock
report lock
has lock 's.get("kismet.datasource.running") == 1'; check "locked source running" $?
has lock 's.get("kismet.datasource.hopping") == 0 and s.get("kismet.datasource.channel") == "36"'; check "not hopping, on channel 36" $?
has lock '"ESP32C5-FAKE-5LOW" in names'; check "the access point on 36 seen" $?
has lock '"ESP32C5-FAKE-24" not in names and "ESP32C5-FAKE-5HIGH" not in names'; check "nothing from other channels" $?
! grep "CHANNELS" "$WORK/fake-lock.log" | grep -qv "CHANNELS 36:"; check "the board was only ever tuned to 36" $?
[ "$code" != 200 ]; check "the second source is refused" $?
logged lock "already in use"; check "... because the board is in use" $?

echo "== BTLE, set to channel 38: the board scans 37-39 together, and it is reported as 37; then to 40"
start_case btle "esp32c5:device=$PORT,mode=btle,name=fake-btle" BLE
sleep 10
uuid=$(src fake-btle kismet.datasource.uuid)
code=$(curl -s -o "$WORK/set38.json" -w '%{http_code}' -u "$USER_PASS" \
    --data-urlencode 'json={"channel": "38"}' "$API/datasource/by-uuid/$uuid/set_channel.cmd")
echo "   set_channel 38: HTTP $code"
sleep 5
# Refused the way Kismet's own helpers refuse a channel: the capture goes on where it was, and the
# reason goes to Kismet's log
code40=$(curl -s -o "$WORK/set40.json" -w '%{http_code}' -u "$USER_PASS" \
    --data-urlencode 'json={"channel": "40"}' "$API/datasource/by-uuid/$uuid/set_channel.cmd")
echo "   set_channel 40: HTTP $code40"
sleep 5
finish_case btle
report btle
has btle 's.get("kismet.datasource.running") == 1'; check "btle source running" $?
has btle '"BTLE" in phys'; check "packets decoded as BTLE (CRC accepted)" $?
has btle 'any("ESP32C5-FAKE" in n for n in names)'; check "advertiser name decoded" $?
! logged btle "does not mark BTLE packets as CRC checked"; check "current firmware's records need no fix-up" $?
[ "$code" = 200 ]; check "a set to channel 38 is taken" $?
has btle 's.get("kismet.datasource.channel") == "37" and s.get("kismet.datasource.hopping") == 0'; check "... and reported as 37" $?
has btle 'freqs.get("BTLE") == {2402000}'; check "BTLE devices on 2402000 kHz, channel 37's" $?
# the source was still running, on 37, after it: the checks above were made then
logged btle "fake-btle cannot tune to channel 40 in btle mode"; check "a set to channel 40 is refused, and Kismet logs why" $?

echo "== BTLE from older firmware: no CRC flags, CRC zeroed"
run_case oldble 20 "esp32c5btle-@TTY@:name=fake-oldble" BLE --old-firmware
report oldble
has oldble 's.get("kismet.datasource.running") == 1'; check "btle source running" $?
logged oldble "does not mark BTLE packets as CRC checked"; check "the helper says it fills in the CRC" $?
has oldble '"BTLE" in phys and any("ESP32C5-FAKE" in n for n in names)'; check "older firmware's packets decoded" $?

echo "== BTLE on firmware without it (the sibling's 1.0.0 and 1.1.0): MODE BLE ignored, Wi-Fi answers"
# The helper gives up 15 s after it opened; Kismet opens the source again 5 s after that, and a
# new helper says its lost sync once more, so two are fine and more are the old flood
run_case noradio 22 "esp32c5:device=$PORT,mode=btle,name=fake-noradio" WIFI --lacks BLE
report noradio
faked noradio "this firmware has no such radio, ignored"; check "the fake ignored MODE BLE" $?
n=$(grep -cF "fake-noradio: lost sync (the board sends link type 127, not 256)" "$WORK/kismet-noradio.log")
echo "   'lost sync (the board sends link type 127, not 256)' said $n time(s)"
[ "$n" -ge 1 ] && [ "$n" -le 2 ]; check "the wrong link type is said once per helper, not over and over" $?
! logged noradio "fake-noradio capturing"; check "never said to be capturing" $?
logged noradio "fake-noradio: no capture from the board on $PORT for 15 seconds"; check "the helper's 15 s reason reaches Kismet's log" $?

# The fake board's ITS-G5 stations (tools/fake_board.py): on 180 a vehicle sending CAMs and DENMs, one
# sending signed CAMs, and a station whose frames are no GeoNetworking; on 176 a third vehicle
ITS_180='"02:1A:2B:3C:4D:5E", "FE:38:4C:E0:B8:90"'
ITS_NOT_GN=02:E5:C5:00:00:B4
ITS_176=02:E5:C5:00:00:B0

# The NGV activity records, the ITSG5 devices with their type, name, channel, packet count, sources and
# itsg5.device record, and the alerts, while Kismet runs (the ITS-G5 cases' station records are read from it too)
ngv_snapshot() {  # ngv_snapshot CASE
    api /phy/ITSG5/ngv_activity.json > "$WORK/ngv-$1.json"
    api /devices/views/phy-ITSG5/devices.json \
        '{"fields": ["kismet.device.base.macaddr", "kismet.device.base.type", "kismet.device.base.commonname", "kismet.device.base.channel", "kismet.device.base.packets.total", "kismet.device.base.seenby", "itsg5.device"]}' \
        > "$WORK/itsdev-$1.json"
    api /alerts/all_alerts.json > "$WORK/alerts-$1.json"
}

# NGVPY sees: ngv, the NGV activity records by frequency in kHz (each with its itsg5.ngv. prefix taken off); dev,
# each ITSG5 device's itsg5.device record by MAC (with the prefix taken off), the device's type, name, channel and
# packet count added as "type", "name", "channel" and "packets", and the UUIDs of the sources that saw it, sorted,
# as "seenby" (devices(PATH) reads another snapshot's the same way); alerts, the NGVACTIVITY alerts' texts
NGVPY='
import json, sys
def load(path, default):
    try:
        return json.load(open(path))
    except (OSError, ValueError):
        return default
raw = load(sys.argv[1], None)
ngv = {}
for r in raw if isinstance(raw, list) else []:
    r = {k.replace("itsg5.ngv.", ""): v for k, v in r.items()}
    ngv[r.get("frequency")] = r
def devices(path):
    out = {}
    for d in load(path, []) or []:
        i = d.get("itsg5.device") or {}
        seen = d.get("kismet.device.base.seenby") or {}
        out[d.get("kismet.device.base.macaddr")] = dict({k.replace("itsg5.device.", ""): v for k, v in i.items()},
                                                        type=d.get("kismet.device.base.type"),
                                                        name=d.get("kismet.device.base.commonname"),
                                                        channel=d.get("kismet.device.base.channel"),
                                                        packets=d.get("kismet.device.base.packets.total"),
                                                        seenby=sorted(str(b.get("kismet.common.seenby.uuid")) for b in
                                                                      (seen.values() if isinstance(seen, dict) else seen)))
    return out
dev = devices(sys.argv[2])
alerts = [a.get("kismet.alert.text", "") for a in load(sys.argv[3], []) or [] if a.get("kismet.alert.header") == "NGVACTIVITY"]
COUNTS = ("fcs_failed", "short", "other_rate", "bad_length", "candidates", "matches", "strict_matches",
          "alt_length_matches")
def counts(f):
    return tuple(ngv.get(f, {}).get(k) for k in COUNTS)
'

ngv_has() {  # ngv_has CASE PYTHON-EXPRESSION
    python3 -c "$NGVPY"'
sys.exit(0 if eval(sys.argv[4]) else 1)
' "$WORK/ngv-$1.json" "$WORK/itsdev-$1.json" "$WORK/alerts-$1.json" "$2"
}

ngv_report() {  # ngv_report CASE
    python3 -c "$NGVPY"'
print("   NGV activity: %s" % ("; ".join("%s kHz %s" % (f, dict(zip(COUNTS, counts(f)))) for f in sorted(ngv, key=str))
                             if ngv else repr(raw)))
for f in sorted(ngv, key=str):
    r = ngv[f]
    print("   last at %s kHz: L %s, %s MHz, NGV-MCS %s, LTF %s, midamble %s, sig %s" % (f, r.get("last_l_length"),
          r.get("last_bw"), r.get("last_mcs"), r.get("last_ltf"), r.get("last_midamble"), r.get("last_sig")))
print("   NGV stations: %s" % "; ".join("%s capable %s dur2 %s dur0 %s other %s" % (m, d.get("ngv_capable"),
      d.get("ngv_dur2_packets"), d.get("ngv_dur0_packets"), d.get("ngv_dur_other_packets")) for m, d in sorted(dev.items())))
print("   NGVACTIVITY alerts: %d" % len(alerts))
' "$WORK/ngv-$1.json" "$WORK/itsdev-$1.json" "$WORK/alerts-$1.json"
}

station_report() {  # station_report CASE   what the ITSG5 devices of the snapshot hold
    python3 -c "$NGVPY"'
KEYS = ("type", "name", "station_id", "station_type", "station_type_name", "cam_packets", "denm_packets",
        "other_packets", "secured", "secured_packets", "forwarded", "forwarded_packets", "its_aid", "signer",
        "signer_id", "reported_lat", "reported_lon", "reported_speed", "reported_heading", "reported_heading_known",
        "reported_time", "reported_heading_time", "denm_cause", "denm_sub_cause", "denm_cause_name", "mobile",
        "last_header_type", "vehicle_length", "vehicle_width", "vehicle_role", "channel", "packets", "seenby")
for m, d in sorted(dev.items()):
    print("   %s: %s" % (m, ", ".join("%s=%r" % (k, d.get(k)) for k in KEYS)))
' "$WORK/ngv-$1.json" "$WORK/itsdev-$1.json" "$WORK/alerts-$1.json"
}

echo "== ITS-G5 as esp32c5its-<port>: the board boots in Wi-Fi and reboots; Kismet is offered channel 180 alone"
start_case its "esp32c5its-@TTY@:name=fake-its" WIFI
sleep 25
ngv_snapshot its
finish_case its
report its
station_report its
python3 -c "$PYLOAD"'
print("   device MACs: %s" % "; ".join("%s %s" % (p, sorted(m, key=str)) for p, m in sorted(phymacs.items(), key=str)))
' "$WORK/sources-its.json" "$WORK/devices-its.json" its
faked its "MODE its: rebooting"; check "the name asks for ITS-G5" $?
faked its "rebooted in its mode, the port stayed open"; check "board rebooted in place" $?
has its 's.get("kismet.datasource.running") == 1'; check "its source running after the reboot" $?
has its "s.get('kismet.datasource.interface') == 'esp32c5its-$TTY'"; check "interface is esp32c5its-$TTY" $?
has its 's.get("kismet.datasource.channel") == "180" and s.get("kismet.datasource.channels") == ["180"]'
check "on 180, the control channel, the only one offered" $?
# What the fake took, its "CHANNELS <spec>: scanning" lines, not a line lost in its reboot. Kismet hops
# the one channel five times a second, but the helper does not tell the board again what it was told:
# the 25 s give START's line, and one more at most, a hop that came between the reboot and START
n=$(grep -c "^\[fake\] CHANNELS 180:" "$WORK/fake-its.log")
echo "   the board took CHANNELS 180 $n time(s)"
! grep -o "CHANNELS [0-9,-]*:" "$WORK/fake-its.log" | grep -qv "^CHANNELS 180:$" && [ "$n" -ge 1 ] && [ "$n" -le 2 ]
check "the board was only ever tuned to 180, and told it once or twice, not for each of Kismet's hops" $?
# START carries the channel: the fake takes the CHANNELS line just before it answers
grep -B1 -m1 "^\[fake\] START answered" "$WORK/fake-its.log" | head -1 | grep -q "^\[fake\] CHANNELS 180: scanning"
check "... and START told it 180" $?
has its 's.get("kismet.datasource.num_packets", 0) > 50'; check "packets from the board" $?
has its '"ITSG5" in phys'; check "decoded by the ITSG5 phy" $?
has its "{$ITS_180} <= phymacs.get('ITSG5', set())"; check "both stations on 180 are ITSG5 devices, by their MAC" $?
has its 'freqs.get("ITSG5") == {5900000}'; check "ITSG5 devices on 5900000 kHz, channel 180's" $?
has its "'$ITS_NOT_GN' not in phymacs.get('ITSG5', set()) and '$ITS_NOT_GN' in phymacs.get('IEEE802.11', set())"
check "the frame that is no GeoNetworking is left to dot11" $?
has its "{$ITS_180} <= phymacs.get('IEEE802.11', set())"; check "dot11 keeps its own device of each station (itsg5_hide_dot11 is off)" $?
has its "'$ITS_176' not in macs"; check "nothing from 176, which is not hopped to" $?
# What the V2X tab shows of each station: the car's CAMs and DENMs (station 1234567, a passenger car at
# 32.0853 N 34.7818 E heading 90.0, its DENM a stationary vehicle, cause 94 and sub-cause 0), and the signed
# CAM's station (vanetza's fixture: station 0x4CE0B890, a passenger car at 52.4626 N 10.7220 E, 5.13 m/s
# heading 95.8, signed with a certificate whose digest ends 4ce0b890, ITS-AID 36)
ngv_has its "(lambda d: (d.get('station_id'), d.get('station_type'), d.get('station_type_name'), d.get('type'), d.get('name'))
    == (1234567, 5, 'passengerCar', 'V2X Vehicle', 'passengerCar 0012D687'))(dev.get('02:1A:2B:3C:4D:5E', {}))"
check "the car: station 1234567, a passenger car, a V2X Vehicle named by its type and station ID in hex" $?
ngv_has its "(lambda d: d.get('cam_packets', 0) > 0 and d.get('denm_packets', 0) > 0 and d.get('other_packets') == 0
    and d.get('secured_packets') == 0 and d.get('forwarded_packets') == 0)(dev.get('02:1A:2B:3C:4D:5E', {}))"
check "... its CAMs and DENMs counted as such, none secured or forwarded" $?
ngv_has its "(lambda d: abs(d.get('reported_lat', 0) - 32.0853) < 1e-6 and abs(d.get('reported_lon', 0) - 34.7818) < 1e-6
    and abs(d.get('reported_heading', 0) - 90.0) < 1e-6 and d.get('reported_heading_known') == 1
    and abs(d.get('reported_speed', 0) - 13.89) < 1e-6)(dev.get('02:1A:2B:3C:4D:5E', {}))"
check "... at the position, heading and speed it reports" $?
ngv_has its "(lambda d: (d.get('denm_cause'), d.get('denm_sub_cause'), d.get('denm_cause_name'))
    == (94, 0, 'stationaryVehicle'))(dev.get('02:1A:2B:3C:4D:5E', {}))"
check "... its DENM's cause 94 (stationaryVehicle) and sub-cause 0" $?
ngv_has its "(lambda d: (d.get('station_id'), d.get('station_type'), d.get('type'), d.get('name'))
    == (0x4CE0B890, 5, 'V2X Vehicle', 'passengerCar 4CE0B890'))(dev.get('FE:38:4C:E0:B8:90', {}))"
check "the signed CAMs' station: 0x4CE0B890, a passenger car" $?
ngv_has its "(lambda d: d.get('secured') == 1 and d.get('cam_packets', 0) > 0 and d.get('secured_packets') == d.get('cam_packets')
    and (d.get('its_aid'), d.get('signer'), d.get('signer_id')) == (36, 'certificate', '127cff384ce0b890'))(dev.get('FE:38:4C:E0:B8:90', {}))"
check "... every CAM of it secured, ITS-AID 36, signed with a certificate (digest 127cff384ce0b890)" $?
ngv_has its "(lambda d: abs(d.get('reported_lat', 0) - 52.462597) < 1e-5 and abs(d.get('reported_lon', 0) - 10.722045) < 1e-5
    and abs(d.get('reported_speed', 0) - 5.13) < 1e-6 and abs(d.get('reported_heading', 0) - 95.8) < 1e-6)(dev.get('FE:38:4C:E0:B8:90', {}))"
check "... at the position, speed and heading its CAM reports" $?
# The rest of what the V2X tab shows: the size and role in the car's CAM (4.5 m by 1.8 m, its low frequency
# container's role 0, default), and the signed CAM's size (4.2 m by 1.8 m); the newest packet's GeoNetworking header type (the car's CAM a single-hop broadcast, its DENM a
# GeoBroadcast; the signed CAMs single-hop); both moving, by their common headers' flag; channel 180
ngv_has its "(lambda d: (round(d.get('vehicle_length', 0), 6), round(d.get('vehicle_width', 0), 6), d.get('vehicle_role'),
    d.get('mobile'), d.get('channel')) == (4.5, 1.8, 'default', 1, '180') and d.get('last_header_type') in ('SHB', 'GBC'))(dev.get('02:1A:2B:3C:4D:5E', {}))"
check "the car: 4.5 m long, 1.8 m wide, role default, a SHB or GBC last, moving, on channel 180" $?
ngv_has its "(lambda d: (round(d.get('vehicle_length', 0), 6), round(d.get('vehicle_width', 0), 6),
    d.get('mobile'), d.get('last_header_type'), d.get('channel')) == (4.2, 1.8, 1, 'SHB', '180'))(dev.get('FE:38:4C:E0:B8:90', {}))"
check "the signed CAMs' station: 4.2 m long, 1.8 m wide, a SHB last, moving, on channel 180" $?

echo "== ITS-G5 with channels=\"176,180\": Kismet hops the two; then a set to 184 is taken, one to 36 refused"
start_case itshop "esp32c5:device=$PORT,mode=v2x,channels=\"176,180\",name=fake-itshop" ITS
sleep 20
uuid=$(src fake-itshop kismet.datasource.uuid)
hopping=$(src fake-itshop kismet.datasource.hopping)
code=$(curl -s -o "$WORK/set184.json" -w '%{http_code}' -u "$USER_PASS" \
    --data-urlencode 'json={"channel": "184"}' "$API/datasource/by-uuid/$uuid/set_channel.cmd")
echo "   set_channel 184: HTTP $code"
sleep 3
code36=$(curl -s -o "$WORK/set36.json" -w '%{http_code}' -u "$USER_PASS" \
    --data-urlencode 'json={"channel": "36"}' "$API/datasource/by-uuid/$uuid/set_channel.cmd")
echo "   set_channel 36: HTTP $code36"
sleep 3
finish_case itshop
report itshop
case "$uuid" in E5C50004-0000-0000-0000-*) true ;; *) false ;; esac
check "uuid E5C50004-..., the mode digit 4 (${uuid:-none})" $?
[ "$hopping" = 1 ]; check "Kismet hops the two channels of channels=" $?
faked itshop "CHANNELS 176:" && faked itshop "CHANNELS 180:"; check "the board was tuned to 176 and to 180" $?
has itshop "'$ITS_176' in phymacs.get('ITSG5', set()) and {$ITS_180} <= phymacs.get('ITSG5', set())"
check "the vehicle on 176 is seen, and the stations on 180" $?
[ "$code" = 200 ] && faked itshop "CHANNELS 184:"; check "a set to 184 is taken, and the board tuned to it" $?
has itshop 's.get("kismet.datasource.channel") == "184" and s.get("kismet.datasource.hopping") == 0'
check "... and the source stays on 184, not hopping" $?
logged itshop "fake-itshop cannot tune to channel 36 in its mode"; check "a set to 36 is refused, and Kismet logs why" $?

echo "== ITS-G5 with channel=176: Kismet is offered 176 alone, so it does not hop 180 and 176"
# Kismet adds channel= to the channels a source offers and hops the lot: offered beside 180, 176 would get
# half the time
run_case itsch 20 "esp32c5its-@TTY@:name=fake-itsch,channel=176" ITS
report itsch
has itsch 's.get("kismet.datasource.channel") == "176" and s.get("kismet.datasource.channels") == ["176"]'
check "on 176, the only channel offered" $?
faked itsch "CHANNELS 176:" && ! grep -o "CHANNELS [0-9,-]*:" "$WORK/fake-itsch.log" | grep -qv "^CHANNELS 176:$"
check "the board was tuned to 176 and never to 180" $?
has itsch "'$ITS_176' in phymacs.get('ITSG5', set()) and not ({$ITS_180} & phymacs.get('ITSG5', set()))"
check "the vehicle on 176 is seen, and nothing from 180" $?

# kismetdb's sourcemac of the stations on 180, for SQL
ITS_180_SQL=$(echo "$ITS_180" | tr '"' "'")

echo "== ITS-G5 with itsg5_log_data=false, logged to a kismetdb: no ITSG5 data rows, the packets logged all the same"
log_case itsnolog itsg5_log_data=false
run_case itsnolog 20 "esp32c5its-@TTY@:name=fake-itsnolog" ITS
LOGGING=--no-logging
report itsnolog
logged itsnolog "ITS-G5 (V2X) packets get no ITSG5 data record in kismetdb (itsg5_log_data)"
check "Kismet says the packets get no ITSG5 data record" $?
has itsnolog "{$ITS_180} <= phymacs.get('ITSG5', set())"; check "the stations on 180 are ITSG5 devices all the same" $?
rows=$(db_count itsnolog "SELECT COUNT(*) FROM data WHERE type = 'ITSG5'")
packets=$(db_count itsnolog "SELECT COUNT(*) FROM packets WHERE sourcemac IN ($ITS_180_SQL)")
echo "   kismetdb: $rows ITSG5 data rows, $packets packets from the stations on 180"
[ "$rows" -eq 0 ]; check "no ITSG5 data row in kismetdb" $?
[ "$packets" -gt 0 ]; check "the stations' packets are logged all the same" $?

echo "== ITS-G5 with dot11_ap_only_survey=true: the stations are ITSG5 devices still, their packets logged as ITSG5"
log_case itssurvey dot11_ap_only_survey=true
run_case itssurvey 20 "esp32c5its-@TTY@:name=fake-itssurvey" ITS
LOGGING=--no-logging
report itssurvey
logged itssurvey "with dot11_ap_only_survey=true dot11 keeps no stations"
check "Kismet says the ITS-G5 frames are taken from dot11, as with itsg5_hide_dot11" $?
has itssurvey "{$ITS_180} <= phymacs.get('ITSG5', set())"; check "both stations on 180 are ITSG5 devices" $?
has itssurvey "not ({$ITS_180} & phymacs.get('IEEE802.11', set()))"; check "... and dot11 has no device of them" $?
packets=$(db_count itssurvey "SELECT COUNT(*) FROM packets WHERE phyname = 'ITSG5' AND sourcemac IN ($ITS_180_SQL)")
rows=$(db_count itssurvey "SELECT COUNT(*) FROM data WHERE type = 'ITSG5'")
all=$(db_count itssurvey "SELECT COUNT(*) FROM packets WHERE phyname = 'ITSG5'")
echo "   kismetdb: $packets ITSG5 packets from the stations on 180, $all ITSG5 packets, $rows ITSG5 data rows"
[ "$packets" -gt 0 ]; check "the stations' packets are logged, as ITSG5" $?
[ "$rows" -gt 0 ] && [ "$rows" -eq "$all" ]; check "an ITSG5 data row for each ITSG5 packet (itsg5_log_data is on by default)" $?
# The fake board sends the car's CAM and DENM in turn: each says where the car is and how fast it
# goes, in its GeoNetworking header, and the car's speed would change at every packet if they
# differed (it shows in the V2X tab and the device's details)
python3 - "$WORK" <<'EOF'
import glob, json, sqlite3, sys
db = sqlite3.connect(sorted(glob.glob(sys.argv[1] + "/db-itssurvey-*.kismet"))[-1])
speeds = {}
for (blob,) in db.execute("SELECT json FROM data WHERE type = 'ITSG5'"):
    j = json.loads(blob)
    if j.get("transmitter") == "02:1A:2B:3C:4D:5E":
        speeds.setdefault(j.get("message"), set()).add(j.get("gn_speed"))
print("   the car's speeds in its GeoNetworking headers (m/s): %s" % {k: sorted(v, key=str) for k, v in speeds.items()})
sys.exit(0 if set(speeds) == {"CAM", "DENM"} and speeds["CAM"] == speeds["DENM"] == {13.89} else 1)
EOF
check "the car's CAMs and DENMs give it the same speed, 13.89 m/s" $?
# What else a data row says of the packet: the station ID in its ITS PDU header, the DENM's cause and
# sub-cause, the signed CAM's ITS-AID
python3 - "$WORK" <<'EOF'
import glob, json, sqlite3, sys
db = sqlite3.connect(sorted(glob.glob(sys.argv[1] + "/db-itssurvey-*.kismet"))[-1])
seen = {}
for (blob,) in db.execute("SELECT json FROM data WHERE type = 'ITSG5'"):
    j = json.loads(blob)
    key = (j.get("transmitter"), j.get("message"))
    seen.setdefault(key, set()).add((j.get("station_id"), j.get("cause"), j.get("sub_cause"), j.get("its_aid")))
print("   (transmitter, message): {(station ID, cause, sub-cause, ITS-AID)}: %s" % seen)
sys.exit(0 if seen.get(("02:1A:2B:3C:4D:5E", "CAM")) == {(1234567, None, None, None)}
         and seen.get(("02:1A:2B:3C:4D:5E", "DENM")) == {(1234567, 94, 0, None)}
         and seen.get(("FE:38:4C:E0:B8:90", "CAM")) == {(0x4CE0B890, None, None, 36)} else 1)
EOF
check "the data rows' station IDs, the DENM's cause 94 and sub-cause 0, the signed CAM's ITS-AID 36" $?

echo "== ITS-G5 with itsg5_hide_dot11=true: the stations are ITSG5 devices only, their packets logged as ITSG5"
log_case itshide itsg5_hide_dot11=true
run_case itshide 20 "esp32c5its-@TTY@:name=fake-itshide" ITS
LOGGING=--no-logging
report itshide
logged itshide "ITS-G5 (V2X) frames are taken from the IEEE802.11 phy (itsg5_hide_dot11)"
check "Kismet says the ITS-G5 frames are taken from dot11, by itsg5_hide_dot11" $?
has itshide "{$ITS_180} <= phymacs.get('ITSG5', set())"; check "both stations on 180 are ITSG5 devices" $?
has itshide "not ({$ITS_180} & phymacs.get('IEEE802.11', set()))"; check "... and dot11 has no device of them" $?
has itshide "'$ITS_NOT_GN' in phymacs.get('IEEE802.11', set()) and '$ITS_NOT_GN' not in phymacs.get('ITSG5', set())"
check "the frame that is no GeoNetworking is dot11's still: only ITS-G5 frames are taken" $?
packets=$(db_count itshide "SELECT COUNT(*) FROM packets WHERE phyname = 'ITSG5' AND sourcemac IN ($ITS_180_SQL)")
dot11=$(db_count itshide "SELECT COUNT(*) FROM packets WHERE phyname = 'IEEE802.11' AND sourcemac IN ($ITS_180_SQL)")
echo "   kismetdb: $packets ITSG5 and $dot11 IEEE802.11 packets from the stations on 180"
[ "$packets" -gt 0 ] && [ "$dot11" -eq 0 ]; check "the stations' packets are logged as ITSG5, none as IEEE802.11" $?
# The phy fills in what dot11 would have: the packet's source and destination are the frame's, the stations'
# broadcasts to ff:ff:ff:ff:ff:ff
other=$(db_count itshide "SELECT COUNT(*) FROM packets WHERE phyname = 'ITSG5' AND sourcemac IN ($ITS_180_SQL) AND destmac != 'FF:FF:FF:FF:FF:FF'")
echo "   kismetdb: $other of them to another address than FF:FF:FF:FF:FF:FF"
[ "$packets" -gt 0 ] && [ "$other" -eq 0 ]; check "... each from its station to the broadcast address, the frame's receiver" $?

echo "== ITS-G5 replayed from a pcap at full speed (realtime=false): each station's record is its last packet's"
# 40 stations (the fake board's CAM, each with its own MAC and station ID), one after the other, 300
# packets each, 1 s apart. Kismet hands packets to its packet threads in any order, so an older
# packet of a station is often done after its newest: the station's last message, position,
# altitude, speed and heading have to be from the newest packet that gave them all the same, as
# the device's last_time is the newest packet's. Packet k of station s is by turns ((k + s) % 3) a
# CAM, a CAM without a fix (no position, in it or in its GeoNetworking header, but a speed, an
# altitude and a heading) and a GeoNetworking packet with no CAM (a position, a speed and a heading,
# but no altitude), with an altitude of k m and a speed of (100 + k) cm/s: so a station's last
# packet is one of the three, and its altitude, or its position, is from the packet before.
python3 - "$WORK/its-order.pcap" "$HERE/tools" <<'EOF'
import struct, sys
sys.path.insert(0, sys.argv[2])
import fake_board as fb
CAM, SOPV = 76, 44      # the CAM's and the GeoNetworking source position vector's offsets
# Bit offsets in the CAM (UPER): the latitude (after the header, generation time, the containers'
# bits and the station type), the altitude (after the longitude and the confidence ellipse) and the
# speed (after the altitude's confidence, the high frequency container's choice and the heading)
LAT = 48 + 16 + 3 + 1 + 8
ALT = LAT + 31 + 32 + 36
SPEED = ALT + 20 + 4 + 2 + 7 + 12 + 7
def bits(buf, pos, n, v=None):
    if v is None:
        return sum(((buf[(pos + i) // 8] >> (7 - (pos + i) % 8)) & 1) << (n - 1 - i) for i in range(n))
    for i in range(n):
        m = 1 << (7 - (pos + i) % 8)
        buf[(pos + i) // 8] = buf[(pos + i) // 8] | m if (v >> (n - 1 - i)) & 1 else buf[(pos + i) // 8] & ~m
# The offsets, checked against what the CAM holds: 32.0853 N, 15.00 m (+100000), 13.89 m/s
assert (bits(fb.ITS_CAM, CAM * 8 + LAT, 31), bits(fb.ITS_CAM, CAM * 8 + ALT, 20),
        bits(fb.ITS_CAM, CAM * 8 + SPEED, 14)) == (900000000 + 320853000, 101500, 1389)
T = 1795100000
out = [struct.pack("<IHHiIII", 0xA1B2C3D4, 2, 4, 0, 0, 65535, 127)]
for s in range(40):
    for k in range(300):
        f = bytearray(fb.its_vehicle(bytes([2, 0x4f, 0xe2, 0xe0, 0, s]), 0x4FE20000 + s))
        bits(f, CAM * 8 + ALT, 20, 100 * k + 100000)
        bits(f, CAM * 8 + SPEED, 14, 100 + k)
        struct.pack_into(">H", f, SOPV + 20, 0x8000 | (100 + k))
        if (k + s) % 3 == 1:    # no fix: unavailable in the CAM, out of range in the header
            bits(f, CAM * 8 + LAT, 31, 900000001 + 900000000)
            struct.pack_into(">i", f, SOPV + 12, 0x7FFFFFFF)
        elif (k + s) % 3 == 2:  # BTP port 2099: no CAM
            struct.pack_into(">H", f, CAM - 4, 2099)
        rec = fb.its_record(180, k, bytes(f))
        out.append(struct.pack("<IIII", T + 400 * s + k, 0, len(rec), len(rec)) + rec)
open(sys.argv[1], "wb").write(b"".join(out))
EOF
printf 'kismet_packet_threads=8\n' > "$WORK/override-itsorder.conf"
LOGGING="--no-logging --override $WORK/override-itsorder.conf"
# type=pcapfile: no probe, in which Kismet's other capture helpers would start (and some crash
# without NET_ADMIN)
start_kismet itsorder "$WORK/its-order.pcap:name=fake-itsorder,realtime=false,type=pcapfile"
LOGGING=--no-logging
wait_kismet || kismet_alive itsorder
for i in $(seq 1 60); do
    n=$(src fake-itsorder kismet.datasource.num_packets)
    [ "${n:-0}" -ge 12000 ] 2>/dev/null && break
    sleep 0.5
done
sleep 3
api /devices/views/phy-ITSG5/devices.json \
    '{"fields": ["kismet.device.base.macaddr", "kismet.device.base.last_time", "itsg5.device"]}' \
    > "$WORK/devices-itsorder.json"
kismet_alive itsorder
if [ -n "${KPID:-}" ]; then kill "$KPID" 2>/dev/null; wait "$KPID" 2>/dev/null; KPID=; fi
sleep 2
python3 - "$WORK/devices-itsorder.json" <<'EOF'
import json, sys
try:
    devices = json.load(open(sys.argv[1]))
except ValueError:
    devices = []
ours = [d for d in devices if d["kismet.device.base.macaddr"].startswith("02:4F:E2:E0:00:")]
def want(d):
    # station s's last packet, packet 299 at T + 400 s + 299: a CAM without a fix gives no
    # position, and a packet with no CAM no altitude, which are then packet 298's
    s = int(d["kismet.device.base.macaddr"][-2:], 16)
    last, kind = 1795100000 + 400 * s + 299, (299 + s) % 3
    return {"last_time": last, "last_message_time": last, "reported_heading_time": last,
            "reported_time": last - (kind == 1), "reported_alt": 299.0 - (kind == 2), "reported_speed": 3.99}
def got(d):
    i = d["itsg5.device"]
    return {"last_time": d["kismet.device.base.last_time"], **{k: (round(i["itsg5.device." + k], 6)
            if k.startswith("reported_") and not k.endswith("_time") else i["itsg5.device." + k])
            for k in ("last_message_time", "reported_heading_time", "reported_time", "reported_alt", "reported_speed")}}
off = [d for d in ours if got(d) != want(d)]
print("   %d of the 40 stations; %d with a record older than the packets it should be from%s" % (len(ours), len(off),
      "".join("\n     %s: %s" % (d["kismet.device.base.macaddr"],
                                 ", ".join("%s %s, not %s" % (k, v, want(d)[k]) for k, v in got(d).items() if v != want(d)[k]))
              for d in off[:3])))
sys.exit(0 if len(ours) == 40 and not off else 1)
EOF
check "every station's last message, position, altitude, speed and heading are from the newest packet that gave them" $?

echo "== ITS-G5 replayed from a pcap: a forwarded packet, a roadside unit, and a position that comes without a heading"
# Built from the fake board's frames, 1 s apart. The car (02:1a:2b:3c:4d:5e) sends its CAM, then its DENM again as
# a forwarder would (RHL 9 of MHL 10, its own MAC in the source position vector) from 32.5 N 35.0 E: its own packet,
# repeated, which moves it. Then it forwards a DENM of another station (RHL 9 of MHL 10, a source position vector
# with that station's MAC, 02:e5:c5:00:00:f0, at 40.0 N 20.0 E, and its station ID 0x0E5C50F0): the car's position,
# station ID and type have to stay its own, and both packets are counted as forwarded. A roadside unit
# (02:e5:c5:00:00:f1, station 0x0E5C50F1): the CAM's station type 15, its GeoNetworking address's 5. A vehicle
# (02:e5:c5:00:00:f2, station 0x0E5C50F2) sends its CAM (heading 90.0), then a GeoNetworking packet with no CAM
# from 33.0 N, its heading 3601, which is none: the position is the newer one's, the heading the CAM's, and the
# heading not known for that position. A roadside unit that sends no CAM (02:e5:c5:00:00:f3, station 0x0E5C50F3):
# a DENM alone, its GeoNetworking address's station type 15 and its common header's flag not moving; its station
# type is the address's.
python3 - "$WORK/its-rec.pcap" "$HERE/tools" <<'EOF'
import struct, sys
sys.path.insert(0, sys.argv[2])
import fake_board as fb
CAM, SOPV = 76, 44
ST = 48 + 16 + 3 + 1    # the CAM's station type's bit offset (see the itsorder case)
def bits(buf, pos, n, v=None):
    if v is None:
        return sum(((buf[(pos + i) // 8] >> (7 - (pos + i) % 8)) & 1) << (n - 1 - i) for i in range(n))
    for i in range(n):
        m = 1 << (7 - (pos + i) % 8)
        buf[(pos + i) // 8] = buf[(pos + i) // 8] | m if (v >> (n - 1 - i)) & 1 else buf[(pos + i) // 8] & ~m
# The DENM is a GeoBroadcast: basic header at 32 (RHL at 35), common header at 36 (MHL at 42), the source
# position vector at 48 (its MAC at 50, latitude at 60, longitude at 64), the ITS PDU header at 92
fwd = bytearray(fb.ITS_DENM)
assert (fwd[35], fwd[42], bytes(fwd[50:56]), struct.unpack_from(">I", fwd, 94)[0]) == (10, 10, bytes(fwd[10:16]), 1234567)
fwd[35] = 9
own = bytearray(fwd)
struct.pack_into(">ii", own, 60, 325000000, 350000000)
fwd[50:56] = b"\x02\xe5\xc5\x00\x00\xf0"
struct.pack_into(">iiI", fwd, 60, 400000000, 200000000, 0)
struct.pack_into(">I", fwd, 94, 0x0E5C50F0)
rsu = bytearray(fb.its_vehicle(b"\x02\xe5\xc5\x00\x00\xf1", 0x0E5C50F1))
assert bits(rsu, CAM * 8 + ST, 8) == 5 and rsu[SOPV] >> 2 == 5
bits(rsu, CAM * 8 + ST, 8, 15)
cam = fb.its_vehicle(b"\x02\xe5\xc5\x00\x00\xf2", 0x0E5C50F2)
gn = bytearray(cam)
assert struct.unpack_from(">iiHH", gn, SOPV + 12) == (320853000, 347818000, 0x856D, 900)
struct.pack_into(">i", gn, SOPV + 12, 330000000)
struct.pack_into(">H", gn, SOPV + 22, 3601)
struct.pack_into(">H", gn, CAM - 4, 2099)       # BTP port 2099: no CAM
# The DENM's source position vector's GeoNetworking address at 48: M, then the station type in bits 6-2; the
# common header's flags at 39, the mobile flag their top bit
rsu_gn = bytearray(fb.ITS_DENM)
assert rsu_gn[48] >> 2 == 5 and rsu_gn[39] == 0x80
rsu_gn[10:16] = rsu_gn[50:56] = b"\x02\xe5\xc5\x00\x00\xf3"
rsu_gn[48] = (rsu_gn[48] & 0x83) | 15 << 2
rsu_gn[39] = 0
struct.pack_into(">I", rsu_gn, 94, 0x0E5C50F3)
T = 1795300000
out = [struct.pack("<IHHiIII", 0xA1B2C3D4, 2, 4, 0, 0, 65535, 127)]
for k, f in enumerate((fb.ITS_CAM, own, fwd, rsu, cam, gn, rsu_gn)):
    rec = fb.its_record(180, k, bytes(f))
    out.append(struct.pack("<IIII", T + k, 0, len(rec), len(rec)) + rec)
open(sys.argv[1], "wb").write(b"".join(out))
EOF
start_kismet itsrec "$WORK/its-rec.pcap:name=fake-itsrec,realtime=false,type=pcapfile"
wait_kismet || kismet_alive itsrec
for i in $(seq 1 40); do
    n=$(src fake-itsrec kismet.datasource.num_packets)
    [ "${n:-0}" -ge 7 ] 2>/dev/null && break
    sleep 0.5
done
sleep 3
ngv_snapshot itsrec
finish_case itsrec
station_report itsrec
ngv_has itsrec "sorted(dev) == ['02:1A:2B:3C:4D:5E', '02:E5:C5:00:00:F1', '02:E5:C5:00:00:F2', '02:E5:C5:00:00:F3']"
check "a device for each transmitter, none for the station whose packet was forwarded" $?
ngv_has itsrec "(lambda d: d.get('forwarded_packets') == 2 and d.get('forwarded') == 1 and d.get('denm_packets') == 2
    and (d.get('station_id'), d.get('station_type'), d.get('type')) == (1234567, 5, 'V2X Vehicle')
    and abs(d.get('reported_lat', 0) - 32.5) < 1e-6 and abs(d.get('reported_lon', 0) - 35.0) < 1e-6
    and d.get('reported_time') == 1795300001)(dev.get('02:1A:2B:3C:4D:5E', {}))"
check "both forwarded packets counted; the car's position its own repeated DENM's, not the other station's" $?
ngv_has itsrec "(lambda d: (d.get('station_type'), d.get('station_type_name'), d.get('type'), d.get('name'))
    == (15, 'roadSideUnit', 'V2X RSU', 'roadSideUnit 0E5C50F1'))(dev.get('02:E5:C5:00:00:F1', {}))"
check "the roadside unit: station type 15 from its CAM, a V2X RSU" $?
ngv_has itsrec "(lambda d: abs(d.get('reported_lat', 0) - 33.0) < 1e-6 and d.get('reported_time') == 1795300005
    and abs(d.get('reported_heading', 0) - 90.0) < 1e-6 and d.get('reported_heading_time') == 1795300004
    and d.get('reported_heading_known') == 0 and d.get('other_packets') == 1)(dev.get('02:E5:C5:00:00:F2', {}))"
check "a position without a valid heading: the position the newer packet's, the heading the CAM's and not known" $?
ngv_has itsrec "(lambda d: (d.get('station_type'), d.get('station_type_name'), d.get('type'), d.get('name'), d.get('mobile'),
    d.get('denm_packets'), d.get('cam_packets')) == (15, 'roadSideUnit', 'V2X RSU', 'roadSideUnit 0E5C50F3', 0, 1, 0))(dev.get('02:E5:C5:00:00:F3', {}))"
check "the roadside unit with no CAM: station type 15 from its GeoNetworking address, a V2X RSU, not moving" $?
ngv_has itsrec "all(d.get('channel') == '180' for d in dev.values())"
check "each station on channel 180, by its frequency: a pcap gives none" $?

echo "== the same pcap replayed by two sources at once: a frame both hear is counted once, and seen by both"
# Kismet takes the second copy of a frame as a duplicate of the first: what it adds is where and by which
# source the frame was heard, not another packet. So each station's record, and its packet count, have to be
# the ones a single source gave in the itsrec case, and its device seen by both sources.
cp "$WORK/its-rec.pcap" "$WORK/its-rec-2.pcap"
start_kismet itsdup "$WORK/its-rec.pcap:name=fake-itsdup,realtime=false,type=pcapfile"
wait_kismet || kismet_alive itsdup
code=$(curl -s -o "$WORK/itsdup-add.json" -w '%{http_code}' -u "$USER_PASS" \
    --data-urlencode "json={\"definition\": \"$WORK/its-rec-2.pcap:name=fake-itsdup2,realtime=false,type=pcapfile\"}" \
    "$API/datasource/add_source.cmd")
echo "   add_source of the second: HTTP $code"
for i in $(seq 1 40); do
    n=$(src fake-itsdup kismet.datasource.num_packets)
    n2=$(src fake-itsdup2 kismet.datasource.num_packets)
    [ "${n:-0}" -ge 7 ] 2>/dev/null && [ "${n2:-0}" -ge 7 ] 2>/dev/null && break
    sleep 0.5
done
sleep 3
ngv_snapshot itsdup
finish_case itsdup
station_report itsdup
python3 -c "$NGVPY"'
one = devices(sys.argv[4])
uuids = sorted(str(s.get("kismet.datasource.uuid")) for s in load(sys.argv[5], []) or []
               if s.get("kismet.datasource.name") in ("fake-itsdup", "fake-itsdup2"))
strip = lambda d: {k: v for k, v in d.items() if k != "seenby"}
off = sorted(m for m in set(dev) | set(one) if strip(dev.get(m, {})) != strip(one.get(m, {})))
for m in off[:3]:
    print("   %s differs: %s" % (m, ", ".join("%s %r, not %r" % (k, dev.get(m, {}).get(k), one.get(m, {}).get(k))
                                            for k in sorted(set(dev.get(m, {})) | set(one.get(m, {})))
                                            if k != "seenby" and dev.get(m, {}).get(k) != one.get(m, {}).get(k))))
print("   sources %s; seen by %s" % (uuids, sorted(set(tuple(d.get("seenby", [])) for d in dev.values()))))
sys.exit(0 if len(uuids) == 2 and len(dev) == 4 and not off and all(d.get("seenby") == uuids for d in dev.values()) else 1)
' "$WORK/ngv-itsdup.json" "$WORK/itsdev-itsdup.json" "$WORK/alerts-itsdup.json" "$WORK/itsdev-itsrec.json" \
    "$WORK/sources-itsdup.json"
check "each station's record and packet count those of one source, and seen by both sources" $?

echo "== a station's packet stream (/devices/pcap/by-key): the ITS-G5 frames in its dot11 device's stream and its ITSG5 device's"
# dot11 lists its own device of the station in the packet, and the ITSG5 phy's goes beside it (itsg5_hide_dot11
# is off): each device's stream has to carry the station's frames. Kismet is killed (SIGKILL) with the streams
# open, after the board is stopped: the Kismet built here can crash when a stream's client goes, or when it is
# stopped with one open (an upstream use-after-free in packetchain, fixed after the version the image builds)
start_case itspcap "esp32c5its-@TTY@:name=fake-itspcap" ITS
wait_kismet || kismet_alive itspcap
keys=
for i in $(seq 1 40); do
    api /devices/views/all/devices.json \
        '{"fields": ["kismet.device.base.key", "kismet.device.base.phyname", "kismet.device.base.macaddr"]}' \
        > "$WORK/keys-itspcap.json"
    keys=$(python3 -c '
import json, sys
try:
    devices = json.load(open(sys.argv[1]))
except ValueError:
    devices = []
k = {d.get("kismet.device.base.phyname"): d.get("kismet.device.base.key") for d in devices
     if d.get("kismet.device.base.macaddr") == "02:1A:2B:3C:4D:5E"}
if "IEEE802.11" in k and "ITSG5" in k:
    print(k["IEEE802.11"], k["ITSG5"])
' "$WORK/keys-itspcap.json")
    [ -n "$keys" ] && break
    sleep 0.5
done
echo "   the car's devices: dot11 and ITSG5 ${keys:-not both found}"
DKEY=${keys% *} IKEY=${keys#* }
if [ -n "$keys" ]; then
    curl -sN -u "$USER_PASS" -o "$WORK/stream-dot11.pcapng" "$API/devices/pcap/by-key/$DKEY/packets.pcapng" &
    SPID=$!
    curl -sN -u "$USER_PASS" -o "$WORK/stream-itsg5.pcapng" "$API/devices/pcap/by-key/$IKEY/packets.pcapng" &
    SPID="$SPID $!"
    sleep 8
fi
kill "$FPID" 2>/dev/null; wait "$FPID" 2>/dev/null; FPID=
sleep 1
kismet_alive itspcap
if [ -n "${KPID:-}" ]; then
    kids=$(children_of "$KPID")
    kill -KILL "$KPID" 2>/dev/null; wait "$KPID" 2>/dev/null; KPID=
    # shellcheck disable=SC2086
    [ -n "$kids" ] && kill $kids 2>/dev/null
fi
# shellcheck disable=SC2086
[ -n "${SPID:-}" ] && { kill $SPID 2>/dev/null; wait $SPID 2>/dev/null; SPID=; }
sleep 2
# The car's ITS-G5 frames in a pcapng (radiotap or plain 802.11): data frames from it with LLC/SNAP for GeoNetworking
CARPY='
import struct, sys
def frames(path):
    try:
        b = open(path, "rb").read()
    except OSError:
        return 0
    n, at, links, end = 0, 0, [], "<"
    while at + 12 <= len(b):
        t, ln = struct.unpack_from(end + "II", b, at)
        if t == 0x0A0D0D0A:
            end = "<" if b[at + 8:at + 12] == b"\x4d\x3c\x2b\x1a" else ">"
            t, ln = struct.unpack_from(end + "II", b, at)
            links = []
        if ln < 12 or at + ln > len(b):
            break
        if t == 1:
            links.append(struct.unpack_from(end + "H", b, at + 8)[0])
        elif t == 6:
            i, _, _, cap = struct.unpack_from(end + "IIII", b, at + 8)
            f = b[at + 28:at + 28 + cap]
            if i < len(links) and links[i] == 127 and len(f) >= 4:
                f = f[struct.unpack_from("<H", f, 2)[0]:]
            if len(f) >= 32 and f[0] & 0x0C == 0x08 and f[10:16] == bytes.fromhex("021a2b3c4d5e"):
                h = 26 if f[0] & 0x80 else 24
                n += f[h:h + 8] == bytes.fromhex("aaaa030000008947")
        at += ln
    return n
'
dot11=$(python3 -c "$CARPY"'
print(frames(sys.argv[1]))' "$WORK/stream-dot11.pcapng")
itsg5=$(python3 -c "$CARPY"'
print(frames(sys.argv[1]))' "$WORK/stream-itsg5.pcapng")
echo "   the car's ITS-G5 frames: $dot11 in its dot11 device's stream, $itsg5 in its ITSG5 device's"
[ "${dot11:-0}" -gt 0 ]; check "the car's ITS-G5 frames are in its dot11 device's packet stream" $?
[ "${itsg5:-0}" -gt 0 ]; check "... and in its ITSG5 device's" $?

echo "== ITS-G5 on firmware without it (before the mode, or an ESP32-S3): MODE ITS ignored, Wi-Fi answers"
run_case noits 22 "esp32c5:device=$PORT,mode=its,name=fake-noits" WIFI --lacks ITS
report noits
faked noits "this firmware has no such radio, ignored"; check "the fake ignored MODE ITS" $?
n=$(grep -cF "fake-noits: lost sync (the board sends link type 127, not 147)" "$WORK/kismet-noits.log")
echo "   'lost sync (the board sends link type 127, not 147)' said $n time(s)"
[ "$n" -ge 1 ] && [ "$n" -le 2 ]; check "Wi-Fi's link type is refused, said once per helper" $?
logged noits "not 147); its firmware has no V2X (ITS-G5) mode: flash the current sniffer firmware, on an ESP32-C5"
check "... with what the board lacks" $?
logged noits "fake-noits: no capture from the board on $PORT for 15 seconds: it answers in link type 127, not 147;"
check "the helper's 15 s reason says the board answers in Wi-Fi's link type" $?
! logged noits "fake-noits capturing"; check "never said to be capturing" $?
has noits '"IEEE802.11" not in phys and "ITSG5" not in phys'; check "no Wi-Fi frame passed for ITS-G5" $?

# The NGV (802.11bd) detector. The fake board's signed-CAM station (fe:38:4c:e0:b8:90) is an NGV one, whose
# group-addressed 802.11p frames carry Duration/ID 2; the car (02:1a:2b:3c:4d:5e) sends 0. With ngv=on the board
# also passes on what it heard with a bad FCS: per 10 frames on 180 one of the 14 NGV PPDUs of the test vectors on
# 5900 MHz (tools/fake_board.py NGV_VECTORS), each its first 7 octets as an 802.11p receiver decodes them, and
# four frames that are none (a candidate that does not match, one at 6 Mb/s, a metadata-only one and one of 3
# octets); with ngv=on only the two candidates of each ten go on, with ngv=all all five. What Kismet's ITSG5 phy
# makes of them is at /phy/ITSG5/ngv_activity.json, one record per source and frequency.
NGV_CAPABLE=FE:38:4C:E0:B8:90
NGV_NOT=02:1A:2B:3C:4D:5E
# The NGV-SIG of the 14 PPDUs on 5900 MHz: L-SIG LENGTH, bandwidth, NGV-MCS, NGV-LTF and midamble period, as the
# project's NGV generator made them (tools/rf-testgen/vectors/ngv/ngv_as_11p.json): the last match must be one of them
NGV_SIGS='{(144, 10, 0, "2x", 8), (324, 10, 0, "1x", 4), (189, 10, 1, "2x", 16), (48, 10, 3, "2x", 8),
 (57, 10, 4, "1x", 8), (30, 10, 5, "1x", 8), (57, 10, 7, "1x", 16), (27, 10, 8, "1x", 8), (297, 10, 15, "2x-rep", 8),
 (405, 10, 15, "2x-rep", 4), (78, 20, 0, "2x", 8), (42, 20, 4, "1x", 8), (30, 20, 9, "1x", 16), (291, 20, 15, "2x", 4)}'

echo "== ITS-G5 with ngv=on: the NGV detector, NGV PPDUs among the FCS-failed frames, and an NGV-capable station"
log_case ngv
start_case ngv "esp32c5its-@TTY@:name=fake-ngv,ngv=on" ITS
sleep 25
ngv_snapshot ngv
finish_case ngv
LOGGING=--no-logging
report ngv
ngv_report ngv
faked ngv "START answered, NGV CAND"; check "ngv=on: START asked the board for the detector (NGV=CAND), and it said so" $?
logged ngv "fake-ngv capturing (its, NGV detector on)"; check "the helper says the detector is on" $?
logged ngv "fake-ngv: NGV detector on: the board heard"; check "the board's stats reach Kismet as a message" $?
ngv_has ngv 'list(ngv) == [5900000] and ngv[5900000].get("datasource_name") == "fake-ngv" and ngv[5900000].get("channel") == "180"'
check "one NGV activity record, the source's on 5900000 kHz (channel 180)" $?
ngv_has ngv '(lambda r: r.get("matches", 0) >= 3 and r.get("strict_matches") == r.get("matches") and r.get("candidates", 0) >= r.get("matches", 0) + 1 and r.get("fcs_failed") == r.get("candidates") and (r.get("short"), r.get("other_rate"), r.get("bad_length")) == (0, 0, 0))(ngv.get(5900000, {}))'
check "NGV PPDUs matched (strict, all of them), every FCS-failed frame a candidate, the one that is none not matched" $?
ngv_has ngv "(lambda r: (r.get('last_l_length'), r.get('last_bw'), r.get('last_mcs'), r.get('last_ltf'), r.get('last_midamble')) in $NGV_SIGS)(ngv.get(5900000, {}))"
check "the last NGV-SIG is one of the test vectors'" $?
python3 - "$WORK/devices-its.json" "$WORK/devices-ngv.json" <<'EOF'
import json, sys
def macs(path):
    try:
        devices = json.load(open(path))
    except ValueError:
        devices = []
    out = {}
    for d in devices:
        out.setdefault(d.get("kismet.device.base.phyname"), set()).add(d.get("kismet.device.base.macaddr"))
    return out
its, ngv = macs(sys.argv[1]), macs(sys.argv[2])
print("   devices: its case %s; ngv case %s" % ({p: sorted(m) for p, m in its.items()}, {p: sorted(m) for p, m in ngv.items()}))
sys.exit(0 if ngv.get("ITSG5") == its.get("ITSG5") and ngv.get("IEEE802.11") == its.get("IEEE802.11")
         and set(ngv) <= {"ITSG5", "IEEE802.11"} else 1)
EOF
check "no device from an FCS-failed frame: the ITSG5 and dot11 devices are those of the plain its case" $?
ngv_has ngv "dev.get('$NGV_CAPABLE', {}).get('ngv_capable') == 1 and dev.get('$NGV_CAPABLE', {}).get('ngv_dur2_packets', 0) >= 1"
check "the station sending Duration/ID 2 is NGV capable" $?
ngv_has ngv "dev.get('$NGV_NOT', {}).get('ngv_capable') == 0 and dev.get('$NGV_NOT', {}).get('ngv_dur0_packets', 0) >= 1"
check "the one sending 0 is not, and its Duration/ID 0 frames are counted" $?
ngv_has ngv 'len(alerts) == 1'; check "one NGVACTIVITY alert" $?
rows=$(db_count ngv "SELECT COUNT(*) FROM data WHERE type = 'ITSG5NGV'")
echo "   kismetdb: $rows ITSG5NGV data rows"
[ "$rows" -ge 1 ]; check "the matches are logged to kismetdb as ITSG5NGV data rows" $?

ngv_case() {  # ngv_case CASE SECONDS DEFINITION [FAKE-OPTIONS]: run_case, the NGV snapshot taken before Kismet stops
    case=$1 seconds=$2 definition=$3
    shift 3
    start_case "$case" "$definition" "$@"
    sleep "$seconds"
    ngv_snapshot "$case"
    finish_case "$case"
}

echo "== ITS-G5 with ngv=all: every errored frame, the metadata-only and short ones too"
ngv_case ngvall 20 "esp32c5its-@TTY@:name=fake-ngvall,ngv=all" ITS
ngv_report ngvall
faked ngvall "START answered, NGV ALL"; check "ngv=all: START asked for NGV=ALL" $?
logged ngvall "fake-ngvall capturing (its, NGV detector all)"; check "the helper says the detector is on, all" $?
ngv_has ngvall '(lambda r: r.get("short", 0) >= 1 and r.get("other_rate", 0) >= 1 and r.get("matches", 0) >= 1)(ngv.get(5900000, {}))'
check "the metadata-only and 3-octet frames counted short, the 6 Mb/s one another rate, and NGV PPDUs matched" $?
ngv_has ngvall '(lambda r: r.get("fcs_failed") is not None and r.get("fcs_failed") == r.get("short", 0) + r.get("other_rate", 0) + r.get("bad_length", 0) + r.get("candidates", 0))(ngv.get(5900000, {}))'
check "every FCS-failed frame counted once: short + other rate + bad length + candidates" $?

echo "== ITS-G5 with ngv=off (the default): START as it always was, and nothing passed on with a bad FCS"
ngv_case ngvoff 15 "esp32c5its-@TTY@:name=fake-ngvoff" ITS
ngv_report ngvoff
faked ngvoff "START answered" && ! faked ngvoff "NGV"; check "no NGV= in START, and the board answers a plain marker" $?
! logged ngvoff "NGV detector"; check "the helper says nothing of the detector" $?
ngv_has ngvoff 'raw == []'; check "no NGV activity: the REST answer is []" $?
ngv_has ngvoff "dev.get('$NGV_CAPABLE', {}).get('ngv_capable') == 1"; check "the Duration/ID 2 station is NGV capable all the same" $?

echo "== ITS-G5 with ngv=on, on firmware without the detector (--lacks NGV)"
ngv_case ngvold 15 "esp32c5its-@TTY@:name=fake-ngvold,ngv=on" ITS --lacks NGV
ngv_report ngvold
n=$(grep -cF "fake-ngvold: the board's firmware has no NGV (802.11bd) detector, so ngv=on does nothing: flash the current sniffer firmware" "$WORK/kismet-ngvold.log")
echo "   the old-firmware message said $n time(s)"
[ "$n" -eq 1 ]; check "the helper says once that the firmware has no NGV detector" $?
logged ngvold "fake-ngvold capturing (its)"; check "... and captures all the same" $?
ngv_has ngvold "{'$NGV_CAPABLE', '$NGV_NOT'} <= set(dev)"; check "the ITS-G5 stations are there" $?
ngv_has ngvold 'raw == []'; check "no NGV activity" $?

echo "== ngv= that is wrong in itself: a value that is none, and on with a radio other than ITS-G5"
start_case ngvbad "esp32c5its-@TTY@:name=fake-ngvbad,ngv=maybe" ITS
sleep 6
code=$(curl -s -o "$WORK/ngvbad2.json" -w '%{http_code}' -u "$USER_PASS" \
    --data-urlencode "json={\"definition\": \"esp32c5-$TTY:name=fake-ngvbad2,mode=wifi,ngv=on,type=esp32c5\"}" "$API/datasource/add_source.cmd")
echo "   esp32c5-$TTY:mode=wifi,ngv=on: HTTP $code"
sleep 4
finish_case ngvbad
logged ngvbad "esp32c5its-$TTY: ngv must be off, on or all"; check "ngv=maybe is refused, and Kismet shows why" $?
logged ngvbad "esp32c5-$TTY: ngv=on needs mode its (the NGV detector is ITS-G5 only)"
check "ngv=on with mode=wifi is refused, and Kismet shows why" $?
! faked ngvbad "START answered"; check "the board is never asked to start" $?

echo "== NGV PPDUs replayed from a pcap: the 16 test vectors and the four frames that are none, every count exact"
# and one more, NGV vector 0 heard with a bad FCS on 5180 MHz, which is no ITS-G5 frequency: it is not counted.
# ngv.pcap is that (the ngvrate case replays it); this case's ngv-more.pcap has two more on 5900 MHz: vector 1 with
# a bit of its 7th octet flipped (the RNGV-SIG's last octet then not the NGV-SIG's: a match, but not a strict one),
# and an NGV ranging NDP, NGV-SIG 01b100 at L-SIG LENGTH 15 (tests/c/test_its_decode.c ngv_sig_ndp)
python3 - "$WORK/ngv.pcap" "$HERE/tools" "$WORK/ngv-more.pcap" <<'EOF'
import struct, sys, zlib
sys.path.insert(0, sys.argv[2])
import fake_board as fb
fb.write_ngv_pcap(sys.argv[1])
h = fb.ngv_vector(0)
h.frame = h.frame[:-5] + bytes([h.frame[-5] ^ 0x5A]) + h.frame[-4:]  # not the 5900 MHz one's frame, which Kismet
assert struct.pack("<I", zlib.crc32(h.frame[:-4])) != h.frame[-4:]  # could take for a duplicate; its FCS bad
data, orig = fb.ngv_record(h, fb.NGV_ALL, 99, 5180)
with open(sys.argv[1], "ab") as f:
    f.write(struct.pack("<IIII", 1795200100, 0, len(data), orig) + data)
relaxed = fb.ngv_vector(1)
relaxed.frame = relaxed.frame[:6] + bytes([relaxed.frame[6] ^ 0x01]) + relaxed.frame[7:]
ndp = bytes.fromhex("5b39dea0fae3ed") + bytes(range(1, 9))
assert struct.pack("<I", zlib.crc32(ndp[:-4])) != ndp[-4:]
more = open(sys.argv[1], "rb").read()
for k, heard in enumerate((relaxed, fb.NgvHeard("N1", fb.WIFI_PKT_DATA, fb.RATE_3M, len(ndp), ndp))):
    data, orig = fb.ngv_record(heard, fb.NGV_ALL, 100 + k, 5900)
    more += struct.pack("<IIII", 1795200101 + k, 0, len(data), orig) + data
open(sys.argv[3], "wb").write(more)
EOF
start_kismet ngvpcap "$WORK/ngv-more.pcap:name=fake-ngvpcap,realtime=false,type=pcapfile"
wait_kismet || kismet_alive ngvpcap
for i in $(seq 1 40); do
    n=$(src fake-ngvpcap kismet.datasource.num_packets)
    [ "${n:-0}" -ge 23 ] 2>/dev/null && break
    sleep 0.5
done
sleep 3
ngv_snapshot ngvpcap
finish_case ngvpcap
ngv_report ngvpcap
ngv_has ngvpcap 'counts(5900000) == (20, 2, 1, 0, 17, 16, 15, 0)'
check "5900 MHz: 20 FCS-failed, 2 short, 1 at another rate, 0 of a bad length, 17 candidates, 16 NGV PPDUs, 15 strict" $?
ngv_has ngvpcap '[ngv.get(f, {}).get(k) for f in (5900000, 5910000) for k in ("ndp_matches", "cut_matches")] == [1, 0, 0, 0]'
check "... one of them the NDP, and none cut short (nor any on 5910 MHz)" $?
ngv_has ngvpcap 'counts(5910000) == (2, 0, 0, 0, 2, 2, 2, 0)'
check "5910 MHz: the two 20 MHz PPDUs seen through their upper half" $?
ngv_has ngvpcap 'sorted(ngv, key=str) == [5900000, 5910000]'
check "no record of the frame on 5180 MHz: only ITS-G5 frequencies are looked at" $?
python3 -c "$PYLOAD"'
sys.exit(0 if not devices else 1)
' "$WORK/sources-ngvpcap.json" "$WORK/devices-ngvpcap.json" ngvpcap; check "not a single device from them" $?
ngv_has ngvpcap 'len(alerts) == 2'; check "an NGVACTIVITY alert for each frequency" $?

# The same pcap with the detector (itsg5_ngv_detect) and then the alert (itsg5_ngv_alert) turned off
ngv_off_case() {  # ngv_off_case CASE OPTION=VALUE
    printf '%s\n' "$2" > "$WORK/override-$1.conf"
    LOGGING="--no-logging --override $WORK/override-$1.conf"
    start_kismet "$1" "$WORK/ngv-more.pcap:name=fake-$1,realtime=false,type=pcapfile"
    LOGGING=--no-logging
    wait_kismet || kismet_alive "$1"
    for i in $(seq 1 40); do
        n=$(src "fake-$1" kismet.datasource.num_packets)
        [ "${n:-0}" -ge 23 ] 2>/dev/null && break
        sleep 0.5
    done
    sleep 3
    ngv_snapshot "$1"
    finish_case "$1"
    ngv_report "$1"
}

echo "== the NGV PPDUs replayed with itsg5_ngv_detect=false: not looked at, no record, no alert"
ngv_off_case ngvnodetect itsg5_ngv_detect=false
logged ngvnodetect "Frames with a bad FCS are not looked at for 802.11bd (NGV) PPDUs (itsg5_ngv_detect)"
check "Kismet says the frames with a bad FCS are not looked at" $?
ngv_has ngvnodetect 'raw == [] and not alerts'; check "no NGV activity record and no NGVACTIVITY alert" $?
python3 -c "$PYLOAD"'
sys.exit(0 if not devices else 1)
' "$WORK/sources-ngvnodetect.json" "$WORK/devices-ngvnodetect.json" ngvnodetect; check "... and no device from them" $?

echo "== the NGV PPDUs replayed with itsg5_ngv_alert=false: every count as before, no alert"
ngv_off_case ngvnoalert itsg5_ngv_alert=false
ngv_has ngvnoalert 'counts(5900000) == (20, 2, 1, 0, 17, 16, 15, 0) and counts(5910000) == (2, 0, 0, 0, 2, 2, 2, 0)'
check "the NGV activity records count what they did with the alert on" $?
ngv_has ngvnoalert 'not alerts'; check "no NGVACTIVITY alert" $?

echo "== the NGV PPDUs replayed with itsg5_log_data=false, logged to a kismetdb: every count as before, no ITSG5NGV row"
log_case ngvnolog itsg5_log_data=false
start_kismet ngvnolog "$WORK/ngv-more.pcap:name=fake-ngvnolog,realtime=false,type=pcapfile"
LOGGING=--no-logging
wait_kismet || kismet_alive ngvnolog
for i in $(seq 1 40); do
    n=$(src fake-ngvnolog kismet.datasource.num_packets)
    [ "${n:-0}" -ge 23 ] 2>/dev/null && break
    sleep 0.5
done
sleep 3
ngv_snapshot ngvnolog
finish_case ngvnolog
ngv_report ngvnolog
ngv_has ngvnolog 'counts(5900000) == (20, 2, 1, 0, 17, 16, 15, 0) and counts(5910000) == (2, 0, 0, 0, 2, 2, 2, 0)'
check "the NGV activity records count what they did with the data rows logged" $?
rows=$(db_count ngvnolog "SELECT COUNT(*) FROM data WHERE type = 'ITSG5NGV'")
echo "   kismetdb: $rows ITSG5NGV data rows"
[ "$rows" -eq 0 ]; check "no ITSG5NGV data row in the kismetdb (itsg5_log_data decides them too)" $?

echo "== the NGVACTIVITY alert held back by its rate limit: raised at a later match, not lost"
# One alert a second at most: the 5910 MHz record's first match comes in the same second as 5900 MHz's, and Kismet
# holds its alert back. The source is closed and opened again, which replays the pcap: the record has had matches
# already, and its alert is raised now.
printf 'alert=NGVACTIVITY,10/min,1/sec\n' > "$WORK/override-ngvrate.conf"
LOGGING="--no-logging --override $WORK/override-ngvrate.conf"
start_kismet ngvrate "$WORK/ngv.pcap:name=fake-ngvrate,realtime=false,type=pcapfile"
LOGGING=--no-logging
wait_kismet || kismet_alive ngvrate
for i in $(seq 1 40); do
    n=$(src fake-ngvrate kismet.datasource.num_packets)
    [ "${n:-0}" -ge 20 ] 2>/dev/null && break
    sleep 0.5
done
sleep 3
ngv_snapshot ngvrate
ngv_report ngvrate
ngv_has ngvrate 'len(alerts) == 1 and counts(5900000)[5] == 14 and counts(5910000)[5] == 2'
check "rate-limited: one NGVACTIVITY alert for the two frequencies at first" $?
uuid=$(src fake-ngvrate kismet.datasource.uuid)
c1=$(curl -s -o /dev/null -w '%{http_code}' -u "$USER_PASS" "$API/datasource/by-uuid/$uuid/close_source.cmd")
sleep 1
c2=$(curl -s -o /dev/null -w '%{http_code}' -u "$USER_PASS" "$API/datasource/by-uuid/$uuid/open_source.cmd")
echo "   source $uuid closed (HTTP $c1) and opened again (HTTP $c2)"
for i in $(seq 1 40); do
    api /phy/ITSG5/ngv_activity.json > "$WORK/ngv-ngvrate.json"
    ngv_has ngvrate 'counts(5910000)[5] == 4' && break
    sleep 0.5
done
sleep 2
ngv_snapshot ngvrate
finish_case ngvrate
ngv_report ngvrate
ngv_has ngvrate 'counts(5900000)[5] == 28 and counts(5910000)[5] == 4'
check "the pcap replayed again: 28 and 4 matches" $?
ngv_has ngvrate 'len(alerts) == 2 and sum("(5900 MHz)" in a for a in alerts) == 1 and sum("(5910 MHz)" in a for a in alerts) == 1'
check "the held-back alert raised at a later match: one for each frequency, two in all" $?

echo "== ITS-G5 frames in EPD framing: counted, and no sign of an NGV station by themselves"
# IEEE 802.11-2024 Annex E asks for EPD on every 5.9 GHz MSDU, and the receiver heard them in 802.11p-format PPDUs:
# a station whose EPD frames carry Duration/ID 0 is an 802.11p one, and one whose carry 2 an NGV one, as in LLC/SNAP.
# The rule is the group-addressed frames' alone: a third station sends 5 to the broadcast address with Duration/ID 0,
# then 5 to 02:e5:c5:00:0e:00 with 2, which neither make it NGV capable nor are counted by Duration/ID; and a fourth
# sends 5 with Duration/ID 2 in LLC/SNAP framing, of which none is an EPD frame
python3 - "$WORK/epd.pcap" "$HERE/tools" <<'EOF'
import struct, sys
sys.path.insert(0, sys.argv[2])
import fake_board as fb
out = [struct.pack("<IHHiIII", 0xA1B2C3D4, 2, 4, 0, 0, 65535, 127)]
seq = 0
for mac, sid, dur, to in ((b"\x02\xe5\xc5\x00\x0e\x00", 0xE5C50E00, 0, None), (b"\x02\xe5\xc5\x00\x0e\x02", 0xE5C50E02, 2, None),
                          (b"\x02\xe5\xc5\x00\x0e\x04", 0xE5C50E04, 0, None),
                          (b"\x02\xe5\xc5\x00\x0e\x04", 0xE5C50E04, 2, b"\x02\xe5\xc5\x00\x0e\x00"),
                          (b"\x02\xe5\xc5\x00\x0e\x06", 0xE5C50E06, 2, "llc")):
    frame = bytearray(fb.its_vehicle(mac, sid))
    assert frame[24:32] == bytes.fromhex("aaaa030000008947") and frame[4:10] == b"\xff" * 6
    if to != "llc":
        frame = frame[:24] + frame[30:]      # EPD: the EtherType right after the 24-octet header
    else:
        to = None                            # the fourth station, in LLC/SNAP framing as before
    struct.pack_into("<H", frame, 2, dur)
    if to is not None:
        frame[4:10] = to                     # address 1, the receiver: individually addressed
    for i in range(5):
        data = fb.its_record(180, seq, bytes(frame))
        out.append(struct.pack("<IIII", 1795200000 + seq, 0, len(data), len(data)) + data)
        seq += 1
open(sys.argv[1], "wb").write(b"".join(out))
EOF
start_kismet epd "$WORK/epd.pcap:name=fake-epd,realtime=false,type=pcapfile"
wait_kismet || kismet_alive epd
for i in $(seq 1 40); do
    n=$(src fake-epd kismet.datasource.num_packets)
    [ "${n:-0}" -ge 25 ] 2>/dev/null && break
    sleep 0.5
done
sleep 3
ngv_snapshot epd
finish_case epd
ngv_report epd
ngv_has epd "(lambda d: d.get('ngv_epd_packets') == 5 and d.get('ngv_dur0_packets') == 5 and d.get('ngv_capable') == 0)(dev.get('02:E5:C5:00:0E:00', {}))"
check "EPD frames with Duration/ID 0: counted (5 EPD, 5 Duration/ID 0), and the station not NGV capable" $?
ngv_has epd "(lambda d: d.get('ngv_epd_packets') == 5 and d.get('ngv_dur2_packets') == 5 and d.get('ngv_capable') == 1)(dev.get('02:E5:C5:00:0E:02', {}))"
check "EPD frames with Duration/ID 2: the station NGV capable by the Duration/ID rule" $?
ngv_has epd "(lambda d: (d.get('ngv_epd_packets'), d.get('ngv_dur0_packets'), d.get('ngv_dur2_packets'), d.get('ngv_dur_other_packets'), d.get('ngv_last_duration'), d.get('ngv_capable')) == (10, 5, 0, 0, 0, 0))(dev.get('02:E5:C5:00:0E:04', {}))"
check "Duration/ID 2 in individually-addressed frames: no sign, not counted (5 Duration/ID 0, the last 0), not NGV capable" $?
ngv_has epd "(lambda d: (d.get('ngv_epd_packets'), d.get('ngv_dur2_packets'), d.get('ngv_capable')) == (0, 5, 1))(dev.get('02:E5:C5:00:0E:06', {}))"
check "the station in LLC/SNAP framing: no EPD frame counted (and NGV capable by its Duration/ID 2)" $?

echo "== ITS-G5 and NGV PPDUs replayed out of order: the newest Duration/ID and NGV-SIG, the earliest NGV time"
# Packet threads can finish out of order, and each of these records is taken from the newest packet only (and
# the first NGV time from the oldest): here the pcap holds each station's newest frame first and its oldest last.
# Four stations, each sending (in the pcap's order) Duration/ID 777 at T + 50 s, then 2 at T + 1 s to T + 20 s, and 2
# at T; and on 5900 MHz NGV vector 9 at T2 + 50 s, then 20 others at T2 + 1 s to T2 + 20 s, and vector 0 at T2.
# And the fake board's signed-CAM station (fe:38:4c:e0:b8:90), its signer, signer ID and ITS-AID taken from the
# newest packet only: at T3 + 50 s its CAM with ITS-AID 37 and the signer a digest (the certificate's choice octet
# made 0x80, so that the 8 octets after it are the digest), then the CAM as it is (ITS-AID 36, a certificate) at
# T3 + 1 s to T3 + 20 s, and at T3. A fifth station (02:e5:c5:00:0f:04) sends Duration/ID 0 at T + 50 s, after 2 at
# T + 1 s to T + 20 s and at T: its last Duration/ID is 0, and it stays NGV capable. On 5890 MHz 21 more NGV PPDUs,
# in the pcap in the order they were heard, at T5 to T5 + 20 s: the record's last FCS-failed time is the newest's, not
# the first's. And a station (02:e5:c5:00:0f:10) sends the fake board's DENM, its cause 97 and sub-cause 3 at T4 + 50 s,
# then cause 94 with sub-cause k at T4 + k s (k 20 down to 0): its DENM's cause, sub-cause and time are the newest's.
python3 - "$WORK/ngv-order.pcap" "$HERE/tools" <<'EOF'
import struct, sys
sys.path.insert(0, sys.argv[2])
import fake_board as fb
out = [struct.pack("<IHHiIII", 0xA1B2C3D4, 2, 4, 0, 0, 65535, 127)]
seq = 0
for s in range(5):
    t, frame = 1795300000 + 100 * s, bytearray(fb.its_vehicle(bytes([2, 0xe5, 0xc5, 0, 0x0f, s]), 0xE5C50F00 + s))
    for ts, dur in [(t + 50, 777 if s < 4 else 0)] + [(t + k, 2) for k in range(1, 21)] + [(t, 2)]:
        struct.pack_into("<H", frame, 2, dur)
        rec = fb.its_record(180, seq, bytes(frame))
        out.append(struct.pack("<IIII", ts, 0, len(rec), len(rec)) + rec)
        seq += 1
others = [i for i in fb.NGV_5900 if i not in (0, 9)]
t = 1795301000
for ts, i in [(t + 50, 9)] + [(t + k, others[k % len(others)]) for k in range(1, 21)] + [(t, 0)]:
    h = fb.ngv_vector(i)
    f = bytearray(h.frame)
    f[8] ^= seq & 0xFF                       # past the 7 octets the signature looks at: no two the same
    h.frame = bytes(f)
    data, orig = fb.ngv_record(h, fb.NGV_ALL, seq, 5900)
    out.append(struct.pack("<IIII", ts, 0, len(data), orig) + data)
    seq += 1
cam = fb.ITS_CAM_SIGNED
i = cam.find(bytes.fromhex("400124"))      # HeaderInfo: generation time only, ITS-AID 36; then the certificate
assert cam.count(bytes.fromhex("400124")) == 1 and cam[i + 11:i + 14] == b"\x81\x01\x01"
newest = bytearray(cam)
newest[i + 2] = 37
newest[i + 11] = 0x80
assert newest[i + 12:i + 20].hex() == "01018003008056df"
t = 1795303000
for ts, frame in [(t + 50, bytes(newest))] + [(t + k, cam) for k in range(1, 21)] + [(t, cam)]:
    rec = fb.its_record(180, seq, frame)
    out.append(struct.pack("<IIII", ts, 0, len(rec), len(rec)) + rec)
    seq += 1
t = 1795305000
for k in range(21):
    h = fb.ngv_vector(others[k % len(others)])
    f = bytearray(h.frame)
    f[8] ^= seq & 0xFF
    h.frame = bytes(f)
    data, orig = fb.ngv_record(h, fb.NGV_ALL, seq, 5890)
    out.append(struct.pack("<IIII", t + k, 0, len(data), orig) + data)
    seq += 1
CAUSE = 1085                                # the DENM's cause code's bit offset (8 bits, then the sub-cause's 8)
def setbits(buf, pos, n, v):
    for i in range(n):
        m = 1 << (7 - (pos + i) % 8)
        buf[(pos + i) // 8] = buf[(pos + i) // 8] | m if (v >> (n - 1 - i)) & 1 else buf[(pos + i) // 8] & ~m
denm = bytearray(fb.ITS_DENM)
assert (bytes(denm[10:16]), bytes(denm[50:56]), struct.unpack_from(">I", denm, 94)[0]) == (bytes.fromhex("021a2b3c4d5e"),) * 2 + (1234567,)
assert sum(((denm[(CAUSE + i) // 8] >> (7 - (CAUSE + i) % 8)) & 1) << (15 - i) for i in range(16)) == 94 << 8
denm[10:16] = denm[50:56] = bytes([2, 0xe5, 0xc5, 0, 0x0f, 0x10])
struct.pack_into(">I", denm, 94, 0xE5C50F10)
t = 1795304000
for ts, cause, sub in [(t + 50, 97, 3)] + [(t + k, 94, k) for k in range(20, -1, -1)]:
    setbits(denm, CAUSE, 16, cause << 8 | sub)
    rec = fb.its_record(180, seq, bytes(denm))
    out.append(struct.pack("<IIII", ts, 0, len(rec), len(rec)) + rec)
    seq += 1
open(sys.argv[1], "wb").write(b"".join(out))
EOF
printf 'kismet_packet_threads=8\n' > "$WORK/override-ngvorder.conf"
LOGGING="--no-logging --override $WORK/override-ngvorder.conf"
start_kismet ngvorder "$WORK/ngv-order.pcap:name=fake-ngvorder,realtime=false,type=pcapfile"
LOGGING=--no-logging
wait_kismet || kismet_alive ngvorder
for i in $(seq 1 40); do
    n=$(src fake-ngvorder kismet.datasource.num_packets)
    [ "${n:-0}" -ge 196 ] 2>/dev/null && break
    sleep 0.5
done
sleep 3
ngv_snapshot ngvorder
finish_case ngvorder
ngv_report ngvorder
python3 -c "$NGVPY"'
for m, d in sorted(dev.items()):
    print("   %s: Duration/ID last %s, NGV first %s last %s" % (m, d.get("ngv_last_duration"), d.get("ngv_first_time"), d.get("ngv_last_time")))
' "$WORK/ngv-ngvorder.json" "$WORK/itsdev-ngvorder.json" "$WORK/alerts-ngvorder.json"
ngv_has ngvorder "all((lambda d, t: (d.get('ngv_dur2_packets'), d.get('ngv_dur_other_packets'), d.get('ngv_capable'), d.get('ngv_last_duration'), d.get('ngv_first_time'), d.get('ngv_last_time')) == (21, 1, 1, 777, t, t + 20))(dev.get('02:E5:C5:00:0F:%02X' % s, {}), 1795300000 + 100 * s) for s in range(4))"
check "each station's last Duration/ID is its newest frame's (777), its first NGV time its oldest frame's" $?
ngv_has ngvorder "(lambda r: (r.get('matches'), r.get('last_l_length'), r.get('last_mcs'), r.get('last_ltf'), r.get('first_time'), r.get('last_time')) == (22, 405, 15, '2x-rep', 1795301000, 1795301050))(ngv.get(5900000, {}))"
check "the last NGV-SIG is the newest PPDU's (vector 9: L 405, NGV-MCS 15, 2x-rep), the first time the oldest's" $?
ngv_has ngvorder "(lambda d: (d.get('signer'), d.get('signer_id'), d.get('its_aid'), d.get('last_message_time')) == ('digest', '01018003008056df', 37, 1795303050))(dev.get('FE:38:4C:E0:B8:90', {}))"
check "the signed-CAM station's signer, signer ID and ITS-AID are its newest packet's (a digest, ITS-AID 37)" $?
ngv_has ngvorder "(lambda d: (d.get('ngv_dur2_packets'), d.get('ngv_dur0_packets'), d.get('ngv_capable'), d.get('ngv_last_duration'), d.get('ngv_first_time'), d.get('ngv_last_time')) == (21, 1, 1, 0, 1795300400, 1795300420))(dev.get('02:E5:C5:00:0F:04', {}))"
check "a station whose newest frame has Duration/ID 0 after 2: its last Duration/ID 0, NGV capable still" $?
ngv_has ngvorder "(lambda r: (r.get('fcs_failed'), r.get('last_fcs_failed_time')) == (21, 1795305020))(ngv.get(5890000, {}))"
check "5890 MHz, 21 NGV PPDUs heard in order: the last FCS-failed time is the newest's" $?
ngv_has ngvorder "(lambda d: (d.get('denm_time'), d.get('denm_cause'), d.get('denm_sub_cause'), d.get('denm_cause_name'), d.get('denm_packets')) == (1795304050, 97, 3, 'collisionRisk', 22))(dev.get('02:E5:C5:00:0F:10', {}))"
check "a station's DENM cause, sub-cause and time are its newest DENM's (97 collisionRisk, 3), older ones done later" $?

echo "== NGV PPDUs the board cut short (a reception that ended early): matched by the frame's original length"
# The 16 test vectors, of which the MAC wrote 20 octets (even ones) or 7 (odd ones): each record holds that many,
# with Flags 0x40 (no FCS at the end) and the PPDU's whole length, its L-SIG LENGTH, as the record's orig_len
python3 - "$WORK/ngv-cut.pcap" "$HERE/tools" <<'EOF'
import struct, sys
sys.path.insert(0, sys.argv[2])
import fake_board as fb
out = [struct.pack("<IHHiIII", 0xA1B2C3D4, 2, 4, 0, 0, 65535, 127)]
for i, (length, _, mhz) in enumerate(fb.NGV_VECTORS):
    h = fb.ngv_vector(i)
    h.dump_len = 20 if i % 2 == 0 else 7
    data, orig = fb.ngv_record(h, fb.NGV_ALL, i + 1, mhz)
    assert len(data) == fb.NGV_RT_LEN + h.dump_len and orig == fb.NGV_RT_LEN + length and data[8] == 0x40
    out.append(struct.pack("<IIII", 1795302000 + i, 0, len(data), orig) + data)
open(sys.argv[1], "wb").write(b"".join(out))
EOF
start_kismet ngvcut "$WORK/ngv-cut.pcap:name=fake-ngvcut,realtime=false,type=pcapfile"
wait_kismet || kismet_alive ngvcut
for i in $(seq 1 40); do
    n=$(src fake-ngvcut kismet.datasource.num_packets)
    [ "${n:-0}" -ge 16 ] 2>/dev/null && break
    sleep 0.5
done
sleep 3
ngv_snapshot ngvcut
finish_case ngvcut
ngv_report ngvcut
ngv_has ngvcut 'counts(5900000) == (14, 0, 0, 0, 14, 14, 14, 0) and counts(5910000) == (2, 0, 0, 0, 2, 2, 2, 0)'
check "every one an NGV PPDU, strict, by its original length: 14 on 5900 MHz, 2 on 5910 MHz" $?
ngv_has ngvcut 'ngv.get(5900000, {}).get("cut_matches") == 14 and ngv.get(5910000, {}).get("cut_matches") == 2'
check "... and counted as matches in frames cut short" $?
ngv_has ngvcut "(lambda r: (r.get('last_l_length'), r.get('last_bw'), r.get('last_mcs'), r.get('last_ltf'), r.get('last_midamble')) in $NGV_SIGS)(ngv.get(5900000, {}))"
check "the last NGV-SIG is one of the test vectors', with its own LENGTH" $?

echo "== this machine's clock set while a board captures: +8 s, then -3600 s (on a clock of Kismet's own)"
# The board keeps the time START gave it by its own clock (the fake board's --firmware-clock, as the firmware
# does), and the helper moves its packets by any step of this machine's clock since START. The step is made on a
# clock that Kismet and its helper alone see, CLOCK_REALTIME through an LD_PRELOAD shim that adds the seconds in
# a shared 8-byte file to it, so that the machine's own clock is never touched. +8 s, not more: the capture
# framework ends a source that has heard no PING for 15 s by the wall clock, and Kismet PINGs every 5 s.
if ! command -v cc > /dev/null 2>&1; then
    echo "   SKIP: no C compiler to build the clock shim with"
else
    cat > "$WORK/clockstep.c" <<'EOF'
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
static volatile int64_t *step_map;
static volatile int mapped;
static int64_t step_s(void) {
    if (!mapped) {
        const char *f = getenv("CLOCKSTEP_MAP");
        int fd = f ? open(f, O_RDONLY) : -1;
        if (fd >= 0) {
            void *p = mmap(NULL, 8, PROT_READ, MAP_SHARED, fd, 0);
            close(fd);
            if (p != MAP_FAILED)
                step_map = (volatile int64_t *) p;
        }
        mapped = 1;
    }
    return step_map ? *step_map : 0;
}
int clock_gettime(clockid_t id, struct timespec *ts) {
    int r = (int) syscall(SYS_clock_gettime, id, ts);
    if (r == 0 && (id == CLOCK_REALTIME || id == CLOCK_REALTIME_COARSE))
        ts->tv_sec += step_s();
    return r;
}
int gettimeofday(struct timeval *restrict tv, void *restrict tz) {
    struct timespec ts;
    int r = clock_gettime(CLOCK_REALTIME, &ts);
    (void) tz;
    tv->tv_sec = ts.tv_sec;
    tv->tv_usec = ts.tv_nsec / 1000;
    return r;
}
time_t time(time_t *t) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    if (t)
        *t = ts.tv_sec;
    return ts.tv_sec;
}
EOF
    cc -shared -fPIC -O1 -o "$WORK/clockstep.so" "$WORK/clockstep.c" > "$WORK/clockstep-cc.log" 2>&1
    setstep() {  # setstep SECONDS: written in place, so every process that maps the file sees it at once
        python3 -c 'import struct, sys; f = open(sys.argv[1], "r+b"); f.write(struct.pack("<q", int(sys.argv[2])))' \
            "$WORK/stepmap" "$1"
    }
    python3 -c 'import sys; open(sys.argv[1], "wb").write(bytes(8))' "$WORK/stepmap"
    log_case clockstep
    python3 "$HERE/tools/fake_board.py" "$PORT" ITS --firmware-clock > "$WORK/fake-clockstep.log" 2>&1 &
    FPID=$!
    sleep 1
    TTY=$(tty_name)
    export CLOCKSTEP_MAP="$WORK/stepmap" LD_PRELOAD="$WORK/clockstep.so"
    start_kismet clockstep "esp32c5its-$TTY:name=fake-clk,type=esp32c5"
    unset CLOCKSTEP_MAP LD_PRELOAD
    LOGGING=--no-logging
    for i in $(seq 1 60); do logged clockstep "fake-clk capturing (its)" && break; sleep 0.5; done
    sleep 4
    R1=$(python3 -c 'import time; print("%.3f" % time.time())')
    setstep 8
    sleep 5
    R2=$(python3 -c 'import time; print("%.3f" % time.time())')
    setstep -3592
    sleep 5
    R3=$(python3 -c 'import time; print("%.3f" % time.time())')
    hp=$(pgrep -f kismet_cap_esp32c5 | head -1)
    shim=$(grep -c clockstep "/proc/${hp:-0}/maps" 2>/dev/null)
    echo "   steps at $R1 (+8 s) and $R2 (-3600 s more); the helper ${hp:-(none)} has the shim mapped: ${shim:-0}"
    finish_case clockstep
    grep -o "fake-clk: this machine's clock was set [-+0-9.]* s" "$WORK/kismet-clockstep.log" | sort -u | sed 's/^/   /'
    python3 - "$WORK/kismet-clockstep.log" <<'EOF'
import re, sys
said = [float(m) for m in re.findall(r"fake-clk: this machine's clock was set ([-+0-9.]+) s; the board's packet times follow it",
                                      open(sys.argv[1], errors="replace").read())]
# each message once in Kismet's log, whatever it logs twice
said = sorted(set(said))
sys.exit(0 if len(said) == 2 and abs(said[0] + 3600) <= 0.05 and abs(said[1] - 8) <= 0.05 else 1)
EOF
    check "each step said once, +8 s and -3600 s, give or take 0.05 s" $?
    n=$(grep -c "START answered" "$WORK/fake-clockstep.log")
    [ "$n" -eq 1 ]; check "one START for it all ($n): the helper moves the packets, it does not start again" $?
    python3 - "$WORK/db-clockstep" "$R1" "$R2" "$R3" <<'EOF'
import glob, sqlite3, sys
paths = sorted(glob.glob(sys.argv[1] + "-*.kismet"))
r1, r2, r3 = (float(x) for x in sys.argv[2:5])
rows = sqlite3.connect(paths[-1]).execute("SELECT ts_sec + ts_usec / 1e6 FROM packets").fetchall() if paths else []
# before the first step on the machine's time; between the steps 8 s ahead of it; after the second 3592 s behind
# it; each within 1 s, and nothing in between (an unmoved packet after a step)
phases = {"before": (r1 - 120, r1 + 1), "+8 s": (r1 + 7, r2 + 9), "-3592 s": (r2 - 3593, r3 - 3591)}
got = dict.fromkeys(phases, 0)
off = []
for (t,) in rows:
    where = [p for p, (lo, hi) in phases.items() if lo <= t <= hi]
    if where:
        got[where[0]] += 1
    else:
        off.append(t)
print("   kismetdb: %d packets: %s; %d outside, e.g. %s" % (len(rows), got, len(off), off[:3]))
sys.exit(0 if rows and all(got.values()) and not off else 1)
EOF
    check "kismetdb's packet times follow each step, within 1 s of the clock as it was set" $?
fi
echo "== remote capture: kismet_cap_esp32c5 --connect over the websocket, with retry, started with SIGHUP ignored (nohup)"
python3 "$HERE/tools/fake_board.py" "$PORT" WIFI > "$WORK/fake-remote.log" 2>&1 &
FPID=$!
sleep 1
TTY=$(tty_name)
start_kismet remote
wait_kismet || kismet_alive remote
# Every remote helper goes through the relay, which logs each request's head
start_relay
echo "   $HELPER --connect 127.0.0.1:$RELAY (the relay to 2501) --source esp32c5-$TTY:name=fake-remote,channel=6,channel_hop=false"
T0=$(date +%s%N)
# The login from the environment (login_from_env), which the process list does not show
(trap '' HUP; KISMET_CAP_USER=${USER_PASS%%:*} KISMET_CAP_PASSWORD=${USER_PASS#*:} exec "$HELPER" \
    --connect "127.0.0.1:$RELAY" --source "esp32c5-$TTY:name=fake-remote,channel=6,channel_hop=false") \
    > "$WORK/helper-remote.log" 2>&1 &
HPID=$!
first=
for i in $(seq 1 50); do
    if [ "$(src fake-remote kismet.datasource.num_packets)" -gt 0 ] 2>/dev/null; then first=$(ms_since "$T0"); break; fi
    sleep 0.2
done
echo "   first packet in Kismet ${first:-never} ms after the helper started"
# Before add-to-kismet.sh's fix libwebsockets sent what was queued only when Kismet's PING woke it,
# every 5 seconds: the first packet came after 5 s, and the others in bursts
[ -n "$first" ] && [ "$first" -lt 3000 ]; check "the first packet reaches Kismet within 3 s" $?
# Before add-to-kismet.sh's fix the login went in the request line's query, which a reverse
# proxy's access log keeps, and this one, with '&' in it, could not log in at all
echo "   $(grep -m1 "^GET " "$WORK/requests.log")"
grep "^GET " "$WORK/requests.log" > "$WORK/request-lines.txt"
[ -s "$WORK/request-lines.txt" ] && ! grep -q "[?]" "$WORK/request-lines.txt" && \
    ! grep -qiF "pass" "$WORK/request-lines.txt"
check "the request line holds no login: no query at all" $?
[ "$(basic_login "$WORK/requests.log")" = "$USER_PASS" ]
check "the login is in an Authorization header, Basic, exactly user:password with its '&', space and %41" $?
# Before add-to-kismet.sh's fix the Host header had no port, "Host: 127.0.0.1"; Kismet, which
# took the upgrade above, reads neither header
sed -n '/^== connection 1$/,/^== connection 2$/p' "$WORK/requests.log" > "$WORK/request-1.txt"
grep -i "^host: \|^origin: " "$WORK/request-1.txt" | sed 's/^/   /'
grep -qx "Host: 127.0.0.1:$RELAY" "$WORK/request-1.txt" && grep -qx "Origin: http://127.0.0.1:$RELAY" "$WORK/request-1.txt"
check "the Host and Origin headers name the port too, which is not ws://'s 80" $?
grew=0 before=$(src fake-remote kismet.datasource.num_packets)
for i in 1 2 3 4 5; do
    sleep 1
    now=$(src fake-remote kismet.datasource.num_packets)
    [ "$now" -gt "$before" ] 2>/dev/null && grew=$((grew + 1))
    before=$now
done
echo "   packets arrived in $grew of 5 seconds"
[ "$grew" -eq 5 ]; check "... and more every second, not in bursts" $?
! grep -q "\] N: " "$WORK/helper-remote.log"; check "no libwebsockets notices on the helper's stderr" $?
# A channel set the helper takes: the framework used to print an empty "INFO: " line for each
code=$(curl -s -o /dev/null -w '%{http_code}' -u "$USER_PASS" --data-urlencode 'json={"channel": "6"}' \
    "$API/datasource/by-uuid/$(src fake-remote kismet.datasource.uuid)/set_channel.cmd")
sleep 1
echo "   set_channel 6: HTTP $code"
[ "$code" = 200 ] && ! grep -qx "INFO: " "$WORK/helper-remote.log"
check "a channel set is taken, and leaves no empty \"INFO: \" line on the helper's stderr" $?

CPID=$(children_of "$HPID")
echo "   helper $HPID, capture process ${CPID:-none}; flock on the port held by: $(lock_holders "$PORT")"
# SigCgt, the signals a handler catches: SIGTERM is bit 14. On a pseudo-terminal the exclusive mode
# it ends is not used, so only this shows that the handler is there
caught=$(sed -n 's/^SigCgt:[[:space:]]*//p' "/proc/${CPID:-0}/status" 2>/dev/null)
[ -n "$caught" ] && [ $(( 0x$caught >> 14 & 1 )) -eq 1 ]
check "the capture process catches SIGTERM, to end the port's exclusive mode before it ends" $?
kill -HUP "$HPID" $CPID
sleep 2
before=$(src fake-remote kismet.datasource.num_packets)
sleep 1
[ -n "$CPID" ] && alive "$HPID" $CPID && [ "$(src fake-remote kismet.datasource.num_packets)" -gt "$before" ] 2>/dev/null
check "SIGHUP, which it was started ignoring, leaves the helper and its capture process capturing" $?

# The same board and radio have the same uuid, and Kismet would close the running source for the
# newcomer: a remote helper does not offer a port that another process holds
timeout 20 env "KISMET_CAP_USER=${USER_PASS%%:*}" "KISMET_CAP_PASSWORD=${USER_PASS#*:}" "$HELPER" \
    --connect "127.0.0.1:$RELAY" --disable-retry --source "esp32c5-$TTY:name=fake-remote2" \
    > "$WORK/helper-remote2.log" 2>&1
grep -qF "fake-remote2: /dev/$TTY is already in use by another capture; not offering it to Kismet" \
    "$WORK/helper-remote2.log"; check "a second remote helper on the same board is refused before it connects" $?
before=$(src fake-remote kismet.datasource.num_packets)
sleep 1
! logged remote "matches existing source" && [ "$(src fake-remote kismet.datasource.num_packets)" -gt "$before" ] 2>/dev/null
check "... and the first goes on capturing" $?

api "/datasource/by-uuid/$(src fake-remote kismet.datasource.uuid)/close_source.cmd" > /dev/null
sleep 2
[ -n "$CPID" ] && ! alive $CPID && [ -z "$(lock_holders "$PORT")" ]
check "close_source.cmd: the capture process ends, and the port is free" $?
for i in $(seq 1 30); do
    [ "$(src fake-remote kismet.datasource.running)" = 1 ] && [ -n "$(children_of "$HPID")" ] && break
    sleep 0.5
done
CPID=$(children_of "$HPID")
echo "   capture process now ${CPID:-none}"
[ "$(src fake-remote kismet.datasource.running)" = 1 ] && [ -n "$CPID" ]
check "... and the helper connects again 5 s later, and captures" $?

kill -TERM "$HPID"
sleep 1
[ -n "$CPID" ] && ! alive "$HPID" && ! alive $CPID && [ -z "$(lock_holders "$PORT")" ]
check "kill -TERM of the helper ends its capture process with it, and frees the port within 1 s" $?
for p in $HPID $CPID; do alive "$p" && kill "$p"; done
wait "$HPID" 2>/dev/null
HPID= CPID=

echo "== remote capture with an API key (KISMET_CAP_APIKEY)"
KEY=$(curl -s -u "$USER_PASS" --data-urlencode 'json={"name": "e2e", "role": "datasource", "duration": 0}' \
    "$API/auth/apikey/generate.cmd")
# Only its length: the output ends up in saved test logs
if [ -n "$KEY" ]; then echo "   a datasource key from Kismet (${#KEY} characters)"; else echo "   no datasource key from Kismet"; fi
heads=$(grep -c "^== connection" "$WORK/requests.log")
(KISMET_CAP_APIKEY=$KEY exec "$HELPER" --connect "127.0.0.1:$RELAY" \
    --source "esp32c5-$TTY:name=fake-remotekey,uuid=E2E0E2E0-0000-0000-0000-00000000000A") \
    > "$WORK/helper-remotekey.log" 2>&1 &
HPID=$!
for i in $(seq 1 50); do
    [ "$(src fake-remotekey kismet.datasource.num_packets)" -gt 0 ] 2>/dev/null && break
    sleep 0.2
done
[ "$(src fake-remotekey kismet.datasource.num_packets)" -gt 0 ] 2>/dev/null; check "the helper logs in with it, and captures" $?
sed -n "/^== connection $((heads + 1))\$/,\$p" "$WORK/requests.log" > "$WORK/requests-key.txt"
echo "   $(grep -m1 "^GET " "$WORK/requests-key.txt")"
[ -n "$KEY" ] && grep -q "^GET " "$WORK/requests-key.txt" && ! grep "^GET " "$WORK/requests-key.txt" | grep -q "[?]"
check "the request line holds no key" $?
grep -qix "cookie: KISMET=$KEY" "$WORK/requests-key.txt"; check "the key is in Kismet's session cookie, KISMET" $?
CPID=$(children_of "$HPID")
kill -TERM "$HPID"
sleep 1
for p in $HPID $CPID; do alive "$p" && kill "$p"; done
wait "$HPID" 2>/dev/null
HPID= CPID=

echo "== remote capture with a login, and then an API key, too long for the request's headers"
too_long() {  # too_long NAME WHAT-IT-SAYS LOGIN-VARIABLE...
    name=$1 said=$2
    shift 2
    heads=$(grep -c "^== connection" "$WORK/requests.log")
    timeout 20 env "$@" "$HELPER" --connect "127.0.0.1:$RELAY" --disable-retry \
        --source "esp32c5-$TTY:name=fake-long" > "$WORK/helper-long-$name.log" 2>&1
    status=$?
    grep "FATAL" "$WORK/helper-long-$name.log" | sed 's/^/   helper: /'
    grep -qF "$said" "$WORK/helper-long-$name.log"
    check "a $name of 5000 characters is refused with a reason that names it, rather than sent cut short" $?
    [ "$status" -ne 124 ] && [ "$(grep -c "^== connection" "$WORK/requests.log")" = "$heads" ]
    check "... nothing is sent, and the helper ends (--disable-retry; exit status $status) rather than wait" $?
}
long=$(printf '%5000s' | tr ' ' x)
too_long password "FATAL: The login does not fit in the websocket request's headers" \
    "KISMET_CAP_USER=${USER_PASS%%:*}" "KISMET_CAP_PASSWORD=$long"
too_long key "FATAL: The API key does not fit in the websocket request's headers" "KISMET_CAP_APIKEY=$long"

# A CA, and a certificate for localhost and 127.0.0.1 that it signed, for the TLS cases: what a TLS
# reverse proxy in front of Kismet with a private CA would have
TLS=
if command -v openssl > /dev/null 2>&1; then
    mkdir -p "$WORK/tls"
    printf 'subjectAltName=DNS:localhost,IP:127.0.0.1\n' > "$WORK/tls/ext.cnf"
    openssl req -x509 -newkey rsa:2048 -nodes -days 2 -subj "/CN=kismet_e2e test CA" \
            -keyout "$WORK/tls/ca.key" -out "$WORK/tls/ca.crt" > "$WORK/tls/openssl.log" 2>&1 &&
        openssl req -newkey rsa:2048 -nodes -subj "/CN=localhost" -keyout "$WORK/tls/server.key" \
            -out "$WORK/tls/server.csr" >> "$WORK/tls/openssl.log" 2>&1 &&
        openssl x509 -req -in "$WORK/tls/server.csr" -CA "$WORK/tls/ca.crt" -CAkey "$WORK/tls/ca.key" \
            -CAcreateserial -days 2 -extfile "$WORK/tls/ext.cnf" -out "$WORK/tls/server.crt" \
            >> "$WORK/tls/openssl.log" 2>&1 &&
        TLS=1
fi

echo "== remote capture answered with a redirect: not followed, and where it points not connected to"
# A server that answers the websocket with the status and Location in $WORK/redirect.answer, plain
# and (with a certificate) over TLS, and two listeners where the redirects point, which log every
# connection and every byte it is sent: another host, 127.0.0.2, and another port of 127.0.0.1.
# libwebsockets follows a redirect with the same headers: before add-to-kismet.sh's fix the other
# host got the login. As the fix first was, libwebsockets still connected there, and over TLS made
# the handshake, and only the request was refused; and a redirect from ws:// to https:// failed
# with "SSL_new failed", and nothing that said why.
python3 -c '
import socket, ssl, sys, threading
log, portfile, answer = sys.argv[1], sys.argv[2], sys.argv[3]
lock = threading.Lock()
def note(text):
    with lock:
        with open(log, "ab") as f:
            f.write(text)
def listen(host):
    s = socket.socket()
    s.bind((host, 0))
    s.listen(8)
    return s
def sent(c, where):  # all a listener where a redirect points is sent, until it closes or 3 s pass
    data = b""
    c.settimeout(3)
    try:
        while True:
            more = c.recv(65536)
            if not more:
                break
            data += more
    except OSError:
        pass
    note(b"== a connection to %s, %d bytes\n" % (where, len(data)) + data + b"\n")
    c.close()
def redirect(c, tls):  # {uri} in the Location is the URI of the request, query and all
    try:
        if tls:
            c = tls.wrap_socket(c, server_side=True)
        head = b""
        while b"\r\n\r\n" not in head:
            more = c.recv(65536)
            if not more:
                break
            head += more
        request = head.split(b"\r\n")[0]
        status, location = open(answer, "rb").read().split(b"\n")[:2]
        location = location.replace(b"{uri}", (request.split(b" ") + [b"", b""])[1])
        note(b"== a request to the redirecting server%s: %s\n" % (b" (TLS)" if tls else b"", request))
        c.sendall(b"HTTP/1.1 %s\r\n%sContent-Length: 0\r\n\r\n"
                  % (status, b"Location: %s\r\n" % location if location else b""))
    except OSError as e:
        note(b"== the redirecting server: %s\n" % repr(e).encode())
    c.close()
def accept(server, handle, *args):
    while True:
        threading.Thread(target=handle, args=(server.accept()[0],) + args, daemon=True).start()
tls = None
if len(sys.argv) > 5:
    tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    tls.load_cert_chain(sys.argv[4], sys.argv[5])
plain, secure = listen("127.0.0.1"), listen("127.0.0.1")
other_host, other_port = listen("127.0.0.2"), listen("127.0.0.1")
threading.Thread(target=accept, args=(other_host, sent, b"the other host"), daemon=True).start()
threading.Thread(target=accept, args=(other_port, sent, b"another port"), daemon=True).start()
threading.Thread(target=accept, args=(secure, redirect, tls), daemon=True).start()
open(portfile, "w").write("%d %d %d %d\n" % tuple(s.getsockname()[1] for s in (plain, secure, other_host, other_port)))
accept(plain, redirect, None)
' "$WORK/redirected.log" "$WORK/redirect.ports" "$WORK/redirect.answer" \
    ${TLS:+"$WORK/tls/server.crt" "$WORK/tls/server.key"} > "$WORK/redirect-server.log" 2>&1 &
XPID=$!
for i in $(seq 1 50); do [ -s "$WORK/redirect.ports" ] && break; sleep 0.1; done
read -r REDIRECT REDIRECT_TLS OTHER_HOST OTHER_PORT < "$WORK/redirect.ports"

# redirect_case ID NAME STATUS LOCATION HELPER-OPTION...   (LOCATION "" for none). The helper must say
# the redirect points to SHOWN when that is set, else to LOCATION; its login is LOGIN_USER and
# LOGIN_PASSWORD when they are set, else the web login.
redirect_case() {
    id=$1 name=$2 status=$3 location=$4
    shift 4
    shown=${SHOWN-$location}
    printf '%s\n%s\n' "$status" "$location" > "$WORK/redirect.answer"
    : > "$WORK/redirected.log"
    # cat -v: what a server could send a terminal is shown, not sent to this one
    echo "   $name: HTTP/1.1 $status${location:+, Location: $location}" | cat -v
    timeout 20 env "KISMET_CAP_USER=${LOGIN_USER:-${USER_PASS%%:*}}" \
        "KISMET_CAP_PASSWORD=${LOGIN_PASSWORD:-${USER_PASS#*:}}" "$HELPER" "$@" \
        --disable-retry --source "esp32c5-$TTY:name=fake-redirect" > "$WORK/helper-redirect-$id.log" 2>&1
    rc=$?
    sleep 1
    grep "FATAL\|\] E: " "$WORK/helper-redirect-$id.log" | cat -v | sed 's/^/   helper: /'
    sed -n 's/^== /   /p' "$WORK/redirected.log"
    grep -qxF "FATAL: The websocket was answered with a redirect (HTTP ${status%% *}${shown:+ to $shown}), which is not followed: Kismet never redirects it, and the login would go along to wherever it points; check --connect, --endpoint and --ssl" \
        "$WORK/helper-redirect-$id.log"
    check "$name: not followed, and the helper says so, with the status and where it points" $?
    # Only connections that made a request count: Kismet's capture framework (2026-10-R1 and later)
    # first connects to find which of the host's addresses answers, and closes that connection
    # without sending anything (an empty request line here, or an EOF in the TLS handshake)
    [ "$(grep -c "^== a request to the redirecting server[^:]*: [^ ]" "$WORK/redirected.log")" = 1 ] &&
        ! grep -q "^== a connection to " "$WORK/redirected.log"
    check "$name: nothing connects to where it points, the login least of all, and no second request is made" $?
    [ "$rc" -ne 124 ]; check "$name: the helper ends (--disable-retry; exit status $rc) rather than wait" $?
}
redirect_case host "to another host" "302 Found" "http://127.0.0.2:$OTHER_HOST/elsewhere" \
    --connect "127.0.0.1:$REDIRECT"
redirect_case port "to another port" "307 Temporary Redirect" "http://127.0.0.1:$OTHER_PORT/elsewhere" \
    --connect "127.0.0.1:$REDIRECT"
redirect_case https "to https://" "302 Found" "https://127.0.0.2:$OTHER_HOST/elsewhere" \
    --connect "127.0.0.1:$REDIRECT"
redirect_case path "to a path on the same server" "301 Moved Permanently" "/elsewhere" \
    --connect "127.0.0.1:$REDIRECT"
redirect_case none "with no Location" "300 Multiple Choices" "" --connect "127.0.0.1:$REDIRECT"
# A server that sends every request elsewhere (nginx: return 301 https://$host$request_uri) gives the
# request's own query back in the Location, and a user name with ':' puts the login in that query:
# the helper says where the redirect points only up to its query
SHOWN="https://127.0.0.2:$OTHER_HOST/datasource/remote/remotesource.ws?..."
LOGIN_USER=e2e:colon LOGIN_PASSWORD=e2e-redirect-pass
redirect_case query "echoing the request's query, which holds the login" "301 Moved Permanently" \
    "https://127.0.0.2:$OTHER_HOST{uri}" --connect "127.0.0.1:$REDIRECT"
grep -q "^== a request to the redirecting server: GET [^ ]*&password=e2e-redirect-pass " "$WORK/redirected.log" &&
    ! grep -qF "e2e-redirect-pass" "$WORK/helper-redirect-query.log"
check "echoing the request's query: the Location held the password, and the helper does not print it" $?
unset LOGIN_USER LOGIN_PASSWORD
# Control bytes, which a terminal could take for part of a control sequence: ESC [2J (clear the
# screen), and U+009B (CSI) in UTF-8, which some terminals take as ESC [, and a space
SHOWN="http://127.0.0.2:$OTHER_HOST/%1B[2J%C2%9Bx%20y"
redirect_case control "with control bytes in the Location" "302 Found" \
    "http://127.0.0.2:$OTHER_HOST/$(printf '\033[2J\302\233x y')" --connect "127.0.0.1:$REDIRECT"
! LC_ALL=C grep -q "$(printf '[\033\233]')" "$WORK/helper-redirect-control.log"
check "with control bytes in the Location: the helper writes none of them, percent-encoded instead" $?
unset SHOWN
if [ -n "$TLS" ]; then
    # 127.0.0.1, which the certificate names too: lws checks it against the Host header's value up to
    # its ':', which leaves the address
    redirect_case tls "over TLS, to https:// on another host" "308 Permanent Redirect" \
        "https://127.0.0.2:$OTHER_HOST/elsewhere" \
        --connect "127.0.0.1:$REDIRECT_TLS" --ssl --ssl-certificate "$WORK/tls/ca.crt"
else
    echo "   SKIP: a redirect over TLS (no openssl to make a certificate with)"
fi
kill "$XPID" 2>/dev/null; wait "$XPID" 2>/dev/null; XPID=

echo "== remote capture over TLS, with --ssl-certificate and no --ssl"
if [ -z "$TLS" ]; then
    echo "   SKIP: no openssl to make a certificate with"
else
    # A TLS relay in front of Kismet, as a TLS reverse proxy with a private CA would be. The
    # framework takes --ssl-certificate as the CA to check the server with, but speaks TLS only with
    # --ssl: it spoke plain ws:// to the TLS port and said no more than "Datasource could not connect
    # websocket client". kismet_cap_esp32c5 adds --ssl for a certificate now.
    relay "$WORK/requests-tls.log" "$WORK/tls-relay.port" "$WORK/tls/server.crt" "$WORK/tls/server.key"
    TPID=$RELAY_PID
    TLS_RELAY=$(cat "$WORK/tls-relay.port")
    echo "   $HELPER --connect localhost:$TLS_RELAY --ssl-certificate ca.crt --source esp32c5-$TTY:name=fake-tls,..."
    (KISMET_CAP_USER=${USER_PASS%%:*} KISMET_CAP_PASSWORD=${USER_PASS#*:} exec "$HELPER" \
        --connect "localhost:$TLS_RELAY" --ssl-certificate "$WORK/tls/ca.crt" \
        --source "esp32c5-$TTY:name=fake-tls,uuid=E2E0E2E0-0000-0000-0000-00000000000B") \
        > "$WORK/helper-tls.log" 2>&1 &
    HPID=$!
    for i in $(seq 1 50); do
        [ "$(src fake-tls kismet.datasource.num_packets)" -gt 0 ] 2>/dev/null && break
        sleep 0.2
    done
    [ "$(src fake-tls kismet.datasource.num_packets)" -gt 0 ] 2>/dev/null
    check "the helper speaks TLS, checks the relay's certificate against that CA, and captures" $?
    sed -n '1,/^== connection 2/p' "$WORK/requests-tls.log" > "$WORK/request-tls-1.txt"
    grep "^== \|^GET \|^Host: \|^Origin: " "$WORK/request-tls-1.txt" | sed 's/^/   /'
    grep -q "^== connection 1 (TLS, server name 'localhost')$" "$WORK/request-tls-1.txt"
    check "TLS's server name is the bare host, localhost" $?
    # Origin's scheme is libwebsockets' own choice: https:// over TLS from 4.3 on, http:// before
    grep -qx "Host: localhost:$TLS_RELAY" "$WORK/request-tls-1.txt" &&
        grep -qxE "Origin: https?://localhost:$TLS_RELAY" "$WORK/request-tls-1.txt"
    check "the Host and Origin headers name the port, which is not wss://'s 443" $?
    [ "$(basic_login "$WORK/request-tls-1.txt")" = "$USER_PASS" ]
    check "the login goes in the Basic header over TLS as well" $?
    CPID=$(children_of "$HPID")
    kill -TERM "$HPID"
    sleep 1
    for p in $HPID $CPID; do alive "$p" && kill "$p"; done
    wait "$HPID" 2>/dev/null
    HPID= CPID=
    kill "$TPID" 2>/dev/null; wait "$TPID" 2>/dev/null; TPID=
fi

echo "== libwebsockets' queue, on a machine with many routes"
# libwebsockets reports each of the machine's routes to its own listeners as a connection starts,
# and its queue used to drop those past 40, with a warning each, on every connection. Not every
# machine has that many, so a helper connects in a network namespace of its own that has 200, to a
# server there that takes the connection and never answers, and is stopped after 3 s.
cat > "$WORK/routes.sh" <<'EOF'
# in the namespace: HELPER SOURCE LOG
ip link set lo up || exit 2
i=0
while [ $i -lt 200 ]; do echo "route add 10.$i.0.0/16 dev lo"; i=$((i + 1)); done | ip -batch - || exit 2
echo "   routes in the namespace: $(ip route show table all | wc -l) IPv4, $(ip -6 route show table all | wc -l) IPv6"
python3 -c 'import socket, time; s = socket.socket(); s.bind(("127.0.0.1", 2501)); s.listen(8); time.sleep(10)' &
sleep 0.5
KISMET_CAP_APIKEY=0123456789abcdef0123456789abcdef timeout 3 "$1" --connect 127.0.0.1:2501 --disable-retry \
    --source "$2" > "$3" 2>&1
echo "   the helper's exit status: $? (124: still waiting for an answer when it was stopped)"
kill $!
exit 0
EOF
if [ "$(id -u)" = 0 ]; then ns="unshare -n"; else ns="unshare -rn"; fi
if $ns sh "$WORK/routes.sh" "$HELPER" "esp32c5-$TTY:name=fake-routes" "$WORK/helper-routes.log" \
        > "$WORK/routes.out" 2>&1; then
    cat "$WORK/routes.out"
    n=$(grep -c "rejecting message on queue depth" "$WORK/helper-routes.log")
    echo "   'rejecting message on queue depth' said $n time(s)"
    grep -q "status: 124 " "$WORK/routes.out" && [ "$n" -eq 0 ]
    check "a helper connecting there prints no libwebsockets \"rejecting message on queue depth\" warnings" $?
else
    echo "   SKIP: no network namespace of its own here ($ns: $(head -1 "$WORK/routes.out"))"
fi
finish_case remote
kill "$RPID" 2>/dev/null; wait "$RPID" 2>/dev/null; RPID=
report remote
sed 's/^/   helper: /' "$WORK/helper-remote.log"

echo "== a bare esp32c5 (no type=) with no board plugged in"
if [ -n "$(espressif_ttys)" ]; then
    echo "   SKIP: an Espressif USB-Serial-JTAG device is plugged in here ($(espressif_ttys | tr '\n' ' ')), which a bare esp32c5 would open"
else
    # Kismet probes a definition without type= and gives up for good when no helper claims it
    start_kismet noboard "esp32c5:name=fake-noboard"
    # Kismet (cfe427074) sometimes reopens a local source whose open failed twice at once, and one of
    # the two then ends with "IPC connection closed", which replaces the helper's reason as the
    # source's error until the next attempt: in about one run in four, with this helper as with the
    # one before it. So the reason has to be the source's error at some point, looked at every second.
    shown=1
    for i in $(seq 1 15); do
        sleep 1
        src fake-noboard kismet.datasource.error_reason | grep -q "no Espressif USB-Serial-JTAG device" && shown=0
    done
    finish_case noboard
    report noboard
    ! logged noboard "Unable to find driver"; check "the helper claims it: no 'Unable to find driver'" $?
    logged noboard "no Espressif USB-Serial-JTAG device"; check "Kismet shows the helper's reason" $?
    [ "$shown" -eq 0 ]; check "... as the source's error" $?
    logged noboard "Attempting to re-open source fake-noboard"; check "Kismet keeps trying, so a board plugged in later is found" $?
fi

if [ "$FAILED" -ne 0 ]; then
    echo "--- logs kept in $WORK"
    trap - EXIT
    [ -n "${KPID:-}" ] && kill "$KPID" 2>/dev/null
    [ -n "${FPID:-}" ] && kill "$FPID" 2>/dev/null
    for f in "$WORK"/kismet-*.log; do echo "--- $f"; grep -i "esp32c5\|error\|fake\|fatal" "$f" | tail -20; done
    exit 1
fi
echo "ALL OK"
