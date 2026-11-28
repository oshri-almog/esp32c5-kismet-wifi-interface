# SPDX-License-Identifier: MIT
"""
NGV PHY transmitter: IEEE Std 802.11-2024 clause 32 (IEEE 802.11bd-2022), single spatial stream,
one transmit chain, 10 MHz (mandatory) and 20 MHz NGV PPDUs.

PPDU (32.3.2, Figure 32-5, Table 32-5): L-STF 16 us, L-LTF 16 us, L-SIG 8 us, RL-SIG 8 us, NGV-SIG
8 us, RNGV-SIG 8 us, NGV-STF 8 us, NGV-LTF (N_NGV-LTF symbols of 4.8 / 8 / 14.4 us), Data with
midambles.  Numerology (Table 32-6): 156.25 kHz spacing, T_DFT 6.4 us, T_GI 1.6 us, T_SYM 8 us;
10 MHz = 64-point DFT at 10 MS/s, tones -28..28 (52 data + 4 pilots); 20 MHz = 128-point DFT at
20 MS/s, tones -58..-2, 2..58 (108 data + 6 pilots).

Block by block (clause references in the code):
  L-STF/L-LTF   32.3.8.3/32.3.8.4, Equations (32-6)/(32-7) on (19-8)/(19-11); eta = sqrt(2) boost for
                NGV-MCS 0 and 15 with 1 SS at 10 MHz (32.3.7.3); per-10 MHz duplication, gamma (32-5).
  L-SIG         32.3.8.5: RATE = 3 Mb/s in the 10 MHz column of Table 17-6 ("1101"), LENGTH from
                Equation (32-8) with TXTIME of Equation (32-42); BCC 1/2, BPSK, pilots p_0 (32-9).
  RL-SIG        32.3.8.6: the L-SIG repeated, pilots p_1 (32-11).
  NGV-SIG       32.3.8.7, Table 32-10: 24 bits, CRC (27.3.11.7.3 with L = 13), tail; BCC 1/2,
                48-bit interleaver, BPSK on the 52 legacy tones, pilots p_2 (32-12).
  RNGV-SIG      32.3.8.8: the NGV-SIG repeated, pilots p_3 (32-13).
  NGV-STF       32.3.8.9: VHT-STF of 20 MHz / 40 MHz (Equations (32-14)/(32-15) via (21-29)/(21-30)).
  NGV-LTF       32.3.8.10: 1x (32-20)/(32-22), 2x (32-21)/(32-23), 2x-Repeat (2x repeated, one GI);
                N_NGV-LTF = N_SS (LTF_REP + 1) (Table 32-11), symbol n weighted by [A_NGV-LTF]_{1,n+1}
                of (32-24)..(32-26) (P_NGV-LTF = [P2x2 P2x2]); one symbol, weight 1, for every PPDU
                generated here (1 SS, LTF_REP 0); (32-27).
  Data          32.3.9: SERVICE (Table 32-12, 16 zero bits), pad (32-28), scrambler (17.3.5.5, random
                nonzero seed), LDPC (32.3.9.4 -> 21.3.10.5.4 / 19.3.11.7, ldpc.py), stream parser
                (one stream: identity), constellation (17.3.5.8 / 21.3.10.9), BPSK-DCM for NGV-MCS 15
                (32.3.9.6), no LDPC tone mapper (none in Figure 32-7 nor Equations (32-34)/(32-35)),
                tone mapping (32-34)/(32-35), pilots (32-30)/(32-31) with polarity p_{n+4} (32-33).
  Midambles     32.3.9.9: the NGV-LTF format every M data symbols, N_MA = floor((N_SYM-1)/M) (32-36),
                the n-th midamble and the M data symbols after it multiplied by p_n (32-32).
  Windowing     w_T(t) of Equation (32-3): the 17.3.2.5 example window with T_TR of one sample.
No packet extension exists in clause 32.

Original code (MIT).
"""

from dataclasses import dataclass
from functools import lru_cache
from math import ceil

import numpy as np

from . import ldpc
from .common import (L_STF_26, LTF_LEFT, LTF_RIGHT, Timeline, bits_to_int, bytes_to_bits, crc8_ht,
                     int_to_bits, lsig_bits, pilot_polarity, qam_map, scrambler_sequence,
                     time_periodic)
from .legacy import (encode_sig24, gamma, legacy_bins, lltf_segment, lstf_segment, nfft,
                     sig_segment)

# ----------------------------------------------------------------------------------------------------
# Rate-dependent parameters (Tables 32-21 to 32-24)
# ----------------------------------------------------------------------------------------------------

#            NGV-MCS: (N_BPSCS, R)
MCS_TABLE = {0: (1, (1, 2)), 1: (2, (1, 2)), 2: (2, (3, 4)), 3: (4, (1, 2)), 4: (4, (3, 4)),
             5: (6, (2, 3)), 6: (6, (3, 4)), 7: (6, (5, 6)), 8: (8, (3, 4)), 9: (8, (5, 6)),
             15: (1, (1, 2))}                                   # 15 = BPSK-DCM (32.3.5)
VALID_MCS = {10: (0, 1, 2, 3, 4, 5, 6, 7, 8, 15), 20: (0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 15)}
MOD_NAME = {1: "BPSK", 2: "QPSK", 4: "16-QAM", 6: "64-QAM", 8: "256-QAM"}
MIDAMBLE_CODE = {4: 0, 8: 1, 16: 2}                             # Table 32-10 B8-B9
T_LTF_100NS = {"2x": 80, "1x": 48, "2x-rep": 144}               # Table 32-6, in 0.1 us


def mcs_params(bw, mcs, nss=1):
    if mcs not in VALID_MCS[bw]:
        raise ValueError("NGV-MCS %d is not valid at %d MHz (Table 32-10)" % (mcs, bw))
    nbpscs, rate = MCS_TABLE[mcs]
    nsd = 52 if bw == 10 else 108                               # Table 32-6 N_SD
    if mcs == 15:
        nsd //= 2                                               # Tables 32-21/32-23: N_SD 26 / 54
    ncbps = nsd * nbpscs * nss
    ndbps = ncbps * rate[0] // rate[1]
    assert ndbps * rate[1] == ncbps * rate[0]
    return {"bw": bw, "mcs": mcs, "nss": nss, "n_bpscs": nbpscs, "rate": rate, "n_sd": nsd,
            "n_cbps": ncbps, "n_dbps": ndbps, "dcm": mcs == 15,
            "mbps": ndbps / 8.0}


@dataclass
class NgvConfig:
    bw: int = 10                 # CH_BANDWIDTH: 10 (CBW10) or 20 (CBW20)
    mcs: int = 0                 # NGV-MCS
    ltf: str = "2x"              # NGV_LTF_TYPE: "2x", "1x" or "2x-rep" (forced for MCS 15 at 10 MHz)
    midamble: int = 8            # MIDAMBLE_PERIODICITY in symbols: 4, 8 or 16
    nss: int = 1
    seed: int = 0x5D             # scrambler initial state, 1..127 (32.3.9.3: pseudorandom nonzero)
    ltf_rep: int = 0             # LTF_REP: 1 only in an NGV ranging NDP (not generated), so always 0

    def validated(self):
        if self.bw not in (10, 20):
            raise ValueError("bw must be 10 or 20")
        if self.ltf_rep != 0:
            raise ValueError("LTF_REP = 1 (NGV-SIG B12) is only for an NGV ranging NDP, which has no Data "
                             "field (Table 32-10, 32.3.16); NDPs are not generated")
        if self.nss != 1:
            raise NotImplementedError("one spatial stream only")
        if self.midamble not in MIDAMBLE_CODE:
            raise ValueError("midamble periodicity 4, 8 or 16")
        if self.ltf not in T_LTF_100NS:
            raise ValueError("ltf must be 2x, 1x or 2x-rep")
        if self.bw == 10 and self.mcs == 15 and self.nss == 1:
            if self.ltf != "2x-rep":
                raise ValueError("10 MHz BPSK-DCM with one stream uses NGV-LTF-2x-Repeat (32.3.8.10)")
        elif self.ltf == "2x-rep":
            raise ValueError("NGV-LTF-2x-Repeat only for 10 MHz NGV-MCS 15, 1 SS")
        if not 1 <= self.seed <= 127:
            raise ValueError("seed 1..127")
        mcs_params(self.bw, self.mcs, self.nss)
        return self


# ----------------------------------------------------------------------------------------------------
# ETSI EN 303 797 V2.1.1 (ITS-G5 Release 2) Profile 2: the regional subset of these modes
# ----------------------------------------------------------------------------------------------------


def etsi_profile2_ltf(mcs):
    """NGV_LTF_TYPE that EN 303 797 V2.1.1 cl. 4.3.5 Table 6 (Profile 2) asks for, by modulation:
    BPSK-DCM (NGV-MCS 15) NGV-LTF-2x-Repeat; BPSK, QPSK, 16-QAM (NGV-MCS 0-4) NGV-LTF-2x; 64-QAM,
    256-QAM (NGV-MCS 5-9) NGV-LTF-1x."""
    if mcs == 15:
        return "2x-rep"
    return "2x" if MCS_TABLE[mcs][0] <= 4 else "1x"


def etsi_profile2(bw, mcs, ltf, midamble, nss=1, ltf_rep=0):
    """True if an NGV PPDU with these TXVECTOR values is one an EN 303 797 V2.1.1 Profile 2 station sends
    (Table 6: NUM_SS 1, LTF_REP 0, NGV_LTF_TYPE by MCS, MIDAMBLE_PERIODICITY 4/8/16).  Every mode of
    802.11-2024 clause 32 is valid; Table 6 only narrows the LTF choice.  The two documents disagree for
    20 MHz BPSK-DCM: Table 6 asks for NGV-LTF-2x-Repeat, which 32.3.8.10 defines only for 10 MHz NGV-MCS
    15 with 1 SS, so no 20 MHz NGV-MCS 15 PPDU is Profile 2."""
    if nss != 1 or ltf_rep != 0 or midamble not in (4, 8, 16):
        return False
    if bw == 20 and mcs == 15:
        return False
    return ltf == etsi_profile2_ltf(mcs)


# ----------------------------------------------------------------------------------------------------
# NGV-SIG (Table 32-10)
# ----------------------------------------------------------------------------------------------------


def ngv_sig_bits(cfg, ldpc_extra):
    b = np.zeros(24, np.uint8)
    b[0:2] = 0                                                  # B0-B1 PHY Version: 0 = NGV
    b[2] = 0 if cfg.bw == 10 else 1                             # B2 Bandwidth
    b[3:7] = int_to_bits(cfg.mcs, 4)                            # B3-B6 NGV-MCS
    b[7] = cfg.nss - 1                                          # B7 N_SS
    b[8:10] = int_to_bits(MIDAMBLE_CODE[cfg.midamble], 2)       # B8-B9 Midamble Periodicity
    b[10] = 0 if cfg.ltf == "2x" else 1                         # B10 LTF Format (reserved=1 for 2x-rep)
    b[11] = ldpc_extra                                          # B11 LDPC Extra OFDM Symbol
    b[12] = 1 if cfg.ltf_rep else 0                             # B12 LTF Repetition
    b[13] = 1                                                   # B13 Reserved, set to 1
    b[14:18] = crc8_ht(b[0:14])[:4]                             # B14-B17 CRC (27.3.11.7.3, L = 13)
    b[18:24] = 0                                                # B18-B23 Tail
    return b


def parse_ngv_sig(bits):
    """-> dict of the Table 32-10 fields with crc_ok, tail_ok, n_ltf (Table 32-11), reserved, filtered
    and valid.

    reserved = a "Reserved NGV-SIG Indication" (32.3.14, PHY-RXEND.indication(FormatViolation)): the
        field combination is not a Clause 32 mode of operation: B13 (Reserved) = 0, midamble code 3,
        NGV-MCS 10-14 (9 at 10 MHz), NGV-MCS 15 with 2 SS (Tables 32-22/32-24), B10 = 0 with
        2x-Repeat (B10 is reserved and set to 1 then), 2 SS with NGV-LTF-1x (32.3.8.10: two spatial
        streams shall use NGV-LTF-2x), and B12 (LTF Repetition, NGV ranging NDP only) = 1 unless
        NGV-MCS 0 with NGV-LTF-2x (32.3.16) and B11 = 0 (an NDP has no Data field, so no LDPC encoding
        and no extra symbol, B11).
    filtered = PHY Version (B0-B1) != 0.  32.3.14 checks the PHY Version on its own, once the NGV-SIG
        is valid and indicates a supported mode: PHY-RXSTART.indication(RXVECTOR), then
        PHY-RXEND.indication(Filtered).  It is not a Reserved NGV-SIG Indication.  (Table 32-10 reserves
        values 1-3 for a later PHY.)
    valid = CRC and tail good, not reserved and not filtered: a PHY Version 0 Clause 32 mode, i.e.
        what the reference receiver decodes and the NGV signature accepts."""
    b = [int(v) for v in bits]
    crc_ok = crc8_ht(b[0:14])[:4] == b[14:18]
    version = bits_to_int(b[0:2])
    bw = 20 if b[2] else 10
    mcs = bits_to_int(b[3:7])
    nss = b[7] + 1
    mid_code = bits_to_int(b[8:10])
    if bw == 10 and mcs == 15 and nss == 1:
        ltf = "2x-rep"
    else:
        ltf = "1x" if b[10] else "2x"
    d = {"version": version, "bw": bw, "mcs": mcs, "nss": nss,
         "midamble": {0: 4, 1: 8, 2: 16}.get(mid_code), "midamble_code": mid_code, "ltf": ltf,
         "b10": b[10], "ldpc_extra": b[11], "ltf_rep": b[12], "reserved_b13": b[13],
         "n_ltf": nss * (b[12] + 1),                                    # Table 32-11
         "crc_ok": crc_ok, "tail_ok": not any(b[18:24]), "bits": b}
    mcs_ok = mcs in VALID_MCS[bw] and not (nss == 2 and mcs == 15)    # Tables 32-22/32-24: 15 reserved
    mode_ok = (not (ltf == "2x-rep" and b[10] != 1) and               # Table 32-10 B10 NOTE
               not (nss == 2 and b[10] == 1) and                      # 32.3.8.10: 2 SS use 2x
               not (b[12] == 1 and (mcs != 0 or b[10] != 0 or b[11] != 0)))   # 32.3.16 NDP
    d["reserved"] = not (b[13] == 1 and mid_code != 3 and mcs_ok and mode_ok)   # 32.3.14 FormatViolation
    d["filtered"] = version != 0                                                # 32.3.14 Filtered
    d["valid"] = bool(crc_ok and d["tail_ok"] and not d["reserved"] and not d["filtered"])
    return d


# Equation (32-26): P_NGV-LTF = [P_2x2 P_2x2], P_2x2 the first two rows and columns of P_4x4 (19-27).
# Equation (32-27) weights NGV-LTF symbol n (0-based) of spatial stream m by [A]_{m,n+1} = row m of it
# (R = P on the pilots for these rows, (32-25)).  For one stream and N_NGV-LTF = 1 (every PPDU with a
# Data field) the weight is 1; the second symbol of a 1-SS ranging NDP with LTF_REP = 1 would be -1.
P_NGV_LTF = np.array([[1, -1, 1, -1], [1, 1, 1, 1]])


def ngv_ltf_weights(n_ltf, stream=1):
    """[A_NGV-LTF]_{stream, 1..N_NGV-LTF} of Equations (32-24) to (32-27)."""
    if not 1 <= n_ltf <= 4:
        raise ValueError("N_NGV-LTF is 1, 2 or 4 (Table 32-11)")
    return P_NGV_LTF[stream - 1, :n_ltf].astype(float)


# ----------------------------------------------------------------------------------------------------
# TXTIME, L-SIG LENGTH, receiver symbol count
# ----------------------------------------------------------------------------------------------------


def n_midambles(n_sym, m):
    return (n_sym - 1) // m if n_sym >= 1 else 0                  # Equation (32-36)


def txtime_us(n_sym, n_ma, ltf, n_ltf=1):
    """Equation (32-42), integer microseconds."""
    x = n_ltf * T_LTF_100NS[ltf] * (1 + n_ma)                   # (N_LTF T_LTF + N_MA N_LTF T_LTF), 0.1 us
    return 40 + 8 + 8 + 8 + 8 + n_sym * 8 + 8 * ceil(x / 80)


def l_length_from_txtime(txtime):
    """Equation (32-8)."""
    assert (txtime - 40) % 8 == 0
    return (txtime - 40) // 8 * 3 - 3


def rx_symbol_counts(l_length, ltf, midamble, ldpc_extra, n_ltf=1):
    """Equations (32-39), (32-40): -> (N_SYM (all data symbols), N_SYM,init, N_MA).  Equation
    (32-39) names N_SYM,RX = N'_SYM,RX - 1 when the LDPC Extra Symbol bit is 1: that is N_SYM,init
    (21.3.10.5.4), the count the PSDU_LENGTH and LDPC parameters derive from; the Data field holds
    N'_SYM,RX symbols (see README, open points).

    Defined for any L_LENGTH: (L_LENGTH + 3) x 8 / 3 need not be a whole number of microseconds, and
    both equations take the floor (32.3.14 has no LENGTH divisibility check).  The times are integers
    in 0.1 us, so flooring (L_LENGTH + 3) x 80 / 3 first gives the same floors as the exact rational
    (floor((floor(x) - b) / c) = floor((x - b) / c) for integers b and c > 0)."""
    tl = n_ltf * T_LTF_100NS[ltf]                               # 0.1 us
    t_pre = 320 + tl                                            # RL-SIG+NGV-SIG+RNGV-SIG+NGV-STF + LTFs
    total = (l_length + 3) * 80 // 3                            # floor((L_LENGTH + 3) x 8 / 3), 0.1 us
    n_ma = (total - t_pre - 80) // (tl + midamble * 80)
    n_ma = max(n_ma, 0)
    n_sym_rx = (total - t_pre - n_ma * tl) // 80
    return n_sym_rx, n_sym_rx - ldpc_extra, n_ma


@lru_cache(maxsize=None)
def _ldpc_outcome(n_sym_init, ncbps, ndbps, rate):
    """(LDPC extra symbol, N_SYM, PSDU_LENGTH) of the 21.3.10.5.4 process for N_SYM,init (cached copy of
    the three numbers; ldpc.params itself returns a fresh dict that callers may keep)."""
    lp = ldpc.params(n_sym_init, ncbps, ndbps, rate)
    return lp["ldpc_extra"], lp["n_sym"], lp["psdu_length"]


def data_plan_conformance(l_length, f, n_sym, n_sym_init, n_ltf):
    """Whether a conformant transmitter can send a data PPDU with NGV-SIG f and this L_LENGTH, given the
    receiver's N_SYM and N_SYM,init (Equations (32-39)/(32-40)).  -> list of the violated rules (empty =
    conformant):
      - APEP_LENGTH >= 1 (Table 32-1: 0 is the ranging NDP) with N_SYM,init of (21-62), i.e.
        PSDU_LENGTH (32-43) = floor((N_SYM,init N_DBPS - 16) / 8) >= 1;
      - B11 (Table 32-10) = the LDPC extra-symbol outcome of 21.3.10.5.4 / 19.3.11.7.5 for N_SYM,init,
        which depends only on N_SYM,init, NGV-MCS, BW and N_SS (N_pld = N_SYM,init N_DBPS (21-61),
        N_avbits = N_SYM,init N_CBPS (21-63)), and N_SYM = N_SYM,init + B11 (19-41);
      - L_LENGTH = (32-8) of TXTIME (32-42) with N_MA = floor((N_SYM - 1) / M) (32-36)."""
    mp = mcs_params(f["bw"], f["mcs"], f["nss"])
    extra, lp_n_sym, psdu_length = _ldpc_outcome(n_sym_init, mp["n_cbps"], mp["n_dbps"], mp["rate"])
    bad = []
    if psdu_length < 1:
        bad.append("N_SYM,init %d cannot carry APEP_LENGTH >= 1 (PSDU_LENGTH %d, (32-43))"
                   % (n_sym_init, psdu_length))
    if extra != f["ldpc_extra"] or lp_n_sym != n_sym:
        bad.append("B11 = %d but the LDPC process for N_SYM,init %d gives extra symbol %d (21.3.10.5.4)"
                   % (f["ldpc_extra"], n_sym_init, extra))
    n_ma = n_midambles(n_sym, f["midamble"])
    want = l_length_from_txtime(txtime_us(n_sym, n_ma, f["ltf"], n_ltf))
    if want != l_length:
        bad.append("L_LENGTH %d, but N_SYM %d with N_MA %d (32-36) gives TXTIME %d us, L_LENGTH %d "
                   "((32-42), (32-8))" % (l_length, n_sym, n_ma, txtime_us(n_sym, n_ma, f["ltf"], n_ltf),
                                          want))
    return bad


def ndp_l_length(n_ltf):
    """L-SIG LENGTH of an NGV ranging NDP (Figure 32-17: no Data field, NGV-LTF-2x): TXTIME (32-42) with
    N_SYM = N_MA = 0 is 40 + 32 + 8 N_NGV-LTF us, so (32-8) gives 3 (4 + N_NGV-LTF) - 3."""
    return l_length_from_txtime(72 + 8 * n_ltf)


def rx_plan(l_length, f):
    """What follows the RNGV-SIG, from L_LENGTH and a valid parsed NGV-SIG f (parse_ngv_sig):
    N_NGV-LTF = N_SS x (LTF_REP + 1) (Table 32-11), then either an NGV ranging NDP (32.3.16, Figure
    32-17: NGV-MCS 0, NGV-LTF-2x, no Data field, so L_LENGTH = ndp_l_length(N_NGV-LTF); B12 = 1 always
    means an NDP, and a B12 = 0 NDP is one whose L_LENGTH leaves no room for a data symbol) or a data
    PPDU with N_SYM, N_SYM,init and N_MA from Equations (32-39)/(32-40), N_SYM >= 1 and
    N_SYM,init >= 1.  -> dict(ndp, n_ltf, n_sym, n_sym_init, n_ma, conformant, nonconformant);
    ValueError if L_LENGTH does not fit.

    'conformant' says whether some conformant transmitter produces this (NGV-SIG, L_LENGTH) pair
    (data_plan_conformance: B11 against the LDPC process, L_LENGTH against (32-36)/(32-42)/(32-8),
    APEP_LENGTH >= 1); 'nonconformant' lists the rules broken.  The plan itself is what (32-39)/(32-40)
    give either way: a 32.3.14 receiver does not check these rules."""
    n_ltf = f["nss"] * (f["ltf_rep"] + 1)
    ndp_shape = f["mcs"] == 0 and f["b10"] == 0 and f["ldpc_extra"] == 0
    is_ndp_len = l_length == ndp_l_length(n_ltf)
    ndp = {"ndp": True, "n_ltf": n_ltf, "n_sym": 0, "n_sym_init": 0, "n_ma": 0, "conformant": True,
           "nonconformant": []}
    if f["ltf_rep"]:
        if not (ndp_shape and is_ndp_len):
            raise ValueError("LTF Repetition = 1 but not an NGV ranging NDP of N_NGV-LTF = %d" % n_ltf)
        return ndp
    n_sym, n_sym_init, n_ma = rx_symbol_counts(l_length, f["ltf"], f["midamble"], f["ldpc_extra"], n_ltf)
    if n_sym == 0 and ndp_shape and is_ndp_len:
        return ndp
    if n_sym < 1 or n_sym_init < 1:
        raise ValueError("L_LENGTH %d leaves no data symbol for this NGV-SIG" % l_length)
    bad = data_plan_conformance(l_length, f, n_sym, n_sym_init, n_ltf)
    return {"ndp": False, "n_ltf": n_ltf, "n_sym": n_sym, "n_sym_init": n_sym_init, "n_ma": n_ma,
            "conformant": not bad, "nonconformant": bad}


# ----------------------------------------------------------------------------------------------------
# Tone plans and sequences
# ----------------------------------------------------------------------------------------------------

PILOT_SC = {10: np.array([-22, -8, 8, 22]), 20: np.array([-54, -26, -12, 12, 26, 54])}   # 32.3.9.7
PSI = {10: np.array([1, 1, 1, -1.0]),                           # Table 19-19, N_STS = 1
       20: np.array([1, 1, 1, -1, -1, 1.0])}                    # Table 19-20, N_STS = 1
NSR = {10: 28, 20: 58}


def data_tones(bw):
    """Data subcarriers in the order of d_k (Equations (32-34)/(32-35): M^r is increasing in k)."""
    if bw == 10:
        ks = [k for k in range(-28, 29) if k != 0 and k not in PILOT_SC[10]]
    else:
        ks = [k for k in range(-58, 59) if abs(k) >= 2 and k not in PILOT_SC[20]]
    return np.array(ks)


DATA_SC = {10: data_tones(10), 20: data_tones(20)}
assert len(DATA_SC[10]) == 52 and len(DATA_SC[20]) == 108

NGV_LTF_1X = {
    10: np.array([1, 0, 1, 0, -1, 0, 1, 0, -1, 0, -1, 0, 1, 0, 1, 0, 1, 0, -1, 0, 1, 0, 1, 0, 1, 0, 1,
                  0, 0, 0, -1, 0, 1, 0, -1, 0, -1, 0, -1, 0, -1, 0, -1, 0, 1, 0, -1, 0, -1, 0, -1, 0, 1,
                  0, 1, 0, -1], float),                         # Equation (32-20), k = -28..28
    20: np.array([1, 0, -1, 0, 1, 0, -1, 0, -1, 0, 1, 0, 1, 0, 1, 0, -1, 0, 1, 0, 1, 0,
                  1, 0, 1, 0, 1, 0, -1, 0, 1, 0, -1, 0, -1, 0, -1, 0, -1, 0, -1, 0, 1, 0, -1, 0, -1, 0,
                  -1, 0,
                  1, 0, 1, 0, -1, 0, 1, 0, 0, 0, -1, 0, 1, 0, 1, 0, -1, 0, 1, 0, -1, 0, -1, 0, 1, 0, 1,
                  0, 1, 0,
                  -1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, -1, 0, 1, 0, -1, 0, -1, 0, -1, 0, -1, 0, -1, 0,
                  1, 0, -1,
                  0, -1, 0, -1, 0, 1, 0, 1], float),            # Equation (32-22), k = -58..58
}
NGV_LTF_2X = {
    10: np.concatenate([[1, 1], LTF_LEFT, [0], LTF_RIGHT, [-1, -1]]),                    # (32-21)
    20: np.concatenate([LTF_LEFT, [1], LTF_RIGHT, [-1, -1, -1, 1, 0, 0, 0, -1, 1, 1, -1],
                        LTF_LEFT, [1], LTF_RIGHT]),                                       # (32-23)
}
for _bw in (10, 20):
    assert len(NGV_LTF_1X[_bw]) == 2 * NSR[_bw] + 1 and len(NGV_LTF_2X[_bw]) == 2 * NSR[_bw] + 1
    assert np.count_nonzero(NGV_LTF_1X[_bw]) == {10: 28, 20: 58}[_bw]
    assert np.count_nonzero(NGV_LTF_2X[_bw]) == {10: 56, 20: 114}[_bw]
    assert not np.any(NGV_LTF_1X[_bw][1::2])          # only even k (index parity = k parity)

# Table 32-8 N^Tone
NTONE = {"NGV-STF": {10: 12, 20: 24}, "1x": {10: 28, 20: 58}, "2x": {10: 56, 20: 114},
         "2x-rep": {10: 56, 20: 114}, "Data": {10: 56, 20: 114}}


def ngv_bins(vals, bw):
    """Values for tones -NSR..NSR -> DFT bins with the tone rotation of 32.3.7.4."""
    n = nfft(bw)
    k = np.arange(-NSR[bw], NSR[bw] + 1)
    X = np.zeros(n, np.complex128)
    rot = gamma(k) if bw == 20 else 1.0
    X[k % n] = np.asarray(vals) * rot
    return X


def ngv_stf_vals(bw):
    """NGVS_{-28,28} = VHTS_{-28,28} = HTS_{-28,28} (19-19); NGVS_{-58,58} = HTS_{-58,58} (19-20).  Both
    are the L-STF tones of (19-8) per 10 MHz subchannel (shifted by +-32 at 20 MHz)."""
    v = np.zeros(2 * NSR[bw] + 1, np.complex128)
    if bw == 10:
        v[2:2 + 53] = L_STF_26
    else:
        v[np.arange(-26, 27) - 32 + 58] += L_STF_26
        v[np.arange(-26, 27) + 32 + 58] += L_STF_26
    return v


def ltf_segment(bw, ltf, sign=1.0):
    """One NGV-LTF (or midamble) symbol, one stream: A = P = R = 1 (32-24..32-26 with N_SS = 1)."""
    n = nfft(bw)
    F = n // 64
    if ltf == "1x":
        X = ngv_bins(NGV_LTF_1X[bw], bw)
        return time_periodic(X, n, NTONE["1x"][bw], -16 * F, 48 * F, sign)   # GI + first half
    X = ngv_bins(NGV_LTF_2X[bw], bw)
    if ltf == "2x":
        return time_periodic(X, n, NTONE["2x"][bw], -16 * F, 80 * F, sign)
    return time_periodic(X, n, NTONE["2x-rep"][bw], -16 * F, 144 * F, sign)  # GI + 2 x 6.4 us


def pilot_values(bw, n):
    """P_n^k for data symbol n (Equations (32-30)/(32-31)): pilot i carries Psi_{(n+i) mod N}."""
    psi = PSI[bw]
    m = len(psi)
    return psi[(n + np.arange(m)) % m]


def dcm_map(bits, nsd):
    """32.3.9.6: BPSK on the lower N_SD tones, d_{k+N_SD} = d_k exp(j (k + N_SD) pi) on the upper."""
    d = (2.0 * np.asarray(bits, float) - 1.0).astype(np.complex128)
    k = np.arange(nsd)
    return np.concatenate([d, d * np.where((k + nsd) % 2 == 0, 1.0, -1.0)])


def data_symbol_segment(d, bw, n, q=1.0):
    vals = np.zeros(2 * NSR[bw] + 1, np.complex128)
    vals[DATA_SC[bw] + NSR[bw]] = d
    vals[PILOT_SC[bw] + NSR[bw]] = pilot_values(bw, n) * pilot_polarity(n + 4)     # p_{n+4} (32-33)
    F = nfft(bw) // 64
    return time_periodic(ngv_bins(vals, bw), nfft(bw), NTONE["Data"][bw], -16 * F, 80 * F, q)


# ----------------------------------------------------------------------------------------------------
# The PPDU
# ----------------------------------------------------------------------------------------------------


class NgvPpdu:
    """An NGV PPDU.  apep: the A-MPDU pre-EOF padding octets (APEP_LENGTH = len(apep)); fill: the
    function that pads it to PSDU_LENGTH (default ngv_mac.fill_psdu).  Every intermediate is kept."""

    def __init__(self, apep, cfg, fill=None):
        if fill is None:
            from .ngv_mac import fill_psdu as fill
        self.cfg = cfg = cfg.validated()
        self.mp = mp = mcs_params(cfg.bw, cfg.mcs, cfg.nss)
        self.apep_length = len(apep)
        if self.apep_length < 1:
            raise ValueError("APEP_LENGTH 0 is an NGV ranging NDP (not generated here)")
        from .ngv_mac import ampdu_mpdu_lengths, check_mpdu_lengths
        check_mpdu_lengths(ampdu_mpdu_lengths(apep), cfg.mcs, cfg.bw, cfg.nss)   # 9.7.3, Table 31-1
        nsi = ldpc.n_sym_init(self.apep_length, mp["n_dbps"])
        self.lp = lp = ldpc.params(nsi, mp["n_cbps"], mp["n_dbps"], mp["rate"])
        self.psdu = bytes(fill(bytes(apep), lp["psdu_length"]))
        assert len(self.psdu) == lp["psdu_length"]
        self.n_sym = lp["n_sym"]
        self.n_ma = n_midambles(self.n_sym, cfg.midamble)
        self.n_ltf = cfg.nss * (cfg.ltf_rep + 1)               # Table 32-11 (= 1: 1 SS, LTF_REP 0)
        self.txtime = txtime_us(self.n_sym, self.n_ma, cfg.ltf, self.n_ltf)
        if self.txtime > 10968:
            raise ValueError("TXTIME %d us over aPPDUMaxTime 10.968 ms (Table 32-20)" % self.txtime)
        self.l_length = l_length_from_txtime(self.txtime)
        # --- SIG fields
        self.lsig = lsig_bits(3.0, self.l_length)
        self.ngv_sig = ngv_sig_bits(cfg, lp["ldpc_extra"])
        # --- data bits: SERVICE (16 zeros) + PSDU + N_PAD zeros, scrambled
        bits = np.zeros(lp["n_pld"], np.uint8)
        bits[16:16 + 8 * len(self.psdu)] = bytes_to_bits(self.psdu)
        self.data_bits = bits
        self.scrambled = bits ^ scrambler_sequence(cfg.seed, len(bits))
        self.coded = ldpc.encode_ppdu(self.scrambled, lp)
        ncbps = mp["n_cbps"]
        groups = self.coded.reshape(self.n_sym, ncbps)
        if mp["dcm"]:
            self.const = np.array([dcm_map(g, mp["n_sd"]) for g in groups])
        else:
            self.const = qam_map(groups.reshape(-1), mp["n_bpscs"]).reshape(self.n_sym, -1)
        assert self.const.shape[1] == len(DATA_SC[cfg.bw])
        self._build()

    def _build(self):
        cfg = self.cfg
        bw = cfg.bw
        eta = np.sqrt(2.0) if (bw == 10 and cfg.mcs in (0, 15) and cfg.nss == 1) else 1.0   # 32.3.7.3
        self.eta = eta
        tl = Timeline()
        tl.add(lstf_segment(bw, eta), "L-STF")
        tl.add(lltf_segment(bw, eta), "L-LTF")
        lsig_d = encode_sig24(self.lsig)
        sig_d = encode_sig24(self.ngv_sig)
        tl.add(sig_segment(lsig_d, 0, bw), "L-SIG")
        tl.add(sig_segment(lsig_d, 1, bw), "RL-SIG")
        tl.add(sig_segment(sig_d, 2, bw), "NGV-SIG")
        tl.add(sig_segment(sig_d, 3, bw), "RNGV-SIG")
        F = nfft(bw) // 64
        tl.add(time_periodic(ngv_bins(ngv_stf_vals(bw), bw), nfft(bw), NTONE["NGV-STF"][bw], 0,
                             80 * F), "NGV-STF")
        a = ngv_ltf_weights(self.n_ltf)                                 # (32-24)..(32-27), stream 1
        for w in a:
            tl.add(ltf_segment(bw, cfg.ltf, w), "NGV-LTF")
        M = cfg.midamble
        for n in range(self.n_sym):
            q = 1.0 if n < M else pilot_polarity((n - M) // M)          # q_n of Equation (32-32)
            tl.add(data_symbol_segment(self.const[n], bw, n, q), "DATA")
            if (n + 1) % M == 0 and n + 1 < self.n_sym:
                i_ma = (n + 1) // M - 1
                for w in a:                                             # same format as the NGV-LTF
                    tl.add(ltf_segment(bw, cfg.ltf, w * pilot_polarity(i_ma)), "MIDAMBLE")
        self.samples = tl.samples()
        self.marks = tl.marks
        self.fs = 1e6 * bw
        # the on-air length agrees with TXTIME up to the 1x-LTF rounding of Equation (32-42)
        self.duration_us = (len(self.samples) - 1) / self.fs * 1e6

    def info(self):
        c, lp = self.cfg, self.lp
        return {"bw": c.bw, "mcs": c.mcs, "ltf": c.ltf, "midamble": c.midamble, "seed": c.seed,
                "apep_length": self.apep_length, "psdu_length": len(self.psdu), "n_sym": self.n_sym,
                "n_sym_init": lp["n_sym_init"], "n_ma": self.n_ma, "ldpc_extra": lp["ldpc_extra"],
                "n_cw": lp["n_cw"], "l_ldpc": lp["l_ldpc"], "n_shrt": lp["n_shrt"],
                "n_punc": lp["n_punc"], "n_rep": lp["n_rep"], "txtime_us": self.txtime,
                "l_length": self.l_length, "duration_us": self.duration_us,
                "ngv_sig": "".join(str(int(b)) for b in self.ngv_sig),
                "etsi_profile2": etsi_profile2(c.bw, c.mcs, c.ltf, c.midamble, c.nss, c.ltf_rep)}
