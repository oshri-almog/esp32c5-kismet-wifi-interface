#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""
Runs gr-ieee802-11 (GNU Radio, GPL-3, used only as an external program: nothing is copied from it)
as an independent 802.11p receiver over a 10 MS/s cf32 file, with decode_mac's debug output on, so
that every decoded PSDU is printed *before* its FCS check (decode_mac prints the descrambled PSDU in
debug mode, then drops frames whose CRC-32 fails).  Writes the PSDUs as JSON.

    python gr_oracle_rx.py IN.cf32 OUT.json        (inside the GNU Radio conda environment)

The flowgraph is the receive chain of gr-ieee802-11's wifi_rx example (short-sync autocorrelation,
sync_long, 64-point FFT, LS frame equaliser, decode_mac) at bandwidth = 10 MHz.
"""
import json
import os
import re
import subprocess
import sys


def run_graph(path):
    from gnuradio import blocks, fft, gr
    from gnuradio.fft import window
    import ieee802_11

    dbg = os.environ.get("GR_EQ_DEBUG") == "1"
    tb = gr.top_block()
    src = blocks.file_source(gr.sizeof_gr_complex, path, False)
    lag, win, sync_len = 16, 48, 320
    d16 = blocks.delay(gr.sizeof_gr_complex, lag)
    conj = blocks.conjugate_cc()
    mul = blocks.multiply_cc(1)
    mavg = blocks.moving_average_cc(win, 1, 4000, 1)
    mag = blocks.complex_to_mag(1)
    msq = blocks.complex_to_mag_squared(1)
    mavgf = blocks.moving_average_ff(win + lag, 1, 4000, 1)
    div = blocks.divide_ff(1)
    # min_plateau: samples the autocorrelation must stay over the threshold to start a frame.  The
    # example's 2 lets an NGV-STF (8 us of the L-STF tones) restart the receiver mid-PPDU;
    # GR_MIN_PLATEAU=40 (the L-STF gives ~96, the NGV-STF ~16) keeps it on the L-STF only.
    ss = ieee802_11.sync_short(0.56, int(os.environ.get("GR_MIN_PLATEAU", "2")), dbg, dbg)
    dsl = blocks.delay(gr.sizeof_gr_complex, sync_len)
    sl = ieee802_11.sync_long(sync_len, False, False)
    s2v = blocks.stream_to_vector(gr.sizeof_gr_complex, 64)
    ff = fft.fft_vcc(64, True, window.rectangular(64), True, 1)
    eq = ieee802_11.frame_equalizer(ieee802_11.LS, 5.9e9, 10e6, dbg, dbg)
    dm = ieee802_11.decode_mac(False, True)
    tb.connect(src, msq, mavgf, (div, 1))
    tb.connect(src, d16, conj, (mul, 1))
    tb.connect(src, (mul, 0))
    tb.connect(mul, mavg, mag, (div, 0))
    tb.connect(d16, (ss, 0))
    tb.connect(mavg, (ss, 1))
    tb.connect(div, (ss, 2))
    tb.connect(ss, dsl, (sl, 1))
    tb.connect(ss, (sl, 0))
    tb.connect(sl, s2v, ff, eq, dm)
    tb.run()


def parse(text):
    """decode_mac debug: 'psdu size<N>' then N hex octets (16 per line), then a character line."""
    out = []
    lines = text.splitlines()
    i = 0
    while i < len(lines):
        m = re.match(r"psdu size\s*(\d+)", lines[i].strip())
        if m:
            n = int(m.group(1))
            octets = []
            j = i + 1
            while j < len(lines) and len(octets) < n:
                toks = lines[j].split()
                if toks and all(re.fullmatch(r"[0-9a-f]{2}", t) for t in toks):
                    octets += toks
                    j += 1
                else:
                    break
            out.append({"psdu_size": n, "psdu": "".join(octets[:n]),
                        "dropped_bad_fcs": False})
            i = j
            continue
        if "checksum wrong" in lines[i] and out:
            out[-1]["dropped_bad_fcs"] = True
        i += 1
    return out


def main():
    if len(sys.argv) == 4 and sys.argv[1] == "--graph":
        run_graph(sys.argv[2])
        return
    inp, outp = sys.argv[1], sys.argv[2]
    p = subprocess.run([sys.executable, os.path.abspath(__file__), "--graph", inp, "x"],
                       capture_output=True, text=True, timeout=1800)
    if os.environ.get("GR_EQ_DEBUG") == "1":
        with open(outp + ".log", "w") as f:
            f.write(p.stdout + "\n---stderr---\n" + p.stderr)
    frames = parse(p.stdout)
    with open(outp, "w") as f:
        json.dump({"frames": frames, "returncode": p.returncode,
                   "stderr_tail": p.stderr[-2000:]}, f, indent=1)
    print("gr_oracle_rx: %d PSDUs printed by decode_mac (%d dropped for FCS)"
          % (len(frames), sum(fr["dropped_bad_fcs"] for fr in frames)))


if __name__ == "__main__":
    main()
