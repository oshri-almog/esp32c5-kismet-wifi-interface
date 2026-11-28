# SPDX-License-Identifier: MIT
"""
The non-NGV (clause 17, 10 MHz channel spacing = 802.11p) parts: the legacy preamble as both PPDU
formats share it, a clause 17 transmitter (FORMAT = NON_NGV_10, 32.2.5) and the receive functions the
NGV reference receiver and the 802.11p receiver model have in common (synchronisation on L-STF/L-LTF,
legacy channel estimate, SIGNAL-type symbol demodulation).

Sample-rate convention: a 10 MHz channel is sampled at 10 MS/s with a 64-point DFT, a 20 MHz NGV
channel at 20 MS/s with a 128-point DFT; F = N_FFT / 64 scales every sample count.

Original code (MIT).
"""

from math import ceil

import numpy as np

from .common import (L_LTF_26, L_STF_26, LEGACY_DATA_SC, LEGACY_PILOT_SC, LEGACY_PILOT_VAL,
                     LEGACY_RATES, Timeline, bcc_encode, bytes_to_bits, deinterleave, interleave,
                     lsig_bits, pilot_polarity, qam_map, scrambler_sequence, time_periodic)

TONE_INDEX = np.arange(-26, 27)


def nfft(bw):
    return 64 if bw == 10 else 128


def gamma(k):
    """Tone rotation for a 20 MHz NGV PPDU (32.3.7.4, Equation (32-5)): 1 for k < 0, j for k >= 0."""
    k = np.asarray(k)
    return np.where(k < 0, 1.0 + 0j, 1j)


def subchannel_tones(bw):
    """For each 10 MHz subchannel i_BW: the DFT tone index k - K_shift(i_BW) of legacy tones -26..26
    (Equations (32-6), (32-7): K_shift(i) = (N_10MHz - 1 - 2i) x 32)."""
    if bw == 10:
        return [TONE_INDEX]
    return [TONE_INDEX - 32, TONE_INDEX + 32]


def legacy_bins(vals53, bw):
    """53 values for tones -26..26 duplicated over each 10 MHz subchannel with the tone rotation."""
    n = nfft(bw)
    X = np.zeros(n, np.complex128)
    for kk in subchannel_tones(bw):
        rot = gamma(kk) if bw == 20 else 1.0
        X[kk % n] += vals53 * rot
    return X


def ntone_legacy(bw, field):
    """N_Field^Tone of Table 32-8 for the pre-NGV fields."""
    base = {"L-STF": 12, "L-LTF": 52, "SIG": 52}[field]
    return base * (bw // 10)


def sig_vals(d48, n_pilot):
    """48 BPSK values d_k + pilots p_n P_k (Equations (32-9), (32-11) to (32-13); clause 17 (17-22))."""
    v = np.zeros(53, np.complex128)
    v[LEGACY_DATA_SC + 26] = d48
    v[LEGACY_PILOT_SC + 26] = LEGACY_PILOT_VAL * pilot_polarity(n_pilot)
    return v


def lstf_segment(bw, eta=1.0):
    F = nfft(bw) // 64
    return time_periodic(legacy_bins(L_STF_26, bw), nfft(bw), ntone_legacy(bw, "L-STF"), 0, 160 * F, eta)


def lltf_segment(bw, eta=1.0):
    F = nfft(bw) // 64
    return time_periodic(legacy_bins(L_LTF_26, bw), nfft(bw), ntone_legacy(bw, "L-LTF"), -32 * F,
                         160 * F, eta)


def sig_segment(d48, n_pilot, bw):
    F = nfft(bw) // 64
    return time_periodic(legacy_bins(sig_vals(d48, n_pilot), bw), nfft(bw), ntone_legacy(bw, "SIG"),
                         -16 * F, 80 * F)


def encode_sig24(bits24):
    """24 bits -> BCC R=1/2 -> 48-bit BPSK interleaver -> 48 BPSK values (17.3.5.6 to 17.3.5.8)."""
    return qam_map(interleave(bcc_encode(bits24, (1, 2)), 48, 1), 1)


# ----------------------------------------------------------------------------------------------------
# Clause 17 transmitter (NON_NGV_10 format: a 10 MHz 802.11p PPDU)
# ----------------------------------------------------------------------------------------------------


class LegacyPpdu:
    """A clause 17 PPDU at 10 MHz channel spacing (10 MS/s).  psdu includes the FCS."""

    def __init__(self, psdu, rate=6.0, seed=0x5D):
        rb, nbpsc, cr, ncbps, ndbps = LEGACY_RATES[rate]
        self.psdu = bytes(psdu)
        self.rate, self.seed = rate, seed
        L = len(self.psdu)
        if not 1 <= L <= 4095:
            raise ValueError("PSDU length 1..4095")
        self.n_sym = ceil((16 + 8 * L + 6) / ndbps)                     # Equation (17-11)
        bits = np.zeros(self.n_sym * ndbps, np.uint8)
        bits[16:16 + 8 * L] = bytes_to_bits(self.psdu)
        sc = bits ^ scrambler_sequence(seed, len(bits))
        sc[16 + 8 * L:16 + 8 * L + 6] = 0                                # 17.3.5.3 tail after scrambling
        d = qam_map(interleave(bcc_encode(sc, cr), ncbps, nbpsc), nbpsc).reshape(self.n_sym, 48)
        self.signal = lsig_bits(rate, L)
        tl = Timeline()
        tl.add(lstf_segment(10), "L-STF")
        tl.add(lltf_segment(10), "L-LTF")
        tl.add(sig_segment(encode_sig24(self.signal), 0, 10), "SIGNAL")
        for n in range(self.n_sym):
            tl.add(sig_segment(d[n], n + 1, 10), "DATA")
        self.samples = tl.samples()
        self.fs = 10e6
        self.txtime_us = 40 + 8 * self.n_sym


# ----------------------------------------------------------------------------------------------------
# Receive side
# ----------------------------------------------------------------------------------------------------


def lltf_symbol_time(bw):
    """One 6.4 us L-LTF period (64 F samples) as transmitted (for cross-correlation)."""
    n = nfft(bw)
    X = legacy_bins(L_LTF_26, bw)
    return np.fft.ifft(X) * (n / np.sqrt(ntone_legacy(bw, "L-LTF")))


def sync(x, bw, fs=None, threshold=0.75, search_from=0):
    """Packet detection and timing on the legacy preamble: L-STF autocorrelation (lag 1.6 us) for
    detection and coarse CFO, L-LTF cross-correlation for the timing, the two L-LTF periods for the
    fine CFO.  -> dict(start = first L-STF sample, cfo_hz) or None."""
    n = nfft(bw)
    F = n // 64
    fs = fs or 1e6 * bw
    lag = 16 * F
    win = 48 * F
    x = np.asarray(x, np.complex128)
    seg = x[search_from:]
    if len(seg) < 400 * F:
        return None
    prod = seg[lag:] * np.conj(seg[:-lag])
    c = np.convolve(prod, np.ones(win), "valid")
    p = np.convolve(np.abs(seg[lag:]) ** 2, np.ones(win), "valid")
    metric = np.abs(c) / np.maximum(p, 1e-30)
    above = metric > threshold
    # first run of at least 32 F samples above the threshold
    run = np.convolve(above.astype(np.int32), np.ones(32 * F, np.int32), "valid")
    idx = np.nonzero(run == 32 * F)[0]
    if len(idx) == 0:
        return None
    n0 = int(idx[0])
    cfo_c = np.angle(c[n0 + 16 * F]) / (2 * np.pi * lag / fs)
    # coarse-corrected cross-correlation with one L-LTF period
    t = np.arange(len(seg))
    ycc = seg * np.exp(-2j * np.pi * cfo_c * t / fs)
    ref = lltf_symbol_time(bw)
    lo = max(n0 + 100 * F, 0)
    hi = min(n0 + 320 * F, len(ycc) - 64 * F * 2 - 1)
    if hi <= lo:
        return None
    best, tb = -1.0, lo
    cc = np.array([np.abs(np.vdot(ref, ycc[tt:tt + 64 * F])) for tt in range(lo, hi + 64 * F)])
    for tt in range(lo, hi):
        v = cc[tt - lo] + cc[tt - lo + 64 * F]
        if v > best:
            best, tb = v, tt
    start = tb - 192 * F
    a = ycc[tb:tb + 64 * F]
    b = ycc[tb + 64 * F:tb + 128 * F]
    cfo_f = np.angle(np.vdot(a, b)) / (2 * np.pi * 64 * F / fs)
    return {"start": search_from + start, "cfo_hz": cfo_c + cfo_f, "metric": float(metric[n0 + 16 * F])}


class LegacyFrontEnd:
    """Legacy channel estimate and SIGNAL-type symbol demodulation of one packet.

    x: samples already CFO-corrected, start: index of the first L-STF sample, backoff: how many
    samples before the end of each guard interval the DFT window starts (absorbed by the channel
    estimate)."""

    def __init__(self, x, start, bw, backoff=None):
        self.x = x
        self.bw = bw
        self.n = nfft(bw)
        self.F = self.n // 64
        self.start = start
        self.bo = 2 * self.F if backoff is None else backoff
        self.subs = subchannel_tones(bw)
        F, n = self.F, self.n
        p1 = start + 192 * F - self.bo
        Y1 = np.fft.fft(x[p1:p1 + n])
        Y2 = np.fft.fft(x[p1 + n:p1 + 2 * n])
        ref = legacy_bins(L_LTF_26, bw) * (n / np.sqrt(ntone_legacy(bw, "L-LTF")))
        used = np.abs(ref) > 0
        self.H = np.zeros(n, np.complex128)
        self.H[used] = (Y1[used] + Y2[used]) / 2 / ref[used]
        # noise variance per DFT bin from the difference of the two L-LTF periods
        sig = float(np.mean(np.abs(self.H[used] * ref[used]) ** 2))
        self.n0_bin = max(float(np.mean(np.abs(Y1[used] - Y2[used]) ** 2) / 2), 1e-7 * sig)
        self.sig_scale = n / np.sqrt(ntone_legacy(bw, "SIG"))

    def symbol(self, pos, n_pilot):
        """Demodulate the 80F-sample OFDM symbol at pos (start of its GI) as a SIGNAL/legacy data
        symbol with pilot polarity p_n_pilot.  -> (list of 48 equalised values per subchannel,
        list of 48 noise variances per subchannel)."""
        F, n = self.F, self.n
        p = pos + 16 * F - self.bo
        Y = np.fft.fft(self.x[p:p + n])
        outs, n0s = [], []
        for kk in self.subs:
            rot = gamma(kk) if self.bw == 20 else 1.0
            Hs = self.H[kk % n] * self.sig_scale * rot
            Ye = Y[kk % n] / np.where(np.abs(Hs) > 0, Hs, 1)
            piv = LEGACY_PILOT_SC + 26
            want = LEGACY_PILOT_VAL * pilot_polarity(n_pilot)
            w = np.abs(Hs[piv]) ** 2
            ph = np.angle(np.sum(w * Ye[piv] * np.conj(want)))
            Ye = Ye * np.exp(-1j * ph)
            dv = LEGACY_DATA_SC + 26
            outs.append(Ye[dv])
            n0s.append(self.n0_bin / np.maximum(np.abs(Hs[dv]) ** 2, 1e-30))
        return outs, n0s


def bpsk_llr(y, n0):
    return -4.0 * np.real(y) / n0


def sig_llr48(fe, pos, n_pilot):
    """Combined (over the 10 MHz subchannels) deinterleaved LLRs of one SIGNAL-type symbol."""
    outs, n0s = fe.symbol(pos, n_pilot)
    llr = sum(bpsk_llr(o, q) for o, q in zip(outs, n0s))
    return deinterleave(llr, 48, 1), outs
