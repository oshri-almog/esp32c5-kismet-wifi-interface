#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""
SELF-CHECK 2, follow-up (host): every burst that gr-ieee802-11 never decoded in a case without heavy
noise (clean, CFO 20 kHz, AWGN 25 dB) is cut out of its file sample for sample, unchanged, and put
alone in a new file with 5 ms of silence before and after; cases.json for gr_batch.py and compare.py.
If those decode, the burst itself was fine and the miss belongs to how the receiver handled the
stream around it.

    python isolate.py WORKDIR(with results.json) OUTDIR
"""
import json
import os
import sys

import numpy as np


def main():
    work, outdir = sys.argv[1], sys.argv[2]
    os.makedirs(outdir, exist_ok=True)
    rows = json.load(open(os.path.join(work, "results.json")))
    cases = []
    for r in rows:
        if r.get("status") == "not run" or not r.get("missed_list") or r["impairment"] == "awgn15":
            continue
        if r["fmt"] != "cf32":
            continue
        gen = json.load(open(r["gen"]))
        x = np.fromfile(r["iq"], np.complex64)
        fs = gen["sample_rate"]
        pad = int(0.005 * fs)
        for item in r["missed_list"]:
            k = int(item[1:item.index("(")])
            b = gen["bursts"][k]
            seg = x[b["start_sample"]:b["start_sample"] + b["n_samples"]]
            y = np.concatenate([np.zeros(pad, np.complex64), seg, np.zeros(pad, np.complex64)])
            name = "iso_%s_b%d" % (r["name"], k)
            base = os.path.join(outdir, name)
            y.tofile(base + ".cf32")
            m = dict(gen, bursts=[dict(b, start_sample=pad, index=0)], total_samples=len(y))
            json.dump(m, open(base + ".json", "w"))
            cases.append({"name": name, "gen": base + ".json", "iq": base + ".cf32", "fmt": "cf32",
                          "fs": fs, "rate": r["rate"], "impairment": r["impairment"] + " (isolated)",
                          # the zero padding needs the receiver's noise floor (the "no rx noise" files
                          # are the clean files: the same bursts)
                          "rx_snr": 50.0})
    json.dump(cases, open(os.path.join(outdir, "cases.json"), "w"), indent=1)
    print("%d isolated bursts" % len(cases))


if __name__ == "__main__":
    main()
