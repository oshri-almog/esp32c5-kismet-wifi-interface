#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""
gr_decode.py - the reviewer's own decode of a delivered IQ file with gr-ieee802-11 (bastibl), written
from the receive half of the installed wifi_phy_hier.grc (sync_short / sync_long / FFT /
frame_equalizer / decode_mac with the same block parameters), with its own front end:

  numpy source: the file (cs8, c16 or cf32) in 1 M-sample chunks -> complex64, an optional carrier
  frequency offset (a HackRF crystal error), complex AWGN at a given SNR in the 10 MHz channel, and
  0.5 s of trailing noise so the receiver drains;  GNU Radio: 2:1 FIR decimation to 10 MS/s (its own
  Kaiser low-pass, not the generator's filter), then the wifi_phy_hier receive chain.

Every PDU that decode_mac emits (it has passed decode_mac's CRC-32 check) is compared byte for byte
with the MPDUs of the input pcap.  Run in the hwtest-conda environment:

    python gr_decode.py FILE FMT PCAP --snr 50 [--cfo-hz 0] [--sig-rms 18.1] [--label x] [--out log.json]
"""
import argparse
import json
import struct
import sys
import threading
import time
import zlib

import numpy as np
import pmt
from gnuradio import blocks, fft, filter as grfilter, gr
from gnuradio.fft import window

import ieee802_11


class FileNoiseSource(gr.sync_block):
    def __init__(self, path, fmt, fs, snr_db, cfo_hz, sig_rms, tail_s=0.5, seed=1):
        gr.sync_block.__init__(self, "file_noise_src", [], [np.complex64])
        dt = {"cs8": np.int8, "c16": "<i2", "cf32": "<f4"}[fmt]
        self.raw = np.memmap(path, dtype=dt, mode="r")
        self.scale = {"cs8": 1.0, "c16": 1 / 256.0, "cf32": 127.0}[fmt]   # all to cs8 counts
        self.n = len(self.raw) // 2
        self.pos = 0
        self.tail = int(tail_s * fs)
        self.fs = fs
        self.cfo = cfo_hz
        # noise in the 10 MHz channel = P_sig / SNR; white over fs, so its variance over fs is 2x
        p_sig = sig_rms ** 2
        self.sigma = np.sqrt(p_sig / 10 ** (snr_db / 10) * (fs / 10e6) / 2)
        self.rng = np.random.default_rng(seed)
        self.done_at = None

    def work(self, input_items, output_items):
        out = output_items[0]
        m = len(out)
        if self.pos >= self.n + self.tail:
            self.done_at = time.time()
            return -1
        k = min(m, self.n + self.tail - self.pos)
        x = np.zeros(k, np.complex128)
        a = min(k, max(0, self.n - self.pos))
        if a > 0:
            r = np.asarray(self.raw[2 * self.pos:2 * (self.pos + a)], np.float64) * self.scale
            x[:a] = r[0::2] + 1j * r[1::2]
        if self.cfo:
            idx = np.arange(self.pos, self.pos + k)
            x *= np.exp(2j * np.pi * self.cfo * idx / self.fs)
        x += self.sigma * (self.rng.standard_normal(k) + 1j * self.rng.standard_normal(k))
        out[:k] = x.astype(np.complex64)
        self.pos += k
        return k


class PduSink(gr.basic_block):
    def __init__(self):
        gr.basic_block.__init__(self, "pdu_sink", None, None)
        self.message_port_register_in(pmt.intern("in"))
        self.set_msg_handler(pmt.intern("in"), self.handle)
        self.pdus = []
        self.lock = threading.Lock()

    def handle(self, msg):
        b = bytes(pmt.u8vector_elements(pmt.cdr(msg)))
        with self.lock:
            self.pdus.append(b)


def pcap_mpdus(path):
    d = open(path, "rb").read()
    lt = struct.unpack_from("<I", d, 20)[0]
    off, out = 24, []
    while off + 16 <= len(d):
        incl = struct.unpack_from("<I", d, off + 8)[0]
        rec = d[off + 16:off + 16 + incl]
        off += 16 + incl
        if lt == 127:
            rlen = struct.unpack_from("<H", rec, 2)[0]
            rec = rec[rlen:]
        out.append(rec)
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("file")
    ap.add_argument("fmt", choices=["cs8", "c16", "cf32"])
    ap.add_argument("pcap")
    ap.add_argument("--fs", type=float, default=20e6)
    ap.add_argument("--snr", type=float, default=50.0)
    ap.add_argument("--cfo-hz", type=float, default=0.0)
    ap.add_argument("--sig-rms", type=float, default=18.0, help="burst RMS in cs8 counts (complex)")
    ap.add_argument("--label", default="")
    ap.add_argument("--out", default=None)
    a = ap.parse_args()

    tb = gr.top_block()
    src = FileNoiseSource(a.file, a.fmt, a.fs, a.snr, a.cfo_hz, a.sig_rms)
    head = src
    if a.fs == 20e6:
        taps = grfilter.firdes.low_pass(1.0, 20e6, 4.7e6, 1.0e6, window.WIN_KAISER, 8.0)
        dec = grfilter.fir_filter_ccf(2, taps)
        tb.connect(src, dec)
        head = dec
    window_size, sync_length = 48, 320
    mag2 = blocks.complex_to_mag_squared(1)
    ma_p = blocks.moving_average_ff(window_size + 16, 1, 4000, 1)
    d16 = blocks.delay(gr.sizeof_gr_complex, 16)
    conj = blocks.conjugate_cc()
    mult = blocks.multiply_vcc(1)
    ma_c = blocks.moving_average_cc(window_size, 1, 4000, 1)
    mag = blocks.complex_to_mag(1)
    div = blocks.divide_ff(1)
    ss = ieee802_11.sync_short(0.56, 2, False, False)
    dl = blocks.delay(gr.sizeof_gr_complex, sync_length)
    sl = ieee802_11.sync_long(sync_length, False, False)
    s2v = blocks.stream_to_vector(gr.sizeof_gr_complex, 64)
    ff = fft.fft_vcc(64, True, window.rectangular(64), True, 1)
    eq = ieee802_11.frame_equalizer(ieee802_11.LS, 5.9e9, 10e6, False, False)
    dm = ieee802_11.decode_mac(False, False)
    sink = PduSink()
    tb.connect(head, mag2, ma_p, (div, 1))
    tb.connect(head, d16, conj, (mult, 1))
    tb.connect(head, (mult, 0))
    tb.connect(mult, ma_c, mag, (div, 0))
    tb.connect(d16, (ss, 0))
    tb.connect(ma_c, (ss, 1))
    tb.connect(div, (ss, 2))
    tb.connect(ss, dl, (sl, 1))
    tb.connect(ss, (sl, 0))
    tb.connect(sl, s2v, ff, eq, dm)
    tb.msg_connect(dm, "out", sink, "in")
    t0 = time.time()
    tb.start()
    # wait for the source to finish, then for the PDU count to settle
    while src.done_at is None:
        time.sleep(0.5)
    last, stable = -1, 0
    while stable < 6:
        time.sleep(0.5)
        n = len(sink.pdus)
        stable = stable + 1 if n == last else 0
        last = n
    tb.stop()
    tb.wait()
    el = time.time() - t0

    exp = pcap_mpdus(a.pcap)
    exp_fcs = [m + struct.pack("<I", zlib.crc32(m) & 0xFFFFFFFF) for m in exp]
    want = {m: i for i, m in enumerate(exp)}
    want_fcs = {m: i for i, m in enumerate(exp_fcs)}
    got = set()
    form = {"without FCS": 0, "with FCS": 0}
    wrong = 0
    dup = 0
    for p in sink.pdus:
        if p in want:
            i = want[p]
            form["without FCS"] += 1
        elif p in want_fcs:
            i = want_fcs[p]
            form["with FCS"] += 1
        else:
            wrong += 1
            continue
        if i in got:
            dup += 1
        got.add(i)
    missing = sorted(set(range(len(exp))) - got)
    res = {"file": a.file, "fmt": a.fmt, "label": a.label, "snr_db": a.snr, "cfo_hz": a.cfo_hz,
           "expected": len(exp), "pdus_out": len(sink.pdus), "matched_unique": len(got), "byte_exact_forms": form,
           "not_in_input": wrong, "duplicates": dup, "missing": len(missing), "missing_idx_first": missing[:40], "missing_idx": missing,
           "elapsed_s": round(el, 1)}
    print("RESULT %s" % json.dumps(res))
    if a.out:
        with open(a.out, "a") as f:
            f.write(json.dumps(res) + "\n")


if __name__ == "__main__":
    main()
