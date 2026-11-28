# SPDX-License-Identifier: MIT
"""The 802.11p view of NGV PPDUs (ngv_as_11p): a clause 17 receive chain run over the NGV waveform
gives the predicted 7-octet prefix; the NGV signature finds NGV PPDUs and nothing else."""
import unittest

import numpy as np

import helpers
from ngv import iqio, ldpc, ngv_as_11p as a11, ngv_mac, ngv_phy
from ngv.common import crc8_ht
from ngv.legacy import LegacyPpdu


def _forward_counts(lengths):
    """{L: number of valid NGV-SIG words a conformant transmitter sends with L_LENGTH L}, built here from
    the transmitter side only (not through rx_plan or ngv_as_11p.conformant_lengths): NDPs (32.3.16,
    TXTIME 72 + 8 N_NGV-LTF us, (32-8)); data PPDUs for every N_SYM,init with PSDU_LENGTH >= 1 whose LDPC
    extra symbol (ldpc.params, 21.3.10.5.4) equals B11, N_SYM (19-41), N_MA (32-36), TXTIME (32-42)."""
    want = set(lengths)
    out = {L: 0 for L in lengths}
    for w in a11.valid_ngv_sig_words():
        f = ngv_phy.parse_ngv_sig(w)
        n_ltf = f["nss"] * (f["ltf_rep"] + 1)
        made = set()
        if f["mcs"] == 0 and f["b10"] == 0 and f["ldpc_extra"] == 0:
            made.add(3 * (4 + n_ltf) - 3)                   # NDP: TXTIME 72 + 8 N_NGV-LTF
        if not f["ltf_rep"]:
            mp = ngv_phy.mcs_params(f["bw"], f["mcs"], f["nss"])
            for nsi in range(1, 1400):
                lp = ldpc.params(nsi, mp["n_cbps"], mp["n_dbps"], mp["rate"])
                tx = ngv_phy.txtime_us(lp["n_sym"], (lp["n_sym"] - 1) // f["midamble"], f["ltf"], n_ltf)
                if tx > 10968:
                    break
                if lp["ldpc_extra"] == f["ldpc_extra"] and lp["psdu_length"] >= 1:
                    made.add((tx - 40) // 8 * 3 - 3)
        for L in made & want:
            out[L] += 1
    return out


class TestAs11p(unittest.TestCase):

    def _views(self, p):
        x = helpers.padded(p.samples, 300 * p.cfg.bw // 10, 5000 * p.cfg.bw // 10)
        if p.cfg.bw == 10:
            return [("10", x)]
        return [("lower", a11.subchannel_view(x, "lower")), ("upper", a11.subchannel_view(x, "upper"))]

    def test_prefix_every_config(self):
        """For every NGV-MCS, bandwidth (both 10 MHz halves of a 20 MHz PPDU), NGV-LTF format and
        midamble periodicity: LENGTH = L_LENGTH, RATE 3 Mb/s, FCS fails, octets 0-6 = the analytic
        prefix, and the signature returns the transmitted NGV-SIG fields."""
        rx = a11.Rx11p()
        for bw, mcs, ltf, M in helpers.all_configs():
            p, _ = helpers.build(bw, mcs, ltf, M, "short", seed=1 + (3 * mcs + M) % 127)
            pred = a11.predicted_prefix(p.l_length, p.ngv_sig)
            for view, x in self._views(p):
                with self.subTest(bw=bw, mcs=mcs, ltf=ltf, M=M, view=view):
                    r = rx.receive(x)
                    self.assertTrue(r["ok"], r.get("error"))
                    self.assertEqual((r["rate"], r["length"]), (3.0, p.l_length))
                    self.assertFalse(r["fcs_ok"])
                    self.assertEqual(r["psdu"][:7], pred)
                    sig = a11.ngv_signature(r["psdu"], rate_mbps=r["rate"], strict=True)
                    self.assertIsNotNone(sig)
                    self.assertEqual((sig["bw"], sig["mcs"], sig["ltf"], sig["midamble"], sig["ldpc_extra"]),
                                     (bw, mcs, ltf, M, p.lp["ldpc_extra"]))
                    self.assertEqual((sig["n_sym"], sig["n_ma"]), (p.n_sym, p.n_ma))
                    self.assertTrue(sig["conformant"])
                    self.assertEqual(sig["nonconformant"], [])

    def test_prefix_noise_and_decoders(self):
        """At 8 dB SNR, with CFO and a static V2V channel, for an ML and two sliding-window Viterbi
        decoders (traceback 32 and 64): octets 0-5 come out as predicted and the (relaxed) signature
        matches.  Octet 6 (RNGV-SIG B16-B23, the last bits before the NGV-STF) may be wrong at low
        SNR: the Viterbi path there is pulled by the garbage symbols that follow (work/prefix_ber)."""
        rng = np.random.default_rng(21)
        decoders = {"ml": a11.Rx11p(), "tb32": a11.Rx11p(traceback=32), "tb64": a11.Rx11p(traceback=64)}
        for bw, mcs, ltf in ((10, 0, "2x"), (10, 15, "2x-rep"), (10, 8, "1x"), (20, 9, "1x"), (20, 15, "2x")):
            p, _ = helpers.build(bw, mcs, ltf, 8, "long")
            pred = a11.predicted_prefix(p.l_length, p.ngv_sig)
            for trial in range(3):
                x = helpers.padded(p.samples, 300 * bw // 10, 5000 * bw // 10)
                x = iqio.tdl(x, 1e6 * bw, rng)
                x = iqio.add_cfo(x, 40e3, 1e6 * bw)
                x = iqio.add_awgn(x, 8 + 3 * (bw == 20), rng, signal_power=1.0)
                v = x if bw == 10 else a11.subchannel_view(x, "lower")
                for name, rx in decoders.items():
                    with self.subTest(bw=bw, mcs=mcs, trial=trial, decoder=name):
                        r = rx.receive(v)
                        self.assertEqual(r["psdu"][:6], pred[:6])
                        self.assertIsNotNone(a11.ngv_signature(r["psdu"]))

    def test_no_signature_on_legacy_frames(self):
        """802.11p frames at 3 Mb/s whose LENGTH is a multiple of 3 (decoded by the same chain) and at
        other rates never match."""
        rx = a11.Rx11p()
        cam = ngv_mac.its_frame("cam")
        for rate in (3.0, 4.5, 6.0, 12.0):
            for pad in range(0, 6):
                f = ngv_mac.non_ngv_10_mpdu(cam + bytes(pad), from_ngv_sta=bool(pad % 2))
                with self.subTest(rate=rate, length=len(f)):
                    lp = LegacyPpdu(f, rate=rate, seed=1 + 17 * pad)
                    r = rx.receive(helpers.padded(lp.samples, 300, 3000))
                    self.assertTrue(r["fcs_ok"])
                    self.assertEqual(r["psdu"], f)
                    self.assertIsNone(a11.ngv_signature(r["psdu"], rate_mbps=r["rate"]))

    def test_conditional_false_positive_rate(self):
        """The factor P(valid NGV-SIG) of the false-positive estimate, measured through ngv_signature
        itself.  Condition on the two other factors (octet 0 right, RNGV-SIG = NGV-SIG) by building the
        prefix from an arbitrary 24-bit word with an independent descrambler; split the 2^24 words into
        the 2^14 with a right CRC and zero tail (enumerated exhaustively) and the rest (sampled: never a
        hit).  So P(hit | octet 0, repetition) = hits in the first stratum / 2^24, exactly."""
        def prefix(L, w):
            lsig = [1, 1, 0, 1, 0] + [(L >> i) & 1 for i in range(12)]
            lsig += [sum(lsig) & 1] + [0] * 6
            r = lsig + list(w) + list(w)
            s = r[:7] + [0] * 65
            for i in range(7, 72):
                s[i] = s[i - 7] ^ s[i - 4]                     # x^7 + x^4 + 1 (17.3.5.5)
            d = [r[i] ^ s[i] for i in range(72)]
            return bytes(sum(d[16 + 8 * o + b] << b for b in range(8)) for o in range(7))

        crc_tail_ok = []
        for v in range(1 << 14):
            b = [(v >> i) & 1 for i in range(14)]
            crc_tail_ok.append(np.array(b + crc8_ht(b)[:4] + [0] * 6, np.uint8))
        # Hits per LENGTH with the default require_conformant=True: the words a conformant transmitter
        # sends with that L_LENGTH, built forward here from the transmitter equations (_forward_counts:
        # 21.3.10.5.4 B11, (19-41), (32-36), (32-42), (32-8); NDPs of 32.3.16) and pinned as numbers
        # (work/rv3fix/fp_per_length.json).  L 12: the 1-SS NDPs without repetition (2 BW x 3 midamble
        # codes); L 15: the 2-SS NDPs without and the 1-SS NDPs with repetition (6 + 6) and 18 20 MHz
        # 1-SS data words with N_SYM = 1 and B11 = 0 (NGV-MCS 5/6/7 x 2 LTF formats x 3 midamble codes:
        # the only N_SYM,init = 1 PPDUs the LDPC process does not extend); L 21: the maximum.
        want = {300: 161, 4095: 161, 12: 6, 15: 6 + 6 + 18, 21: 219, 24: 174, 27: 77}
        forward = _forward_counts(want)
        # require_conformant=False keeps the round-2 LENGTH-only test: every data word at large L,
        # every 1-SS data word that fits N_SYM = 1 with B11 = 0 at L 15 (10 MHz 18 x 3, 20 MHz 22 x 3)
        tolerant = {300: 360, 15: 6 + 6 + 54 + 66, 21: 366}
        fp = a11.signature_false_positive()
        for L, n_want in want.items():
            hits = sum(a11.ngv_signature(prefix(L, w) + bytes(L - 7)) is not None for w in crc_tail_ok)
            with self.subTest(L=L):
                self.assertEqual(hits, n_want)
                self.assertEqual(forward[L], n_want)
                self.assertEqual(a11.accepted_words_per_length()[L], n_want)
                self.assertLessEqual(hits, fp["accepted_max_per_length"])
            if L in tolerant:
                with self.subTest(L=L, require_conformant=False):
                    hits = sum(a11.ngv_signature(prefix(L, w) + bytes(L - 7), require_conformant=False)
                               is not None for w in crc_tail_ok)
                    self.assertEqual(hits, tolerant[L])
        rng = np.random.default_rng(22)
        n_other = 0
        for _ in range(40000):
            w = rng.integers(0, 2, 24).astype(np.uint8)
            if list(w[14:18]) == crc8_ht(w[:14])[:4] and not w[18:].any():
                continue                                        # in the enumerated stratum
            n_other += 1
            self.assertIsNone(a11.ngv_signature(prefix(300, w) + bytes(293)))
        self.assertGreater(n_other, 39000)

    def test_random_frames_and_bit_errors(self):
        """Smoke test: random 3 Mb/s FCS-failed frames (LENGTH = 0 mod 3) do not match (20 000 of them;
        this cannot measure a rate of 1e-12, test_conditional_false_positive_rate does that).  Any
        single-bit error in the 7-octet prefix of a real NGV prefix breaks the match."""
        rng = np.random.default_rng(22)
        hits = 0
        for _ in range(20):
            L = 3 * int(rng.integers(3, 1366))
            pre = rng.integers(0, 256, (1000, 7), dtype=np.uint8)
            for row in pre:
                if a11.ngv_signature(bytes(row) + bytes(L - 7)) is not None:
                    hits += 1
        with self.subTest(random=20000):
            self.assertEqual(hits, 0)
        p, _ = helpers.build(10, 4, "1x", 8, "short")
        psdu = a11.predicted_prefix(p.l_length, p.ngv_sig) + bytes(p.l_length - 7)
        self.assertIsNotNone(a11.ngv_signature(psdu, strict=True))
        for i in range(56):
            with self.subTest(flip=i):
                b = bytearray(psdu)
                b[i // 8] ^= 1 << (i % 8)
                self.assertIsNone(a11.ngv_signature(bytes(b), strict=True))
                if i < 48:
                    self.assertIsNone(a11.ngv_signature(bytes(b)))
                else:                                   # octet 6 is not required in relaxed mode
                    self.assertFalse(a11.ngv_signature(bytes(b))["octet6_ok"])
        with self.subTest(length_not_mult_3=True):
            self.assertIsNone(a11.ngv_signature(psdu + b"\x00"))

    def test_false_positive_probability(self):
        fp = a11.signature_false_positive()
        # 2^-8 (octet 0) x 2^-16 (relaxed) or 2^-24 (strict) (NGV-SIG = RNGV-SIG) x (accepted words at the
        # LENGTH / 2^24); the bound takes the largest per-LENGTH count, 219 at L_LENGTH 21
        self.assertEqual((fp["valid_ngv_sig_words"], fp["data_words"], fp["ndp_rep_words"]),
                         (372, 360, 12))                   # 114 + 54 + 132 + 60 + 12, see README
        self.assertEqual((fp["accepted_max_per_length"], fp["accepted_max_at"]), (219, [21]))
        self.assertAlmostEqual(fp["p_false_positive"], 2.0 ** -24 * 219 / 2.0 ** 24, delta=1e-22)
        self.assertAlmostEqual(fp["p_false_positive_strict"], 2.0 ** -32 * 219 / 2.0 ** 24, delta=1e-24)
        self.assertAlmostEqual(fp["p_false_positive_any_length"], 2.0 ** -24 * 372 / 2.0 ** 24, delta=1e-22)
        self.assertLess(fp["p_false_positive"], 7.8e-13)
        self.assertAlmostEqual(fp["accepted_mean_per_length"], 154.84, delta=0.01)
        # every count the forward construction gives agrees with rx_plan's conformance flag (backward),
        # for every valid word and every LENGTH = 0 mod 3: the signature's LENGTH test and the transmitter
        # equations describe the same set
        per_len = a11.accepted_words_per_length()
        words = [ngv_phy.parse_ngv_sig(w) for w in a11.valid_ngv_sig_words()]
        back = {L: 0 for L in per_len}
        for f in words:
            for L in back:
                try:
                    if ngv_phy.rx_plan(L, f)["conformant"]:
                        back[L] += 1
                except ValueError:
                    pass
        self.assertEqual(back, per_len)

    def test_conformance_hand_cases(self):
        """The round-3 review's two hand-checked pairs (10 MHz, NGV-MCS 0, NGV-LTF-2x, M = 4): (a) B11 = 0
        at L_LENGTH 24 says N_SYM = N_SYM,init = 4, but the LDPC process for N_SYM,init 4 (N_pld 104,
        N_avbits 208, L_LDPC 648, N_shrt 220, N_punc 220: N_punc > 0.1 x 648 x 1/2 and N_shrt < 1.2 N_punc)
        adds a symbol, so no transmitter sends it; N_SYM 4 only comes from N_SYM,init 3 with B11 = 1.
        (b) L_LENGTH 27 (RXTIME 120 us) gives N_SYM 5 with N_MA 0, but (32-36) has N_MA = 1 for N_SYM 5,
        so TXTIME is 128 us (L_LENGTH 30); 120 us is never sent.  Rejected by default, accepted with
        require_conformant=False and 'conformant': False."""
        from test_sig import _sig
        cases = [  # (fields, L, conformant, (n_sym, n_sym_init, n_ma))
            (dict(bw=10, mcs=0, mid_code=0, b11=0), 24, False, (4, 4, 0)),
            (dict(bw=10, mcs=0, mid_code=0, b11=1), 24, True, (4, 3, 0)),
            (dict(bw=10, mcs=0, mid_code=0, b11=0), 27, False, (5, 5, 0)),
            (dict(bw=10, mcs=0, mid_code=0, b11=1), 27, False, (5, 4, 0)),
            (dict(bw=10, mcs=0, mid_code=0, b11=1), 30, True, (5, 4, 1)),
        ]
        for kw, L, conformant, plan in cases:
            pre = a11.predicted_prefix(L, _sig(**kw)) + bytes(L - 7)
            with self.subTest(sig=kw, L=L):
                s = a11.ngv_signature(pre, strict=True)
                t = a11.ngv_signature(pre, strict=True, require_conformant=False)
                self.assertIsNotNone(t)
                self.assertEqual((t["n_sym"], t["n_sym_init"], t["n_ma"]), plan)
                self.assertEqual(t["conformant"], conformant)
                if conformant:
                    self.assertIsNotNone(s)
                    self.assertEqual(s["nonconformant"], [])
                else:
                    self.assertIsNone(s)
                    self.assertTrue(t["nonconformant"])
        # the reasons: (a) B11 against 21.3.10.5.4; (b) L_LENGTH against (32-36)/(32-42)/(32-8)
        f = ngv_phy.parse_ngv_sig(_sig(bw=10, mcs=0, mid_code=0, b11=0))
        self.assertIn("B11 = 0", ngv_phy.rx_plan(24, f)["nonconformant"][0])
        f = ngv_phy.parse_ngv_sig(_sig(bw=10, mcs=0, mid_code=0, b11=1))
        self.assertIn("TXTIME 128 us, L_LENGTH 30", ngv_phy.rx_plan(27, f)["nonconformant"][0])

    def test_signature_symbol_plan(self):
        """The signature uses N_NGV-LTF = N_SS x (LTF_REP + 1) (Table 32-11) in Equations (32-39)/(32-40),
        recognises NGV ranging NDPs (32.3.16) and rejects Reserved NGV-SIG Indications (32.3.14)."""
        from test_sig import _sig
        cases = [  # (NGV-SIG fields, L_LENGTH, expected (ndp, n_ltf, n_sym, n_ma) or None)
            (dict(bw=10, mcs=3, nss=2), 48, (False, 2, 9, 1)),           # 2 SS: TXTIME 176 us, B11 0
            (dict(bw=10, mcs=3, nss=2, b11=1), 48, (False, 2, 9, 1)),    # the same with N_SYM,init 8
            (dict(bw=10, mcs=3, nss=2), 51, None),                       # 184 us: no B11 fits (32-39)
            (dict(bw=10, mcs=3, nss=2, b11=1), 51, None),
            (dict(bw=10, mcs=3, b12=1), 51, None),                       # B12 = 1 with NGV-MCS 3: reserved
            (dict(bw=10, mcs=0, b12=1), 51, None),                       # an NDP cannot be 51 long
            (dict(bw=10, mcs=0), 12, (True, 1, 0, 0)),                   # NDP, 1 SS, LTF_REP 0 (80 us)
            (dict(bw=20, mcs=0, b12=1), 15, (True, 2, 0, 0)),            # NDP, LTF_REP 1 (88 us)
            (dict(bw=20, mcs=0, nss=2, b12=1), 21, (True, 4, 0, 0)),     # NDP, 2 SS, LTF_REP 1 (104 us)
            (dict(bw=20, mcs=5), 15, (False, 1, 1, 0)),                  # data PPDU, N_SYM 1, B11 0
            (dict(bw=10, mcs=0), 15, None),                              # N_SYM,init 1 needs the extra symbol
            (dict(bw=10, mcs=0, b11=1), 18, (False, 1, 2, 0)),           # ... so N_SYM 2, B11 1
            (dict(bw=20, mcs=3, nss=2, b10=1), 51, None),                # 2 SS with 1x: reserved
            (dict(bw=10, mcs=0, b10=1), 12, None),                       # 1x, no room for data
        ]
        for kw, L, want in cases:
            with self.subTest(sig=kw, L=L):
                pre = a11.predicted_prefix(L, _sig(**kw))
                s = a11.ngv_signature(pre + bytes(L - 7), strict=True)
                if want is None:
                    self.assertIsNone(s)
                else:
                    self.assertIsNotNone(s)
                    self.assertEqual((s["ndp"], s["n_ltf"], s["n_sym"], s["n_ma"]), want)
                    self.assertEqual(s["nss"], kw.get("nss", 1))
                    self.assertTrue(s["conformant"])

    def test_ngv20_baseband_filter_model(self):
        """ngv20 (20 MHz NGV, +-9.06 MHz) through models of the HackRF analog baseband filter: the default
        15 MHz (brick-wall at +-7.5 MHz, the harshest in-band model) and the -b 20000000 the README asks
        for (+-10 MHz), AWGN 10 dB.  The 802.11p view on channel 180 (lower half) keeps the whole 7-octet
        prefix either way; on 182 (upper) the 15 MHz cut costs octet 6 at times but the relaxed signature
        still matches (work/rv3fix/ngv20_filter.json for the round-3 ngv20 mode, NGV-MCS 5 with
        NGV-LTF-1x and M 4; work/rv1fix/ngv20_filter.json for the earlier NGV-MCS 4, M 8: 40 bursts per
        model)."""
        rng = np.random.default_rng(23)
        fs = 20e6
        rx = a11.Rx11p()

        def brick(x, half):
            X = np.fft.fft(x)
            X[np.abs(np.fft.fftfreq(len(x), 1 / fs)) > half] = 0
            return np.fft.ifft(X)

        mac = b"\x02\xbd\x00\x00\x00\x0d"
        for k in range(3):
            mp = [ngv_mac.ngv_mpdu(ngv_mac.its_frame("denm", mac, seq=2 * k + j)) for j in range(2)]
            apep = ngv_mac.build_ampdu(mp, ngv_phy.mcs_params(20, 5)["mbps"], bw=20, mcs=5)
            p = ngv_phy.NgvPpdu(apep, ngv_phy.NgvConfig(bw=20, mcs=5, ltf="1x", midamble=4, seed=1 + 40 * k))
            pred = a11.predicted_prefix(p.l_length, p.ngv_sig)
            x = np.concatenate([np.zeros(600), p.samples, np.zeros(12000)])
            for half, name in ((7.5e6, "15 MHz"), (10e6, "20 MHz")):
                y = iqio.add_awgn(brick(x, half), 10.0, rng, signal_power=1.0)
                for view in ("lower", "upper"):
                    with self.subTest(burst=k, filt=name, view=view):
                        r = rx.receive(a11.subchannel_view(y, view))
                        if view == "lower" or name == "20 MHz":
                            self.assertEqual(r["psdu"][:7], pred)
                        else:
                            self.assertEqual(r["psdu"][:6], pred[:6])
                        s = a11.ngv_signature(r["psdu"], r["rate"])
                        self.assertEqual((s["bw"], s["mcs"], s["ltf"]), (20, 5, "1x"))


if __name__ == "__main__":
    unittest.main()
