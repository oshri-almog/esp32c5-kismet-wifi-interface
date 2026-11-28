#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""
SELF-CHECK 2 receiver: gr-ieee802-11's wifi_rx (examples/wifi_rx.grc with its hierarchical
wifi_phy_hier.grc), in Python, with a file source in place of the USRP.  802.11p is the 10 MHz case of
that receiver: bandwidth = sample rate = 10e6 (frame_equalizer bw), nothing else changes.  A 20 MS/s
file is low-pass filtered and decimated by 2 first.  The decoded MPDUs go out twice: through gr-foo's
wireshark_connector (link type 127, as wifi_rx does) into OUT.radiotap.pcap, and from a message sink
into OUT.pcap (link type 105, the MPDU as decode_mac hands it over: after its FCS check, without FCS)
with OUT.meta.json (decode_mac's metadata per frame: encoding, SNR, frequency offset).

The file is read by PaddedFileSource, which adds 0.2 s of zeros and a 0.5 s pause before the end of
stream; with GR_FILE_SOURCE=1 GNU Radio's own file_source is used instead (runs A, B, C of the matrix),
whose end of stream can overtake the last MPDU messages on their way to the sinks.  --rx-snr adds the
receiver's own noise floor (gr-ieee802-11's sync falsely triggers in digital silence); --phase picks
the decimation phase of a 20 MS/s file.

    python gr_rx.py IN FORMAT(cf32|cs8|c16) SAMPLE_RATE OUT [--freq 5.9e9] [--rx-snr 50] [--phase 0|1]

Runs inside the conda env with GNU Radio 3.10 + gnuradio-ieee802_11 + gnuradio-foo.
"""
import argparse
import json
import os
import struct
import sys
import threading
import time

import numpy as np
import pmt
from gnuradio import analog, blocks, fft, gr
from gnuradio import filter as grfilter
from gnuradio.fft import window

import foo
import ieee802_11


class PduSink(gr.basic_block):
    def __init__(self):
        gr.basic_block.__init__(self, name="pdu_sink", in_sig=None, out_sig=None)
        self.message_port_register_in(pmt.intern("in"))
        self.set_msg_handler(pmt.intern("in"), self.handle)
        self.pdus = []

    def handle(self, msg):
        meta = pmt.car(msg)
        blob = pmt.cdr(msg)
        if pmt.is_blob(blob):
            data = bytes(pmt.serialize_str(blob))
            # serialize_str of a blob: type byte 0x0a? + length + bytes; take it from the end instead
            n = pmt.blob_length(blob)
            data = data[-n:]
        else:
            data = bytes(pmt.u8vector_elements(blob))
        m = {}
        try:
            d = pmt.to_python(meta)
            for k, v in d.items():
                try:
                    json.dumps(v)
                    m[str(k)] = v
                except TypeError:
                    m[str(k)] = str(v)
        except Exception as e:      # noqa: BLE001
            m["meta_error"] = str(e)
        self.pdus.append((m, data))


class PaddedFileSource(gr.sync_block):
    """The file as complex samples (cf32, or cs8 / c16 scaled by 1/127 and 1/32767, as GNU Radio's
    interleaved_*_to_complex blocks do), then `tail` zero samples, then a 0.5 s pause before the end of
    stream: the graph must not end before decode_mac's last MPDU messages have reached the sinks."""

    def __init__(self, path, fmt, tail):
        gr.sync_block.__init__(self, name="padded_file_source", in_sig=None, out_sig=[np.complex64])
        dt, self.full = {"cf32": (np.complex64, 1.0), "cs8": (np.int8, 127.0), "c16": (np.int16, 32767.0)}[fmt]
        self.mm = np.memmap(path, dtype=dt, mode="r")
        self.iscomplex = fmt == "cf32"
        self.n = len(self.mm) if self.iscomplex else len(self.mm) // 2
        self.pos = 0
        self.tail = tail

    def work(self, input_items, output_items):
        out = output_items[0]
        m = len(out)
        if self.pos < self.n:
            k = min(m, self.n - self.pos)
            if self.iscomplex:
                out[:k] = self.mm[self.pos:self.pos + k]
            else:
                raw = np.asarray(self.mm[2 * self.pos:2 * (self.pos + k)], dtype=np.float32) / self.full
                out[:k] = raw[0::2] + 1j * raw[1::2]
            self.pos += k
            return k
        if self.pos < self.n + self.tail:
            k = min(m, self.n + self.tail - self.pos)
            out[:k] = 0
            self.pos += k
            return k
        time.sleep(0.5)
        return -1


class WifiRx(gr.top_block):
    def __init__(self, path, fmt, fs, out, freq, rx_noise=0.0, phase=0):
        gr.top_block.__init__(self, "wifi_rx_file")
        if os.environ.get("GR_FILE_SOURCE"):
            # the plain GNU Radio file source (the first runs): the graph ends with the file, which can
            # race the last MPDU messages
            if fmt == "cf32":
                src = blocks.file_source(gr.sizeof_gr_complex, path, False)
                head = src
            elif fmt == "cs8":
                src = blocks.file_source(gr.sizeof_char, path, False)
                head = blocks.interleaved_char_to_complex(False, 127.0)
                self.connect(src, head)
            elif fmt == "c16":
                src = blocks.file_source(gr.sizeof_short, path, False)
                head = blocks.interleaved_short_to_complex(False, False, 32767.0)
                self.connect(src, head)
            else:
                raise ValueError(fmt)
            self.n_file = os.path.getsize(path) // {"cf32": 8, "cs8": 1, "c16": 2}[fmt]
        else:
            src = PaddedFileSource(path, fmt, int(0.2 * fs))
            head = src
            self.n_file = src.n
        if rx_noise > 0:
            # a receiver's own noise floor: complex AWGN of variance rx_noise per sample
            noise = analog.noise_source_c(analog.GR_GAUSSIAN, rx_noise ** 0.5, 12345)
            add = blocks.add_cc(1)
            self.connect(head, (add, 0))
            self.connect(noise, (add, 1))
            head = add
            self.noise = noise
        if abs(fs - 20e6) < 1:
            taps = grfilter.firdes.low_pass(1.0, 20e6, 5.0e6, 1.6e6, window.WIN_BLACKMAN_HARRIS)
            dec = grfilter.fir_filter_ccf(2, taps)
            if phase:
                # the other decimation phase: the 10 MS/s samples fall half a sample later
                d1 = blocks.delay(gr.sizeof_gr_complex, 1)
                self.connect(head, d1)
                head = d1
            self.connect(head, dec)
            head = dec
        elif abs(fs - 10e6) > 1:
            raise ValueError("sample rate must be 10e6 or 20e6")
        bw = 10e6
        dbg = bool(int(__import__("os").environ.get("GRDBG", "0")))
        window_size = 48
        sync_length = 320
        # --- wifi_phy_hier.grc, receive half
        delay16 = blocks.delay(gr.sizeof_gr_complex, 16)
        conj = blocks.conjugate_cc()
        mult = blocks.multiply_cc(1)
        mavg_c = blocks.moving_average_cc(window_size, 1, 4000, 1)
        c2mag = blocks.complex_to_mag(1)
        c2magsq = blocks.complex_to_mag_squared(1)
        mavg_f = blocks.moving_average_ff(window_size + 16, 1, 4000, 1)
        div = blocks.divide_ff(1)
        sync_short = ieee802_11.sync_short(0.56, 2, dbg, dbg)
        delay_sl = blocks.delay(gr.sizeof_gr_complex, sync_length)
        sync_long = ieee802_11.sync_long(sync_length, False, False)
        s2v = blocks.stream_to_vector(gr.sizeof_gr_complex, 64)
        fftb = fft.fft_vcc(64, True, window.rectangular(64), True, 1)
        eq = ieee802_11.frame_equalizer(ieee802_11.LS, freq, bw, dbg, dbg)
        dmac = ieee802_11.decode_mac(dbg, dbg)
        self.connect(head, c2magsq, mavg_f, (div, 1))
        self.connect(head, delay16, conj, (mult, 1))
        self.connect(head, (mult, 0))
        self.connect(mult, mavg_c, c2mag, (div, 0))
        self.connect(delay16, (sync_short, 0))
        self.connect(mavg_c, (sync_short, 1))
        self.connect(div, (sync_short, 2))
        self.connect(sync_short, delay_sl, (sync_long, 1))
        self.connect(sync_short, (sync_long, 0))
        self.connect(sync_long, s2v, fftb, eq, dmac)
        # --- wifi_rx.grc: decode_mac -> wireshark_connector (127) -> file sink
        ws = foo.wireshark_connector(foo.WIFI, False)
        fsink = blocks.file_sink(gr.sizeof_char, out + ".radiotap.pcap", False)
        fsink.set_unbuffered(False)
        self.connect(ws, fsink)
        self.msg_connect((dmac, "out"), (ws, "in"))
        self.sink = PduSink()
        self.msg_connect((dmac, "out"), (self.sink, "in"))
        self.src = src
        self.fsink = fsink


def write_pcap105(path, frames):
    with open(path, "wb") as f:
        f.write(struct.pack("<IHHiIII", 0xA1B2C3D4, 2, 4, 0, 0, 65535, 105))
        for i, d in enumerate(frames):
            f.write(struct.pack("<IIII", i, 0, len(d), len(d)))
            f.write(d)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("inp")
    ap.add_argument("fmt", choices=["cf32", "cs8", "c16"])
    ap.add_argument("fs", type=float)
    ap.add_argument("out")
    ap.add_argument("--freq", type=float, default=5.9e9)
    ap.add_argument("--timeout", type=float, default=600)
    ap.add_argument("--phase", type=int, default=0, choices=[0, 1],
                    help="20 MS/s input: which of the two sample phases the decimation by 2 keeps")
    ap.add_argument("--rx-snr", type=float, default=None,
                    help="add a receiver noise floor this many dB under the mean burst power (in 10 MHz)")
    a = ap.parse_args()
    t0 = time.time()
    rx_noise = 0.0
    if a.rx_snr is not None:
        dt = {"cf32": np.complex64, "cs8": np.int8, "c16": np.int16}[a.fmt]
        x = np.fromfile(a.inp, dtype=dt, count=(8 << 20) if a.fmt != "cf32" else (4 << 20))
        if a.fmt != "cf32":
            x = (x[0::2].astype(np.float64) + 1j * x[1::2]) / (127.0 if a.fmt == "cs8" else 32767.0)
        p = np.abs(x) ** 2
        on = p > 1e-3 * p.max()
        p_burst = float(p[on].mean())
        rx_noise = p_burst / 10 ** (a.rx_snr / 10) * (a.fs / 10e6)
        print("gr_rx: receiver noise floor %.1f dB under the burst power (variance %.3e)" % (a.rx_snr, rx_noise))
    tb = WifiRx(a.inp, a.fmt, a.fs, a.out, a.freq, rx_noise, a.phase)
    tb.start()
    done = threading.Event()

    def waiter():
        tb.wait()
        done.set()
    threading.Thread(target=waiter, daemon=True).start()
    import os
    n_items = tb.n_file
    finished = False
    quiet_since = None
    last = -1
    while time.time() - t0 < a.timeout:
        if done.wait(0.5):
            finished = True
            break
        # the message-driven wireshark_connector can keep the graph alive after the file has ended:
        # stop once the whole file is read and no MPDU has come for 3 s
        if tb.src.nitems_written(0) >= n_items:
            n = len(tb.sink.pdus)
            if n != last:
                last, quiet_since = n, time.time()
            elif time.time() - quiet_since > 3.0:
                break
    if not finished:
        tb.stop()
        tb.wait()
    frames = [d for _, d in tb.sink.pdus]
    write_pcap105(a.out + ".pcap", frames)
    with open(a.out + ".meta.json", "w") as f:
        json.dump([m for m, _ in tb.sink.pdus], f, indent=0)
    print("gr_rx: %s (%s, %.0f MS/s): %d MPDUs decoded in %.1f s%s"
          % (a.inp, a.fmt, a.fs / 1e6, len(frames), time.time() - t0,
             "" if finished else " (graph stopped after the file ended)"))


if __name__ == "__main__":
    main()
