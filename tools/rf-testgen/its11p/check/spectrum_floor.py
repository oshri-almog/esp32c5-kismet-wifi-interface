#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Finding 6 check: the out-of-band floor of the delivered .cs8 (int8) against the float waveform it was
rounded from.  Welch over the burst samples only, Hann, 200-point segments (100 kHz RBW at 20 MS/s), 50 %
overlap, relative to the mean in-band density over 0.4..4 MHz (DC null excluded).  For comparison, the
802.11-2024 17.3.9.3 mask for 10 MHz channels is 0 dBr to 4.5 MHz, -20 at 5.5 MHz, -28 at 10 MHz."""
import json, os, sys
import numpy as np
HW = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, HW)
import its11p_iq as g

NSEG = 200
win = np.hanning(NSEG)
def welch(segs):
    acc = np.zeros(NSEG); n = 0
    for x in segs:
        for o in range(0, len(x) - NSEG + 1, NSEG // 2):
            X = np.fft.fftshift(np.fft.fft(x[o:o + NSEG] * win)); acc += np.abs(X) ** 2; n += 1
    return acc / n
for name in sys.argv[1:]:
    base = os.path.join(os.environ["RFTEST_OUT"], name)       # the folder the files were generated into
    js = json.load(open(base + ".json"))
    raw = np.memmap(base + ".cs8", dtype=np.int8, mode="r")
    q_segs, f_segs = [], []
    psdus = [bytes.fromhex(h) for h in js["psdus_hex"]]
    for bm in js["bursts"][:150]:
        s, n = bm["start_sample"], bm["n_samples"]
        r = np.asarray(raw[2 * s:2 * (s + n)], np.float64); q_segs.append(r[0::2] + 1j * r[1::2])
        b = g.Burst(psdus[bm["psdu_id"]], js["rate_mbps_10mhz"], bm["seed"])
        f_segs.append(g.interpolate2(b.samples) * js["scale_int8_counts_per_unit"])
    f = (np.arange(NSEG) - NSEG // 2) * 20e6 / NSEG
    inb = (np.abs(f) >= 0.4e6) & (np.abs(f) <= 4e6)
    for lab, segs in (("float", f_segs), ("cs8", q_segs)):
        p = welch(segs); p = 10 * np.log10(p / p[inb].mean())
        pts = []
        for fo in (5.5e6, 7e6, 9.9e6):
            k = np.argmin(np.abs(f - fo)); km = np.argmin(np.abs(f + fo))
            pts.append("+-%.1f MHz %.1f/%.1f" % (fo / 1e6, p[km], p[k]))
        far = p[np.abs(f) >= 6e6].max()
        print("%-28s %-5s dBr: %s; worst beyond +-6 MHz %.1f" % (name, lab, ", ".join(pts), far))
