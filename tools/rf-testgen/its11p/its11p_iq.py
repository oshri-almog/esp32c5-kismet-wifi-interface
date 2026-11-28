#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""
its11p_iq.py - an IEEE 802.11p (ITS-G5) baseband IQ generator for conducted receiver tests.

It is the IEEE 802.11 OFDM PHY (IEEE Std 802.11-2020 clause 17) at half clock: 10 MHz channel spacing,
64-point FFT at 10 MS/s, 156.25 kHz subcarrier spacing, 8 us symbols (1.6 us guard interval), 32 us
preamble.  Everything is the 20 MHz numerology at half the sample rate (802.11-2020 17.1.1 and Table 17-5).

    python3 its11p_iq.py frames.pcap -o OUTDIR/test [--rate 6] [--fs 20e6] [--gap-ms 100] ...

Input:  a pcap or pcapng of IEEE 802.11 MPDUs, link type 127 (radiotap + 802.11) or 105 (802.11).
        Link type 147 (USER0) is taken as radiotap when its records start with a radiotap header (the
        ESP32-C5 firmware's own ITS-G5 stream).  The FCS (CRC-32) is appended when the record has none;
        for radiotap the Flags field's FCS bit (0x10) says which, for link type 105 --fcs decides.
Output: OUT.cs8   interleaved int8 I/Q              (hackrf_transfer -t)
        OUT.c16   interleaved int16 I/Q, little end. (PortaPack Mayhem Replay; with OUT.txt)
        OUT.txt   center_frequency=... / sample_rate=... (Mayhem's capture metadata file)
        OUT.cf32  interleaved float32 I/Q (GNU Radio gr_complex)
        OUT.json  what was generated: every burst's position, rate, scrambler seed and MPDU

Nothing here transmits anything: it only writes files.

Pure Python 3 + numpy.  Standard values are cited by IEEE Std 802.11-2020 clause/table/equation numbers
(the same text is clause 17 of 802.11-2012/2016; 802.11a-1999 clause 17 for the original).
"""

import argparse
import json
import math
import os
import struct
import sys
import time
import zlib

import numpy as np

__version__ = "1.2"
# 1.2 (2026-11-27): --fs 12.5e6, a 5/4 resample for hosts that cannot feed hackrf_transfer 40 MB/s.  The
#     10 and 20 MS/s outputs are unchanged.
# 1.1 (2026-11-23, review fixes): --timing pcap places records without a timestamp (pcapng Simple Packet
#     Blocks) --gap-ms after the previous burst instead of back to back; --scrambler-init takes the
#     802.11-2016+ SCRAMBLER_INITIAL_VALUE; the .json gives each burst's scrambler_init as well.  The
#     waveform is unchanged: 1.0 and 1.1 write identical .cs8/.c16/.cf32 files for the same arguments.

# ----------------------------------------------------------------------------------------------------
# PHY parameters
# ----------------------------------------------------------------------------------------------------

# 802.11-2020 Table 17-4 (modulation-dependent parameters) and Table 17-6 (contents of the RATE field,
# R1..R4 transmitted R1 first).  Keys are the 10 MHz (half-clocked) data rates; the 20 MHz rate is twice.
#            Mb/s : (R1R2R3R4, N_BPSC, coding rate, N_CBPS, N_DBPS)
RATES = {
    3.0:  ("1101", 1, (1, 2), 48, 24),
    4.5:  ("1111", 1, (3, 4), 48, 36),
    6.0:  ("0101", 2, (1, 2), 96, 48),
    9.0:  ("0111", 2, (3, 4), 96, 72),
    12.0: ("1001", 4, (1, 2), 192, 96),
    18.0: ("1011", 4, (3, 4), 192, 144),
    24.0: ("0001", 6, (2, 3), 288, 192),
    27.0: ("0011", 6, (3, 4), 288, 216),
}
MOD_NAME = {1: "BPSK", 2: "QPSK", 4: "16-QAM", 6: "64-QAM"}

# 802.11-2020 17.3.5.10: the 48 data subcarriers, in the order of the data symbols d_k (eq. 17-23 M(k)),
# and the 4 pilots at -21, -7, 7, 21 carrying {1, 1, 1, -1} x p_n (eq. 17-24/17-25).
DATA_SC = (list(range(-26, -21)) + list(range(-20, -7)) + list(range(-6, 0)) +
           list(range(1, 7)) + list(range(8, 21)) + list(range(22, 27)))
PILOT_SC = [-21, -7, 7, 21]
PILOT_BASE = np.array([1, 1, 1, -1], dtype=np.float64)

# 802.11-2020 eq. 17-6: the short training field, subcarriers -26..26
_S = [0, 0, 1+1j, 0, 0, 0, -1-1j, 0, 0, 0, 1+1j, 0, 0, 0, -1-1j, 0, 0, 0, -1-1j, 0, 0, 0, 1+1j, 0, 0, 0,
      0, 0, 0, 0, -1-1j, 0, 0, 0, -1-1j, 0, 0, 0, 1+1j, 0, 0, 0, 1+1j, 0, 0, 0, 1+1j, 0, 0, 0, 1+1j, 0, 0]
STF_FREQ = math.sqrt(13 / 6) * np.array(_S, dtype=np.complex128)
# 802.11-2020 eq. 17-8: the long training field, subcarriers -26..26
LTF_FREQ = np.array([1, 1, -1, -1, 1, 1, -1, 1, -1, 1, 1, 1, 1, 1, 1, -1, -1, 1, 1, -1, 1, -1, 1, 1, 1, 1,
                     0, 1, -1, -1, 1, 1, -1, 1, -1, 1, -1, -1, -1, -1, -1, 1, 1, -1, -1, 1, -1, 1, -1, 1, 1, 1,
                     1], dtype=np.complex128)
assert len(STF_FREQ) == 53 and len(LTF_FREQ) == 53

# 802.11-2020 Tables 17-8..17-11 (BPSK, QPSK, 16-QAM, 64-QAM encoding tables) and Table 17-7 (K_MOD)
_QAM16_AXIS = {(0, 0): -3, (0, 1): -1, (1, 1): 1, (1, 0): 3}
_QAM64_AXIS = {(0, 0, 0): -7, (0, 0, 1): -5, (0, 1, 1): -3, (0, 1, 0): -1,
               (1, 1, 0): 1, (1, 1, 1): 3, (1, 0, 1): 5, (1, 0, 0): 7}


def _axis_lut(table, nbits):
    lut = np.zeros(1 << nbits)
    for bits, v in table.items():
        idx = 0
        for b in bits:                  # b0 is the first bit of the group
            idx = (idx << 1) | b
        lut[idx] = v
    return lut


_LUT16 = _axis_lut(_QAM16_AXIS, 2)
_LUT64 = _axis_lut(_QAM64_AXIS, 3)
K_MOD = {1: 1.0, 2: 1 / math.sqrt(2), 4: 1 / math.sqrt(10), 6: 1 / math.sqrt(42)}

# ----------------------------------------------------------------------------------------------------
# Bit-level processing
# ----------------------------------------------------------------------------------------------------


def scrambler_period(seed):
    """One 127-bit period of the 802.11 scrambler sequence, S(x) = x^7 + x^4 + 1 (802.11-2020 17.3.5.5,
    Figure 17-7), from the 7-bit initial state `seed`.  Bit 6 of `seed` is x7 and bit 0 is x1, i.e. the
    state written x7..x1 left to right (the Annex example's 1011101 is 93 = 0x5D); this is also the
    convention of gr-ieee802-11 (lib/utils.cc scramble()).  The first 7 output bits, which scramble the
    7 zero scrambler-initialisation bits of SERVICE, are the receiver's way back to the state.

    Two conventions name the initial state, and `seed` is the OLD one:
      * register state x7..x1: 802.11a-1999 Annex G ("1011101") and 802.11-2012.  This is `seed`.
      * SCRAMBLER_INITIAL_VALUE: 802.11-2016 and later (802.11-2024 17.3.5.5; Annex I.1 Table I-14) name
        the initial state by the first 7 bits of the scrambling sequence, B0 = the first bit sent.  The
        Annex I.1 example's value is 54; the 17.3.5.5 NOTE 1 all-ones state's is 112.
    The two are a one-to-one map of 1..127: scrambler_initial_value(93) = 54, (127) = 112, and
    seed_from_initial_value() inverts it (checked against Annex I.1 Table I-14 in the review of 2026-11-23)."""
    if not 1 <= seed <= 127:
        raise ValueError("scrambler seed must be 1..127 (a nonzero 7-bit state)")
    state = seed
    out = np.empty(127, np.uint8)
    for i in range(127):
        fb = ((state >> 6) ^ (state >> 3)) & 1
        out[i] = fb
        state = ((state << 1) & 0x7E) | fb
    return out


def scrambler_sequence(seed, n):
    p = scrambler_period(seed)
    return np.resize(p, n)


def scrambler_initial_value(seed):
    """Register state x7..x1 (`seed`) -> 802.11-2016+ SCRAMBLER_INITIAL_VALUE (first 7 bits, B0 first)."""
    first7 = scrambler_period(seed)[:7]
    return int(sum(int(b) << i for i, b in enumerate(first7)))


_SEED_OF_INIT = {scrambler_initial_value(s): s for s in range(1, 128)}
assert len(_SEED_OF_INIT) == 127 and 0 not in _SEED_OF_INIT


def seed_from_initial_value(value):
    """802.11-2016+ SCRAMBLER_INITIAL_VALUE (1..127, B0 = first scrambler bit) -> register state x7..x1."""
    if value not in _SEED_OF_INIT:
        raise ValueError("SCRAMBLER_INITIAL_VALUE must be 1..127")
    return _SEED_OF_INIT[value]


# 802.11-2020 eq. 17-25: the pilot polarity sequence p_0..p_126 is the scrambler output from the all-ones
# state with 0 -> +1 and 1 -> -1.
PILOT_POLARITY = 1.0 - 2.0 * scrambler_period(0x7F).astype(np.float64)


def bytes_to_bits(data):
    """Octets to bits, each octet LSB first (802.11-2020 17.3.5.2 / 17.3.4: 'the LSB first')."""
    a = np.frombuffer(bytes(data), dtype=np.uint8)
    return np.unpackbits(a, bitorder="little")


def bits_to_bytes(bits):
    return np.packbits(np.asarray(bits, np.uint8), bitorder="little").tobytes()


# BCC: K = 7, g0 = 133 (octal), g1 = 171 (octal), output A (g0) first (802.11-2020 17.3.5.6, Fig. 17-8).
# Taps by delay 0..6: g0 = 1011011 -> delays 0,2,3,5,6; g1 = 1111001 -> delays 0,1,2,3,6.
_G0 = np.array([1, 0, 1, 1, 0, 1, 1], np.uint8)
_G1 = np.array([1, 1, 1, 1, 0, 0, 1], np.uint8)
# Puncturing (802.11-2020 Figure 17-9), applied to the serial stream A0 B0 A1 B1 A2 B2 ...
_PUNCT = {(1, 2): np.array([1, 1], bool),
          (2, 3): np.array([1, 1, 1, 0], bool),            # A0 B0 A1 (B1 stolen)
          (3, 4): np.array([1, 1, 1, 0, 0, 1], bool)}      # A0 B0 A1 B2 (B1, A2 stolen)


def bcc_encode(bits, rate=(1, 2)):
    bits = np.asarray(bits, np.uint8)
    n = len(bits)
    a = np.convolve(bits, _G0)[:n] & 1
    b = np.convolve(bits, _G1)[:n] & 1
    ab = np.empty(2 * n, np.uint8)
    ab[0::2] = a
    ab[1::2] = b
    mask = _PUNCT[tuple(rate)]
    if (2 * n) % len(mask):
        raise ValueError("bit count does not fit the puncturing period")
    return ab[np.resize(mask, 2 * n)]


def interleaver_map(ncbps, nbpsc):
    """j(k): where coded bit k of a symbol goes (802.11-2020 17.3.5.7, eq. 17-15 and 17-16)."""
    s = max(nbpsc // 2, 1)
    k = np.arange(ncbps)
    i = (ncbps // 16) * (k % 16) + k // 16
    j = s * (i // s) + (i + ncbps - (16 * i) // ncbps) % s
    return i, j


def interleave(bits, ncbps, nbpsc):
    _, j = interleaver_map(ncbps, nbpsc)
    bits = np.asarray(bits, np.uint8).reshape(-1, ncbps)
    out = np.empty_like(bits)
    out[:, j] = bits
    return out.reshape(-1)


def qam_map(bits, nbpsc):
    """Map interleaved bits to d_k with the normalisation K_MOD (802.11-2020 17.3.5.8)."""
    b = np.asarray(bits, np.int64).reshape(-1, nbpsc)
    if nbpsc == 1:
        d = (2 * b[:, 0] - 1).astype(np.complex128)
    elif nbpsc == 2:
        d = (2 * b[:, 0] - 1) + 1j * (2 * b[:, 1] - 1)
    elif nbpsc == 4:
        d = _LUT16[b[:, 0] * 2 + b[:, 1]] + 1j * _LUT16[b[:, 2] * 2 + b[:, 3]]
    elif nbpsc == 6:
        d = (_LUT64[b[:, 0] * 4 + b[:, 1] * 2 + b[:, 2]] +
             1j * _LUT64[b[:, 3] * 4 + b[:, 4] * 2 + b[:, 5]])
    else:
        raise ValueError(nbpsc)
    return d * K_MOD[nbpsc]


def signal_bits(rate_bits, length):
    """The 24 SIGNAL bits: RATE R1..R4, reserved 0, LENGTH 12 bits LSB first, even parity over bits 0-16,
    6 tail zeros (802.11-2020 17.3.4.2 to 17.3.4.4, Figure 17-5)."""
    if not 1 <= length <= 4095:
        raise ValueError("PSDU LENGTH must be 1..4095 octets")
    b = [int(c) for c in rate_bits] + [0] + [(length >> i) & 1 for i in range(12)]
    b.append(sum(b) & 1)
    b += [0] * 6
    return np.array(b, np.uint8)


def data_field_bits(psdu, ndbps):
    """SERVICE (16 zero bits) + PSDU + 6 tail + pad zeros, before scrambling (17.3.5.2 to 17.3.5.4)."""
    length = len(psdu)
    nsym = -(-(16 + 8 * length + 6) // ndbps)            # eq. 17-11
    ndata = nsym * ndbps                                 # eq. 17-12
    bits = np.zeros(ndata, np.uint8)
    bits[16:16 + 8 * length] = bytes_to_bits(psdu)
    return bits, nsym


# ----------------------------------------------------------------------------------------------------
# OFDM
# ----------------------------------------------------------------------------------------------------

def _freq_to_bins(values_m26_26):
    """53 values for subcarriers -26..26 -> the 64 IFFT bins (bin k mod 64)."""
    X = np.zeros(64, np.complex128)
    for idx, k in enumerate(range(-26, 27)):
        X[k % 64] = values_m26_26[idx]
    return X


def symbol_freq(data48, n_pilot):
    """48 data values + the pilots of OFDM symbol n (p_n, 17.3.5.10) -> the 64 IFFT bins."""
    X = np.zeros(64, np.complex128)
    X[np.array(DATA_SC) % 64] = data48
    X[np.array(PILOT_SC) % 64] = PILOT_BASE * PILOT_POLARITY[n_pilot % 127]
    return X


def ifft64(X):
    """The IFFT with numpy's 1/64 scaling: the scale of the 802.11 Annex tables."""
    return np.fft.ifft(X)


def windowed_symbol(X):
    """A data/SIGNAL OFDM symbol: 16-sample guard interval (cyclic prefix) + 64 samples + the first
    sample of the cyclic continuation, with the edge samples weighted 0.5: the discrete form of the
    window of 802.11-2020 17.3.2.5 (eq. 17-4) for T_TR = 2 samples, as the standard's worked example
    (Annex I.1, formerly 802.11a Annex G) builds every symbol; neighbours overlap by that one sample."""
    x = ifft64(X)
    s = np.concatenate([x[48:], x, x[:1]])
    s[0] *= 0.5
    s[-1] *= 0.5
    return s


def stf_time():
    x = ifft64(_freq_to_bins(STF_FREQ))
    s = x[np.arange(161) % 64].copy()                    # 10 short symbols (160) + 1 overlap sample
    s[0] *= 0.5
    s[-1] *= 0.5
    return s


def ltf_time():
    x = ifft64(_freq_to_bins(LTF_FREQ))
    s = np.concatenate([x[32:], x, x, x[:1]])            # GI2 (32) + 2 x 64 + 1 overlap sample
    s[0] *= 0.5
    s[-1] *= 0.5
    return s


_STF = stf_time()
_LTF = ltf_time()


class Burst:
    """One PPDU at the native rate (64-point numerology), with every intermediate kept for checks."""

    def __init__(self, psdu, rate, seed):
        if rate not in RATES:
            raise ValueError("rate %r not one of %s" % (rate, sorted(RATES)))
        rbits, nbpsc, coding, ncbps, ndbps = RATES[rate]
        self.psdu = bytes(psdu)
        self.rate = rate
        self.seed = seed
        self.nbpsc, self.coding, self.ncbps, self.ndbps = nbpsc, coding, ncbps, ndbps
        # SIGNAL: BCC 1/2, interleaved as BPSK (N_CBPS 48), BPSK, pilots p_0; not scrambled
        self.signal_bits = signal_bits(rbits, len(psdu))
        self.signal_coded = bcc_encode(self.signal_bits, (1, 2))
        self.signal_interleaved = interleave(self.signal_coded, 48, 1)
        self.signal_d = qam_map(self.signal_interleaved, 1)
        self.signal_X = symbol_freq(self.signal_d, 0)
        # DATA
        self.data_bits, self.nsym = data_field_bits(psdu, ndbps)
        self.scrambler_seq = scrambler_sequence(seed, len(self.data_bits))
        sc = self.data_bits ^ self.scrambler_seq
        tail = 16 + 8 * len(psdu)
        sc[tail:tail + 6] = 0                            # 17.3.5.3: the tail bits are zeroed after scrambling
        self.scrambled = sc
        self.coded = bcc_encode(sc, coding)
        self.interleaved = interleave(self.coded, ncbps, nbpsc)
        self.data_d = qam_map(self.interleaved, nbpsc).reshape(self.nsym, 48)
        self.data_X = [symbol_freq(self.data_d[n], n + 1) for n in range(self.nsym)]
        # time domain: STF 160 + LTF 160 + SIGNAL 80 + N_SYM x 80, one-sample overlaps, + 1 tail sample
        n = 320 + 80 * (1 + self.nsym) + 1
        y = np.zeros(n, np.complex128)
        y[0:161] += _STF
        y[160:321] += _LTF
        y[320:401] += windowed_symbol(self.signal_X)
        for k, X in enumerate(self.data_X):
            o = 400 + 80 * k
            y[o:o + 81] += windowed_symbol(X)
        self.samples = y

    @property
    def txtime_us_10mhz(self):
        """TXTIME at 10 MHz channel spacing: 32 us preamble + 8 us SIGNAL + 8 us x N_SYM (17.4.3)."""
        return 40.0 + 8.0 * self.nsym


# ----------------------------------------------------------------------------------------------------
# 2x interpolation (10 -> 20 MS/s)
# ----------------------------------------------------------------------------------------------------

def halfband_taps(half_len=47, beta=8.0):
    """A Kaiser-windowed half-band low-pass for 2x interpolation, gain 2 in the pass band: h[0] = 1 and
    every other even tap 0, so the original samples pass through unchanged.  The 802.11p signal is +-4.06
    MHz wide (26 x 156.25 kHz), its first image after zero-stuffing starts at 10 - 4.06 = 5.94 MHz:
    the transition band is 4.06..5.94 MHz around the half-band point 5 MHz.  95 taps with beta 8 give
    better than 80 dB image rejection (the check prints it)."""
    n = np.arange(-half_len, half_len + 1)
    h = np.sinc(n / 2.0) * np.kaiser(2 * half_len + 1, beta)
    h[(n % 2 == 0) & (n != 0)] = 0.0
    return h


HB_TAPS = halfband_taps()
HB_DELAY = (len(HB_TAPS) - 1) // 2          # 47 output samples


def interpolate2(y):
    z = np.zeros(2 * len(y), np.complex128)
    z[0::2] = y
    return np.convolve(z, HB_TAPS)            # full: the burst's sample 0 is at index HB_DELAY


# ----------------------------------------------------------------------------------------------------
# 5/4 resampling (10 -> 12.5 MS/s), for a host that cannot feed hackrf_transfer 40 MB/s
# ----------------------------------------------------------------------------------------------------

def lowpass_50msps_taps(half_len=120, beta=8.0, gain=5.0):
    """A Kaiser-windowed low-pass at 50 MS/s (the common rate of 10 and 12.5 MS/s), cut-off 5 MHz, for
    5/4 resampling.  The 802.11p signal is +-4.06 MHz wide; zero-stuffing 10 MS/s by 5 puts its first
    image at 10 - 4.06 = 5.94 MHz, which the decimation by 4 to 12.5 MS/s would fold into the band, so
    the transition band is 4.06..5.94 MHz, as for the half-band above.  241 taps with beta 8 give better
    than 80 dB rejection from 5.94 MHz (check/test_rates.py measures it).  half_len 120 is a multiple of
    4 and 5, so the filter delay is a whole number of samples at 10 and at 12.5 MS/s."""
    n = np.arange(-half_len, half_len + 1)
    h = (10.0 / 50.0) * np.sinc(n * 10.0 / 50.0) * np.kaiser(2 * half_len + 1, beta)
    return h * (gain / np.sum(h))


LP50_TAPS = lowpass_50msps_taps()
LP50_HALF = (len(LP50_TAPS) - 1) // 2      # 120 samples at 50 MS/s
R125_DELAY = LP50_HALF // 4                # 30 output samples at 12.5 MS/s


def resample_poly(x, up, down, h):
    """x upsampled by `up`, filtered with h (odd length, centred) and decimated by `down`, polyphase:
    the full convolution, so input sample 0 is at output index ((len(h) - 1) / 2) / down."""
    x = np.asarray(x, np.complex128)
    nfull = up * len(x) + len(h) - 1
    full = np.zeros(nfull + up, np.complex128)
    for p in range(up):
        c = np.convolve(x, h[p::up])
        full[p:p + up * len(c):up] = c
    return full[:nfull][::down]


def interpolate_12p5(y):
    """10 -> 12.5 MS/s (5/4).  Output sample R125_DELAY is input sample 0."""
    return resample_poly(y, 5, 4, LP50_TAPS)


FS_CHOICES = (10e6, 12.5e6, 20e6)


def to_output_rate(y, fs):
    """A burst at 10 MS/s -> (samples at fs, index of the burst's sample 0 in them)."""
    if fs == 10e6:
        return y, 0
    if fs == 20e6:
        return interpolate2(y), HB_DELAY
    if fs == 12.5e6:
        return interpolate_12p5(y), R125_DELAY
    raise ValueError("unsupported output rate %r" % fs)


# ----------------------------------------------------------------------------------------------------
# pcap / pcapng input, radiotap
# ----------------------------------------------------------------------------------------------------

def crc32_fcs(mpdu):
    """The 802.11 FCS: CRC-32 (the IEEE 802.3 polynomial), sent least significant byte first (9.2.4.8)."""
    return struct.pack("<I", zlib.crc32(mpdu) & 0xFFFFFFFF)


def fcs_ok(frame):
    return len(frame) >= 5 and crc32_fcs(frame[:-4]) == frame[-4:]


def read_capture(path):
    """Yield (timestamp_seconds, linktype, record bytes) from a pcap or pcapng file."""
    with open(path, "rb") as f:
        data = f.read()
    if len(data) < 24:
        raise ValueError("%s: too short for a capture file" % path)
    magic = data[:4]
    if magic == b"\x0a\x0d\x0d\x0a":
        yield from _read_pcapng(data)
        return
    for endian, nano in (("<", False), (">", False), ("<", True), (">", True)):
        want = 0xA1B23C4D if nano else 0xA1B2C3D4
        if struct.unpack(endian + "I", magic)[0] == want:
            break
    else:
        raise ValueError("%s: not a pcap or pcapng file" % path)
    linktype = struct.unpack_from(endian + "I", data, 20)[0] & 0x0FFFFFFF
    off = 24
    div = 1e9 if nano else 1e6
    while off + 16 <= len(data):
        sec, frac, incl, _orig = struct.unpack_from(endian + "IIII", data, off)
        off += 16
        if off + incl > len(data):
            break
        yield sec + frac / div, linktype, data[off:off + incl]
        off += incl


def _read_pcapng(data):
    off = 0
    endian = "<"
    ifaces = []
    while off + 12 <= len(data):
        btype = struct.unpack_from(endian + "I", data, off)[0]
        if btype == 0x0A0D0D0A:
            bom = data[off + 8:off + 12]
            endian = "<" if bom == b"\x4d\x3c\x2b\x1a" else ">"
            ifaces = []
        blen = struct.unpack_from(endian + "I", data, off + 4)[0]
        if blen < 12 or off + blen > len(data):
            break
        body = data[off + 8:off + blen - 4]
        if btype == 1:                                   # Interface Description Block
            linktype = struct.unpack_from(endian + "H", body, 0)[0]
            tsres = 1e-6
            o = 8
            while o + 4 <= len(body):
                code, olen = struct.unpack_from(endian + "HH", body, o)
                if code == 0:
                    break
                if code == 9 and olen >= 1:
                    v = body[o + 4]
                    tsres = 2.0 ** -(v & 0x7F) if v & 0x80 else 10.0 ** -v
                o += 4 + ((olen + 3) & ~3)
            ifaces.append((linktype, tsres))
        elif btype == 6:                                 # Enhanced Packet Block
            iid, tsh, tsl, caplen, _orig = struct.unpack_from(endian + "IIIII", body, 0)
            lt, res = ifaces[iid] if iid < len(ifaces) else (0, 1e-6)
            yield ((tsh << 32) | tsl) * res, lt, body[20:20 + caplen]
        elif btype == 3:                                 # Simple Packet Block
            orig = struct.unpack_from(endian + "I", body, 0)[0]
            lt = ifaces[0][0] if ifaces else 0
            yield None, lt, body[4:4 + orig]
        off += blen


def looks_like_radiotap(rec):
    if len(rec) < 8 or rec[0] != 0 or rec[1] != 0:
        return False
    rlen = struct.unpack_from("<H", rec, 2)[0]
    return 8 <= rlen <= len(rec)


def parse_radiotap(rec):
    """-> (802.11 frame, flags or None, rate in 500 kb/s units or None).  Only the fields before and
    including Rate are walked (TSFT, Flags, Rate: bits 0-2 of the first presence word)."""
    rlen = struct.unpack_from("<H", rec, 2)[0]
    present = struct.unpack_from("<I", rec, 4)[0]
    o = 8
    p = present
    while p & 0x80000000:                               # extended presence bitmaps
        p = struct.unpack_from("<I", rec, o)[0]
        o += 4
    flags = rate = None
    if present & 1:                                     # TSFT, u64 aligned to 8
        o = (o + 7) & ~7
        o += 8
    if present & 2:
        flags = rec[o]
        o += 1
    if present & 4:
        rate = rec[o]
    return rec[rlen:], flags, rate


def mpdus_from_capture(path, fcs_mode="auto", keep_bad_fcs=False, log=print):
    """Yield (timestamp, MPDU + FCS) for every 802.11 frame in the capture."""
    n_append = n_had = n_fixed = 0
    for idx, (ts, lt, rec) in enumerate(read_capture(path)):
        flags = None
        if lt == 127 or (lt == 147 and looks_like_radiotap(rec)):
            if not looks_like_radiotap(rec):
                log("  record %d: bad radiotap header, skipped" % idx)
                continue
            frame, flags, _rate = parse_radiotap(rec)
            if flags is not None and flags & 0x20:
                log("  record %d: radiotap says 802.11 header padding (0x20), skipped" % idx)
                continue
            has_fcs = bool(flags is not None and flags & 0x10)
            if fcs_mode == "present":
                has_fcs = True
            elif fcs_mode == "absent":
                has_fcs = False
        elif lt == 105:
            frame = rec
            if fcs_mode == "present":
                has_fcs = True
            elif fcs_mode == "absent":
                has_fcs = False
            else:
                has_fcs = fcs_ok(frame)
        else:
            log("  record %d: link type %d is not 802.11 (127, 105), skipped" % (idx, lt))
            continue
        if len(frame) < 10:
            log("  record %d: %d bytes is no 802.11 frame, skipped" % (idx, len(frame)))
            continue
        if has_fcs:
            n_had += 1
            if not fcs_ok(frame) and not keep_bad_fcs:
                frame = frame[:-4] + crc32_fcs(frame[:-4])
                n_fixed += 1
        else:
            frame = frame + crc32_fcs(frame)
            n_append += 1
        if len(frame) > 4095:
            log("  record %d: PSDU of %d octets is over the 4095 the LENGTH field holds, skipped"
                % (idx, len(frame)))
            continue
        yield ts, frame
    log("  FCS: appended to %d frames, already present in %d (%d of those recomputed as bad)"
        % (n_append, n_had, n_fixed))


# ----------------------------------------------------------------------------------------------------
# Output
# ----------------------------------------------------------------------------------------------------

class Writers:
    """Streams the scaled complex baseband to .cs8 / .c16 / .cf32 at once."""

    def __init__(self, base, formats, scale8):
        self.scale8 = scale8          # float sample -> int8 counts
        self.files = {}
        self.clipped = {"cs8": 0, "c16": 0}
        for fmt in formats:
            self.files[fmt] = open(base + "." + fmt, "wb")
        self.count = 0

    def write(self, x):
        x = np.asarray(x, np.complex128)
        iq = np.empty(2 * len(x), np.float64)
        iq[0::2] = x.real
        iq[1::2] = x.imag
        if "cs8" in self.files:
            v = np.rint(iq * self.scale8)
            c = int(np.count_nonzero(np.abs(v) > 127))
            self.clipped["cs8"] += c
            self.files["cs8"].write(np.clip(v, -127, 127).astype(np.int8).tobytes())
        if "c16" in self.files:
            # Mayhem's C8<->C16 conversion is x256 (firmware/application/io_convert.cpp), so the C16 file
            # carries the same level as the C8/cs8 one, with 8 more bits of resolution.
            v = np.rint(iq * self.scale8 * 256.0)
            c = int(np.count_nonzero(np.abs(v) > 32767))
            self.clipped["c16"] += c
            self.files["c16"].write(np.clip(v, -32767, 32767).astype("<i2").tobytes())
        if "cf32" in self.files:
            self.files["cf32"].write((iq * (self.scale8 / 127.0)).astype("<f4").tobytes())
        self.count += len(x)

    def write_zeros(self, n, chunk=1 << 20):
        """Silence: written as zero bytes straight away (fast for long gaps)."""
        size = {"cs8": 2, "c16": 4, "cf32": 8}
        z = bytes(8 * min(n, chunk))
        while n > 0:
            m = min(n, chunk)
            for fmt, f in self.files.items():
                f.write(z[:size[fmt] * m])
            self.count += m
            n -= m

    def close(self):
        for f in self.files.values():
            f.close()


# ----------------------------------------------------------------------------------------------------
# Main
# ----------------------------------------------------------------------------------------------------

def parse_rate(s):
    v = float(s)
    if v not in RATES:
        raise argparse.ArgumentTypeError("rate must be one of %s Mb/s (10 MHz channel)"
                                         % ", ".join("%g" % r for r in sorted(RATES)))
    return v


def parse_seed(s):
    s = str(s).lower()
    if s in ("random", "cycle"):
        return s
    v = int(s, 0)
    if not 1 <= v <= 127:
        raise argparse.ArgumentTypeError("seed must be 1..127, 'random' or 'cycle'")
    return v


def parse_scrambler_init(s):
    v = int(str(s), 0)
    if not 1 <= v <= 127:
        raise argparse.ArgumentTypeError("SCRAMBLER_INITIAL_VALUE must be 1..127")
    return v


def build_arg_parser():
    ap = argparse.ArgumentParser(
        description="IEEE 802.11p (ITS-G5, 10 MHz) IQ generator: 802.11 OFDM PHY (802.11-2020 clause 17) "
                    "at half clock.  It only writes files.",
        formatter_class=argparse.ArgumentDefaultsHelpFormatter)
    ap.add_argument("pcap", help="capture of 802.11 MPDUs: pcap/pcapng, link type 127 (radiotap) or 105")
    ap.add_argument("-o", "--out", required=True, help="output base name (OUT.cs8, OUT.c16, OUT.txt, ...)")
    ap.add_argument("--formats", default="cs8,c16,cf32",
                    help="comma list of cs8 (hackrf_transfer), c16 (+ .txt, PortaPack Mayhem), cf32 (GNU Radio)")
    ap.add_argument("--rate", type=parse_rate, default=6.0,
                    help="data rate in Mb/s at 10 MHz: 3, 4.5, 6, 9, 12, 18, 24 or 27")
    ap.add_argument("--fs", type=float, default=20e6, choices=list(FS_CHOICES),
                    help="output sample rate: 10e6 (native), 12.5e6 (5/4 resampled, 25 MB/s for a host "
                         "that cannot feed hackrf_transfer 40 MB/s) or 20e6 (2x, half-band interpolated)")
    ap.add_argument("--timing", choices=["gap", "period", "pcap"], default="gap",
                    help="frame placement: 'gap' = --gap-ms of silence after every burst, 'period' = a burst "
                         "every --period-ms, 'pcap' = the capture's own relative timestamps (a record "
                         "without one, a pcapng Simple Packet Block, gets --gap-ms of silence before and "
                         "after it)")
    ap.add_argument("--gap-ms", type=float, default=100.0, help="silence between bursts (timing gap)")
    ap.add_argument("--period-ms", type=float, default=100.0, help="burst start-to-start (timing period)")
    ap.add_argument("--min-gap-us", type=float, default=50.0,
                    help="timing pcap: bursts closer than this are pushed later")
    ap.add_argument("--lead-ms", type=float, default=1.0, help="silence before the first burst")
    ap.add_argument("--tail-ms", type=float, default=None,
                    help="silence after the last burst (default: --gap-ms in gap mode, the rest of the "
                         "period in period mode, --lead-ms in pcap mode)")
    ap.add_argument("--duration-s", type=float, default=None,
                    help="pad the file with silence to this total length (e.g. a whole number of "
                         "100 ms periods, so that hackrf_transfer -R loops it seamlessly)")
    ap.add_argument("--repeat", type=int, default=1, help="play the whole frame list this many times")
    ap.add_argument("--max-frames", type=int, default=0, help="use only the first N frames of the capture")
    ap.add_argument("--seed", type=parse_seed, default=0x5D,
                    help="scrambler initial REGISTER STATE x7..x1 (bit 6 = x7; the 802.11a-1999 / "
                         "802.11-2012 convention) 1..127 for every frame (default 93 = 1011101, the "
                         "Annex example's, whose 802.11-2016+ SCRAMBLER_INITIAL_VALUE is 54), 'random' (a "
                         "new nonzero state per frame, as 17.3.5.5 asks of a real transmitter) or 'cycle' "
                         "(1, 2, ..., 127, 1, ... as gr-ieee802-11 does)")
    ap.add_argument("--scrambler-init", type=parse_scrambler_init, default=None, metavar="V",
                    help="instead of --seed: the 802.11-2016+ SCRAMBLER_INITIAL_VALUE 1..127 for every "
                         "frame, i.e. the first 7 scrambler bits with B0 sent first (802.11-2024 17.3.5.5, "
                         "Annex I.1: 54 = state 93)")
    ap.add_argument("--random-seed", type=int, default=1, help="RNG seed for --seed random and the noise")
    ap.add_argument("--backoff-db", type=float, default=6.0,
                    help="put the largest |I| or |Q| of any burst this many dB under int8 full scale (127)")
    ap.add_argument("--freq-offset", type=float, default=0.0,
                    help="digital frequency shift in Hz (e.g. to move the signal off the LO)")
    ap.add_argument("--cfo", type=float, default=0.0, help="test impairment: carrier frequency offset in Hz")
    ap.add_argument("--snr", type=float, default=None,
                    help="test impairment: add AWGN at this SNR in dB (mean burst power over the noise "
                         "power in the 10 MHz channel)")
    ap.add_argument("--fcs", choices=["auto", "present", "absent"], default="auto",
                    help="whether the records carry an FCS: auto = radiotap Flags 0x10, or for link type "
                         "105 a valid CRC-32 at the end")
    ap.add_argument("--keep-bad-fcs", action="store_true",
                    help="keep a record's FCS even when it is wrong (default: recompute it)")
    ap.add_argument("--center-freq", type=float, default=5.9e9,
                    help="center frequency written to the Mayhem .txt (ch 180 = 5900 MHz)")
    ap.add_argument("--no-json", action="store_true", help="do not write OUT.json")
    ap.add_argument("--quiet", action="store_true")
    return ap


def main(argv=None):
    args = build_arg_parser().parse_args(argv)
    log = (lambda *a, **k: None) if args.quiet else print
    formats = [f.strip().lower() for f in args.formats.split(",") if f.strip()]
    for f in formats:
        if f not in ("cs8", "c16", "cf32"):
            sys.exit("unknown format %r" % f)
    fs = float(args.fs)
    t0 = time.time()

    log("its11p_iq %s: %s -> %s.{%s}" % (__version__, args.pcap, args.out, ",".join(formats)))
    frames = list(mpdus_from_capture(args.pcap, args.fcs, args.keep_bad_fcs, log))
    if args.max_frames:
        frames = frames[:args.max_frames]
    if not frames:
        sys.exit("no 802.11 frames in %s" % args.pcap)
    rbits, nbpsc, coding, ncbps, ndbps = RATES[args.rate]
    log("  %d MPDUs; %g Mb/s at 10 MHz (%s %d/%d, %g Mb/s at 20 MHz clock); %g MS/s out"
        % (len(frames), args.rate, MOD_NAME[nbpsc], coding[0], coding[1], 2 * args.rate, fs / 1e6))

    rng = np.random.default_rng(args.random_seed)
    if args.scrambler_init is not None:
        args.seed = seed_from_initial_value(args.scrambler_init)
        log("  --scrambler-init %d (802.11-2016+ SCRAMBLER_INITIAL_VALUE) = register state %d (x7..x1 %s)"
            % (args.scrambler_init, args.seed, format(args.seed, "07b")))

    # ---- the bursts, at the output rate, unscaled
    bursts = []           # (start_sample, samples(complex128), meta)
    cache = {}
    seed_counter = 0
    pos = int(round(args.lead_ms * 1e-3 * fs))
    gap = int(round(args.gap_ms * 1e-3 * fs))
    first_ts = None
    stamped = [ts for ts, _ in frames if ts is not None]
    n_no_ts = 0
    for rep in range(args.repeat):
        for fi, (ts, psdu) in enumerate(frames):
            if args.seed == "random":
                seed = int(rng.integers(1, 128))
            elif args.seed == "cycle":
                seed = seed_counter % 127 + 1
            else:
                seed = args.seed
            seed_counter += 1
            key = (psdu, seed)
            if key not in cache:
                b = Burst(psdu, args.rate, seed)
                y, off = to_output_rate(b.samples, fs)
                cache[key] = (y, b, off)
            y, b, off = cache[key]
            if args.timing == "pcap" and ts is not None:
                if first_ts is None:
                    first_ts = ts
                    base = pos
                    span = max(stamped) - ts            # the capture's span, from its first timestamp
                want = base + int(round((ts - first_ts + rep * (span + args.period_ms * 1e-3)) * fs))
                if bursts:
                    ps, py, _ = bursts[-1]
                    earliest = ps + len(py) + int(round(args.min_gap_us * 1e-6 * fs))
                    if want < earliest:
                        want = earliest
                start = max(want, pos)
            elif args.timing == "period":
                start = int(round(args.lead_ms * 1e-3 * fs)) + \
                    int(round((rep * len(frames) + fi) * args.period_ms * 1e-3 * fs))
                if bursts:
                    ps, py, _ = bursts[-1]
                    if start < ps + len(py):
                        sys.exit("--period-ms %.3f is shorter than a burst" % args.period_ms)
            elif args.timing == "pcap":
                # timing pcap, a record without a timestamp (a pcapng Simple Packet Block): --gap-ms after
                # the burst before it, and (pos below) --gap-ms before the burst after it
                n_no_ts += 1
                start = pos
                if bursts:
                    ps, py, _ = bursts[-1]
                    start = max(pos, ps + len(py) + gap)
            else:
                start = pos
            meta = {"index": len(bursts), "frame": fi, "repeat": rep, "seed": seed,
                    "scrambler_init": scrambler_initial_value(seed),
                    "psdu_octets": len(psdu), "n_sym": b.nsym, "txtime_us": b.txtime_us_10mhz,
                    "start_sample": start, "n_samples": len(y),
                    "burst_offset": off}
            bursts.append((start, y, meta))
            if args.timing == "gap" or (args.timing == "pcap" and ts is None):
                pos = start + len(y) + gap
            else:
                pos = start + len(y)
    if n_no_ts:
        log("  timing pcap: %d of %d bursts come from records without a timestamp (pcapng Simple Packet "
            "Block); each was placed with --gap-ms (%g ms) of silence before and after it"
            % (n_no_ts, len(bursts), args.gap_ms))
    last_s, last_y, _ = bursts[-1]
    end_of_bursts = last_s + len(last_y)
    if args.tail_ms is not None:
        total = end_of_bursts + int(round(args.tail_ms * 1e-3 * fs))
    elif args.timing == "gap":
        total = end_of_bursts + int(round(args.gap_ms * 1e-3 * fs))
    elif args.timing == "period":
        # N whole periods, the lead inside the first: looped (hackrf_transfer -R) the bursts stay
        # exactly one period apart across the loop point
        total = max(end_of_bursts, int(round(len(bursts) * args.period_ms * 1e-3 * fs)))
    else:
        total = end_of_bursts + int(round(args.lead_ms * 1e-3 * fs))
    if args.duration_s is not None:
        want_total = int(round(args.duration_s * fs))
        if want_total < end_of_bursts:
            sys.exit("--duration-s %.6f is shorter than the bursts (%.6f s)" % (args.duration_s, end_of_bursts / fs))
        total = want_total

    # ---- statistics and scale
    peak_iq = max(max(np.max(np.abs(y.real)), np.max(np.abs(y.imag))) for _, y, _ in bursts)
    peak_mag = max(np.max(np.abs(y)) for _, y, _ in bursts)
    # mean power over the nominal burst samples (filter ringing excluded)
    p_num = p_den = 0.0
    for _, y, m in bursts:
        o = m["burst_offset"]
        core = y[o:o + (len(y) - 2 * o)]
        p_num += float(np.sum(np.abs(core) ** 2))
        p_den += len(core)
    p_burst = p_num / p_den
    rms = math.sqrt(p_burst)
    if args.snr is not None:
        sigma2 = p_burst / (10 ** (args.snr / 10)) * (fs / 10e6)     # noise in 10 MHz = P / SNR
        headroom = peak_iq + 5.5 * math.sqrt(sigma2 / 2)
    else:
        sigma2 = 0.0
        headroom = peak_iq
    scale8 = 127.0 * 10 ** (-args.backoff_db / 20) / headroom

    # ---- write
    out_dir = os.path.dirname(os.path.abspath(args.out))
    os.makedirs(out_dir, exist_ok=True)
    w = Writers(args.out, formats, scale8)
    f_shift = args.freq_offset + args.cfo
    cursor = 0
    chunk = 1 << 20

    def emit(x, start):
        if f_shift:
            n = np.arange(start, start + len(x))
            x = x * np.exp(2j * np.pi * f_shift * n / fs)
        w.write(x)

    def emit_gap(n0, n1):
        if sigma2 == 0.0:
            w.write_zeros(n1 - n0)
            return
        n = n0
        while n < n1:
            m = min(chunk, n1 - n)
            w.write(math.sqrt(sigma2 / 2) * (rng.standard_normal(m) + 1j * rng.standard_normal(m)))
            n += m

    for start, y, meta in bursts:
        if start < cursor:
            sys.exit("internal error: overlapping bursts")
        emit_gap(cursor, start)
        x = y
        if sigma2:
            x = y + math.sqrt(sigma2 / 2) * (rng.standard_normal(len(y)) + 1j * rng.standard_normal(len(y)))
        emit(x, start)
        cursor = start + len(y)
    emit_gap(cursor, total)
    w.close()
    if "c16" in formats:
        with open(args.out + ".txt", "w", newline="\n") as f:
            f.write("center_frequency=%d\nsample_rate=%d\n" % (int(round(args.center_freq)), int(round(fs))))

    # ---- report
    on_time = sum(len(y) - 2 * m["burst_offset"] for _, y, m in bursts) / fs
    dur = total / fs
    papr = 20 * math.log10(peak_mag / rms)
    uniq = {}
    for _, y, m in bursts:
        uniq.setdefault((m["psdu_octets"], m["n_sym"]), 0)
        uniq[(m["psdu_octets"], m["n_sym"])] += 1
    log("  bursts: %d in %.3f s (%d samples)" % (len(bursts), dur, total))
    for (octets, nsym), cnt in sorted(uniq.items()):
        log("    %4d x PSDU %4d octets: N_SYM %3d, TXTIME %6.0f us, %6d samples at %g MS/s"
            % (cnt, octets, nsym, 40 + 8 * nsym, int(round((320 + 80 * (1 + nsym) + 1) * fs / 10e6)),
               fs / 1e6))
    log("  duty cycle %.3f %%  (%.1f ms on air)" % (100 * on_time / dur, on_time * 1e3))
    log("  peak/RMS: PAPR %.2f dB over all bursts; peak |I|,|Q| = %.1f counts (%.2f dBFS), "
        "burst RMS %.1f counts (%.2f dBFS of a full-scale 127 sine)"
        % (papr, peak_iq * scale8, 20 * math.log10(peak_iq * scale8 / 127), rms * scale8,
           20 * math.log10(rms * scale8 / 127)))
    # quantisation: the int8 signal against the exact one, over the bursts
    if "cs8" in formats:
        e_num = s_num = 0.0
        for _, y, m in bursts[:50]:
            q = (np.clip(np.rint(y.real * scale8), -127, 127) + 1j * np.clip(np.rint(y.imag * scale8), -127, 127))
            e_num += float(np.sum(np.abs(q - y * scale8) ** 2))
            s_num += float(np.sum(np.abs(y * scale8) ** 2))
        log("  int8 quantisation SNR over the bursts: %.1f dB" % (10 * math.log10(s_num / e_num)))
    log("  clipped samples: cs8 %d, c16 %d" % (w.clipped["cs8"], w.clipped["c16"]))
    if args.snr is not None:
        log("  AWGN: SNR %.1f dB in 10 MHz (noise variance %.3e per sample at %g MS/s)"
            % (args.snr, sigma2, fs / 1e6))
    if f_shift:
        log("  frequency shift: %+.1f Hz (offset %+.1f, CFO %+.1f)" % (f_shift, args.freq_offset, args.cfo))
    for fmt in formats:
        p = args.out + "." + fmt
        log("  wrote %s (%d bytes)" % (p, os.path.getsize(p)))
    if "c16" in formats:
        log("  wrote %s.txt" % args.out)

    if not args.no_json:
        psdus = {}
        for _, psdu in frames:
            psdus.setdefault(psdu.hex(), len(psdus))
        meta = {
            "generator": "its11p_iq.py %s" % __version__,
            "argv": sys.argv[1:] if argv is None else list(argv),
            "input": os.path.abspath(args.pcap),
            "rate_mbps_10mhz": args.rate, "sample_rate": fs, "formats": formats,
            "scale_int8_counts_per_unit": scale8, "cf32_full_scale": 1.0,
            "backoff_db": args.backoff_db, "freq_shift_hz": f_shift, "snr_db": args.snr,
            "total_samples": total, "duration_s": dur, "duty_cycle": on_time / dur, "papr_db": papr,
            "clipped": w.clipped,
            "seed_convention": "seed = scrambler register state x7..x1 (802.11a-1999/802.11-2012); "
                               "scrambler_init = 802.11-2016+ SCRAMBLER_INITIAL_VALUE (first 7 bits, B0 first)",
            "psdus_hex": list(psdus.keys()),
            "bursts": [dict(m, psdu_id=psdus[frames[m["frame"]][1].hex()]) for _, _, m in bursts],
        }
        with open(args.out + ".json", "w") as f:
            json.dump(meta, f, indent=1)
    log("  done in %.1f s" % (time.time() - t0))
    return 0


if __name__ == "__main__":
    sys.exit(main())
