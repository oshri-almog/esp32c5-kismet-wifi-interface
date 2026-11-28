# SPDX-License-Identifier: MIT
"""LDPC: the 12 codes of 19.3.11.7 against Annex F, H c = 0, decoding, and the PPDU encoding process."""
import os
import re
import unittest

import numpy as np

import helpers  # noqa: F401  (sets sys.path)
from ngv import ldpc, ngv_phy
from ngv.ldpc_tables import PROTOTYPES, Z

# tavildar/LDPC LdpcC/WiFiLDPC.h (MIT), fetched by the user (README.md section 5); not in the repository
TAVILDAR = os.environ.get("NGV_TAVILDAR_H", "")
CODES = [(n, r) for n in (648, 1296, 1944) for r in ((1, 2), (2, 3), (3, 4), (5, 6))]


class TestCodes(unittest.TestCase):

    def test_prototype_shapes(self):
        for n, r in CODES:
            with self.subTest(n=n, r=r):
                p = np.array(PROTOTYPES[(n, ldpc.RATE_NAME[r])])
                self.assertEqual(p.shape, (24 * (r[1] - r[0]) // r[1], 24))
                self.assertTrue((p < Z[n]).all() and (p >= -1).all())

    @unittest.skipUnless(TAVILDAR and os.path.exists(TAVILDAR), "NGV_TAVILDAR_H (tavildar/LDPC WiFiLDPC.h) not set")
    def test_prototypes_match_tavildar(self):
        """Cross-check of the Annex F transcription against tavildar/LDPC (MIT) WiFiLDPC.h."""
        src = open(TAVILDAR).read()
        for n, r in CODES:
            with self.subTest(n=n, r=r):
                name = "H_%d_%d_%d" % (n, r[0], r[1])
                m = re.search(name + r"\[(\d+)\]\[24\]\s*=\s*\{(.*?)\};", src, re.S)
                self.assertIsNotNone(m, name)
                nums = [int(v) for v in re.findall(r"-?\d+", m.group(2))]
                flat = [v for row in PROTOTYPES[(n, ldpc.RATE_NAME[r])] for v in row]
                self.assertEqual(nums, flat)

    def test_parity_check(self):
        """Codewords from the encoder satisfy H c^T = 0 with H expanded from Annex F."""
        rng = np.random.default_rng(1)
        for n, r in CODES:
            with self.subTest(n=n, r=r):
                c = ldpc.code(n, r)
                H = c.H().astype(np.int64)
                self.assertEqual(H.shape, (n - c.k, n))
                info = rng.integers(0, 2, (16, c.k)).astype(np.uint8)
                cw = c.encode(info)
                self.assertTrue(np.array_equal(cw[:, :c.k], info))        # systematic
                self.assertFalse(((H @ cw.T.astype(np.int64)) % 2).any())
                # full rank parity part (the encoder solved for all n-k parity bits)
                self.assertEqual(int(np.linalg.matrix_rank(H[:, c.k:].astype(float))), n - c.k)

    def test_decoder_awgn(self):
        """Normalised min-sum decodes BPSK codewords at Eb/N0 well above threshold."""
        rng = np.random.default_rng(2)
        ebn0_db = 5.0                       # 1.5 to 2 dB beyond the waterfall of the weakest code
        for n, r in CODES:
            with self.subTest(n=n, r=r):
                c = ldpc.code(n, r)
                info = rng.integers(0, 2, (8, c.k)).astype(np.uint8)
                cw = c.encode(info)
                s = 1.0 - 2.0 * cw
                R = r[0] / r[1]
                sigma = np.sqrt(1.0 / (2 * R * 10 ** (ebn0_db / 10)))
                y = s + sigma * rng.standard_normal(s.shape)
                llr = 2 * y / sigma ** 2
                hard, ok, _ = c.decode(llr, max_iter=60)
                self.assertTrue(ok.all())
                self.assertTrue(np.array_equal(hard, cw))


class TestPpduProcess(unittest.TestCase):

    def test_encoding_process_roundtrip(self):
        """19.3.11.7.5 a)-g) with 21.3.10.5.4: encode the scrambled data bits, decode with clean LLRs,
        get them back; every branch (3 codeword lengths, 1/2/many codewords, shortening, puncturing,
        repetition, the LDPC extra symbol) is visited."""
        rng = np.random.default_rng(3)
        seen = set()
        cases = []
        for bw in (10, 20):
            for mcs in ngv_phy.VALID_MCS[bw]:
                for apep in list(range(1, 120, 7)) + [150, 200, 333, 512, 777, 1000, 1500, 2345, 4000]:
                    cases.append((bw, mcs, apep))
        for bw, mcs, apep in cases:
            mp = ngv_phy.mcs_params(bw, mcs)
            p = ldpc.params(ldpc.n_sym_init(apep, mp["n_dbps"]), mp["n_cbps"], mp["n_dbps"], mp["rate"])
            with self.subTest(bw=bw, mcs=mcs, apep=apep):
                self.assertGreaterEqual(p["psdu_length"], apep)
                self.assertTrue(0 <= p["n_pad"] <= 7)
                self.assertEqual(p["n_avbits"], p["n_sym"] * mp["n_cbps"])
                self.assertEqual(p["n_sym"], p["n_sym_init"] + p["ldpc_extra"])
                self.assertFalse(p["n_punc"] and p["n_rep"])          # 19.3.11.7.5 NOTE
                bits = rng.integers(0, 2, p["n_pld"]).astype(np.uint8)
                coded = ldpc.encode_ppdu(bits, p)
                llr = 6.0 * (1.0 - 2.0 * coded)
                back, ok, _ = ldpc.decode_ppdu(llr, p)
                self.assertTrue(ok)
                self.assertTrue(np.array_equal(back, bits))
            seen.add(("L", p["l_ldpc"]))
            seen.add(("NCW", min(p["n_cw"], 3)))
            if p["n_shrt"]:
                seen.add("shrt")
            if p["n_punc"]:
                seen.add("punc")
            if p["n_rep"]:
                seen.add("rep")
            if p["ldpc_extra"]:
                seen.add("extra")
        for need in [("L", 648), ("L", 1296), ("L", 1944), ("NCW", 1), ("NCW", 2), ("NCW", 3),
                     "shrt", "punc", "rep", "extra"]:
            with self.subTest(branch=need):
                self.assertIn(need, seen)

    def test_worked_example(self):
        """A hand-checked case: 10 MHz BPSK-DCM (N_CBPS 26, N_DBPS 13), APEP_LENGTH 100:
        N_SYM,init = ceil(816/13) = 63, N_pld = 819, N_avbits = 1638 -> 1 x 1944-bit codeword,
        N_shrt = 972 - 819 = 153, N_punc = 1944 - 1638 - 153 = 153 > 0.1 x 972 and 153 < 1.2 x 153 ->
        extra symbol: N_avbits = 1664, N_punc = 127, N_SYM = 64, PSDU_LENGTH = (819 - 16) // 8 = 100."""
        p = ldpc.params(63, 26, 13, (1, 2))
        self.assertEqual((p["n_pld"], p["n_cw"], p["l_ldpc"], p["n_shrt"], p["n_punc"], p["n_rep"],
                          p["ldpc_extra"], p["n_sym"], p["psdu_length"], p["n_pad"]),
                         (819, 1, 1944, 153, 127, 0, 1, 64, 100, 3))


if __name__ == "__main__":
    unittest.main()
