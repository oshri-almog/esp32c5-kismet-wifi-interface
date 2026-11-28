# SPDX-License-Identifier: MIT
"""BPSK-DCM (NGV-MCS 15, 32.3.9.6) and the related preamble rules."""
import unittest

import numpy as np

import helpers
from ngv import iqio, ngv_phy, ngv_rx
from ngv.common import qam_map


class TestDcm(unittest.TestCase):

    def test_mapping(self):
        """d_k = BPSK(B_k) on the lower N_SD tones, d_{k+N_SD} = d_k exp(j (k + N_SD) pi)."""
        rng = np.random.default_rng(5)
        for bw, nsd in ((10, 26), (20, 54)):
            with self.subTest(bw=bw):
                self.assertEqual(ngv_phy.mcs_params(bw, 15)["n_sd"], nsd)
                self.assertEqual(ngv_phy.mcs_params(bw, 15)["n_cbps"], nsd)
                self.assertEqual(ngv_phy.mcs_params(bw, 15)["n_dbps"], nsd // 2)
                b = rng.integers(0, 2, nsd)
                d = ngv_phy.dcm_map(b, nsd)
                self.assertEqual(len(d), 2 * nsd)
                self.assertTrue(np.allclose(d[:nsd], qam_map(b, 1)))
                k = np.arange(nsd)
                self.assertTrue(np.allclose(d[nsd:], d[:nsd] * np.exp(1j * (k + nsd) * np.pi)))

    def test_rates(self):
        """Tables 32-21/32-23: DCM is half the rate of NGV-MCS 0 (1.625 / 3.375 Mb/s)."""
        self.assertAlmostEqual(ngv_phy.mcs_params(10, 15)["mbps"] * 8 / 8, 13 / 8.0)
        self.assertEqual(ngv_phy.mcs_params(10, 0)["n_dbps"], 2 * ngv_phy.mcs_params(10, 15)["n_dbps"])
        self.assertEqual(ngv_phy.mcs_params(20, 0)["n_dbps"], 2 * ngv_phy.mcs_params(20, 15)["n_dbps"])

    def test_preamble_rules(self):
        """10 MHz DCM uses NGV-LTF-2x-Repeat and B10 = 1 (32.3.8.10, Table 32-10) and the sqrt(2) L-STF/
        L-LTF boost (32.3.7.3); 20 MHz DCM does not take the boost."""
        p10, _ = helpers.build(10, 15, "2x-rep", 8, "short")
        p20, _ = helpers.build(20, 15, "2x", 8, "short")
        self.assertEqual(p10.ngv_sig[10], 1)
        self.assertAlmostEqual(p10.eta, np.sqrt(2))
        self.assertAlmostEqual(p20.eta, 1.0)
        with self.assertRaises(ValueError):
            ngv_phy.NgvConfig(bw=10, mcs=15, ltf="2x").validated()
        with self.assertRaises(ValueError):
            ngv_phy.NgvConfig(bw=10, mcs=0, ltf="2x-rep").validated()

    def test_frequency_diversity(self):
        """With the upper half of the band 30 dB down over the NGV portion (a channel the NGV-LTF
        sees and the receiver estimates), DCM still decodes - every bit is on tones k and k + N_SD,
        one in each half - while plain BPSK (NGV-MCS 0) at the same SNR does not."""
        rng = np.random.default_rng(6)
        orig = ngv_phy.ngv_bins

        def notched(vals, bw):
            X = orig(vals, bw)
            n = len(X)
            k = np.fft.fftfreq(n, 1.0 / n)
            return np.where(k > 0, 0.03 * X, X)

        for bw in (10, 20):
            for mcs, ltf, expect in ((15, "2x-rep" if bw == 10 else "2x", True), (0, "2x", False)):
                with self.subTest(bw=bw, mcs=mcs):
                    ngv_phy.ngv_bins = notched
                    try:
                        p, mp = helpers.build(bw, mcs, ltf, 16, "short")
                    finally:
                        ngv_phy.ngv_bins = orig
                    x = helpers.padded(p.samples, 400, 400)
                    y = iqio.add_awgn(x, 15, rng, signal_power=1.0)
                    r = ngv_rx.receive(y, bw, start=400)
                    ok = bool(r["ok"] and r["mpdus"] == mp)
                    self.assertEqual(ok, expect)


if __name__ == "__main__":
    unittest.main()
