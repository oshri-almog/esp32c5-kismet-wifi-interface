# SPDX-License-Identifier: MIT
"""
Loopback: ngv_phy (TX) -> impairments -> ngv_rx (RX), MPDUs compared byte for byte.

  A  every NGV-MCS x {10, 20 MHz} x midamble {4, 8, 16} x NGV-LTF {1x, 2x | 2x-Repeat} x {short, long}
     PSDU, noiseless, ideal timing;
  B  AWGN at two SNRs per NGV-MCS, with synchronisation (STF/LTF timing and CFO estimation);
  C  carrier frequency offsets up to +-230 kHz (~ +-39 ppm at 5.9 GHz) with AWGN and sync;
  D  a V2V tapped-delay line (static), AWGN, sync, long PSDUs;
  E  the same channel with Doppler (Jakes-like, 600 Hz), long PSDUs, midambles every 4 symbols.
SNR is the mean PPDU power over the noise variance per sample at the native rate (10 MS/s for 10 MHz,
20 MS/s for 20 MHz).
"""
import unittest

import numpy as np

import helpers
from helpers import SNR_REQ, build, padded
from ngv import iqio, ngv_phy, ngv_rx

LEAD, TAIL = 700, 900


def _check(tc, r, mp):
    tc.assertTrue(r.get("ok"), r.get("error"))
    tc.assertEqual(r["mpdus"], mp)


class TestLoopback(unittest.TestCase):

    def test_A_noiseless_all_configs(self):
        for bw, mcs, ltf, M in helpers.all_configs():
            for size in ("short", "long"):
                with self.subTest(bw=bw, mcs=mcs, ltf=ltf, M=M, size=size):
                    p, mp = build(bw, mcs, ltf, M, size, seed=1 + (mcs * 7 + M) % 127)
                    r = ngv_rx.receive(padded(p.samples, LEAD, TAIL), bw, start=LEAD)
                    _check(self, r, mp)
                    f = r["ngv_sig"]
                    self.assertEqual((f["bw"], f["mcs"], f["ltf"], f["midamble"]), (bw, mcs, ltf, M))
                    self.assertEqual(r["seed"], 1 + (mcs * 7 + M) % 127)

    def test_B_awgn_sync(self):
        rng = np.random.default_rng(11)
        for bw in (10, 20):
            for mcs in ngv_phy.VALID_MCS[bw]:
                ltf = "2x-rep" if (bw == 10 and mcs == 15) else ("1x" if mcs >= 5 else "2x")
                for size in ("short", "long"):
                    p, mp = build(bw, mcs, ltf, 8, size)
                    for margin in (4, 10):
                        snr = SNR_REQ[mcs] + margin
                        with self.subTest(bw=bw, mcs=mcs, size=size, snr=snr):
                            y = iqio.add_awgn(padded(p.samples, LEAD, TAIL), snr, rng, signal_power=1.0)
                            _check(self, ngv_rx.receive(y, bw), mp)

    def test_C_cfo(self):
        rng = np.random.default_rng(12)
        for bw in (10, 20):
            for mcs in (0, 4, 8, 15):
                ltf = "2x-rep" if (bw == 10 and mcs == 15) else "2x"
                p, mp = build(bw, mcs, ltf, 8, "long")
                for cfo in (-150e3, 60e3, 230e3):
                    with self.subTest(bw=bw, mcs=mcs, cfo=cfo):
                        y = iqio.add_cfo(padded(p.samples, LEAD, TAIL), cfo, 1e6 * bw, rng.random() * 6.28)
                        y = iqio.add_awgn(y, SNR_REQ[mcs] + 10, rng, signal_power=1.0)
                        r = ngv_rx.receive(y, bw)
                        _check(self, r, mp)
                        self.assertLess(abs(r["cfo_hz"] - cfo), 2e3)

    def test_D_tdl_static(self):
        rng = np.random.default_rng(13)
        for bw in (10, 20):
            for mcs in ngv_phy.VALID_MCS[bw]:
                ltf = "2x-rep" if (bw == 10 and mcs == 15) else ("2x" if mcs % 2 else "1x")
                p, mp = build(bw, mcs, ltf, 8, "long")
                with self.subTest(bw=bw, mcs=mcs, ltf=ltf):
                    y = iqio.tdl(padded(p.samples, LEAD, TAIL), 1e6 * bw, rng)
                    y = iqio.add_awgn(y, SNR_REQ[mcs] + 12, rng, signal_power=1.0)
                    _check(self, ngv_rx.receive(y, bw), mp)

    def test_E_tdl_doppler_midambles(self):
        rng = np.random.default_rng(14)
        for bw in (10, 20):
            for mcs in (0, 1, 2, 3, 4, 15):
                ltf = "2x-rep" if (bw == 10 and mcs == 15) else "2x"
                p, mp = build(bw, mcs, ltf, 4, "long")
                with self.subTest(bw=bw, mcs=mcs, n_sym=p.n_sym, n_ma=p.n_ma):
                    y = iqio.tdl(padded(p.samples, LEAD, TAIL), 1e6 * bw, rng, doppler_hz=600.0)
                    y = iqio.add_awgn(y, SNR_REQ[mcs] + 12, rng, signal_power=1.0)
                    _check(self, ngv_rx.receive(y, bw), mp)


if __name__ == "__main__":
    unittest.main()
