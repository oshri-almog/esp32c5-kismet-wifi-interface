#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""
SELF-CHECK 1: its11p_iq.py against the IEEE 802.11 worked OFDM example (the 100-octet "Joy, bright
spark of divinity" PSDU at 36 Mb/s, 20 MHz numerology): IEEE 802.11a-1999 Annex G, which is IEEE
802.11-2020 Annex I.1 (and 802.11-2007 Annex G / 2012-2016 Annex L / I).

Public copies of the tables used:
  A. liquid-wlan (Joseph Gaeddert, GPL), annex-g-data/G*.c: the final 802.11a-1999 Annex G tables
     G.1-G.24 except G.10, G.15, G.19, G.20, G.23, typed in for its autotests,
     https://github.com/pk-mds/liquid-wlan/tree/5b7e214b2528aa159ecae00da1866d8dc774b257/annex-g-data
  B. IEEE 802.11-99/107 "Annex E proposed text" (Kaitz, Chayat, April 1999), the draft this annex
     was made from, all 24 tables,
     https://www.ieee802.org/11/Documents/DocumentArchives/1999_docs/91077a-Annex-E-proposed-text.doc
     Its short training sequence (Tables 2-4) and SIGNAL bit order (Table 7: LENGTH before RATE) are
     those of an earlier 802.11a draft, so those tables are checked by feeding the draft's own inputs
     through our processing chain; everything else is compared as is.
  C. gr-ieee802-11 (bastibl) wifi_phy_hier.grc, commit ad0598e: its 127 pilot symbol sets and its
     STF / LTF sync words, an independent typing of eq. 17-6, 17-8 and 17-25.

Usage: python3 annex_check.py LIQUID_DIR DRAFT_TABLES_JSON GR_DIR
"""

import ast
import json
import os
import re
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, ".."))
import its11p_iq as g  # noqa: E402

RESULTS = []


def report(name, ok, detail):
    RESULTS.append((name, ok, detail))
    print("%-4s %-62s %s" % ("OK" if ok else "FAIL", name, detail))


# ---------------------------------------------------------------- liquid-wlan .c tables
def liquid_bytes(path):
    t = open(path).read()
    body = t[t.index("{") + 1:t.rindex("}")]
    return bytes(int(x, 16) for x in re.findall(r"0x([0-9a-fA-F]{2})", body))


def liquid_bits(path, nbits):
    b = liquid_bytes(path)
    return np.unpackbits(np.frombuffer(b, np.uint8))[:nbits]       # MSB first: bit 0 = MSB of byte 0


def liquid_complex(path):
    t = open(path).read()
    body = t[t.index("{") + 1:t.rindex("}")]
    vals = re.findall(r"([-+]?\d*\.\d+)\s*\+\s*([-+]?\s*\d*\.\d+)\s*\*_Complex_I", body)
    return np.array([float(a) + 1j * float(b.replace(" ", "")) for a, b in vals])


def cmp_complex(name, ours, ref, tol=0.0016):
    ours = np.asarray(ours)
    ref = np.asarray(ref)
    if len(ours) != len(ref):
        report(name, False, "length %d vs %d" % (len(ours), len(ref)))
        return
    keep = ~np.isnan(ref)
    if not np.all(keep):
        name += " [%d unreadable cell skipped]" % int(np.sum(~keep))
        ours, ref = ours[keep], ref[keep]
    scale = np.vdot(ours, ref) / np.vdot(ours, ours)               # least-squares scale ref ~ scale*ours
    err = np.max(np.abs(np.round(ours.real, 3) - ref.real) + 0j)
    erri = np.max(np.abs(np.round(ours.imag, 3) - ref.imag))
    maxerr = max(np.max(np.abs(ours.real - ref.real)), np.max(np.abs(ours.imag - ref.imag)))
    exact3 = int(np.sum((np.abs(np.round(ours.real, 3) - ref.real) < 1.5e-3) &
                        (np.abs(np.round(ours.imag, 3) - ref.imag) < 1.5e-3)))
    ok = maxerr <= tol
    report(name, ok, "%d values, LS scale %.5f%+.5fj, max |err| %.4f (table precision 0.001); "
           "%d/%d equal at 3 decimals (+-1 in the last)" % (len(ref), scale.real, scale.imag, maxerr,
                                                              exact3, len(ref)))
    del err, erri


def cmp_bits(name, ours, ref):
    ours = np.asarray(ours, np.uint8)
    ref = np.asarray(ref, np.uint8)
    if len(ours) != len(ref):
        report(name, False, "length %d vs %d" % (len(ours), len(ref)))
        return
    diff = int(np.sum(ours != ref))
    report(name, diff == 0, "%d bits, %d differ" % (len(ref), diff))


def bins_from_dc_first(v):
    return np.asarray(v)          # liquid lists the 64 IFFT inputs with DC first: the same as our bins


# ---------------------------------------------------------------- draft (802.11-99/107) tables
def draft_pairs(cells, header=True):
    """(index, value) pairs of a draft bit table, skipping the non-numeric header cells."""
    nums = []
    for c in cells:
        c = c.strip()
        if re.fullmatch(r"-?\d+", c):
            nums.append(int(c))
    out = {}
    for i in range(0, len(nums) - 1, 2):
        out[nums[i]] = nums[i + 1]
    return out


def draft_complex(cells):
    """(index, re, im) triples of a draft complex table -> {index: value}; bad cells are reported."""
    toks = [c.strip() for c in cells if c.strip() not in ("###", "Re", "Im", "##")]
    out = {}
    bad = 0
    i = 0
    while i + 2 < len(toks):
        try:
            k = int(toks[i])
            out[k] = float(toks[i + 1]) + 1j * float(toks[i + 2])
            i += 3
        except ValueError:
            bad += 1
            i += 1
    return out, bad


LAYOUTS = {
    2: [s + r for r in range(16) for s in (-32, -16, 0, 16)],
    5: [s + r for r in range(16) for s in (-32, -16, 0, 16)],
    10: [s + r for r in range(16) for s in (-32, -16, 0, 16)],
    11: [s + r for r in range(16) for s in (-32, -16, 0, 16)],
    22: [s + r for r in range(16) for s in (-32, -16, 0, 16)],
    3: [s + r for r in range(16) for s in (0, 16, 32, 48)],
    4: [s + r for r in range(40) for s in (0, 40, 80, 120)] + [160],
    6: [s + r for r in range(40) for s in (0, 40, 80, 120)] + [160],
    12: [s + r for r in range(20) for s in (0, 20, 40, 60)] + [80],
    24: [160 * p + s + r for p in range(5) for r in range(40) for s in (0, 40, 80, 120)] +
        [s + r for r in range(20) for s in (800, 820, 840, 860)] + [880],
}
LABEL_TYPOS = []


def dtab(D, n):
    """A draft complex table by its position in the 4-column layout -> array in index order (k = -32..31
    for spectra, 0..N-1 for time samples).  A cell that is not a number ('.') becomes NaN and is left
    out of the comparison; labels that disagree with the layout (typos) are noted."""
    body = D[n]["cells"][12:]
    trip = [body[i:i + 3] for i in range(0, len(body), 3)]
    order = LAYOUTS[n]
    assert len(trip) == len(order), (n, len(trip), len(order))
    lo = min(order)
    out = np.full(len(order), np.nan, complex)
    labels = [lab.strip() for lab, _, _ in trip]
    if sorted(labels, key=int) == [str(k) for k in sorted(order)] if all(l.lstrip("-").isdigit() for l in labels) else False:
        order = [int(l) for l in labels]           # labels unique and complete: use them
    for (lab, re_, im_), k in zip(trip, order):
        if lab.strip() != str(k):
            LABEL_TYPOS.append((n, lab, k))
        try:
            out[k - lo] = float(re_) + 1j * float(im_)
        except ValueError:
            pass
    return out


def main():
    liquid, draft_json, grdir = sys.argv[1:4]
    L = lambda n: os.path.join(liquid, n)  # noqa: E731
    D = {int(k): v for k, v in json.load(open(draft_json)).items()}

    print("=" * 110)
    print("A. final 802.11a-1999 Annex G tables (liquid-wlan transcription)")
    print("=" * 110)
    psdu = liquid_bytes(L("G1.c"))
    report("G.1  the 100-octet PSDU (input)", len(psdu) == 100 and psdu[24:27] == b"Joy",
           "%d octets, text starts %r" % (len(psdu), psdu[24:40]))
    fcs = g.crc32_fcs(psdu[:96])
    print("INFO G.1  FCS in the table %s; CRC-32 of octets 1-96 = %s (the known erratum of this table's FCS;"
          " not used: the PHY takes the 100 octets as they are)" % (psdu[96:].hex(), fcs.hex()))
    # 36 Mb/s at 20 MHz = 18 Mb/s entry (16-QAM 3/4, N_DBPS 144) of the half-clocked table
    b = g.Burst(psdu, 18.0, 0x5D)
    cmp_complex("G.2  STF frequency domain (eq. 17-6)", g._freq_to_bins(g.STF_FREQ), liquid_complex(L("G2.c")))
    cmp_complex("G.3  STF one period, time domain", g.ifft64(g._freq_to_bins(g.STF_FREQ)), liquid_complex(L("G3.c")))
    cmp_complex("G.4  STF 161 samples, windowed", g._STF, liquid_complex(L("G4.c")))
    cmp_complex("G.5  LTF frequency domain (eq. 17-8)", g._freq_to_bins(g.LTF_FREQ), liquid_complex(L("G5.c")))
    cmp_complex("G.6  LTF 161 samples, windowed", g._LTF, liquid_complex(L("G6.c")))
    cmp_bits("G.7  SIGNAL bits (RATE 1011, LENGTH 100, parity, tail)", b.signal_bits, liquid_bits(L("G7.c"), 24))
    cmp_bits("G.8  SIGNAL coded, BCC 1/2", b.signal_coded, liquid_bits(L("G8.c"), 48))
    cmp_bits("G.9  SIGNAL interleaved", b.signal_interleaved, liquid_bits(L("G9.c"), 48))
    cmp_complex("G.11 SIGNAL frequency domain with pilots (p_0)", b.signal_X, liquid_complex(L("G11.c")))
    cmp_complex("G.12 SIGNAL time domain, 81 samples windowed", g.windowed_symbol(b.signal_X), liquid_complex(L("G12.c")))
    cmp_bits("G.13 first 144 DATA bits (SERVICE + PSDU)", b.data_bits[:144], liquid_bits(L("G13.c"), 144))
    cmp_bits("G.14 last 144 DATA bits (PSDU end, tail, pad)", b.data_bits[-144:], liquid_bits(L("G14.c"), 144))
    cmp_bits("G.16 first 144 bits after scrambling (seed 1011101)", b.scrambled[:144], liquid_bits(L("G16.c"), 144))
    cmp_bits("G.17 last 144 bits after scrambling, tail zeroed", b.scrambled[-144:], liquid_bits(L("G17.c"), 144))
    cmp_bits("G.18 coded bits of DATA symbol 1 (BCC, punctured 3/4)", b.coded[:192], liquid_bits(L("G18.c"), 192))
    cmp_bits("G.21 interleaved bits of DATA symbol 1", b.interleaved[:192], liquid_bits(L("G21.c"), 192))
    cmp_complex("G.22 DATA symbol 1 frequency domain (16-QAM, pilots p_1)", b.data_X[0], liquid_complex(L("G22.c")))
    g24 = liquid_complex(L("G24.c"))
    cmp_complex("G.24 the entire packet, 881 time-domain samples", b.samples, g24)
    for lo, hi, what in ((0, 160, "STF"), (160, 320, "LTF"), (320, 400, "SIGNAL"), (400, 881, "DATA x6")):
        cmp_complex("G.24   samples %d..%d (%s)" % (lo, hi - 1, what), b.samples[lo:hi], g24[lo:hi])

    print("=" * 110)
    print("B. IEEE 802.11-99/107, the April 1999 draft of the annex: every one of its 24 tables, from its own inputs")
    print("=" * 110)
    # the processing elements that did not change between the draft and the standard, compared directly
    t15 = draft_pairs(D[15]["cells"])
    seq = np.array([t15[i] for i in range(127)], np.uint8)
    cmp_bits("Table 15 scrambling sequence for seed 1011101 (127 bits)", g.scrambler_period(0x5D), seq)
    i_map, j_map = g.interleaver_map(192, 4)
    t19 = draft_pairs(D[19]["cells"])
    t20 = draft_pairs(D[20]["cells"])
    report("Table 19 first permutation k -> i (N_CBPS 192)",
           all(t19[k] == i_map[k] for k in range(192)) and len(t19) == 192,
           "%d entries, %d differ" % (len(t19), sum(t19.get(k, -1) != i_map[k] for k in range(192))))
    j_of_i = {int(i_map[k]): int(j_map[k]) for k in range(192)}
    report("Table 20 second permutation i -> j (s = 2)",
           all(t20[i] == j_of_i[i] for i in range(192)) and len(t20) == 192,
           "%d entries, %d differ" % (len(t20), sum(t20.get(i, -1) != j_of_i[i] for i in range(192))))
    pol = []
    for c in D[23]["cells"]:
        m = re.fullmatch(r"(-?1)\.0\s*\+0j", c.strip())
        if m:
            pol.append(int(m.group(1)))
    pol = np.array(pol).reshape(-1, 4)
    ours = np.array([g.PILOT_BASE * g.PILOT_POLARITY[n] for n in range(len(pol))])
    report("Table 23 pilot polarity, SIGNAL + DATA 1..6 (p_0..p_6)", np.array_equal(pol, ours),
           "%d symbols x 4 pilots: p_0..p_6 = %s" % (len(pol), g.PILOT_POLARITY[:7].astype(int).tolist()))
    cmp_complex("Table 5 LTF frequency domain", np.fft.fftshift(g._freq_to_bins(g.LTF_FREQ)), dtab(D, 5))
    cmp_complex("Table 6 LTF 161 samples", g._LTF, dtab(D, 6))

    # the draft's short training sequence (another sign pattern, sqrt(2) scale) through our IFFT/window
    X2s = dtab(D, 2)
    X2 = np.fft.ifftshift(X2s)
    report("Table 2 draft STF differs from the final eq. 17-6 (expected: pre-final draft)",
           not np.allclose(X2, g._freq_to_bins(g.STF_FREQ), atol=0.01),
           "draft +-1.414 x (+-1+-1j) incl. 1-1j / -1+1j entries; final sqrt(13/6)=1.472 x +-(1+1j)")
    x2 = g.ifft64(X2)
    cmp_complex("Table 3 = our IFFT of Table 2", x2, dtab(D, 3))
    s4 = x2[np.arange(161) % 64].copy()
    s4[0] *= 0.5
    s4[-1] *= 0.5
    cmp_complex("Table 4 = Table 3 extended to 161 + window", s4, dtab(D, 4))

    # the draft's SIGNAL (LENGTH before RATE) through our BCC, interleaver, BPSK, pilots, IFFT, window
    t7 = draft_pairs(D[7]["cells"])
    sig7 = np.array([t7[k] for k in range(24)], np.uint8)
    report("Table 7 draft SIGNAL order differs from final 17.3.4 (expected: pre-final draft)",
           not np.array_equal(sig7, b.signal_bits), "draft %s (LENGTH,RATE,R,P,tail) vs final %s"
           % ("".join(map(str, sig7)), "".join(map(str, b.signal_bits))))
    c8 = g.bcc_encode(sig7, (1, 2))
    t8 = draft_pairs(D[8]["cells"])
    cmp_bits("Table 8 = our BCC 1/2 of Table 7", c8, np.array([t8[k] for k in range(48)], np.uint8))
    i9 = g.interleave(c8, 48, 1)
    t9 = draft_pairs(D[9]["cells"])
    cmp_bits("Table 9 = our interleaver (N_CBPS 48) of Table 8", i9, np.array([t9[k] for k in range(48)], np.uint8))
    d10 = g.qam_map(i9, 1)
    X10 = np.zeros(64, complex)
    X10[np.array(g.DATA_SC) % 64] = d10
    cmp_complex("Table 10 = our BPSK of Table 9 on the 48 data subcarriers", np.fft.fftshift(X10), dtab(D, 10))
    X11 = g.symbol_freq(d10, 0)
    cmp_complex("Table 11 = Table 10 + our pilots x p_0", np.fft.fftshift(X11), dtab(D, 11))
    s12 = g.windowed_symbol(X11)
    cmp_complex("Table 12 = our IFFT + GI + window of Table 11", s12, dtab(D, 12))

    # the draft's DATA bits: octets MSB first (the final standard sends them LSB first, 17.3.5.2)
    dbits = np.zeros(864, np.uint8)
    dbits[16:816] = np.unpackbits(np.frombuffer(psdu, np.uint8))
    report("Tables 13/14 draft DATA bits are the PSDU MSB first (expected: pre-final draft)",
           not np.array_equal(dbits[16:816], b.data_bits[16:816]), "final standard: LSB first (G.13 above)")
    for tno, ref_slice, what in ((13, slice(0, 144), "first 144"), (14, slice(720, 864), "last 144")):
        p = draft_pairs(D[tno]["cells"])
        cmp_bits("Table %d = SERVICE + PSDU (MSB first) + tail + pad, %s" % (tno, what), dbits[ref_slice],
                 np.array([p[k] for k in sorted(p)], np.uint8))
    sc = dbits ^ g.scrambler_sequence(0x5D, 864)
    sc[816:822] = 0
    for tno, ref_slice, what in ((16, slice(0, 144), "first 144"), (17, slice(720, 864), "last 144")):
        p = draft_pairs(D[tno]["cells"])
        cmp_bits("Table %d = our scrambler (1011101) + tail zeroing, %s" % (tno, what), sc[ref_slice],
                 np.array([p[k] for k in sorted(p)], np.uint8))
    coded = g.bcc_encode(sc, (3, 4))
    p = draft_pairs(D[18]["cells"])
    cmp_bits("Table 18 = our BCC + 3/4 puncturing, DATA symbol 1", coded[:192], np.array([p[k] for k in sorted(p)], np.uint8))
    inter = g.interleave(coded, 192, 4)
    p = draft_pairs(D[21]["cells"])
    cmp_bits("Table 21 = our interleaver (192, 16-QAM), DATA symbol 1", inter[:192], np.array([p[k] for k in sorted(p)], np.uint8))
    dd = g.qam_map(inter, 4).reshape(6, 48)
    Xd = [g.symbol_freq(dd[n], n + 1) for n in range(6)]
    cmp_complex("Table 22 = our 16-QAM + pilots x p_1, DATA symbol 1", np.fft.fftshift(Xd[0]), dtab(D, 22))
    pkt = np.zeros(881, complex)
    pkt[0:161] += s4
    pkt[160:321] += g._LTF
    pkt[320:401] += s12
    for n in range(6):
        pkt[400 + 80 * n:481 + 80 * n] += g.windowed_symbol(Xd[n])
    t24 = dtab(D, 24)
    # one typo in the draft: sample 880 (the half-weighted last sample) reads 0.014 -0.593j, a dropped
    # digit of -0.059j; it is set aside (NaN) and shown
    print("INFO Table 24 sample 880: draft %s, ours %s (a dropped '0' in the draft, -0.593 for -0.0593)"
          % (t24[880], np.round(pkt[880], 4)))
    t24[880] = np.nan
    cmp_complex("Table 24 = the whole draft packet, 881 samples", pkt, t24)
    for lo, hi, what in ((0, 160, "STF"), (160, 320, "LTF"), (320, 400, "SIGNAL"), (400, 881, "DATA x6")):
        cmp_complex("Table 24   samples %d..%d (%s)" % (lo, hi - 1, what), pkt[lo:hi], t24[lo:hi])

    print("=" * 110)
    print("C. gr-ieee802-11 wifi_phy_hier.grc (an independent typing of the sequences)")
    print("=" * 110)
    gr_files = [os.path.join(grdir, n) for n in ("pilot_symbols.txt", "sync_words.txt")]
    missing = [p for p in gr_files if not os.path.isfile(p)]
    if missing:
        # a failed check, not a traceback, so that the summary line still comes (run_all.sh fetch writes them)
        report("C. gr-ieee802-11 sequences present", False,
               "missing %s: run 'run_all.sh fetch' (or 'conda') first; the 3 checks of C were not run"
               % ", ".join(missing))
    else:
        ps = ast.literal_eval(open(gr_files[0]).read().split(":", 1)[1].strip())
        ps = np.array(ps, float)
        ours = np.array([g.PILOT_BASE * g.PILOT_POLARITY[n] for n in range(127)])
        report("pilot_symbols: 127 x {1,1,1,-1} p_n (eq. 17-25)", np.array_equal(ps, ours),
               "%d sets, %d differ" % (len(ps), int(np.sum(np.any(ps != ours, axis=1)))))
        sw = ast.literal_eval(open(gr_files[1]).read().split(":", 1)[1].strip())
        stf = np.fft.ifftshift(np.array(sw[0], complex))      # shifted (k = -32..31) -> bins
        ltf = np.fft.ifftshift(np.array(sw[3], complex))
        cmp_complex("sync word 1 = STF (eq. 17-6)", g._freq_to_bins(g.STF_FREQ), stf, tol=1e-9)
        cmp_complex("sync word 4 = LTF (eq. 17-8)", g._freq_to_bins(g.LTF_FREQ), ltf, tol=1e-9)

    # the standard's own text for the all-ones scrambler sequence (802.11-2020 17.3.5.5)
    std = ("00001110 11110010 11001001 00000010 00100110 00101110 10110110 00001100 11010100 11100111 "
           "10110100 00101010 11111010 01010001 10111000 1111111").replace(" ", "")
    cmp_bits("17.3.5.5 all-ones scrambler sequence (127 bits, as quoted)", g.scrambler_period(0x7F),
             np.array([int(c) for c in std], np.uint8))

    # the interpolation filter
    h = g.HB_TAPS
    f = np.linspace(-0.5, 0.5, 8192, endpoint=False)
    H = np.abs(np.fft.fftshift(np.fft.fft(h, 8192)))
    pb = H[np.abs(f) <= 4.0625 / 20]
    sb = H[np.abs(f) >= 5.9375 / 20]
    report("half-band 2x interpolator (95 taps, Kaiser 8)", np.max(sb) / 2 < 1e-4,
           "pass band +-4.06 MHz ripple %.5f dB, image rejection >= %.1f dB from 5.94 MHz"
           % (20 * np.log10(np.max(pb) / np.min(pb)), -20 * np.log10(np.max(sb) / 2)))

    if LABEL_TYPOS:
        print("INFO draft table labels that disagree with their position (typos, position used):", LABEL_TYPOS)
    n_ok = sum(1 for _, ok, _ in RESULTS if ok)
    print("=" * 110)
    print("%d of %d checks passed" % (n_ok, len(RESULTS)))
    return 0 if n_ok == len(RESULTS) else 1


if __name__ == "__main__":
    sys.exit(main())
