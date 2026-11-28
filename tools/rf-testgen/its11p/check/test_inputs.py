#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Input-path checks for its11p_iq.py: the same frames as DLT 127 without FCS, DLT 127 with the FCS
flag and FCS, DLT 127 with a wrong FCS flagged bad, DLT 105 with and without FCS, DLT 147 (the
firmware's radiotap stream), big-endian pcap, nanosecond pcap and pcapng must all give the same PSDUs
(MPDU + correct FCS); the CLI must reject a bad rate; --seed random gives seeds 1..127."""
import os
import struct
import subprocess
import sys
import tempfile
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, ".."))
import its11p_iq as g  # noqa: E402
import make_its_pcap as mk  # noqa: E402

FRAMES = [mk.ITS_CAM, mk.ITS_DENM, mk.ITS_CAM_SIGNED]
WANT = [f + struct.pack("<I", zlib.crc32(f) & 0xFFFFFFFF) for f in FRAMES]


def rt(flags):
    # radiotap with TSFT (to exercise the 8-byte alignment), Flags, Rate
    return struct.pack("<BBHI", 0, 0, 8 + 8 + 2, 0b111) + struct.pack("<Q", 123456) + bytes([flags, 12])


def pcap(path, lt, recs, endian="<", nano=False):
    with open(path, "wb") as f:
        f.write(struct.pack(endian + "IHHiIII", 0xA1B23C4D if nano else 0xA1B2C3D4, 2, 4, 0, 0, 65535, lt))
        for i, r in enumerate(recs):
            f.write(struct.pack(endian + "IIII", 1000 + i, 500, len(r), len(r)) + r)


def pcapng(path, lt, recs):
    def block(t, body):
        body += b"\0" * ((4 - len(body) % 4) % 4)
        n = 12 + len(body)
        return struct.pack("<II", t, n) + body + struct.pack("<I", n)
    with open(path, "wb") as f:
        f.write(block(0x0A0D0D0A, struct.pack("<IHHq", 0x1A2B3C4D, 1, 0, -1)))
        f.write(block(1, struct.pack("<HHI", lt, 0, 65535)))
        for i, r in enumerate(recs):
            ts = (1000 + i) * 1000000
            f.write(block(6, struct.pack("<IIIII", 0, ts >> 32, ts & 0xFFFFFFFF, len(r), len(r)) + r))


def main():
    ok = True
    d = tempfile.mkdtemp()
    cases = {
        "dlt127 no FCS": (127, [rt(0) + f for f in FRAMES], {}),
        "dlt127 FCS flag": (127, [rt(0x10) + w for w in WANT], {}),
        "dlt127 bad FCS (recomputed)": (127, [rt(0x10 | 0x40) + f + b"\0\0\0\0" for f in FRAMES], {}),
        "dlt105 no FCS": (105, list(FRAMES), {}),
        "dlt105 FCS": (105, list(WANT), {}),
        "dlt147 radiotap (firmware)": (147, [mk.radiotap() + f for f in FRAMES], {}),
        "dlt127 big-endian": (127, [rt(0) + f for f in FRAMES], {"endian": ">"}),
        "dlt127 nanosecond": (127, [rt(0) + f for f in FRAMES], {"nano": True}),
    }
    for name, (lt, recs, kw) in cases.items():
        p = os.path.join(d, "t.pcap")
        pcap(p, lt, recs, **kw)
        got = [fr for _, fr in g.mpdus_from_capture(p, log=lambda *a: None)]
        good = got == WANT
        ok &= good
        print("%-4s %s" % ("OK" if good else "FAIL", name))
    p = os.path.join(d, "t.pcapng")
    pcapng(p, 127, [rt(0) + f for f in FRAMES])
    got = [fr for _, fr in g.mpdus_from_capture(p, log=lambda *a: None)]
    print("%-4s %s" % ("OK" if got == WANT else "FAIL", "pcapng dlt127"))
    ok &= got == WANT
    r = subprocess.run([sys.executable, "-I", os.path.join(HERE, "..", "its11p_iq.py"), p, "-o",
                        os.path.join(d, "x"), "--rate", "5"], capture_output=True, text=True)
    print("%-4s %s" % ("OK" if r.returncode == 2 else "FAIL", "--rate 5 rejected (%s)" % r.stderr.strip().splitlines()[-1]))
    ok &= r.returncode == 2
    r = subprocess.run([sys.executable, "-I", os.path.join(HERE, "..", "its11p_iq.py"), p, "-o",
                        os.path.join(d, "x"), "--seed", "random", "--repeat", "100", "--formats", "cs8",
                        "--gap-ms", "0.1", "--quiet"], capture_output=True, text=True)
    import json
    seeds = [b["seed"] for b in json.load(open(os.path.join(d, "x.json")))["bursts"]]
    good = r.returncode == 0 and all(1 <= s <= 127 for s in seeds) and len(set(seeds)) > 50
    print("%-4s %s" % ("OK" if good else "FAIL", "--seed random: %d bursts, %d distinct seeds in 1..127" % (len(seeds), len(set(seeds)))))
    ok &= good
    # compare_capture.py: a record with the radiotap bad-FCS flag (the NGV detector's, ngv=on or all) is
    # counted apart and not compared; a frame with a good FCS that matches nothing is still a mismatch
    sent = os.path.join(d, "sent.pcap")
    pcap(sent, 105, list(FRAMES))
    errored = bytearray(FRAMES[0])
    errored[-3] ^= 1
    errored = bytes(errored) + WANT[0][-4:]
    ngv_rt = bytearray(100)                 # the NGV detector's header: Flags at 8, no TSFT
    ngv_rt[2] = 100
    struct.pack_into("<I", ngv_rt, 4, 0x1000006E)
    ngv_rt[8], ngv_rt[9] = 0x50, 12
    cc = os.path.join(HERE, "..", "compare_capture.py")
    for name, extra, want_line, want_n in (
            ("bad-FCS records not compared", [bytes(ngv_rt) + errored, rt(0x50) + errored, rt(0x40) + errored[:-4]],
             "RESULT: byte-exact", "not compared: 3"),
            ("a good-FCS frame that matches nothing", [rt(0x10) + errored], "RESULT: MISMATCHES", "not compared: 0")):
        cap = os.path.join(d, "cap.pcap")
        pcap(cap, 127, [rt(0x10) + w for w in WANT] + [rt(0) + f for f in FRAMES] + extra)
        r = subprocess.run([sys.executable, "-I", cc, sent, cap], capture_output=True, text=True)
        good = r.returncode == 0 and want_line in r.stdout and want_n in r.stdout
        print("%-4s %s" % ("OK" if good else "FAIL", "compare_capture.py: " + name))
        if not good:
            sys.stdout.write(r.stdout + r.stderr)
        ok &= good
    print("ALL OK" if ok else "FAILED")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
