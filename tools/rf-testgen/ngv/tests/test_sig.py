# SPDX-License-Identifier: MIT
"""SIG fields: CRC vectors, NGV-SIG (Table 32-10), L-SIG LENGTH (32-8)/(32-42), RX symbol count."""
import itertools
import unittest
from math import ceil

import numpy as np

import helpers
from ngv import ngv_phy
from ngv.common import bits_to_int, crc8_ht, lsig_bits, parse_lsig, viterbi_decode, bcc_encode
from ngv.ngv_phy import NgvConfig, ngv_sig_bits, parse_ngv_sig


class TestCrc(unittest.TestCase):

    def test_ht_sig_example(self):
        """19.3.9.4.4: m0..m33 = 1111000100100110000000001110000000 -> c7..c0 = 10101000."""
        m = [int(c) for c in "1111000100100110000000001110000000"]
        self.assertEqual(crc8_ht(m), [1, 0, 1, 0, 1, 0, 0, 0])

    def test_he_sig_a_4bit_example(self):
        """27.3.11.7.3 (HE-SIG-A, L = 41): the 42-bit example quoted in ubx-v2x crc8.m -> 0111."""
        m = [1, 1, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0,
             0, 0, 0, 0, 1, 0, 0, 1, 1, 0, 1, 0]
        self.assertEqual(crc8_ht(m)[:4], [0, 1, 1, 1])


class TestNgvSig(unittest.TestCase):

    def test_fields_roundtrip(self):
        """Every supported field combination: B0-B23 as Table 32-10 places them, CRC over B0-B13,
        tail zero, parse back."""
        for bw in (10, 20):
            for mcs in ngv_phy.VALID_MCS[bw]:
                ltfs = ["2x-rep"] if (bw == 10 and mcs == 15) else ["2x", "1x"]
                for ltf, mid, extra in itertools.product(ltfs, (4, 8, 16), (0, 1)):
                    with self.subTest(bw=bw, mcs=mcs, ltf=ltf, mid=mid, extra=extra):
                        cfg = NgvConfig(bw=bw, mcs=mcs, ltf=ltf, midamble=mid).validated()
                        b = ngv_sig_bits(cfg, extra)
                        self.assertEqual(len(b), 24)
                        self.assertEqual(bits_to_int(b[0:2]), 0)
                        self.assertEqual(b[2], 0 if bw == 10 else 1)
                        self.assertEqual(bits_to_int(b[3:7]), mcs)
                        self.assertEqual(b[7], 0)
                        self.assertEqual(bits_to_int(b[8:10]), {4: 0, 8: 1, 16: 2}[mid])
                        self.assertEqual(b[10], 0 if ltf == "2x" else 1)   # 2x-rep: reserved, 1
                        self.assertEqual(b[11], extra)
                        self.assertEqual(b[12], 0)
                        self.assertEqual(b[13], 1)
                        self.assertEqual(list(b[14:18]), crc8_ht(b[0:14])[:4])
                        self.assertFalse(b[18:].any())
                        f = parse_ngv_sig(b)
                        self.assertTrue(f["valid"])
                        self.assertEqual((f["bw"], f["mcs"], f["ltf"], f["midamble"], f["ldpc_extra"]),
                                         (bw, mcs, ltf, mid, extra))

    def test_crc_single_bit_errors(self):
        """The 4-bit CRC is the first four output bits (c7..c4, the D^7..D^4 remainder terms) of the
        HT-SIG CRC-8.  A single error in B0-B11 or in the CRC itself is detected.  An error in B12 or
        B13 is not: it changes the remainder by D^9 or D^8 mod G(D) = D^3+D^2+D or D^2+D+1, which
        lies wholly in the four bits that are not sent.  (B13 is Reserved = 1 and B12 is LTF
        Repetition, so a receiver still catches those through the field checks.)"""
        cfg = NgvConfig(bw=10, mcs=3, ltf="1x", midamble=8).validated()
        b = ngv_sig_bits(cfg, 1)
        for i in range(18):
            with self.subTest(bit=i):
                e = b.copy()
                e[i] ^= 1
                f = parse_ngv_sig(e)
                if i in (12, 13):
                    self.assertTrue(f["crc_ok"])
                    if i == 13:
                        self.assertFalse(f["valid"])
                else:
                    self.assertFalse(f["crc_ok"])

    def test_bcc_terminated(self):
        """NGV-SIG/L-SIG are BCC encoded with 6 tail zeros: a 24-bit block decodes alone."""
        cfg = NgvConfig(bw=20, mcs=9, ltf="1x", midamble=16).validated()
        b = ngv_sig_bits(cfg, 0)
        llr = 1.0 - 2.0 * bcc_encode(b)
        self.assertTrue(np.array_equal(viterbi_decode(llr, 24, terminated=True), b))


class TestLength(unittest.TestCase):

    def test_lsig_length_formula(self):
        """Equation (32-8) on Equation (32-42): LENGTH = (TXTIME - 40)/8 x 3 - 3, LENGTH mod 3 = 0, and
        a clause 17 receiver at 3 Mb/s expects ceil((16 + 8 LENGTH + 6)/24) symbols = (TXTIME - 40)/8,
        i.e. exactly the rest of the PPDU (Equation (17-11)); 32-39/32-40 give N_SYM and N_MA back."""
        for ltf in ("2x", "1x", "2x-rep"):
            for M in (4, 8, 16):
                for n_sym in list(range(1, 70)) + [100, 257, 500, 1000, 1300]:
                    n_ma = ngv_phy.n_midambles(n_sym, M)
                    tx = ngv_phy.txtime_us(n_sym, n_ma, ltf)
                    if tx > 10968:
                        continue
                    for extra in (0, 1):
                        if n_sym - extra < 1:
                            continue
                        with self.subTest(ltf=ltf, M=M, n_sym=n_sym, extra=extra):
                            L = ngv_phy.l_length_from_txtime(tx)
                            self.assertEqual(L, (tx - 40) // 8 * 3 - 3)
                            self.assertEqual(L % 3, 0)
                            self.assertLessEqual(L, 4095)
                            self.assertEqual(ceil((16 + 8 * L + 6) / 24), (tx - 40) // 8)
                            self.assertEqual(ngv_phy.rx_symbol_counts(L, ltf, M, extra),
                                             (n_sym, n_sym - extra, n_ma))
                            # the L-SIG itself
                            ls = parse_lsig(lsig_bits(3.0, L))
                            self.assertEqual((ls["rate"], ls["rate_bits"], ls["length"], ls["parity_ok"]),
                                             (3.0, "1101", L, True))

    def test_txtime_examples(self):
        """Hand-computed TXTIME values (Equation (32-42))."""
        # 2x, N_SYM 10, M 8: N_MA = 1, LTFs 2 x 8 us -> 40 + 32 + 80 + 16 = 168
        self.assertEqual(ngv_phy.txtime_us(10, 1, "2x"), 168)
        # 1x, N_SYM 10, N_MA 2: LTFs 3 x 4.8 = 14.4 -> 8 x ceil(14.4/8) = 16 -> 40 + 32 + 80 + 16 = 168
        self.assertEqual(ngv_phy.txtime_us(10, 2, "1x"), 168)
        # 2x-Repeat, N_SYM 5, N_MA 1: 2 x 14.4 = 28.8 -> 32 -> 40 + 32 + 40 + 32 = 144
        self.assertEqual(ngv_phy.txtime_us(5, 1, "2x-rep"), 144)
        # the longest 11p-decodable PPDU: L_LENGTH 4095 <-> TXTIME 10 968 us = aPPDUMaxTime
        self.assertEqual(ngv_phy.l_length_from_txtime(10968), 4095)

    def test_waveform_duration(self):
        """The generated waveform is as long as TXTIME minus the 1x/2x-Repeat rounding of (32-42)."""
        for bw, mcs, ltf, M in [(10, 0, "2x", 4), (10, 4, "1x", 8), (10, 15, "2x-rep", 16),
                                (20, 9, "1x", 4), (20, 2, "2x", 16)]:
            with self.subTest(bw=bw, mcs=mcs, ltf=ltf, M=M):
                p, _ = helpers.build(bw, mcs, ltf, M, "long")
                x = ngv_phy.T_LTF_100NS[ltf] * (1 + p.n_ma)
                rounding = (80 * ceil(x / 80) - x) / 10.0
                self.assertAlmostEqual(p.duration_us, p.txtime - rounding, places=6)


def _sig(bw=10, mcs=0, nss=1, mid_code=1, b10=0, b11=0, b12=0, b13=1, version=0):
    """24 NGV-SIG bits laid out by hand from Table 32-10 (CRC by crc8_ht, checked in TestCrc)."""
    b = [version & 1, version >> 1, 0 if bw == 10 else 1] + [(mcs >> i) & 1 for i in range(4)] + \
        [nss - 1, mid_code & 1, mid_code >> 1, b10, b11, b12, b13]
    return np.array(b + crc8_ht(b)[:4] + [0] * 6, np.uint8)


class TestModes(unittest.TestCase):
    """Reserved NGV-SIG Indication (32.3.14): an NGV-SIG whose field combination is not a Clause 32 mode
    of operation; Table 32-11 N_NGV-LTF; the NGV ranging NDP (32.3.16)."""

    def test_reserved_combinations(self):
        bad = {"2 SS with NGV-LTF-1x (32.3.8.10)": dict(bw=20, mcs=3, nss=2, b10=1),
               "2 SS with NGV-LTF-1x at 10 MHz": dict(bw=10, mcs=0, nss=2, b10=1),
               "B12 with NGV-MCS 3 (32.3.16: NDP uses NGV-MCS 0)": dict(bw=20, mcs=3, b12=1),
               "B12 with NGV-LTF-1x (32.3.16: NDP uses 2x)": dict(bw=20, mcs=0, b10=1, b12=1),
               "B12 with B11 = 1 (an NDP has no Data field)": dict(bw=10, mcs=0, b11=1, b12=1),
               "B12 with 10 MHz NGV-MCS 15 (2x-Repeat)": dict(bw=10, mcs=15, b10=1, b12=1),
               "Reserved B13 = 0": dict(b13=0),
               "midamble code 3": dict(mid_code=3), "NGV-MCS 9 at 10 MHz": dict(mcs=9),
               "NGV-MCS 12": dict(bw=20, mcs=12), "NGV-MCS 15 with 2 SS": dict(bw=20, mcs=15, nss=2),
               "2x-Repeat with B10 = 0": dict(bw=10, mcs=15, b10=0)}
        for name, kw in bad.items():
            with self.subTest(reserved=name):
                f = parse_ngv_sig(_sig(**kw))
                self.assertTrue(f["crc_ok"])
                self.assertTrue(f["reserved"])
                self.assertFalse(f["filtered"])
                self.assertFalse(f["valid"])
        good = {"NDP 1 SS, LTF_REP 1": dict(bw=10, mcs=0, b12=1), "NDP 2 SS, LTF_REP 1": dict(bw=20, nss=2, b12=1),
                "2 SS 2x": dict(bw=20, mcs=9, nss=2), "1 SS 1x": dict(bw=10, mcs=8, b10=1),
                "10 MHz DCM 2x-Repeat": dict(bw=10, mcs=15, b10=1), "20 MHz DCM 1x": dict(bw=20, mcs=15, b10=1)}
        for name, kw in good.items():
            with self.subTest(mode=name):
                f = parse_ngv_sig(_sig(**kw))
                self.assertTrue(f["valid"])
                self.assertFalse(f["reserved"] or f["filtered"])

    def test_phy_version_filtered(self):
        """32.3.14: the PHY checks the PHY Version (B0-B1) on its own; a value other than 0 (Table 32-10:
        1-3 reserved) gives PHY-RXSTART.indication(RXVECTOR) then PHY-RXEND.indication(Filtered) - not
        a Reserved NGV-SIG Indication (FormatViolation).  The word is still not 'valid' (not decoded,
        not accepted by the NGV signature)."""
        for version in (1, 2, 3):
            for kw in (dict(bw=10, mcs=3), dict(bw=20, mcs=9, b10=1), dict(bw=10, mcs=15, b10=1),
                       dict(bw=20, mcs=0, b12=1)):
                with self.subTest(version=version, mode=kw):
                    f = parse_ngv_sig(_sig(version=version, **kw))
                    self.assertTrue(f["crc_ok"])
                    self.assertEqual(f["version"], version)
                    self.assertTrue(f["filtered"])
                    self.assertFalse(f["reserved"])
                    self.assertFalse(f["valid"])
            with self.subTest(version=version, mode="also reserved (B13 = 0)"):
                f = parse_ngv_sig(_sig(version=version, b13=0))
                self.assertTrue(f["filtered"] and f["reserved"])
                self.assertFalse(f["valid"])
        f = parse_ngv_sig(_sig(version=0, bw=10, mcs=3))
        self.assertFalse(f["filtered"])
        self.assertTrue(f["valid"])

    def test_valid_word_count(self):
        """The words parse_ngv_sig accepts, against a count by hand: data PPDUs (B12 = 0) 10 MHz 1 SS
        (9 NGV-MCS x 2 LTF formats + DCM 2x-Repeat) = 19, 10 MHz 2 SS 9 x 2x = 9, 20 MHz 1 SS 11 x 2 = 22,
        20 MHz 2 SS 10 x 2x = 10, each x 3 midamble codes x 2 (B11): 114 + 54 + 132 + 60 = 360; ranging
        NDPs with LTF repetition (B12 = 1: NGV-MCS 0, 2x, B11 = 0) 2 BW x 2 N_SS x 3 = 12."""
        n = 0
        n_ndp = 0
        for v in range(1 << 14):
            b = [(v >> i) & 1 for i in range(14)]
            if parse_ngv_sig(np.array(b + crc8_ht(b)[:4] + [0] * 6, np.uint8))["valid"]:
                n += 1
                n_ndp += b[12]
        self.assertEqual((n - n_ndp, n_ndp), (114 + 54 + 132 + 60, 12))

    def test_ltf_rep_only_in_ndp(self):
        """Table 32-10 B12 is 1 only for an NGV ranging NDP (no Data field), which is not generated."""
        with self.assertRaises(ValueError):
            NgvConfig(bw=10, mcs=3, ltf="2x", midamble=8, ltf_rep=1).validated()
        apep = helpers.ngv_mac.build_ampdu(helpers.mpdus_for("short", 10, 3, "2x", 8))
        with self.assertRaises(ValueError):
            ngv_phy.NgvPpdu(apep, NgvConfig(bw=10, mcs=3, ltf="2x", midamble=8, ltf_rep=1))

    def test_ngv_ltf_weights(self):
        """(32-26) P_NGV-LTF = [P2x2 P2x2], P2x2 = rows/columns 1-2 of P4x4 (19-27); (32-27) weights NGV-LTF
        symbol n of stream m by [A]_{m,n+1}."""
        p4 = np.array([[1, -1, 1, 1], [1, 1, -1, 1], [1, 1, 1, -1], [-1, 1, 1, 1]])     # (19-27)
        p2 = p4[:2, :2]
        self.assertTrue(np.array_equal(ngv_phy.P_NGV_LTF, np.hstack([p2, p2])))
        self.assertEqual(list(ngv_phy.ngv_ltf_weights(1)), [1])
        self.assertEqual(list(ngv_phy.ngv_ltf_weights(2)), [1, -1])
        self.assertEqual(list(ngv_phy.ngv_ltf_weights(4)), [1, -1, 1, -1])
        self.assertEqual(list(ngv_phy.ngv_ltf_weights(4, stream=2)), [1, 1, 1, 1])

    def test_rx_plan(self):
        """N_NGV-LTF = N_SS (LTF_REP + 1) enters T_NGV-PREAMBLE and the midambles of (32-39)/(32-40)."""
        # 10 MHz, 2 SS, NGV-MCS 3, 2x, M = 8, N_SYM 10: N_MA 1, TXTIME 40+32+80+8 ceil(32/8) = 184, L 51
        self.assertEqual(ngv_phy.txtime_us(10, 1, "2x", n_ltf=2), 184)
        f = parse_ngv_sig(_sig(bw=10, mcs=3, nss=2))
        p = ngv_phy.rx_plan(51, f)
        self.assertEqual((p["ndp"], p["n_ltf"], p["n_sym"], p["n_ma"]), (False, 2, 10, 1))
        # ...but no transmitter sends it: for N_SYM,init 10 (B11 = 0) the LDPC process (N_pld 2080,
        # N_avbits 4160, 3 x 1944, N_shrt 836, N_punc 836) adds a symbol, and N_SYM,init 9 (B11 = 1) does
        # not.  At 176 us (L_LENGTH 48, N_SYM 9, N_MA 1) both B11 values are conformant.
        self.assertFalse(p["conformant"])
        self.assertIn("B11 = 0", p["nonconformant"][0])
        self.assertFalse(ngv_phy.rx_plan(51, parse_ngv_sig(_sig(bw=10, mcs=3, nss=2, b11=1)))["conformant"])
        for b11 in (0, 1):
            p = ngv_phy.rx_plan(48, parse_ngv_sig(_sig(bw=10, mcs=3, nss=2, b11=b11)))
            self.assertEqual((p["n_sym"], p["n_sym_init"], p["n_ma"], p["conformant"]), (9, 9 - b11, 1, True))
        with self.assertRaises(ValueError):                  # B12 = 1 is an NDP: L 51 does not fit
            ngv_phy.rx_plan(51, parse_ngv_sig(_sig(bw=10, mcs=0, b12=1)))
        # NDPs: TXTIME 72 + 8 N_NGV-LTF -> L_LENGTH 12 / 15 / 21
        for kw, n_ltf, L in ((dict(), 1, 12), (dict(b12=1), 2, 15), (dict(nss=2), 2, 15),
                             (dict(nss=2, b12=1), 4, 21)):
            with self.subTest(ndp=kw):
                self.assertEqual(ngv_phy.ndp_l_length(n_ltf), L)
                p = ngv_phy.rx_plan(L, parse_ngv_sig(_sig(bw=20, mcs=0, **kw)))
                self.assertEqual((p["ndp"], p["n_ltf"], p["n_sym"]), (True, n_ltf, 0))
        # L 15 with 1 SS, B12 = 0, NGV-MCS 0, 2x: N_SYM 1 data PPDU (not an NDP)
        p = ngv_phy.rx_plan(15, parse_ngv_sig(_sig(bw=10, mcs=0)))
        self.assertEqual((p["ndp"], p["n_sym"]), (False, 1))
        with self.assertRaises(ValueError):                  # 1x at the 1-LTF NDP length: no data symbol
            ngv_phy.rx_plan(12, parse_ngv_sig(_sig(bw=10, mcs=0, b10=1)))
        # (32-39)/(32-40) invert (32-42) with N_NGV-LTF = 2 as well
        for M in (4, 8, 16):
            for n_sym in list(range(1, 40)) + [100, 333]:
                n_ma = ngv_phy.n_midambles(n_sym, M)
                L = ngv_phy.l_length_from_txtime(ngv_phy.txtime_us(n_sym, n_ma, "2x", n_ltf=2))
                f = parse_ngv_sig(_sig(bw=20, mcs=4, nss=2, mid_code={4: 0, 8: 1, 16: 2}[M]))
                with self.subTest(M=M, n_sym=n_sym):
                    p = ngv_phy.rx_plan(L, f)
                    self.assertEqual((p["n_sym"], p["n_ma"], p["n_ltf"]), (n_sym, n_ma, 2))

    def test_rx_counts_any_length(self):
        """32.3.14 has no LENGTH divisibility check: (32-39)/(32-40) take floors of (L_LENGTH + 3) x 8 / 3,
        so an L_LENGTH that is not a multiple of 3 still gives a symbol plan.  The round-3 review's case:
        10 MHz NGV-MCS 3, 2x, M 8, N_SYM 11, N_MA 1 (TXTIME 176 us, L_LENGTH 48) sent with L_LENGTH 49
        (RXTIME (32-41) = ceil(52/3) x 8 + 40 = 184 us) gives N_SYM,RX 11 and N_MA,RX 1 too.  Checked
        against the exact rational arithmetic of the two equations for every L_LENGTH 1..4095."""
        from fractions import Fraction
        self.assertEqual(ngv_phy.rx_symbol_counts(49, "2x", 8, 0), (11, 11, 1))
        self.assertEqual(ngv_phy.rx_symbol_counts(50, "2x", 8, 0), (11, 11, 1))
        self.assertEqual(ngv_phy.rx_symbol_counts(48, "2x", 8, 0), (11, 11, 1))
        self.assertEqual(ngv_phy.rx_symbol_counts(47, "2x", 8, 0), (10, 10, 1))
        from math import floor
        for ltf in ("2x", "1x", "2x-rep"):
            for M in (4, 8, 16):
                for n_ltf in (1, 2):
                    t_ltf = Fraction(ngv_phy.T_LTF_100NS[ltf], 10) * n_ltf          # us
                    t_pre = 4 * 8 + t_ltf
                    for L in range(1, 4096):
                        x = Fraction((L + 3) * 8, 3)
                        n_ma = floor((x - t_pre - 8) / (t_ltf + M * 8))          # (32-40)
                        n_sym = floor((x - t_pre - n_ma * t_ltf) / 8)           # (32-39), N'_SYM,RX
                        if n_ma < 0:
                            n_ma = 0
                            n_sym = floor((x - t_pre) / 8)
                        got = ngv_phy.rx_symbol_counts(L, ltf, M, 0, n_ltf)
                        if got != (n_sym, n_sym, n_ma):
                            self.fail("L %d %s M %d N_LTF %d: %s, want %s" % (L, ltf, M, n_ltf, got,
                                                                             (n_sym, n_sym, n_ma)))


class TestEtsiProfile(unittest.TestCase):

    def test_table6(self):
        """ETSI EN 303 797 V2.1.1 cl. 4.3.5 Table 6 (Profile 2), typed by modulation name: NUM_SS 1,
        LTF_REP 0, NGV_LTF_TYPE BPSK-DCM -> NGV-LTF-2x-Repeat, BPSK / QPSK / 16-QAM -> NGV-LTF-2x,
        64-QAM / 256-QAM -> NGV-LTF-1x, MIDAMBLE_PERIODICITY 4/8/16.  Over every 802.11-2024 mode the
        generator accepts: Profile 2 exactly when the LTF is the Table 6 one; 20 MHz NGV-MCS 15 never
        (Table 6's 2x-Repeat exists only at 10 MHz, 32.3.8.10)."""
        table6 = {"BPSK-DCM": "2x-rep", "BPSK": "2x", "QPSK": "2x", "16-QAM": "2x", "64-QAM": "1x",
                  "256-QAM": "1x"}
        n_profile = 0
        for bw, mcs, ltf, M in helpers.all_configs():
            name = "BPSK-DCM" if mcs == 15 else ngv_phy.MOD_NAME[ngv_phy.MCS_TABLE[mcs][0]]
            want = ltf == table6[name] and ngv_phy.NgvConfig(bw=bw, mcs=mcs, ltf=ltf, midamble=M).validated()
            with self.subTest(bw=bw, mcs=mcs, ltf=ltf, M=M):
                self.assertEqual(ngv_phy.etsi_profile2(bw, mcs, ltf, M), bool(want))
                self.assertFalse(ngv_phy.etsi_profile2(bw, mcs, ltf, M, nss=2))
                self.assertFalse(ngv_phy.etsi_profile2(bw, mcs, ltf, M, ltf_rep=1))
            n_profile += bool(want)
        # 10 MHz: 9 non-DCM NGV-MCS + DCM, 20 MHz: 10 non-DCM (no DCM), x 3 midamble periodicities
        self.assertEqual(n_profile, (10 + 10) * 3)
        self.assertFalse(any(ngv_phy.etsi_profile2(20, 15, ltf, 8) for ltf in ("2x", "1x", "2x-rep")))


if __name__ == "__main__":
    unittest.main()
