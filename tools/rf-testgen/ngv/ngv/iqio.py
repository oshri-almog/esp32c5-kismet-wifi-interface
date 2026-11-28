# SPDX-License-Identifier: MIT
"""
Files and channel impairments for the NGV tools.

IQ formats (the same conventions as the project's 802.11p generator, tools/rf-testgen/its11p/its11p_iq.py):
  .cs8   interleaved int8 I/Q                      hackrf_transfer -t
  .c16   interleaved little-endian int16 I/Q       PortaPack Mayhem Replay, with
  .txt   "center_frequency=<Hz>\nsample_rate=<Hz>\n" (Mayhem's capture metadata)
  .cf32  interleaved float32 I/Q                   GNU Radio gr_complex
The c16 level is the cs8 level x 256 (Mayhem converts C8 <-> C16 by 256), cf32 is the cs8 level / 127.

pcap: link type 127 (radiotap + 802.11).  Nothing in this module transmits anything.

Original code (MIT).
"""

import struct

import numpy as np

# ----------------------------------------------------------------------------------------------------
# Resampling
# ----------------------------------------------------------------------------------------------------


def halfband_taps(half_len=47, beta=8.0):
    """Kaiser-windowed half-band low-pass, gain 2: h[0] = 1, the other even taps 0 (the input samples
    pass unchanged).  For 2x interpolation of a 10 MHz channel (+-4.4 MHz occupied) 10 -> 20 MS/s."""
    n = np.arange(-half_len, half_len + 1)
    h = np.sinc(n / 2.0) * np.kaiser(2 * half_len + 1, beta)
    h[(n % 2 == 0) & (n != 0)] = 0.0
    return h


HB = halfband_taps()
HB_DELAY = (len(HB) - 1) // 2


def interp2(x):
    """10 -> 20 MS/s.  Output sample 2i + HB_DELAY is input sample i."""
    z = np.zeros(2 * len(x), np.complex128)
    z[0::2] = x
    return np.convolve(z, HB)


def decim2(y):
    """20 -> 10 MS/s with the same half-band (gain 1): output sample i is input sample 2i."""
    h = HB / 2.0
    f = np.convolve(np.asarray(y, np.complex128), h)[HB_DELAY:HB_DELAY + len(y)]
    return f[0::2]


def lowpass50_taps(half_len=120, beta=8.0):
    """Kaiser-windowed low-pass at 50 MS/s (the common rate of 10 and 12.5 MS/s), cut-off 5 MHz, gain 5,
    for 5/4 resampling of a 10 MHz channel (+-4.4 MHz occupied): the first image of 10 MS/s starts at
    5.6 MHz and must go before the decimation to 12.5 MS/s folds it into the band.  half_len 120 is a
    multiple of 4 and 5, so the delay is a whole number of samples at both rates.  The same filter as
    tools/rf-testgen/its11p/its11p_iq.py's LP50_TAPS."""
    n = np.arange(-half_len, half_len + 1)
    h = 0.2 * np.sinc(n * 0.2) * np.kaiser(2 * half_len + 1, beta)
    return h * (5.0 / np.sum(h))


LP50 = lowpass50_taps()
LP50_HALF = (len(LP50) - 1) // 2
R125_DELAY = LP50_HALF // 4          # 30: output sample R125_DELAY of interp_12p5 is input sample 0


def resample_poly(x, up, down, h):
    """Upsample by `up`, filter with h (odd length, centred), decimate by `down`, polyphase; the full
    convolution, so input sample 0 is at output index ((len(h) - 1) / 2) / down."""
    x = np.asarray(x, np.complex128)
    nfull = up * len(x) + len(h) - 1
    full = np.zeros(nfull + up, np.complex128)
    for p in range(up):
        c = np.convolve(x, h[p::up])
        full[p:p + up * len(c):up] = c
    return full[:nfull][::down]


def interp_12p5(x):
    """10 -> 12.5 MS/s (5/4).  Output sample R125_DELAY is input sample 0."""
    return resample_poly(x, 5, 4, LP50)


def decim_12p5(y):
    """12.5 -> 10 MS/s with the same low-pass (gain 1): output sample k is at the time of input sample
    1.25 k (input sample 0 -> output 0)."""
    f = resample_poly(y, 4, 5, LP50 * 0.8)
    return f[LP50_HALF // 5:LP50_HALF // 5 + int(len(y) * 0.8)]


# ----------------------------------------------------------------------------------------------------
# Impairments
# ----------------------------------------------------------------------------------------------------


def add_awgn(x, snr_db, rng, signal_power=None, bw_fraction=1.0):
    """Complex AWGN: noise power = signal_power / SNR (per sample, over the whole sampled band) times
    1/bw_fraction (to state SNR in the occupied band)."""
    x = np.asarray(x, np.complex128)
    p = float(np.mean(np.abs(x) ** 2)) if signal_power is None else signal_power
    n0 = p / 10 ** (snr_db / 10) / bw_fraction
    return x + np.sqrt(n0 / 2) * (rng.standard_normal(len(x)) + 1j * rng.standard_normal(len(x)))


def add_cfo(x, hz, fs, phase0=0.0):
    n = np.arange(len(x))
    return np.asarray(x) * np.exp(1j * (2 * np.pi * hz * n / fs + phase0))


# A simple V2V tapped-delay line: four taps within the 1.6 us guard interval, in the spirit of the
# vehicle-to-vehicle "highway NLOS" profiles (0/-2/-5/-7 dB at 0/200/433/700 ns), delays here on a
# 100 ns grid; the first tap static (LOS/strongest), the others Rayleigh with a Jakes-like Doppler.
V2V_TAPS = [(0e-9, 0.0), (200e-9, -2.0), (400e-9, -5.0), (700e-9, -7.0)]


def tdl(x, fs, rng, taps=V2V_TAPS, doppler_hz=0.0, n_sines=16):
    """Apply a tapped-delay-line channel (delays rounded to the sample grid), normalised to unit
    average power gain."""
    x = np.asarray(x, np.complex128)
    pw = np.array([10 ** (p / 10) for _, p in taps])
    pw = pw / pw.sum()
    t = np.arange(len(x)) / fs
    y = np.zeros(len(x), np.complex128)
    gains = []
    for i, ((d, _), p) in enumerate(zip(taps, pw)):
        dly = int(round(d * fs))
        if i == 0 or doppler_hz == 0:
            g = np.sqrt(p) * np.exp(2j * np.pi * rng.random()) * np.ones(len(x))
        else:
            th = 2 * np.pi * rng.random(n_sines)
            ph = 2 * np.pi * rng.random(n_sines)
            g = np.sqrt(p / n_sines) * np.sum(
                np.exp(1j * (2 * np.pi * doppler_hz * np.cos(th)[:, None] * t[None, :] + ph[:, None])),
                axis=0)
        gains.append(g)
        y[dly:] += g[dly:] * x[:len(x) - dly]
    return y


# ----------------------------------------------------------------------------------------------------
# IQ writers
# ----------------------------------------------------------------------------------------------------


class IqWriter:
    """Write the same complex baseband to .cs8 / .c16 / .cf32 at once, scaled by scale8 (float ->
    int8 counts)."""

    def __init__(self, base, formats, scale8):
        self.scale8 = scale8
        self.files = {f: open(base + "." + f, "wb") for f in formats}
        self.clipped = {"cs8": 0, "c16": 0}
        self.count = 0

    def write(self, x):
        x = np.asarray(x, np.complex128)
        iq = np.empty(2 * len(x))
        iq[0::2] = x.real
        iq[1::2] = x.imag
        if "cs8" in self.files:
            v = np.rint(iq * self.scale8)
            self.clipped["cs8"] += int(np.count_nonzero(np.abs(v) > 127))
            self.files["cs8"].write(np.clip(v, -127, 127).astype(np.int8).tobytes())
        if "c16" in self.files:
            v = np.rint(iq * self.scale8 * 256.0)
            self.clipped["c16"] += int(np.count_nonzero(np.abs(v) > 32767))
            self.files["c16"].write(np.clip(v, -32767, 32767).astype("<i2").tobytes())
        if "cf32" in self.files:
            self.files["cf32"].write((iq * (self.scale8 / 127.0)).astype("<f4").tobytes())
        self.count += len(x)

    def zeros(self, n, chunk=1 << 20):
        z = np.zeros(min(max(n, 0), chunk), np.complex128)
        while n > 0:
            m = min(n, chunk)
            self.write(z[:m])
            n -= m

    def close(self):
        for f in self.files.values():
            f.close()


def write_mayhem_txt(path, center_hz, fs):
    with open(path, "w", newline="\n") as f:
        f.write("center_frequency=%d\nsample_rate=%d\n" % (int(round(center_hz)), int(round(fs))))


def read_iq(path, fmt):
    if fmt == "cf32":
        a = np.fromfile(path, "<f4")
        return a[0::2] + 1j * a[1::2]
    if fmt == "cs8":
        a = np.fromfile(path, np.int8).astype(np.float64)
        return (a[0::2] + 1j * a[1::2]) / 127.0
    if fmt == "c16":
        a = np.fromfile(path, "<i2").astype(np.float64)
        return (a[0::2] + 1j * a[1::2]) / (127.0 * 256.0)
    raise ValueError(fmt)


# ----------------------------------------------------------------------------------------------------
# pcap (link type 127, radiotap)
# ----------------------------------------------------------------------------------------------------

RT_FLAG_FCS = 0x10           # frame includes FCS
RT_FLAG_BADFCS = 0x40        # frame failed FCS check
CH_OFDM, CH_5GHZ, CH_HALF = 0x0040, 0x0100, 0x4000


def radiotap(freq_mhz, rate_mbps=None, flags=RT_FLAG_FCS, signal_dbm=-60, noise_dbm=-95,
             half_rate=True):
    """Radiotap with Flags, Rate (500 kb/s units), Channel (freq, OFDM | 5 GHz | half rate for the
    10 MHz channels), dBm antenna signal and noise."""
    present = (1 << 1) | (1 << 3) | (1 << 5) | (1 << 6)
    if rate_mbps is not None:
        present |= 1 << 2
    body = struct.pack("<B", flags)
    body += struct.pack("<B", int(round(rate_mbps * 2))) if rate_mbps is not None else b"\x00"
    chf = CH_OFDM | CH_5GHZ | (CH_HALF if half_rate else 0)
    body += struct.pack("<HHbb", int(freq_mhz), chf, int(signal_dbm), int(noise_dbm))
    hdr = struct.pack("<BBHI", 0, 0, 8 + len(body), present)
    return hdr + body


def write_pcap(path, records, linktype=127):
    """records: iterable of (timestamp_s, bytes)."""
    with open(path, "wb") as f:
        f.write(struct.pack("<IHHiIII", 0xA1B2C3D4, 2, 4, 0, 0, 262144, linktype))
        for ts, data in records:
            sec = int(ts)
            usec = int(round((ts - sec) * 1e6))
            if usec >= 1000000:
                sec, usec = sec + 1, usec - 1000000
            f.write(struct.pack("<IIII", sec, usec, len(data), len(data)))
            f.write(data)


def read_pcap(path):
    with open(path, "rb") as f:
        d = f.read()
    magic, _, _, _, _, _, lt = struct.unpack_from("<IHHiIII", d, 0)
    assert magic == 0xA1B2C3D4
    off = 24
    out = []
    while off + 16 <= len(d):
        sec, usec, incl, _orig = struct.unpack_from("<IIII", d, off)
        off += 16
        out.append((sec + usec / 1e6, d[off:off + incl]))
        off += incl
    return lt, out
