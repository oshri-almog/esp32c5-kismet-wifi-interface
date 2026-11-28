#!/usr/bin/env python3
"""Checks the firmware's own code, run on this machine by tests/c/test_firmware.c (built by tests/c/run_fw.sh),
against tools/fake_board.py, the model of the board that every other suite runs on. The firmware's stream is
taken from its writes to the USB port, so its writer task, its ring buffer use and its timestamps are in it.

  - the boot: marker, PCAP header and link type, and what the radio is asked (802.11p, filters) per radio
  - START: the marker's NGV= answer for every radio and value, the fake board's answer to the same line, and the
    line reader (a line split over two reads, a line too long, tabs and carriage returns)
  - the promiscuous filter switch, 0x37 <-> 0x7f, and the control frame filter put back on leaving the detector
  - the 16 NGV vectors and G1-G4 in CAND and ALL: forwarded or not as the fake decides, and every record byte for
    byte the fake's (fake_board.ngv_record), radiotap, vendor data, rx_ctrl and frame; the radiotap Rate of each
    L-SIG rate code
  - receptions that ended early (dump_len short of sig_len), dump_len saying more than the driver's block holds, a
    block size that bounds nothing, and frames longer than 4095 octets: no more read than the block holds (the sanitizer would
    stop the run), and the records the fake's
  - the stats record: first after the marker with all counters 0, then every 5 s, equal to the fake's
    (fake_board.ngv_stats_record) after the same callbacks
  - the rate limit, the record bucket with short frames and the byte bucket with long ones (the same callbacks at
    the same times forwarded and limited as the fake's buckets do), counters and last fields afresh at START, a full
    ring buffer (which costs no token), the writer's guard, the detector off (no word, NGV=OFF, other radios), good
    frames, of only an FCS and of the longest length and one more
  - START's time taken when its line was read (L1), and kept when it is not all digits; the UART0 lines and their
    drop counts (ring buffer, port); MODE, the ESP32-S3 and no-control-frames builds
  - the hopper: every channel of a list in order a dwell apart, one the PHY refuses skipped, DWELL's bounds and the
    new dwell taken at once, a lock resent left alone; a refused ring record costs no byte token; MISC with
    rx_state 0 counted misc and not errored

  test_firmware.py BUILD_DIR REPO      BUILD_DIR holds fw-c5, fw-s3 and fw-noctrl
"""
import struct
import subprocess
import sys
import time as _time
import types

OUT, REPO = sys.argv[1:3]
sys.path.insert(0, REPO + "/tools")
import fake_board as fb  # noqa: E402

# The fake board's clock, for its token buckets and stats, set by the checks
clock = [100.0]
fb.time = types.SimpleNamespace(monotonic=lambda: clock[0], monotonic_ns=lambda: int(clock[0] * 1e9),
                                time_ns=_time.time_ns, time=_time.time, sleep=_time.sleep)
fb.log = lambda text: None

EPOCH = 1795200000000000
MARKER = b"\n<<START>>"
passed = failed = 0


def check(name, ok, detail=""):
    global passed, failed
    if ok:
        passed += 1
        print("PASS fw: " + name)
    else:
        failed += 1
        print("FAIL fw: " + name + (": " + detail if detail else ""))


class Run:
    """One boot of the firmware and a script, and what it did"""

    def __init__(self, cmds, boot="its", build="c5", name=""):
        script = ("BOOT %s\n" % boot if boot else "") + "".join(c + "\n" for c in cmds)
        p = subprocess.run([OUT + "/fw-" + build], input=script, capture_output=True, text=True, timeout=300)
        self.lines = []
        for line in p.stdout.splitlines():
            kind, _, rest = line.partition(" ")
            self.lines.append((kind, rest))
        self.ok = p.returncode == 0 and self.lines[-1:] in ([("END", "")], [("RESTART", "")])
        if not self.ok:
            check("%s: the firmware ran the script to the end" % (name or build), False,
                  "exit %d, %s" % (p.returncode, (p.stderr.strip().splitlines() or ["no message"])[:12]))

    def kind(self, kind):
        return [rest for k, rest in self.lines if k == kind]

    def usb(self):
        return [bytes.fromhex(r) for r in self.kind("USB")]

    def markers(self):
        return [u[:u.index(b"\n", 1) + 1] for u in self.usb() if u.startswith(MARKER)]

    def records(self):
        """The writes after the markers: PCAP records, header and all"""
        return [u for u in self.usb() if not u.startswith(MARKER)]

    def logs(self):
        return [r[2:] for r in self.kind("LOG")]

    def radio(self):
        """What the radio was asked, in order"""
        return [(k, r) for k, r in self.lines if k in ("FILTER", "CTRL", "PROMISC", "PHY11P", "PHYCH", "WIFICH",
                                                         "BAND", "WIFISTOP", "NVS", "RESTART")]


def record_kind(rec):
    """frame, errored, meta or stats, from a record's radiotap (the detector's have the vendor TLV)"""
    data = rec[16:]
    if len(data) >= 28 and data[8] & 0x40 and data[20:23] == b"\x02\xe5\xc5":
        return {1: "errored", 2: "meta", 3: "stats"}.get(struct.unpack_from("<H", data, 24)[0], "?")
    return "frame"


def detector(run):
    return [r for r in run.records() if record_kind(r) in ("errored", "meta")]


def stats_of(run):
    return [r for r in run.records() if record_kind(r) == "stats"]


def parse_stats(rec):
    d = rec[16 + 28:]
    v = struct.unpack_from("<BBHI8IBBBBHHI", d)
    out = dict(zip(("version", "mode", "zero", "uptime_ms") + fb.NGV_COUNTERS
                   + ("rx_state", "rate", "bb_format", "type", "sig_len", "dump_len", "filter"), v))
    return out


def rec_time(rec):
    sec, usec = struct.unpack_from("<II", rec)
    return sec * 1000000 + usec


def cb(heard, rssi=-61, noise=-97):
    rx = fb.ngv_rx_ctrl(rssi, heard.rate, heard.legacy_length, heard.sig_len, heard.rx_state, noise,
                        heard.rxend_state, dump_len=heard.dump_len)
    return "CB %d %s %s" % (heard.pkt_type, rx.hex(), heard.frame.hex() if heard.frame else "-")


def start(t_us, line="START %d ab12 NGV=CAND" % EPOCH):
    """START's line read at t_us, and the time on to when the writer has taken it (its ring buffer wait is 100 ms)"""
    return ["T %d" % t_us, "RXHEX " + (line + "\n").encode().hex(), "T %d" % (t_us + 100000)]


def fake(mode="its"):
    board = fb.FakeBoard("/tmp/esp32c5-test-firmware", mode)
    sent = []
    board.send = sent.append
    return board, sent


def global_header(network):
    return struct.pack("<IHHIIII", 0xA1B2C3D4, 2, 4, 0, 0, 65535, network)


GOOD = fb.NgvHeard("good", fb.WIFI_PKT_DATA, 0x0B, 100, bytes(range(100)), rx_state=0)


def good_record_ok(rec, ch=180, rssi=-70):
    """A good frame's record in ITS-G5 mode: the 16-byte radiotap header and the frame without its FCS"""
    data = rec[16:]
    incl, orig = struct.unpack_from("<II", rec, 8)
    return (record_kind(rec) == "frame" and data[:16] == fb.its_radiotap(ch, -70 - rssi)
            and data[16:] == GOOD.frame[:-4] and incl == orig == len(data))


# --- the rx_ctrl stand-in reads what the fake board lays out ---
for args, want in (((-61, 0x0B, 1500, 1500, 0x01, -97, 0x41, 1, 20), "rssi -61 rate 11 noise_floor -97 channel 140 "
                    "cur_bb_format 1 sig_len 1500 dump_len 20 rx_state 1"),
                   ((-128, 0x1F, 4095, 16383, 0xFF, 127, 0x7F, 15, 16383), "rssi -128 rate 31 noise_floor 127 "
                    "channel 140 cur_bb_format 15 sig_len 16383 dump_len 16383 rx_state 255")):
    r = Run(["LAYOUT " + fb.ngv_rx_ctrl(*args[:8], dump_len=args[8]).hex()], boot=None, name="layout")
    check("rx_ctrl as fake_board.ngv_rx_ctrl lays it out: %s" % want, r.kind("LAYOUT") == [want], repr(r.kind("LAYOUT")))

# --- boot ---
r = Run([])
check("ITS-G5 boot: the marker and a PCAP header in link type 147", r.usb()[:1] == [b"\n<<START>>\n" + global_header(147)],
      repr(r.usb()[:1]))
check("ITS-G5 boot: both bands, the driver on 140, 802.11p, 5900 MHz, then the filters (control frames all) and "
      "promiscuous mode", r.radio() == [("BAND", "3"), ("WIFICH", "140"), ("PHY11P", "1 0"), ("PHYCH", "5900"),
                                        ("CTRL", "ff800000"), ("FILTER", "00000037"), ("PROMISC", "1")], repr(r.radio()))
check("ITS-G5 boot: the log says so", "802.11p on, channel 180 (5900 MHz), receive only" in r.logs()
      and "capturing with the ITS-G5 radio" in r.logs(), repr(r.logs()))
r = Run([], boot="wifi")
check("Wi-Fi boot: link type 127, no 802.11p, filter 0x37", r.usb()[:1] == [b"\n<<START>>\n" + global_header(127)]
      and not r.kind("PHY11P") and r.kind("FILTER") == ["00000037"], repr(r.radio()))
r = Run([], boot="its", build="s3")
check("ESP32-S3 boot with ITS-G5 in NVS: Wi-Fi (link type 127), no band mode, no 802.11p",
      r.usb()[:1] == [b"\n<<START>>\n" + global_header(127)] and not r.kind("PHY11P") and not r.kind("BAND")
      and "capturing with the Wi-Fi radio" in r.logs(), repr(r.radio()))
r = Run([], build="noctrl")
check("without control frames (menuconfig): ITS-G5 boot sets filter 0x35 and no control frame filter",
      r.kind("FILTER") == ["00000035"] and not r.kind("CTRL"), repr(r.radio()))

# --- START's answers, and the fake board's to the same line ---
cases = [
    ("its", "c5", "START %d ab12 NGV=CAND" % EPOCH, b"\n<<START>> ab12 NGV=CAND\n"),
    ("its", "c5", "START %d ab12 NGV=all" % EPOCH, b"\n<<START>> ab12 NGV=ALL\n"),
    ("its", "c5", "START %d ab12 ngv=Off" % EPOCH, b"\n<<START>> ab12 NGV=OFF\n"),
    ("its", "c5", "START %d ab12 NGV=maybe" % EPOCH, b"\n<<START>> ab12 NGV=NO\n"),
    ("its", "c5", "START %d ab12 NGV=" % EPOCH, b"\n<<START>> ab12 NGV=NO\n"),
    ("its", "c5", "START %d ab12" % EPOCH, b"\n<<START>> ab12\n"),
    ("its", "c5", "START %d ab12 OTHER" % EPOCH, b"\n<<START>> ab12\n"),
    ("its", "c5", "START %d ab12 OTHER NGV=CAND" % EPOCH, b"\n<<START>> ab12\n"),
    ("its", "c5", "START %d ab12 NGV=CAND NGV=ALL more" % EPOCH, b"\n<<START>> ab12 NGV=CAND\n"),
    ("its", "c5", "START 0 ab12 NGV=CAND", b"\n<<START>> ab12 NGV=CAND\n"),
    ("its", "c5", "START x ab12 NGV=ALL", b"\n<<START>> ab12 NGV=ALL\n"),
    ("its", "c5", "START\t%d\tab12\tNGV=ALL\r" % EPOCH, b"\n<<START>> ab12 NGV=ALL\n"),
    ("its", "c5", "START %d a-b NGV=CAND" % EPOCH, b"\n<<START>>\n"),
    ("its", "c5", "START %d 0123456789abcdefg NGV=CAND" % EPOCH, b"\n<<START>>\n"),
    ("its", "c5", "START %d" % EPOCH, b"\n<<START>>\n"),
    ("its", "c5", "START", b"\n<<START>>\n"),
    ("wifi", "c5", "START %d ab12 NGV=CAND" % EPOCH, b"\n<<START>> ab12 NGV=NO\n"),
    ("wifi", "c5", "START %d ab12 NGV=OFF" % EPOCH, b"\n<<START>> ab12 NGV=NO\n"),
    ("wifi", "c5", "START %d ab12" % EPOCH, b"\n<<START>> ab12\n"),
    ("its", "s3", "START %d ab12 NGV=CAND" % EPOCH, b"\n<<START>> ab12 NGV=NO\n"),
    ("its", "s3", "START %d ab12 NGV=OFF" % EPOCH, b"\n<<START>> ab12 NGV=NO\n"),
    ("its", "s3", "START %d ab12" % EPOCH, b"\n<<START>> ab12\n"),
]
for boot, build, line, want in cases:
    r = Run(start(1000000, line), boot=boot, build=build)
    got = r.markers()[1:]
    check("%s %s: %r is answered %r" % (build, boot, line, want), got == [want], repr(got))
    if build == "c5":
        board, sent = fake("its" if boot == "its" else "wifi")
        board.command(line.strip())
        fm = [s[:s.index(b"\n", 1) + 1] for s in sent if s.startswith(MARKER)]
        words = line.split()
        if len(words) > 2 and not fb.NONCE_RE.fullmatch(words[2]):
            # the fake echoes a nonce that the firmware leaves out, and no helper sends; its answer is the same
            check("fake board: %r on %s gets no NGV= answer either" % (line, boot),
                  len(fm) == 1 and b"NGV=" not in fm[0], repr(fm))
        else:
            check("fake board: %r on %s is answered the same" % (line, boot), fm == [want], repr(fm))

# --- the line reader ---
r = Run(["T 5000000", "RXHEX " + ("START %d ab12 NG" % EPOCH).encode().hex(), "T 5050000", "RXHEX " + b"V=CAND\n".hex(),
         "T 5150000"])
st = stats_of(r)
check("a START line in two reads: answered, and its time is the second read's (stats at 5.15 s say epoch + 0.1 s)",
      r.markers()[1:] == [b"\n<<START>> ab12 NGV=CAND\n"] and st and rec_time(st[0]) == EPOCH + 100000,
      "%r %s" % (r.markers(), [rec_time(s) for s in st]))
r = Run(["T 1000000", "RX CHANNELS " + ",".join(["180"] * 100), "T 1100000"] + start(2000000))
check("a line of more than 255 characters is dropped whole, and the next is read",
      [x for x in r.logs() if "scanning" in x or "cannot use" in x] == ["scanning 1 channel(s): 180"]  # the boot's
      and r.markers()[1:] == [b"\n<<START>> ab12 NGV=CAND\n"], repr(r.logs()))
r = Run(["T 1000000", "RX ", "RX start %d ab12" % EPOCH, "T 1100000"])
check("an empty line and a lower-case command do nothing", r.markers() == [b"\n<<START>>\n"]
      and any("unknown command 'start'" in x for x in r.logs()), repr(r.logs()))

# --- the filter switch ---
r = Run(start(1000000) + start(2000000, "START %d ab13 NGV=ALL" % EPOCH) + start(3000000, "START %d ab14" % EPOCH)
        + start(4000000, "START %d ab15 NGV=OFF" % EPOCH))
filt = [(k, v) for k, v in r.radio()[7:] if k in ("FILTER", "CTRL")]
check("CAND: control frames all, then filter 0x7f; ALL keeps it; a START without NGV= puts back the control filter "
      "and 0x37; NGV=OFF changes nothing", filt == [("CTRL", "ff800000"), ("FILTER", "0000007f"), ("CTRL", "ff800000"),
                                                     ("FILTER", "00000037")], repr(filt))
check("the filter read back is logged when it changes", [x for x in r.logs() if x.startswith("promiscuous filter")]
      == ["promiscuous filter 0x0000007f", "promiscuous filter 0x00000037"], repr(r.logs()))
check("each START is logged with its NGV mode", [x for x in r.logs() if x.startswith("stream restarted")] ==
      ["stream restarted by host, clock synchronised, NGV " + m for m in ("CAND", "ALL", "OFF", "OFF")], repr(r.logs()))
r = Run(start(1000000) + start(2000000, "START %d ab14" % EPOCH), build="noctrl")
filt = [(k, v) for k, v in r.radio() if k in ("FILTER", "CTRL")]
check("without control frames: CAND asks for them (0x7f) and leaving puts back the driver's control filter and 0x35",
      filt == [("FILTER", "00000035"), ("CTRL", "ff800000"), ("FILTER", "0000007f"), ("CTRL", "00000000"),
               ("FILTER", "00000035")], repr(filt))
r = Run(start(1000000), boot="wifi")
check("Wi-Fi mode: NGV=CAND changes no filter", r.kind("FILTER") == ["00000037"] and r.kind("CTRL") == ["ff800000"],
      repr(r.radio()))

# --- every vector and G1-G4, in CAND and ALL, against the fake's records ---
pcap_records = []
for mode in ("CAND", "ALL"):
    for ch, heards in ((180, [fb.ngv_vector(i) for i in fb.NGV_5900] + list(fb.NGV_GARBAGE)),
                       (182, [fb.ngv_vector(i) for i in fb.NGV_5910])):
        pre = ["T 500000", "RX CHANNELS %d" % ch] if ch != 180 else []
        r = Run(pre + start(1000000, "START %d ab12 NGV=%s" % (EPOCH, mode)) + ["T 2000000"] + [cb(h) for h in heards],
                name="%s on %d" % (mode, ch))
        recs = detector(r)
        want = [(seq, h) for seq, h in enumerate(heards, 1) if mode == "ALL" or h.candidate]
        check("%s on %d: %d of %d callbacks forwarded, as the fake decides" % (mode, ch, len(want), len(heards)),
              len(recs) == len(want), "%d records" % len(recs))
        for (seq, h), rec in zip(want, recs):
            data, orig = fb.ngv_record(h, mode, seq, 5000 + 5 * ch)
            incl, forig = struct.unpack_from("<II", rec, 8)
            diff = [i for i in range(min(len(data), len(rec) - 16)) if data[i] != rec[16 + i]]
            check("%s %s: the record is the fake's, byte for byte (%d + %d octets, orig_len %d)"
                  % (mode, h.name, 100, len(data) - 100, orig),
                  rec[16:] == data and incl == len(data) and forig == orig,
                  "incl %d orig %d, first differences at %s" % (incl, forig, diff[:8]))
            if mode == "ALL":
                pcap_records.append(data)
check("ALL: the 16 vectors and G1-G4 make 20 records", len(pcap_records) == 20, "%d" % len(pcap_records))

# --- receptions that ended early, and frames longer than 4095 octets ---
head = bytes.fromhex(fb.NGV_VECTORS[1][1])
short = [fb.NgvHeard("T1", fb.WIFI_PKT_DATA, fb.RATE_3M, 1500, head + bytes(13), dump_len=20),
         fb.NgvHeard("T2", fb.WIFI_PKT_DATA, fb.RATE_3M, 324, head[:3], dump_len=3),
         fb.NgvHeard("T3", fb.WIFI_PKT_DATA, fb.RATE_3M, 57, b"", dump_len=0),
         fb.NgvHeard("T4", fb.WIFI_PKT_DATA, fb.RATE_3M, 5000, head + bytes(4993)),
         fb.NgvHeard("T5", fb.WIFI_PKT_DATA, fb.RATE_3M, 60, head + bytes(53), dump_len=56),
         fb.NgvHeard("T6", fb.WIFI_PKT_DATA, fb.RATE_3M, 60, head + bytes(48), dump_len=55)]
for mode in ("ALL", "CAND"):
    r = Run(start(1000000, "START %d ab12 NGV=%s" % (EPOCH, mode)) + ["T 2000000"] + [cb(h) for h in short]
            + ["T 6100000"], name="%s, receptions cut short" % mode)
    recs = detector(r)
    check("%s, receptions cut short: all 6 forwarded" % mode, len(recs) == 6, "%d" % len(recs))
    for seq, (h, rec) in enumerate(zip(short, recs), 1):
        data, orig = fb.ngv_record(h, mode, seq, 5900)
        check("%s %s (sig_len %d, dump_len %d): %d octets, Flags 0x%02x, orig_len %d, the fake's record"
              % (mode, h.name, h.sig_len, h.dump_len, len(data) - 100, data[8], orig),
              rec[16:] == data and struct.unpack_from("<II", rec, 8) == (len(data), orig),
              "fw %d octets flags 0x%02x" % (len(rec) - 116, rec[24] if len(rec) > 24 else -1))
    st = [parse_stats(s) for s in stats_of(r)]
    check("%s, receptions cut short: stats say truncated 5 (T6 is one octet short of all), last sig_len 60, "
          "dump_len 55" % mode, len(st) == 2 and st[1]["truncated"] == 5 and st[1]["forwarded"] == 6
          and (st[1]["sig_len"], st[1]["dump_len"]) == (60, 55), repr(st[1:]))

# dump_len saying more than the driver's block holds: no more read than the block has (heap_caps_get_allocated_size)
over = [fb.NgvHeard("B1", fb.WIFI_PKT_DATA, fb.RATE_3M, 60, head + bytes(50), dump_len=56),    # cut within the FCS
        fb.NgvHeard("B2", fb.WIFI_PKT_DATA, fb.RATE_3M, 5, head[:1], dump_len=1),          # a tiny frame
        fb.NgvHeard("B4", fb.WIFI_PKT_DATA, fb.RATE_3M, 10, b"", dump_len=6),              # a block of the rx_ctrl only
        fb.NgvHeard("B3", fb.WIFI_PKT_DATA, fb.RATE_3M, 1500, head + bytes(13), dump_len=1496)]  # dump_len not cut
r = Run(start(1000000, "START %d ab12 NGV=ALL" % EPOCH) + ["T 2000000"] + [cb(h) for h in over] + ["T 10000000"],
        name="ALL, dump_len above the block")
recs = detector(r)
check("ALL, dump_len above what the block holds: all 4 forwarded", len(recs) == 4, "%d" % len(recs))
for seq, (h, rec) in enumerate(zip(over, recs), 1):
    data, orig = fb.ngv_record(h, "ALL", seq, 5900)
    check("ALL %s (sig_len %d, dump_len %d, %d octets in the block): %d octets, Flags 0x%02x, the fake's record"
          % (h.name, h.sig_len, h.dump_len, len(h.frame), len(data) - 100, data[8]),
          rec[16:] == data and len(data) - 100 == len(h.frame) and data[8] == 0x40
          and struct.unpack_from("<II", rec, 8) == (len(data), orig), "fw %d octets" % (len(rec) - 116))
check("UART0: the last callback's block is logged (64 + 20 octets)",
      any(x.startswith("NGV ALL since START: seen 4 ") and "sig_len 1500 dump_len 1496 block 84 |" in x
          and "truncated 4 |" in x for x in r.logs()), repr([x for x in r.logs() if x.startswith("NGV")]))
r = Run(start(1000000, "START %d ab12 NGV=ALL" % EPOCH) + ["T 2000000", "NOHEAP 1", cb(short[0]), "T 10000000"],
        name="ALL, block size 0")
recs = detector(r)
check("a block size below the rx_ctrl's (0) bounds nothing: dump_len alone does, the fake's record, block 0 logged",
      len(recs) == 1 and recs[0][16:] == fb.ngv_record(short[0], "ALL", 1, 5900)[0]
      and any("dump_len 20 block 0 |" in x for x in r.logs()), repr([x for x in r.logs() if x.startswith("NGV")]))

# --- the stats record ---
for mode in ("CAND", "ALL"):
    cyc = fb.ngv_heard(180, 0)
    # The writer looks at the time after each wait of up to 100 ms: here at 6.1 s, 11.0 s and 11.1 s
    r = Run(start(1000000, "START %d ab12 NGV=%s" % (EPOCH, mode)) + ["T 2000000"] + [cb(h) for h in cyc]
            + ["T 6100000", "T 11000000", "T 11100000"], name="%s stats" % mode)
    st = stats_of(r)
    check("%s: a stats record first after the marker, then at 5 s and 10 s, none before" % mode, len(st) == 3
          and [rec_time(s) - EPOCH for s in st] == [100000, 5100000, 10100000], repr([rec_time(s) - EPOCH for s in st]))
    if len(st) == 3:
        first = parse_stats(st[0])
        check("%s: the first is version 1, mode %d, all counters 0, filter 0x7f, uptime 1100 ms, 80 octets"
              % (mode, fb.NGV_MODE_BYTE[mode]), all(first[k] == 0 for k in fb.NGV_COUNTERS) and first["version"] == 1
              and first["mode"] == fb.NGV_MODE_BYTE[mode] and first["filter"] == 0x7F and first["uptime_ms"] == 1100
              and struct.unpack_from("<II", st[0], 8) == (80, 80) and len(st[0]) == 96, repr(first))
        board, _ = fake()
        clock[0] = 1.1
        board.ngv_restart(mode)
        clock[0] = 2.0
        for h in cyc:
            board.ngv_hear(h, 180)
        want = fb.ngv_stats_record(mode, board.ngv_counts, 5900, 6100, board.ngv_last)
        diff = [i for i in range(min(80, len(st[1]) - 16)) if want[i] != st[1][16 + i]]
        check("%s: the stats record at 5 s is the fake's after the same 5 callbacks" % mode, st[1][16:] == want,
              "differences at %s: fw %s fake %s" % (diff, st[1][16:].hex(), want.hex()))

# --- the rate limit: 300 candidates at once, 100 more a second later, against the fake's buckets ---
v = fb.ngv_vector(1)
r = Run(start(900000) + [cb(v)] * 300 + ["T 2000000"] + [cb(v)] * 100 + ["T 6100000"], name="rate limit")
n_fw = len(detector(r))
st = [parse_stats(s) for s in stats_of(r)]
board, _ = fake()
clock[0] = 1.0
board.ngv_restart("CAND")
for _ in range(300):
    board.ngv_hear(v, 180)
clock[0] = 2.0
for _ in range(100):
    board.ngv_hear(v, 180)
c = board.ngv_counts
check("rate limit: the firmware forwards %d of 400, the fake %d, 150 (100 at once, 50 a second after)"
      % (n_fw, c["forwarded"]), n_fw == c["forwarded"] == 150)
check("rate limit: the stats count %s rate-limited and %s forwarded, the fake %d and %d"
      % (st[-1]["rate_limited"] if st else None, st[-1]["forwarded"] if st else None, c["rate_limited"], c["forwarded"]),
      len(st) == 2 and st[-1]["rate_limited"] == c["rate_limited"] and st[-1]["forwarded"] == n_fw)

# --- the record bucket holds at most 100: one candidate, 6 s without any, then 300 at once. Short ones (30 octets),
# so that neither the byte bucket nor the ring buffer would stop them first (the buckets start at the first callback)
v5 = fb.ngv_vector(5)
r = Run(start(900000) + [cb(v5), "T 7000000"] + [cb(v5)] * 300 + ["T 7100000", "T 12000000", "T 12100000"],
        name="record bucket cap")
n_fw = len(detector(r))
st = [parse_stats(s) for s in stats_of(r)]
board, _ = fake()
clock[0] = 1.0
board.ngv_restart("CAND")
board.ngv_hear(v5, 180)
clock[0] = 7.0
for _ in range(300):
    board.ngv_hear(v5, 180)
check("record bucket: 1, then after 6 s 300 at once: the firmware forwards %d, the fake %d, 1 + 100 (the burst)"
      % (n_fw, board.ngv_counts["forwarded"]), n_fw == board.ngv_counts["forwarded"] == 101)
check("record bucket: the last stats record (of %d, at %s) counts %s rate-limited and %s ring full, the fake %d and 0"
      % (len(st), [rec_time(s) - EPOCH for s in stats_of(r)], st[-1]["rate_limited"] if st else None,
         st[-1]["ring_full"] if st else None, board.ngv_counts["rate_limited"]),
      len(st) >= 2 and (st[-1]["rate_limited"], st[-1]["ring_full"]) == (board.ngv_counts["rate_limited"], 0) == (200, 0))

# --- the byte bucket (64 KiB/s, bursts of 64 KiB): long frames, so that it binds before the record bucket ---
def by_time(recs):
    out = {}
    for x in recs:
        out[rec_time(x) - EPOCH] = out.get(rec_time(x) - EPOCH, 0) + 1
    return [out[k] for k in sorted(out)]


for mode, length, phases, want in (("ALL", 4095, ((2.0, 20), (3.0, 20), (3.5, 20)), [15, 15, 8]),
                                   ("CAND", 1500, ((2.0, 60), (3.0, 60)), [40, 40])):
    big = fb.NgvHeard("L%d" % length, fb.WIFI_PKT_DATA, fb.RATE_3M, length, head + bytes(length - 7))
    cmds = start(1000000, "START %d ab12 NGV=%s" % (EPOCH, mode))
    for t, k in phases:
        cmds += ["T %d" % (t * 1000000)] + [cb(big)] * k
    r = Run(cmds + ["T 6100000"], name="byte bucket %s" % mode)
    got = by_time(detector(r))
    st = [parse_stats(s) for s in stats_of(r)]
    board, _ = fake()
    clock[0] = 1.1
    board.ngv_restart(mode)
    fake_got = []
    for t, k in phases:
        clock[0] = t
        before = board.ngv_counts["forwarded"]
        for _ in range(k):
            board.ngv_hear(big, 180)
        fake_got.append(board.ngv_counts["forwarded"] - before)
    c = board.ngv_counts
    check("byte bucket, %s, %d-octet frames, %s at once: the firmware forwards %s, the fake %s, %s"
          % (mode, length, " then ".join("%d at %.1f s" % (k, t) for t, k in phases), got, fake_got, want),
          got == fake_got == want)
    check("byte bucket, %s: the stats count %s rate-limited, %s forwarded, ring full %s; the fake %d and %d"
          % (mode, st[-1]["rate_limited"] if st else None, st[-1]["forwarded"] if st else None,
             st[-1]["ring_full"] if st else None, c["rate_limited"], c["forwarded"]),
          len(st) == 2 and (st[-1]["rate_limited"], st[-1]["forwarded"], st[-1]["ring_full"])
          == (c["rate_limited"], c["forwarded"], 0))

# --- a full ring buffer ---
r = Run(start(1000000, "START %d ab12 NGV=ALL" % EPOCH) + ["FULL 1", cb(v), cb(v), "FULL 0", cb(v), "T 6100000"])
st = [parse_stats(s) for s in stats_of(r)]
check("ring buffer full: 2 counted, nothing queued, and the next forwarded", len(detector(r)) == 1 and len(st) == 2
      and (st[1]["ring_full"], st[1]["forwarded"], st[1]["rate_limited"]) == (2, 1, 0), repr(st[1:]))
# A record the ring buffer refuses costs no token: 150 refused at once (more than the burst of 100), then 100 more at
# the same time all go out. The fake board has no ring buffer; its buckets are spent only on a record sent, the same.
r = Run(start(1000000) + ["FULL 1"] + [cb(v5)] * 150 + ["FULL 0"] + [cb(v5)] * 100 + ["T 6100000"],
        name="ring full, no token")
st = [parse_stats(s) for s in stats_of(r)]
check("ring buffer full through 150 candidates at once: no token spent, the 100 after it all forwarded",
      len(detector(r)) == 100 and len(st) == 2
      and (st[1]["ring_full"], st[1]["forwarded"], st[1]["rate_limited"]) == (150, 100, 0),
      "%d records, %r" % (len(detector(r)), st[1:]))

# --- CAND's rule at its edges: 6 octets at 3 Mb/s are no candidate, 7 are, and 4.5 Mb/s is not 3 ---
edges = [fb.NgvHeard("E6", fb.WIFI_PKT_DATA, fb.RATE_3M, 6, head[:6]),
         fb.NgvHeard("E7", fb.WIFI_PKT_DATA, fb.RATE_3M, 7, head),
         fb.NgvHeard("E4.5", fb.WIFI_PKT_DATA, 0x0F, 30, head + bytes(23))]
r = Run(start(1000000) + [cb(h) for h in edges])
recs = detector(r)
check("CAND: of 6 and 7 octets at 3 Mb/s and 30 at 4.5 Mb/s only the 7 are a candidate, as the fake decides",
      [h.name for h in edges if h.candidate] == ["E7"] and len(recs) == 1
      and recs[0][16:] == fb.ngv_record(edges[1], "CAND", 2, 5900)[0], repr(recs))

# --- the radiotap Rate of each L-SIG rate code at half rate (the phy tells other_rate from candidate by it) ---
RATES = ((0x0B, 6), (0x0F, 9), (0x0A, 12), (0x0E, 18), (0x09, 24), (0x0D, 36), (0x08, 48), (0x0C, 54), (0x03, 0))
rated = [fb.NgvHeard("R%02x" % code, fb.WIFI_PKT_DATA, code, 30, head + bytes(23)) for code, _ in RATES]
r = Run(start(1000000, "START %d ab12 NGV=ALL" % EPOCH) + ["T 2000000"] + [cb(h) for h in rated], name="rate codes")
recs = detector(r)
check("ALL, the 8 rate codes and one that is none: 9 forwarded", len(recs) == len(RATES), "%d" % len(recs))
for seq, ((code, want500k), h, rec) in enumerate(zip(RATES, rated, recs), 1):
    data = fb.ngv_record(h, "ALL", seq, 5900)[0]
    check("ALL, rate code 0x%02x: radiotap Rate %d (%s Mb/s), the fake's record byte for byte"
          % (code, want500k, want500k / 2), rec[16 + 9] == want500k and data[9] == want500k and rec[16:] == data,
          "fw Rate %d, fake %d" % (rec[16 + 9], data[9]))

# --- each stream starts its buckets afresh ---
r = Run(start(1000000) + [cb(v)] * 100 + start(1200000, "START %d ab13 NGV=CAND" % EPOCH) + [cb(v)] * 100,
        name="buckets per stream")
board, _ = fake()
counts = []
for t in (1.1, 1.3):
    clock[0] = t
    board.ngv_restart("CAND")
    for _ in range(100):
        board.ngv_hear(v, 180)
    counts.append(board.ngv_counts["forwarded"])
check("a new START fills both buckets again: 100 forwarded in each stream, as the fake does (%s)" % counts,
      len(detector(r)) == 200 and counts == [100, 100], "%d" % len(detector(r)))

# --- each stream starts its counters and last-callback fields afresh: START #2's first stats record says 0 ---
# The first stream forwards a cut record too (T1), so that every counter, truncated among them, is above 0 before
cyc = list(fb.ngv_heard(180, 0)) + [short[0]]
r = Run(start(1000000, "START %d ab12 NGV=ALL" % EPOCH) + ["T 2000000"] + [cb(h) for h in cyc]
        + start(3000000, "START %d ab13 NGV=CAND" % EPOCH) + ["T 10000000"], name="stats per stream")
st = stats_of(r)
board, _ = fake()
clock[0] = 1.1
board.ngv_restart("ALL")
clock[0] = 2.0
for h in cyc:
    board.ngv_hear(h, 180)
check("the first stream (the fake's count of it) ends with truncated 1 and forwarded 6",
      (board.ngv_counts["truncated"], board.ngv_counts["forwarded"]) == (1, 6), repr(board.ngv_counts))
clock[0] = 3.1
board.ngv_restart("CAND")
want = fb.ngv_stats_record("CAND", board.ngv_counts, 5900, 3100, board.ngv_last)
check("a new START: its first stats record has every counter and last field 0, the fake's (fb.ngv_restart)",
      len(st) == 3 and st[1][16:] == want and all(parse_stats(st[1])[k] == 0 for k in fb.NGV_COUNTERS)
      and len(detector(r)) == 6, "%s, fw %s fake %s" % (len(st), st[1][16:].hex() if len(st) > 1 else "-", want.hex()))
check("... and its UART0 line says the same", "NGV CAND since START: seen 0 (errored 0, misc 0, candidates 0) | passed "
      "on 0 | rate-limited 0, buffer full 0, truncated 0 | last: rx_state 0x00 rate 0x00 format 0 type 0 sig_len 0 "
      "dump_len 0 block 0 | filter 0x0000007f" in r.logs(), repr([x for x in r.logs() if x.startswith("NGV")]))

# --- what the ring buffer holds when the writer takes a START belongs to the stream before, and is dropped ---
r = Run(["T 1000000", start(0, "START %d ab12 NGV=CAND" % EPOCH)[1], "CBQ " + cb(GOOD, rssi=-70)[3:],
         "CBQ " + cb(GOOD, rssi=-70)[3:], "T 1100000"])
check("START: the frame the writer was handed goes out, the one still queued is dropped, then the marker",
      len(r.kind("ITEM")) == 2 and [record_kind(x) for x in r.records()] == ["frame", "stats"]
      and len(r.markers()) == 2 and r.usb()[1:3] == [r.records()[0], r.markers()[1] + global_header(147)],
      repr([record_kind(x) for x in r.records()]))

# --- the detector off: no word, NGV=OFF, another radio; good frames go on ---
heards = [fb.ngv_vector(i) for i in fb.NGV_5900] + list(fb.NGV_GARBAGE)
for boot, build, line in (("its", "c5", "START %d ab12" % EPOCH), ("its", "c5", "START %d ab12 NGV=OFF" % EPOCH),
                          ("wifi", "c5", "START %d ab12 NGV=ALL" % EPOCH), ("its", "s3", "START %d ab12 NGV=ALL" % EPOCH),
                          ("its", "c5", None)):
    pre = start(1000000, line) if line else ["T 1100000"]
    r = Run(pre + [cb(h) for h in heards] + [cb(GOOD, rssi=-70), "T 12000000"], boot=boot, build=build)
    recs = r.records()
    its = boot == "its" and build == "c5"
    check("%s %s, %s: no detector record, no stats, the good frame goes on" % (build, boot, line or "boot's stream"),
          len(recs) == 1 and (good_record_ok(recs[0]) if its else record_kind(recs[0]) == "frame")
          and len(r.kind("ITEM")) == 1 and not any(" since START: " in x for x in r.logs()),
          repr([record_kind(x) for x in recs]))
r = Run(start(1000000, "START %d ab12 NGV=ALL" % EPOCH) + [cb(GOOD, rssi=-70)])
check("ALL: a good frame takes the normal path", [record_kind(x) for x in r.records()] == ["stats", "frame"]
      and good_record_ok(r.records()[1]), repr(r.records()))

# --- good frames at the edges of the normal path: only an FCS, the longest (11454 octets without it), one more ---
fcs_only, longest, too_long = (fb.NgvHeard("good%d" % n, fb.WIFI_PKT_DATA, 0x0B, n, bytes(i & 0xFF for i in range(n)),
                                           rx_state=0) for n in (4, 11458, 11459))
r = Run(["T 1100000", cb(fcs_only, rssi=-70), cb(longest, rssi=-70), cb(too_long, rssi=-70), "T 12000000"])
recs = r.records()
check("good frames of 4, 11458 and 11459 octets (FCS counted): one record, of the 11454 the longest holds",
      len(recs) == 1 and record_kind(recs[0]) == "frame" and recs[0][16 + 16:] == longest.frame[:-4]
      and struct.unpack_from("<II", recs[0], 8) == (16 + 11454, 16 + 11454), repr([len(x) for x in recs]))
check("... and the UART0 capture line counts 1 captured and 1 oversize",
      any("| captured 1 | dropped: buffer 0, usb 0, oversize 1" in x for x in r.logs()),
      repr([x for x in r.logs() if "captured" in x]))

# --- the writer's guard: a detector record queued while the detector is off is dropped ---
det = (b"\0" * 16 + fb.ngv_record(fb.ngv_vector(0), "CAND", 1, 5900)[0]).hex()
good = (struct.pack("<qII", 1000, 112, 112) + fb.its_radiotap(180, 0) + GOOD.frame[:96]).hex()
r = Run(["T 1000000", "PUT " + det, "PUT " + good])
check("writer guard: ITS-G5 with the detector off drops a detector record and keeps a good one",
      [record_kind(x) for x in r.records()] == ["frame"], repr(r.records()))
# Flags 0x40 alone: a metadata-only record (G3) and a cut one (T1)
meta = (bytes(16) + fb.ngv_record(fb.NGV_GARBAGE[2], "ALL", 1, 5900)[0]).hex()
cut = (bytes(16) + fb.ngv_record(short[0], "ALL", 2, 5900)[0]).hex()
r = Run(["T 1000000", "PUT " + meta, "PUT " + cut, "PUT " + good])
check("writer guard: with the detector off a metadata-only record and a cut one (Flags 0x%02x, 0x%02x) are dropped "
      "too" % (bytes.fromhex(meta)[24], bytes.fromhex(cut)[24]),
      [record_kind(x) for x in r.records()] == ["frame"] and bytes.fromhex(meta)[24] == bytes.fromhex(cut)[24] == 0x40,
      repr([record_kind(x) for x in r.records()]))
r = Run(start(1000000) + ["PUT " + det])
check("writer guard: with the detector on the record goes out", [record_kind(x) for x in r.records()] == ["stats",
                                                                                                         "errored"])
r = Run(["T 1000000", "PUT " + det], boot="wifi")
check("writer guard: Wi-Fi mode, where byte 24 is not a radiotap Flags field, keeps it", len(r.records()) == 1)

# --- START's time: from when its line was read (L1) ---
r = Run(start(5000000) + ["T 5300000", cb(v)])
recs = r.records()
check("L1: START read at 5 s, taken at 5.1 s: the first stats record says epoch + 0.1 s, a frame at 5.3 s epoch + 0.3 s",
      [rec_time(x) - EPOCH for x in recs] == [100000, 300000], repr([rec_time(x) - EPOCH for x in recs]))
r = Run(start(5000000) + start(6000000, "START 0 ab13 NGV=CAND") + ["T 6200000", cb(v)])
recs = r.records()
check("L1: a START without a time keeps the clock the last one set",
      [rec_time(x) - EPOCH for x in recs] == [100000, 1100000, 1200000], repr([rec_time(x) - EPOCH for x in recs]))

# --- the UART0 lines ---
r = Run(start(1000000) + ["T 2000000"] + [cb(h) for h in fb.ngv_heard(180, 0)] + ["T 10000000"])
want = ("NGV CAND since START: seen 5 (errored 5, misc 1, candidates 2) | passed on 2 | rate-limited 0, buffer full "
        "0, truncated 0 | last: rx_state 0x01 rate 0x0b format 1 type 2 sig_len 3 dump_len 0 block %d | filter "
        "0x0000007f" % (64 + len(fb.ngv_heard(180, 0)[-1].frame)))
check("UART0, every 10 s: the NGV line", want in r.logs(), repr([x for x in r.logs() if x.startswith("NGV")]))
check("UART0, every 10 s: the capture line", "ITS-G5 ch 180 of 1 (250 ms) | captured 0 | dropped: buffer 0, usb 0, "
      "oversize 0" in r.logs(), repr(r.logs()[-3:]))
r = Run(start(1000000) + ["USBFAIL 1", "T 6100000", "USBFAIL 0", "T 10000000"])
check("a stats record the port does not take is counted as dropped", any("dropped: buffer 0, usb 1," in x
                                                                          for x in r.logs()), repr(r.logs()[-3:]))

# --- MODE ---
r = Run(["T 1000000", "RX MODE ITS", "RX MODE WIFI", "T 1100000"])
check("MODE WIFI from ITS-G5: promiscuous off, 802.11p off, Wi-Fi stopped, NVS 0, restart",
      r.radio()[7:] == [("PROMISC", "0"), ("PHY11P", "0 0"), ("WIFISTOP", ""), ("NVS", "0"), ("RESTART", "")],
      repr(r.radio()))
r = Run(["T 1000000", "RX MODE ITS", "T 1100000"], build="s3")
check("ESP32-S3: MODE ITS is refused and nothing restarts", "ITS-G5 (802.11p) is not supported on this chip; it has "
      "no 5 GHz radio" in r.logs() and not r.kind("RESTART"), repr(r.logs()))

# --- without control frames: a good control frame stays out in ITS-G5 mode, an errored one goes to the detector ---
ctrl = fb.NgvHeard("C", fb.WIFI_PKT_CTRL, 0x0B, 20, bytes.fromhex("d4000000") + bytes(16), rx_state=0)
bad_ctrl = fb.NgvHeard("C", fb.WIFI_PKT_CTRL, fb.RATE_3M, 30, bytes.fromhex(fb.NGV_VECTORS[5][1]) + bytes(23))
r = Run(start(1000000) + [cb(ctrl), cb(bad_ctrl)], build="noctrl")
check("without control frames: a good one is dropped with the detector on (before it, so not counted as seen), "
      "an errored one forwarded", [record_kind(x) for x in r.records()] == ["stats", "errored"]
      and r.records()[1][16:] == fb.ngv_record(bad_ctrl, "CAND", 1, 5900)[0], repr(r.records()))
r2 = Run(start(1000000) + [cb(ctrl)])
check("with control frames (the default): a good one is recorded with the detector on",
      [record_kind(x) for x in r2.records()] == ["stats", "frame"], repr(r2.records()))

# --- ITS-G5 channels: the even ones 172 to 184 and nothing else, since the PHY tunes to any frequency it is given ---
ITS_MHZ = ["%d" % (5000 + 5 * ch) for ch in range(172, 185, 2)]
for spec in ("173", "170", "186", "171", "185", "172,173"):
    r = Run(["T 1000000", "RX CHANNELS " + spec, "T 3000000"])
    check("ITS-G5: CHANNELS %s is refused, and nothing is tuned" % spec,
          ("cannot use channel list '%s'" % spec) in r.logs()
          and [x for x in r.logs() if x.startswith("scanning")] == ["scanning 1 channel(s): 180"]  # the boot's
          and not [kv for kv in r.radio()[7:] if kv[0] in ("PHY11P", "PHYCH")], repr(r.logs()) + repr(r.radio()[7:]))
for spec in ("172-184", "170-184", "171-183"):
    want = [ch for ch in range(172, 185, 2) if ch >= int(spec[:3]) and ch <= int(spec[4:])]
    r = Run(["T 1000000", "RX CHANNELS " + spec, "T 4000000"])
    tuned = [v for k, v in r.radio()[7:] if k == "PHYCH"]
    check("ITS-G5: CHANNELS %s keeps the even channels in it (%d), and hops only on their frequencies" % (spec, len(want)),
          ("scanning %d channel(s): %s" % (len(want), ",".join(map(str, want)))) in r.logs()
          and tuned and set(tuned) <= set(ITS_MHZ) and not r.kind("PHY11P")[1:],
          repr([x for x in r.logs() if "scanning" in x or "cannot" in x]) + repr(tuned))


# --- the hopper: it moves, in list order, a dwell apart, skips a channel the PHY refuses, and takes DWELL at once ---
def tunes(run, after_us):
    """(time in us, MHz) of every PHYCH from after_us on (the stand-in echoes each T as NOW)"""
    now, out = 0, []
    for k, v in run.lines:
        if k == "NOW":
            now = int(v)
        elif k == "PHYCH" and now >= after_us:
            out.append((now, int(v)))
    return out


def steps(t0_us, t1_us, step_us):
    return ["T %d" % t for t in range(t0_us, t1_us + 1, step_us)]


r = Run(["T 1000000", "RX CHANNELS 172-184"] + steps(1050000, 3000000, 50000))
got = tunes(r, 1000000)
want = [(1000000 + 250000 * i, int(m)) for i, m in enumerate(ITS_MHZ + ITS_MHZ[:1])]
check("hopper: CHANNELS 172-184 tunes all 7 at once and in order, 250 ms apart, then starts again",
      got[:8] == want, repr(got[:9]))
r = Run(["T 1000000", "PHYFAIL 5870", "RX CHANNELS 172,174,176"] + steps(1050000, 2000000, 50000))
got = [m for _, m in tunes(r, 1000000)]
check("hopper: a channel the PHY refuses (174) is tried once, the next one tuned in its place, then skipped",
      got == [5860, 5870, 5880, 5860, 5880, 5860] and any("channel 174 not set" in x for x in r.logs()), repr(got))
for bad in ("19", "60001", "500x", ""):
    r = Run(["T 1000000", "RX DWELL %s" % bad, "T 10000000"])
    check("DWELL %r is refused and the dwell stays 250 ms" % bad,
          any(x.startswith("DWELL needs a time in ms between 20 and 60000") for x in r.logs())
          and any("ITS-G5 ch 180 of 1 (250 ms)" in x for x in r.logs()), repr(r.logs()[-3:]))
r = Run(["T 1000000", "RX CHANNELS 172,174", "T 1100000", "RX DWELL 500"] + steps(1150000, 2300000, 50000))
got = tunes(r, 1000000)
check("DWELL 500 on a list of 2: the next channel at once, then every 500 ms",
      got == [(1000000, 5860), (1100000, 5870), (1600000, 5860), (2100000, 5870)]
      and "dwell time 500 ms" in r.logs(), repr(got))
r = Run(["T 1000000", "RX CHANNELS 180", "T 1100000", "RX CHANNELS 180", "T 1200000", "T 3000000"])
check("CHANNELS 180 resent on the lock in place: nothing logged, nothing tuned",
      [x for x in r.logs() if x.startswith("scanning")] == ["scanning 1 channel(s): 180"]
      and not [kv for kv in r.radio()[7:] if kv[0] == "PHYCH"], repr(r.logs()) + repr(r.radio()[7:]))

# --- START's time must be all digits ---
r = Run(start(5000000) + start(6000000, "START 5000000x ab13 NGV=CAND") + ["T 6200000", cb(v)])
recs = r.records()
check("L1: a START whose time has trailing characters keeps the clock the last one set",
      [rec_time(x) - EPOCH for x in recs] == [100000, 1100000, 1200000], repr([rec_time(x) - EPOCH for x in recs]))

# --- the UART0 capture line counts good frames lost to a full ring buffer and to the port ---
r = Run(["T 1100000", "FULL 1", cb(GOOD, rssi=-70), "FULL 0", "T 10000000"])
check("a good frame the ring buffer refuses is counted: dropped: buffer 1",
      any("| captured 0 | dropped: buffer 1, usb 0," in x for x in r.logs()), repr(r.logs()[-3:]))
r = Run(["T 1100000", "USBFAIL 1", cb(GOOD, rssi=-70), "T 1300000", "USBFAIL 0", "T 10000000"])
check("a good frame the port does not take is counted: usb 1 (the detector off, so no stats record)",
      any("dropped: buffer 0, usb 1," in x for x in r.logs()) and not stats_of(r), repr(r.logs()[-3:]))

# --- a refused record costs no byte token either: 16 long ones refused, then the 15 the byte burst holds ---
big = fb.NgvHeard("L4095", fb.WIFI_PKT_DATA, fb.RATE_3M, 4095, head + bytes(4088))
r = Run(start(1000000, "START %d ab12 NGV=ALL" % EPOCH) + ["T 2000000", "FULL 1"] + [cb(big)] * 16 + ["FULL 0"]
        + [cb(big)] * 15 + ["T 6100000"], name="ring full, no byte token")
st = [parse_stats(s) for s in stats_of(r)]
check("ring buffer full through 16 records of 4095 octets: no byte token spent, the 15 after them all forwarded",
      len(detector(r)) == 15 and len(st) == 2
      and (st[1]["ring_full"], st[1]["forwarded"], st[1]["rate_limited"]) == (16, 15, 0),
      "%d records, %r" % (len(detector(r)), st[1:]))

# --- a MISC callback with rx_state 0 is misc, not errored, as the fake counts it ---
misc0 = fb.NgvHeard("M0", fb.WIFI_PKT_MISC, fb.RATE_3M, 57, b"", rx_state=0)
cyc = [misc0, fb.ngv_vector(1)]
r = Run(start(1000000, "START %d ab12 NGV=ALL" % EPOCH) + ["T 2000000"] + [cb(h) for h in cyc] + ["T 6100000"],
        name="misc, rx_state 0")
st = stats_of(r)
board, _ = fake()
clock[0] = 1.1
board.ngv_restart("ALL")
clock[0] = 2.0
for h in cyc:
    board.ngv_hear(h, 180)
c = board.ngv_counts
p = parse_stats(st[1]) if len(st) == 2 else {}
check("MISC with rx_state 0 and an errored frame: seen 2, errored 1, misc 1, the fake's stats record",
      (c["seen"], c["errored"], c["misc"]) == (2, 1, 1) and len(st) == 2
      and (p["seen"], p["errored"], p["misc"]) == (2, 1, 1)
      and st[1][16:] == fb.ngv_stats_record("ALL", c, 5900, 6100, board.ngv_last), repr(p))

print("%d PASS, %d FAIL" % (passed, failed))
print("firmware: ALL OK" if failed == 0 else "firmware: %d FAILED" % failed)
sys.exit(1 if failed else 0)
