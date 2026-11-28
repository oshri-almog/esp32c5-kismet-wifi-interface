# SPDX-License-Identifier: MIT
"""
The Data field against an independent transmit chain that shares no code with ngv/ except the Annex F
prototype numbers (pinned separately: test_ldpc against tavildar/LDPC, test_constants for the expansion
direction).  Adapted from the round-1 review's independent check (work/rv1/indep_check.py).

  - 19.3.11.7.5 a)-g) + 21.3.10.5.4 parameters, written out again with Fractions;
  - LDPC parity by GF(2) Gauss-Jordan elimination on H expanded per Figure 19-12 (not ldpc.LdpcCode);
  - scrambler as a list LFSR x^7 + x^4 + 1 (17.3.5.5);
  - constellations from Tables 17-15..17-18 / Figures 21-24..21-27 as explicit dicts;
  - BPSK-DCM per 32.3.9.6, tone map per the M^r piecewise formulas (32-34)/(32-35);
  - pilots per (32-30)/(32-31) with p_{n+4}, q_n per (32-32), gamma per (32-5).
Every data symbol of the builder's waveform is FFT'd and compared tone by tone.
"""
import unittest
from fractions import Fraction as Fr
from math import ceil, floor

import numpy as np

import helpers
from ngv import ldpc, ngv_mac, ngv_phy
from ngv.ldpc_tables import PROTOTYPES

ZS = {648: 27, 1296: 54, 1944: 81}
RN = {(1, 2): "1/2", (2, 3): "2/3", (3, 4): "3/4", (5, 6): "5/6"}


def my_params(apep, ndbps, ncbps, R):
    R = Fr(*R)
    nsym_init = ceil(Fr(8 * apep + 16, ndbps))               # (21-62)
    npld = nsym_init * ndbps                                  # (21-61)
    navb = nsym_init * ncbps                                  # (21-63)
    if navb <= 648:                                           # Table 19-16
        ncw, L = 1, (1296 if navb >= npld + 912 * (1 - R) else 648)
    elif navb <= 1296:
        ncw, L = 1, (1944 if navb >= npld + 1464 * (1 - R) else 1296)
    elif navb <= 1944:
        ncw, L = 1, 1944
    elif navb <= 2592:
        ncw, L = 2, (1944 if navb >= npld + 2916 * (1 - R) else 1296)
    else:
        ncw, L = ceil(Fr(npld) / (1944 * R)), 1944
    nshrt = max(0, ncw * L * R - npld)                        # (19-37)
    npunc = max(0, ncw * L - navb - nshrt)                    # (19-38)
    extra = 0
    if (npunc > Fr(1, 10) * ncw * L * (1 - R) and nshrt < Fr(12, 10) * npunc * R / (1 - R)) or \
            npunc > Fr(3, 10) * ncw * L * (1 - R):            # (19-39)
        navb += ncbps
        npunc = max(0, ncw * L - navb - nshrt)                # (19-40)
        extra = 1
    nsym = navb // ncbps                                      # (19-41)
    nrep = max(0, navb - ncw * L * (1 - R) - npld)            # (19-42)
    psdu = floor(Fr(npld - 16, 8))                            # (32-43)
    return dict(n_sym_init=nsym_init, n_pld=npld, n_avbits=navb, n_cw=ncw, l_ldpc=L, n_shrt=int(nshrt),
                n_punc=int(npunc), n_rep=int(nrep), ldpc_extra=extra, n_sym=nsym, psdu_length=psdu,
                n_pad=npld - 8 * psdu - 16)


_SOLVERS = {}


def my_solver(n, R):
    """info (k bits) -> parity (n - k bits) from H = [Hi | Hp]: Hp p = Hi i over GF(2)."""
    if (n, R) in _SOLVERS:
        return _SOLVERS[(n, R)]
    proto = PROTOTYPES[(n, RN[R])]
    z = ZS[n]
    H = np.zeros((len(proto) * z, 24 * z), np.uint8)
    for r, row in enumerate(proto):
        for c, s in enumerate(row):
            if s >= 0:
                for i in range(z):                            # Figure 19-12: row i, column (i + s) mod Z
                    H[r * z + i, c * z + (i + s) % z] = 1
    m = H.shape[0]
    k = n - m
    A = np.concatenate([H[:, k:], np.eye(m, dtype=np.uint8)], axis=1).astype(bool)
    for col in range(m):
        piv = col + np.nonzero(A[col:, col])[0][0]
        if piv != col:
            A[[col, piv]] = A[[piv, col]]
        rows = np.nonzero(A[:, col])[0]
        A[rows[rows != col]] ^= A[col]
    hp_inv = A[:, m:].astype(np.int64)
    hi = H[:, :k].astype(np.int64)
    _SOLVERS[(n, R)] = (lambda info: (hp_inv @ ((hi @ info) % 2)) % 2, H)
    return _SOLVERS[(n, R)]


def my_encode(bits, p, R):
    n, ncw = p["l_ldpc"], p["n_cw"]
    k = int(n * Fr(*R))
    f, H = my_solver(n, R)

    def dist(total):
        return [total // ncw + (1 if i < total % ncw else 0) for i in range(ncw)]
    shr, pun, rep = dist(p["n_shrt"]), dist(p["n_punc"]), dist(p["n_rep"])
    out, pos = [], 0
    for i in range(ncw):
        kd = k - shr[i]
        info = np.zeros(k, np.int64)
        info[:kd] = bits[pos:pos + kd]
        pos += kd
        par = f(info)
        assert not ((H.astype(np.int64) @ np.concatenate([info, par])) % 2).any()
        body = np.concatenate([info[:kd], par])               # shortened bits not sent
        sent = body[:len(body) - pun[i]] if pun[i] else body  # last parity bits punctured
        if rep[i]:
            sent = np.concatenate([sent, np.concatenate([body] * (rep[i] // len(body) + 1))[:rep[i]]])
        out.append(sent)
    assert pos == len(bits)
    return np.concatenate(out).astype(np.uint8)


def my_scrambler(state, n):
    x = [(state >> (i - 1)) & 1 for i in range(1, 8)]         # x1..x7 (state bit 6 = x7)
    out = []
    for _ in range(n):
        o = x[6] ^ x[3]
        out.append(o)
        x = [o] + x[:6]
    return np.array(out, np.uint8)


QAM16 = {(0, 0): -3, (0, 1): -1, (1, 1): 1, (1, 0): 3}
QAM64 = {(0, 0, 0): -7, (0, 0, 1): -5, (0, 1, 1): -3, (0, 1, 0): -1, (1, 1, 0): 1, (1, 1, 1): 3,
         (1, 0, 1): 5, (1, 0, 0): 7}
QAM256 = {"1100": 1, "1101": 3, "1111": 5, "1110": 7, "1010": 9, "1011": 11, "1001": 13, "1000": 15,
          "0100": -1, "0101": -3, "0111": -5, "0110": -7, "0010": -9, "0011": -11, "0001": -13, "0000": -15}


def my_map(bits, nb):
    b = np.asarray(bits, np.int64).reshape(-1, nb)
    if nb == 1:
        return np.where(b[:, 0] == 1, 1.0, -1.0).astype(complex)
    if nb == 2:
        return ((2 * b[:, 0] - 1) + 1j * (2 * b[:, 1] - 1)) / np.sqrt(2)
    if nb == 4:
        return np.array([QAM16[tuple(r[:2])] + 1j * QAM16[tuple(r[2:])] for r in b]) / np.sqrt(10)
    if nb == 6:
        return np.array([QAM64[tuple(r[:3])] + 1j * QAM64[tuple(r[3:])] for r in b]) / np.sqrt(42)
    s = ["".join(map(str, r)) for r in b]
    return np.array([QAM256[v[:4]] + 1j * QAM256[v[4:]] for v in s]) / np.sqrt(170)


MR = {10: ((-28, -23, 28), (-21, -9, 27), (-7, -1, 26), (1, 7, 25), (9, 21, 24), (23, 28, 23)),
      20: ((-58, -55, 58), (-53, -27, 57), (-25, -13, 56), (-11, -2, 55), (2, 11, 52), (13, 25, 51),
           (27, 53, 50), (55, 58, 49))}
PIL = {10: [-22, -8, 8, 22], 20: [-54, -26, -12, 12, 26, 54]}
PSI = {10: [1, 1, 1, -1], 20: [1, 1, 1, -1, -1, 1]}
P127 = 1 - 2 * my_scrambler(0x7F, 127).astype(float)          # (17-25)


def mr(k, bw):
    for lo, hi, off in MR[bw]:
        if lo <= k <= hi:
            return k + off
    return None


def check_ppdu(bw, mcs, ltf, M, mpdus, seed):
    mp = ngv_phy.mcs_params(bw, mcs)
    R = mp["rate"]
    apep = ngv_mac.build_ampdu(mpdus, mp["mbps"], bw=bw, mcs=mcs)
    ppdu = ngv_phy.NgvPpdu(apep, ngv_phy.NgvConfig(bw=bw, mcs=mcs, ltf=ltf, midamble=M, seed=seed))
    p = my_params(len(apep), mp["n_dbps"], mp["n_cbps"], R)
    for key in ("n_sym", "n_cw", "l_ldpc", "n_shrt", "n_punc", "n_rep", "ldpc_extra", "psdu_length", "n_pad"):
        assert p[key] == ppdu.lp[key], (key, p[key], ppdu.lp[key])
    bits = np.zeros(p["n_pld"], np.uint8)
    bits[16:16 + 8 * len(ppdu.psdu)] = np.unpackbits(np.frombuffer(ppdu.psdu, np.uint8), bitorder="little")
    coded = my_encode(bits ^ my_scrambler(seed, len(bits)), p, R)
    nfft = 64 if bw == 10 else 128
    F = nfft // 64
    scale = nfft / np.sqrt(56 if bw == 10 else 114)
    nsr = 28 if bw == 10 else 58
    tl = {"2x": 80, "1x": 48, "2x-rep": 144}[ltf] * F
    d0 = 720 * F + tl
    worst = 0.0
    for n in range(p["n_sym"]):
        g = coded[n * mp["n_cbps"]:(n + 1) * mp["n_cbps"]]
        if mcs == 15:
            nsd = mp["n_sd"]
            dk = np.where(g == 1, 1.0, -1.0)
            d = np.concatenate([dk, dk * np.exp(1j * (np.arange(nsd) + nsd) * np.pi)])
        else:
            d = my_map(g, mp["n_bpscs"])
        q = 1.0 if n < M else P127[((n - M) // M) % 127]
        pos = d0 + n * 80 * F + (n // M) * tl
        Y = np.fft.fft(ppdu.samples[pos + 16 * F:pos + 16 * F + nfft]) / scale
        for k in range(-nsr, nsr + 1):
            g_k = 1.0 if (bw == 10 or k < 0) else 1j
            if k in PIL[bw]:
                v = PSI[bw][(n + PIL[bw].index(k)) % len(PSI[bw])] * P127[(n + 4) % 127]
            else:
                m = mr(k, bw)
                v = 0.0 if m is None else d[m]
            worst = max(worst, abs(Y[k % nfft] - v * g_k * q))
    return worst, p


class TestIndependentChain(unittest.TestCase):

    def test_parameter_sweep(self):
        """The LDPC/padding numbers for every BW and NGV-MCS and APEP_LENGTH 1..2999 and every 37th up to
        12 000 octets."""
        n = 0
        for bw in (10, 20):
            for mcs in ngv_phy.VALID_MCS[bw]:
                mp = ngv_phy.mcs_params(bw, mcs)
                for apep in list(range(1, 3000)) + list(range(3000, 12000, 37)):
                    a = my_params(apep, mp["n_dbps"], mp["n_cbps"], mp["rate"])
                    b = ldpc.params(ldpc.n_sym_init(apep, mp["n_dbps"]), mp["n_cbps"], mp["n_dbps"], mp["rate"])
                    n += 1
                    if any(a[key] != b[key] for key in a):
                        self.fail("bw %d mcs %d apep %d: %s vs %s" % (bw, mcs, apep, a, b))
        self.assertGreater(n, 68000)

    def test_data_tones(self):
        """Every configuration (BW, NGV-MCS, LTF type, midamble 4/8/16) with 1, 2, 3 and 5 MPDUs: every tone
        of every data symbol equals the independent chain's value."""
        rng = np.random.default_rng(99)
        # one station (S), one AC: a short QoS Data MPDU first (reaches L_LDPC 648/1296 and N_CW 1 at
        # the high NGV-MCSs), then unsecured and signed CAMs
        tiny = ngv_mac.mpdu(ngv_mac.mac_header(helpers.STA_S[0], seq=7, qos_tid=3), ngv_mac.body_epd(bytes(8)))
        pool = [tiny, helpers.POOL[1], helpers.POOL[0], helpers.POOL[2], helpers.POOL[3]]
        seen = set()
        for bw, mcs, ltf, M in helpers.all_configs():
            for nm in (1, 2, 3, 5):
                seed = int(rng.integers(1, 128))
                with self.subTest(bw=bw, mcs=mcs, ltf=ltf, M=M, mpdus=nm):
                    worst, p = check_ppdu(bw, mcs, ltf, M, pool[:nm], seed)
                    self.assertLess(worst, 1e-9)
                seen.add(("L", p["l_ldpc"]))
                seen.add(("NCW", min(p["n_cw"], 3)))
                for key in ("n_shrt", "n_punc", "n_rep", "ldpc_extra"):
                    if p[key]:
                        seen.add(key)
        for need in [("L", 648), ("L", 1296), ("L", 1944), ("NCW", 1), ("NCW", 2), ("NCW", 3), "n_shrt",
                     "n_punc", "n_rep", "ldpc_extra"]:
            with self.subTest(branch=need):
                self.assertIn(need, seen)


if __name__ == "__main__":
    unittest.main()
