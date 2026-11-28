#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""
Cross-check of the 802.11p-receiver model (ngv/ngv_as_11p.py) against an independent receiver,
gr-ieee802-11, run in a container (tools/gr_oracle_rx.py).

    python tools/gr_oracle_check.py make  $WORK/gr       # writes $WORK/gr/oracle.cf32 + expected.json
    (container) python /w/tools/gr_oracle_rx.py /w/work/gr/oracle.cf32 /w/work/gr/gr.json
    python tools/gr_oracle_check.py compare $WORK/gr     # prints the comparison, writes compare.json

WORK is a work folder outside the repository; in the container /w/work is WORK and /w/tools this
folder (README.md section 4 has the docker command).
"""
import json
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))

from ngv import ngv_as_11p as a11          # noqa: E402
from ngv import ngv_mac, ngv_phy           # noqa: E402
from ngv.legacy import LegacyPpdu          # noqa: E402

CASES = [  # (bw, mcs, ltf, midamble, n_mpdus)
    (10, 0, "2x", 8, 1), (10, 0, "1x", 4, 2), (10, 1, "2x", 16, 1), (10, 3, "2x", 8, 1),
    (10, 5, "1x", 8, 2), (10, 8, "1x", 16, 3), (10, 15, "2x-rep", 8, 1),
    (20, 0, "2x", 8, 1), (20, 4, "1x", 8, 2), (20, 9, "1x", 16, 3), (20, 15, "2x", 4, 1),
]


def make(d):
    os.makedirs(d, exist_ok=True)
    rng = np.random.default_rng(7)
    gap = np.zeros(6000, np.complex128)
    parts, exp = [gap], []
    rx = a11.Rx11p()
    cam = ngv_mac.its_frame("cam", b"\x02\xbd\x00\x00\x00\x01", 0xBD000001)
    seed = 1
    for (bw, mcs, ltf, mid, nm) in CASES:
        mp = [ngv_mac.ngv_mpdu(ngv_mac.its_frame("cam", b"\x02\xbd\x00\x00\x00\x01", 0xBD000001, seq=i))
              for i in range(nm)]
        apep = ngv_mac.build_ampdu(mp, ngv_phy.mcs_params(bw, mcs)["mbps"])
        seed = seed * 37 % 127 + 1
        p = ngv_phy.NgvPpdu(apep, ngv_phy.NgvConfig(bw=bw, mcs=mcs, ltf=ltf, midamble=mid, seed=seed))
        x = p.samples
        if bw == 20:
            x = a11.subchannel_view(np.concatenate([np.zeros(200), x, np.zeros(200)]))
        mine = rx.receive(np.concatenate([gap, x, gap]))
        parts += [x, gap]
        exp.append({"kind": "ngv", "bw": bw, "mcs": mcs, "ltf": ltf, "midamble": mid,
                    "l_length": p.l_length, "ngv_sig": "".join(map(str, p.ngv_sig)),
                    "predicted_prefix": a11.predicted_prefix(p.l_length, p.ngv_sig).hex(),
                    "model_psdu": mine["psdu"].hex()})
    for rate, dur in ((6.0, 2), (3.0, 2), (6.0, 0)):
        f = ngv_mac.non_ngv_10_mpdu(cam, from_ngv_sta=(dur == 2))
        lp = LegacyPpdu(f, rate=rate, seed=0x5D)
        parts += [lp.samples, gap]
        exp.append({"kind": "non_ngv_10", "rate": rate, "duration": dur, "psdu": f.hex()})
    y = np.concatenate(parts)
    y = y + 10 ** (-60 / 20) * (rng.standard_normal(len(y)) + 1j * rng.standard_normal(len(y))) / np.sqrt(2)
    iq = np.empty(2 * len(y), np.float32)
    iq[0::2] = y.real
    iq[1::2] = y.imag
    iq.tofile(os.path.join(d, "oracle.cf32"))
    with open(os.path.join(d, "expected.json"), "w") as f:
        json.dump(exp, f, indent=1)
    print("wrote %d bursts, %.1f ms at 10 MS/s" % (len(exp), len(y) / 1e4))


def compare(d, grname="gr.json"):
    """Match gr's printed PSDUs to the expected bursts by order of appearance and length."""
    exp = json.load(open(os.path.join(d, "expected.json")))
    gr = json.load(open(os.path.join(d, grname)))["frames"]
    rows = []
    gi = 0
    for e in exp:
        want_len = e["l_length"] if e["kind"] == "ngv" else len(bytes.fromhex(e["psdu"]))
        g = None
        for j in range(gi, len(gr)):
            if gr[j]["psdu_size"] == want_len:
                g, gi = gr[j], j + 1
                break
        if g is None:
            rows.append({"kind": e["kind"], "case": {k: e.get(k) for k in ("bw", "mcs", "ltf", "l_length", "rate")},
                         "gr": "no PSDU"})
            continue
        gp = bytes.fromhex(g["psdu"])
        if e["kind"] == "ngv":
            mp = bytes.fromhex(e["model_psdu"])
            pre = bytes.fromhex(e["predicted_prefix"])
            a = np.frombuffer(gp, np.uint8)
            b = np.frombuffer(mp, np.uint8)
            n = min(len(a), len(b))
            sig = a11.ngv_signature(gp)
            rows.append({"kind": "ngv", "bw": e["bw"], "mcs": e["mcs"], "ltf": e["ltf"],
                         "l_length": e["l_length"], "gr_prefix_eq_predicted": gp[:7] == pre,
                         "model_prefix_eq_predicted": mp[:7] == pre,
                         "octets_equal_gr_vs_model": "%d/%d" % (int(np.sum(a[:n] == b[:n])), len(gp)),
                         "first_diff_octet": next((i for i in range(n) if a[i] != b[i]), None),
                         "gr_dropped_bad_fcs": g["dropped_bad_fcs"],
                         "signature_on_gr_output": None if sig is None else
                         {k: sig[k] for k in ("bw", "mcs", "ltf", "midamble", "ldpc_extra")}})
        else:
            rows.append({"kind": e["kind"], "rate": e["rate"], "duration": e["duration"],
                         "gr_equal": gp == bytes.fromhex(e["psdu"]), "gr_dropped_bad_fcs": g["dropped_bad_fcs"],
                         "signature_on_gr_output": a11.ngv_signature(gp) is not None})
    out = os.path.join(d, "compare_" + grname)
    with open(out, "w") as f:
        json.dump({"gr_output": grname, "n_expected": len(exp), "n_gr": len(gr), "rows": rows}, f,
                  indent=1, default=str)
    for r in rows:
        print(r)
    print("gr printed %d PSDUs for %d bursts -> %s" % (len(gr), len(exp), out))


if __name__ == "__main__":
    {"make": make, "compare": compare}[sys.argv[1]](*sys.argv[2:])
