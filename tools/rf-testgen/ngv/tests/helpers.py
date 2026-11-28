# SPDX-License-Identifier: MIT
"""Shared test fixtures: MPDU sets, PPDU builders, configuration matrices."""
import os
import sys

import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
if ROOT not in sys.path:
    sys.path.insert(0, ROOT)

from ngv import ldpc, ngv_mac, ngv_phy  # noqa: E402

STA_NGV = b"\x02\xbd\x00\x00\x00\x01"
STA_S = (ngv_mac.SIGNED_CAM_MAC, ngv_mac.SIGNED_CAM_STATION_ID)   # the signed CAM's own station


def mpdu_pool():
    """NGV MPDUs (QoS Data, No Ack, EPD, with FCS) from the repository's ITS vectors, varied by sequence
    number.  A legal A-MPDU has one TA and one AC (9.7.3, 10.23.2.8), so every MPDU comes from station
    S (the signed CAM's own address; its unsecured CAMs carry that MAC and station ID too) and all are
    CAMs (GN traffic class 2 / TID 3: AC_BE)."""
    out = []
    kinds = ["cam_signed", "cam", "cam", "cam_signed", "cam", "cam", "cam_signed", "cam", "cam",
             "cam_signed", "cam"]
    for i, k in enumerate(kinds):
        f = ngv_mac.its_frame(k, seq=100 + i) if k != "cam" else \
            ngv_mac.its_frame("cam", STA_S[0], STA_S[1], seq=100 + i)
        out.append(ngv_mac.ngv_mpdu(f))
    return out


POOL = mpdu_pool()


def max_apep(bw, mcs, ltf, midamble):
    """Largest APEP_LENGTH whose TXTIME fits aPPDUMaxTime (binary search on Equation (32-42))."""
    mp = ngv_phy.mcs_params(bw, mcs)

    def fits(a):
        lp = ldpc.params(ldpc.n_sym_init(a, mp["n_dbps"]), mp["n_cbps"], mp["n_dbps"], mp["rate"])
        return ngv_phy.txtime_us(lp["n_sym"], ngv_phy.n_midambles(lp["n_sym"], midamble), ltf) <= 10968
    lo, hi = 1, 200000
    while lo < hi:
        m = (lo + hi + 1) // 2
        if fits(m):
            lo = m
        else:
            hi = m - 1
    return lo


def mpdus_for(size, bw, mcs, ltf, midamble):
    """'short': one CAM; 'long': as many pool MPDUs as fit min(1600 octets, the TXTIME limit)."""
    rate = ngv_phy.mcs_params(bw, mcs)["mbps"]
    if size == "short":
        return [POOL[2]]
    limit = min(1600, max_apep(bw, mcs, ltf, midamble) - 64)
    sel = []
    for m in POOL:
        trial = sel + [m]
        if len(ngv_mac.build_ampdu(trial, rate)) > limit:
            break
        sel = trial
    return sel


def ltfs_for(bw, mcs):
    if bw == 10 and mcs == 15:
        return ["2x-rep"]
    return ["2x", "1x"]


def all_configs():
    for bw in (10, 20):
        for mcs in ngv_phy.VALID_MCS[bw]:
            for ltf in ltfs_for(bw, mcs):
                for m in (4, 8, 16):
                    yield bw, mcs, ltf, m


# approximate SNR (dB, in the occupied band) for reliable decoding of short/long PPDUs per NGV-MCS
SNR_REQ = {0: 6, 1: 9, 2: 12, 3: 15, 4: 18, 5: 22, 6: 24, 7: 26, 8: 30, 9: 32, 15: 4}


def build(bw, mcs, ltf, midamble, size, seed=0x2B):
    mp = mpdus_for(size, bw, mcs, ltf, midamble)
    apep = ngv_mac.build_ampdu(mp, ngv_phy.mcs_params(bw, mcs)["mbps"], bw=bw, mcs=mcs)
    p = ngv_phy.NgvPpdu(apep, ngv_phy.NgvConfig(bw=bw, mcs=mcs, ltf=ltf, midamble=midamble, seed=seed))
    return p, mp


def padded(x, lead, tail, rng=None, noise_db=None):
    y = np.concatenate([np.zeros(lead, np.complex128), x, np.zeros(tail, np.complex128)])
    return y
