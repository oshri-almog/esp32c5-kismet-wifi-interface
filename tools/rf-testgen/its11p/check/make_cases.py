#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""
SELF-CHECK 2, step 1 (host): generate the test matrix with its11p_iq.py and write cases.json for
gr_batch.py (in the GNU Radio container) and compare.py.

Matrix: 8 rates x {10, 20 MS/s} x {clean, AWGN 25 dB, AWGN 15 dB, CFO +20 kHz}, each the 6-frame
vector list (repo CAM, DENM, signed CAM; 600, 1000 and 1528-octet OCB data frames) played 5 times with
random scrambler seeds, 5 ms apart; plus the int8 (.cs8) and int16 (.c16) files of the clean 20 MS/s
cases, and the scenario/single test files of out/ when present.

    python make_cases.py WORKDIR VECTORS.pcap
"""
import json
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
GEN = os.path.join(HERE, "..", "its11p_iq.py")
RATES = [3, 4.5, 6, 9, 12, 18, 24, 27]


def run(args):
    r = subprocess.run([sys.executable, "-I", GEN] + args, capture_output=True, text=True)
    if r.returncode:
        sys.exit(r.stdout + r.stderr)
    return r.stdout


def main():
    work, vectors = sys.argv[1], sys.argv[2]
    os.makedirs(work, exist_ok=True)
    cases = []
    n = 0
    for fs in (10e6, 20e6):
        for rate in RATES:
            for imp in ("clean", "awgn25", "awgn15", "cfo20k"):
                n += 1
                name = "r%g_fs%d_%s" % (rate, fs / 1e6, imp)
                base = os.path.join(work, name)
                fmts = "cf32,cs8,c16" if (imp == "clean" and fs == 20e6) else "cf32"
                a = [vectors, "-o", base, "--rate", str(rate), "--fs", str(fs), "--gap-ms", "5",
                     "--repeat", "5", "--seed", "random", "--random-seed", str(n), "--formats", fmts,
                     "--quiet"]
                rx_snr = 50.0                   # receiver noise floor for the noise-free files
                if imp == "awgn25":
                    a += ["--snr", "25"]
                    rx_snr = None
                elif imp == "awgn15":
                    a += ["--snr", "15"]
                    rx_snr = None
                elif imp == "cfo20k":
                    a += ["--cfo", "20000"]
                run(a)
                for fmt in fmts.split(","):
                    cases.append({"name": name + ("" if fmt == "cf32" else "_" + fmt), "gen": base + ".json",
                                  "iq": base + "." + fmt, "fmt": fmt, "fs": fs, "rate": rate,
                                  "impairment": imp, "rx_snr": rx_snr})
                    if imp == "clean" and fmt == "cf32":
                        # the same file with no receiver noise at all (digital silence between bursts)
                        cases.append(dict(cases[-1], name=name + "_silence", rx_snr=None,
                                          impairment="clean, no rx noise"))
                print("  %-26s %s" % (name, fmts))
    json.dump(cases, open(os.path.join(work, "cases.json"), "w"), indent=1)
    print("%d cases" % len(cases))


if __name__ == "__main__":
    main()
