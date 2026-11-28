#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""
make_its_pcap.py - builds the DLT 127 (radiotap + 802.11, no FCS) pcaps that its11p_iq.py turns into IQ:

  scenario  CAMs and DENMs of 3 fictitious ITS stations on channel 180, each at 10 Hz, for N seconds
  vectors   the repo's three ITS-G5 test frames (CAM, DENM, signed CAM) and long 802.11 OCB data frames
  single    one CAM

The ITS frames are the ones of the repo's tools/fake_board.py (ITS_CAM, ITS_DENM with its speed fix,
ITS_CAM_SIGNED, and its its_vehicle() for another vehicle), copied here byte for byte; --repo checks
the copies against that file, Duration/ID included (DURATION_ID: the signed CAM's is 0 here, 2 in the
fake board, on purpose).  Per frame only what a real station changes is changed: the 802.11
sequence number (Kismet drops a frame identical to one of its last 1024 as a duplicate), and in the
unsecured CAMs the GeoNetworking timestamp and the CAM generationDeltaTime (= timestamp mod 65536,
ETSI EN 302 637-2).  The signed CAM keeps every signed byte, so its signature stays valid.

Usage:
  python3 make_its_pcap.py scenario OUT.pcap [--seconds 30] [--repo REPO]
  python3 make_its_pcap.py vectors  OUT.pcap
  python3 make_its_pcap.py single   OUT.pcap
"""

import argparse
import os
import random
import re
import struct
import sys

# --- copied from tools/fake_board.py (lines 228-251 and 253-260 of the working tree of 2026-11-23)
ITS_CAM = bytes.fromhex(
    "08000000ffffffffffff021a2b3c4d5effffffffffffc0abaaaa0300000089471100050120500280002f0100"
    "1400021a2b3c4d5e425b1988131fd40814bb4810856d0384333fa00007d1000002020012d687198840591897a"
    "11000a3420258190708318f9e00384122b68402c08a8333ffe1fffa010000")
_DENM = bytearray.fromhex(
    "08000000ffffffffffff021a2b3c4d5effffffffffffd0abaaaa0300000089471100050a2040818000340a0000"
    "0000001400021a2b3c4d5e425b19ec131fd40814bb481080000384131fd40814bb481003e800000000000007d2"
    "000002010012d687c700096b43800094e84b633d853a12d8cf648c4bd0880051a1012c0c838418c7cf8000781412f0000000")
struct.pack_into(">H", _DENM, 68, 0x856D)        # fake_board.py line 240: the speed set to the CAM's
ITS_DENM = bytes(_DENM)
ITS_CAM_SIGNED = bytes.fromhex(
    "88000000fffffffffffffe384ce0b890ffffffffffff30122300aaaa030000008947120005010381004003805620"
    "500280003201001400fe384ce0b890bf6b33441f45284006640c7081ae03bd0000a00007d1000002024ce0b890357"
    "1005a9d4225ee35bbfc824a2446d835a354583be121008302968aaf33f081fe9a103fa01419804001240001c80bbac"
    "916ae8101018003008056dfd6d627a362dc108300000000001ddff7b58400a8010280012481040301000080012581"
    "050401901a258080820427bb27c998c1eca2b10e7107980244518b3c50a3a327b5b190d090f1451f3d808083c2f3ca"
    "ebc7fa35945c030a5ae01a417adf6dffd541ccd2d92bfeb63dc15689cbd6b8e32bd5e866d9faa2fe5595e2dbb9be3e9"
    "65a7094258b4a249dfb758a078082f44cc3c3b10cf77cd90c40fee73040ad0bb4f834558137a6968178e0530906f74f"
    "14434688296e22febb6f8e21ad517eb0819a39f2aad33751f3abdedd69feaf")


def its_vehicle(mac, station_id):
    """fake_board.py its_vehicle(): the unsecured CAM from another vehicle"""
    frame = bytearray(ITS_CAM)
    frame[10:16] = mac            # 802.11 address 2
    frame[46:52] = mac            # GN_ADDR's MAC in the source position vector
    struct.pack_into(">I", frame, 78, station_id)   # ItsPduHeader stationID
    return bytes(frame)


# Offsets in the unsecured frames (24-byte 802.11 header, 8 LLC/SNAP, GN basic 4 + common 8, SHB long
# position vector from 44: GN_ADDR 8, TST 4 at 52, ...; BTP-B at 72; CAM at 76: protocolVersion,
# messageID, stationID (78-81), generationDeltaTime (82-83))
OFF_SEQ, OFF_GN_TST, OFF_CAM_GDT = 22, 52, 82


# The one deliberate difference from tools/fake_board.py: the fake board sends the signed CAM with
# Duration/ID 2 (fe:38:4c:e0:b8:90 stands for an 802.11bd station there, IEEE 802.11-2024 31.2.1), while
# the 802.11p RF files keep the vector's 0, so that all three stations are Release 1 ones; the Release 2
# check of the cabled test is the NGV set's mixed file (Guide-Cabled-RF-Test, section 10).
# name -> (Duration/ID here, Duration/ID in fake_board.py)
DURATION_ID = {"ITS_CAM": (0, 0), "ITS_DENM": (0, 0), "ITS_CAM_SIGNED": (0, 2)}
_DURATION_OVERRIDE = re.compile(r'^(\w+) = \1\[:2\] \+ struct\.pack\("<H", (\d+)\) \+ \1\[4:\]\s*$')


def check_repo(repo):
    """The copies here against REPO/tools/fake_board.py, byte for byte, the Duration/ID octets included:
    each vector as fake_board.py finally sends it (its fromhex text, then the DENM's speed fix and any
    Duration/ID override line) must equal the copy here but for DURATION_ID's deliberate difference."""
    path = os.path.join(repo, "tools", "fake_board.py")
    t = open(path, encoding="utf-8").read()
    for name, ours in (("ITS_CAM", ITS_CAM), ("ITS_DENM", ITS_DENM), ("ITS_CAM_SIGNED", ITS_CAM_SIGNED)):
        m = re.search(name + r" = (?:bytearray|bytes)\.fromhex\(\s*((?:\"[0-9a-f]*\"\s*)+)\)", t)
        if not m:
            sys.exit("%s not found in %s" % (name, path))
        hexs = "".join(re.findall(r"\"([0-9a-f]*)\"", m.group(1)))
        ref = bytearray.fromhex(hexs)
        if name == "ITS_DENM":
            struct.pack_into(">H", ref, 68, 0x856D)
        # every later line that assigns the name: a Duration/ID override, or (the DENM) bytes(ITS_DENM)
        for line in t[m.end():].splitlines():
            if not line.startswith(name + " ="):
                continue
            o = _DURATION_OVERRIDE.match(line)
            if o:
                struct.pack_into("<H", ref, 2, int(o.group(2)))
            elif line.strip() != "%s = bytes(%s)" % (name, name):
                sys.exit("%s: %s changes %s in a way this check does not know: %r" % (path, name, name, line))
        mine_dur, fake_dur = struct.unpack_from("<H", ours, 2)[0], struct.unpack_from("<H", ref, 2)[0]
        if (mine_dur, fake_dur) != DURATION_ID[name]:
            sys.exit("%s: Duration/ID %d here and %d in %s; expected %d and %d (DURATION_ID)"
                     % ((name, mine_dur, fake_dur, path) + DURATION_ID[name]))
        if bytes(ref[:2] + ref[4:]) != ours[:2] + ours[4:]:
            sys.exit("%s differs from %s" % (name, path))
    print("  vectors equal to %s, but for the signed CAM's Duration/ID: 0 here, %d there (deliberate)"
          % (path, DURATION_ID["ITS_CAM_SIGNED"][1]))


def radiotap(ch=180, rate_500k=12):
    """Like the firmware's ITS-G5 radiotap (fake_board.py its_radiotap): Flags (no FCS), Rate, Channel
    (5000 + 5 ch MHz; 5 GHz, OFDM, half rate), antenna signal and noise."""
    return struct.pack("<BBHIBBHHbb", 0, 0, 16, (1 << 1) | (1 << 2) | (1 << 3) | (1 << 5) | (1 << 6),
                       0, rate_500k, 5000 + 5 * ch, 0x0100 | 0x0040 | 0x4000, -60, -97)


def write_pcap(path, records):
    with open(path, "wb") as f:
        f.write(struct.pack("<IHHiIII", 0xA1B2C3D4, 2, 4, 0, 0, 65535, 127))
        for ts, data in records:
            sec = int(ts)
            usec = int(round((ts - sec) * 1e6))
            if usec >= 1000000:
                sec, usec = sec + 1, usec - 1000000
            f.write(struct.pack("<IIII", sec, usec, len(data), len(data)))
            f.write(data)


def set_seq(frame, seq):
    f = bytearray(frame)
    struct.pack_into("<H", f, OFF_SEQ, (seq & 0xFFF) << 4)
    return bytes(f)


def cam_at(frame, seq, tst_ms):
    f = bytearray(set_seq(frame, seq))
    struct.pack_into(">I", f, OFF_GN_TST, tst_ms & 0xFFFFFFFF)
    struct.pack_into(">H", f, OFF_CAM_GDT, tst_ms & 0xFFFF)
    return bytes(f)


def ocb_data(src, length, seed):
    """An 802.11 OCB data frame (to broadcast, wildcard BSSID) of `length` octets without FCS: LLC/SNAP
    with the local experimental ethertype 0x88B5 and a pseudo-random payload."""
    rnd = random.Random(seed)
    hdr = bytes.fromhex("08000000ffffffffffff") + src + bytes.fromhex("ffffffffffff") + b"\x00\x00"
    llc = bytes.fromhex("aaaa03000000") + b"\x88\xb5"
    body = bytes(rnd.randrange(256) for _ in range(length - len(hdr) - len(llc)))
    return hdr + llc + body


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("kind", choices=["scenario", "vectors", "single"])
    ap.add_argument("out")
    ap.add_argument("--seconds", type=float, default=30.0)
    ap.add_argument("--repo", help="check the copied vectors against REPO/tools/fake_board.py")
    ap.add_argument("--t0", type=float, default=1795430400.0, help="first timestamp (default 2026-11-23 UTC)")
    args = ap.parse_args()
    if args.repo:
        check_repo(args.repo)
    recs = []
    if args.kind == "single":
        recs.append((args.t0, radiotap() + set_seq(ITS_CAM, 1)))
    elif args.kind == "vectors":
        frames = [ITS_CAM, ITS_DENM, ITS_CAM_SIGNED,
                  ocb_data(b"\x02\xe5\xc5\x00\x10\x01", 600, 1),
                  ocb_data(b"\x02\xe5\xc5\x00\x10\x02", 1000, 2),
                  ocb_data(b"\x02\xe5\xc5\x00\x10\x03", 1524, 3)]     # + FCS = 1528, gr-ieee802-11's limit
        for i, fr in enumerate(frames):
            recs.append((args.t0 + 0.01 * i, radiotap() + set_seq(fr, 100 + i)))
    else:
        # Station A: the repo's vehicle 1234567 (02:1a:2b:3c:4d:5e), CAM every 100 ms and its DENM
        #   every 100 ms (a DENM repetition interval of 100 ms), 2 ms after the CAM.
        # Station B: another vehicle, its_vehicle(02:e5:c5:00:00:b1, 0xE5C500B1), CAM every 100 ms.
        # Station C: the signed CAM's station (fe:38:4c:e0:b8:90), every 100 ms, the signed bytes untouched.
        # Their phases in the 100 ms period are 0, 33 and 67 ms, with +-1 ms of jitter.
        cam_b = its_vehicle(b"\x02\xe5\xc5\x00\x00\xb1", 0xE5C500B1)
        rnd = random.Random(180)
        n = int(round(args.seconds * 10))
        seq = {"A": 0, "B": 0, "C": 0}
        tst0 = 600_000_000            # some TimestampIts in ms, mod 2^32
        for k in range(n):
            base = k * 0.1
            jit = lambda: rnd.uniform(-0.001, 0.001)   # noqa: E731
            t_a = base + 0.002 + jit()
            recs.append((t_a, radiotap() + cam_at(ITS_CAM, seq["A"], tst0 + int(round(t_a * 1000)))))
            seq["A"] += 1
            recs.append((t_a + 0.002, radiotap() + set_seq(ITS_DENM, seq["A"])))   # one counter per TA
            seq["A"] += 1
            t_b = base + 0.035 + jit()
            recs.append((t_b, radiotap() + cam_at(cam_b, seq["B"], tst0 + 7 + int(round(t_b * 1000)))))
            seq["B"] += 1
            t_c = base + 0.069 + jit()
            recs.append((t_c, radiotap() + set_seq(ITS_CAM_SIGNED, seq["C"])))
            seq["C"] += 1
        recs = [(args.t0 + t, d) for t, d in sorted(recs, key=lambda r: r[0])]
    write_pcap(args.out, recs)
    print("  wrote %s: %d frames" % (args.out, len(recs)))


if __name__ == "__main__":
    main()
