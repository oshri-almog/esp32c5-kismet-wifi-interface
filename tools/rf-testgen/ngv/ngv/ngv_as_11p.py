# SPDX-License-Identifier: MIT
"""
What an 802.11p (clause 17, 10 MHz) receiver makes of an NGV PPDU, and the "NGV signature" a host
can check on the FCS-failed frame such a receiver delivers.

Why it works (IEEE Std 802.11-2024):
- L-SIG of an NGV PPDU says RATE = 3 Mb/s (BPSK, R = 1/2, N_DBPS = 24) and LENGTH = 3 (S - 1) with
  S = (TXTIME - 40) / 8 (32.3.8.5, Equation (32-8)).  An 11p receiver therefore expects
  ceil((16 + 8 LENGTH + 6) / 24) = S data symbols (Equation (17-11)), i.e. the rest of the PPDU.
- Its first three "data symbols" are RL-SIG, NGV-SIG and RNGV-SIG: each a 24-bit block, BCC R = 1/2
  encoded from the zero state and terminated by six zero tail bits, interleaved with the 48-bit
  BPSK interleaver, BPSK on the 48 legacy data tones with pilots p_1, p_2, p_3 (Equations (32-11) to
  (32-13)) - exactly what a clause 17 receiver expects of data symbols 0, 1, 2 at 3 Mb/s (pilots
  p_{n+1}, Equation (17-22)).  Because every block starts and ends in state 0, the receiver's one
  continuous Viterbi decode returns, as its first 72 bits, L-SIG || NGV-SIG || NGV-SIG.
- Those 72 bits are the receiver's *scrambled* stream: bits 0-6 (the "SERVICE scrambler
  initialisation") are L-SIG B0-B6 = R1..R4 = 1101, R = 0, LENGTH bits 0-1, which it loads as the
  descrambler state (17.3.5.5).  The PSDU starts at bit 16, so PSDU octet 0 = L-SIG B16-B23 (LENGTH
  bit 11, parity, tail) descrambled, octets 1-3 = NGV-SIG, octets 4-6 = RNGV-SIG, each descrambled
  with the continuing sequence.  Everything from octet 7 on comes from NGV-STF, NGV-LTF and NGV data
  symbols demodulated as 3 Mb/s BPSK: garbage, and the FCS fails.

The model here runs a complete clause 17 receive chain (synchronisation, L-LTF channel estimate,
pilot phase tracking, soft BPSK demapping, deinterleaving, soft Viterbi, descrambling) over the NGV
waveform: nothing about the later symbols is assumed.

Original code (MIT).
"""

from functools import lru_cache
from math import ceil

import numpy as np

from .common import (LEGACY_RATES, bits_to_bytes, bytes_to_bits, deinterleave, depuncture,
                     descramble, fcs_ok, lsig_bits, parse_lsig, qam_llr, scrambler_sequence,
                     state_after_outputs, viterbi_decode)
from .legacy import LegacyFrontEnd, bpsk_llr, sync
from .ngv_phy import VALID_MCS, parse_ngv_sig, rx_plan


class Rx11p:
    """A clause 17 receiver at 10 MHz channel spacing (10 MS/s complex baseband in)."""

    def __init__(self, traceback=None, terminated=False):
        self.traceback = traceback          # None: ML Viterbi over the packet; D: release after D steps
        self.terminated = terminated        # force the trellis to state 0 at the very end

    def receive(self, x, start=None, cfo_hz=None):
        x = np.asarray(x, np.complex128)
        fs = 10e6
        res = {"ok": False}
        if start is None:
            s = sync(x, 10, fs)
            if s is None:
                res["error"] = "no packet"
                return res
            start, cfo = s["start"], s["cfo_hz"]
        else:
            cfo = 0.0 if cfo_hz is None else cfo_hz
        if cfo:
            x = x * np.exp(-2j * np.pi * cfo * np.arange(len(x)) / fs)
        res["start"], res["cfo_hz"] = int(start), float(cfo)
        fe = LegacyFrontEnd(x, start, 10)
        o, q = fe.symbol(start + 320, 0)
        sig = viterbi_decode(deinterleave(bpsk_llr(o[0], q[0]), 48, 1), 24)
        ls = parse_lsig(sig)
        res["signal"] = ls
        res["signal_bits"] = sig
        if ls["rate"] is None or not ls["parity_ok"] or ls["length"] == 0:
            res["error"] = "SIGNAL invalid"
            return res
        rate = ls["rate"]
        _rb, nbpsc, cr, ncbps, ndbps = LEGACY_RATES[rate]
        L = ls["length"]
        nsym = ceil((16 + 8 * L + 6) / ndbps)
        need = start + 400 + 80 * nsym + 16
        if need > len(x):
            x = np.concatenate([x, np.zeros(need - len(x))])
            fe.x = x
        llr = []
        for n in range(nsym):
            o, q = fe.symbol(start + 400 + 80 * n, n + 1)
            llr.append(deinterleave(qam_llr(o[0], nbpsc, q[0]), ncbps, nbpsc))
        llr = np.concatenate(llr)
        n_info = nsym * ndbps
        mother = depuncture(llr, cr, n_info)
        bits = viterbi_decode(mother, n_info, terminated=self.terminated, traceback=self.traceback)
        desc, seed = descramble(bits)
        psdu = bits_to_bytes(desc[16:16 + 8 * L])
        res.update({"rate": rate, "length": L, "n_sym": nsym, "scrambled_bits": bits, "seed": seed,
                    "psdu": psdu, "fcs_ok": fcs_ok(psdu), "ok": True})
        return res


# ----------------------------------------------------------------------------------------------------
# The 10 MHz view of a 20 MHz NGV PPDU (an 11p receiver tuned to one of its 10 MHz subchannels)
# ----------------------------------------------------------------------------------------------------


def lowpass_taps(n_half=40, cutoff=0.25, beta=8.0):
    """Kaiser-windowed sinc low-pass (cutoff as a fraction of the input sample rate)."""
    t = np.arange(-n_half, n_half + 1)
    h = 2 * cutoff * np.sinc(2 * cutoff * t) * np.kaiser(2 * n_half + 1, beta)
    return h / h.sum()


def subchannel_view(x20, which="lower", fs=20e6):
    """Mix the chosen 10 MHz subchannel of a 20 MS/s signal to DC, low-pass and decimate to 10 MS/s.
    The lower subchannel of a 20 MHz NGV PPDU is centred at -5 MHz (K_shift = +32 tones)."""
    f = 5e6 if which == "lower" else -5e6
    n = np.arange(len(x20))
    y = np.asarray(x20) * np.exp(2j * np.pi * f * n / fs)
    h = lowpass_taps()
    y = np.convolve(y, h)[len(h) // 2:len(h) // 2 + len(y)]
    return y[0::2]


# ----------------------------------------------------------------------------------------------------
# Analytic prefix and the NGV signature
# ----------------------------------------------------------------------------------------------------


def predicted_prefix(l_length, ngv_sig_bits):
    """The first 7 PSDU octets a clause 17 receiver delivers for an NGV PPDU with this L-SIG LENGTH and
    NGV-SIG (bit-exact when it decodes the three SIG symbols without error)."""
    lsig = lsig_bits(3.0, l_length)
    stream = np.concatenate([lsig, ngv_sig_bits, ngv_sig_bits]).astype(np.uint8)   # 72 scrambled bits
    desc, _ = descramble(stream)
    return bits_to_bytes(desc[16:72])


@lru_cache(maxsize=4096)
def _prefix_descrambler(l_length):
    """(L-SIG bits, the descrambler sequence over stream bits 16..71) of a 3 Mb/s frame of this LENGTH:
    the receiver loads L-SIG B0-B6 as its descrambler state (17.3.5.5)."""
    lsig = lsig_bits(3.0, l_length)
    seq = scrambler_sequence(state_after_outputs(lsig[:7]), 72 - 7)       # stream bits 7..71
    return lsig, seq[16 - 7:72 - 7]


def ngv_signature(psdu, rate_mbps=None, strict=False, require_conformant=True):
    """Check whether an FCS-failed frame from an 802.11p receiver is an NGV PPDU seen through its
    legacy preamble.  psdu: all LENGTH octets the receiver delivered (FCS included).  rate_mbps: the
    reported legacy rate, if known (must be 3).

    Checked (with s = the receiver's descrambler sequence, known from LENGTH alone):
      LENGTH = 0 mod 3 (Equation (32-8) always gives a multiple of 3; a design choice of the signature,
                         not a 32.3.14 receiver check), LENGTH >= 7;
      octet 0 xor s = L-SIG B16-B23 (LENGTH bit 11, even parity, six zero tail bits);
      octets 1-3 xor s = NGV-SIG: CRC (27.3.11.7.3, L = 13), tail = 0, and a Clause 32 mode of operation
                         with PHY Version 0 (parse_ngv_sig 'valid': not a Reserved NGV-SIG Indication
                         and not 'filtered', 32.3.14).  PHY Version 1-3 words are dropped by design:
                         no later NGV PHY version is defined, and accepting them would make the
                         accepted NGV-SIG word set, and so the false-positive bound, four times larger;
      octets 4-5 xor s = octets 1-2 xor s (RNGV-SIG = NGV-SIG, B0-B15);
      octet 6 xor s = octet 3 xor s (RNGV-SIG B16-B23) only when strict: those are the last bits
                         before the NGV-STF, the ones a Viterbi decoder gets wrong first at low SNR;
      LENGTH fits the NGV-SIG (ngv_phy.rx_plan): N_NGV-LTF = N_SS x (LTF_REP + 1) (Table 32-11); an
                         NGV ranging NDP (32.3.16: B12 = 1, or B12 = 0 with no room for data) must have
                         exactly the NDP length, a data PPDU N_SYM >= 1 from Equations (32-39)/(32-40);
      and, unless require_conformant=False, a conformant transmitter can produce the pair
                         (ngv_phy.data_plan_conformance): B11 = the LDPC extra-symbol outcome for
                         N_SYM,init (Table 32-10, 21.3.10.5.4), LENGTH = (32-8) of TXTIME (32-42) with
                         N_MA = floor((N_SYM - 1)/M) (32-36), APEP_LENGTH >= 1.  More than half of the
                         pairs the plain LENGTH test lets through are impossible (README section 4).
                         With require_conformant=False they are accepted and reported 'conformant':
                         False (for tolerance toward a non-conformant transmitter).
    -> None, or a dict with the NGV-SIG fields (incl. nss, n_ltf), 'ndp', N_SYM, N_MA, TXTIME,
    'conformant', 'nonconformant' (the rules broken) and 'octet6_ok'."""
    L = len(psdu)
    if rate_mbps is not None and abs(float(rate_mbps) - 3.0) > 1e-6:
        return None
    if L < 7 or L % 3 or L > 4095:
        return None
    lsig, seq = _prefix_descrambler(L)
    rx = bytes_to_bits(bytes(psdu[:7]))                   # descrambled stream bits 16..71
    stream = rx ^ seq                                     # re-scrambled = the decoded coded-stream bits
    if not np.array_equal(stream[0:8], lsig[16:24]):     # LENGTH bit 11, parity, 6 tail zeros
        return None
    sig, rsig = stream[8:32], stream[32:56]
    if not np.array_equal(sig[:16], rsig[:16]):           # NGV-SIG == RNGV-SIG (B0-B15)
        return None
    octet6_ok = bool(np.array_equal(sig[16:], rsig[16:]))
    if strict and not octet6_ok:
        return None
    f = parse_ngv_sig(sig)
    if not f["valid"]:                                    # CRC, tail, a Clause 32 mode
        return None
    try:
        plan = rx_plan(L, f)
    except ValueError:
        return None
    if require_conformant and not plan["conformant"]:
        return None
    f["l_length"] = L
    f.update(plan)
    f["txtime_us"] = (L + 3) // 3 * 8 + 40
    f["octet6_ok"] = octet6_ok
    return f


def valid_ngv_sig_words():
    """The 24-bit NGV-SIG words parse_ngv_sig accepts, enumerated over the 2^14 values of B0-B13 (the CRC
    and the zero tail then follow) -> list of bit arrays."""
    from .common import crc8_ht
    out = []
    for v in range(1 << 14):
        b = [(v >> i) & 1 for i in range(14)]
        bits = np.array(b + crc8_ht(b)[:4] + [0] * 6, np.uint8)
        if parse_ngv_sig(bits)["valid"]:
            out.append(bits)
    return out


def conformant_lengths(f):
    """The L_LENGTH values a conformant transmitter produces with the valid NGV-SIG f (parse_ngv_sig),
    built forward from the transmitter equations - the reverse direction of rx_plan: an NGV ranging NDP
    (32.3.16; B12 = 1, or the NGV-MCS 0 / 2x / B11 = 0 word with B12 = 0) has ndp_l_length(N_NGV-LTF);
    a data PPDU, for every N_SYM,init with APEP_LENGTH >= 1 possible and an LDPC extra-symbol outcome
    equal to B11 (21.3.10.5.4), N_SYM (19-41), N_MA (32-36), TXTIME (32-42) <= aPPDUMaxTime, then (32-8)."""
    from .ngv_phy import (_ldpc_outcome, l_length_from_txtime, mcs_params, n_midambles, ndp_l_length,
                          txtime_us)
    n_ltf = f["nss"] * (f["ltf_rep"] + 1)
    if f["ltf_rep"]:
        return {ndp_l_length(n_ltf)}
    out = set()
    if f["mcs"] == 0 and f["b10"] == 0 and f["ldpc_extra"] == 0:
        out.add(ndp_l_length(n_ltf))
    mp = mcs_params(f["bw"], f["mcs"], f["nss"])
    nsi = 0
    while True:
        nsi += 1
        extra, n_sym, psdu_length = _ldpc_outcome(nsi, mp["n_cbps"], mp["n_dbps"], mp["rate"])
        tx = txtime_us(n_sym, n_midambles(n_sym, f["midamble"]), f["ltf"], n_ltf)
        if tx > 10968:                       # N_SYM and TXTIME never decrease with N_SYM,init
            return out
        if psdu_length >= 1 and extra == f["ldpc_extra"]:
            out.add(l_length_from_txtime(tx))


@lru_cache(maxsize=1)
def accepted_words_per_length():
    """{L_LENGTH: number of the 372 valid NGV-SIG words a conformant transmitter sends with it}, for
    every L_LENGTH = 0 mod 3 from 9 to 4095 (forward construction, conformant_lengths).  With the
    default require_conformant=True these are exactly the words ngv_signature accepts at that LENGTH
    (tests/test_as11p.py checks it through ngv_signature)."""
    count = {L: 0 for L in range(9, 4096, 3)}
    for w in valid_ngv_sig_words():
        for L in conformant_lengths(parse_ngv_sig(w)):
            count[L] += 1
    return count


def signature_false_positive():
    """Probability that the 7 octets of a random FCS-failed 3 Mb/s frame with LENGTH = 0 mod 3 pass
    ngv_signature (default, require_conformant=True): octet 0 (8 bits) fixed by LENGTH, the NGV-SIG =
    RNGV-SIG equality (16 bits relaxed, 24 strict), and the share of 24-bit words accepted at that
    LENGTH.  p_false_positive uses the largest per-LENGTH count (a bound at every LENGTH);
    p_false_positive_mean the mean over LENGTH 9..4095; p_false_positive_any_length the
    looser bound from all 372 valid words (what a LENGTH-blind check would give)."""
    words = valid_ngv_sig_words()
    valid = len(words)
    ndp = sum(1 for w in words if w[12])
    per_len = accepted_words_per_length()
    a_max = max(per_len.values())
    a_mean = float(np.mean(list(per_len.values())))
    frame = (2.0 ** -8) * (2.0 ** -16)            # octet 0 and the relaxed repetition
    p_relaxed = frame * a_max / float(1 << 24)
    p_strict = p_relaxed * 2.0 ** -8
    return {"valid_ngv_sig_words": valid, "data_words": valid - ndp, "ndp_rep_words": ndp,
            "p_valid_sig": valid / float(1 << 24),
            "accepted_max_per_length": a_max,
            "accepted_max_at": [L for L, n in per_len.items() if n == a_max],
            "accepted_mean_per_length": a_mean,
            "p_false_positive": p_relaxed, "bits_equivalent": float(-np.log2(p_relaxed)),
            "p_false_positive_strict": p_strict, "bits_equivalent_strict": float(-np.log2(p_strict)),
            "p_false_positive_mean": frame * a_mean / float(1 << 24),
            "p_false_positive_any_length": frame * valid / float(1 << 24)}
