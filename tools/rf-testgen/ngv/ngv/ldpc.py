# SPDX-License-Identifier: MIT
"""
802.11 LDPC as the NGV Data field uses it (IEEE Std 802.11-2024 32.3.9.4 points to the VHT SU PPDU
process of 21.3.10.5.4, taken with m_STBC = 1 and with the LDPC Extra Symbol bit that NGV-SIG carries).

- The 12 codes of 19.3.11.7.2 (Table 19-15): n = 648 / 1296 / 1944, R = 1/2, 2/3, 3/4, 5/6, built from
  the Annex F matrix prototypes (Tables F-1 to F-3, ldpc_tables.py) with the cyclic-permutation
  matrices of 19.3.11.7.4 (Figure 19-12).
- A systematic encoder (19.3.11.7.3) using the dual-diagonal parity part of those matrices.
- The PPDU encoding process 19.3.11.7.5 steps a) to g) with the VHT changes of 21.3.10.5.4
  (Equations (21-61) to (21-63)): codeword count and length (Table 19-16), shortening (19-37),
  puncturing (19-38) to (19-40) with the extra-symbol rule, repetition (19-42), Figure 19-13.
- A normalised min-sum belief-propagation decoder and the receive-side inverse of the encoding process.

Original code (MIT).
"""

from fractions import Fraction
from math import ceil

import numpy as np

from .ldpc_tables import PROTOTYPES, Z

RATE_NAME = {(1, 2): "1/2", (2, 3): "2/3", (3, 4): "3/4", (5, 6): "5/6"}
BIG = 1e3          # LLR of a known (shortened) bit


class LdpcCode:
    """One of the 12 codes: parity-check matrix H ((n-k) x n), encoder and decoder."""

    def __init__(self, n, rate):
        rate = tuple(rate)
        proto = np.array(PROTOTYPES[(n, RATE_NAME[rate])], np.int64)
        z = Z[n]
        mb, nb = proto.shape
        assert nb == 24
        self.n, self.z, self.rate = n, z, rate
        self.k = n * rate[0] // rate[1]
        self.m = n - self.k
        self.mb, self.kb = mb, nb - mb
        self.proto = proto
        # edges: block (r, c) with shift s connects check r*z + i to variable c*z + (i + s) mod z
        er, ev = [], []
        for r in range(mb):
            for c in range(nb):
                s = proto[r, c]
                if s >= 0:
                    i = np.arange(z)
                    er.append(r * z + i)
                    ev.append(c * z + (i + s) % z)
        er = np.concatenate(er)
        ev = np.concatenate(ev)
        order = np.lexsort((ev, er))
        er, ev = er[order], ev[order]
        deg = np.bincount(er, minlength=self.m)
        self.dmax = int(deg.max())
        adj = np.full((self.m, self.dmax), n, np.int64)          # n = a dummy variable
        slot = np.arange(len(er)) - np.repeat(np.cumsum(deg) - deg, deg)
        adj[er, slot] = ev
        self.adj = adj
        self.edge_valid = adj < n
        # variable -> edge ids (edge id = check * dmax + slot), padded with a dummy edge id
        eid = er * self.dmax + slot
        vdeg = np.bincount(ev, minlength=n)
        self.vmax = int(vdeg.max())
        n_edges_pad = self.m * self.dmax
        vedges = np.full((n, self.vmax), n_edges_pad, np.int64)
        o2 = np.argsort(ev, kind="stable")
        ev2, eid2 = ev[o2], eid[o2]
        vslot = np.arange(len(ev2)) - np.repeat(np.cumsum(vdeg) - vdeg, vdeg)
        vedges[ev2, vslot] = eid2
        self.vedges = vedges
        self._check_structure()

    # -------------------------------------------------------------------------------------------
    def H(self):
        """The dense parity-check matrix (for tests)."""
        Hm = np.zeros((self.m, self.n), np.uint8)
        for r in range(self.m):
            for v in self.adj[r]:
                if v < self.n:
                    Hm[r, v] ^= 1
        return Hm

    def _check_structure(self):
        """The parity part of every 802.11 prototype: column kb holds shifts at row 0, one middle row
        and the last row (top = bottom), then a dual diagonal of zero shifts."""
        p = self.proto[:, self.kb:]
        col0 = np.nonzero(p[:, 0] >= 0)[0]
        assert len(col0) == 3 and col0[0] == 0 and col0[-1] == self.mb - 1, "unexpected prototype"
        assert p[0, 0] == p[-1, 0], "unexpected prototype"
        self._h_top = int(p[0, 0])
        self._mid_row = int(col0[1])
        self._h_mid = int(p[col0[1], 0])
        for j in range(1, self.mb):
            assert p[j - 1, j] == 0 and p[j, j] == 0

    def encode(self, info):
        """info: (..., k) bits -> codewords (..., n) = (i_0..i_{k-1}, p_0..p_{n-k-1}), H c^T = 0."""
        info = np.asarray(info, np.uint8)
        shp = info.shape[:-1]
        s = info.reshape(-1, self.kb, self.z)
        ncw = s.shape[0]
        lam = np.zeros((ncw, self.mb, self.z), np.uint8)
        for r in range(self.mb):
            for c in range(self.kb):
                h = self.proto[r, c]
                if h >= 0:
                    lam[:, r] ^= np.roll(s[:, c], -h, axis=-1)          # (P_h x)[i] = x[(i + h) mod z]
        p = np.zeros((ncw, self.mb, self.z), np.uint8)
        tot = np.bitwise_xor.reduce(lam, axis=1)
        p[:, 0] = np.roll(tot, self._h_mid, axis=-1)                   # P_hmid p0 = sum of lambda
        p[:, 1] = lam[:, 0] ^ np.roll(p[:, 0], -self._h_top, axis=-1)
        for i in range(1, self.mb - 1):
            nxt = lam[:, i] ^ p[:, i]
            if i == self._mid_row:
                nxt ^= np.roll(p[:, 0], -self._h_mid, axis=-1)
            p[:, i + 1] = nxt
        cw = np.concatenate([s.reshape(ncw, -1), p.reshape(ncw, -1)], axis=1)
        return cw.reshape(shp + (self.n,))

    def syndrome(self, cw):
        cw = np.asarray(cw, np.uint8).reshape(-1, self.n)
        ext = np.concatenate([cw, np.zeros((cw.shape[0], 1), np.uint8)], axis=1)
        return np.bitwise_xor.reduce(ext[:, self.adj], axis=2)

    def decode(self, llr, max_iter=50, alpha=0.75):
        """Normalised min-sum (flooding).  llr: (..., n), ln P(0)/P(1).  -> (hard bits (..., n),
        converged flags (...), iterations used)."""
        llr = np.asarray(llr, float)
        shp = llr.shape[:-1]
        L = llr.reshape(-1, self.n)
        ncw = L.shape[0]
        Lext = np.concatenate([np.clip(L, -BIG, BIG), np.full((ncw, 1), BIG)], axis=1)
        R = np.zeros((ncw, self.m, self.dmax))
        valid = self.edge_valid[None]
        total = Lext.copy()
        done = np.zeros(ncw, bool)
        it = 0
        hard = (total[:, :self.n] < 0).astype(np.uint8)
        for it in range(1, max_iter + 1):
            Q = total[:, self.adj] - R
            Q = np.where(valid, Q, BIG)
            sgn = np.where(Q < 0, -1.0, 1.0)
            mag = np.abs(Q)
            sprod = np.prod(sgn, axis=2, keepdims=True)
            i1 = np.argmin(mag, axis=2)
            m1 = np.take_along_axis(mag, i1[..., None], axis=2)
            mag2 = mag.copy()
            np.put_along_axis(mag2, i1[..., None], np.inf, axis=2)
            m2 = mag2.min(axis=2, keepdims=True)
            slot = np.arange(self.dmax)[None, None, :]
            mins = np.where(slot == i1[..., None], m2, m1)
            Rn = alpha * sprod * sgn * mins
            Rn = np.where(valid, Rn, 0.0)
            # frozen (converged) codewords keep their messages
            R = np.where(done[:, None, None], R, Rn)
            Rflat = np.concatenate([R.reshape(ncw, -1), np.zeros((ncw, 1))], axis=1)
            total = Lext.copy()
            total[:, :self.n] += Rflat[:, self.vedges].sum(axis=2)
            hard = (total[:, :self.n] < 0).astype(np.uint8)
            ok = ~self.syndrome(hard).any(axis=1)
            done |= ok
            if done.all():
                break
        return hard.reshape(shp + (self.n,)), done.reshape(shp), it


_CODES = {}


def code(n, rate):
    key = (n, tuple(rate))
    if key not in _CODES:
        _CODES[key] = LdpcCode(n, rate)
    return _CODES[key]


# ----------------------------------------------------------------------------------------------------
# PPDU encoding process (19.3.11.7.5 + 21.3.10.5.4, m_STBC = 1)
# ----------------------------------------------------------------------------------------------------


def n_sym_init(apep_length, ndbps, n_service=16):
    """Equation (21-62), m_STBC = 1."""
    return ceil((8 * apep_length + n_service) / ndbps)


def params(nsym_init, ncbps, ndbps, rate):
    """All the numbers of 19.3.11.7.5 a) to e) for N_SYM,init symbols.  rate: (num, den)."""
    R = Fraction(*rate)
    npld = nsym_init * ndbps                                   # (21-61)
    navbits = nsym_init * ncbps                                # (21-63)
    if navbits <= 648:                                         # Table 19-16
        ncw = 1
        lldpc = 1296 if navbits >= npld + 912 * (1 - R) else 648
    elif navbits <= 1296:
        ncw = 1
        lldpc = 1944 if navbits >= npld + 1464 * (1 - R) else 1296
    elif navbits <= 1944:
        ncw, lldpc = 1, 1944
    elif navbits <= 2592:
        ncw = 2
        lldpc = 1944 if navbits >= npld + 2916 * (1 - R) else 1296
    else:
        ncw = ceil(Fraction(npld) / (1944 * R))
        lldpc = 1944
    k = int(lldpc * R)
    nshrt = max(0, ncw * k - npld)                             # (19-37)
    npunc = max(0, ncw * lldpc - navbits - nshrt)              # (19-38)
    extra = 0
    if ((npunc > Fraction(1, 10) * ncw * lldpc * (1 - R) and
         nshrt < Fraction(6, 5) * npunc * R / (1 - R)) or
            npunc > Fraction(3, 10) * ncw * lldpc * (1 - R)):
        navbits += ncbps                                       # (19-39)
        npunc = max(0, ncw * lldpc - navbits - nshrt)          # (19-40)
        extra = 1
    nsym = navbits // ncbps                                    # (19-41)
    nrep = max(0, int(navbits - ncw * lldpc * (1 - R) - npld))  # (19-42)
    return {"n_sym_init": nsym_init, "n_sym": nsym, "n_pld": npld, "n_avbits": navbits,
            "n_cw": ncw, "l_ldpc": lldpc, "k": k, "rate": tuple(rate), "n_shrt": nshrt,
            "n_punc": npunc, "n_rep": nrep, "ldpc_extra": extra,
            "psdu_length": (npld - 16) // 8,                     # Equation (32-43)
            "n_pad": npld - 16 - 8 * ((npld - 16) // 8)}         # Equation (32-28)


def _split(total, ncw):
    base, extra = divmod(total, ncw)
    return [base + (1 if i < extra else 0) for i in range(ncw)]


def encode_ppdu(bits, p):
    """bits: the N_pld scrambled SERVICE + PSDU + pad bits.  -> N_avbits coded bits (19.3.11.7.5 f),
    codewords in sequence, bit i_0 first (19.3.11.7.6)."""
    bits = np.asarray(bits, np.uint8)
    assert len(bits) == p["n_pld"]
    c = code(p["l_ldpc"], p["rate"])
    shr = _split(p["n_shrt"], p["n_cw"])
    pun = _split(p["n_punc"], p["n_cw"])
    rep = _split(p["n_rep"], p["n_cw"])
    out = []
    pos = 0
    for i in range(p["n_cw"]):
        kd = c.k - shr[i]
        info = np.zeros(c.k, np.uint8)
        info[:kd] = bits[pos:pos + kd]
        pos += kd
        cw = c.encode(info)
        kept = np.concatenate([cw[:kd], cw[c.k:]])               # shortened bits discarded
        if pun[i]:
            kept = kept[:len(kept) - pun[i]]                     # last parity bits punctured
        if rep[i]:
            src = np.concatenate([cw[:kd], cw[c.k:]])
            kept = np.concatenate([kept, np.resize(src, rep[i])])
        out.append(kept)
    coded = np.concatenate(out)
    assert pos == p["n_pld"] and len(coded) == p["n_avbits"], (pos, len(coded), p)
    return coded


def decode_ppdu(llr, p, max_iter=50, alpha=0.75):
    """Inverse of encode_ppdu on LLRs (ln P(0)/P(1)) of the N_avbits coded bits.  -> (N_pld bits,
    all codewords converged, per-codeword convergence)."""
    llr = np.asarray(llr, float)
    assert len(llr) == p["n_avbits"]
    c = code(p["l_ldpc"], p["rate"])
    shr = _split(p["n_shrt"], p["n_cw"])
    pun = _split(p["n_punc"], p["n_cw"])
    rep = _split(p["n_rep"], p["n_cw"])
    full = np.zeros((p["n_cw"], c.n))
    pos = 0
    for i in range(p["n_cw"]):
        kd = c.k - shr[i]
        nk = kd + (c.n - c.k)                                    # codeword after shortening removal
        nt = nk - pun[i]
        seg = llr[pos:pos + nt + rep[i]]
        pos += nt + rep[i]
        body = np.zeros(nk)
        body[:nt] = seg[:nt]
        if rep[i]:
            r = seg[nt:]
            idx = np.arange(rep[i]) % nk
            np.add.at(body, idx, r)
        full[i, :kd] = body[:kd]
        full[i, kd:c.k] = BIG                                    # shortened: known zeros
        full[i, c.k:] = body[kd:]
    assert pos == len(llr)
    hard, ok, _ = c.decode(full, max_iter=max_iter, alpha=alpha)
    out = np.concatenate([hard[i, :c.k - shr[i]] for i in range(p["n_cw"])])
    return out, bool(ok.all()), ok
