# SPDX-License-Identifier: MIT
"""
Known-answer tests that do not share code or tables with the transmitter/receiver.

The sequences below were typed in from IEEE Std 802.11-2024 (numeric constants only; read off the PDF
by glyph position with work/rv1fix/extract_seqs.py and by eye) as compact strings: '+' = 1, '-' = -1,
'0' = 0, 'p' = 1+j, 'm' = -1-j.  A later edit to a table in ngv/ that disagrees with the standard fails
here, even though TX and RX would still agree with each other.

  (17-25)        pilot polarity p_0..p_126           17.3.5.5   scrambler output, all-ones state
  (17-6)         L-STF tones -26..26 (x sqrt(13/6))  (32-18)/(32-19) LTF_left / LTF_right
  (32-20)        NGV-LTF-1x 10 MHz, k = -28..28      (32-22)    NGV-LTF-1x 20 MHz, k = -58..58
  (32-21)        NGV-LTF-2x 10 MHz                   (32-23)    NGV-LTF-2x 20 MHz
  Tables 19-19 / 19-20 (N_STS = 1)  pilot patterns   (32-30)/(32-31)  pilot tones
  (32-34)/(32-35) data tone maps M^r                 (17-23)/(17-24) legacy tone map and pilots
  Tables 17-15..17-18, Figures 21-24/21-25  constellation bit labels
  Figure 19-12   direction of the cyclic-permutation matrices of the LDPC parity-check matrices
  Annex I        Tables I-7..I-11 (SIGNAL: BCC 1/2, 48-bit interleaver, BPSK, pilots p_0) and I-15, I-16,
                 I-19, I-20 (first DATA symbol: BCC 3/4 puncturing, 16-QAM interleaver, pilots p_1),
                 Tables I-17/I-18 entries, (17-15)/(17-16) written out
"""
import unittest

import numpy as np

import helpers  # noqa: F401  (sets sys.path)
from ngv import common, ldpc, ngv_phy
from ngv.ldpc_tables import PROTOTYPES, Z

P_17_25 = ("++++---+----++-+--++-++-++++++-+++-++--+++-+---+-+--+--+++++--++--+-+-++---++----+--+-++++-+-+-+"
           "-----+-++-+-+++--+---+++-------")
SCRAMBLER_ALL_ONES = ("0000111011110010110010010000001000100110001011101011011000001100110101001110011110110100"
                      "001010101111101001010001101110001111111")
L_STF_17_6 = "00p000m000p000m000m000p0000000m000m000p000p000p000p00"
LTF_LEFT = "++--++-+-++++++--++-+-++++"
LTF_RIGHT = "+--++-+-+-----++--+-+-++++"
NGV_LTF_1X_10 = "+0+0-0+0-0-0+0+0+0-0+0+0+0+000-0+0-0-0-0-0-0+0-0-0-0+0+0-"
NGV_LTF_1X_20 = ("+0-0+0-0-0+0+0+0-0+0+0+0+0+0-0+0-0-0-0-0-0+0-0-0-0+0+0-0+000-0+0+0-0+0-0-0+0+0+0-0+0+0+0+0+0-0+0"
                 "-0-0-0-0-0+0-0-0-0+0+")
NGV_LTF_2X_20_MIDDLE = "---+000-++-"
PSI_10, PSI_20 = "+++-", "+++--+"
# (19-19) HTS_{-28,28} and (19-20) HTS_{-58,58} (x sqrt(1/2)), typed off the rendered page; (32-14)/(32-15)
# take the NGV-STF from VHTS (21-29)/(21-30) = these.  No rotation is shown in them (32.3.8.9 NOTE): the
# NGV-STF gets gamma_k of (32-5) through (32-16).
HT_STF_20 = "0000p000m000p000m000m000p000" + "0000m000m000p000p000p000p0000"
HT_STF_40 = ("00p000m000p000m000m000p000" + "0000m000m000p000p000p000p00000" +
             "0000000000p000m000p000m000m000p" + "0000000m000m000p000p000p000p00")


def seq(s):
    return np.array([{"+": 1, "-": -1, "0": 0, "p": 1 + 1j, "m": -1 - 1j}[c] for c in s])


class TestSequences(unittest.TestCase):

    def test_pilot_polarity_and_scrambler(self):
        self.assertEqual(len(P_17_25), 127)
        self.assertTrue(np.array_equal(common.PILOT_POLARITY, seq(P_17_25)))
        self.assertEqual("".join(map(str, common.scrambler_period(0x7F))), SCRAMBLER_ALL_ONES)
        # (17-25) is that scrambler output with 1 -> -1, 0 -> +1
        self.assertTrue(np.array_equal(seq(P_17_25), 1 - 2 * np.array([int(c) for c in SCRAMBLER_ALL_ONES])))

    def test_legacy_training(self):
        self.assertEqual(len(L_STF_17_6), 53)
        self.assertTrue(np.allclose(common.L_STF_26, np.sqrt(0.5) * seq(L_STF_17_6)))
        self.assertTrue(np.array_equal(common.LTF_LEFT, seq(LTF_LEFT)))
        self.assertTrue(np.array_equal(common.LTF_RIGHT, seq(LTF_RIGHT)))
        self.assertTrue(np.array_equal(common.L_LTF_26, np.concatenate([seq(LTF_LEFT), [0], seq(LTF_RIGHT)])))

    def test_ngv_ltf(self):
        L, R = seq(LTF_LEFT), seq(LTF_RIGHT)
        self.assertEqual((len(NGV_LTF_1X_10), len(NGV_LTF_1X_20)), (57, 117))
        self.assertTrue(np.array_equal(ngv_phy.NGV_LTF_1X[10], seq(NGV_LTF_1X_10)))
        self.assertTrue(np.array_equal(ngv_phy.NGV_LTF_1X[20], seq(NGV_LTF_1X_20)))
        self.assertTrue(np.array_equal(ngv_phy.NGV_LTF_2X[10], np.concatenate([[1, 1], L, [0], R, [-1, -1]])))
        self.assertTrue(np.array_equal(ngv_phy.NGV_LTF_2X[20],
                                       np.concatenate([L, [1], R, seq(NGV_LTF_2X_20_MIDDLE), L, [1], R])))

    def test_ngv_stf(self):
        """(32-14)/(32-15): VHT-STF 20/40 MHz = the L-STF tones per 10 MHz subchannel."""
        stf = seq(L_STF_17_6) * np.sqrt(0.5)
        self.assertTrue(np.allclose(ngv_phy.ngv_stf_vals(10), np.concatenate([[0, 0], stf, [0, 0]])))
        want = np.zeros(117, complex)
        want[np.arange(53) + 58 - 32 - 26] += stf
        want[np.arange(53) + 58 + 32 - 26] += stf
        self.assertTrue(np.allclose(ngv_phy.ngv_stf_vals(20), want))
        # and against (19-19)/(19-20) as typed
        self.assertEqual((len(HT_STF_20), len(HT_STF_40)), (57, 117))
        self.assertTrue(np.allclose(ngv_phy.ngv_stf_vals(10), np.sqrt(0.5) * seq(HT_STF_20)))
        self.assertTrue(np.allclose(ngv_phy.ngv_stf_vals(20), np.sqrt(0.5) * seq(HT_STF_40)))

    def test_pilots_and_tone_maps(self):
        self.assertTrue(np.array_equal(ngv_phy.PSI[10], seq(PSI_10)))
        self.assertTrue(np.array_equal(ngv_phy.PSI[20], seq(PSI_20)))
        self.assertEqual(list(ngv_phy.PILOT_SC[10]), [-22, -8, 8, 22])
        self.assertEqual(list(ngv_phy.PILOT_SC[20]), [-54, -26, -12, 12, 26, 54])
        mr = {10: ((-28, -23, 28), (-21, -9, 27), (-7, -1, 26), (1, 7, 25), (9, 21, 24), (23, 28, 23)),
              20: ((-58, -55, 58), (-53, -27, 57), (-25, -13, 56), (-11, -2, 55), (2, 11, 52), (13, 25, 51),
                   (27, 53, 50), (55, 58, 49))}
        for bw in (10, 20):
            ks = [k for lo, hi, _ in mr[bw] for k in range(lo, hi + 1)]
            idx = [k + off for lo, hi, off in mr[bw] for k in range(lo, hi + 1)]
            self.assertEqual(idx, list(range(len(idx))))               # M^r(k) = 0, 1, 2, ... in k order
            self.assertEqual(list(ngv_phy.DATA_SC[bw]), ks)
        m17 = ((0, 4, -26), (5, 17, -25), (18, 23, -24), (24, 29, -23), (30, 42, -22), (43, 47, -21))
        self.assertEqual(list(common.LEGACY_DATA_SC), [k + off for lo, hi, off in m17 for k in range(lo, hi + 1)])
        self.assertEqual(list(common.LEGACY_PILOT_SC), [-21, -7, 7, 21])
        self.assertEqual(list(common.LEGACY_PILOT_VAL), [1, 1, 1, -1])


# Tables 17-15 (BPSK), 17-16 (QPSK), 17-17 (16-QAM), 17-18 (64-QAM): per axis, bits -> level; Figures
# 21-24 / 21-25 (256-QAM): b0..b3 -> I, b4..b7 -> Q with the same table.
AXIS = {1: {"0": -1, "1": 1},
        2: {"00": -3, "01": -1, "11": 1, "10": 3},
        3: {"000": -7, "001": -5, "011": -3, "010": -1, "110": 1, "111": 3, "101": 5, "100": 7},
        4: {"0000": -15, "0001": -13, "0011": -11, "0010": -9, "0110": -7, "0111": -5, "0101": -3, "0100": -1,
            "1100": 1, "1101": 3, "1111": 5, "1110": 7, "1010": 9, "1011": 11, "1001": 13, "1000": 15}}
KMOD = {1: 1.0, 2: 1 / np.sqrt(2), 4: 1 / np.sqrt(10), 6: 1 / np.sqrt(42), 8: 1 / np.sqrt(170)}


class TestConstellations(unittest.TestCase):

    def test_examples(self):
        """Points read off the tables/figures directly."""
        for bits, nb, want in (("0010", 4, (-3 + 3j) / np.sqrt(10)), ("000100", 6, (-7 + 7j) / np.sqrt(42)),
                               ("11001100", 8, (1 + 1j) / np.sqrt(170)), ("00001000", 8, (-15 + 15j) / np.sqrt(170)),
                               ("10001000", 8, (15 + 15j) / np.sqrt(170)), ("01100111", 8, (-7 - 5j) / np.sqrt(170)),
                               ("10", 2, (1 - 1j) / np.sqrt(2)), ("1", 1, 1.0)):
            with self.subTest(bits=bits):
                self.assertAlmostEqual(complex(common.qam_map([int(c) for c in bits], nb)[0]), want, places=12)

    def test_every_point_and_llr_sign(self):
        for nb in (1, 2, 4, 6, 8):
            m = max(nb // 2, 1)
            for v in range(1 << nb):
                bits = format(v, "0%db" % nb)                    # b0 first
                if nb == 1:
                    want = AXIS[1][bits]
                else:
                    want = (AXIS[m][bits[:m]] + 1j * AXIS[m][bits[m:]]) * KMOD[nb]
                with self.subTest(nbpsc=nb, bits=bits):
                    got = common.qam_map([int(c) for c in bits], nb)[0]
                    self.assertAlmostEqual(complex(got), complex(want), places=12)
                    llr = common.qam_llr(np.array([want]), nb, 0.01)
                    self.assertEqual("".join("0" if x > 0 else "1" for x in llr), bits)   # ln P(0)/P(1)


# ----------------------------------------------------------------------------------------------------
# Annex I (I.1, the clause 17 example: 20 MHz channel spacing, 36 Mb/s; the bit-level steps are the same
# at 10 MHz, where RATE 1011 is 18 Mb/s).  Numbers read off the tables by word position with
# work/rv2fix/extract_annex_i.py and compared with the page images.  Bit strings are bit 0 first; the
# hex strings are bit 0 = most significant bit of the first octet, which for Tables I-15/I-16 is exactly
# the table's own "Hexadecimal value" columns ("01101100" = 0x6C).
#   Table I-7   SIGNAL bits (RATE 1011, LENGTH 100)
#   Table I-8   after the R = 1/2 BCC (17.3.5.6: g0 = 133, g1 = 171 octal, output A first)
#   Table I-9   after the 48-bit interleaver (17.3.5.7, N_BPSC 1)
#   Table I-11  SIGNAL frequency domain k = -26..26 incl. pilots p_0 x {1, 1, 1, -1} at -21, -7, 7, 21
#               (Table I-10 is the same with the pilot tones empty)
#   Table I-15  DATA bits after scrambling, bits 0-143 (= N_DBPS of the first DATA symbol)
#   Table I-16  after the R = 3/4 BCC (Figure 17-9 puncturing), bits 0-191
#   Table I-19  first DATA symbol after the interleaver (N_CBPS 192, N_BPSC 4: both permutations)
#   Table I-20  first DATA symbol frequency domain: 16-QAM levels in units of 1/sqrt(10) (the table's
#               0.316 / 0.949), 'P+' / 'P-' = pilot +1 / -1 (p_1 x {1, 1, 1, -1}), '0' = DC
#   I.1.6.2     k = 17 -> i = 13 (Table I-17) -> j = 12 (Table I-18), and other entries of both tables
# ----------------------------------------------------------------------------------------------------
ANNEX_I_7 = "101100010011000000000000"
ANNEX_I_8 = "110100011010000100000010001111100111000000000000"
ANNEX_I_9 = "100101001101000000010100100000110010010010010100"
ANNEX_I_11 = "+--+-++--++-+------+-+-+--0+-----+++--+--+--+---+-+--"
ANNEX_I_15_HEX = "6C19898F6821F4A5614FD7AE240CF33AE4BC"
ANNEX_I_16_HEX = "2B08A1F09DB59A1D4AFBE8C28FC0C873C043E019E0D3EBB2"
ANNEX_I_19_HEX = "77F0EFC47300BF11109A1D126E38F5691B6B9843000DB36D"
ANNEX_I_20 = ("-1+1 -1+1 +1+1 -3-3 +1+3 P+ +1+1 +1-3 -1-3 -1+1 -3+1 -3-3 -3-3 +3+1 +1+1 -3-1 -3-1 -3-1 -3-3 "
              "P+ +3-1 +3+3 -3-1 +1-1 -3-1 -3+3 0 -1+3 +1+3 -3+1 +3-3 +1+1 -1-1 P+ -1+3 +3-1 -3-1 +3+1 -1+3 "
              "+3+1 +3-1 +3-3 -1-3 -3+1 -3-3 -3-3 -3-3 P- +1-1 +3+1 -3+1 -1+3 +1-1")
ANNEX_I_K_TO_J = {0: 0, 1: 13, 16: 1, 17: 12, 24: 97, 32: 2, 191: 190}   # Tables I-17 then I-18


def bitstr(s):
    return np.array([int(c) for c in s], np.uint8)


def hexbits(h, n):
    return np.unpackbits(np.frombuffer(bytes.fromhex(h), np.uint8))[:n]


def annex_i_20():
    out = []
    for t in ANNEX_I_20.split():
        if t == "0":
            out.append(0)
        elif t[0] == "P":
            out.append(1.0 if t[1] == "+" else -1.0)
        else:
            out.append(complex(int(t[0:2]), int(t[2:4])) / np.sqrt(10))
    return np.array(out, np.complex128)


class TestAnnexI(unittest.TestCase):
    """The BCC encoder, the clause 17 interleaver and the BPSK/16-QAM tone mapping against Annex I.  The
    four SIG symbols (L-SIG, its repetition RL-SIG, NGV-SIG, its repetition RNGV-SIG; 32.3.8.5-32.3.8.8 ->
    17.3.5.6/17.3.5.7), the NON_NGV_10
    transmitter and both in-house receivers share these functions, so a transmitter/receiver round trip
    cannot catch, e.g., g0/g1 swapped or the interleaver permutation inverted: these tables do."""

    def test_signal_field(self):
        """Tables I-7 -> I-8 -> I-9 -> I-10/I-11."""
        from ngv import legacy
        sig = bitstr(ANNEX_I_7)
        self.assertEqual(len(ANNEX_I_11), 53)
        self.assertTrue(np.array_equal(common.lsig_bits(18.0, 100), sig))          # Figure 17-5
        enc = common.bcc_encode(sig, (1, 2))
        self.assertEqual("".join(map(str, enc)), ANNEX_I_8)
        il = common.interleave(enc, 48, 1)
        self.assertEqual("".join(map(str, il)), ANNEX_I_9)
        want = seq(ANNEX_I_11).astype(np.complex128)
        vals = legacy.sig_vals(common.qam_map(il, 1), 0)                             # pilots p_0
        self.assertTrue(np.allclose(vals, want, atol=1e-12))
        data = np.ones(53, bool)
        data[[26 - 21, 26 - 7, 26 + 7, 26 + 21, 26]] = False                       # Table I-10: no pilots
        d48 = np.zeros(53, np.complex128)
        d48[common.LEGACY_DATA_SC + 26] = common.qam_map(il, 1)
        self.assertTrue(np.allclose(d48[data], want[data], atol=1e-12))
        # the path the SIG fields take (legacy.encode_sig24) and the receive direction
        self.assertTrue(np.allclose(legacy.sig_vals(legacy.encode_sig24(sig), 0), want, atol=1e-12))
        self.assertEqual("".join(map(str, common.deinterleave(bitstr(ANNEX_I_9), 48, 1))), ANNEX_I_8)
        dec = common.viterbi_decode(1.0 - 2.0 * bitstr(ANNEX_I_8), 24)             # LLR > 0 = bit 0
        self.assertEqual("".join(map(str, dec)), ANNEX_I_7)

    def test_first_data_symbol(self):
        """Table I-15 bits 0-143 -> I-16 bits 0-191 (R = 3/4) -> I-19 (16-QAM interleaver) -> I-20."""
        from ngv import legacy
        scr = hexbits(ANNEX_I_15_HEX, 144)
        enc_want = hexbits(ANNEX_I_16_HEX, 192)
        il_want = hexbits(ANNEX_I_19_HEX, 192)
        enc = common.bcc_encode(scr, (3, 4))
        self.assertTrue(np.array_equal(enc, enc_want))
        il = common.interleave(enc, 192, 4)
        self.assertTrue(np.array_equal(il, il_want))
        vals = legacy.sig_vals(common.qam_map(il, 4), 1)                             # 48 values + p_1
        want = annex_i_20()
        self.assertEqual(len(want), 53)
        self.assertTrue(np.allclose(vals, want, atol=1e-12))
        # receive direction: deinterleave, depuncture, Viterbi
        self.assertTrue(np.array_equal(common.deinterleave(il_want, 192, 4), enc_want))
        llr = common.depuncture(1.0 - 2.0 * enc_want, (3, 4), 144)
        self.assertTrue(np.array_equal(common.viterbi_decode(llr, 144, terminated=False), scr))

    def test_interleaver_tables_i17_i18(self):
        j = common.interleaver_index(192, 4)
        for k, jj in ANNEX_I_K_TO_J.items():
            with self.subTest(k=k):
                self.assertEqual(int(j[k]), jj)

    def test_interleaver_equations(self):
        """(17-15)/(17-16) written out directly, for every N_BPSC of the 10 MHz clause 17 rates and the
        SIG fields: i = (N_CBPS/16)(k mod 16) + floor(k/16); j = s floor(i/s) + (i + N_CBPS -
        floor(16 i / N_CBPS)) mod s, s = max(N_BPSC/2, 1); interleave puts bit k at j, deinterleave
        undoes it."""
        rng = np.random.default_rng(17)
        for ncbps, nbpsc in ((48, 1), (96, 2), (192, 4), (288, 6)):
            s = max(nbpsc // 2, 1)
            want = []
            for k in range(ncbps):
                i = (ncbps // 16) * (k % 16) + k // 16
                want.append(s * (i // s) + (i + ncbps - (16 * i) // ncbps) % s)
            with self.subTest(ncbps=ncbps):
                self.assertEqual(sorted(want), list(range(ncbps)))
                self.assertEqual(list(common.interleaver_index(ncbps, nbpsc)), want)
                b = rng.integers(0, 2, 2 * ncbps).astype(np.uint8)
                out = common.interleave(b, ncbps, nbpsc)
                for blk in range(2):
                    for k in range(ncbps):
                        self.assertEqual(out[blk * ncbps + want[k]], b[blk * ncbps + k])
                self.assertTrue(np.array_equal(common.deinterleave(out, ncbps, nbpsc), b))


class TestLdpcPermutation(unittest.TestCase):

    @staticmethod
    def p_matrix(s, z):
        """Figure 19-12: P_s is the identity with its columns shifted right by s, i.e. row i has its 1 in
        column (i + s) mod Z."""
        P = np.zeros((z, z), np.uint8)
        P[np.arange(z), (np.arange(z) + s) % z] = 1
        return P

    def test_figure_19_12(self):
        self.assertEqual("".join(map(str, self.p_matrix(1, 8)[0])), "01000000")
        self.assertEqual("".join(map(str, self.p_matrix(1, 8)[7])), "10000000")
        self.assertEqual("".join(map(str, self.p_matrix(5, 8)[0])), "00000100")
        self.assertEqual("".join(map(str, self.p_matrix(5, 8)[3])), "10000000")

    def test_encoder_against_figure_h(self):
        """H expanded here from the Annex F prototypes with Figure 19-12, without ldpc.LdpcCode, annihilates
        the encoder's codewords for all 12 codes (a transposed permutation would not)."""
        rng = np.random.default_rng(31)
        for n in (648, 1296, 1944):
            for r in ((1, 2), (2, 3), (3, 4), (5, 6)):
                proto = PROTOTYPES[(n, ldpc.RATE_NAME[r])]
                z = Z[n]
                H = np.zeros((len(proto) * z, 24 * z), np.int64)
                for i, row in enumerate(proto):
                    for j, s in enumerate(row):
                        if s >= 0:
                            H[i * z:(i + 1) * z, j * z:(j + 1) * z] = self.p_matrix(s, z)
                c = ldpc.code(n, r)
                cw = c.encode(rng.integers(0, 2, (4, c.k)).astype(np.uint8)).astype(np.int64)
                with self.subTest(n=n, r=r):
                    self.assertFalse(((H @ cw.T) % 2).any())


if __name__ == "__main__":
    unittest.main()
