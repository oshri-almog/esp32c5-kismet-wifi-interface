# NGV (IEEE 802.11bd) test tools: generator, reference receiver, 802.11p view

Python 3 + numpy, MIT licensed, written from IEEE Std 802.11-2024 (which includes 802.11bd-2022 as
clause 31 (MAC) and clause 32 (PHY)) and ETSI EN 303 797 V2.1.1.  No code is copied from GPL projects;
gr-ieee802-11 is only run as an external program to check the results.  Every tool here only writes
files: nothing transmits.

```
ngv/ngv/common.py       bits, scrambler, BCC + soft Viterbi, 48-bit interleaver, BPSK..256-QAM map and
                        max-log demap, pilot polarity, L-STF/L-LTF, L-SIG bits, HT CRC-8, FCS
ngv/ngv/ldpc_tables.py  Annex F matrix prototypes (numbers only)
ngv/ngv/ldpc.py         the 12 LDPC codes, encoder, min-sum decoder, PPDU encoding process
ngv/ngv/legacy.py       legacy preamble, clause 17 (NON_NGV_10) transmitter, sync/channel-estimate/
                        SIG-symbol receive functions
ngv/ngv/ngv_phy.py      NGV PPDU transmitter (clause 32), NGV-SIG parse/validity, rx_plan (Table 32-11,
                        32.3.16, (32-39)/(32-40))
ngv/ngv/ngv_mac.py      MPDUs (QoS Data / No Ack + EPD, LLC-SNAP, Duration/ID), A-MPDU content rules,
                        Table 31-1, A-MPDU delimiter, A-MPDU, de-aggregation, the ITS vectors
ngv/ngv/ngv_rx.py       NGV reference receiver
ngv/ngv/ngv_as_11p.py   clause 17 receiver over NGV waveforms, analytic prefix, NGV signature
ngv/ngv/iqio.py         cs8 / c16 + txt / cf32 writers, pcap/radiotap, 2x resampling, AWGN/CFO/TDL
ngv/tests/              unittest suites (run_tests.py counts cases, writes results.json)
ngv/tools/make_outputs.py      builds everything in the --out folder (OUT below)
ngv/tools/gr_oracle_check.py   input/compare for the gr-ieee802-11 cross-check
ngv/tools/gr_oracle_rx.py      runs gr-ieee802-11 (in the GNU Radio container) with decode_mac debug
ngv/tools/gr_check_iqfile.py   cuts a generated .cs8 for gr-ieee802-11 and compares its output
OUT                     (make_outputs.py --out, a local folder outside the repository) pcaps, IQ
                        files, JSON sidecars, manifest.json (sizes, md5s)
../vectors/ngv/         ngv_as_11p.pcap/.json and ngv_capable_flag.pcap/.json, as make_outputs.py
                        writes them (../test_vectors.py checks that they regenerate byte for byte)
```

In this repository the folder is `tools/rf-testgen/ngv/`.  The text below also cites the evidence of
the three review rounds (2026-11-23) under `work/` (`work/rv1fix/`, `work/rv2fix/`, `work/rv3fix/`,
`work/gr/`) and `review/r3fix/`: scripts, logs and JSON of the development, which are not in the
repository.  `out/` in the text is the folder given to `make_outputs.py --out`.

**Playing the IQ files through a HackRF: follow the wiki page Guide-Cabled-RF-Test**
(`docs/wiki/Guide-Cabled-RF-Test.md`): safety checklist S1-S8 before every transmit, cabled only,
`hackrf_biast -R -t off -o off -b 0` once per session, `-x 0 -a 0 -p 0` and `-n` in every command,
30 dB of attenuation at 5.9 GHz and never below 30 dB, and a USB rate of 2 x the sample rate in MB/s.
Section 6 has the commands.

Run the tests: `python tests/run_tests.py` (about 4-7 minutes; test_independent and test_loopback
take most of it; set `NGV_OUT` and `NGV_TAVILDAR_H` for the full count, section 5).  Rebuild the
files into a local folder outside the repository (about 18 GB; about 6 GB with `--no-c16`, which
leaves out the Mayhem twins that Mayhem cannot play):
`python tools/make_outputs.py --seconds 30 --out C:/hwtest/ngv`.  For a host that cannot feed
hackrf_transfer 40 MB/s, `--fs 12.5e6 --out C:/hwtest/ngv12p5` writes the 10 MHz files at 12.5 MS/s
(section 6).

## 1. NGV PHY transmitter (ngv_phy.py) - clause 32

Single spatial stream, one transmit chain (so every cyclic shift of Tables 21-10/21-11 is 0 and
Q_k = 1).  10 MHz: 64-point DFT at 10 MS/s; 20 MHz: 128-point DFT at 20 MS/s; 156.25 kHz spacing,
T_SYM 8 us, T_GI 1.6 us (Table 32-6).

| Block | What is generated | Reference |
|---|---|---|
| Field order, durations | L-STF 16, L-LTF 16, L-SIG 8, RL-SIG 8, NGV-SIG 8, RNGV-SIG 8, NGV-STF 8 us, NGV-LTF (1x 4.8, 2x 8, 2x-Repeat 14.4 us), Data + midambles | 32.3.2 Fig. 32-5, Table 32-6, Fig. 32-8 |
| Field normalisation | 1/sqrt(N_tone) per field, N_tone of Table 32-8 (12/52/52/52/52/52/12/28,56,56/56 at 10 MHz; x2 / 114 at 20 MHz) | Eq. (32-3), Table 32-8 |
| L-STF, L-LTF | (19-8)/(19-11) on tones -26..26 per 10 MHz subchannel, K_shift = +-32 at 20 MHz, eta = sqrt(2) for NGV-MCS 0 and 15 with 1 SS at 10 MHz | 32.3.8.3, 32.3.8.4, (32-6), (32-7), 32.3.7.3 |
| Tone rotation | 20 MHz: x1 for k < 0, xj for k >= 0, on every field (pinned bin by bin on L-STF, L-SIG..RNGV-SIG pilots, NGV-STF, NGV-LTF, data pilots: tests/test_tx_structure.py) | 32.3.7.4 (32-4), (32-5) |
| L-SIG | RATE = 1101 (3 Mb/s, 10 MHz column of Table 17-6), LENGTH = (TXTIME - 40)/8 x 3 - 3, parity, tail; BCC 1/2, 48-bit interleaver, BPSK, pilots P_k x p_0 | 32.3.8.5, (32-8), (32-9), (32-10) |
| RL-SIG | the L-SIG data tones again, pilots p_1 | 32.3.8.6 (32-11) |
| NGV-SIG | Table 32-10: B0-B1 version 0, B2 BW, B3-B6 NGV-MCS, B7 N_SS, B8-B9 midamble (0/1/2 = 4/8/16), B10 LTF format (2x = 0, 1x = 1, reserved 1 with 2x-Repeat), B11 LDPC extra symbol, B12 LTF repetition (0), B13 reserved 1, B14-B17 CRC, B18-B23 tail; BCC 1/2, BPSK, pilots p_2 | 32.3.8.7, Table 32-10, (32-12) |
| NGV-SIG CRC | HT-SIG CRC-8 (G = D^8 + D^2 + D + 1, preset ones, inverted) over B0-B13, first four output bits (c7..c4) | 27.3.11.7.3 with L = 13, 19.3.9.4.4 Fig. 19-8 |
| RNGV-SIG | the NGV-SIG data tones again, pilots p_3 | 32.3.8.8 (32-13) |
| NGV-STF | VHT-STF 20/40 MHz = HT-STF (19-19)/(19-20) = the L-STF tones per subchannel, times gamma_k; 8 us, period 1.6 us | 32.3.8.9 (32-14)..(32-16) |
| NGV-LTF | 1x (32-20)/(32-22) every other tone, first half of the 6.4 us symbol; 2x (32-21)/(32-23) = VHT-LTF; 2x-Repeat = 2x body twice + one 1.6 us GI; N_NGV-LTF = N_SS x (LTF_REP + 1) = 1 here; symbol n weighted by row 1 of P_NGV-LTF = [P2x2 P2x2] = (1, -1, 1, -1) (R = P on the pilots), i.e. 1 for the single symbol; sequences pinned to the PDF in tests/test_constants.py | 32.3.8.10, (32-17)..(32-27), (19-27), Table 32-11 |
| 2x-Repeat rule | used for 10 MHz NGV-MCS 15 with 1 SS (and only then) | 32.3.8.10, Table 32-1 NOTE |
| SERVICE, padding | 16 zero bits; N_PAD = N_SYM,init N_DBPS - 8 PSDU_LENGTH - 16 (0..7) zero bits | 32.3.9.1 (32-28), 32.3.9.2 Table 32-12 |
| Scrambler | x^7 + x^4 + 1, nonzero seed (random per burst in the IQ files) | 32.3.9.3 -> 17.3.5.5 |
| LDPC | VHT SU process with m_STBC = 1: N_SYM,init (21-62), N_pld (21-61), N_avbits (21-63), Table 19-16, shortening (19-37), puncturing (19-38)..(19-40) and the extra-symbol rule, repetition (19-42), Fig. 19-13, codewords in order (19.3.11.7.6) | 32.3.9.4 -> 21.3.10.5.4 -> 19.3.11.7.5 |
| Stream parser | one stream: identity | 32.3.9.5 -> 21.3.10.6 |
| Constellations | BPSK..64-QAM (17.3.5.8), 256-QAM (21.3.10.9, Fig. 21-24..27), K_MOD 1, 1/sqrt2, 1/sqrt10, 1/sqrt42, 1/sqrt170 | 32.3.9.6 |
| BPSK-DCM | NGV-MCS 15: N_SD = 26 (10 MHz) / 54 (20 MHz); d_{k+N_SD} = d_k exp(j(k+N_SD)pi) | 32.3.5, 32.3.9.6, Tables 32-21, 32-23 |
| LDPC tone mapper | none (see open point 7) | Fig. 32-7, (32-34), (32-35) |
| Tone mapping | data tones in increasing k: 10 MHz -28..28 without 0, +-8, +-22; 20 MHz +-2..+-58 without +-12, +-26, +-54 | (32-34), (32-35) |
| Pilots | 10 MHz {-22,-8,8,22} = Psi_{(n+i) mod 4} (1,1,1,-1); 20 MHz {-54,-26,-12,12,26,54} = Psi_{(n+i) mod 6} (1,1,1,-1,-1,1); times p_{n+4} | 32.3.9.7 (32-30), (32-31), Tables 19-19/19-20, (32-33) |
| Midambles | after every M data symbols if more follow, N_MA = floor((N_SYM - 1)/M); same format as the NGV-LTF; midamble i and the M symbols after it multiplied by p_i | 32.3.9.9 (32-36), (32-32), Fig. 32-12 |
| TXTIME | 40 + 4 x 8 + 8 N_SYM + 8 ceil((N_LTF T_LTF (1 + N_MA))/8) us | 32.4.3 (32-42) |
| Windowing | the 17.3.2.5 example window with a one-sample transition: each field one sample longer, edge samples x0.5, one-sample overlap | (32-3) w_T, 17.3.2.5 |
| Packet extension | none exists in clause 32 | - |

The PSDU is always an A-MPDU (9.7.3: FORMAT = NGV).  `NgvPpdu(apep, cfg)` takes the A-MPDU pre-EOF
padding (its length is APEP_LENGTH), walks it subframe by subframe (anything else raises), rejects
any MPDU longer than Table 31-1 allows for its NGV-MCS/BW/N_SS (31.2.3), computes PSDU_LENGTH =
floor((N_SYM,init N_DBPS - 16)/8) (32-43) and fills the PSDU with `ngv_mac.fill_psdu`.
`NgvConfig.ltf_rep` must be 0: B12 = 1 is only for an NGV ranging NDP (Table 32-10, 32.3.16), which
has no Data field and is not generated.

`legacy.LegacyPpdu` is the clause 17 transmitter for FORMAT = NON_NGV_10 (32.2.5): any 10 MHz rate,
BCC with puncturing, SIGNAL + data, pilots p_0, p_{n+1}.

## 2. MAC (ngv_mac.py)

* MPDU delimiter (9.7.1 Fig. 9-1329, Table 9-659): B0 EOF/Tag, B1 reserved, B2-B3 MPDU Length High,
  B4-B15 MPDU Length Low (Fig. 9-1330; length = low + 4096 high), B16-B23 CRC-8 of B0-B15 (9.7.2,
  Fig. 9-1332, c7 at B16), B24-B31 0x4E.  The zero-length delimiter comes out as `00 00 14 4E`.
* A-MPDU pre-EOF padding: one subframe per MPDU, nonfinal ones padded to 4 octets, the final one not
  (9.7.1); zero-length delimiters keep >= ceil(2 us x rate / 8) octets between MPDU starts (31.2.3 +
  (10-12)).  Then filled to PSDU_LENGTH as VHT/HE do (see open point 2).
* De-aggregation: scan of 4-octet boundaries, CRC + signature, as in Annex O.2.
* NGV MPDU (`ngv_mpdu`): the repository's ITS frames (tools/fake_board.py: CAM, DENM, signed CAM) as
  **QoS Data** frames with LLC/SNAP replaced by EPD, i.e. EtherType 0x8947 right after the MAC header
  (ETSI EN 303 797 cl. 4.5; also 802.11-2024 E.2.3/E.2.4).  Why QoS Data: a group-addressed NGV
  A-MPDU solicits no response, so it is in the "Data Enabled No Immediate Response" context of Table
  9-660, and Table 9-662 permits only QoS Data frames with a TID that has no block ack agreement, Ack
  Policy No Ack and A-MSDU Present = 0 (plus Action No Ack and HE-only frames).  QoS Control (Table
  9-10): TID, B4 = 0, Ack Policy B5-B6 = No Ack (Table 9-13: B5 = 1, B6 = 0), A-MSDU Present 0, B8-B15 0;
  so the header is 26 octets, Frame Control `88 00`, Duration/ID 0.  TID = a UP of the AC that the
  GeoNetworking traffic class selects (TC 0/1/2/3 = AC_VO/VI/BE/BK, UP 6/5/3/1; see open point 15):
  CAM (TC 2) -> TID 3, DENM (TC 1) -> TID 5; the signed CAM already is QoS Data, TID 3, No Ack.
* A-MPDU contents (`check_ngv_mpdus`, run by `build_ampdu`): QoS Data / No Ack / A-MSDU Present 0
  (Table 9-662), one RA, one TA and one Duration/ID for all MPDUs (9.7.3), TIDs of one AC (10.23.2.8:
  frames pending in other ACs shall not be transmitted in the TXOP; Table 10-1 maps UP to AC), group
  addressed (the only context modelled).  So CAMs (AC_BE) and DENMs (AC_VI) never share an A-MPDU.
* Station identity: `its_frame(kind, mac, ...)` writes the station's MAC into the 802.11 TA and the
  GeoNetworking source address (GN_ADDR MID: CAM offset 46, DENM offset 50; a DENM also gets GN
  sequence number = seq).  The signed CAM's GN header is inside its IEEE 1609.2 signature, so it keeps
  its own address fe:38:4c:e0:b8:90 (CAM station ID 0x4CE0B890) and is only ever sent by that
  station ("S").
* NON_NGV_10 MPDU from an NGV station: LLC/SNAP kept, Duration/ID = 2 (31.2.1: group-addressed frame
  in a non-NGV PPDU); a plain 802.11p station: Duration/ID = 0.
* Table 31-1 maximum MPDU lengths (`max_mpdu_length`) are enforced: `build_ampdu(..., bw=, mcs=)` and
  `NgvPpdu` raise for a longer MPDU (31.2.3 "shall not transmit").

## 3. Reference receiver (ngv_rx.py)

`receive(x, bw, start=None)` -> dict with `mpdus`, `ngv_sig` (all Table 32-10 fields), `l_sig`,
`seed`, LDPC parameters, `ok`.

1. Timing: L-STF autocorrelation (lag 1.6 us) for detection and coarse CFO, L-LTF cross-correlation
   for the symbol timing, fine CFO from the two L-LTF periods (or ideal timing with `start=`).
2. Legacy channel estimate from L-LTF (per 10 MHz subchannel, tone rotation included), noise
   variance from the difference of the two L-LTF periods.
3. L-SIG + RL-SIG: RL-SIG detection (correlation of the two symbols), MRC of their LLRs (and of
   both 20 MHz halves), Viterbi, parity, RATE = 3 Mb/s: the checks of 32.3.14.  There is no LENGTH
   check: (32-39)/(32-40) take floors of (L_LENGTH + 3) x 8 / 3, so a LENGTH that is not a multiple of
   3 still gives a symbol plan, and a PPDU sent with, say, LENGTH 49 instead of 48 decodes
   (tests/test_rx.py).  (Until round 3 the receiver also required LENGTH mod 3 = 0 and cited 32.3.14
   for it; 32.3.14 has no such check.  The NGV signature, section 4, keeps LENGTH mod 3 = 0 as its own
   design choice: (32-8) always gives a multiple of 3.)
4. NGV-SIG + RNGV-SIG: MRC, Viterbi, then the checks of 32.3.14 / Figure 32-16 in that order:
   CRC (error "NGV-SIG CRC", FormatViolation); Reserved NGV-SIG Indication (`parse_ngv_sig`
   `reserved`: a field combination that is not a Clause 32 mode, FormatViolation); unsupported mode
   (2 SS, or a bandwidth the receiver is not set to): `rxvector` then the error "unsupported mode: ..."
   (Figure 32-16: PHY-RXSTART.indication(RXVECTOR), then PHY-RXEND.indication(UnsupportedRate)); then
   the PHY Version: B0-B1 != 0 (`filtered`) returns `rxvector` (the Table 32-1 RXVECTOR parameters the
   NGV-SIG gives: FORMAT, CH_BANDWIDTH, NGV-MCS, NUM_SS, MIDAMBLE_PERIODICITY, NGV_LTF_TYPE; i.e.
   PHY-RXSTART.indication) and the error "PHY Version n: filtered (32.3.14)"
   (PHY-RXEND.indication(Filtered)).  32.3.14 places the version check after the SIG fields are found
   valid and supported, so a word that is both reserved and of another version is reported as the
   Reserved Indication (open point 17).
5. `ngv_phy.rx_plan`: N_NGV-LTF = N_SS x (LTF_REP + 1) (Table 32-11); an NGV ranging NDP (B12 = 1, or
   an NGV-MCS 0 / 2x NGV-SIG whose L_LENGTH leaves no data symbol) is reported (`ndp`) and not
   decoded; else N_SYM, N_MA from L_LENGTH (32-39)/(32-40) with that N_NGV-LTF (32.3.14 counts the
   Data field symbols after the PHY Version check); LDPC parameters (21.3.10.5.4).  `res["plan"]`
   also says whether a conformant transmitter produces that (NGV-SIG, L_LENGTH) pair (`conformant`,
   `nonconformant`: B11 against the LDPC process, L_LENGTH against (32-36)/(32-42)/(32-8); see
   section 4).  That is reported, not enforced: 32.3.14 does not check it.  The one check kept beyond
   32.3.14 is an implementation check: B11 must agree with the LDPC process for N_SYM,init, or no
   N_avbits / puncturing plan fits the N_SYM symbols received ("symbol count inconsistent with the
   LDPC parameters").
6. NGV-LTF channel estimate (`_ltf_estimate`, also used for every midamble): 2x direct; 2x-Repeat
   averaged over its two periods; 1x on the even tones, then a least-squares fit of an impulse
   response no longer than the GI (+ back-off) evaluated on every tone (linear interpolation was not
   good enough for 256-QAM in a 700 ns delay spread).  At 20 MHz the even tones carry gamma_k H(k)
   with the tone rotation of (32-5) (1 below DC, j from DC up); that 90-degree step is not a short
   response, so gamma is divided out before the fit and multiplied back after it.  The estimate is
   then exact for any channel within the GI, for every BW and LTF format (tests/test_rx.py: error
   < 1e-9; before the round-2 fix the 20 MHz 1x estimate was off by up to 0.10 on a flat channel,
   -32 dB RMS, and 0.17 / -29 dB in multipath, work/rv2fix/est_error.json - about the 256-QAM EVM
   limit; 20 MHz NGV-MCS 9 1x at 26 dB AWGN now decodes 30/30, as 2x does, work/rv2fix/
   per_1x_26db.json).
7. Per data symbol: common phase from the pilots (pattern and p_{n+4}), zero-forcing, max-log LLRs
   (per-tone SNR weighting); BPSK-DCM: LLR(d_k) + LLR(d_{k+N_SD} exp(-j(k+N_SD)pi)).
8. Midambles: a fresh channel estimate from every midamble; it carries the p_i of the
   randomisation, and so do the data symbols after it, so equalising with it removes it.
9. LDPC: undo repetition (add LLRs), punctured parity = 0, shortened = known zero, normalised
   min-sum (alpha 0.75, <= 50 iterations, early stop on the syndrome); descramble with the seed
   recovered from SERVICE B0-B6; check SERVICE B7-B15 = 0; de-aggregate; FCS.

## 4. What an 802.11p receiver makes of an NGV PPDU (ngv_as_11p.py)

### Why the first octets are deterministic

* L-SIG says 3 Mb/s and LENGTH = 3(S - 1), S = (TXTIME - 40)/8, so a clause 17 receiver expects
  ceil((16 + 8 LENGTH + 6)/24) = S data symbols: exactly the rest of the PPDU (17.3.5.4 (17-11)).
* Its data symbols 0, 1, 2 are RL-SIG, NGV-SIG, RNGV-SIG.  Each is a 24-bit block BCC-coded from
  state 0 and terminated by 6 zero tail bits, interleaved with the 48-bit BPSK interleaver, with
  pilots p_1, p_2, p_3 - exactly a 3 Mb/s data symbol n with pilots p_{n+1}.  Because each block
  starts and ends in state 0 ("BCC continuity"), one continuous Viterbi over the packet returns
  L-SIG || NGV-SIG || NGV-SIG as its first 72 bits.
* Those are the receiver's scrambled stream.  Its first 7 bits (scrambled SERVICE B0-B6) are L-SIG
  B0-B6 = 1101 0 L0 L1, which the receiver loads as its descrambler state (17.3.5.5).  So the
  descrambler sequence s is fixed by LENGTH alone, and the PSDU it delivers starts with
  octet 0 = L-SIG B16-B23 xor s (LENGTH bit 11, parity, 6 zeros), octets 1-3 = NGV-SIG xor s,
  octets 4-6 = RNGV-SIG xor s (each with its own part of s).
* Octets 7 .. LENGTH-1 come from NGV-STF, NGV-LTF and NGV data demodulated as 3 Mb/s BPSK:
  receiver-specific garbage; the FCS fails.

`Rx11p` runs a complete clause 17 chain over the waveform (sync, L-LTF estimate, pilot phase
tracking with p_{n+1}, soft BPSK, deinterleaving, soft Viterbi (ML, or a hardware-like sliding window
with traceback 32/64), descrambling).  `subchannel_view` gives the 10 MHz view of one half of a
20 MHz PPDU.  `predicted_prefix(L_LENGTH, ngv_sig_bits)` gives the 7 octets analytically.

### The NGV signature (`ngv_signature(psdu, rate_mbps=None, strict=False, require_conformant=True)`)

On a frame that an 802.11p receiver delivered with a failed FCS, all LENGTH octets (FCS included):

1. rate 3 Mb/s if the rate is known; LENGTH >= 7 and LENGTH mod 3 = 0 (a design choice of the
   signature: (32-8) always gives a multiple of 3; a 32.3.14 receiver does not check it);
2. build the L-SIG bits for (3 Mb/s, LENGTH); the descrambler state is L-SIG B0-B6 read as
   state = b0<<6 | b1<<5 | ... | b6 (x7..x1); generate s for stream bits 7..71;
3. t = bits(octets 0-6, LSB first) xor s[stream bits 16..71] (the re-scrambled stream bits 16..71);
4. t[0:8] must equal L-SIG B16-B23 (LENGTH bit 11, parity, 000000);
5. t[8:24] must equal t[32:48] (NGV-SIG B0-B15 = RNGV-SIG B0-B15);
   strict mode also t[24:32] = t[48:56] (B16-B23, octet 6);
6. NGV-SIG = t[8:32]: CRC over B0-B13 = B14-B17, tail B18-B23 = 0, a Clause 32 mode of operation,
   i.e. not a Reserved NGV-SIG Indication (32.3.14): B13 = 1, midamble code != 3, NGV-MCS valid for
   the bandwidth (10 MHz: 0-8, 15; 20 MHz: 0-9, 15; 15 not with 2 SS), B10 = 1 when 2x-Repeat
   applies, B10 = 0 with 2 SS (32.3.8.10: two streams use NGV-LTF-2x), and B12 (LTF Repetition) = 1
   only with NGV-MCS 0, B10 = 0 (NGV-LTF-2x) and B11 = 0 (32.3.16: the ranging NDP has no Data
   field); and PHY Version B0-B1 = 0.  A PHY Version of 1-3 is not a Reserved Indication: 32.3.14
   checks it separately (RXSTART, then RXEND(Filtered); `parse_ngv_sig` reports it as `filtered`).
   The signature still drops those words, by design: no later NGV PHY version exists, so no
   transmitter sends them, and accepting them would make the accepted word set (and the
   false-positive bound below) four times larger, 1488 instead of 372 words;
7. LENGTH must fit (`ngv_phy.rx_plan`): N_NGV-LTF = N_SS x (LTF_REP + 1) (Table 32-11).  B12 = 1
   means an NGV ranging NDP, whose LENGTH is exactly 3 (4 + N_NGV-LTF) - 3 (TXTIME 72 + 8 N_NGV-LTF
   us: 15 for 1 SS, 21 for 2 SS); an NGV-MCS 0 / 2x / B11 = 0 NGV-SIG with B12 = 0 at that length (12
   for 1 SS, 15 for 2 SS) is an NDP without repetition; otherwise N_SYM from (32-39)/(32-40) with that
   N_NGV-LTF must be >= 1 (and N_SYM,init >= 1).  NDPs are flagged: they are NGV PPDUs too, and the
   C5 delivers their 12-21 octets like any other 3 Mb/s frame;
8. (default, `require_conformant=True`) some conformant transmitter must produce this (NGV-SIG,
   LENGTH) pair (`ngv_phy.data_plan_conformance`, round 3): B11 must equal the LDPC extra-symbol
   outcome of 21.3.10.5.4 / 19.3.11.7.5 for N_SYM,init (it depends only on N_SYM,init, NGV-MCS, BW
   and N_SS: N_pld = N_SYM,init N_DBPS, N_avbits = N_SYM,init N_CBPS), N_SYM = N_SYM,init + B11, and
   LENGTH must equal (32-8) of TXTIME (32-42) with N_MA = floor((N_SYM - 1)/M) (32-36); also
   APEP_LENGTH >= 1 must be possible (PSDU_LENGTH (32-43) >= 1).  Step 7 alone only inverts
   (32-39)/(32-40), and 56.9 % of the (data word, LENGTH >= 24) pairs it accepts are impossible
   (278 243 of 488 880: in 207 565 B11 contradicts the LDPC rule, in 70 678 no transmitter sends that
   LENGTH with that LTF format, M and N_SS; work/rv3fix/fp_per_length.json, matching the review's
   count).  Example (10 MHz NGV-MCS 0, NGV-LTF-2x, M 4): B11 = 0 at LENGTH 24 would mean N_SYM =
   N_SYM,init = 4, but the LDPC process for N_SYM,init 4 (N_shrt 220 < 1.2 N_punc) adds a symbol, so
   only B11 = 1 (N_SYM,init 3) gives N_SYM 4; LENGTH 27 (RXTIME 120 us) is never sent, since N_SYM 5
   has a midamble with M = 4 and TXTIME 128 us.  `require_conformant=False` accepts such pairs and
   reports `conformant: False` with the rules broken (`nonconformant`), for tolerance toward a
   non-conformant or draft-era transmitter: a Kismet detector that wants every possible NGV station
   may run it that way and log the flag.
It returns the NGV-SIG fields (BW, MCS, LTF format, midamble, LDPC extra, N_SS, LTF Repetition),
N_NGV-LTF, `ndp`, N_SYM, N_SYM,init, N_MA, TXTIME, `conformant`, `nonconformant` and `octet6_ok`.

Octet 6 is optional by default because it is the one place errors show up: the RNGV-SIG CRC/tail
bits are the last decoded before the NGV-STF, and the Viterbi path there is pulled by the garbage
that follows.  Measured (work/prefix_ber.json; static V2V channel + 40 kHz CFO, 60 packets per point,
ML and traceback-32/64 decoders): at 6-9 dB SNR every prefix bit error fell in octet 6; octets 0-5
were error-free whenever L-SIG decoded.

False-positive probability for a random FCS-failed 3 Mb/s frame with LENGTH = 0 mod 3: 372 of the
2^24 24-bit words are valid NGV-SIGs - 360 for PPDUs with a Data field (114 + 54 + 132 + 60 for
10 MHz 1 SS / 10 MHz 2 SS / 20 MHz 1 SS / 20 MHz 2 SS: NGV-MCS x LTF format x 3 midamble codes x 2
values of B11) and 12 ranging-NDP words with B12 = 1 (2 BW x 2 N_SS x 3 midamble codes).  At a given
LENGTH the signature accepts only the words a conformant transmitter sends with that LENGTH (step 8):
at most **219** (at LENGTH 21), 63-209 at LENGTH >= 24 (161 at 300 and at 4095), 154.8 on average over
LENGTH 9..4095; 0 at 9, 6 at 12, 30 at 15 (the 12 NDPs of that length and 18 20 MHz words with N_SYM 1:
NGV-MCS 5-7, the only N_SYM,init = 1 PPDUs the LDPC process does not extend), 156 at 18
(work/rv3fix/fp_per_length.json; `ngv_as_11p.accepted_words_per_length()`).  So
P <= 2^-8 x 2^-16 x 219/2^24 = **7.8e-13** (40.2 bits) relaxed and 2^-8 x 2^-24 x 219/2^24 =
**3.0e-15** (48.2 bits) strict at every LENGTH, 5.5e-13 averaged over LENGTH (`signature_false_
positive()`).  The LENGTH-blind bound over all 372 words, 1.3e-12 (39.5 bits), is what rounds 1-2
published: still valid, 1.7 times looser than the per-LENGTH maximum and 2.4 times looser than the
mean (the LENGTH-only test of rounds 1-2 accepted 2.3 times as many (word, LENGTH) pairs as the
conformant set).  With `require_conformant=False` the round-2 counts apply (360 at every LENGTH >= 24; 132 at
15, 300 at 18, 366 at 21: work/rv1fix/fp_per_length.json).  (The round-0 figure, 948 words /
3.4e-12, also counted 2 SS with NGV-LTF-1x and LTF Repetition outside an NDP, which are reserved.)
How the factors are checked (tests/test_as11p.py `test_conditional_false_positive_rate`): octet 0
and the RNGV-SIG = NGV-SIG repetition are forced, and the 2^24 NGV-SIG words are split into the 2^14
with a right CRC and zero tail, all run through `ngv_signature` (hits counted exactly per LENGTH at
LENGTH 12, 15, 21, 24, 27, 300, 4095, matching both the numbers above and a forward count from the
transmitter equations written in the test; also with `require_conformant=False`), and the rest, of
which 40 000 random ones never hit; `test_false_positive_probability` checks the forward count
against rx_plan's conformance flag for every valid word at every LENGTH.  A plain random-frame test
cannot measure a rate of 1e-12; the 20 000 random frames in `test_random_frames_and_bit_errors` are
only a smoke test.

Example (10 MHz, NGV-MCS 0, NGV-LTF-2x, midamble 8, one CAM; first record of ngv_as_11p.pcap,
`../vectors/ngv/`): see ngv_as_11p.json `predicted_prefix_hex` per record.

### The 20 MHz case and channel 180

A 20 MHz NGV channel is two contiguous 10 MHz channels, OCB primary + secondary, secondary =
primary +- 2 (31.2.2, 32.2.3).  The IQ file `ngv20` (NGV-MCS 5, NGV-LTF-1x, M 4 since round 3,
see section 6) uses primary 180 + secondary 182 = channel 181,
centre 5905 MHz (EU operating class 15, 20 MHz, channel set 172-183, Table E-2).  Every pre-NGV
field (L-STF .. RNGV-SIG) is duplicated per 10 MHz subchannel, the lower one (channel 180) with
rotation 1, the upper (182) with j.  A C5 on channel 180 therefore sees a complete legacy preamble
with RATE 3 Mb/s and the same LENGTH as on 182, then RL-SIG/NGV-SIG/RNGV-SIG (NGV-SIG B2 = 1) as its
first data symbols - the same signature as a 10 MHz NGV PPDU - followed by the lower half of the
128-point NGV-STF/LTF/data, which it demodulates as garbage.  The upper half (5905..5914 MHz) lies in
its adjacent channel.  A C5 on 182 sees the same (the j rotation is absorbed by its L-LTF estimate);
tested both ways (`test_as11p`; frames 12 and 15 of ngv_as_11p.pcap are the views from 182).

**HackRF baseband filter for ngv20.**  The 20 MHz PPDU spans +-9.06 MHz (tones +-58 x 156.25 kHz,
(32-35)); hackrf_transfer's default baseband filter at 20 MS/s is <= 0.75 x 20 MHz = 15 MHz, i.e.
+-7.5 MHz (../its11p/README.md, from hackrf_transfer.c).  20 % of the burst power lies beyond
+-7.5 MHz: channel 180's legacy tones -26..-17 (pilot -21 among them) and NGV tones -58..-48, and the
mirror on 182.  So play ngv20 with **`-b 20000000`** (or 24000000); the DAC images then start
20 - 9.06 = 10.94 MHz from the centre, outside channels 180/182 but less attenuated.  Model check
(work/rv1fix/ngv20_filter.py; ngv20_filter.json at 25 dB, ngv20_filter_10dB.json at 10 dB; 40
bursts per case, the analog filter applied
in the frequency domain as a brick-wall or a 4th/6th-order Butterworth with -3 dB at +-7.5 MHz; the
MAX2837's own response is not modelled): with the 15 MHz cut the 802.11p view on 180 still gave the
whole 7-octet prefix 40/40 in every case; on 182 the relaxed signature matched 40/40 but octet 6 was
wrong in up to 19/40 (brick-wall); with +-10 MHz nothing was lost.  Re-run for the round-3 ngv20
mode (NGV-MCS 5, M 4; work/rv3fix/ngv20_filter.json and ngv20_filter_10dB.json, same models and
seeds):
the same picture - 180 keeps the whole prefix 40/40 in every model, 182 matches the relaxed
signature 40/40 with octet 6 wrong in up to 29/40 (brick-wall 15 MHz at 10 dB, 18/40 at 25 dB;
9/40 with the 6th-order and 3/40 with the 4th-order Butterworth at 10 dB), and with +-10 MHz nothing
is lost.  Octet 6 is optional in the relaxed signature, so detection is unaffected; the -b 20000000
advice stands.  The 10 MHz files (+-4.4 MHz)
need no -b.  `test_as11p.test_ngv20_baseband_filter_model` repeats the brick-wall cases on 3 bursts.

### Cross-check with an independent 802.11p receiver (gr-ieee802-11)

`tools/gr_oracle_rx.py` runs gr-ieee802-11's receive chain (wifi_rx example structure, bandwidth
10 MHz, LS equaliser) in the GNU Radio container (named volume hwtest-conda, read-only, docker run
--rm --cpus=2 --memory=4g) with decode_mac's debug output, which prints every descrambled PSDU before
its CRC-32 check.  The volume is the one `../its11p/check/run_all.sh conda` builds; with WORK a work
folder outside the repository, from `tools/rf-testgen/ngv`:

```
python tools/gr_oracle_check.py make $WORK/gr
MSYS_NO_PATHCONV=1 docker run --rm --cpus=2 --memory=4g -v hwtest-conda:/opt/conda:ro \
    -v "$WORK:/w/work" -v "$(pwd -W 2>/dev/null || pwd)/tools:/w/tools:ro" -w /w -e HOME=/tmp \
    python:3.12-slim /opt/conda/micromamba run -r /opt/conda -n gr \
    python /w/tools/gr_oracle_rx.py /w/work/gr/oracle.cf32 /w/work/gr/gr.json
python tools/gr_oracle_check.py compare $WORK/gr
```

gr-ieee802-11 (GPL-3.0) and GNU Radio are installed separately; `gr_oracle_rx.py` imports them at
run time inside the throw-away container, and no code of theirs is in this repository.  Input: 11 NGV PPDUs (10 MHz NGV-MCS 0 2x/1x, 1, 3, 5, 8, 15; 20 MHz 0, 4, 9, 15 via
the 10 MHz view) + 3 NON_NGV_10 controls (6 and 3 Mb/s, Duration 2 and 0).  Results
(work/gr/compare_gr_mp70.json):

* All 11 NGV PPDUs: gr's first 7 octets = `predicted_prefix` = `Rx11p`, LENGTH = L_LENGTH, FCS
  dropped, and `ngv_signature` on gr's output returns the transmitted BW/MCS/LTF/midamble/LDPC-extra.
  From octet 7 on the two receivers differ (7-39 of 30-294 octets equal by chance): receiver-specific.
* The 3 controls: gr decodes them bit-exactly with good FCS (checks the clause 17 transmitter and the
  Duration/ID = 2 framing), and the signature does not fire on them.
* Behaviour worth knowing for the C5: with the example's sync_short min_plateau = 2, gr **restarts on
  the NGV-STF** (it has the L-STF tones and 1.6 us period) and loses every NGV PPDU (only the 3
  controls come out, work/gr/compare_gr_mp2.json); min_plateau 40 still lost 3 of 11; 70 kept all.
  Whether the ESP32-C5 restarts on the NGV-STF can only be seen in the cabled test.
* The generated HackRF files themselves (tools/gr_check_iqfile.py: the first seconds of the .cs8
  read back, decimated to 10 MS/s, fed to gr; re-run on the round-1 files with work/rv1fix/
  gr_recheck.sh, results in work/rv1fix/gr/): `ngv10_dcm` first 1 s, 10 NGV bursts: 10/10 prefixes
  and signatures with min_plateau 70, 0/10 with 2 (restart); `mixed` first 2 s, 40 bursts: NGV 9/10
  prefix + signature and legacy 28/30 bit-exact with min_plateau 70 (NGV 0/10, legacy 21/30 with 2).
  gr's misses at 70 are three consecutive frames at 1.65-1.80 s (an 802.11p CAM, a NON_NGV_10 CAM
  and an NGV burst), where it printed two bogus long PSDUs (989 and 928 octets) instead; the in-house
  clause 17 chain decodes every burst of both slices (NGV 10/10 + 10/10 prefixes and signatures,
  legacy 30/30 bit-exact; work/rv1fix/inhouse_slices.json), so those misses are gr's own, as were the
  4/30 legacy misses on the round-0 files at other positions.

## 5. Tests (tests/, `python tests/run_tests.py`)

Two environment variables give the full count below; without them the tests that need them are
skipped (run_tests.py counts no case for a skipped test):

* `NGV_OUT`: the folder `tools/make_outputs.py --out` wrote. test_outputs (7 of its 9 tests) and
  test_mac's `test_output_ampdus` read the generated files there.
* `NGV_TAVILDAR_H`: a copy of tavildar/LDPC's `LdpcC/WiFiLDPC.h` (MIT), for test_ldpc's
  `test_prototypes_match_tavildar`, fetched outside the repository, for example
  `curl -o C:/hwtest/WiFiLDPC.h https://raw.githubusercontent.com/tavildar/LDPC/05ee7f4af36ed5dacf52861315af68b8a17e71e0/LdpcC/WiFiLDPC.h`
  (md5 `65fd390a35af922017df64e348826680`).

| Module | Tests | Cases | Passed | Failed |
|---|---|---|---|---|
| test_ldpc | 6 | 605 | 605 | 0 |
| test_constants | 13 | 381 | 381 | 0 |
| test_sig | 16 | 1865 | 1865 | 0 |
| test_tx_structure | 6 | 498 | 498 | 0 |
| test_mac | 14 | 316 | 316 | 0 |
| test_dcm | 4 | 8 | 8 | 0 |
| test_rx | 6 | 37 | 37 | 0 |
| test_as11p | 9 | 358 | 358 | 0 |
| test_independent | 2 | 503 | 503 | 0 |
| test_loopback | 5 | 387 | 387 | 0 |
| test_outputs | 9 | 198 | 198 | 0 |
| test_rates | 7 | 22 | 22 | 0 |
| **total** | 97 | 5178 | 5178 | 0 |

Loopback (all byte-exact): test_A_noiseless_all_configs 246/246, test_B_awgn_sync 84/84, test_C_cfo 24/24, test_D_tdl_static 21/21, test_E_tdl_doppler_midambles 12/12 (340 s for the whole suite).

* test_ldpc: Annex F prototypes = tavildar/LDPC WiFiLDPC.h (MIT) for all 12 codes; H c = 0 for
  codewords of all 12; full-rank parity part; min-sum decoding at Eb/N0 5 dB; the PPDU encoding
  process round trip over 546 (BW, MCS, APEP_LENGTH) cases visiting every branch (L = 648/1296/1944,
  N_CW 1/2/many, shortening, puncturing, repetition, extra symbol); a hand-worked example.
* test_constants: known answers that share no code or table with TX/RX.  The sequences (17-25),
  the 17.3.5.5 all-ones scrambler output, (17-6), (32-18)..(32-23), Tables 19-19/19-20 (N_STS = 1),
  the pilot tones and the (32-34)/(32-35) and (17-23) tone maps, typed in as compact strings
  (extracted from the PDF by glyph position with work/rv1fix/extract_seqs.py, which also compares them
  with ngv/: all equal); every point of Tables 17-15..17-18 and Figures 21-24..21-26 and the LLR sign
  of each; the Figure 19-12 permutation direction (P_1, P_5 rows) and an H expanded by that rule,
  without ldpc.LdpcCode, against the encoder for all 12 codes; (19-19)/(19-20) HT-STF typed in
  (round 3) against the NGV-STF tones.  Annex I known answers for the BCC
  encoder, the clause 17 interleaver and the tone mapping, which the four SIG symbols (L-SIG, its
  repetition RL-SIG, NGV-SIG, its repetition RNGV-SIG),
  the NON_NGV_10 transmitter and both receivers share (so no round trip can catch an error in them):
  Table I-7 SIGNAL bits = `lsig_bits(18, 100)` -> Table I-8 (BCC 1/2) -> Table I-9 (48-bit
  interleaver) -> Tables I-10/I-11 (BPSK, (17-23) tone map, pilots p_0), also through
  `legacy.encode_sig24`; Table I-15 bits 0-143 -> Table I-16 bits 0-191 (rate-3/4 puncturing) ->
  Table I-19 (16-QAM interleaver, both permutations) -> Table I-20 (16-QAM, pilots p_1); the
  receive direction (deinterleave, depuncture, Viterbi back to Tables I-7 and I-15); the I.1.6.2
  example k = 17 -> i = 13 -> j = 12 and other Table I-17/I-18 entries; (17-15)/(17-16) written out
  for N_BPSC 1/2/4/6.  The review's mutations (g0/g1 swapped, interleaver permutation inverted, both
  consistent in TX and RX) and two more (3/4 puncturing pattern, one g1 tap) now fail here
  (work/rv2fix/mutate_bcc_after.log); before, every suite passed with them.
* test_sig: HT-SIG CRC example of 19.3.9.4.4; the HE-SIG-A 4-bit CRC example (from ubx-v2x crc8.m);
  NGV-SIG bit positions for every supported field combination; single-bit errors; L-SIG LENGTH =
  (32-8) with LENGTH mod 3 = 0 and the 11p symbol count = (TXTIME - 40)/8 over 1 305 (LTF, M, N_SYM,
  extra) cases; RX symbol count (32-39)/(32-40) inverts (32-42); TXTIME hand examples; waveform length;
  Reserved NGV-SIG Indications (12 combinations incl. 2 SS + 1x and B12 outside an NDP) vs valid
  modes; PHY Version 1-3 = `filtered`, not `reserved`, and not `valid` (32.3.14); the 360 + 12
  valid-word count against a count by hand; LTF_REP = 1 rejected for a PPDU with
  data; P_NGV-LTF = [P2x2 P2x2] from (19-27); `rx_plan` (2 SS: the review's 184 us case, which
  (32-39)/(32-40) invert but no transmitter sends (B11 contradicts the LDPC process for either value),
  and 176 us, which both B11 values reach; NDPs of N_NGV-LTF 1/2/2/4; (32-39)/(32-40) inverting
  (32-42) with N_NGV-LTF = 2); `rx_symbol_counts` for every L_LENGTH 1..4095 (not only multiples of
  3) against exact rational arithmetic of (32-39)/(32-40); EN 303 797 Table 6 (`etsi_profile2`)
  over every generated mode, typed by modulation name (60 Profile 2 modes, none at 20 MHz NGV-MCS 15).
* test_tx_structure: field timing, SIG repetitions, 20 MHz duplication with j on the upper half,
  NGV-STF/NGV-LTF tones (all three formats), data pilots per symbol with p_{n+4}, midamble = NGV-LTF
  x p_i and data symbols x q_n, unused tones empty, power per field incl. the sqrt(2) boost - all on
  the waveform, without the receiver.  Since round 3 the front fields are pinned absolutely, bin by
  bin, against values typed from the standard in the test (not ngv/'s tables): the L-STF ((19-8) per
  subchannel at K_shift +-32, gamma of (32-5), eta) and the NGV-STF ((19-19)/(19-20) x gamma) of
  (32-6)/(32-16) at 10 and 20 MHz, scaled by N_FFT/sqrt(N^Tone) of Table 32-8; and the pilots of the
  four SIG symbols (L-SIG, its repetition RL-SIG, NGV-SIG, its repetition RNGV-SIG) = P_k (17-22) x p_0..p_3 ((17-25)) x gamma x N_FFT/sqrt(52 N_10MHz),
  without the old division by the first pilot (which cancelled a common sign).  The review's
  mutations - NGV-STF or L-STF without the 20 MHz rotation, RNGV-SIG with p_4 instead of p_3 - passed
  every suite before and now fail here (review/r3fix/mut_front_after.log).
* test_mac: delimiter layout, CRC catching all single-bit errors, A-MPDU build/fill/de-aggregate,
  2 us start spacing, EPD vs LLC/SNAP, Duration/ID; station identity (TA = GN source; signed CAM only
  with its own address); NGV MPDUs are QoS Data / TID / No Ack / A-MSDU Present 0; every rule of
  `check_ngv_mpdus` rejected on a counter-example (non-QoS, Normal Ack, A-MSDU, two TAs, two RAs,
  unicast, two Duration/ID values, AC_BE + AC_VI, TID 9); every fixture A-MPDU and every A-MPDU in
  out/ngv_as_11p.json conformant; Table 31-1 values and enforcement (7991 builds, 7992 and the review's
  8130-octet MPDU at 10 MHz NGV-MCS 8 raise, in build_ampdu and in NgvPpdu); the strict A-MPDU walk.
* test_dcm: DCM mapping and rates, the preamble rules, and frequency diversity (upper half of the band
  30 dB down: DCM decodes, NGV-MCS 0 does not).
* test_rx: receiver pieces checked on their own rather than through a decode (which tolerates small
  errors).  The NGV-LTF estimate for 10 MHz 2x/1x/2x-Repeat and 20 MHz 2x/1x (NGV-MCS 3, 9, 15), flat
  and a 5-tap channel within the GI, back-off 0 and 2F: equal to gamma_k H(k) exp(-j 2 pi k bo/N_FFT)
  on every data and pilot tone within 1e-9, and the first midamble of a 20 MHz 1x PPDU.  The NGV-SIG
  checks of 32.3.14: a PPDU rebuilt with PHY Version 1/2/3 (CRC recomputed) at 10/20 MHz gives
  "PHY Version n: filtered (32.3.14)" with its RXVECTOR and no MPDUs, while the same PPDU with
  version 0 decodes; with B13 = 0 as well it gives the Reserved NGV-SIG Indication; the NGV signature
  drops versions 1-3 and accepts 372 words.  Since round 3: a PPDU whose L-SIG says LENGTH 49 instead
  of 48 decodes (same N_SYM 11, N_MA 1; reported not conformant); a 2-SS NGV-SIG, and a 20 MHz PPDU
  at a 10 MHz receiver, give the RXVECTOR then "unsupported mode" (Figure 32-16).
* test_as11p: the 11p receive chain over every NGV configuration (both halves at 20 MHz) gives the
  predicted prefix and the signature; noise/CFO/channel with ML and sliding-window decoders; legacy
  frames never match; every generated PPDU's signature is `conformant`; the conditional
  false-positive test (exhaustive over the CRC-valid stratum at LENGTH 12/15/21/24/27/300/4095,
  against pinned counts and a forward count from the transmitter equations, also with
  `require_conformant=False` + 40 000 others); 20 000 random frames (smoke test); single-bit errors;
  the FP bound (372 words, at most 219 per LENGTH) with the forward count checked against rx_plan's
  conformance flag for every valid word at every LENGTH; the review's two hand-checked
  non-conformant pairs; the signature's symbol plan (2 SS, NDPs, N_SYM 1, reserved combinations);
  ngv20 through 15 and 20 MHz baseband-filter models.
* test_independent: the Data field of every configuration (both BW, every NGV-MCS, every LTF type,
  M = 4/8/16, 1/2/3/5 MPDUs: 136 PPDUs, all LDPC branches) against an independent chain (own
  parameters, GF(2)-eliminated LDPC from Figure 19-12, list LFSR, table constellations, M^r maps,
  pilots, q_n), tone by tone; the LDPC/padding parameters for 68 000+ (BW, MCS, APEP_LENGTH).
  Adapted from the round-1 review's independent check.
* test_loopback: see the table; every case compares the MPDUs byte for byte.
* test_outputs: the seed RNG is the same in processes with different PYTHONHASHSEED and the seeds in
  the JSONs come from it; TA = GN source address in every frame of ngv_capable_flag.pcap and every
  MPDU of ngv_as_11p.json; only ngv20 asks for `-b 20000000`; every playback command is the
  Guide-Cabled-RF-Test one (`-x 0 -a 0 -p 0 -n 1800000000 -R -B`, frequency in Hz, the `hackrf_biast`
  reset, 30 dB / never below 30 dB / not 50 or 60 dB, the USB rate), in the JSONs and in this README's
  section 6; `etsi_profile2` on
  every NGV PPDU equals Table 6 (typed in the test), every IQ file is Profile 2, exactly records 1, 4,
  12, 15 of ngv_as_11p are not; manifest.json and this README's file table agree with the files (all
  files' sizes, md5 of every file under 50 MB; the table row by row as section 6 says, byte for byte
  on Windows with numpy 2.5.4); the rule for the table's rows, on made-up files and on
  `../vectors/ngv`, without NGV_OUT.
* test_rates (round 8, without NGV_OUT): the 12.5 MS/s output of `make_outputs.py --fs 12.5e6`. iqio's
  50 MS/s low-pass (241 taps: ripple over +-4.375 MHz, over 70 dB from 5.625 MHz, a whole-sample delay,
  the same taps as ../its11p's); the 5/4 resample against the exact FFT resampling, and back, in the
  band (better than -50 dB); NGV and 802.11p bursts at 12.5 MS/s, rounded to int8 and brought back to
  10 MS/s, decode with `ngv_rx` and `Rx11p`; `write_iq` at 12.5 MS/s (names, `.cs8` only, burst
  positions, the hackrf_transfer line, read-back checks, the same `.expected_11p.pcap` as at 20 MS/s); a
  20 MHz burst refused; `--no-c16` writes the same `.cs8` without `.c16` and `.txt`.  Without the
  option (round 7's make_outputs and iqio) all 7 tests fail (15 of 15 cases).

`work/rv1fix/without_fix.py` reverts each round-1 fix in turn (monkeypatching the old behaviour, or
applying the review's mutations) and runs the tests that guard it: see its `without_fix.json`.
`work/rv2fix/without_fix.py` does the same for round 2: g0/g1 swapped -> 2 Annex I tests fail;
interleaver inverted -> 12 (with subtests); the old `parse_ngv_sig` (PHY Version folded into the
Reserved Indication) -> 21; the old 1x estimate -> 13 (the 12 cases at 20 MHz 1x and the midamble);
all pass again with the fixes (`without_fix.json`).  `work/rv3fix/without_fix.py` for round 3:
no conformance check in rx_plan / the signature -> 5 tests fail (the conditional FP counts, the FP
bound, the two hand cases, the symbol-plan cases, rx_plan's 184 us 2-SS case); the review's three
front mutations -> test_stf_fields_absolute (NGV-STF, L-STF) and test_sig_repetition_and_pilots
fail (review/r3fix/mut_front_after.log); LENGTH mod 3 rejected and no RXVECTOR on UnsupportedRate
-> 3 (the LENGTH 49 decode, rx_symbol_counts for every LENGTH, the unsupported-mode RXVECTOR); the
round-2 JSON playback line -> test_playback_commands_follow_procedure (5 subtests); no Profile 2
flag and ngv20 at NGV-MCS 4 -> test_table6 and test_etsi_profile2_flags (141 subtests); all pass
again with the fixes (`without_fix.json`).

## 6. Output files (out/, the make_outputs.py --out folder)

| File | Bytes | MD5 |
|---|---|---|
| mixed.c16 | 2400000000 | `f5f4069153c3c013d19894fc00565ea0` |
| mixed.cs8 | 1200000000 | `ff3c5c0af476326f90c1043598236e76` |
| mixed.expected_11p.pcap | 81774 | `494d1cbb1b232ab67efba5c86ccddfbd` |
| mixed.json | 246750 | `5bb92106bc1acf24554289cccb92a54c` |
| mixed.txt | 49 | `f0f58c3565141182578bbad809fee752` |
| ngv10_dcm.c16 | 2400000000 | `f66746c1e6c4b15ebd214af814a44a5e` |
| ngv10_dcm.cs8 | 1200000000 | `4b4dee79448f8e5b40c13a2430de9c67` |
| ngv10_dcm.expected_11p.pcap | 98724 | `67d39349faea1e5056d53dd3c4ab8101` |
| ngv10_dcm.json | 199847 | `481587455cdc42714505cd55582b4679` |
| ngv10_dcm.txt | 49 | `f0f58c3565141182578bbad809fee752` |
| ngv10_mcs0.c16 | 2400000000 | `9090ec33a0163ccb7c22afcbc45b226b` |
| ngv10_mcs0.cs8 | 1200000000 | `62dfb11547df10adc106e6801dd063e9` |
| ngv10_mcs0.expected_11p.pcap | 52824 | `96514396e4d5e03474519f81d46b62d0` |
| ngv10_mcs0.json | 198077 | `9c5f28f831b6db4d628c6e612c44a2c9` |
| ngv10_mcs0.txt | 49 | `f0f58c3565141182578bbad809fee752` |
| ngv10_mcs3.c16 | 2400000000 | `996a41e6d24c6dbfbb648173e37798ec` |
| ngv10_mcs3.cs8 | 1200000000 | `e213d7b1c3d9b4dc944b288ffb1931ab` |
| ngv10_mcs3.expected_11p.pcap | 24024 | `3a9427a558244b418043a7ebbc7950bd` |
| ngv10_mcs3.json | 197449 | `020f72856bac54bb54d6eb3c04dc3ffd` |
| ngv10_mcs3.txt | 49 | `f0f58c3565141182578bbad809fee752` |
| ngv20.c16 | 2400000000 | `81a28310a2501232780c7a3944fe1237` |
| ngv20.cs8 | 1200000000 | `5047d65143e42f160c7b501ac70224c2` |
| ngv20.expected_11p.pcap | 19524 | `13a59695d66e48a7cba8b417e00bcb0d` |
| ngv20.json | 200415 | `d9729cefff3fbfa70eb722941be7a95a` |
| ngv20.txt | 49 | `d355b841c7225bc23f3028ac6001b3f3` |
| ngv_as_11p.json | 24393 | `8e804184f93d7c8cd60ace53a05b3675` |
| ngv_as_11p.pcap | 2663 | `717035c8402dc70839a0b4d1f3c483af` |
| ngv_capable_flag.json | 6640 | `b3adbdcf9eb2e9441237d6a849d7e414` |
| ngv_capable_flag.pcap | 4308 | `f744a926539814c713f56c4d0f993131` |

Rebuilt after the round-3 fixes (2026-11-23, `python tools/make_outputs.py --seconds 30`, then
`--only ngv20` once ngv20 moved to midamble periodicity 4; work/rv3fix/make_outputs.log,
make_outputs_ngv20.log; old against new md5s in work/rv3fix/md5_changes.txt).  Changed: the
ngv20 signal files (`ngv20.cs8`, `.c16`, `.expected_11p.pcap`: the Profile 2 mode, see below) and
every JSON sidecar (the full playback command and rules, `etsi_profile2`, the signature's
`conformant`).  Byte-identical to rounds 1-2: every other IQ file (`ngv10_mcs0`, `ngv10_mcs3`,
`ngv10_dcm`, `mixed`: .cs8, .c16, .txt, .expected_11p.pcap), `ngv20.txt`, `ngv_as_11p.pcap` and
`ngv_capable_flag.pcap`.  The transmitter itself did not change; every readback check (`ngv_rx` and
`Rx11p` on the first 3 bursts of each .cs8) passes, nothing is clipped, RMS -16.2 to -17.8 dBFS.
(Round 2 had rebuilt all 29 files bit-identical to round 1.)  Rebuilt again from the repository
(2026-11-24, Windows Python 3.13.2, numpy 2.5.4, `--seconds 30 --out` a folder outside it, about 8
minutes): every file is byte-identical to the round-3 build except the five `NAME.json`, whose
`playback` texts now point at the wiki page Guide-Cabled-RF-Test instead of the scratch folder's
procedure; the table has their new sizes and md5s.  Rebuilt again in round 8 (2026-11-27, the
same platform): every file is byte-identical except the five `NAME.json` again, whose `hackrf_transfer`
line now has `-n 1800000000` (90 s) and whose `playback` rules now say 30 dB and the USB rate
(`usb_rate`); the table has their new sizes and md5s.  The table holds byte for byte only where it was
made, Windows with numpy 2.5.4.  The `.json` files are written there with CRLF line ends (`json.dump`
writes the platform's), so on Linux all 7 JSON rows differ.  `ngv_as_11p.pcap` and the
`NAME.expected_11p.pcap` files hold the model 802.11p receiver's reading of NGV symbols past each
frame's first 7 octets, which depends on the floating point.  Rebuilt on Linux (2026-11-24, Python
3.12.16, numpy 2.5.5, without the IQ files): `ngv_as_11p.pcap` and four of the five
`NAME.expected_11p.pcap` came out different (not `ngv20`'s), with the same sizes and 7-octet prefixes;
`ngv_as_11p.json` and `ngv_capable_flag.json` equal the table once their line ends are CRLF again; the
`.txt` files and `ngv_capable_flag.pcap` are identical.  Whether the IQ files come out bit-identical
on Linux has not been checked.  So test_outputs holds every row to its md5 only on that platform;
elsewhere the two small JSON with CRLF line ends, the `.txt` files and `ngv_capable_flag.pcap` keep
their md5 check, the pcaps above and the IQ files their size check, and the `NAME.json` rows (which
record those md5s) are not compared.  The copies in `../vectors/ngv/` have LF line ends, as git
keeps them.

Stations (fictitious, except S): A 02:bd:00:00:00:0a (NGV car, CAMs), B 02:bd:00:00:00:0b (NGV car,
20 MHz CAMs), D 02:bd:00:00:00:0d (NGV RSU-like DENM sender), P 02:11:00:00:00:0c (plain 802.11p car),
S fe:38:4c:e0:b8:90 (the station of the repository's captured signed CAM, treated as NGV-capable; its
GN address is signed, so it keeps it).  In every frame the GeoNetworking source address equals the
802.11 TA.  Every NGV PPDU carries one A-MPDU of QoS Data / No Ack MPDUs from one station and one AC.

**ETSI EN 303 797 Profile 2.**  Every NGV PPDU here is a valid IEEE 802.11-2024 clause 32 mode.
EN 303 797 V2.1.1 (the European Release 2 access layer) narrows them in cl. 4.3.5 Table 6 (Profile 2):
NUM_SS 1, LTF_REP 0, MIDAMBLE_PERIODICITY 4/8/16 (default 8), and NGV_LTF_TYPE by modulation:
BPSK-DCM NGV-LTF-2x-Repeat, BPSK/QPSK/16-QAM NGV-LTF-2x, 64-QAM/256-QAM NGV-LTF-1x.  Every NGV PPDU
in the JSONs carries `etsi_profile2` (`ngv_phy.etsi_profile2`; NON_NGV_10 frames are Profile 2 as
well, FORMAT NON_NGV_10, and the plain 802.11p station's frames are not: it is a Profile 1 station).
All five IQ files are Profile 2.  In `ngv_as_11p` records 1 (10 MHz NGV-MCS 0 with 1x), 4 (10 MHz
NGV-MCS 4 with 1x), 12 (20 MHz NGV-MCS 4 with 1x) and 15 (20 MHz NGV-MCS 15 with 2x) are not: they
are kept on purpose, so a detector is tested on every LTF choice the standard allows, and flagged
`false`.  The two documents disagree on 20 MHz BPSK-DCM: Table 6 asks for NGV-LTF-2x-Repeat, which
802.11-2024 32.3.8.10 defines only for 10 MHz NGV-MCS 15 with 1 SS, so no 20 MHz NGV-MCS 15 PPDU is
Profile 2 (open point 18).

* `ngv_as_11p.pcap` (+ .json): 16 FCS-failed frames, one per (NGV-MCS, BW, LTF, midamble, payload,
  10 MHz view, station) of `PCAP_A_CASES` in tools/make_outputs.py: 10 MHz NGV-MCS 0 (2x: A CAM; 1x:
  D 2 DENMs), 1 (S signed CAM), 3 (A CAM), 4 (A 2 CAMs), 5 (D DENM), 7 (D 3 DENMs), 8 (A CAM), 15 (A
  CAM; D DENM), 20 MHz NGV-MCS 0 (B CAM, on 180 and 182), 4 (D 2 DENMs), 9 (S signed CAM, on 180 and
  182), 15 (B 2 CAMs).  Radiotap: Flags 0x50 (FCS present + bad FCS), Rate 3 Mb/s, Channel 5900 (or
  5910) MHz OFDM|5 GHz|half rate, dBm signal and noise.  The JSON gives per record the PPDU
  parameters, `etsi_profile2`, the NGV MPDUs inside, the predicted prefix and the signature result
  (incl. N_SS, LTF Repetition, N_NGV-LTF, ndp, conformant) - unit-test material for a Kismet NGV
  detector.
* `ngv_capable_flag.pcap` (+ .json): 24 good frames, CAM/DENM/signed CAM, LLC/SNAP + GeoNetworking:
  NGV stations A (CAM, also one at 3 Mb/s), D (DENM) and S (signed CAM) send NON_NGV_10 with
  Duration/ID = 2, the plain 802.11p station P sends Duration/ID = 0.  tshark (Wireshark on this PC,
  `-o wlan.check_checksum:TRUE`) decodes all 24 as CAM/DENM with good FCS, Duration/ID 2 on the 16
  from NGV stations, and geonw.src_pos.addr.mid = wlan.ta in every frame (work/rv1fix/
  tshark_flag.csv).
* IQ files, 20 MS/s, 30 s, a burst every 100 ms per station, int8 peak 6 dB under full scale (RMS
  -16 to -18 dBFS, nothing clipped): the same level as the 11p files of ../its11p, so the guide's
  level table applies.  **Cabled use only, by the wiki page Guide-Cabled-RF-Test** (its
  safety checklist S1-S8 before every transmit, parts list, level budget, gain steps): HackRF ANTENNA
  port -> attenuators -> [DC block] -> C5 antenna connector, no antenna anywhere.  Attenuation: 30 dB
  at 5.9 GHz (one 30 dB pad, or 20 dB + 10 dB, every part rated DC-6 GHz), never below 30 dB; on the
  first cabled bench (2026-11-24) 60 dB gave no reception at all with a HackRF One at 5.7-5.9 GHz, and
  30 dB needed `-x 40 -a 1` (the guide's section 3 has the worst case).  Once per session, before any
  transmit:

  ```
  hackrf_biast -R -t off -o off -b 0
  ```

  (clears any bias-T rule, which a HackRF also used to power an LNA may have; hackrf_transfer sets the antenna-port
  power only when `-p` is given and the amp only when `-a` is given, so the board otherwise keeps its
  previous state; an SMA DC block in the chain is optional extra protection).  Then, starting at
  minimum gain and stepping `-x`/`-a` as the guide's section 5 says (each run ends by itself after
  90 s, `-n`; stop it before each change):

  ```
  hackrf_transfer -t ngv10_mcs0.cs8 -f 5900000000 -s 20000000 -x 0 -a 0 -p 0 -n 1800000000 -R -B
  hackrf_transfer -t ngv20.cs8 -f 5905000000 -s 20000000 -b 20000000 -x 0 -a 0 -p 0 -n 1800000000 -R -B
  ```

  (the 10 MHz files and `mixed` like the first line, ngv20 with the 20 MHz baseband filter, see 4.;
  each NAME.json has its own line in `hackrf_transfer` and these rules in `playback`).  The commands
  need the HackRF tools of 2024.02.1 or later (PothosSDR's older `hackrf_transfer` refuses `-B`); with
  more than one HackRF on the PC, unplug the others or add `-d <serial>` of the one cabled to the
  board to `hackrf_biast` and every `hackrf_transfer` (the guide's S8 and 6.3).  `-R` loops the
  30 s file seamlessly: every station keeps its 100 ms period across the loop point, and `-n` stops
  it after 90 s (a killed hackrf_transfer on Windows can stay stuck, holding the HackRF until it is
  unplugged).  hackrf_transfer's line every second must show 40.0 MB/s (2 x 20 MS/s): a host that
  delivers less starves the HackRF and corrupts bursts, long ones first (`usb_rate` in each JSON).
  Generate the files into a local SSD folder outside the repository and outside any cloud-synced
  folder (`--out`; the guide explains why).  The `.c16` + `.txt` pair is the PortaPack Mayhem capture format
  (same level x256), but Mayhem's Replay refuses sample rates above 5.5 MS/s and sets a 2.5 MHz TX
  filter (../its11p/README.md, from the mayhem-firmware source), so it cannot play any of these
  files: run a PortaPack in HackRF mode and use hackrf_transfer from a PC.  Each file has `NAME.json`
  (every burst: format, MCS, station, seed, sample index, TXTIME, `etsi_profile2`; readback checks;
  the hackrf_transfer line, the playback rules and a baseband-filter note) and
  `NAME.expected_11p.pcap` (what an ideal 802.11p receiver on channel 180 delivers for each burst:
  FCS-failed NGV frames, good NON_NGV_10/11p frames).  The
  per-burst scrambler seeds come from an RNG seeded with CRC-32 of the file name, so
  `python tools/make_outputs.py --seconds 30 --out DIR` reproduces every file and md5 bit for bit (checked:
  ngv20 rebuilt in a fresh process with PYTHONHASHSEED=4242 gave the same md5 for all five of its
  files, work/rv1fix/repro_ngv20.json).
  - `ngv10_mcs0`: 10 MHz NGV-MCS 0 (BPSK 1/2, 3.25 Mb/s), NGV-LTF-2x, midamble 8, one CAM
    (QoS Data, EPD) from NGV station A, centre 5900 MHz.
  - `ngv10_mcs3`: NGV-MCS 3 (16-QAM 1/2), otherwise the same.
  - `ngv10_dcm`: NGV-MCS 15 (BPSK-DCM), NGV-LTF-2x-Repeat, midamble 8.
  - `mixed`: station A alternates an NGV PPDU (NGV-MCS 3) and a NON_NGV_10 frame (6 Mb/s,
    LLC/SNAP CAM, Duration/ID 2) every 100 ms; the plain 802.11p station P sends a CAM
    (6 Mb/s, Duration 0) 50 ms after each.  5900 MHz.
  - `ngv20`: 20 MHz NGV-MCS 5 (64-QAM 2/3), NGV-LTF-1x (Profile 2: 64-QAM uses 1x; the only IQ file
    with an NGV-LTF-1x), midamble periodicity 4 (Table 6 allows 4/8/16; with 4 the 6 data symbols
    get one midamble, N_MA = 1, so the 20 MHz 1x midamble is in the file and in its readback check;
    TXTIME 136 us, L_LENGTH 33), two DENMs (GN sequence numbers 2i, 2i + 1; one AC) from station
    D, primary 180 + secondary 182 = centre 5905 MHz
    (`hackrf_transfer -t ngv20.cs8 -f 5905000000 -s 20000000 -b 20000000 -x 0 -a 0 -p 0 -n 1800000000 -R -B`).
    Native 20 MS/s.  Until round 3 it was NGV-MCS 4 (16-QAM 3/4) with NGV-LTF-1x and M 8, a valid
    802.11-2024 mode that a Profile 2 station does not send (16-QAM uses 2x).
  The first 3 bursts of every file were read back from the .cs8, decoded by `ngv_rx` (NGV) and
  `Rx11p` (11p view): see `readback_checks` in each JSON.
* **12.5 MS/s files** (`--fs 12.5e6`, round 8), for a host that cannot feed hackrf_transfer 40 MB/s.
  On the first cabled bench (2026-11-24) a Windows PC gave hackrf_transfer only about 26-30 MB/s with
  every Windows build tried, so every 20 MS/s file underran.  `ngv10_mcs0`, `ngv10_mcs3`, `ngv10_dcm`
  and `mixed` are written as `NAME_12p5msps.cs8` (+ `.json`, `.expected_11p.pcap`; no `.c16`, which
  Mayhem could not play either): the same bursts at 10 MS/s, resampled 5/4 with a 241-tap low-pass at
  50 MS/s (`iqio.interp_12p5`), 750 MB per 30 s.  `ngv20` is a 20 MHz signal and is not made: it needs
  a host that sustains 40 MB/s.  Play them with
  `hackrf_transfer -t ngv10_mcs0_12p5msps.cs8 -f 5900000000 -s 12500000 -b 10000000 -x 0 -a 0 -p 0 -n 1125000000 -R -B`
  (25.0 MB/s); each JSON has its line.  Make them into their own folder: the table above lists the
  20 MS/s set.  Their md5s are in the guide's section 10.

## 7. Known limits

* One spatial stream, one transmit chain (2 SS SU-MIMO, 32.3.10, and the NGV ranging NDP, 32.3.16,
  are not generated; `NgvConfig(ltf_rep=1)` and APEP_LENGTH 0 raise).  The receiver and the
  signature still recognise 2-SS PPDUs and NDPs from their NGV-SIG and L_LENGTH.  NON_NGV_10 repetition (32.2.5.2) and the non-NGV duplicate PPDU (32.3.9.10)
  are not generated.
* The receiver is a reference for loopback and test vectors, not a performance model: zero-forcing,
  no sampling-clock tracking, no Doppler interpolation between midambles.
* SNR in the tests is the PPDU power over the noise per sample at the native rate.
* The 802.11p model is one receiver; real chips differ after octet 6, in how they treat the NGV-STF
  (restart or not) and possibly in how an 802.11ax baseband classifies RL-SIG with LENGTH mod 3 = 0.

## 8. Open points (things the standard leaves unclear, or that a test has to settle)

1. **Receiver symbol count, 32.3.14 Equation (32-39).**  It sets N_SYM,RX = N'_SYM,RX - 1 when the
   LDPC Extra Symbol bit is 1.  The Data field holds N'_SYM,RX symbols (19-41 counts the extra one in
   N_SYM, and (32-36)/(32-42) use that N_SYM); N' - 1 is N_SYM,init of 21.3.10.5.4, which the LDPC
   parameters and PSDU_LENGTH (32-43) need.  Implemented: decode N' symbols, derive LDPC parameters
   from N' - extra.  A receiver that stopped after N' - 1 symbols would lose LDPC bits.
2. **A-MPDU fill in an NGV PPDU (9.7.1 vs 32.3.9.1/Table 32-1).**  By 9.7.1 an NGV PPDU's last
   A-MPDU subframe gets no padding, and only VHT, EDMG, S1G and HE PPDUs have an EOF Padding field; 10.12.6 (A-MPDU padding) covers VHT/HE/S1G only.  But 32.3.9.1 has the MAC
   deliver a PSDU that fills the available octets (PSDU_LENGTH = floor((N_SYM,init N_DBPS - 16)/8),
   up to N_DBPS/8 - 1 octets more than APEP_LENGTH, plus 0-7 PHY pad bits), and Table 32-1 calls
   APEP_LENGTH the length of the "A-MPDU pre-EOF padding".  Implemented the VHT/HE layout (last MPDU
   subframe padded to 4 octets, EOF delimiters with Length 0 / EOF 1, 0-3 octets).  A receiver ignores
   the fill either way.
3. **MPDU Length field of the delimiter in an NGV PPDU (9.7.1 Equation (9-16)).**  (9-16) gives
   L_low + 4096 L_high for VHT/HE and L_low for HT, nothing for NGV; Table 31-1 allows 7991-octet NGV
   MPDUs, which need the high bits.  Implemented VHT style.
4. **Minimum MPDU start spacing (31.2.3).**  Its 2 us minimum between neighbouring MPDUs of an
   A-MPDU is taken as t_MMSS = 2 us in Equation (10-12) (octets between MPDU starts >= 2 r / 8),
   zero-length delimiters as padding (10.12.3).  It could also be read as a gap between the end of
   one MPDU and the start of the next.
5. **Table 31-1 maximum MPDU lengths do not follow from clause 32.**  With N_DBPS from Tables 32-21/
   32-23 and TXTIME (32-42) <= aPPDUMaxTime 10.968 ms, the largest APEP_LENGTH is 4262 octets for
   10 MHz NGV-MCS 0 (NGV-LTF-1x, M = 16; 4161 with 2x), 1985 for 10 MHz NGV-MCS 15 (2x-Repeat, M = 16)
   and 4426 / 4321 for 20 MHz NGV-MCS 15 (1x / 2x, M = 16); Table 31-1 says 4524, 2192 and 4386.  4524
   is more than even a midamble-free 1361-symbol PPDU can carry at 3.25 Mb/s (4421).  The generator
   enforces both: aPPDUMaxTime, and Table 31-1 itself (31.2.3 forbids an NGV STA any MPDU longer than
   the table's maximum), so the smaller of the two limits applies.
6. **CRC bit labels (19.3.9.4.4 / 27.3.11.7.3).**  The text writes crc(D) = c0 D^7 + ... + c7 and
   transmits "c7 first", which would send the D^0 term first; Figure 19-8 and the HT-SIG example of
   19.3.9.4.4 send the D^7 term first.  The figure/example reading reproduces both the HT-SIG example
   and an HE-SIG-A 4-bit example, so the NGV-SIG CRC is the first four output bits (D^7..D^4 terms) of
   the HT-SIG CRC over B0-B13.  Consequence (not an error, but worth knowing for a decoder): a single
   bit error in B12 (LTF Repetition) or B13 (Reserved) is not caught by that 4-bit CRC, since D^8
   and D^9 mod G(D) fall wholly in the unsent D^3..D^0 terms; B13 = 1 is checked as a field.
7. **No LDPC tone mapper for NGV.**  VHT has one (21.3.10.9.2, D_TM = 4 at 20 MHz, 6 at 40 MHz, and
   the 52/108 data tones of NGV are VHT's 20/40 MHz counts).  Clause 32 refers to 21.3.10.9 only for
   the 256-QAM constellation (32.3.9.6), Figure 32-7 has no tone mapper, and (32-34)/(32-35) put
   d_{k} directly on the tones.  Implemented without one.  (ubx-v2x leaves this as a TODO.)
8. **Figure 32-7 "Post-FEC PHY padding"** is a block of the figure that no text defines; the VHT LDPC
   process (repetition/puncturing) already fills N_avbits exactly.  Not implemented.
9. **EPD vs LLC/SNAP at 5.9 GHz.**  802.11-2024 E.2.3 (US) and E.2.4 (Europe) require EPD for every
   MSDU sent in the 5.9 GHz band; ETSI EN 303 797 V2.1.1 cl. 4.5 keeps LLC/SNAP
   for FORMAT = NON_NGV_10 and EPD for NGV.  Implemented the ETSI split (it is what deployed 802.11p
   stations use).
10. **Windowing.**  w_T(t) is only an example (17.3.2.5); a one-sample transition is used.  Spectral
    mask conformance (32.3.11.1) was not measured.
11. **What the ESP32-C5 does with an NGV PPDU is the open question for the cabled test.**  (a) Does it
    restart its receiver on the NGV-STF (gr-ieee802-11 does with its default detector)? Then it
    delivers nothing for NGV PPDUs.  (b) Its 802.11ax baseband detects HE by a repeated L-SIG; HE
    PPDUs carry the same RATE bits 1101 (6 Mb/s at 20 MHz = 3 Mb/s half-clocked) but LENGTH mod 3 =
    1 or 2 (27.3.11.5, Equation (27-11), m = 1 or 2).  An NGV preamble is "RL-SIG present, LENGTH mod 3
    = 0": does the C5 then fall back to non-HT and keep decoding 3 Mb/s symbols, or drop it?
    (c) Does the firmware forward the FCS-failed frame with all LENGTH octets, with or without the
    4 "FCS" octets?  `ngv_signature` needs octets 0-5 and LENGTH; if the firmware strips 4 octets,
    use LENGTH = delivered length + 4.
12. **20 MHz channel choice.**  The file uses 180 + 182 (channel 181, 5905 MHz); CEPT Report 91
    (research notes) puts EU 20 MHz I2V at 5905-5925 MHz, i.e. 182 + 184 (channel 183, 5915 MHz),
    which a C5 on 180 would not see at all.  Regenerate with another centre if needed (the waveform
    is the same, only the HackRF -f changes; the C5 then has to sit on the primary or secondary).
13. **Duration/ID of individually addressed NON_NGV_10 frames** (31.2.1: 4 + SIFS + Ack time) is not
    modelled; only group-addressed frames (Duration/ID = 2) are generated.
14. **NGV-LTF weights of a one-stream ranging NDP with LTF_REP = 1.**  Equation (32-27) weights NGV-LTF
    symbol n of stream m by [A_NGV-LTF]_{m,n+1} with P_NGV-LTF = [P2x2 P2x2] (32-26), whose first row
    is (1, -1, 1, -1): read literally, the second of the two NGV-LTF symbols of a 1-SS NDP with
    LTF_REP = 1 is negated.  32.3.16 instead builds the NDP's NGV-LTFs by running the 32.3.4.7 procedure
    LTF_REP + 1 times, which for one stream gives two identical symbols.  For 2 SS both
    readings agree (Figure 32-18: the 2-symbol pattern twice).  `ngv_phy.ngv_ltf_weights` follows
    (32-27); it only matters for NDPs, which are not generated (every PPDU with data has one NGV-LTF
    per midamble/preamble for 1 SS, weight 1).  A receiver estimating one stream from such an NDP
    should average the two symbols with the sign of whichever reading the transmitter used.
15. **User priority of the ITS frames.**  802.11 needs a TID per QoS Data MPDU; EN 303 797 only says
    the priority selects the 802.11 access category (Annex B).  Used: the GN traffic class ID ->
    AC mapping TC 0/1/2/3 = AC_VO/VI/BE/BK (ETSI TS 102 636-4-2; not re-checked against that document
    here) and one UP per AC (VO 6, VI 5, BE 3, BK 1; Table 10-1).  BE -> UP 3 matches the repository's
    captured signed CAM (QoS Control 0x0023).  Another stack may use UP 0 for AC_BE or UP 4/7; the
    PHY and the NGV signature do not depend on it.
16. **B11 in a ranging NDP.**  Table 32-10 sets B11 to 1 only when the LDPC encoding process results
    in an extra symbol; an NDP has no Data field and no LDPC encoding, so B11 = 0 is taken as part of
    the NDP mode and B12 = 1 with B11 = 1 as a Reserved NGV-SIG Indication (it removes 12 words from
    the valid-word count; nothing generated depends on it).
17. **Where the PHY Version check sits (32.3.14).**  The text checks the PHY Version once the SIG
    fields are valid and indicate a supported mode (RXSTART, then RXEND(Filtered)), and Figure 32-16
    has no Filtered branch at all.  The general definition of a Reserved NGV-SIG Indication (any
    NGV-SIG bit combination that is not a Clause 32 mode of operation) could be read to include PHY
    Version 1-3 (reserved in Table 32-10), but then the Filtered rule would never apply, so the
    specific rule is taken for the version.
    Implemented in the text's order: CRC, Reserved Indication (version-independent fields),
    unsupported mode, then PHY Version.  Only the reported error differs between the orders; no PPDU
    with PHY Version != 0 is decoded either way.
18. **EN 303 797 Profile 2 and 20 MHz BPSK-DCM.**  EN 303 797 V2.1.1 Table 6 picks NGV_LTF_TYPE by
    modulation and gives NGV-LTF-2x-Repeat for BPSK-DCM, and its Table 5 lists BPSK-DCM at 20 MHz;
    802.11-2024 32.3.8.10 defines 2x-Repeat only for 10 MHz NGV-MCS 15 with one stream (at 20 MHz,
    NGV-SIG B10 can only say 2x or 1x).  So a Profile 2 station has no conformant 20 MHz BPSK-DCM PPDU.
    `ngv_phy.etsi_profile2` returns False for every 20 MHz NGV-MCS 15 PPDU; the generator still makes
    them (they are valid 802.11-2024 modes) and flags them.
19. **How strict the NGV signature is about the symbol plan.**  By default (round 3) it accepts an
    (NGV-SIG, LENGTH) pair only if a conformant transmitter produces it (section 4, step 8).  A
    transmitter that gets the LDPC extra-symbol rule or the TXTIME rounding of (32-42) wrong, such as a
    draft-era implementation, would then be missed.  The cost of tolerance is small: 1.3e-12 instead
    of 7.8e-13 per random frame.  So a Kismet detector that wants to catch such stations can call
    `ngv_signature(..., require_conformant=False)` and log `conformant`/`nonconformant`.  Which
    behaviour real NGV chips have can only be seen on air.
