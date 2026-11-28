#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""
End-to-end check of a generated HackRF file with gr-ieee802-11 (external program, see gr_oracle_rx.py):

    python tools/gr_check_iqfile.py cut  $NGV_OUT/mixed 2.0 $WORK/gr/mixed2s  # first 2 s of NAME.cs8 ->
                                                                            # 10 MS/s cf32 (+ expected)
    (container) python /w/tools/gr_oracle_rx.py /w/work/gr/mixed2s.cf32 /w/work/gr/mixed2s.gr.json
    python tools/gr_check_iqfile.py compare $WORK/gr/mixed2s

NGV_OUT is the folder make_outputs.py --out wrote, WORK a work folder outside the repository; in the
container /w/work is WORK and /w/tools this folder (README.md section 4 has the docker command).

Only meaningful for files centred on the 10 MHz channel (ngv10_*, mixed).
"""
import json
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
from ngv import iqio, ngv_as_11p as a11   # noqa: E402


def cut(base, seconds, out):
    seconds = float(seconds)
    n = int(seconds * 20e6)
    raw = np.fromfile(base + ".cs8", np.int8, count=2 * n).astype(np.float64)
    y = (raw[0::2] + 1j * raw[1::2]) / 127.0
    y10 = iqio.decim2(y)
    y10 = y10 + 1e-4 * (np.random.default_rng(1).standard_normal(len(y10)) +
                        1j * np.random.default_rng(2).standard_normal(len(y10)))
    iq = np.empty(2 * len(y10), np.float32)
    iq[0::2] = y10.real
    iq[1::2] = y10.imag
    iq.tofile(out + ".cf32")
    lt, recs = iqio.read_pcap(base + ".expected_11p.pcap")
    meta = json.load(open(base + ".json"))["burst_list"]
    exp = []
    for (ts, rec), b in zip(recs, meta):
        if b["time_s"] > seconds - 0.012:
            break
        rlen = rec[2] | (rec[3] << 8)
        exp.append({"format": b["format"], "psdu": rec[rlen:].hex(), "time_s": b["time_s"]})
    json.dump(exp, open(out + ".expected.json", "w"), indent=1)
    print("cut %.1f s, %d bursts expected" % (seconds, len(exp)))


def compare(out, grfile=None):
    """Match by content: every expected frame carries its own sequence number, so a legacy frame is
    found when gr printed exactly its octets, an NGV burst when gr printed a PSDU of its LENGTH with
    the same first 7 octets.  gr's own extra decodes (restarts inside NGV PPDUs) are counted apart."""
    exp = json.load(open(out + ".expected.json"))
    gr = json.load(open(grfile or (out + ".gr.json")))["frames"]
    gps = [bytes.fromhex(g["psdu"]) for g in gr]
    used = set()
    rows = []
    for e in exp:
        want = bytes.fromhex(e["psdu"])
        hit = None
        for j, gp in enumerate(gps):
            if j in used or len(gp) != len(want):
                continue
            if (e["format"] == "NGV" and gp[:7] == want[:7]) or (e["format"] != "NGV" and gp == want):
                hit = j
                break
        if hit is None:
            rows.append({"format": e["format"], "time_s": e["time_s"], "found": False})
            continue
        used.add(hit)
        r = {"format": e["format"], "time_s": e["time_s"], "found": True}
        if e["format"] == "NGV":
            sig = a11.ngv_signature(gps[hit])
            r["signature"] = None if sig is None else [sig["bw"], sig["mcs"], sig["ltf"], sig["midamble"]]
        rows.append(r)
    s = {"bursts": len(exp), "gr_psdus": len(gr), "gr_extra_psdus": len(gr) - len(used),
         "ngv_found_prefix_equal": sum(1 for r in rows if r["found"] and r["format"] == "NGV"),
         "ngv_total": sum(1 for e in exp if e["format"] == "NGV"),
         "legacy_found_exact": sum(1 for r in rows if r["found"] and r["format"] != "NGV"),
         "legacy_total": sum(1 for e in exp if e["format"] != "NGV"),
         "ngv_signature_ok": sum(1 for r in rows if r.get("signature")), "rows": rows}
    json.dump(s, open(out + ".compare.json", "w"), indent=1)
    print({k: v for k, v in s.items() if k != "rows"})


if __name__ == "__main__":
    {"cut": cut, "compare": compare}[sys.argv[1]](*sys.argv[2:])
