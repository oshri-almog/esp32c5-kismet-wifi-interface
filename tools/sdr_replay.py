#!/usr/bin/env python3
"""Replays JSON records into Kismet as a remote RTL-SDR source, the way the Android app sends them.

For testing Kismet's side of the app's RTL-SDR decoders without a phone or a dongle: UAT 978 MHz
("uat978") and ADS-B ("adsb", {"adsb": "*<hex>;"}) on an rtladsb source, radiosondes ("RADIOSONDE")
and rtl_433 sensors ("RTL433") on an rtl433 source. tests/sdr_e2e.sh drives it.

    python tools/sdr_replay.py --user sdr --password sdr-e2e --source rtl433 tests/sdr/radiosonde.jsonl
    python tools/sdr_replay.py --connect 127.0.0.1:2501 --source rtladsb --channel 978MHz \\
        --gps 37.1,-122.2,30 tests/sdr/uat978.jsonl

It connects to Kismet's remote capture websocket (ws[s]://HOST:PORT/datasource/remote/remotesource.ws)
as the app does (KismetSession.kt): the "kismet-remote" subprotocol, the login in an HTTP Basic
Authorization header or an API key in Kismet's session cookie; it offers a source with NEWSOURCE,
answers Kismet's OPENREQ, PROBEREQ, CONFIGREQ and PINGs as the app's RtlSource does, sends each record
as one KDS_PACKET with a JSON block (and the receiver's GPS block, when there is one), keeps the source
open a while (--hold) so that Kismet has handled them, and says goodbye with a SHUTDOWN, as the app
does when a source is turned off. Frames are esp32c5_kismet.kismet_v3's; the JSON report, which that
module has no use for, is built here field for field as the app's KismetV3.jsonreport() builds it.
Receive only: nothing here touches a radio.

Record files are JSON Lines (UTF-8; FILE - is standard input). Blank lines and lines that start
with '#' are comments; every other line is one JSON object:

    {"type": "RADIOSONDE", "json": {...}, "gps": {"lat": 37.1, "lon": -122.2, "alt": 30},
     "ts": [1795435200, 0], "tag": "s1", "repeat": 3}
        a record: the JSON block's type, and its content -- an object or any JSON value, sent
        compact (NaN and Infinity go as Python writes them), or a string, sent as it is, which is
        how malformed JSON is sent. gps: the receiver's GPS block for this record (null: none,
        whatever --gps says); ts: the JSON block's time (default now); tag: for --tag; repeat: sent
        that many times.
    {"sleep": 1.5}
        a pause, in seconds
    {"flood": {"count": 100, "type": "RADIOSONDE", "json": {...},
               "set": {"serial": {"format": "S{:05d}", "start": 0},
                       "frame": {"start": 1000, "step": 100}}, "tag": "..."}}
        count records made from the template: each field in set gets format.format(start + i),
        or the number start + i * step

Exit status: 0 when every record was sent; 1 when Kismet refused the websocket or the source, closed
it, or did not open it in time; 2 for bad arguments or a bad record file. Each phase is said on
stderr, and "sent N records to <definition>" at the end.
"""

import argparse
import base64
import json
import os
import sys
import threading
import time
import zlib
from urllib.parse import quote

# Run from anywhere: the repository root holds the esp32c5_kismet package
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

import msgpack  # noqa: E402  (requirements.txt)

from esp32c5_kismet import kismet_v3 as kv3  # noqa: E402

VERSION = "sdr_replay"
ENDPOINT = "/datasource/remote/remotesource.ws"
# Kismet's own SDR helpers, whose uuids the app's sources use (RtlSource.kismetUuid)
HELPERS = {"rtladsb": "kismet_cap_sdr_rtladsb", "rtl433": "kismet_cap_sdr_rtl433"}
CHANNELS = {"rtladsb": "1090MHz", "rtl433": "433.920000MHz"}

# The GPS sub-block (kis_external_packet.h), and the JSON block of a data report, which
# esp32c5_kismet.kismet_v3 does not need for packets
GPS_FIELD_LAT, GPS_FIELD_LON, GPS_FIELD_ALT, GPS_FIELD_FIX, GPS_FIELD_SPEED = 1, 2, 3, 4, 5
GPS_FIELD_HEADING, GPS_FIELD_PRECISION, GPS_FIELD_TS_S, GPS_FIELD_TS_US = 6, 7, 8, 9
GPS_FIELD_TYPE, GPS_FIELD_NAME = 10, 11
JSON_FIELD_TYPE, JSON_FIELD_TS_S, JSON_FIELD_TS_US, JSON_FIELD_JSON = 1, 2, 3, 4
DATAREPORT_FIELD_JSONBLOCK = 5

# msgpack with the types the app's MsgPack writes: Kotlin Floats as float32, Doubles as float64
_P32 = msgpack.Packer(use_bin_type=True, use_single_float=True)
_P64 = msgpack.Packer(use_bin_type=True, use_single_float=False)


class BadFile(Exception):
    """A record file that cannot be replayed."""


def say(text):
    print("sdr_replay: " + text, file=sys.stderr, flush=True)


# ----------------------------------------------------------------------------------------------
# The JSON report (KismetV3.jsonreport)
# ----------------------------------------------------------------------------------------------

def _map(items):
    """A msgpack map of (key, packed value bytes) pairs, in their order."""
    out = _P32.pack_map_header(len(items))
    for key, value in items:
        out += _P32.pack(key) + value
    return out


def gps_block(gps, ts_s, ts_us):
    """The GPS block as the app's KismetV3.gpsBlock writes it: lat and lon as doubles, alt, speed,
    heading and precision as floats, the fix and the time as integers, then the type and name."""
    alt = gps.get("alt")
    items = [
        (GPS_FIELD_LAT, _P64.pack(float(gps["lat"]))),
        (GPS_FIELD_LON, _P64.pack(float(gps["lon"]))),
        (GPS_FIELD_ALT, _P32.pack(float(alt if alt is not None else 0.0))),
        (GPS_FIELD_FIX, _P32.pack(3 if alt is not None else 2)),
        (GPS_FIELD_SPEED, _P32.pack(float(gps.get("speed", 0.0)))),
        (GPS_FIELD_HEADING, _P32.pack(float(gps.get("heading", 0.0)))),
        (GPS_FIELD_PRECISION, _P32.pack(float(gps.get("precision", 0.0)))),
        (GPS_FIELD_TS_S, _P32.pack(int(ts_s))),
        (GPS_FIELD_TS_US, _P32.pack(int(ts_us))),
        (GPS_FIELD_TYPE, _P32.pack("replay")),
        (GPS_FIELD_NAME, _P32.pack("sdr_replay")),
    ]
    return _map(items)


def jsonreport(seqno, json_type, ts_s, ts_us, text, gps=None):
    """KDS_PACKET with the receiver's GPS block (field 1) when there is one, and the JSON block
    (field 5): type, time, the record's text."""
    items = []
    if gps is not None:
        items.append((kv3.DATAREPORT_FIELD_GPSBLOCK, gps_block(gps, ts_s, ts_us)))
    items.append((DATAREPORT_FIELD_JSONBLOCK, _map([
        (JSON_FIELD_TYPE, _P32.pack(json_type)),
        (JSON_FIELD_TS_S, _P32.pack(int(ts_s))),
        (JSON_FIELD_TS_US, _P32.pack(int(ts_us))),
        (JSON_FIELD_JSON, _P32.pack(text)),
    ])))
    data = _map(items)
    return kv3.HEADER.pack(kv3.PROTO_SIG, kv3.V3_SIG, kv3.V3_VERSION, len(data), kv3.KDS_PACKET, 0,
                           seqno & 0xFFFFFFFF) + data


# ----------------------------------------------------------------------------------------------
# Record files
# ----------------------------------------------------------------------------------------------

class Record:
    __slots__ = ("type", "text", "gps", "ts", "tag")

    def __init__(self, json_type, text, gps, ts, tag):
        self.type, self.text, self.gps, self.ts, self.tag = json_type, text, gps, ts, tag


NO_GPS = object()      # the record's "gps" is null: no GPS block, whatever --gps says
DEFAULT_GPS = object()  # the record has no "gps": --gps's


def _text(value):
    if isinstance(value, str):
        return value  # sent as it is (malformed JSON, duplicate keys, 1e999...)
    return json.dumps(value, separators=(",", ":"))


def _gps(value, where):
    if value is None:
        return NO_GPS
    if not isinstance(value, dict) or "lat" not in value or "lon" not in value:
        raise BadFile("%s: gps must be {\"lat\": .., \"lon\": .., \"alt\": ..} or null" % where)
    for k in ("lat", "lon", "alt", "speed", "heading", "precision"):
        v = value.get(k)
        if v is not None and (isinstance(v, bool) or not isinstance(v, (int, float))):
            raise BadFile("%s: gps %s is not a number" % (where, k))
    return value


def _ts(value, where):
    if value is None:
        return None
    if (not isinstance(value, list) or len(value) != 2 or
            not all(isinstance(v, int) and not isinstance(v, bool) and v >= 0 for v in value)):
        raise BadFile("%s: ts must be [seconds, microseconds]" % where)
    return tuple(value)


def _record(obj, where, default_tag=None):
    t = obj.get("type")
    if not isinstance(t, str):
        raise BadFile("%s: a record needs a \"type\" string" % where)
    if "json" not in obj:
        raise BadFile("%s: a record needs \"json\"" % where)
    tag = obj.get("tag", default_tag)
    if tag is not None and not isinstance(tag, str):
        raise BadFile("%s: tag must be a string" % where)
    return Record(t, _text(obj["json"]), _gps(obj["gps"], where) if "gps" in obj else DEFAULT_GPS,
                  _ts(obj.get("ts"), where), tag)


def _flood(spec, where):
    if not isinstance(spec, dict):
        raise BadFile("%s: flood must be an object" % where)
    count, template, sets = spec.get("count"), spec.get("json"), spec.get("set", {})
    if not isinstance(count, int) or isinstance(count, bool) or not 0 <= count <= 10000000:
        raise BadFile("%s: flood count must be a number of records" % where)
    if not isinstance(template, dict) or not isinstance(sets, dict):
        raise BadFile("%s: flood needs a \"json\" object and a \"set\" object" % where)
    base = _record({"type": spec.get("type"), "json": {}, "tag": spec.get("tag"),
                    **({"gps": spec["gps"]} if "gps" in spec else {})}, where)
    for field, how in sets.items():
        if not isinstance(how, dict) or not ("format" in how or "step" in how):
            raise BadFile("%s: flood set %s needs a format or a step" % (where, field))
        try:
            if "format" in how:
                how["format"].format(int(how.get("start", 0)))
            else:
                float(how.get("start", 0)) + float(how["step"])
        except (TypeError, ValueError, AttributeError, IndexError, KeyError) as e:
            raise BadFile("%s: flood set %s: %s" % (where, field, e))
    out = []
    for i in range(count):
        rec = dict(template)
        for field, how in sets.items():
            start = how.get("start", 0)
            if "format" in how:
                rec[field] = how["format"].format(start + i)
            else:
                rec[field] = start + i * how["step"]
        out.append(Record(base.type, _text(rec), base.gps, base.ts, base.tag))
    return out


def read_records(path):
    """The items of a record file, in order: Records and pauses (floats, seconds)."""
    items = []
    try:
        if path == "-":  # standard input, which a shell script can feed with a here-document
            lines = sys.stdin.buffer.read().decode("utf-8").splitlines()
        else:
            with open(path, "r", encoding="utf-8") as f:
                lines = f.read().splitlines()
    except (OSError, UnicodeDecodeError) as e:
        raise BadFile("%s: %s" % (path, e))
    for n, line in enumerate(lines, 1):
        where = "%s:%d" % (path, n)
        s = line.strip()
        if not s or s.startswith("#"):
            continue
        try:
            obj = json.loads(s)
        except ValueError as e:
            raise BadFile("%s: not JSON: %s" % (where, e))
        if not isinstance(obj, dict):
            raise BadFile("%s: a line must be a JSON object" % where)
        if "sleep" in obj:
            v = obj["sleep"]
            if isinstance(v, bool) or not isinstance(v, (int, float)) or not 0 <= v <= 3600:
                raise BadFile("%s: sleep must be a number of seconds" % where)
            items.append(float(v))
        elif "flood" in obj:
            items.extend(_flood(obj["flood"], where))
        else:
            rec = _record(obj, where)
            repeat = obj.get("repeat", 1)
            if isinstance(repeat, bool) or not isinstance(repeat, int) or not 0 <= repeat <= 1000000:
                raise BadFile("%s: repeat must be a count" % where)
            items.extend([rec] * repeat)
    return items


def select(items, tags):
    """--tag: only the records with one of the tags (pauses stay); none given, everything."""
    if not tags:
        return items
    return [i for i in items if isinstance(i, float) or i.tag in tags]


# ----------------------------------------------------------------------------------------------
# The connection
# ----------------------------------------------------------------------------------------------

class Session:
    def __init__(self, args, definition, uuid):
        import websocket  # requirements.txt; imported here, so that --check works without it
        self.wsmod = websocket
        self.args = args
        self.definition = definition
        self.uuid = uuid
        self.capif = "%s-%s" % (args.source, args.serial)
        self.seqno = 0
        self.send_lock = threading.Lock()
        self.opened = threading.Event()
        self.closed = threading.Event()
        self.reason = None
        self.ws = None

    def next_seqno(self):
        with self.send_lock:
            self.seqno += 1
            return self.seqno

    def connect(self, url, authorization, cookie):
        header = ["Sec-WebSocket-Protocol: kismet-remote"]
        if authorization:
            header.append("Authorization: " + authorization)
        sslopt = {"cert_reqs": 0} if self.args.ssl and self.args.insecure else None
        ws = self.wsmod.WebSocket(sslopt=sslopt)
        ws.settimeout(15)
        try:
            ws.connect(url, header=header, cookie=cookie, redirect_limit=0)
        except self.wsmod.WebSocketBadStatusException as e:
            raise ConnectionError("Kismet refused the websocket: HTTP %s" % e.status_code)
        except (self.wsmod.WebSocketException, OSError) as e:
            raise ConnectionError(str(e).splitlines()[0] if str(e) else type(e).__name__)
        answer = ws.handshake_response
        if answer is not None and 300 <= answer.status < 400:
            ws.close()
            raise ConnectionError("the websocket was answered with a redirect (HTTP %d)" % answer.status)
        ws.settimeout(None)  # the reader blocks; close() wakes it
        self.ws = ws

    def send(self, data):
        with self.send_lock:
            if self.closed.is_set():
                raise ConnectionError(self.reason or "closed")
            try:
                self.ws.send_binary(data)
            except (self.wsmod.WebSocketException, OSError) as e:
                self.end("sending failed: %s" % (str(e) or type(e).__name__))
                raise ConnectionError(self.reason)

    def end(self, reason):
        if not self.closed.is_set():
            self.reason = reason
            self.closed.set()

    def reader(self):
        a = self.args
        while not self.closed.is_set():
            try:
                opcode, data = self.ws.recv_data()
            except Exception as e:  # the socket closed, by Kismet or by close()
                self.end("Kismet closed the websocket" if not str(e) else "websocket: %s" % str(e).splitlines()[0])
                return
            if opcode == self.wsmod.ABNF.OPCODE_CLOSE:
                self.end("Kismet closed the websocket")
                return
            if opcode != self.wsmod.ABNF.OPCODE_BINARY:
                continue
            try:
                fr = kv3.decode(data)
                if fr.pkt_type == kv3.CMD_PING:
                    self.send(kv3.pong(fr.seqno))
                elif fr.pkt_type == kv3.KDS_OPENREQ:
                    say("Kismet opens %s" % kv3.parse_definition(fr))
                    self.send(kv3.openreport(fr.seqno, True, "", 0, VERSION, self.uuid, self.capif,
                                             "rtlsdr", a.channel, [a.channel]))
                    self.opened.set()
                elif fr.pkt_type == kv3.KDS_PROBEREQ:
                    self.send(kv3.probereport(fr.seqno, True, "", self.capif, "rtlsdr", a.channel,
                                              [a.channel]))
                elif fr.pkt_type == kv3.KDS_CONFIGREQ:
                    # Kismet's rtl433 and rtladsb sources cannot tune or hop (RtlSource.onConfigure)
                    self.send(kv3.configreport(fr.seqno, True, None, channel=a.channel))
                elif fr.pkt_type == kv3.CMD_SHUTDOWN:
                    self.end("Kismet shut the source down: %s"
                             % kv3.parse_text(fr, kv3.SHUTDOWN_FIELD_REASON))
                    return
                elif fr.pkt_type == kv3.CMD_MESSAGE:
                    say("Kismet: %s" % kv3.parse_text(fr, kv3.MESSAGE_FIELD_STRING).strip())
                elif fr.pkt_type == kv3.CMD_ERROR:
                    say("Kismet error: %s" % kv3.parse_text(fr, kv3.ERROR_FIELD_STRING).strip())
                elif fr.pkt_type != kv3.CMD_PONG:
                    self.send(kv3.probereport(fr.seqno, False, "Unsupported request"))
            except kv3.ProtocolError as e:
                self.end("Kismet sent something unreadable: %s" % e)
                return
            except ConnectionError:
                return

    def close(self, why):
        if not self.closed.is_set():
            try:
                self.send(kv3.shutdown(self.next_seqno(), why))
            except ConnectionError:
                pass
        was_open = self.reason is None
        self.end(why)
        # A websocket close frame, a moment for Kismet's answer (which the reader thread takes),
        # then the socket goes: close() itself would read frames too, beside the reader thread
        steps = [lambda: self.ws.send_close(), lambda: time.sleep(0.3)] if was_open else []
        for step in steps + [self.ws.abort, self.ws.shutdown]:
            try:
                step()
            except Exception:
                pass


def wait(session, seconds):
    """Sleeps, unless Kismet closes the connection meanwhile: False then."""
    return not session.closed.wait(seconds) if seconds > 0 else not session.closed.is_set()


def run(args, items):
    definition = "%s-%s:name=%s" % (args.source, args.serial, args.name)
    host, _, port = args.connect.rpartition(":")
    if ":" in host and not host.startswith("["):
        host = "[%s]" % host
    url = "%s://%s:%s%s" % ("wss" if args.ssl else "ws", host, port, args.endpoint)
    authorization = cookie = None
    if args.apikey:
        cookie = "KISMET=" + quote(args.apikey, safe="")
    elif args.user is not None:
        login = ("%s:%s" % (args.user, args.password or "")).encode("utf-8")
        authorization = "Basic " + base64.b64encode(login).decode("ascii")

    s = Session(args, definition, args.uuid)
    say("connecting to %s" % url)
    try:
        s.connect(url, authorization, cookie)
    except ConnectionError as e:
        say(str(e))
        return 1
    threading.Thread(target=s.reader, name="kismet-reader", daemon=True).start()
    try:
        s.send(kv3.newsource(s.next_seqno(), definition, args.source, args.uuid))
        say("offered %s (type %s, uuid %s)" % (definition, args.source, args.uuid))
        deadline = time.monotonic() + args.open_timeout
        while not s.opened.is_set():
            if s.closed.is_set():
                raise ConnectionError(s.reason)
            if time.monotonic() > deadline:
                raise ConnectionError("Kismet did not open the source in %g s" % args.open_timeout)
            s.opened.wait(0.1)
        records = sum(1 for i in items if isinstance(i, Record))
        say("sending %d records" % records)
        sent = 0
        for item in items:
            if isinstance(item, float):
                if not wait(s, item):
                    raise ConnectionError(s.reason)
                continue
            if item.ts is not None:
                ts_s, ts_us = item.ts
            else:
                now = time.time()
                ts_s, ts_us = int(now), int((now % 1) * 1000000)
            gps = args.gps if item.gps is DEFAULT_GPS else (None if item.gps is NO_GPS else item.gps)
            s.send(jsonreport(s.next_seqno(), item.type, ts_s, ts_us, item.text, gps))
            sent += 1
            if args.interval > 0 and sent < records and not wait(s, args.interval):
                raise ConnectionError(s.reason)
        say("holding the source open %g s" % args.hold)
        if not wait(s, args.hold):
            raise ConnectionError(s.reason)
    except ConnectionError as e:
        say(str(e))
        s.close("sdr_replay: %s" % e)
        return 1
    except KeyboardInterrupt:
        s.close("sdr_replay: interrupted")
        return 1
    s.close("sdr_replay: done")
    say("sent %d records to %s" % (sent, definition))
    return 0


def parse_args(argv):
    p = argparse.ArgumentParser(
        description="Replay JSON records into Kismet as a remote RTL-SDR source, as the Android app sends them.")
    p.add_argument("--connect", default="127.0.0.1:2501", metavar="HOST:PORT",
                   help="Kismet's web port (default 127.0.0.1:2501)")
    p.add_argument("--ssl", action="store_true", help="wss:// instead of ws://")
    p.add_argument("--insecure", action="store_true", help="with --ssl: do not check the certificate")
    p.add_argument("--endpoint", default=ENDPOINT, help="the websocket's path (default %s)" % ENDPOINT)
    p.add_argument("--user", default=os.environ.get("KISMET_USER"), help="login (or KISMET_USER)")
    p.add_argument("--password", default=os.environ.get("KISMET_PASSWORD"),
                   help="password (or KISMET_PASSWORD)")
    p.add_argument("--apikey", default=os.environ.get("KISMET_APIKEY"),
                   help="an API key with the datasource role instead of the login (or KISMET_APIKEY)")
    p.add_argument("--source", required=True, choices=sorted(HELPERS), help="the source type to offer")
    p.add_argument("--serial", default="00000001", help="the dongle's serial (default 00000001)")
    p.add_argument("--name", help="the source's name (default replay-SOURCE-SERIAL)")
    p.add_argument("--channel", help="the channel reported (default 1090MHz or 433.920000MHz)")
    p.add_argument("--uuid", help="the source's uuid (default the one Kismet's helper makes for the dongle)")
    p.add_argument("--gps", metavar="LAT,LON[,ALT]", help="the receiver's GPS block on every record")
    p.add_argument("--tag", action="append", default=[], metavar="TAG[,TAG...]",
                   help="send only records with one of these tags (repeatable)")
    p.add_argument("--interval", type=float, default=0.02, help="seconds between records (default 0.02)")
    p.add_argument("--repeat", type=int, default=1, help="send the whole set N times (default 1)")
    p.add_argument("--hold", type=float, default=2.0,
                   help="seconds to keep the source open after the last record (default 2)")
    p.add_argument("--open-timeout", type=float, default=20.0,
                   help="seconds to wait for Kismet to open the source (default 20)")
    p.add_argument("--check", action="store_true", help="only read the files and print the record count")
    p.add_argument("files", nargs="+", metavar="FILE", help="JSON Lines record files (- for standard input)")
    args = p.parse_args(argv)
    if args.name is None:
        args.name = "replay-%s-%s" % (args.source, args.serial)
    if args.channel is None:
        args.channel = CHANNELS[args.source]
    if args.uuid is None:
        args.uuid = "%08X-0000-0000-0000-0000%08X" % (
            zlib.adler32(HELPERS[args.source].encode()),
            zlib.adler32(("Realtek" + "RTL2838UHIDIR" + args.serial).encode()))
    if args.gps is not None:
        try:
            parts = [float(v) for v in args.gps.split(",")]
            if len(parts) not in (2, 3):
                raise ValueError
        except ValueError:
            p.error("--gps takes LAT,LON or LAT,LON,ALT")
        args.gps = {"lat": parts[0], "lon": parts[1], "alt": parts[2] if len(parts) == 3 else None}
    for name in ("interval", "hold", "open_timeout"):
        if not 0 <= getattr(args, name) <= 86400:
            p.error("--%s must be 0 to 86400 seconds" % name.replace("_", "-"))
    if not 0 <= args.repeat <= 1000000:
        p.error("--repeat must be 0 or more")
    if ":" not in args.connect or not args.connect.rpartition(":")[2].isdigit():
        p.error("--connect takes HOST:PORT")
    if (args.user is None) != (args.password is None) and not args.apikey:
        p.error("--user and --password go together")
    for text in (args.serial, args.name, args.channel):
        if not text or any(c in text for c in ",:\r\n"):
            p.error("--serial, --name and --channel cannot be empty or hold ',', ':' or a line end")
    return args


def main(argv=None):
    try:
        args = parse_args(sys.argv[1:] if argv is None else argv)
    except SystemExit as e:
        return 2 if e.code not in (0, None) else 0
    try:
        items = []
        for path in args.files:
            items.extend(read_records(path))
    except BadFile as e:
        say(str(e))
        return 2
    items = select(items, {t for arg in args.tag for t in arg.split(",") if t}) * args.repeat
    if args.check:
        print("%d records" % sum(1 for i in items if isinstance(i, Record)))
        return 0
    return run(args, items)


if __name__ == "__main__":
    sys.exit(main())
