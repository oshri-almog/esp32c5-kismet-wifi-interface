# SPDX-License-Identifier: MIT
"""
NGV reference receiver (loopback / test oracle), one receive chain, one spatial stream.

Chain (receive procedure 32.3.14, Figures 32-15/32-16):
  1. timing + CFO on L-STF/L-LTF (or ideal timing), legacy channel estimate from L-LTF;
  2. L-SIG and RL-SIG: RL-SIG detection (the two symbols agree), MRC combining, BCC decoding,
     parity, RATE = 3 Mb/s (32.3.14; any LENGTH: (32-39)/(32-40) take floors, so a LENGTH that is not
     a multiple of 3 still gives a symbol plan);
  3. NGV-SIG + RNGV-SIG combined, BCC decoded, then the checks of 32.3.14 in its order: CRC
     (27.3.11.7.3, L = 13) and Reserved NGV-SIG Indication (FormatViolation), unsupported mode
     (2 spatial streams, or a bandwidth this receiver is not set to: RXSTART with the RXVECTOR, then
     UnsupportedRate, Figure 32-16), PHY Version != 0 (RXSTART with the RXVECTOR, then Filtered),
     then L_LENGTH -> symbol plan (32-39)/(32-40), reported with whether a conformant transmitter
     produces that L_LENGTH / B11 (ngv_phy.rx_plan 'conformant'; not a 32.3.14 check, so not a
     rejection);
  4. NGV-LTF channel estimate (1x: even tones with the 20 MHz tone rotation (32-5) taken out, impulse-
     response fit, rotation put back; 2x; 2x-Repeat: two periods averaged);
  5. data symbols: pilot-based common phase correction (p_{n+4} Psi pattern), zero-forcing
     equalisation, max-log soft demapping (MRC of the two copies for BPSK-DCM), channel re-estimation
     on every midamble (which also removes the p_n midamble randomisation, 32.3.9.9);
  6. symbol count from L_LENGTH (32-39)/(32-40), LDPC parameters (21.3.10.5.4), LDPC min-sum
     decoding, descrambling (seed from the SERVICE bits), PSDU, A-MPDU de-aggregation.

Original code (MIT).
"""

import numpy as np

from . import ldpc
from .common import (bits_to_bytes, deinterleave, descramble, lsig_bits, parse_lsig,
                     pilot_polarity, qam_llr, viterbi_decode)
from .legacy import LegacyFrontEnd, bpsk_llr, gamma, nfft, sync
from .ngv_mac import deaggregate
from .ngv_phy import (DATA_SC, NGV_LTF_1X, NGV_LTF_2X, NSR, NTONE, PILOT_SC, T_LTF_100NS, mcs_params,
                      parse_ngv_sig, pilot_values, rx_plan)


def _plain_bins(vals, bw):
    n = nfft(bw)
    X = np.zeros(n, np.complex128)
    X[np.arange(-NSR[bw], NSR[bw] + 1) % n] = vals
    return X


def _ltf_estimate(x, pos, bw, ltf, bo):
    """Channel estimate for tones -NSR..NSR from one NGV-LTF / midamble symbol starting (GI first) at
    pos.  The estimate includes the tone rotation gamma of 32.3.7.4 (it is divided by the unrotated
    sequence), so data tones equalised with it come out unrotated."""
    n = nfft(bw)
    F = n // 64
    p = pos + 16 * F - bo
    k = np.arange(-NSR[bw], NSR[bw] + 1)
    if ltf == "1x":
        Y = np.fft.fft(x[p:p + n // 2])                          # every other tone
        seq = _plain_bins(NGV_LTF_1X[bw], bw) * ((n // 2) / np.sqrt(NTONE["1x"][bw]))
        ev = k[(k % 2 == 0) & (NGV_LTF_1X[bw][k + NSR[bw]] != 0)]
        # The even tones carry gamma_k H(k).  At 20 MHz gamma (32.3.7.4, Equation (32-5)) is 1 below DC
        # and j from DC up: that 90-degree step makes gamma_k H(k) the transform of a long response, so
        # gamma comes out before the fit and goes back on after it (at 10 MHz gamma = 1, (32-4)).
        rot = gamma(k) if bw == 20 else np.ones(len(k), np.complex128)
        Hev = Y[(ev // 2) % (n // 2)] / seq[ev % n] / rot[ev + NSR[bw]]
        # odd tones: least-squares fit of a channel impulse response (taps -2F-2 .. 20F-1: the GI plus
        # the timing back-off, with margin) to the even tones, evaluated on every tone.  The even tones
        # sample H with period N/2 samples in delay, longer than that span, so the fit is exact for a
        # channel within the GI (tests/test_rx.py).
        taps = np.arange(-2 * F - 2, 16 * F + 4 * F)
        A = np.exp(-2j * np.pi * np.outer(ev, taps) / n)
        h, *_ = np.linalg.lstsq(A, Hev, rcond=None)
        H = (np.exp(-2j * np.pi * np.outer(k, taps) / n) @ h) * rot
        return H
    Y = np.fft.fft(x[p:p + n])
    if ltf == "2x-rep":
        Y = 0.5 * (Y + np.fft.fft(x[p + n:p + 2 * n]))
    seq = _plain_bins(NGV_LTF_2X[bw], bw) * (n / np.sqrt(NTONE[ltf][bw]))
    H = np.zeros(len(k), np.complex128)
    used = NGV_LTF_2X[bw] != 0
    H[used] = Y[k[used] % n] / seq[k[used] % n]
    return H


def rxvector(ns):
    """The RXVECTOR parameters (Table 32-1, FORMAT NGV) that the NGV-SIG ns gives, in Table 32-1's
    encodings: CH_BANDWIDTH CBW10/CBW20, NGV-MCS, NUM_SS 0/1 = one/two streams, MIDAMBLE_PERIODICITY
    0/1/2 = 4/8/16 symbols, NGV_LTF_TYPE 0 = NGV-LTF-2x, 1 = NGV-LTF-1x (or 2x-Repeat with NGV-MCS 15
    at 10 MHz).  RSSI and PSDU_LENGTH are not filled in."""
    return {"FORMAT": "NGV", "CH_BANDWIDTH": "CBW%d" % ns["bw"], "NGV-MCS": ns["mcs"],
            "NUM_SS": ns["nss"] - 1, "MIDAMBLE_PERIODICITY": ns["midamble_code"],
            "NGV_LTF_TYPE": ns["b10"]}


def receive(x, bw, start=None, cfo_hz=None, ldpc_iters=50, backoff=None, return_llr=False):
    """Decode one NGV PPDU in x (complex baseband at 10 MS/s for 10 MHz, 20 MS/s for 20 MHz).

    start: index of the first L-STF sample (ideal timing) or None to synchronise; cfo_hz: known CFO
    (with start given) or None to estimate it.  -> dict with the MPDUs and the decoded fields."""
    x = np.asarray(x, np.complex128)
    fs = 1e6 * bw
    n = nfft(bw)
    F = n // 64
    res = {"ok": False}
    if start is None:
        s = sync(x, bw, fs)
        if s is None:
            res["error"] = "no packet"
            return res
        start, cfo = s["start"], s["cfo_hz"]
    else:
        cfo = 0.0 if cfo_hz is None else cfo_hz
    res["start"], res["cfo_hz"] = int(start), float(cfo)
    if cfo:
        x = x * np.exp(-2j * np.pi * cfo * np.arange(len(x)) / fs)
    fe = LegacyFrontEnd(x, start, bw, backoff)
    bo = fe.bo
    # ---- L-SIG / RL-SIG
    o_l, n_l = fe.symbol(start + 320 * F, 0)
    o_r, n_r = fe.symbol(start + 400 * F, 1)
    corr = sum(np.real(np.vdot(a, b)) for a, b in zip(o_l, o_r))
    norm = np.sqrt(sum(np.vdot(a, a).real for a in o_l) * sum(np.vdot(b, b).real for b in o_r))
    res["rl_sig_corr"] = float(corr / max(norm, 1e-30))
    llr = sum(bpsk_llr(o, q) for o, q in zip(o_l + o_r, n_l + n_r))
    lsig = viterbi_decode(deinterleave(llr, 48, 1), 24)
    ls = parse_lsig(lsig)
    res["l_sig"] = ls
    # 32.3.14: RL-SIG detection, parity, RATE = 3 Mb/s.  No LENGTH check: (32-39)/(32-40) are floors.
    if ls["rate"] != 3.0 or not ls["parity_ok"] or res["rl_sig_corr"] < 0.5:
        res["error"] = "not an NGV preamble (RL-SIG detection/parity/RATE check, 32.3.14)"
        return res
    # ---- NGV-SIG / RNGV-SIG
    o_s, n_s = fe.symbol(start + 480 * F, 2)
    o_rs, n_rs = fe.symbol(start + 560 * F, 3)
    llr = sum(bpsk_llr(o, q) for o, q in zip(o_s + o_rs, n_s + n_rs))
    sig = viterbi_decode(deinterleave(llr, 48, 1), 24)
    ns = parse_ngv_sig(sig)
    res["ngv_sig"] = ns
    # 32.3.14 / Figure 32-16, in that order
    if not ns["crc_ok"]:
        res["error"] = "NGV-SIG CRC"                            # PHY-RXEND.indication(FormatViolation)
        return res
    if ns["reserved"] or not ns["tail_ok"]:
        res["error"] = "Reserved NGV-SIG Indication (32.3.14)"  # PHY-RXEND.indication(FormatViolation)
        return res
    # Unsupported mode (Figure 32-16): PHY-RXSTART.indication(RXVECTOR), then
    # PHY-RXEND.indication(UnsupportedRate)
    if ns["nss"] != 1:
        res["rxvector"] = rxvector(ns)
        res["error"] = "unsupported mode: 2 spatial streams"
        return res
    if ns["bw"] != bw:
        res["rxvector"] = rxvector(ns)
        res["error"] = "unsupported mode: NGV-SIG bandwidth %d MHz, receiver set to %d MHz" % (ns["bw"], bw)
        return res
    if ns["filtered"]:                                          # PHY Version != 0
        res["rxvector"] = rxvector(ns)                          # PHY-RXSTART.indication(RXVECTOR)
        res["error"] = "PHY Version %d: filtered (32.3.14)" % ns["version"]   # PHY-RXEND(Filtered)
        return res
    try:
        plan = rx_plan(ls["length"], ns)              # Table 32-11, 32.3.16, (32-39)/(32-40)
    except ValueError as e:
        res["error"] = "L_LENGTH inconsistent with the NGV-SIG: %s" % e
        return res
    res["ndp"] = plan["ndp"]
    res["plan"] = plan                                # incl. 'conformant' / 'nonconformant' (reported only)
    if plan["ndp"]:
        res["error"] = "NGV ranging NDP (32.3.16): no Data field to decode"
        return res
    ltf, M = ns["ltf"], ns["midamble"]
    mp = mcs_params(bw, ns["mcs"])
    n_sym, n_sym_init, n_ma = plan["n_sym"], plan["n_sym_init"], plan["n_ma"]
    lp = ldpc.params(n_sym_init, mp["n_cbps"], mp["n_dbps"], mp["rate"])
    res.update({"n_sym": n_sym, "n_sym_init": n_sym_init, "n_ma": n_ma, "ldpc": lp})
    if lp["n_sym"] != n_sym or lp["ldpc_extra"] != ns["ldpc_extra"]:
        # Implementation check, not in 32.3.14: B11 disagrees with the LDPC process (Table 32-10 B11,
        # 21.3.10.5.4), so no N_avbits / puncturing plan matches the N_SYM symbols received.
        res["error"] = "symbol count inconsistent with the LDPC parameters"
        return res
    # ---- NGV-LTF and data
    t_ltf = T_LTF_100NS[ltf] * F                                # samples (0.1 us at 10 MS/s = 1)
    ltf_pos = start + 720 * F
    H = _ltf_estimate(x, ltf_pos, bw, ltf, bo)
    data0 = ltf_pos + t_ltf
    kidx = np.arange(-NSR[bw], NSR[bw] + 1)
    dsc = DATA_SC[bw]
    psc = PILOT_SC[bw]
    scale = n / np.sqrt(NTONE["Data"][bw])
    n0_bin = fe.n0_bin
    llrs = []
    eq_syms = []
    for s_i in range(n_sym):
        i_blk = s_i // M
        pos = data0 + s_i * 80 * F + i_blk * t_ltf
        if s_i and s_i % M == 0:
            mpos = data0 + s_i * 80 * F + (i_blk - 1) * t_ltf
            H = _ltf_estimate(x, mpos, bw, ltf, bo)              # midamble (carries p_i)
        p = pos + 16 * F - bo
        Y = np.fft.fft(x[p:p + n])
        Hs = H * scale
        Yk = Y[kidx % n]
        Ye = Yk / np.where(np.abs(Hs) > 0, Hs, 1)
        pw = pilot_values(bw, s_i) * pilot_polarity(s_i + 4)
        pv = Ye[psc + NSR[bw]]
        w = np.abs(Hs[psc + NSR[bw]]) ** 2
        ph = np.angle(np.sum(w * pv * pw))
        Ye = Ye * np.exp(-1j * ph)
        d = Ye[dsc + NSR[bw]]
        n0 = n0_bin / np.maximum(np.abs(Hs[dsc + NSR[bw]]) ** 2, 1e-30)
        eq_syms.append(d)
        if mp["dcm"]:
            nsd = mp["n_sd"]
            kk = np.arange(nsd)
            sgn = np.where((kk + nsd) % 2 == 0, 1.0, -1.0)
            l1 = bpsk_llr(d[:nsd], n0[:nsd])
            l2 = bpsk_llr(d[nsd:] * sgn, n0[nsd:])
            llrs.append(l1 + l2)
        else:
            llrs.append(qam_llr(d, mp["n_bpscs"], n0))
    llr = np.concatenate(llrs)
    bits, ok, cw_ok = ldpc.decode_ppdu(llr, lp, max_iter=ldpc_iters)
    res["ldpc_ok"] = ok
    res["ldpc_cw_ok"] = cw_ok.tolist()
    desc, seed = descramble(bits)
    res["seed"] = seed
    res["service_ok"] = not desc[7:16].any()
    psdu = bits_to_bytes(desc[16:16 + 8 * lp["psdu_length"]])
    res["psdu"] = psdu
    subs = deaggregate(psdu)
    res["subframes"] = subs
    res["mpdus"] = [s["mpdu"] for s in subs]
    res["ok"] = bool(ok and res["service_ok"] and all(s["fcs_ok"] for s in subs) and subs)
    if return_llr:
        res["llr"] = llr
        res["eq_syms"] = np.array(eq_syms)
    return res
