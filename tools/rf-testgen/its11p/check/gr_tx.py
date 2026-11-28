#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""
SELF-CHECK 2, second half: gr-ieee802-11's own transmitter (the transmit half of wifi_phy_hier.grc:
mapper -> SIGNAL header generator / chunks_to_symbols -> tagged_stream_mux -> ofdm_carrier_allocator with
its STF/LTF sync words and 127 pilot sets -> 64-point IFFT scaled 1/sqrt(52) -> cyclic prefixer, CP 16,
rolloff 2) fed the PSDUs (MPDU + FCS) of a pcap, written back to back into a cf32 file.  The mapper's
scrambler seed starts at 1 and goes up by one per frame (lib/mapper_impl.cc), which its11p_iq.py
reproduces with --seed cycle.

    python gr_tx.py IN.pcap RATE_MBPS_10MHZ OUT.cf32 SYNC_WORDS.txt PILOT_SYMBOLS.txt
"""
import ast
import os
import struct
import sys
import time
import zlib

import pmt
from gnuradio import blocks, digital, fft, gr

import ieee802_11

ENC = {3.0: ieee802_11.BPSK_1_2, 4.5: ieee802_11.BPSK_3_4, 6.0: ieee802_11.QPSK_1_2,
       9.0: ieee802_11.QPSK_3_4, 12.0: ieee802_11.QAM16_1_2, 18.0: ieee802_11.QAM16_3_4,
       24.0: ieee802_11.QAM64_2_3, 27.0: ieee802_11.QAM64_3_4}
NDBPS = {3.0: 24, 4.5: 36, 6.0: 48, 9.0: 72, 12.0: 96, 18.0: 144, 24.0: 192, 27.0: 216}


def read_psdus(path):
    data = open(path, "rb").read()
    lt = struct.unpack_from("<I", data, 20)[0]
    off = 24
    out = []
    while off + 16 <= len(data):
        _, _, incl, _ = struct.unpack_from("<IIII", data, off)
        off += 16
        rec = data[off:off + incl]
        off += incl
        if lt == 127:
            rlen = struct.unpack_from("<H", rec, 2)[0]
            present = struct.unpack_from("<I", rec, 4)[0]
            o = 8
            flags = 0
            if present & 1:
                o = (o + 7) & ~7
                o += 8
            if present & 2:
                flags = rec[o]
            frame = rec[rlen:]
            if not flags & 0x10:
                frame += struct.pack("<I", zlib.crc32(frame) & 0xFFFFFFFF)
        else:
            frame = rec + struct.pack("<I", zlib.crc32(rec) & 0xFFFFFFFF)
        out.append(frame)
    return out


class WifiTx(gr.top_block):
    def __init__(self, enc, out, sync_words, pilot_symbols):
        gr.top_block.__init__(self, "wifi_tx_file")
        self.mapper = ieee802_11.mapper(enc, False)
        fmt = ieee802_11.signal_field()
        hdr = digital.packet_headergenerator_bb(fmt.formatter(), "packet_len")
        c2s_h = digital.chunks_to_symbols_bc([-1, 1], 1)
        c2s_d = ieee802_11.chunks_to_symbols()
        mux = blocks.tagged_stream_mux(gr.sizeof_gr_complex, "packet_len", 1)
        occupied = (list(range(-26, -21)) + list(range(-20, -7)) + list(range(-6, 0)) +
                    list(range(1, 7)) + list(range(8, 21)) + list(range(22, 27)),)
        alloc = digital.ofdm_carrier_allocator_cvc(64, occupied, ((-21, -7, 7, 21),), pilot_symbols,
                                                   sync_words, "packet_len", True)
        ifft = fft.fft_vcc(64, False, tuple([1 / 52 ** .5] * 64), True, 1)
        cp = digital.ofdm_cyclic_prefixer(64, 64 + 16, 2, "packet_len")
        self.sink = blocks.file_sink(gr.sizeof_gr_complex, out, False)
        self.sink.set_unbuffered(True)
        # tagged-stream blocks need room for a whole packet on their output, as wifi_phy_hier.grc
        # sets with its minoutbuf values; these hold the longest PPDU here (1528 octets at 3 Mb/s:
        # 511 data symbols + SIGNAL + 4 training symbols; a block writes at most half its buffer)
        for blk, n in ((self.mapper, 65536), (c2s_h, 4096), (c2s_d, 65536), (mux, 65536),
                       (alloc, 2048), (ifft, 2048), (cp, 131072)):
            blk.set_min_output_buffer(n)
        self.connect(self.mapper, hdr, c2s_h, (mux, 0))
        self.connect(self.mapper, c2s_d, (mux, 1))
        self.connect(mux, alloc, ifft, cp, self.sink)


def main():
    inp, rate, out, swf, psf = sys.argv[1], float(sys.argv[2]), sys.argv[3], sys.argv[4], sys.argv[5]
    sync_words = ast.literal_eval(open(swf).read().split(":", 1)[1].strip())   # data, not code
    pilot_symbols = ast.literal_eval(open(psf).read().split(":", 1)[1].strip())
    psdus = read_psdus(inp)
    tb = WifiTx(ENC[rate], out, sync_words, pilot_symbols)
    tb.start()
    # one PDU at a time, after start: the mapper is a message-driven source whose general_work only
    # runs again when a message arrives, so PDUs queued before start would leave all but one waiting
    expect = 0
    for p in psdus:
        nsym = -(-(16 + 8 * len(p) + 6) // NDBPS[rate])
        expect += (5 + nsym) * 80 + 1
        tb.mapper.to_basic_block()._post(pmt.intern("in"),
                                         pmt.cons(pmt.make_dict(), pmt.init_u8vector(len(p), list(p))))
        t0 = time.time()
        while time.time() - t0 < 30:
            time.sleep(0.05)
            if os.path.exists(out) and os.path.getsize(out) >= expect * 8:
                break
    time.sleep(0.3)
    tb.stop()
    tb.wait()
    n = os.path.getsize(out) // 8
    print("gr_tx: %d PSDUs at %g Mb/s -> %s: %d samples (expected %d)" % (len(psdus), rate, out, n, expect))


if __name__ == "__main__":
    main()
