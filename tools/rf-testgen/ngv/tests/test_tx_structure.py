# SPDX-License-Identifier: MIT
"""
Transmitter structure checked on the waveform itself (no receiver involved): field timing, tone
occupancy, the SIG repetitions and their pilots, 20 MHz duplication with the tone rotation, NGV-LTF
formats, pilot pattern and polarity, midamble randomisation, power normalisation.
"""
import unittest

import numpy as np

import helpers
from ngv import ngv_phy
from ngv.common import LEGACY_DATA_SC, LEGACY_PILOT_SC, pilot_polarity
from ngv.legacy import nfft
from test_constants import HT_STF_20, HT_STF_40, L_STF_17_6, P_17_25, seq

# Typed here from the standard, not taken from ngv/: the 20 MHz tone rotation (32-5) (1 at 10 MHz,
# (32-4)), the legacy pilot tones and values of (17-22)/(17-23), and N_Field^Tone of Table 32-8 per
# 10 MHz subchannel.
PILOT_K = np.array([-21, -7, 7, 21])
PILOT_P = np.array([1, 1, 1, -1])
NTONE_PER_10MHZ = {"L-STF": 12, "SIG": 52, "NGV-STF": 12}


def gamma_typed(k, bw):
    k = np.asarray(k)
    return np.where(k < 0, 1.0 + 0j, 1j) if bw == 20 else np.ones(k.shape, complex)


def fft_at(x, pos, n, gi):
    return np.fft.fft(x[pos + gi:pos + gi + n])


def tones(Y, ks, n):
    return Y[np.asarray(ks) % n]


class TestStructure(unittest.TestCase):

    def test_field_timing(self):
        """Figure 32-5 / 32-8: L-STF 16, L-LTF 16, then 8 us for each SIG symbol (L-SIG, its repetition
        RL-SIG, NGV-SIG, its repetition RNGV-SIG) and for NGV-STF,
        NGV-LTF 4.8 / 8 / 14.4 us, data symbols 8 us, midambles after every M data symbols."""
        for bw, mcs, ltf, M in [(10, 2, "1x", 4), (10, 15, "2x-rep", 8), (20, 6, "2x", 16), (20, 0, "1x", 4)]:
            with self.subTest(bw=bw, mcs=mcs, ltf=ltf, M=M):
                p, _ = helpers.build(bw, mcs, ltf, M, "long")
                us = int(bw)                              # samples per microsecond
                m = p.marks
                self.assertEqual([m[f][0] for f in ("L-STF", "L-LTF", "L-SIG", "RL-SIG", "NGV-SIG",
                                                    "RNGV-SIG", "NGV-STF")],
                                 [0, 16 * us, 32 * us, 40 * us, 48 * us, 56 * us, 64 * us])
                tl = ngv_phy.T_LTF_100NS[ltf] * us // 10
                self.assertEqual(m["NGV-LTF"][0], 72 * us)
                d0 = 72 * us + tl
                self.assertEqual(len(m["DATA"]), p.n_sym)
                self.assertEqual(len(m.get("MIDAMBLE", [])), p.n_ma)
                for n, pos in enumerate(m["DATA"]):
                    self.assertEqual(pos, d0 + n * 8 * us + (n // M) * tl)
                for i, pos in enumerate(m.get("MIDAMBLE", [])):
                    self.assertEqual(pos, d0 + (i + 1) * M * 8 * us + i * tl)

    def test_sig_repetition_and_pilots(self):
        """RL-SIG = L-SIG and RNGV-SIG = NGV-SIG on the data tones; pilots carry p_0..p_3 (32-9 to 32-13);
        at 20 MHz each 10 MHz subchannel carries a copy, the upper one rotated by j (32-5).  The pilots are
        compared absolutely, bin by bin: P_k (17-22) x p_n ((17-25), typed) x gamma x N_FFT /
        sqrt(N_SIG^Tone) (Table 32-8: 52 per 10 MHz), so a SIG symbol sent with the wrong p_n (or a
        negated pilot set) fails here."""
        for bw in (10, 20):
            p, _ = helpers.build(bw, 3, "2x", 8, "short")
            n = nfft(bw)
            F = n // 64
            subs = [np.arange(-26, 27)] if bw == 10 else [np.arange(-26, 27) - 32, np.arange(-26, 27) + 32]
            fields = {}
            for f in ("L-SIG", "RL-SIG", "NGV-SIG", "RNGV-SIG"):
                fields[f] = fft_at(p.samples, p.marks[f][0], n, 16 * F)
            for si, kk in enumerate(subs):
                rot = 1.0 if (bw == 10 or si == 0) else 1j
                with self.subTest(bw=bw, sub=si):
                    for a, b, pa, pb in (("L-SIG", "RL-SIG", 0, 1), ("NGV-SIG", "RNGV-SIG", 2, 3)):
                        ya = tones(fields[a], kk[LEGACY_DATA_SC + 26], n)
                        yb = tones(fields[b], kk[LEGACY_DATA_SC + 26], n)
                        self.assertTrue(np.allclose(ya, yb))
                        sc = n / np.sqrt(NTONE_PER_10MHZ["SIG"] * F)
                        self.assertTrue(np.allclose(np.abs(ya), sc))        # BPSK at the (32-9) scale
                        for f, pn in ((a, pa), (b, pb)):
                            pv = tones(fields[f], kk[PILOT_K + 26], n)
                            want = PILOT_P * seq(P_17_25)[pn] * rot * sc
                            self.assertTrue(np.allclose(pv, want, atol=1e-9), (f, pn, pv, want))
                        # BPSK on the real axis after the rotation is undone
                        self.assertTrue(np.allclose((ya / rot).imag, 0, atol=1e-9))
                    # nothing outside -26..26 of each subchannel
                    used = np.zeros(n, bool)
                    for kk2 in subs:
                        used[kk2 % n] = True
                    self.assertTrue(np.allclose(fields["NGV-SIG"][~used], 0, atol=1e-9))
            if bw == 20:
                with self.subTest(bw=bw, dup="upper = j x lower"):
                    lo = tones(fields["L-SIG"], subs[0], n)
                    up = tones(fields["L-SIG"], subs[1], n)
                    self.assertTrue(np.allclose(up, 1j * lo))

    def test_ngv_training_fields(self):
        for bw in (10, 20):
            n = nfft(bw)
            F = n // 64
            nsr = ngv_phy.NSR[bw]
            k = np.arange(-nsr, nsr + 1)
            rot = np.where(k < 0, 1, 1j) if bw == 20 else np.ones(len(k))
            for ltf in ("2x", "1x") + (("2x-rep",) if bw == 10 else ()):
                mcs = 15 if ltf == "2x-rep" else 2
                p, _ = helpers.build(bw, mcs, ltf, 8, "short")
                with self.subTest(bw=bw, ltf=ltf):
                    pos = p.marks["NGV-LTF"][0]
                    if ltf == "1x":
                        seg = p.samples[pos + 16 * F:pos + 48 * F]
                        Y = np.fft.fft(seg)                      # N/2-point: the even tones
                        got = Y[(k[k % 2 == 0] // 2) % (n // 2)]
                        want = (ngv_phy.NGV_LTF_1X[bw] * rot)[k % 2 == 0]
                        sc = (n // 2) / np.sqrt(ngv_phy.NTONE["1x"][bw])
                        self.assertTrue(np.allclose(got, want * sc, atol=1e-9))
                    else:
                        Y = fft_at(p.samples, pos, n, 16 * F)
                        sc = n / np.sqrt(ngv_phy.NTONE[ltf][bw])
                        self.assertTrue(np.allclose(Y[k % n], ngv_phy.NGV_LTF_2X[bw] * rot * sc, atol=1e-9))
                        if ltf == "2x-rep":                       # second 6.4 us period identical
                            a = p.samples[pos + 16 * F:pos + 16 * F + n]
                            b = p.samples[pos + 16 * F + n:pos + 16 * F + 2 * n]
                            self.assertTrue(np.allclose(a[1:], b[1:]))
                    # NGV-STF: the L-STF tones (12 / 24 of them), period 1.6 us
                    pos = p.marks["NGV-STF"][0]
                    Y = np.fft.fft(p.samples[pos + 1:pos + 1 + n])
                    self.assertEqual(int(np.sum(np.abs(Y) > 1e-6)), 12 * bw // 10)

    def test_stf_fields_absolute(self):
        """L-STF (32-6) and NGV-STF (32-16), bin by bin, against values typed from the standard: the
        L-STF is (19-8) per 10 MHz subchannel i_BW on tones k - K_shift(i_BW), K_shift = +-32 at 20 MHz,
        times gamma_(k - K_shift) of (32-5) and eta (sqrt 2 for NGV-MCS 0 / 15 with 1 SS at 10 MHz);
        the NGV-STF is (19-19) / (19-20) (via (32-14)/(32-15) and (21-29)/(21-30)) times gamma_k; both
        scaled by N_FFT / sqrt(N^Tone) (Table 32-8: 12 per 10 MHz).  Both fields have tones only at
        multiples of 4, so a window starting 1.6 us into the field is aligned with the DFT period."""
        S = np.sqrt(0.5) * seq(L_STF_17_6)
        for bw, mcs, ltf in ((10, 2, "2x"), (10, 0, "2x"), (10, 15, "2x-rep"), (20, 2, "2x"), (20, 0, "1x"),
                             (20, 15, "1x")):
            p, _ = helpers.build(bw, mcs, ltf, 8, "short")
            n = nfft(bw)
            F = n // 64
            eta = np.sqrt(2.0) if (bw == 10 and mcs in (0, 15)) else 1.0
            k53 = np.arange(-26, 27)
            want = np.zeros(n, complex)
            for ks in ((0,) if bw == 10 else (32, -32)):                 # K_shift(i_BW), (32-6)
                t = k53 - ks
                want[t % n] += gamma_typed(t, bw) * S
            want *= eta * n / np.sqrt(NTONE_PER_10MHZ["L-STF"] * F)
            with self.subTest(bw=bw, mcs=mcs, field="L-STF"):
                pos = p.marks["L-STF"][0]
                Y = np.fft.fft(p.samples[pos + 16 * F:pos + 16 * F + n])
                self.assertTrue(np.allclose(Y, want, atol=1e-9))
            nsr = 28 if bw == 10 else 58
            k = np.arange(-nsr, nsr + 1)
            vals = np.sqrt(0.5) * seq(HT_STF_20 if bw == 10 else HT_STF_40)
            want = np.zeros(n, complex)
            want[k % n] = gamma_typed(k, bw) * vals
            want *= n / np.sqrt(NTONE_PER_10MHZ["NGV-STF"] * F)
            with self.subTest(bw=bw, mcs=mcs, field="NGV-STF"):
                pos = p.marks["NGV-STF"][0]
                Y = np.fft.fft(p.samples[pos + 16 * F:pos + 16 * F + n])
                self.assertTrue(np.allclose(Y, want, atol=1e-9))

    def test_data_pilots_and_midambles(self):
        """Pilots of data symbol n: Psi_{(n+i) mod 4|6} p_{n+4} on {-22,-8,8,22} | {+-12,+-26,+-54}
        (32-30/32-31/32-33); the n-th midamble and the M symbols after it are multiplied by p_n (32-32)."""
        for bw, M in ((10, 4), (20, 8)):
            p, _ = helpers.build(bw, 1, "2x", M, "long")
            n = nfft(bw)
            F = n // 64
            nsr = ngv_phy.NSR[bw]
            k = np.arange(-nsr, nsr + 1)
            rot = np.where(k < 0, 1, 1j) if bw == 20 else np.ones(len(k))
            ltf_ref = fft_at(p.samples, p.marks["NGV-LTF"][0], n, 16 * F)
            for i, pos in enumerate(p.marks.get("MIDAMBLE", [])):
                with self.subTest(bw=bw, midamble=i):
                    Y = fft_at(p.samples, pos, n, 16 * F)
                    self.assertTrue(np.allclose(Y, ltf_ref * pilot_polarity(i), atol=1e-9))
            psc = ngv_phy.PILOT_SC[bw]
            sc = n / np.sqrt(ngv_phy.NTONE["Data"][bw])
            for s, pos in enumerate(p.marks["DATA"]):
                with self.subTest(bw=bw, symbol=s):
                    Y = fft_at(p.samples, pos, n, 16 * F)
                    q = 1.0 if s < M else pilot_polarity((s - M) // M)
                    want = ngv_phy.pilot_values(bw, s) * pilot_polarity(s + 4) * q
                    got = Y[psc % n] / sc / rot[psc + nsr]
                    self.assertTrue(np.allclose(got, want, atol=1e-9))
                    d = Y[ngv_phy.DATA_SC[bw] % n] / sc / rot[ngv_phy.DATA_SC[bw] + nsr] * q
                    self.assertTrue(np.allclose(d, p.const[s], atol=1e-9))
                    unused = np.ones(n, bool)
                    unused[np.concatenate([ngv_phy.DATA_SC[bw], psc]) % n] = False
                    self.assertTrue(np.allclose(Y[unused], 0, atol=1e-9))

    def test_power_and_boost(self):
        """Equation (32-3): every field at unit mean power per sample (one chain), except L-STF and
        L-LTF at eta^2 = 2 for NGV-MCS 0 / 15 at 10 MHz (32.3.7.3)."""
        for bw, mcs, ltf in ((10, 0, "2x"), (10, 15, "2x-rep"), (10, 4, "1x"), (20, 0, "2x"), (20, 9, "1x")):
            p, _ = helpers.build(bw, mcs, ltf, 8, "long")
            eta2 = 2.0 if (bw == 10 and mcs in (0, 15)) else 1.0
            us = bw
            for f, length, want in (("L-STF", 16 * us, eta2), ("L-LTF", 16 * us, eta2),
                                    ("L-SIG", 8 * us, 1.0), ("NGV-SIG", 8 * us, 1.0), ("NGV-STF", 8 * us, 1.0),
                                    ("NGV-LTF", ngv_phy.T_LTF_100NS[ltf] * us // 10, 1.0)):
                with self.subTest(bw=bw, mcs=mcs, field=f):
                    pos = p.marks[f][0]
                    seg = p.samples[pos + 1:pos + length - 1]
                    self.assertAlmostEqual(float(np.mean(np.abs(seg) ** 2)), want, delta=0.25 * want)
            with self.subTest(bw=bw, mcs=mcs, field="DATA"):
                pw = np.mean([np.mean(np.abs(p.samples[q + 1:q + 8 * us - 1]) ** 2) for q in p.marks["DATA"]])
                self.assertAlmostEqual(float(pw), 1.0, delta=0.1)


if __name__ == "__main__":
    unittest.main()
