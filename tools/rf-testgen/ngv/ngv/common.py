# SPDX-License-Identifier: MIT
"""
Shared IEEE 802.11 OFDM building blocks for the NGV (IEEE 802.11bd) tools.

Clause, table and equation numbers are those of IEEE Std 802.11-2024 (802.11bd-2022 is rolled into it:
NGV MAC = clause 31, NGV PHY = clause 32).  This module holds what the NGV PHY reuses from clause 17
(OFDM PHY), clause 19 (HT) and clause 21 (VHT): bit order, scrambler, BCC, the BPSK interleaver, the
constellations, the pilot polarity sequence, the legacy training sequences and the HT CRC-8.

Original code (MIT).  Nothing here is copied from GPL implementations.
"""

import struct
import zlib

import numpy as np

# ----------------------------------------------------------------------------------------------------
# Bits.  802.11 sends every octet LSB first (17.3.5.2 for the PSDU, 9.2.2 for the MAC).
# ----------------------------------------------------------------------------------------------------


def bytes_to_bits(data):
    return np.unpackbits(np.frombuffer(bytes(data), np.uint8), bitorder="little")


def bits_to_bytes(bits):
    return np.packbits(np.asarray(bits, np.uint8), bitorder="little").tobytes()


def int_to_bits(value, n):
    """n bits of value, LSB first (the 802.11 convention for every multi-bit header field)."""
    return np.array([(int(value) >> i) & 1 for i in range(n)], np.uint8)


def bits_to_int(bits):
    return int(sum(int(b) << i for i, b in enumerate(bits)))


# ----------------------------------------------------------------------------------------------------
# Scrambler: S(x) = x^7 + x^4 + 1 (17.3.5.5, Figure 17-7).
# State convention: an int whose bit 6 is x7 and bit 0 is x1 (the state "1011101" of the clause 17
# example is 0x5D).  Each step outputs x7 ^ x4 and shifts it in at x1.
# ----------------------------------------------------------------------------------------------------


def scrambler_period(state):
    """The 127 output bits of the scrambler from a nonzero 7-bit state."""
    if not 1 <= state <= 127:
        raise ValueError("scrambler state must be 1..127")
    out = np.empty(127, np.uint8)
    s = state
    for i in range(127):
        fb = ((s >> 6) ^ (s >> 3)) & 1
        out[i] = fb
        s = ((s << 1) & 0x7E) | fb
    return out


def scrambler_sequence(state, n):
    return np.resize(scrambler_period(state), n)


def state_after_outputs(first7):
    """The register after it has output the 7 bits first7: they are the register (17.3.5.5: a receiver
    loads the first 7 descrambler-input bits of SERVICE, which were scrambled zeros)."""
    o = [int(b) for b in first7]
    return sum(o[i] << (6 - i) for i in range(7))


def seed_from_outputs(first7):
    """The initial state that produces the 7 output bits first7 (for reporting the scrambler seed)."""
    want = np.asarray(first7, np.uint8)
    for s in range(1, 128):
        if np.array_equal(scrambler_period(s)[:7], want):
            return s
    return 0          # all-zero output: not a valid scrambler stream


def descramble(bits):
    """Descramble a SERVICE-led bit stream: the first 7 bits are the scrambled zeros of SERVICE B0-B6
    (17.3.5.5, 32.3.9.2), so they set the descrambler.  Returns (descrambled bits, initial seed)."""
    bits = np.asarray(bits, np.uint8)
    st = state_after_outputs(bits[:7])
    out = bits.copy()
    out[:7] = 0
    if st:
        out[7:] ^= scrambler_sequence(st, len(bits) - 7)
    return out, seed_from_outputs(bits[:7])


# 17.3.5.10, Equation (17-25): the pilot polarity sequence p_0..p_126, the scrambler output from the
# all-ones state with 0 -> +1 and 1 -> -1, cyclically extended.
PILOT_POLARITY = 1.0 - 2.0 * scrambler_period(0x7F).astype(np.float64)


def pilot_polarity(n):
    return PILOT_POLARITY[int(n) % 127]


# ----------------------------------------------------------------------------------------------------
# BCC: K = 7, g0 = 133 (octal), g1 = 171 (octal), A (g0) output first (17.3.5.6, Figure 17-8),
# puncturing of Figure 17-9.
# ----------------------------------------------------------------------------------------------------

_G0 = np.array([1, 0, 1, 1, 0, 1, 1], np.uint8)        # taps by delay 0..6
_G1 = np.array([1, 1, 1, 1, 0, 0, 1], np.uint8)
PUNCTURE = {(1, 2): np.array([1, 1], bool),
            (2, 3): np.array([1, 1, 1, 0], bool),        # A0 B0 A1 (B1 stolen)
            (3, 4): np.array([1, 1, 1, 0, 0, 1], bool)}  # A0 B0 A1 B2 (B1, A2 stolen)


def bcc_encode(bits, rate=(1, 2)):
    bits = np.asarray(bits, np.uint8)
    n = len(bits)
    a = np.convolve(bits, _G0)[:n] & 1
    b = np.convolve(bits, _G1)[:n] & 1
    ab = np.empty(2 * n, np.uint8)
    ab[0::2] = a
    ab[1::2] = b
    mask = PUNCTURE[tuple(rate)]
    if (2 * n) % len(mask):
        raise ValueError("bit count does not fill the puncturing period")
    return ab[np.resize(mask, 2 * n)]


def depuncture(llr, rate, n_info):
    """Put punctured LLRs back as 0 (erasures): -> 2 * n_info LLRs in A0 B0 A1 B1 ... order."""
    mask = np.resize(PUNCTURE[tuple(rate)], 2 * n_info)
    out = np.zeros(2 * n_info)
    out[mask] = np.asarray(llr, float)[:int(mask.sum())]
    return out


# Trellis.  State bit i = the input bit delayed by i + 1; next state = ((s << 1) | u) & 63.
def _trellis():
    ps = np.zeros((64, 2), np.int64)      # predecessor of next-state ns for dropped bit x
    sa = np.zeros((64, 2))                # +1 / -1 sign of output A on that branch (bit 0 -> +1)
    sb = np.zeros((64, 2))
    for ns in range(64):
        u = ns & 1
        for x in range(2):
            s = (ns >> 1) | (x << 5)
            reg = [u] + [(s >> d) & 1 for d in range(6)]      # delay 0..6
            a = 0
            b = 0
            for d in range(7):
                a ^= int(reg[d]) & int(_G0[d])
                b ^= int(reg[d]) & int(_G1[d])
            ps[ns, x] = s
            sa[ns, x] = 1 - 2 * a
            sb[ns, x] = 1 - 2 * b
    return ps, sa, sb


_PS, _SA, _SB = _trellis()


def viterbi_decode(llr, n_info, terminated=True, traceback=None):
    """Soft-decision Viterbi decoder for the rate-1/2 mother code.

    llr: 2 * n_info LLRs (A0 B0 A1 B1 ..., LLR = ln P(bit 0)/P(bit 1), punctured positions 0).
    terminated: the trellis ends in state 0 (6 zero tail bits); else the best end state is taken.
    traceback: None = maximum-likelihood over the whole block; an int D = a hardware-style decoder
               that releases each bit after a traceback of D steps from the best state then (the way a
               receiver decodes a long packet without waiting for its end).
    """
    llr = np.asarray(llr, float).reshape(n_info, 2)
    pm = np.full(64, -1e30)
    pm[0] = 0.0
    dec = np.zeros((n_info, 64), np.uint8)
    best = np.zeros(n_info, np.int64) if traceback else None
    la = llr[:, 0]
    lb = llr[:, 1]
    for t in range(n_info):
        cand = pm[_PS] + _SA * la[t] + _SB * lb[t]
        x = (cand[:, 1] > cand[:, 0]).astype(np.uint8)
        pm = np.where(x == 1, cand[:, 1], cand[:, 0])
        pm -= pm.max()
        dec[t] = x
        if best is not None:
            best[t] = int(np.argmax(pm))
    out = np.zeros(n_info, np.uint8)
    if not traceback:
        s = 0 if terminated else int(np.argmax(pm))
        for t in range(n_info - 1, -1, -1):
            out[t] = s & 1
            s = (s >> 1) | (int(dec[t, s]) << 5)
        return out
    # sliding-window release: decide bits [i0, i0 + B) by tracing back from the best state at
    # time min(i0 + B + D, n) - 1
    D = int(traceback)
    B = max(D // 2, 1)
    for i0 in range(0, n_info, B):
        i1 = min(i0 + B, n_info)
        tend = min(i0 + B + D, n_info) - 1
        if tend == n_info - 1 and terminated:
            s = 0
        else:
            s = int(best[tend])
        for t in range(tend, i0 - 1, -1):
            if t < i1:
                out[t] = s & 1
            s = (s >> 1) | (int(dec[t, s]) << 5)
    return out


# ----------------------------------------------------------------------------------------------------
# Clause 17 interleaver (17.3.5.7, Equations (17-15) to (17-18)).
# ----------------------------------------------------------------------------------------------------


def interleaver_index(ncbps, nbpsc):
    """j(k): the position after interleaving of coded bit k of a symbol."""
    s = max(nbpsc // 2, 1)
    k = np.arange(ncbps)
    i = (ncbps // 16) * (k % 16) + k // 16
    j = s * (i // s) + (i + ncbps - (16 * i) // ncbps) % s
    return j


def interleave(bits, ncbps, nbpsc):
    j = interleaver_index(ncbps, nbpsc)
    b = np.asarray(bits).reshape(-1, ncbps)
    out = np.empty_like(b)
    out[:, j] = b
    return out.reshape(-1)


def deinterleave(vals, ncbps, nbpsc):
    j = interleaver_index(ncbps, nbpsc)
    v = np.asarray(vals).reshape(-1, ncbps)
    return v[:, j].reshape(-1)


# ----------------------------------------------------------------------------------------------------
# Constellations: BPSK..64-QAM per 17.3.5.8 (Tables 17-14 to 17-18), 256-QAM per 21.3.10.9 (Figures
# 21-24 to 21-27).  Per axis the bits b0 b1 ... (b0 first) are a Gray code of the level index, b0 the
# most significant bit: e.g. 16-QAM 00 -> -3, 01 -> -1, 11 -> 1, 10 -> 3.
# ----------------------------------------------------------------------------------------------------

K_MOD = {1: 1.0, 2: 1 / np.sqrt(2), 4: 1 / np.sqrt(10), 6: 1 / np.sqrt(42), 8: 1 / np.sqrt(170)}


def _axis_levels(m):
    """For an axis of m bits: levels[g] = amplitude of the Gray-coded bit pattern g (b0 = MSB)."""
    n = 1 << m
    lev = np.zeros(n)
    for i in range(n):
        g = i ^ (i >> 1)                     # Gray code of level index i
        lev[g] = 2 * i - (n - 1)
    return lev


_LEVELS = {m: _axis_levels(m) for m in (1, 2, 3, 4)}


def _axis_value(bits, m):
    idx = np.zeros(bits.shape[0], np.int64)
    for c in range(m):
        idx = (idx << 1) | bits[:, c]
    return _LEVELS[m][idx]


def qam_map(bits, nbpsc):
    b = np.asarray(bits, np.int64).reshape(-1, nbpsc)
    if nbpsc == 1:
        d = (2.0 * b[:, 0] - 1.0).astype(np.complex128)
    else:
        m = nbpsc // 2
        d = _axis_value(b[:, :m], m) + 1j * _axis_value(b[:, m:], m)
    return d * K_MOD[nbpsc]


def _axis_llr(y, m, scale, n0):
    """Max-log LLRs (ln P(0)/P(1)) of the m bits of one axis; y real, already divided by K_MOD."""
    lev = _LEVELS[m]
    n = len(lev)
    dist = (y[:, None] - lev[None, :]) ** 2 * (scale ** 2)        # (y - x)^2 in signal units
    out = np.empty((len(y), m))
    for c in range(m):
        bit = np.array([(g >> (m - 1 - c)) & 1 for g in range(n)], bool)
        d1 = dist[:, bit].min(axis=1)
        d0 = dist[:, ~bit].min(axis=1)
        out[:, c] = (d1 - d0) / n0
    return out


def qam_llr(y, nbpsc, n0):
    """LLRs of equalised symbols y (complex), with n0 the complex noise variance of each (array or
    scalar): LLR = [min_{x: b=1} |y-x|^2 - min_{x: b=0} |y-x|^2] / n0, per axis (max-log)."""
    y = np.asarray(y, np.complex128).reshape(-1)
    n0 = np.broadcast_to(np.asarray(n0, float), y.shape).astype(float)
    k = K_MOD[nbpsc]
    if nbpsc == 1:
        return (-4.0 * y.real * k / n0)[:, None].reshape(-1)
    m = nbpsc // 2
    li = _axis_llr(y.real / k, m, k, n0)
    lq = _axis_llr(y.imag / k, m, k, n0)
    return np.concatenate([li, lq], axis=1).reshape(-1)


# ----------------------------------------------------------------------------------------------------
# Legacy (non-HT) training fields: L-STF Equation (19-8) (= clause 17 eq. (17-6) with the QPSK
# normalisation), L-LTF Equation (19-11) (= clause 17 eq. (17-8)), both for subcarriers -26..26.
# ----------------------------------------------------------------------------------------------------

L_STF_26 = np.sqrt(0.5) * np.array(
    [0, 0, 1 + 1j, 0, 0, 0, -1 - 1j, 0, 0, 0, 1 + 1j, 0, 0, 0, -1 - 1j, 0, 0, 0, -1 - 1j, 0, 0, 0,
     1 + 1j, 0, 0, 0, 0, 0, 0, 0, -1 - 1j, 0, 0, 0, -1 - 1j, 0, 0, 0, 1 + 1j, 0, 0, 0, 1 + 1j, 0, 0, 0,
     1 + 1j, 0, 0, 0, 1 + 1j, 0, 0], np.complex128)
LTF_LEFT = np.array([1, 1, -1, -1, 1, 1, -1, 1, -1, 1, 1, 1, 1, 1, 1, -1, -1, 1, 1, -1, 1, -1, 1, 1, 1, 1],
                    np.float64)                               # Equation (32-18)
LTF_RIGHT = np.array([1, -1, -1, 1, 1, -1, 1, -1, 1, -1, -1, -1, -1, -1, 1, 1, -1, -1, 1, -1, 1, -1, 1, 1,
                      1, 1], np.float64)                      # Equation (32-19)
L_LTF_26 = np.concatenate([LTF_LEFT, [0.0], LTF_RIGHT]).astype(np.complex128)
assert len(L_STF_26) == 53 and len(L_LTF_26) == 53

# 17.3.5.10: the legacy data subcarriers in the order of d_k (Equation (17-23)) and the pilots
# P_{-21,-7,7,21} = {1, 1, 1, -1} (Equation (17-24)).
LEGACY_DATA_SC = np.array([k for k in range(-26, 27) if k not in (0, -21, -7, 7, 21)])
LEGACY_PILOT_SC = np.array([-21, -7, 7, 21])
LEGACY_PILOT_VAL = np.array([1.0, 1.0, 1.0, -1.0])
assert len(LEGACY_DATA_SC) == 48

# Table 17-6 RATE field R1..R4 (transmitted R1 first) and Table 17-4 parameters, keyed by the
# 10 MHz channel spacing data rate (Mb/s): (R1R2R3R4, N_BPSC, coding rate, N_CBPS, N_DBPS).
LEGACY_RATES = {
    3.0: ("1101", 1, (1, 2), 48, 24),
    4.5: ("1111", 1, (3, 4), 48, 36),
    6.0: ("0101", 2, (1, 2), 96, 48),
    9.0: ("0111", 2, (3, 4), 96, 72),
    12.0: ("1001", 4, (1, 2), 192, 96),
    18.0: ("1011", 4, (3, 4), 192, 144),
    24.0: ("0001", 6, (2, 3), 288, 192),
    27.0: ("0011", 6, (3, 4), 288, 216),
}
RATE_BY_BITS = {v[0]: k for k, v in LEGACY_RATES.items()}


def lsig_bits(rate_mbps, length):
    """The 24 L-SIG / SIGNAL bits (Figure 17-5, 17.3.4): RATE R1-R4, reserved 0, LENGTH (12 bits,
    LSB first at B5), even parity over B0-B16, 6 zero tail bits."""
    if not 0 <= length <= 4095:
        raise ValueError("LENGTH must fit 12 bits")
    rb = LEGACY_RATES[rate_mbps][0]
    b = [int(c) for c in rb] + [0] + list(int_to_bits(length, 12))
    b.append(sum(b) & 1)
    b += [0] * 6
    return np.array(b, np.uint8)


def parse_lsig(bits):
    """-> dict(rate, length, parity_ok, tail_ok) or rate None for an unknown RATE."""
    bits = [int(b) for b in bits]
    rb = "".join(str(b) for b in bits[0:4])
    return {"rate": RATE_BY_BITS.get(rb), "rate_bits": rb, "reserved": bits[4],
            "length": bits_to_int(bits[5:17]),
            "parity_ok": (sum(bits[0:17]) & 1) == bits[17] and True,
            "tail_ok": not any(bits[18:24])}


# ----------------------------------------------------------------------------------------------------
# CRCs
# ----------------------------------------------------------------------------------------------------


def crc8_ht(bits):
    """The HT-SIG CRC (19.3.9.4.4, Equation (19-18), Figure 19-8): G(D) = D^8 + D^2 + D + 1, register
    preset to ones, bits in m0 first, output inverted, c7 first.  Returns [c7, c6, ..., c0] (already
    inverted, in transmission order).  Also the MPDU delimiter CRC (9.7.2, Figure 9-1332) and, its first
    four bits, the HE-SIG-A / NGV-SIG CRC (27.3.11.7.3; NGV-SIG with L = 13 per Table 32-10)."""
    c = [1] * 8                    # c[0] .. c[7]
    for m in bits:
        fb = int(m) ^ c[7]
        c[7], c[6], c[5], c[4], c[3] = c[6], c[5], c[4], c[3], c[2]
        c[2] = c[1] ^ fb
        c[1] = c[0] ^ fb
        c[0] = fb
    return [1 - c[i] for i in range(7, -1, -1)]


def fcs(mpdu):
    """The 802.11 FCS: CRC-32, least significant octet first (9.2.4.8)."""
    return struct.pack("<I", zlib.crc32(bytes(mpdu)) & 0xFFFFFFFF)


def fcs_ok(frame):
    return len(frame) >= 4 and fcs(frame[:-4]) == bytes(frame[-4:])


# ----------------------------------------------------------------------------------------------------
# OFDM time-domain helpers.  Field waveforms follow the continuous-time sums of 32.3.7.3 (Equation
# (32-3)) sampled at N_FFT / T_DFT: x[n] = sum_k X_k exp(j 2 pi k n / N_FFT) / sqrt(N_tone).
# Windowing (w_T of Equation (32-3), for which 17.3.2.5 only gives an example): every field is
# generated one sample longer than its duration (the cyclic continuation) with the first and the last
# sample weighted 0.5, and neighbouring fields overlap by that sample - the discrete form of the
# 17.3.2.5 window with T_TR = one sample period.
# ----------------------------------------------------------------------------------------------------


def bins_from_tones(values, kmin, n_fft):
    """Values for subcarriers kmin, kmin+1, ... -> the n_fft IDFT bins (bin = k mod n_fft)."""
    X = np.zeros(n_fft, np.complex128)
    k = np.arange(kmin, kmin + len(values))
    X[k % n_fft] = values
    return X


def time_periodic(X, n_fft, n_tone, start, length, scale=1.0):
    """Samples start .. start+length (inclusive: +1 overlap sample) of the periodic waveform of bins X,
    with the 0.5 edge weights.  start < 0 gives a cyclic prefix."""
    x = np.fft.ifft(X) * (n_fft / np.sqrt(n_tone)) * scale
    idx = (np.arange(length + 1) + start) % n_fft
    s = x[idx].copy()
    s[0] *= 0.5
    s[-1] *= 0.5
    return s


class Timeline:
    """Overlap-add of windowed fields: each segment carries one extra sample that overlaps the next."""

    def __init__(self):
        self.parts = []
        self.pos = 0
        self.marks = {}

    def add(self, seg, name=None):
        if name is not None:
            self.marks.setdefault(name, []).append(self.pos)
        self.parts.append((self.pos, seg))
        self.pos += len(seg) - 1

    def samples(self):
        y = np.zeros(self.pos + 1, np.complex128)
        for p, s in self.parts:
            y[p:p + len(s)] += s
        return y
