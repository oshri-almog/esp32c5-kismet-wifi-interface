#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""
Build the NGV test files in the folder given by --out (outside the repository: the IQ files are 17 GB):

  (a) ngv_as_11p.pcap         what a clause 17 (802.11p) receiver delivers for NGV PPDUs: the
                              FCS-failed frames of ngv_as_11p.Rx11p, radiotap Flags = FCS | bad FCS,
                              Rate 3 Mb/s, 10 MHz (half-rate) channel; several NGV-MCS, 10 and 20 MHz
                              (20 MHz seen on the primary 180 and on the secondary 182).  + .json
  (b) ngv_capable_flag.pcap   NON_NGV_10 frames with Duration/ID = 2 from NGV stations (31.2.1) and
                              802.11p frames with Duration/ID = 0 from a plain station, FCS good.  + .json
  (c) IQ files for the cabled HackRF test (20 MS/s; .cs8 for hackrf_transfer, .c16 + .txt for
      PortaPack Mayhem Replay, which cannot play them: --no-c16 leaves them out), each ~30 s with a
      burst every 100 ms per station:
        ngv10_mcs0, ngv10_mcs3, ngv10_dcm  (10 MHz NGV, centre 5900 MHz = channel 180)
        mixed                              (an NGV station alternating NGV PPDU / NON_NGV_10 with
                                            Duration 2, plus a plain 802.11p station; 5900 MHz)
        ngv20                              (20 MHz NGV, primary 180 + secondary 182 -> channel 181,
                                            centre 5905 MHz; NGV-MCS 5 with NGV-LTF-1x, an
                                            EN 303 797 Profile 2 combination)
      + NAME.json (bursts, scale, md5) and NAME.expected_11p.pcap (what an ideal 802.11p receiver on
      channel 180 delivers for every burst of the file).
  manifest.json: sizes and md5s of everything.
With --fs 12.5e6 (for a host that cannot feed hackrf_transfer 40 MB/s) the 10 MHz IQ files are made at
12.5 MS/s instead, .cs8 only, named NAME_12p5msps: the same bursts, resampled 5/4 from 10 MS/s.  ngv20 is a
20 MHz signal and needs 20 MS/s, so it is not made then.  Use their own --out folder: the README's file
table lists the 20 MS/s set.

Fictitious stations only (locally administered MAC addresses 02:bd:..., 02:11:...).
This tool writes files; it never transmits.

    python tools/make_outputs.py --out DIR [--seconds 30] [--only NAME[,NAME]] [--skip-iq] [--no-c16]
                                 [--fs 12.5e6]
"""
import argparse
import hashlib
import json
import os
import sys
import time
import zlib

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, ROOT)

from ngv import iqio, ngv_as_11p as a11, ngv_mac, ngv_phy, ngv_rx   # noqa: E402
from ngv.legacy import LegacyPpdu                                     # noqa: E402

OUT = None                                             # set from --out in main()
FS_OUT = 20e6
STA_A = (b"\x02\xbd\x00\x00\x00\x0a", 0xBD00000A)      # NGV-capable car A
STA_B = (b"\x02\xbd\x00\x00\x00\x0b", 0xBD00000B)      # NGV-capable car B (20 MHz)
STA_P = (b"\x02\x11\x00\x00\x00\x0c", 0x1100000C)      # plain 802.11p car
STA_D = (b"\x02\xbd\x00\x00\x00\x0d", 0xBD00000D)      # NGV-capable RSU-like sender of DENMs
STA_S = (ngv_mac.SIGNED_CAM_MAC, ngv_mac.SIGNED_CAM_STATION_ID)   # NGV-capable: the station of the
#                                                    captured signed CAM (its GN address is signed)
STATIONS = {"A": STA_A, "B": STA_B, "P": STA_P, "D": STA_D, "S": STA_S}


def md5_file(path):
    h = hashlib.md5()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 22), b""):
            h.update(chunk)
    return h.hexdigest()


def cam(sta, seq):
    return ngv_mac.its_frame("cam", sta[0], sta[1], seq=seq)


def frame(kind, sta, seq):
    """An ITS vector sent by station sta: its MAC is the 802.11 TA and the GN source address (CAM,
    DENM; the signed CAM only exists for station S)."""
    if kind == "cam":
        return cam(sta, seq)
    return ngv_mac.its_frame(kind, sta[0], None, seq=seq)


def ngv_ppdu(mpdu_llc_frames, bw, mcs, ltf, mid, seed):
    """MPDUs as QoS Data / No Ack / EPD (ngv_mac.ngv_mpdu), one A-MPDU checked against 9.7.3, Table
    9-662, 10.23.2.8 and Table 31-1 (ngv_mac.build_ampdu)."""
    mp = [ngv_mac.ngv_mpdu(f) for f in mpdu_llc_frames]
    apep = ngv_mac.build_ampdu(mp, ngv_phy.mcs_params(bw, mcs)["mbps"], bw=bw, mcs=mcs)
    return ngv_phy.NgvPpdu(apep, ngv_phy.NgvConfig(bw=bw, mcs=mcs, ltf=ltf, midamble=mid, seed=seed)), mp


def eleven_p_view(samples, bw, which="lower"):
    """A 10 MS/s view as an 802.11p receiver on one 10 MHz channel sees the PPDU."""
    x = np.concatenate([np.zeros(300 * bw // 10), samples, np.zeros(6000 * bw // 10)])
    if bw == 20:
        x = a11.subchannel_view(x, which)
    return x


# ----------------------------------------------------------------------------------------------------
# (a) and (b): pcaps
# ----------------------------------------------------------------------------------------------------

# (bw, mcs, ltf, midamble, payload kinds, view, station).  An A-MPDU has one TA and one AC (9.7.3,
# 10.23.2.8): CAMs (GN traffic class 2, AC_BE) and DENMs (traffic class 1, AC_VI) are never aggregated
# together, and every A-MPDU comes from one station.  Records 1, 4, 12 and 15 are valid 802.11-2024
# modes outside ETSI EN 303 797 V2.1.1 Table 6 (Profile 2 picks the LTF type by modulation; 20 MHz
# BPSK-DCM has no Profile 2 form): kept on purpose so a detector is tested on every LTF choice, and
# marked "etsi_profile2": false in the JSON.
PCAP_A_CASES = [
    (10, 0, "2x", 8, ["cam"], "lower", "A"),
    (10, 0, "1x", 4, ["denm", "denm"], "lower", "D"),
    (10, 1, "2x", 16, ["cam_signed"], "lower", "S"),
    (10, 3, "2x", 8, ["cam"], "lower", "A"),
    (10, 4, "1x", 8, ["cam", "cam"], "lower", "A"),
    (10, 5, "1x", 8, ["denm"], "lower", "D"),
    (10, 7, "1x", 16, ["denm", "denm", "denm"], "lower", "D"),
    (10, 8, "1x", 8, ["cam"], "lower", "A"),
    (10, 15, "2x-rep", 8, ["cam"], "lower", "A"),
    (10, 15, "2x-rep", 4, ["denm"], "lower", "D"),
    (20, 0, "2x", 8, ["cam"], "lower", "B"),
    (20, 0, "2x", 8, ["cam"], "upper", "B"),
    (20, 4, "1x", 8, ["denm", "denm"], "lower", "D"),
    (20, 9, "1x", 16, ["cam_signed"], "lower", "S"),
    (20, 9, "1x", 16, ["cam_signed"], "upper", "S"),
    (20, 15, "2x", 4, ["cam", "cam"], "lower", "B"),
]


def make_pcap_a():
    rx = a11.Rx11p()
    recs, meta = [], []
    t = 1700000000.0
    for i, (bw, mcs, ltf, mid, kinds, view, sta_name) in enumerate(PCAP_A_CASES):
        sta = STATIONS[sta_name]
        frames = [frame(k, sta, 200 + i * 4 + j) for j, k in enumerate(kinds)]
        seed = 1 + (37 * i) % 127
        p, mp = ngv_ppdu(frames, bw, mcs, ltf, mid, seed)
        r = rx.receive(eleven_p_view(p.samples, bw, view))
        assert r["ok"] and not r["fcs_ok"] and r["length"] == p.l_length
        pred = a11.predicted_prefix(p.l_length, p.ngv_sig)
        assert r["psdu"][:7] == pred
        sig = a11.ngv_signature(r["psdu"], 3.0)
        assert sig is not None and (sig["bw"], sig["mcs"]) == (bw, mcs)
        freq = 5900 if (bw == 10 or view == "lower") else 5910
        rt = iqio.radiotap(freq, 3.0, iqio.RT_FLAG_FCS | iqio.RT_FLAG_BADFCS, -58 - (i % 5), -95)
        recs.append((t + 0.1 * i, rt + r["psdu"]))
        assert sig["conformant"]
        meta.append({"record": i, "ppdu": p.info(), "etsi_profile2": p.info()["etsi_profile2"],
                     "view_channel": 180 if freq == 5900 else 182,
                     "view_mhz": freq, "station": sta[0].hex(":"), "payload": kinds,
                     "mpdus_in_ngv_ppdu": [m.hex() for m in mp],
                     "psdu_len_delivered": len(r["psdu"]), "predicted_prefix_hex": pred.hex(),
                     "signature": {k: sig[k] for k in ("bw", "mcs", "nss", "ltf", "midamble",
                                                       "ldpc_extra", "ltf_rep", "n_ltf", "ndp",
                                                       "n_sym", "n_ma", "txtime_us", "conformant")}})
    path = os.path.join(OUT, "ngv_as_11p.pcap")
    iqio.write_pcap(path, recs)
    with open(path[:-5] + ".json", "w") as f:
        json.dump({"description": "FCS-failed frames an 802.11p receiver (ngv_as_11p.Rx11p: clause 17 "
                                  "chain, ML Viterbi) delivers for NGV PPDUs; octets 0-6 are "
                                  "deterministic (see README 'NGV signature'), the rest is receiver-"
                                  "specific garbage.",
                   "etsi_profile2": "Every record is a valid IEEE 802.11-2024 clause 32 mode. "
                                    "etsi_profile2 = false marks the ones an ETSI EN 303 797 V2.1.1 "
                                    "Profile 2 station does not send (Table 6: NUM_SS 1, LTF_REP 0, "
                                    "NGV_LTF_TYPE by modulation: BPSK-DCM 2x-Repeat, BPSK/QPSK/16-QAM "
                                    "2x, 64-QAM/256-QAM 1x).  Table 6 asks for 2x-Repeat with 20 MHz "
                                    "BPSK-DCM, which 802.11-2024 32.3.8.10 defines only at 10 MHz, so "
                                    "no 20 MHz NGV-MCS 15 PPDU is Profile 2.",
                   "records": meta}, f, indent=1)
    return path


def make_pcap_b():
    recs, meta = [], []
    t = 1700000100.0
    i = 0
    plan = []
    for n in range(8):
        plan.append(("A", STA_A, "cam", True, 6.0))
        plan.append(("P", STA_P, "cam", False, 6.0))
        if n % 2 == 0:
            plan.append(("D", STA_D, "denm", True, 6.0))
        if n % 4 == 1:
            plan.append(("S", STA_S, "cam_signed", True, 6.0))      # keeps its own (signed) address
        if n % 4 == 3:
            plan.append(("A3", STA_A, "cam", True, 3.0))             # an NGV STA at 3 Mb/s
    for (name, sta, kind, ngv_sta, rate) in plan:
        f = frame(kind, sta, 300 + i)
        m = ngv_mac.non_ngv_10_mpdu(f, from_ngv_sta=ngv_sta)
        rt = iqio.radiotap(5900, rate, iqio.RT_FLAG_FCS, -60 - (i % 7), -95)
        recs.append((t + 0.05 * i, rt + m))
        meta.append({"record": i, "station": sta[0].hex(":"), "station_id": "0x%08X" % sta[1]
                     if kind == "cam" else None, "kind": kind, "rate_mbps": rate,
                     "duration_id": 2 if ngv_sta else 0, "ngv_capable_expected": ngv_sta,
                     "format": "NON_NGV_10" if ngv_sta else "802.11p (clause 17)",
                     "etsi_profile2": ngv_sta})
        i += 1
    path = os.path.join(OUT, "ngv_capable_flag.pcap")
    iqio.write_pcap(path, recs)
    with open(path[:-5] + ".json", "w") as f:
        json.dump({"description": "NGV-capable flag (IEEE 802.11-2024 31.2.1): group-addressed frames "
                                  "in non-NGV PPDUs from NGV STAs carry Duration/ID = 2, plain 802.11p "
                                  "stations 0.  All FCS good, LLC/SNAP + GeoNetworking.",
                   "stations": {"02:bd:00:00:00:0a": "NGV-capable (CAM)",
                                "02:bd:00:00:00:0d": "NGV-capable (DENM)",
                                STA_S[0].hex(":"): "NGV-capable (signed CAM: the address of the "
                                                   "captured vector, which is also the GN source "
                                                   "address inside its signature)",
                                "02:11:00:00:00:0c": "plain 802.11p"},
                   "gn_source_equals_ta": "in every record the GeoNetworking source position "
                                          "vector's MID equals the 802.11 TA",
                   "records": meta}, f, indent=1)
    return path


# ----------------------------------------------------------------------------------------------------
# (c): IQ files
# ----------------------------------------------------------------------------------------------------


class Burst:
    def __init__(self, t, samples, fs_native, desc, expect_11p, mpdus=None, bw=10):
        self.t = t
        self.native = samples
        self.fs_native = fs_native
        self.desc = desc
        self.expect = expect_11p       # (radiotap rate, psdu bytes, flags)
        self.mpdus = mpdus
        self.bw = bw

    def out_samples(self, fs=None):
        fs = FS_OUT if fs is None else fs
        if self.fs_native == fs:
            return self.native, 0
        if self.fs_native == 10e6 and fs == 20e6:
            return iqio.interp2(self.native), iqio.HB_DELAY
        if self.fs_native == 10e6 and fs == 12.5e6:
            return iqio.interp_12p5(self.native), iqio.R125_DELAY
        raise ValueError("a %g MS/s burst cannot be written at %g MS/s" % (self.fs_native / 1e6, fs / 1e6))


NGV20_MODE = (20, 5, "1x", 4)          # (bw, NGV-MCS, NGV-LTF, midamble) of the ngv20 file: M 4 gives
#                                        its 6 data symbols one midamble (N_MA = floor(5/4) = 1)


def plan_rng(name):
    """The per-file RNG of the scrambler seeds: seeded with CRC-32 of the name, the same in every process
    (Python's str hash() is randomised per process unless PYTHONHASHSEED is set)."""
    return np.random.default_rng(zlib.crc32(name.encode("ascii")))


def iq_plan(name, seconds):
    """-> (center_hz, list of Burst)."""
    rng = plan_rng(name)
    rx = a11.Rx11p()
    n = int(round(seconds * 10))
    bursts = []
    center = 5.9e9

    def ngv_burst(t, sta, i, bw, mcs, ltf, mid, kinds=("cam",)):
        seq = i * len(kinds)
        frames = [frame(k, sta, seq + j) for j, k in enumerate(kinds)]
        seed = int(rng.integers(1, 128))
        p, mp = ngv_ppdu(frames, bw, mcs, ltf, mid, seed)
        r = rx.receive(eleven_p_view(p.samples, bw, "lower"))
        assert r["ok"] and r["psdu"][:7] == a11.predicted_prefix(p.l_length, p.ngv_sig)
        d = dict(p.info(), format="NGV", station=sta[0].hex(":"), seq=seq, payload=list(kinds))
        return Burst(t, p.samples, 1e6 * bw, d, (3.0, r["psdu"], iqio.RT_FLAG_FCS | iqio.RT_FLAG_BADFCS),
                     mp, bw)

    def p11_burst(t, sta, seq, ngv_sta, rate=6.0, kind="cam"):
        m = ngv_mac.non_ngv_10_mpdu(frame(kind, sta, seq), from_ngv_sta=ngv_sta)
        seed = int(rng.integers(1, 128))
        lp = LegacyPpdu(m, rate=rate, seed=seed)
        d = {"format": "NON_NGV_10" if ngv_sta else "802.11p", "station": sta[0].hex(":"), "seq": seq,
             "rate_mbps": rate, "duration_id": 2 if ngv_sta else 0, "psdu_length": len(m), "seed": seed,
             "txtime_us": lp.txtime_us,
             "etsi_profile2": ngv_sta}     # NON_NGV_10 is a Profile 2 FORMAT; a plain 11p STA is Profile 1
        return Burst(t, lp.samples, 10e6, d, (rate, m, iqio.RT_FLAG_FCS), [m], 10)

    if name == "ngv10_mcs0":
        for i in range(n):
            bursts.append(ngv_burst(0.001 + 0.1 * i, STA_A, i, 10, 0, "2x", 8))
    elif name == "ngv10_mcs3":
        for i in range(n):
            bursts.append(ngv_burst(0.001 + 0.1 * i, STA_A, i, 10, 3, "2x", 8))
    elif name == "ngv10_dcm":
        for i in range(n):
            bursts.append(ngv_burst(0.001 + 0.1 * i, STA_A, i, 10, 15, "2x-rep", 8))
    elif name == "mixed":
        for i in range(n):
            t = 0.001 + 0.1 * i
            if i % 2 == 0:
                bursts.append(ngv_burst(t, STA_A, i, 10, 3, "2x", 8))
            else:
                bursts.append(p11_burst(t, STA_A, i, True))
            bursts.append(p11_burst(t + 0.05, STA_P, i, False))
    elif name == "ngv20":
        # NGV-MCS 5 (64-QAM 2/3) with NGV-LTF-1x: an EN 303 797 V2.1.1 Table 6 (Profile 2) combination
        # (64-QAM -> 1x), and the only IQ file with an NGV-LTF-1x.  (Until round 3: NGV-MCS 4 16-QAM 3/4
        # with 1x, a valid 802.11-2024 mode that Profile 2 does not use: it sends 16-QAM with 2x.)
        center = 5.905e9
        for i in range(n):
            bursts.append(ngv_burst(0.001 + 0.1 * i, STA_D, i, *NGV20_MODE, ("denm", "denm")))
    else:
        raise ValueError(name)
    return center, bursts


# hackrf_transfer's default baseband filter is <= 0.75 x the sample rate, 15 MHz (+-7.5 MHz) at 20 MS/s
# (tools/rf-testgen/its11p/README.md, hackrf_transfer.c usage text).  The 20 MHz NGV PPDU spans +-9.06 MHz (tones
# +-58, (32-35)), so ngv20 needs a wider filter; the 10 MHz files (+-4.4 MHz) do not.
HACKRF_B = {"ngv20": " -b 20000000"}
# at 12.5 MS/s the default filter would be 9 MHz (<= 0.75 x 12.5); 10 MHz is set, as on the first bench
HACKRF_B_12P5 = " -b 10000000"
PLAY_SECONDS = 90          # -n: each run stops by itself after 90 s (Guide-Cabled-RF-Test 6.6, section 10)

# Cabled playback, by the 11p workflow's rules (docs/wiki/Guide-Cabled-RF-Test.md: safety checklist S1-S8, level
# budget section 3, gain steps section 5, flags 6.6).  hackrf_transfer sets the antenna-port power only
# when -p is given and the RF amp only when -a is given (hackrf_transfer.c), so both are always passed,
# and a bias-T rule set earlier (a HackRF also used to power an LNA may have one) is cleared once per session.
HACKRF_CMD = "hackrf_transfer -t {name}.cs8 -f {freq:d} -s {fs:d}{b} -x 0 -a 0 -p 0 -n {n:d} -R -B"
HACKRF_BIAST = "hackrf_biast -R -t off -o off -b 0"
PLAYBACK = {
    "procedure": "the wiki page Guide-Cabled-RF-Test (docs/wiki/Guide-Cabled-RF-Test.md): tick safety checklist "
                 "S1-S8 before every transmit; cabled only, no antenna anywhere; never transmit into an open port",
    "once_per_session": HACKRF_BIAST + "   (clear any bias-T rule, antenna power off: Guide-Cabled-RF-Test S4, "
                                       "6.3); an SMA DC block in the chain is optional extra protection",
    "attenuation": "30 dB at 5.9 GHz (one 30 dB pad, or 20 dB + 10 dB, all rated DC-6 GHz), never below "
                   "30 dB; 50 or 60 dB is too much for a HackRF One at 5.9 GHz: Guide-Cabled-RF-Test sections 2-3",
    "gain": "start at -x 0 -a 0 as in the command; raise -x, then -a 1, in the steps of Guide-Cabled-RF-Test "
            "section 5; -n ends each run by itself; stop it (or let it end) before every change and before "
            "touching the cabling (S7)",
    "usb_rate": "hackrf_transfer's line every second must show 2 x the sample rate in MB/s (40.0 at 20 MS/s, "
                "25.0 at 12.5 MS/s); less starves the HackRF and corrupts bursts: Guide-Cabled-RF-Test 6.6",
    "level": "the NGV bursts sit at the 11p files' level (peak 6 dB under int8 full scale; this file's "
             "rms_dbfs), so the level table of Guide-Cabled-RF-Test applies",
}
BB_NOTE_10 = "10 MHz signal (+-4.4 MHz): the default 15 MHz baseband filter passes it"
BB_NOTE_12P5 = ("10 MHz signal (+-4.4 MHz) at 12.5 MS/s, resampled 5/4: played with -b 10000000 (+-5 MHz); "
                "DAC images start 8.1 MHz from the centre")
BB_NOTE = {"ngv20": "20 MHz NGV spans +-9.06 MHz: play with -b 20000000 (the default 15 MHz filter "
                    "cuts tones beyond +-7.5 MHz, i.e. channel 180's legacy tones -26..-17 and NGV "
                    "tones -58..-48); DAC images then start 10.94 MHz from the centre with less "
                    "rejection.  PortaPack Mayhem Replay cannot play 20 MS/s files (see README)."}


def out_name(name, fs):
    return name if fs == FS_OUT else name + "_12p5msps"


def write_iq(name, seconds, backoff_db=6.0, verify=3, fs=FS_OUT, c16=True):
    t0 = time.time()
    center, bursts = iq_plan(name, seconds)
    if fs != FS_OUT:
        c16 = False                     # Mayhem cannot play it at any rate above 5.5 MS/s
    fname = out_name(name, fs)
    total = int(round(seconds * fs))
    peak = 0.0
    p_num = p_den = 0.0
    for b in bursts:
        y, o = b.out_samples(fs)
        peak = max(peak, float(np.max(np.abs(y.real))), float(np.max(np.abs(y.imag))))
        core = y[o:len(y) - o]
        p_num += float(np.sum(np.abs(core) ** 2))
        p_den += len(core)
    scale8 = 127.0 * 10 ** (-backoff_db / 20) / peak
    base = os.path.join(OUT, fname)
    w = iqio.IqWriter(base, ["cs8", "c16"] if c16 else ["cs8"], scale8)
    cursor = 0
    meta_b = []
    recs = []
    for i, b in enumerate(bursts):
        y, o = b.out_samples(fs)
        start = int(round(b.t * fs)) - o
        assert start >= cursor, "bursts overlap"
        w.zeros(start - cursor)
        w.write(y)
        cursor = start + len(y)
        meta_b.append(dict(b.desc, index=i, time_s=b.t, first_sample=start + o,
                           n_samples_out=len(y) - 2 * o))
        rate, psdu, flags = b.expect
        if b.bw == 10 or True:
            rt = iqio.radiotap(5900, rate, flags, -60, -95)
            recs.append((1700001000.0 + b.t, rt + psdu))
    w.zeros(total - cursor)
    w.close()
    if c16:
        iqio.write_mayhem_txt(base + ".txt", center, fs)
    iqio.write_pcap(base + ".expected_11p.pcap", recs)
    # read back the first bursts from the int8 file and decode them
    checks = []
    for b, mb in list(zip(bursts, meta_b))[:verify]:
        first = mb["first_sample"]
        nb = mb["n_samples_out"]
        lead = 600
        with open(base + ".cs8", "rb") as f:
            f.seek(2 * max(first - lead, 0))
            raw = np.frombuffer(f.read(2 * (nb + 2 * lead + 2000)), np.int8).astype(np.float64)
        y = (raw[0::2] + 1j * raw[1::2]) / scale8
        if b.bw == 10:
            y10 = iqio.decim2(y) if fs == 20e6 else iqio.decim_12p5(y)
            r = ngv_rx.receive(y10, 10) if b.desc["format"] == "NGV" else None
            r11 = a11.Rx11p().receive(y10)
        else:
            r = ngv_rx.receive(y, 20)
            r11 = a11.Rx11p().receive(a11.subchannel_view(y, "lower"))
        c = {"index": mb["index"], "format": b.desc["format"]}
        if r is not None:
            c["ngv_rx_ok"] = bool(r.get("ok") and r["mpdus"] == b.mpdus)
        c["rx11p_matches_expected"] = bool(r11.get("ok") and r11["psdu"][:7] == b.expect[1][:7]
                                           and r11["length"] == len(b.expect[1]))
        if b.desc["format"] != "NGV":
            c["rx11p_fcs_ok"] = bool(r11.get("fcs_ok"))
        checks.append(c)
    files = {}
    for ext in ("cs8", "c16", "txt", "expected_11p.pcap"):
        p = base + "." + ext
        if not os.path.exists(p):
            continue
        files[os.path.basename(p)] = {"bytes": os.path.getsize(p), "md5": md5_file(p)}
    b_opt = HACKRF_B.get(name, "") if fs == FS_OUT else HACKRF_B_12P5
    info = {"name": fname, "center_frequency_hz": center, "sample_rate": fs, "seconds": seconds,
            "bursts": len(bursts), "scale_int8_counts_per_unit": scale8, "backoff_db_from_peak": backoff_db,
            "rms_dbfs": 20 * np.log10(np.sqrt(p_num / p_den) * scale8 / 127.0),
            "clipped": w.clipped, "readback_checks": checks, "files": files,
            "hackrf_transfer": HACKRF_CMD.format(name=fname, freq=int(round(center)), fs=int(round(fs)),
                                                 b=b_opt, n=int(round(PLAY_SECONDS * fs))),
            "playback": PLAYBACK,
            "baseband_filter_note": BB_NOTE.get(name, BB_NOTE_10) if fs == FS_OUT else BB_NOTE_12P5,
            "burst_list": meta_b}
    with open(base + ".json", "w") as f:
        json.dump(info, f, indent=1, default=str)
    print("  %s: %d bursts, %.0f s at %g MS/s, center %.3f MHz, clipped %s, checks %s (%.1f s)"
          % (fname, len(bursts), seconds, fs / 1e6, center / 1e6, w.clipped, checks, time.time() - t0))
    return info


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--seconds", type=float, default=30.0)
    ap.add_argument("--only", default="")
    ap.add_argument("--skip-iq", action="store_true")
    ap.add_argument("--no-c16", action="store_true",
                    help="leave out the .c16/.txt PortaPack Mayhem twins, which Mayhem cannot play (about 6 GB "
                         "instead of 18 GB for the 30 s set)")
    ap.add_argument("--fs", type=float, default=FS_OUT, choices=[FS_OUT, 12.5e6],
                    help="20e6: the published set; 12.5e6: the 10 MHz files at 12.5 MS/s, .cs8 only, named "
                         "NAME_12p5msps (no ngv20), for a host that cannot feed hackrf_transfer 40 MB/s")
    ap.add_argument("--out", required=True, help="output folder, outside the repository (e.g. C:/hwtest/ngv)")
    a = ap.parse_args()
    global OUT
    OUT = a.out
    os.makedirs(OUT, exist_ok=True)
    only = [s for s in a.only.split(",") if s]
    made = []
    if not only or "pcap" in only:
        made.append(make_pcap_a())
        made.append(make_pcap_b())
        print("pcaps written")
    iq_names = ["ngv10_mcs0", "ngv10_mcs3", "ngv10_dcm", "mixed", "ngv20"]
    infos = {}
    if not a.skip_iq:
        for nm in iq_names:
            if only and nm not in only:
                continue
            if a.fs != FS_OUT and nm == "ngv20":
                print("  ngv20 skipped: a 20 MHz signal needs 20 MS/s")
                continue
            infos[nm] = write_iq(nm, a.seconds, fs=a.fs, c16=not a.no_c16)
    # manifest of everything in the output folder
    man = {}
    for fn in sorted(os.listdir(OUT)):
        p = os.path.join(OUT, fn)
        if os.path.isfile(p) and fn != "manifest.json":
            man[fn] = {"bytes": os.path.getsize(p), "md5": md5_file(p)}
    with open(os.path.join(OUT, "manifest.json"), "w") as f:
        json.dump(man, f, indent=1)
    print("manifest: %d files" % len(man))


if __name__ == "__main__":
    main()
