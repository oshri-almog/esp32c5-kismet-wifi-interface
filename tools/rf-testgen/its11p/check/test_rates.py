#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Output-rate checks for its11p_iq.py --fs 12.5e6 (the 5/4 resample for a host that cannot feed
hackrf_transfer 40 MB/s; hackrf_transfer -s 12500000 -b 10000000):
  - the 50 MS/s low-pass: pass-band ripple over +-4.06 MHz, rejection from 5.94 MHz (the first image of
    10 MS/s and the band the decimation to 12.5 MS/s folds onto the signal);
  - a burst resampled 5/4 against the exact band-limited (FFT) resampling of the same 10 MS/s burst, and
    the burst's sample 0 at output index R125_DELAY;
  - the CLI at 12.5 MS/s: the sample rate in the .json, whole periods (1 250 000 samples per 100 ms), the
    burst positions, and every burst of the .cs8 and the .cf32, brought back to 10 MS/s, decoded byte for
    byte with a good FCS by an independent clause 17 receiver (the NGV package's Rx11p);
  - the 20 MS/s path unchanged by the option (its burst equals interpolate2's).
Pure Python 3 + numpy; it only writes files in a temporary folder."""
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
GEN_DIR = os.path.dirname(HERE)
sys.path.insert(0, GEN_DIR)
sys.path.insert(0, os.path.join(os.path.dirname(GEN_DIR), "ngv"))
import its11p_iq as g  # noqa: E402
import make_its_pcap as mk  # noqa: E402
from ngv.ngv_as_11p import Rx11p  # noqa: E402

RESULTS = []


def check(name, ok, detail=""):
    RESULTS.append(ok)
    print("%-4s %s%s" % ("OK" if ok else "FAIL", name, (": " + detail) if detail else ""))


def back_to_10(y125):
    """12.5 -> 10 MS/s with the same low-pass (gain 4): output index k is the 12.5 MS/s burst's time
    k / 10 MHz once the filter delays (R125_DELAY in, LP50_HALF / 5 out) are taken off."""
    y = g.resample_poly(y125, 4, 5, g.LP50_TAPS * (4.0 / 5.0))
    d = (4 * g.R125_DELAY + g.LP50_HALF) // 5          # 24 + 24
    return y[d:]


def ideal_12p5(x10):
    """The exact band-limited 5/4 resampling of x10 (periodic, zero-padded first), by FFT."""
    n = len(x10) + 400
    n += (-n) % 4
    x = np.concatenate([x10, np.zeros(n - len(x10))])
    X = np.fft.fft(x)
    m = n * 5 // 4
    Y = np.zeros(m, complex)
    h = n // 2
    Y[:h] = X[:h]
    Y[-h:] = X[-h:]
    return np.fft.ifft(Y) * (m / n)


def main():
    # ---- the filter
    h = g.LP50_TAPS
    f = np.linspace(-25e6, 25e6, 1 << 16, endpoint=False)
    H = np.abs(np.fft.fftshift(np.fft.fft(h, 1 << 16)))
    pb = H[np.abs(f) <= 4.0625e6]
    sb = H[np.abs(f) >= 5.9375e6]
    ripple = 20 * np.log10(pb.max() / pb.min())
    rej = -20 * np.log10(sb.max() / 5.0)
    check("low-pass 241 taps at 50 MS/s, gain 5", len(h) == 241 and abs(np.sum(h) - 5.0) < 1e-9)
    check("pass band +-4.06 MHz ripple under 0.01 dB", ripple < 0.01, "%.5f dB" % ripple)
    check("rejection from 5.94 MHz at least 80 dB", rej >= 80, "%.1f dB" % rej)
    check("filter delay a whole number of samples", g.LP50_HALF % 4 == 0 and g.LP50_HALF % 5 == 0
          and g.R125_DELAY == 30, "%d at 50 MS/s, %d at 12.5 MS/s" % (g.LP50_HALF, g.R125_DELAY))

    # ---- one burst against the exact resampling
    psdu = mk.ITS_CAM_SIGNED + struct.pack("<I", zlib.crc32(mk.ITS_CAM_SIGNED) & 0xFFFFFFFF)
    b = g.Burst(psdu, 6.0, 93)
    y, off = g.to_output_rate(b.samples, 12.5e6)
    ref = ideal_12p5(b.samples)
    # compared in the signal's band, +-4.06 MHz (26 x 156.25 kHz): outside it the filter's transition band
    # (to 5.94 MHz) and the ideal brick wall (at 5 MHz) differ on the burst's own edge sidelobes
    m = len(ref)
    ours = np.zeros(m, complex)
    seg = y[off:off + m]
    ours[:len(seg)] = seg
    fb = np.fft.fftfreq(m, 1 / 12.5e6)
    inband = np.abs(fb) <= 4.0625e6
    E = np.fft.fft(ours)[inband] - np.fft.fft(ref)[inband]
    evm = 10 * np.log10(np.sum(np.abs(E) ** 2) / np.sum(np.abs(np.fft.fft(ref)[inband]) ** 2))
    # (-62 dB here: far below the int8 files' quantisation noise, about -33 dB)
    check("5/4 burst = exact band-limited resampling over +-4.06 MHz", evm < -55, "error %.1f dB" % evm)
    check("burst offset", off == g.R125_DELAY and len(y) == (5 * len(b.samples) + 240 + 3) // 4,
          "offset %d, %d samples" % (off, len(y)))
    r = Rx11p().receive(back_to_10(y))
    check("burst back at 10 MS/s decodes", r.get("ok") and r["psdu"] == psdu and r["fcs_ok"],
          "length %s" % r.get("length"))
    y20, off20 = g.to_output_rate(b.samples, 20e6)
    check("20 MS/s path unchanged", off20 == g.HB_DELAY and np.array_equal(y20, g.interpolate2(b.samples)))
    y10, off10 = g.to_output_rate(b.samples, 10e6)
    check("10 MS/s path unchanged", off10 == 0 and y10 is b.samples)

    # ---- the CLI
    d = tempfile.mkdtemp(prefix="its11p-rates-")
    try:
        pc = os.path.join(d, "v.pcap")
        subprocess.run([sys.executable, "-I", os.path.join(GEN_DIR, "make_its_pcap.py"), "vectors", pc],
                       check=True, capture_output=True)
        out = os.path.join(d, "r")
        p = subprocess.run([sys.executable, "-I", os.path.join(GEN_DIR, "its11p_iq.py"), pc, "-o", out,
                            "--fs", "12.5e6", "--timing", "period", "--period-ms", "100", "--lead-ms", "10",
                            "--seed", "cycle", "--formats", "cs8,cf32", "--quiet"],
                           capture_output=True, text=True)
        check("--fs 12.5e6 accepted", p.returncode == 0, p.stderr.strip()[-200:])
        if p.returncode == 0:
            js = json.load(open(out + ".json"))
            frames = [fr for _, fr in g.mpdus_from_capture(pc, log=lambda *a: None)]
            check("sample rate 12.5e6 in the .json", js["sample_rate"] == 12.5e6)
            check("6 periods of 1 250 000 samples", js["total_samples"] == 6 * 1250000
                  and os.path.getsize(out + ".cs8") == 2 * 6 * 1250000, "%d samples" % js["total_samples"])
            starts = [bm["start_sample"] for bm in js["bursts"]]
            check("bursts every 100 ms from 10 ms", starts == [125000 + 1250000 * k for k in range(6)], str(starts))
            check("burst_offset in the .json", all(bm["burst_offset"] == g.R125_DELAY for bm in js["bursts"]))
            cs8 = np.fromfile(out + ".cs8", np.int8).astype(np.float64)
            cs8 = cs8[0::2] + 1j * cs8[1::2]
            cf = np.fromfile(out + ".cf32", np.float32).astype(np.float64)
            cf = cf[0::2] + 1j * cf[1::2]
            for fmt, x in (("cs8", cs8), ("cf32", cf)):
                good = 0
                for bm in js["bursts"]:
                    s = bm["start_sample"]
                    seg = x[s:s + bm["n_samples"] + 200]
                    r = Rx11p().receive(back_to_10(seg))
                    good += bool(r.get("ok") and r["psdu"] == frames[bm["frame"]] and r["fcs_ok"])
                check("%s: every burst decodes byte for byte at 10 MS/s" % fmt, good == len(js["bursts"]),
                      "%d of %d" % (good, len(js["bursts"])))
    finally:
        shutil.rmtree(d, ignore_errors=True)

    ok = all(RESULTS)
    print("%d of %d checks passed" % (sum(RESULTS), len(RESULTS)))
    print("ALL OK" if ok else "FAILED")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
