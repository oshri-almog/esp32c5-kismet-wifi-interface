# SPDX-License-Identifier: MIT
"""
The 12.5 MS/s output (make_outputs.py --fs 12.5e6, for a host that cannot feed hackrf_transfer 40 MB/s)
and --no-c16, without NGV_OUT (they write 1 s files into a temporary folder):
  - iqio's 50 MS/s low-pass: pass band over the 10 MHz NGV signal (+-4.375 MHz), rejection from the first
    image of 10 MS/s (5.625 MHz), a whole-sample delay;
  - interp_12p5 against the exact band-limited (FFT) resampling, and decim_12p5(interp_12p5(x)) = x in
    the band;
  - NGV and 802.11p bursts written at 12.5 MS/s, read back from the int8 file and brought to 10 MS/s,
    decode with the NGV receiver and the 802.11p receiver model;
  - write_iq at 12.5 MS/s: names NAME_12p5msps, .cs8 only, 1 250 000 samples per 100 ms, the hackrf_transfer
    line (-s 12500000 -b 10000000, -x 0 -a 0 -p 0, -n for 90 s); a 20 MHz burst is refused;
  - --no-c16 leaves out .c16 and .txt and writes the same .cs8 as the default.
"""
import hashlib
import json
import os
import shutil
import sys
import tempfile
import unittest

import numpy as np

import helpers
from ngv import iqio, ngv_as_11p as a11, ngv_rx

TOOLS = os.path.join(helpers.ROOT, "tools")
if TOOLS not in sys.path:
    sys.path.insert(0, TOOLS)
import make_outputs as mo  # noqa: E402


def ideal_12p5(x10):
    n = len(x10) + 400
    n += (-n) % 4
    X = np.fft.fft(np.concatenate([x10, np.zeros(n - len(x10))]))
    m = n * 5 // 4
    Y = np.zeros(m, complex)
    Y[:n // 2] = X[:n // 2]
    Y[-(n // 2):] = X[-(n // 2):]
    return np.fft.ifft(Y) * (m / n)


def md5(path):
    return hashlib.md5(open(path, "rb").read()).hexdigest()


class TestResampler(unittest.TestCase):

    def test_filter(self):
        h = iqio.LP50
        f = np.linspace(-25e6, 25e6, 1 << 16, endpoint=False)
        H = np.abs(np.fft.fftshift(np.fft.fft(h, 1 << 16)))
        pb, sb = H[np.abs(f) <= 4.375e6], H[np.abs(f) >= 5.625e6]
        with self.subTest(what="gain and length"):
            self.assertEqual(len(h), 241)
            self.assertAlmostEqual(float(np.sum(h)), 5.0, places=9)
        with self.subTest(what="pass band +-4.375 MHz, ripple < 0.05 dB"):
            self.assertLess(20 * np.log10(pb.max() / pb.min()), 0.05)
        with self.subTest(what="rejection from 5.625 MHz > 70 dB"):
            self.assertGreater(-20 * np.log10(sb.max() / 5.0), 70)
        with self.subTest(what="delay"):
            self.assertEqual((iqio.LP50_HALF % 20, iqio.R125_DELAY), (0, 30))

    def test_same_filter_as_its11p(self):
        sys.path.insert(0, os.path.join(os.path.dirname(helpers.ROOT), "its11p"))
        import its11p_iq
        self.assertTrue(np.allclose(its11p_iq.LP50_TAPS, iqio.LP50, rtol=0, atol=1e-15))
        self.assertEqual(its11p_iq.R125_DELAY, iqio.R125_DELAY)

    def test_against_exact_resampling(self):
        rng = np.random.default_rng(5)
        center, bursts = mo.iq_plan("ngv10_dcm", 0.1)
        x = bursts[0].native
        y = iqio.interp_12p5(x)
        ref = ideal_12p5(x)
        ours = np.zeros(len(ref), complex)
        seg = y[iqio.R125_DELAY:iqio.R125_DELAY + len(ref)]
        ours[:len(seg)] = seg
        fb = np.fft.fftfreq(len(ref), 1 / 12.5e6)
        inb = np.abs(fb) <= 4.375e6
        E = np.fft.fft(ours)[inb] - np.fft.fft(ref)[inb]
        err = 10 * np.log10(np.sum(np.abs(E) ** 2) / np.sum(np.abs(np.fft.fft(ref)[inb]) ** 2))
        self.assertLess(err, -50)
        # and back to 10 MS/s: the same burst in the band (outside it the two filters remove the burst's
        # edge sidelobes)
        back = iqio.decim_12p5(y[iqio.R125_DELAY:])
        n = len(back)
        xx = np.zeros(n, complex)
        xx[:len(x)] = x
        f10 = np.fft.fftfreq(n, 1 / 10e6)
        inb = np.abs(f10) <= 4.375e6
        E = np.fft.fft(back)[inb] - np.fft.fft(xx)[inb]
        rt = 10 * np.log10(np.sum(np.abs(E) ** 2) / np.sum(np.abs(np.fft.fft(xx)[inb]) ** 2))
        self.assertLess(rt, -50)
        del rng

    def test_bursts_decode_at_12p5(self):
        for name in ("ngv10_mcs0", "ngv10_mcs3", "ngv10_dcm", "mixed"):
            center, bursts = mo.iq_plan(name, 0.2)
            for i, b in enumerate(bursts[:3]):
                with self.subTest(file=name, burst=i):
                    y, o = b.out_samples(12.5e6)
                    self.assertEqual(o, iqio.R125_DELAY)
                    y = np.concatenate([np.zeros(500), y, np.zeros(3000)])
                    q = np.clip(np.rint(y * 60 / np.max(np.abs(y))), -127, 127)     # int8 as in the files
                    y10 = iqio.decim_12p5(q)
                    r11 = a11.Rx11p().receive(y10)
                    self.assertTrue(r11.get("ok"))
                    self.assertEqual(r11["psdu"][:7], b.expect[1][:7])
                    self.assertEqual(r11["length"], len(b.expect[1]))
                    if b.desc["format"] == "NGV":
                        r = ngv_rx.receive(y10, 10)
                        self.assertTrue(r.get("ok"))
                        self.assertEqual(r["mpdus"], b.mpdus)
                    else:
                        self.assertTrue(r11["fcs_ok"])

    def test_20mhz_refused(self):
        center, bursts = mo.iq_plan("ngv20", 0.1)
        with self.assertRaises(ValueError):
            bursts[0].out_samples(12.5e6)


class TestWriteIq(unittest.TestCase):

    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="ngv-rates-")
        self.old = mo.OUT
        mo.OUT = self.tmp

    def tearDown(self):
        mo.OUT = self.old
        shutil.rmtree(self.tmp, ignore_errors=True)

    def test_12p5_file(self):
        info = mo.write_iq("mixed", 1.0, fs=12.5e6)
        base = os.path.join(self.tmp, "mixed_12p5msps")
        with self.subTest(what="files"):
            self.assertEqual(sorted(os.listdir(self.tmp)), sorted(
                ["mixed_12p5msps.cs8", "mixed_12p5msps.json", "mixed_12p5msps.expected_11p.pcap"]))
            self.assertEqual(os.path.getsize(base + ".cs8"), 2 * 12500000)
        with self.subTest(what="json"):
            self.assertEqual(info["name"], "mixed_12p5msps")
            self.assertEqual(info["sample_rate"], 12.5e6)
            self.assertEqual(info["hackrf_transfer"], "hackrf_transfer -t mixed_12p5msps.cs8 -f 5900000000 "
                             "-s 12500000 -b 10000000 -x 0 -a 0 -p 0 -n 1125000000 -R -B")
            self.assertEqual(json.load(open(base + ".json"))["files"]["mixed_12p5msps.cs8"]["md5"], md5(base + ".cs8"))
        with self.subTest(what="burst positions"):
            firsts = [b["first_sample"] for b in info["burst_list"]]
            want = [int(round(b["time_s"] * 12.5e6)) for b in info["burst_list"]]
            self.assertEqual(firsts, want)
            self.assertEqual(firsts[:2], [12500, 12500 + 625000])
        with self.subTest(what="read-back decodes"):
            self.assertTrue(info["readback_checks"])
            for c in info["readback_checks"]:
                self.assertTrue(all(v for k, v in c.items() if k not in ("index", "format")), c)
        with self.subTest(what="the expected pcap is the 20 MS/s file's"):
            ref = mo.write_iq("mixed", 1.0, verify=0, c16=False)
            self.assertEqual(md5(base + ".expected_11p.pcap"),
                             md5(os.path.join(self.tmp, "mixed.expected_11p.pcap")))
            del ref

    def test_no_c16(self):
        a = mo.write_iq("ngv10_mcs3", 0.5, verify=0)
        os.makedirs(os.path.join(self.tmp, "x"))
        mo.OUT = os.path.join(self.tmp, "x")
        b = mo.write_iq("ngv10_mcs3", 0.5, verify=0, c16=False)
        self.assertEqual(sorted(os.listdir(mo.OUT)),
                         ["ngv10_mcs3.cs8", "ngv10_mcs3.expected_11p.pcap", "ngv10_mcs3.json"])
        self.assertEqual(a["files"]["ngv10_mcs3.cs8"], b["files"]["ngv10_mcs3.cs8"])
        self.assertIn("ngv10_mcs3.c16", a["files"])
        self.assertEqual(a["hackrf_transfer"], "hackrf_transfer -t ngv10_mcs3.cs8 -f 5900000000 -s 20000000 "
                         "-x 0 -a 0 -p 0 -n 1800000000 -R -B")


if __name__ == "__main__":
    unittest.main()
