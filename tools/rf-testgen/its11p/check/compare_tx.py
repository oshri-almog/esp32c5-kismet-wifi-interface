#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""
SELF-CHECK 2, waveform half (host): its11p_iq.py's 10 MS/s bursts against gr-ieee802-11's own
transmitter output (gr_tx.py) for the same PSDUs and the same scrambler seeds (1, 2, 3, ...):
per burst the normalised correlation |<a,b>|/(|a||b|), the complex gain, and the EVM of GR's burst
against ours after that gain.

    python compare_tx.py OURS.json OURS.cf32 GR.cf32
"""
import json
import math
import sys

import numpy as np


def main():
    meta = json.load(open(sys.argv[1]))
    ours = np.fromfile(sys.argv[2], np.complex64).astype(np.complex128)
    gr = np.fromfile(sys.argv[3], np.complex64).astype(np.complex128)
    off = 0
    worst_rho, worst_evm = 1.0, -999.0
    gains = []
    for b in meta["bursts"]:
        n = b["n_samples"]
        a = ours[b["start_sample"]:b["start_sample"] + n]
        g_ = gr[off:off + n]
        off += n
        if len(g_) < n:
            print("burst %d: GR output too short" % b["index"])
            worst_rho = 0
            break
        ip = np.vdot(a, g_)
        rho = abs(ip) / (np.linalg.norm(a) * np.linalg.norm(g_))
        gain = ip / np.vdot(a, a)
        err = g_ - gain * a
        evm = 20 * math.log10(np.linalg.norm(err) / np.linalg.norm(g_) + 1e-300)
        peak = np.max(np.abs(err)) / np.max(np.abs(g_))
        gains.append(gain)
        worst_rho = min(worst_rho, rho)
        worst_evm = max(worst_evm, evm)
        print("  burst %d: seed %3d, %4d octets, %5d samples: corr %.9f, gain %.6f%+.6fj, EVM %.1f dB, "
              "max |err| %.2e of peak" % (b["index"], b["seed"], b["psdu_octets"], n, rho, gain.real,
                                          gain.imag, evm, peak))
    extra = len(gr) - off
    print("RESULT rate %g: %d bursts, worst correlation %.9f, worst EVM %.1f dB, GR samples left over %d"
          % (meta["rate_mbps_10mhz"], len(meta["bursts"]), worst_rho, worst_evm, extra))


if __name__ == "__main__":
    main()
