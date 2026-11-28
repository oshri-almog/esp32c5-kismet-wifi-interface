#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""
compare_capture.py - after the cabled test: what the ESP32-C5 really received, checked byte for byte
against the frames the HackRF sent.  Pure Python 3, no packages.  It only reads files.

    python compare_capture.py SENT.pcap CAPTURE [--seconds N]

SENT.pcap   its_ch180_scenario_30s.pcap (the MPDUs inside every IQ file of this test), in the folder
            the files were generated into or tools/rf-testgen/vectors/its11p/
CAPTURE     Kismet's pcapng log (Kismet-*.pcapng) or any pcap/pcapng of radiotap (link type 127),
            802.11 (105) or the board's own link type 147 stream

It prints, per transmitter address, how many captured frames equal a sent MPDU (with or without its
FCS), how many distinct sent MPDUs were heard, and every captured frame from the test's stations that
matches nothing (a receive error that passed the FCS check, which should never happen).  Records whose
radiotap Flags carry the bad-FCS bit (0x40: what the NGV detector passes on with ngv=on or all) are
counted apart and not compared.  --seconds is
how long the HackRF played, to turn the counts into a reception ratio (the file sends 40 frames a
second: 20 from 02:1a:2b:3c:4d:5e, 10 from 02:e5:c5:00:00:b1, 10 from fe:38:4c:e0:b8:90).
It reads every record of CAPTURE: for one gain step, give it that step's own pcapng (Kismet
restarted with -T kismet,pcapng before the step) or a cut of it (editcap -A/-B).
"""
import struct
import sys
import zlib
from collections import Counter, defaultdict

STATIONS = {"02:1a:2b:3c:4d:5e": 20.0, "02:e5:c5:00:00:b1": 10.0, "fe:38:4c:e0:b8:90": 10.0}


def records(path):
    d = open(path, "rb").read()
    if d[:4] == b"\x0a\x0d\x0d\x0a":
        off, e, lts = 0, "<", []
        while off + 12 <= len(d):
            bt = struct.unpack_from(e + "I", d, off)[0]
            if bt == 0x0A0D0D0A:
                e = "<" if d[off + 8:off + 12] == b"\x4d\x3c\x2b\x1a" else ">"
                lts = []
            bl = struct.unpack_from(e + "I", d, off + 4)[0]
            if bl < 12:
                break
            body = d[off + 8:off + bl - 4]
            if bt == 1:
                lts.append(struct.unpack_from(e + "H", body, 0)[0])
            elif bt == 6:
                iid, _h, _l, cap, _o = struct.unpack_from(e + "IIIII", body, 0)
                yield (lts[iid] if iid < len(lts) else 0), body[20:20 + cap]
            elif bt == 3:
                yield (lts[0] if lts else 0), body[4:]
            off += bl
        return
    e = "<" if struct.unpack_from("<I", d, 0)[0] in (0xA1B2C3D4, 0xA1B23C4D) else ">"
    lt = struct.unpack_from(e + "I", d, 20)[0] & 0x0FFFFFFF
    off = 24
    while off + 16 <= len(d):
        incl = struct.unpack_from(e + "I", d, off + 8)[0]
        yield lt, d[off + 16:off + 16 + incl]
        off += 16 + incl


def dot11(lt, rec):
    if lt in (127, 147) and len(rec) >= 8 and rec[0] == 0:
        return rec[struct.unpack_from("<H", rec, 2)[0]:]
    if lt == 105:
        return rec
    return None


def fcs_failed(lt, rec):
    """True for a radiotap record whose Flags field has the bad-FCS bit (0x40): a frame received with
    errors, such as the NGV detector's records (ngv=on or all).  Such a record is not compared."""
    if lt not in (127, 147) or len(rec) < 8 or rec[0] != 0:
        return False
    hlen = struct.unpack_from("<H", rec, 2)[0]
    present = struct.unpack_from("<I", rec, 4)[0]
    off, word = 8, present
    while word & 0x80000000 and off + 4 <= hlen:      # extended presence bitmaps
        word = struct.unpack_from("<I", rec, off)[0]
        off += 4
    if not present & 0x2:                             # no Flags field
        return False
    if present & 0x1:                                 # TSFT first: 8 octets, aligned to 8
        off = (off + 7) & ~7
        off += 8
    return off < hlen and bool(rec[off] & 0x40)


def mac(b):
    return ":".join("%02x" % x for x in b)


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    secs = None
    if "--seconds" in sys.argv:
        secs = float(sys.argv[sys.argv.index("--seconds") + 1])
    sent = [f for lt, r in records(sys.argv[1]) for f in [dot11(lt, r)] if f]
    want = {}
    for i, f in enumerate(sent):
        want[f] = i
        want[f + struct.pack("<I", zlib.crc32(f) & 0xFFFFFFFF)] = i
    heard = defaultdict(set)
    count = Counter()
    bad = []
    total = 0
    fcs_bad = Counter()
    for lt, r in records(sys.argv[2]):
        f = dot11(lt, r)
        if not f or len(f) < 16:
            continue
        ta = mac(f[10:16])
        if ta not in STATIONS:
            continue
        if fcs_failed(lt, r):
            fcs_bad[ta] += 1
            continue
        total += 1
        if f in want:
            count[ta] += 1
            heard[ta].add(want[f])
        else:
            bad.append((ta, len(f)))
    print("sent: %d distinct MPDUs in %s" % (len(sent), sys.argv[1]))
    print("captured frames from the test's 3 stations: %d" % total)
    for ta, rate in STATIONS.items():
        line = "  %s: %5d frames equal to a sent MPDU, %4d distinct" % (ta, count[ta], len(heard[ta]))
        if secs:
            line += ", %.1f %% of the %d it sent in %.0f s" % (100.0 * count[ta] / (rate * secs), rate * secs, secs)
        print(line)
    print("FCS-failed records from those stations (radiotap bad-FCS flag, NGV detector), not compared: %d"
          % sum(fcs_bad.values()))
    print("captured frames from those stations that match no sent MPDU: %d" % len(bad))
    for ta, n in bad[:20]:
        print("    %s, %d octets" % (ta, n))
    print("RESULT: %s" % ("byte-exact" if not bad and total else ("NO FRAMES" if not total else "MISMATCHES")))


if __name__ == "__main__":
    main()
