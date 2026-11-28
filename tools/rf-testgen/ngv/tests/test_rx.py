# SPDX-License-Identifier: MIT
"""
Reference receiver pieces checked on their own (not through a decode, which tolerates small errors):

  * the NGV-LTF channel estimate (1x, 2x, 2x-Repeat at 10 and 20 MHz): on a channel within the guard
    interval it must equal gamma_k H(k) exp(-j 2 pi k bo / N_FFT) exactly (gamma of 32.3.7.4, Equations
    (32-4)/(32-5); bo = the DFT-window back-off) on every data and pilot tone;
  * the NGV-SIG checks of 32.3.14 in their order: a PHY Version other than 0 ends in Filtered after
    PHY-RXSTART.indication(RXVECTOR), not in a Reserved NGV-SIG Indication; the NGV signature still drops
    such words (a design choice, see README section 4);
  * 32.3.14 has no LENGTH check (an L-SIG LENGTH that is not a multiple of 3 still decodes), and the
    unsupported-mode branch issues the RXVECTOR before UnsupportedRate (Figure 32-16).
"""
import unittest

import numpy as np

import helpers
from helpers import build, padded
from ngv import ngv_as_11p as a11
from ngv import ngv_phy, ngv_rx
from ngv.common import crc8_ht
from ngv.legacy import gamma, nfft

LEAD, TAIL = 300, 600
EST_CASES = [(10, 3, "2x"), (10, 3, "1x"), (10, 15, "2x-rep"), (20, 3, "2x"), (20, 3, "1x"), (20, 9, "1x"),
             (20, 15, "1x")]


def _channel(bw):
    """A static multipath channel within the GI: taps at 0, 1, 3, 6, 10 F samples (F = N_FFT / 64), i.e.
    up to 1.0 us of the 1.6 us guard interval."""
    F = nfft(bw) // 64
    h = np.zeros(10 * F + 1, np.complex128)
    for d, g in ((0, 1.0), (1, 0.45 - 0.3j), (3, -0.25j), (6, 0.2 + 0.1j), (10, -0.12)):
        h[d * F] = g
    return h


class TestLtfEstimate(unittest.TestCase):

    def test_exact_within_gi(self):
        for bw, mcs, ltf in EST_CASES:
            p, _ = build(bw, mcs, ltf, 8, "short")
            n = nfft(bw)
            F = n // 64
            k = np.arange(-ngv_phy.NSR[bw], ngv_phy.NSR[bw] + 1)
            used = np.isin(k, np.concatenate([ngv_phy.DATA_SC[bw], ngv_phy.PILOT_SC[bw]]))
            rot = gamma(k) if bw == 20 else np.ones(len(k))
            for chan in ("flat", "multipath"):
                h = np.array([1.0 + 0j]) if chan == "flat" else _channel(bw)
                x = np.convolve(padded(p.samples, LEAD, TAIL), h)
                Hk = np.exp(-2j * np.pi * np.outer(k, np.arange(len(h))) / n) @ h
                for bo in (0, 2 * F):
                    with self.subTest(bw=bw, mcs=mcs, ltf=ltf, channel=chan, backoff=bo):
                        H = ngv_rx._ltf_estimate(x, LEAD + 720 * F, bw, ltf, bo)
                        want = rot * Hk * np.exp(-2j * np.pi * k * bo / n)
                        err = np.max(np.abs(H - want)[used]) / np.max(np.abs(want[used]))
                        self.assertLess(err, 1e-9)

    def test_first_midamble(self):
        """A midamble is the NGV-LTF times p_0 = 1 (32.3.9.9); same estimate, 20 MHz 1x, M = 4."""
        p, _ = build(20, 3, "1x", 4, "long")
        self.assertGreater(p.n_ma, 0)
        n, F = 128, 2
        t_ltf = ngv_phy.T_LTF_100NS["1x"] * F
        mpos = LEAD + 720 * F + t_ltf + 4 * 80 * F
        self.assertEqual(mpos - LEAD, p.marks["MIDAMBLE"][0])
        k = np.arange(-58, 59)
        used = np.isin(k, np.concatenate([ngv_phy.DATA_SC[20], ngv_phy.PILOT_SC[20]]))
        H = ngv_rx._ltf_estimate(padded(p.samples, LEAD, TAIL), mpos, 20, "1x", 2 * F)
        want = gamma(k) * np.exp(-2j * np.pi * k * 2 * F / n)
        self.assertLess(np.max(np.abs(H - want)[used]), 1e-9)


def _with_sig(p, version=None, b13=None):
    """Rebuild PPDU p with its NGV-SIG changed (PHY Version, B13) and the CRC recomputed."""
    s = p.ngv_sig.copy()
    if version is not None:
        s[0], s[1] = version & 1, version >> 1
    if b13 is not None:
        s[13] = b13
    s[14:18] = crc8_ht(s[0:14])[:4]
    p.ngv_sig = s
    p._build()
    return p


class TestPhyVersion(unittest.TestCase):

    def test_receiver_order(self):
        for bw, mcs, ltf, version in ((10, 3, "2x", 1), (20, 4, "1x", 2), (10, 15, "2x-rep", 3)):
            with self.subTest(bw=bw, mcs=mcs, ltf=ltf, version=version):
                p, mp = build(bw, mcs, ltf, 8, "short")
                r = ngv_rx.receive(padded(p.samples, LEAD, TAIL), bw, start=LEAD)
                self.assertTrue(r["ok"], r.get("error"))
                self.assertEqual(r["mpdus"], mp)
                self.assertNotIn("rxvector", r)
                p = _with_sig(p, version=version)
                r = ngv_rx.receive(padded(p.samples, LEAD, TAIL), bw, start=LEAD)
                self.assertFalse(r["ok"])
                self.assertEqual(r["error"], "PHY Version %d: filtered (32.3.14)" % version)
                self.assertEqual(r["rxvector"], {
                    "FORMAT": "NGV", "CH_BANDWIDTH": "CBW%d" % bw, "NGV-MCS": mcs, "NUM_SS": 0,
                    "MIDAMBLE_PERIODICITY": 1, "NGV_LTF_TYPE": 0 if ltf == "2x" else 1})
                self.assertNotIn("mpdus", r)
                # PHY Version != 0 and a reserved combination: the Reserved NGV-SIG Indication comes first
                p = _with_sig(p, b13=0)
                r = ngv_rx.receive(padded(p.samples, LEAD, TAIL), bw, start=LEAD)
                self.assertEqual(r["error"], "Reserved NGV-SIG Indication (32.3.14)")
                self.assertNotIn("rxvector", r)

    def test_length_not_multiple_of_3(self):
        """32.3.14 checks RL-SIG detection, parity and RATE only; (32-39)/(32-40) take floors.  The round-3
        review's PPDU (10 MHz NGV-MCS 3, 2x, M 8, one CAM: TXTIME 176 us, L_LENGTH 48) with its L-SIG
        re-encoded as LENGTH 49 (parity recomputed) has the same N_SYM 11 and N_MA 1, so a 32.3.14
        receiver decodes it.  The plan is reported as not conformant ((32-8) only gives multiples of 3);
        the NGV signature keeps its LENGTH = 0 mod 3 rule (a design choice) and does not match it."""
        from ngv.common import lsig_bits
        p, mp = build(10, 3, "2x", 8, "short")
        self.assertEqual((p.txtime, p.l_length, p.n_sym, p.n_ma), (176, 48, 11, 1))
        p.lsig = lsig_bits(3.0, 49)
        p._build()
        r = ngv_rx.receive(padded(p.samples, LEAD, TAIL), 10, start=LEAD)
        self.assertTrue(r["ok"], r.get("error"))
        self.assertEqual(r["l_sig"]["length"], 49)
        self.assertEqual(r["mpdus"], mp)
        self.assertEqual((r["n_sym"], r["n_ma"]), (11, 1))
        self.assertFalse(r["plan"]["conformant"])
        self.assertIn("L_LENGTH 49", r["plan"]["nonconformant"][0])
        self.assertIsNone(a11.ngv_signature(a11.predicted_prefix(49, p.ngv_sig) + bytes(42), 3.0))

    def test_unsupported_mode_rxvector(self):
        """Figure 32-16, unsupported mode: PHY-RXSTART.indication(RXVECTOR), then
        PHY-RXEND.indication(UnsupportedRate).  A PPDU whose NGV-SIG says 2 spatial streams (B7 = 1, CRC
        recomputed) gives the RXVECTOR with NUM_SS 1 (two streams) and no MPDUs; so does a 20 MHz PPDU at a
        receiver set to 10 MHz (CH_BANDWIDTH CBW20)."""
        p, _ = build(10, 3, "2x", 8, "short")
        s = p.ngv_sig.copy()
        s[7] = 1
        s[14:18] = crc8_ht(s[0:14])[:4]
        p.ngv_sig = s
        p._build()
        r = ngv_rx.receive(padded(p.samples, LEAD, TAIL), 10, start=LEAD)
        self.assertEqual(r["error"], "unsupported mode: 2 spatial streams")
        self.assertEqual(r["rxvector"], {"FORMAT": "NGV", "CH_BANDWIDTH": "CBW10", "NGV-MCS": 3, "NUM_SS": 1,
                                         "MIDAMBLE_PERIODICITY": 1, "NGV_LTF_TYPE": 0})
        self.assertNotIn("mpdus", r)
        p, _ = build(20, 3, "2x", 8, "short")
        y = a11.subchannel_view(padded(p.samples, 2 * LEAD, 2 * TAIL), "lower")
        r = ngv_rx.receive(y, 10)
        self.assertTrue(r["error"].startswith("unsupported mode: NGV-SIG bandwidth 20 MHz"), r.get("error"))
        self.assertEqual(r["rxvector"]["CH_BANDWIDTH"], "CBW20")

    def test_signature_drops_other_versions(self):
        """The NGV signature accepts only PHY Version 0 (README section 4: no later version exists, and
        accepting 1-3 would quadruple the accepted word set)."""
        p, _ = build(10, 3, "2x", 8, "short")
        L = p.l_length
        self.assertIsNotNone(a11.ngv_signature(a11.predicted_prefix(L, p.ngv_sig) + bytes(L - 7), 3.0))
        for version in (1, 2, 3):
            with self.subTest(version=version):
                s = p.ngv_sig.copy()
                s[0], s[1] = version & 1, version >> 1
                s[14:18] = crc8_ht(s[0:14])[:4]
                self.assertTrue(ngv_phy.parse_ngv_sig(s)["filtered"])
                self.assertIsNone(a11.ngv_signature(a11.predicted_prefix(L, s) + bytes(L - 7), 3.0))
        self.assertEqual(len(a11.valid_ngv_sig_words()), 372)


if __name__ == "__main__":
    unittest.main()
