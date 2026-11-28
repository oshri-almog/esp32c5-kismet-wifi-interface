# its11p_iq.py: an IEEE 802.11p (ITS-G5) IQ generator for a cabled receiver test

`its11p_iq.py` turns the 802.11 MPDUs of a pcap into baseband IQ files of IEEE 802.11p frames. It
implements the IEEE 802.11 OFDM PHY (IEEE Std 802.11-2020, clause 17) at half clock, with a 10 MHz
channel spacing. The files are for a HackRF test signal that goes over coax and **30 dB** of
attenuators into an ESP32-C5's antenna connector (not 50 or 60 dB: at 5.9 GHz the HackRF is too weak
for that, see "Playing them through a cable"). The purpose is to check the C5's ITS-G5 mode
(channel 180 = 5900 MHz) against a real RF signal. **The generator writes files and nothing more.**
Transmitting them is the operator's job. Keep the setup cabled: 5855-5925 MHz is the ITS band, so
send nothing over the air.

* Pure Python 3 with numpy (tested with Python 3.13.2 and numpy 2.5.4). GNU Radio is not needed.
* `make_its_pcap.py` builds the input pcaps from the repo's ITS-G5 test frames
  (`tools/fake_board.py`): the CAM, the DENM and the signed CAM.
* `make_test_files.py --out DIR` makes the ready test files (below) and the control file with the
  command lines given here, into a local folder outside the repository (11.4 GB with the `.c16` twins,
  4.2 GB with `--no-c16`; `--msps 12.5` makes the 12.5 MS/s set instead, 2.3 GB). `compare_capture.py`
  checks a Kismet capture against the sent frames.
* `check/` holds the scripts of the two self-checks; `check/run_all.sh` runs them with a work folder
  outside the repository, `RFTEST_WORK`, and writes their logs to `RFTEST_WORK/logs/` (named
  `logs/...` below).
* **The operator's procedure is the wiki page Guide-Cabled-RF-Test
  (`docs/wiki/Guide-Cabled-RF-Test.md`)** (safety checklist, parts, level budget, gain steps, the
  control test, troubleshooting). This README is the generator's documentation.
* In this repository the folder is `tools/rf-testgen/its11p/`. `out/` below is the folder the test
  files were generated into. The text also cites the record of the 2026-11-23 build and review,
  which is not in the repository: `work/...`, `../review/...`, `review/gr_decode.py`, and
  `check/test_v11.py`, `check/pad_analysis.py`, `check/isolate_out.py` with their logs
  (`check/test_v11.log`, `check/test_inputs_v11.log`, `check/pad_analysis.log`,
  `check/selfcheck2_delivered.log`, `check/selfcheck2_delivered_isolated.log`).
* This is version **1.2** (2026-11-27): `--fs 12.5e6`, see "Changes in 1.2" at the end. 1.1
  (2026-11-23) had the fixes from the review ("Changes in 1.1"). The delivered IQ files were
  regenerated with 1.1 and with 1.2 and are byte-identical to 1.0's.

## Usage

```
python3 its11p_iq.py INPUT.pcap -o OUTBASE [options]
```

| option | default | meaning |
|---|---|---|
| `--rate R` | 6 | data rate in Mb/s at 10 MHz: 3, 4.5, 6, 9, 12, 18, 24, 27 (BPSK 1/2 ... 64-QAM 3/4) |
| `--fs F` | 20e6 | 10e6: native rate (64-point IFFT at 10 MS/s). 20e6: 2x, through a half-band interpolator (95 taps, Kaiser beta 8, 0.0007 dB ripple to 4.06 MHz, at least 87 dB image rejection from 5.94 MHz). 12.5e6 (since 1.2): 5/4, a 241-tap Kaiser (beta 8) low-pass at 50 MS/s, polyphase (0.0007 dB ripple to 4.06 MHz, 85.7 dB rejection from 5.94 MHz), for a host that cannot feed hackrf_transfer 40 MB/s (`-s 12500000 -b 10000000`, 25 MB/s) |
| `--timing gap\|period\|pcap` | gap | `gap`: `--gap-ms` of silence after every burst. `period`: one burst every `--period-ms`, with the lead inside the first period, so a file loops seamlessly. `pcap`: the capture's own relative timestamps (bursts closer than `--min-gap-us` are pushed later). A record with no timestamp (a pcapng Simple Packet Block) gets `--gap-ms` of silence before and after it, and the script says how many there were |
| `--gap-ms`, `--period-ms` | 100, 100 | about the CAM rate |
| `--lead-ms`, `--tail-ms`, `--duration-s` | 1, auto, - | silence before the first burst and after the last; `--duration-s` pads the file to an exact length, e.g. a whole number of 100 ms periods for looping |
| `--repeat N` | 1 | play the frame list N times |
| `--seed N\|random\|cycle` | 93 | the scrambler's initial **register state** x7..x1 (bit 6 = x7 ... bit 0 = x1), the convention of 802.11a-1999 Annex G and 802.11-2012. A number 1..127 is used for every frame; the default 93 = `1011101` is the Annex example's. `random` picks a new nonzero state per frame, as 802.11-2020 17.3.5.5 asks a transmitter to do. `cycle` steps 1, 2, ... 127, 1, ... as gr-ieee802-11's mapper does. **Not the same number as the current standard's SCRAMBLER_INITIAL_VALUE**: see the next row |
| `--scrambler-init V` | - | instead of `--seed`: the 802.11-2016+ **SCRAMBLER_INITIAL_VALUE** 1..127, which names the initial state by the first 7 scrambler bits, B0 = the first bit sent (802.11-2024 17.3.5.5; Annex I.1, whose example is 54 = state 93). The map is one-to-one: 54 ↔ 93, 112 ↔ 127 (the all-ones state of 17.3.5.5 NOTE 1). `--scrambler-init 54` writes the same file as `--seed 93` (the review's `check/test_v11.log`) |
| `--random-seed S` | 1 | RNG seed for `--seed random` and the noise, so a file can be generated again identically |
| `--backoff-db B` | 6 | the largest \|I\| or \|Q\| of any burst lands B dB under int8 full scale (127). Clipping is counted and printed; for noise-free files it is 0 by construction. Each dB less backoff gives 1 dB more output level and 1 dB more int8 quantisation SNR (`--backoff-db 1`: +5 dB, still no clipping) |
| `--freq-offset Hz` | 0 | digital frequency shift, e.g. to move the signal off the HackRF's LO. The phase is continuous over the whole file |
| `--cfo Hz` | 0 | test impairment: a carrier frequency offset, applied like the frequency shift |
| `--snr dB` | - | test impairment: AWGN over the whole file. SNR = mean burst power / noise power in the 10 MHz channel |
| `--fcs auto\|present\|absent` | auto | whether the records carry an FCS. With radiotap (link type 127), the Flags field's FCS bit 0x10 decides. With link type 105, a valid CRC-32 at the end means "present" |
| `--keep-bad-fcs` | off | keep an FCS that is wrong (by default it is recomputed) |
| `--formats` | cs8,c16,cf32 | which outputs to write |
| `--center-freq` | 5.9e9 | written to the Mayhem `.txt` |

Input files can be pcap (µs or ns timestamps, either byte order) or pcapng (EPB/SPB/IDB). Accepted
link types are 127 (radiotap + 802.11) and 105 (802.11). Link type 147 (USER0) is also accepted when
its records begin with a radiotap header, which is the C5 firmware's own ITS-G5 stream. If the
record has no FCS, the FCS is appended: CRC-32, least significant byte first. The script prints each
burst length (N_SYM, TXTIME and samples), the duty cycle, the PAPR, the peak and RMS in counts and
dBFS, the int8 quantisation SNR, and the number of clipped samples.

### Output formats

* **`.cs8`**: interleaved signed int8 I, Q, the HackRF's native sample format for `hackrf_transfer -t`
  (Great Scott Gadgets, `host/hackrf-tools/src/hackrf_transfer.c`).
* **`.c16` + `.txt`**: interleaved int16 little-endian I, Q. The `.txt` holds
  `center_frequency=5900000000` and `sample_rate=20000000`, one per line. This is the PortaPack
  Mayhem capture format, as current firmware writes and reads it (mayhem-firmware `next` at commit
  4e204cd5 of 2026-11-21): `firmware/application/metadata_file.cpp` lines 32-33 give the field names,
  line 40 says the metadata file has the capture's name with `.TXT`, and lines 80-113 parse it
  (`center_frequency` is an `int64`, `sample_rate` a `uint32`, and neither may be 0). Mayhem
  converts between C8 and C16 with a factor of 256 (`io_convert.cpp` lines 40 and 56), so the `.c16`
  is the `.cs8` signal x 256 with 8 more bits of resolution. The Replay wiki
  (https://github.com/portapack-mayhem/mayhem-firmware/wiki/Replay) and the C16 format page
  (https://github.com/portapack-mayhem/mayhem-firmware/wiki/C16-format) describe the same format.
  **However, current Mayhem cannot replay an 802.11p signal.** `replay::select()`
  (`firmware/common/replay_schedule.hpp` line 83) rejects every source sample rate above 5.5 MS/s.
  The Replay/playlist app then stops with "Unsupported Replay sample rate."
  (`firmware/application/apps/ui_playlist.cpp` lines 271-273). Even below that limit, it sets the TX
  baseband filter to 2.5 MHz (line 284). A 10 MHz-wide OFDM signal needs at least 10 MS/s and a
  wider filter. The `.c16`/`.txt` files are therefore correct Mayhem files that Mayhem will refuse to
  play. To use a PortaPack, run it in HackRF mode and play the `.cs8` with `hackrf_transfer` from a PC.
* **`.cf32`**: interleaved float32 I, Q (GNU Radio `gr_complex`). 1.0 corresponds to 127 counts of
  the `.cs8`.
* **`.json`**: what was generated: the parameters, every burst (start sample, length, rate,
  scrambler `seed` as register state and, since 1.1, `scrambler_init` as SCRAMBLER_INITIAL_VALUE,
  N_SYM, the index of its PSDU), and the PSDUs in hex. The self-checks and a later comparison with
  what Kismet captured both work from this file.

## What is implemented (and where the values come from)

Everything is the 20 MHz OFDM numerology at 10 MS/s. That gives 64 subcarriers 156.25 kHz apart,
52 of them used, with ±4.06 MHz occupied. A symbol is 8 µs (6.4 µs + a 1.6 µs guard interval), the
preamble is 32 µs and SIGNAL is 8 µs, so TXTIME = 40 + 8·N_SYM µs. Clause references are to IEEE
Std 802.11-2020 clause 17 (802.11-2012/2016 use the same subclause numbers; equation numbers can
differ by edition). The same text is copyrighted and not freely published, so every value was also
checked against public sources, listed in the right-hand column (gr-ieee802-11 files and lines are at
commit ad0598e4).

| element | 802.11-2020 | implementation | public cross-check |
|---|---|---|---|
| L-STF | 17.3.3, eq. 17-6, sqrt(13/6) | `STF_FREQ`, `stf_time()` | liquid-wlan Annex G G.2-G.4; gr-ieee802-11 `wifi_phy_hier.grc` sync word 1 |
| L-LTF | 17.3.3, eq. 17-8, GI2 = 32 | `LTF_FREQ`, `ltf_time()` | G.5, G.6; draft Tables 5, 6; GR sync word 4 |
| SIGNAL: RATE R1-R4, reserved, LENGTH (12 bits LSB first), even parity, 6 tail bits; BCC 1/2, BPSK, not scrambled | 17.3.4, Table 17-6 | `signal_bits()` | G.7-G.12; GR `lib/utils.cc` lines 37-90 (`rate_field`) |
| SERVICE (16 zero bits) + PSDU (LSB first) + 6 tail + pad; N_SYM = ceil((16+8L+6)/N_DBPS) | 17.3.5.2-17.3.5.4 | `data_field_bits()` | G.13, G.14 |
| scrambler x^7+x^4+1; tail zeroed after scrambling; SCRAMBLER_INITIAL_VALUE = first 7 bits, B0 first (2016+ naming) | 17.3.5.5 | `scrambler_period()`, `scrambler_initial_value()` | draft Table 15 (seed 1011101); G.16, G.17; the all-ones sequence quoted in 17.3.5.5; GR `lib/utils.cc` lines 136-149; 802.11-2024 Annex I.1 Table I-14, SCRAMBLER_INITIAL_VALUE 54 = state 93 (the review's `../review/annexI_check.log`) |
| BCC K=7, g0=133, g1=171 (octal); puncturing 2/3 and 3/4 | 17.3.5.6, Fig. 17-8, 17-9 | `bcc_encode()` | G.8, G.18; GR `lib/utils.cc` lines 169-215 |
| interleaver (two permutations) | 17.3.5.7 | `interleaver_map()` | draft Tables 19, 20; G.9, G.21; GR `lib/utils.cc` lines 222-247 |
| BPSK/QPSK/16-QAM/64-QAM Gray maps, K_MOD 1, 1/√2, 1/√10, 1/√42 | 17.3.5.8, Tables 17-7 to 17-11 | `qam_map()` | G.22 (16-QAM); GR `lib/constellations_impl.cc` lines 57-97; GR decodes every rate |
| 48 data subcarriers, pilots at ±7, ±21 = {1,1,1,-1}·p_n; p_0..126 from the all-ones scrambler; SIGNAL uses p_0 | 17.3.5.9, 17.3.5.10, eq. 17-25 | `DATA_SC`, `PILOT_POLARITY`, `symbol_freq()` | draft Table 23; G.11, G.22; GR `wifi_phy_hier.grc` `pilot_symbols` (all 127 sets equal) |
| 64-point IFFT, 16-sample CP, time window w = 0.5 on the one overlapping sample at each symbol edge (T_TR = 2 samples), symbols overlapped by 1 sample | 17.3.2.5 (eq. 17-4), 17.3.5.10 | `windowed_symbol()`, `Burst` | G.12, G.24 (all 881 samples); GR `ofdm_cyclic_prefixer` rolloff 2 gives the same samples |
| 10 MHz rates 3 ... 27 Mb/s | Table 17-4, 17-5 (10 MHz column) | `RATES` | GR `lib/utils.cc` lines 37-90 |

## How it was checked

### SELF-CHECK 1: the standard's worked example (`check/annex_check.py`, log `logs/annex_check.log`)

`check/run_all.sh fetch` downloads the reference data below (A, B and C's `wifi_phy_hier.grc` at
gr-ieee802-11 commit ad0598e4, the build the SELF-CHECK 2 environment pins) and checks each file's md5
against `check/research.md5`; then `check/run_all.sh check1` runs this check, the input parsing and
the output-rate check below. Neither needs Docker. Each step stops with a non-zero exit status when a
check fails (the logs are written first, then shown).

The example is the 100-octet "Joy, bright spark of divinity, ..." PSDU at 36 Mb/s in the 20 MHz
numerology (16-QAM 3/4, scrambler seed 1011101): IEEE 802.11a-1999 Annex G, which is 802.11-2020
Annex I.1. Our chain was run on it with `rate=18` of the half-clocked table, which has the same
coding and modulation. **56 of 56 checks passed.**

* **A. The final 802.11a-1999 Annex G tables**, as typed into liquid-wlan's autotests
  (https://github.com/pk-mds/liquid-wlan/tree/5b7e214b2528aa159ecae00da1866d8dc774b257/annex-g-data):
  * All matched: **G.2, G.3, G.4** (STF frequency, one period, 161 windowed samples), **G.5, G.6**
    (LTF), **G.7** (SIGNAL bits), **G.8** (coded), **G.9** (interleaved), **G.11** (SIGNAL frequency
    domain with pilots), **G.12** (SIGNAL 81 time samples), **G.13, G.14** (first and last 144 DATA
    bits), **G.16, G.17** (scrambled), **G.18** (coded, 3/4 punctured, symbol 1), **G.21**
    (interleaved), **G.22** (frequency domain, data symbol 1) and **G.24** (the entire packet, all
    881 time-domain samples).
  * Bit tables are bit-exact. Complex tables agree to the table precision (max |error| 0.0005 on
    3-decimal values), with a least-squares scale of 1.000 ± 0.0004. So the scale is the IFFT's 1/64.
  * liquid-wlan has no G.10, G.15, G.19, G.20 or G.23.
  * The FCS in Table G.1 (`da 57 99 ed`) is not the CRC-32 of octets 1-96 (`67 33 21 b6`). This is a
    known error in the annex, confirmed by IEEE 802.11 interpretation response #16
    (https://grouper.ieee.org/groups/802/minutes/2009-March/closing_plenary/11-09-0042-00-000m-response-to-january-2009-interpretation-request.doc).
    The PHY check takes the 100 octets as given, so the error does not affect it.
* **B. IEEE 802.11-99/107, "Annex E proposed text"** (Kaitz and Chayat, April 1999), the draft this
  annex grew from, with all 24 tables
  (https://www.ieee802.org/11/Documents/DocumentArchives/1999_docs/91077a-Annex-E-proposed-text.doc).
  * Compared as is, and matched: **Table 15** (the 127-bit scrambling sequence for seed 1011101),
    **Tables 19 and 20** (both interleaver permutations for N_CBPS 192), **Table 23** (pilot
    polarities p_0..p_6), and **Tables 5 and 6** (LTF).
  * The draft predates three final decisions. It uses another STF (±1.414 with another sign
    pattern), puts LENGTH before RATE in SIGNAL, and sends octets MSB first. For those tables, the
    draft's own inputs were fed through our functions instead:
    * Table 2 → **3 → 4** (STF IFFT and windowing)
    * Table 7 → **8 → 9 → 10 → 11 → 12** (BCC, interleaver, BPSK, pilots, IFFT/GI/window)
    * Tables **13/14** (DATA bits MSB first) → **16/17** (scrambler) → **18** (BCC 3/4) → **21**
      (interleaver) → **22** (16-QAM + pilots) → **24** (the whole 881-sample packet)

    Every one of these matched.
  * Draft typos were found and set aside. Table 2's last row is labelled 20 where 30 belongs, so it
    is read by position. Table 24's sample 880 reads -0.593j for -0.0593j. Table 4 has one unreadable
    cell.
* **C. gr-ieee802-11's typing of the sequences**: all 127 pilot sets and the STF and LTF sync words
  of `wifi_phy_hier.grc` equal ours. The standard's quoted all-ones scrambler sequence equals ours.

### SELF-CHECK 2: an independent decoder, gr-ieee802-11

Environment:
* GNU Radio 3.10.12.0 (conda-forge `gnuradio-core`)
* gr-ieee802-11 `0.0.0.20260519.dev+gad0598e` (ryanvolz channel `gnuradio-ieee802_11`, bastibl
  commit ad0598e4)
* gr-foo `0.0.0.20250304.dev+g9e0e002`
* `check/run_all.sh conda` pins these two builds (they come from a personal channel) and lists what
  it installed in `logs/conda_env.log`; SELF-CHECK 1 and `gr_tx.py` read the sequences out of the
  `.grc` file as Python literals (`ast.literal_eval`), never as code
* installed with micromamba 2.9.0 into the docker volume **`hwtest-conda`** (1.7 GB; 266 MB of
  packages downloaded)
* run in throw-away `python:3.12-slim` containers with `--cpus=2 --memory=4g` (`check/grun.sh`)

The receiver is `check/gr_rx.py`. It is wifi_rx.grc with its wifi_phy_hier.grc receive chain written
out in Python, with these changes:
* a file source replaces the USRP;
* bandwidth = sample rate = 10 MHz;
* a 20 MS/s file is first low-pass filtered (5 MHz) and decimated by 2.

The decoded MPDUs go two ways. gr-foo's `wireshark_connector` writes a pcap, as wifi_rx does, and a
message sink writes a second pcap plus decode_mac's metadata. Both always held the same frames.
decode_mac drops any frame whose CRC-32 is wrong, so every MPDU that comes out has passed its FCS
check. `check/compare.py` then compares the MPDUs byte for byte, in order, with the ones the
generator's `.json` says it sent.

The test matrix has 96 files:
* the 8 rates × 10 and 20 MS/s × {clean, AWGN 25 dB, AWGN 15 dB, CFO +20 kHz};
* each file holds the repo CAM (123 octets with FCS), the DENM (144), the signed CAM (363) and OCB
  data frames of 604, 1004 and 1528 octets, the largest gr-ieee802-11 accepts;
* the list is played 5 times with random scrambler seeds, 5 ms apart: 30 bursts per file;
* the clean 20 MS/s files were also decoded from their `.cs8` and `.c16`.

Three details of the receiver matter:
* **The noise floor.** gr-ieee802-11's normalised autocorrelation divides by zero in digital
  silence. That falsely triggers the receiver at a burst's trailing edge and cuts the burst being
  received. So the clean and CFO files are decoded with a receiver noise floor 50 dB under the burst
  power, and the same clean files are also listed without it ("no rx noise").
* **Repeat runs.** Every file was decoded in four runs (A, B, C and P) and, at 20 MS/s, at both
  decimation phases (run A only at phase 0). Version 1.0 of this README put the differences between
  runs down to GNU Radio's buffer boundaries. That was wrong: the misses come from a decoder defect
  that depends on what the receiver decoded before (see "The bursts the receiver missed" below).
* **The file's end.** Runs A, B and C used GNU Radio's `file_source`. At the end of the file, the
  flowgraph's end of stream can overtake decode_mac's last MPDU messages on their way to the sinks.
  Run P used a source that adds 0.2 s of zeros and a 0.5 s pause before ending, with one process per
  decode.

**Result: 0 wrong MPDUs.** 552 decode runs of the matrix produced 14,734 MPDUs, and every one equals,
byte for byte, the MPDU the generator sent in that burst. Both pcaps of every run agree. Summary
(`logs/selfcheck2_matrix.md` and `.log` have every file):

| impairment | fmt | MS/s | bursts | decodes over runs A, B, C, P (both phases at 20 MS/s) | byte-exact | wrong | bursts decoded in ≥ 1 run |
|---|---|---|---|---|---|---|---|
| clean | cf32 | 10 | 240 | 950 / 960 | 950 | 0 | 239 / 240 |
| clean | cf32 | 20 | 240 | 1630 / 1680 | 1630 | 0 | 238 / 240 |
| clean | cs8 | 20 | 240 | 1617 / 1680 | 1617 | 0 | 238 / 240 |
| clean | c16 | 20 | 240 | 1625 / 1680 | 1625 | 0 | 238 / 240 |
| CFO +20 kHz | cf32 | 10 | 240 | 947 / 960 | 947 | 0 | 239 / 240 |
| CFO +20 kHz | cf32 | 20 | 240 | 1605 / 1680 | 1605 | 0 | 234 / 240 |
| AWGN 25 dB | cf32 | 10 | 240 | 942 / 960 | 942 | 0 | 236 / 240 |
| AWGN 25 dB | cf32 | 20 | 240 | 1599 / 1680 | 1599 | 0 | 235 / 240 |
| AWGN 15 dB | cf32 | 10 | 240 | 633 / 960 | 633 | 0 | 159 / 240 |
| AWGN 15 dB | cf32 | 20 | 240 | 1072 / 1680 | 1072 | 0 | 161 / 240 |
| clean, no receiver noise | cf32 | 10 | 240 | 787 / 960 | 787 | 0 | 233 / 240 |
| clean, no receiver noise | cf32 | 20 | 240 | 1327 / 1680 | 1327 | 0 | 237 / 240 |

Run P alone, the cleanest receiver configuration (decimation phase 0 / 1 at 20 MS/s):

| | clean cf32 10 | clean cf32 20 | clean cs8 20 | clean c16 20 | CFO 10 | CFO 20 | AWGN 25 10 | AWGN 25 20 | AWGN 15 10 | AWGN 15 20 |
|---|---|---|---|---|---|---|---|---|---|---|
| byte-exact of 240 | 239 | 231 / 238 | 227 / 234 | 228 / 234 | 239 | 227 / 233 | 235 | 224 / 235 | 159 | 149 / 159 |

By rate (cf32, 10 + 20 MS/s, bursts decoded in at least one run, of 60):

| impairment | 3 | 4.5 | 6 | 9 | 12 | 18 | 24 | 27 Mb/s |
|---|---|---|---|---|---|---|---|---|
| clean | 59 | 58 | 60 | 60 | 60 | 60 | 60 | 60 |
| CFO +20 kHz | 58 | 58 | 59 | 59 | 60 | 59 | 60 | 60 |
| AWGN 25 dB | 60 | 58 | 59 | 57 | 60 | 57 | 60 | 60 |
| AWGN 15 dB | 58 | 58 | 59 | 58 | 60 | 27 | 0 | 0 |

At 15 dB, 16-QAM 3/4 (18 Mb/s) and 64-QAM (24, 27 Mb/s) fail, as they should. The standard's minimum
input sensitivities span about 17 dB from the lowest to the highest rate (802.11-2020 Table 17-18).
Everything else decodes at 15 dB. These failures were not isolated.

**The bursts the receiver missed are not the waveform's fault.** Every burst that was never decoded
in any run, in every case except AWGN 15 dB, was tested alone: 41 bursts. Each was cut out of its
file sample for sample, unchanged, and put between 5 ms of silence (`check/isolate.py`, log
`logs/selfcheck2_isolated.log`). **All 41 decode byte-exactly.**

**Why gr-ieee802-11 misses them** (corrected in 1.1; the 1.0 text blamed the first burst of a file
and frames 1.6-5 ms after another one, which the data do not support):
* **The defect.** gr-ieee802-11's Viterbi decoder (`lib/viterbi_decoder/viterbi_decoder_x86.cc`,
  `decode()`, at commit ad0598e4) loops until it has output `n_data_bits`, with a traceback of 5
  bytes. So it runs 40 trellis steps, 80 coded bits at rate 1/2, past the end of the frame. What it
  reads there is stale: for rate 1/2, `base.cc` `depuncture()` returns decode_mac's own
  `d_deinterleaved_bits` buffer (`decode_mac.cc` line 137), and for the punctured rates its own
  `d_depunctured` buffer. Neither is ever cleared, so the bits past the frame are an earlier frame's.
  The frame's last few decisions are then traced back from a state picked on those stale bits.
* **Who is hit: frames with very few pad bits.** Only the last bits before the end are at risk, so a
  frame whose FCS ends within a few bits of the end of its last symbol (pad = N_SYM·N_DBPS − (16 +
  8·LENGTH + 6)) fails its CRC and is dropped. Over every decode run on record (the builder's, the
  reviewer's and the 1.1 re-decode) in the clean, CFO and AWGN ≥ 20 dB cases and the delivered files,
  a burst counted once for each run that never decoded it: **642 of the 645 misses had 2 pad bits;
  the other 3 had 6 or 10** (`check/pad_analysis.py`, log `check/pad_analysis.log`). In the 30 s
  scenario, every frame has 2 pad bits at 3 Mb/s, and the CAM (123 octets) and the signed CAM (363)
  do at 6 Mb/s. The reviewer's front end and the 1.1 re-decode lost CAMs at 6 Mb/s and CAMs and
  DENMs at 3 Mb/s; the builder's runs also lost signed CAMs. Frames with 26 or more pad bits were
  never lost, and the 12 Mb/s file (pad 50 and 74) decodes 1200/1200.
* **Which of those frames are lost depends on what the receiver decoded before,** not on the gap:
  the 28 CAMs lost from `its_ch180_6mbps_20msps.cs8` came 29.5-33.7 ms after the burst before them.
  Alone they decode; with their real preceding 40 ms they fail again (the review's `../review/iso`). For one
  receiver configuration the set is reproducible: the reviewer's front end lost the same 28 at SNR
  50 dB, at SNR 20 dB with +59 kHz, in the `.c16`, and again in the 1.1 re-decode. The builder's runs
  differed from one another (for example the `.c16` run also lost 86 signed CAMs), because they did
  not all decode the same frames before.
* **To use gr-ieee802-11 as a reference decoder,** give it frames with a few dozen pad bits, or use
  the 12 Mb/s file. The waveform needs no change: a receiver that ends the trellis at the frame end,
  such as the C5's hardware decoder is expected to, is not affected.

In addition:
* **Half-sample timing.** sync_long cuts the FFT window right after the CP with no back-off
  (`lib/sync_long.cc`, `rel < 128 || ((rel - 128) % 80) > 15`). A half-sample timing offset therefore
  costs 64-QAM frames. The 27 Mb/s 20 MS/s file decoded 30/30 from its even samples and 27/30 from
  its odd ones.
* **Digital silence.** Without the receiver noise floor, 82 % (10 MS/s) and 79 % (20 MS/s) of
  decodes succeed. With it, 99 % and 97 % do.


**The generator against gr-ieee802-11's own transmitter** (`check/gr_tx.py`, `check/compare_tx.py`,
log `logs/compare_tx.log`). gr_tx.py is the transmit half of wifi_phy_hier.grc: mapper, SIGNAL
header generator, carrier allocator with GR's sync words and pilots, IFFT ×1/√52, and cyclic
prefixer with CP 16 and rolloff 2. Its seeds go 1, 2, 3, ... Our side was generated at 10 MS/s with
`--seed cycle`.

| what | bursts | normalised correlation (worst) | EVM of GR's burst against ours after one complex gain (worst) |
|---|---|---|---|
| the 6 vector frames (CAM, DENM, signed CAM, 604/1004/1528 octets) at each of the 8 rates, seeds 1-6 | 48 | 1.000000000 | -140.6 dB |
| the repo CAM, seeds 1..127, at 4.5, 6, 18 and 27 Mb/s | 508 | 1.000000000 | -140.6 dB |
| the repo DENM, seeds 1..127, at 3 Mb/s | 127 | 1.000000000 | -142.6 dB |
| the signed CAM, seeds 1..127, at 6 Mb/s | 127 | 1.000000000 | -142.3 dB |

**All 810 bursts are the same waveform as gr-ieee802-11's transmitter output, sample for sample**, up
to one real gain per file. The EVM is about -141 dB, which is float32 rounding. The gain is constant
within each file: GR scales by 1/√52, and the generator normalises the file to its peak. The burst
lengths are also identical: (5 + N_SYM)·80 + 1 samples. This holds even at the edges: GR's
cyclic prefixer with rolloff 2 produces exactly the standard's w = 0.5 overlap sample. GR builds the
32-sample GI2 of the LTF from two CP-16 symbols (sync words 3 and 4), and that also comes out
identical to the standard's. Logs: `logs/compare_tx.log` and `logs/compare_tx127.log`.

### Input parsing (`check/test_inputs.py`, log `logs/test_inputs.log`)

The same frames, written in each of these ways, all give identical PSDUs with correct FCS:
* link type 127 without FCS;
* link type 127 with the FCS flag and FCS;
* link type 127 with the bad-FCS flag (the FCS is recomputed);
* link type 105 with and without FCS;
* link type 147 (the firmware's radiotap stream);
* a big-endian pcap, a nanosecond pcap, and pcapng.

A bad rate is rejected. `--seed random` gives seeds in 1..127. The repo's existing ITS pcaps
(link types 127 and 105) also parse. `compare_capture.py` counts records with the radiotap bad-FCS
flag apart and does not compare them, while a good-FCS frame that matches no sent MPDU still gives
`RESULT: MISMATCHES`.

### Output rate 12.5 MS/s (`check/test_rates.py`, log `logs/test_rates.log`)

16 checks: the 50 MS/s low-pass (241 taps, gain 5, ripple 0.0007 dB over ±4.06 MHz, 85.7 dB from
5.94 MHz, a delay of 30 samples at 12.5 MS/s); a 363-octet burst at 12.5 MS/s against the exact
band-limited (FFT) resampling of the same 10 MS/s burst (-62 dB in the band, far under the int8 files'
33 dB quantisation SNR); the 10 and 20 MS/s paths unchanged; and the CLI: the `.json`'s rate, whole
periods of 1 250 000 samples, the burst positions, and all 6 bursts of the `vectors` pcap, from the
`.cs8` and the `.cf32`, brought back to 10 MS/s and decoded byte for byte with a good FCS by the NGV
package's independent clause 17 receiver (`Rx11p`).

## Ready test files (`out/`, the folder `make_test_files.py --out` writes)

All files are made from `out/its_ch180_scenario_30s.pcap` (also `../vectors/its11p/`): 30 s of three
fictitious ITS stations on channel 180, 1200 frames, link type 127 without FCS (`make_its_pcap.py
scenario`). The stations:
* **A**: the repo's vehicle 1234567 (`02:1a:2b:3c:4d:5e`), a CAM and its DENM 2 ms later, every 100 ms.
* **B**: the repo's `its_vehicle()` recipe with `02:e5:c5:00:00:b1` and station ID 0xE5C500B1, a CAM
  every 100 ms.
* **C**: the repo's signed CAM (`fe:38:4c:e0:b8:90`), every 100 ms, signature intact.

The stations' phases are 0/33/67 ms, with ±1 ms of jitter. Per frame, these fields change:
* the 802.11 sequence number, one counter per transmitter address (Kismet drops a frame identical
  to one of its last 1024);
* in the unsecured CAMs, the GeoNetworking timestamp and the CAM generationDeltaTime.

The repo's vectors were checked equal to `tools/fake_board.py` (`--repo`), the Duration/ID octets
included: the one deliberate difference is the signed CAM's Duration/ID, 0 here and 2 in the fake
board, which makes its station an 802.11bd one in the demo (`DURATION_ID` in `make_its_pcap.py`; the
Release 2 check of the cabled test is the NGV set's `mixed` file).

Every IQ file has these settings:
* 20 MS/s, `--timing pcap`;
* 30.000 s exactly, so `hackrf_transfer -R` loops at a steady 10 Hz: across the loop point each
  station's spacing stays 100 ms within its designed ±2 ms jitter (99.4-100.2 ms);
* random scrambler seeds (`--random-seed 180`);
* peak |I|,|Q| at -6 dBFS (63.7 counts), RMS about -17 dBFS, no clipping, int8 quantisation SNR
  about 33 dB.

**Looping and Kismet's duplicate filter.** The RF timing loops seamlessly, but the frames do not
change: every 30 s loop sends the same 1200 MPDUs, byte for byte. Kismet marks a packet whose bytes
match one of its last 1024 unique packets as a duplicate (repo `docs/wiki/Kismet-Configuration.md`,
"Filters and names"; `docs/wiki/Bluetooth-LE-Capture.md` lines 91-93), and in the ITSG5 phy a
duplicate does not raise the station's packet count (repo `kismet/phy_itsg5.cc`, the classifier's duplicate branch, "A duplicate, the same frame
heard by another source": no `UCD_UPDATE_PACKETS`). Between a frame and its repeat there are 1199 other frames. So if the C5
receives less than roughly 1024/1199 = 85 % of them, the repeats in the second and later loops are
duplicates, and the **per-device counts stall or crawl after the first 30 s while the source's count
keeps rising**. Packets from Kismet's other sources also move the window on. Judge reception by the
source's packet count, UART0's `captured`, the first 30 s of device counts, or
`compare_capture.py` on Kismet's pcapng, which keeps duplicates (Guide-Cabled-RF-Test
section 7). If device counts over long runs matter, a longer scenario lowers the threshold: a 60 s
file (`make_its_pcap.py scenario --seconds 60`, then `--duration-s 60`, 2.4 GB of `.cs8`) has 2399
frames between repeats, so about 43 % is enough. None was made.

`.json` sidecars list every burst. These commands made the files, run from this folder with OUT the
output folder; `make_test_files.py --out OUT` runs exactly them, and the control file's line (see
"Control test" below). Running them again with 1.1
(2026-11-23) gave the same md5 for every `.cs8`, `.c16`, `.cf32`, `.txt` and `.pcap` (only the
`.json` changed: the version string and the new `scrambler_init` fields), `work/out_md5.txt`
against `work/v10/out_md5_v1.0.txt`:

```
python3 make_its_pcap.py scenario OUT/its_ch180_scenario_30s.pcap --seconds 30 --repo <repo>
python3 make_its_pcap.py single OUT/its_ch180_single_cam.pcap
for r in 6 3 12; do
  python3 its11p_iq.py OUT/its_ch180_scenario_30s.pcap -o OUT/its_ch180_${r}mbps_20msps --rate $r \
      --fs 20e6 --timing pcap --duration-s 30 --seed random --random-seed 180 --backoff-db 6 --formats cs8,c16
done
python3 its11p_iq.py OUT/its_ch180_single_cam.pcap -o OUT/its_ch180_6mbps_20msps_single --rate 6 \
    --fs 20e6 --timing period --period-ms 100 --lead-ms 10 --backoff-db 6 --formats cs8,c16,cf32
```

| file | bytes | md5 | content | gr-ieee802-11 decode of the file: builder's runs A, P; reviewer R; 1.1 re-decode V | bursts missed there, decoded alone |
|---|---|---|---|---|---|
| `its_ch180_6mbps_20msps.cs8` | 1,200,000,000 | `97baccf08829c8b446243f2341627fbd` | 1200 bursts, 6 Mb/s (QPSK 1/2), 30 s, duty cycle 1.18 %, PAPR 11.0 dB | A 1172, P 1172, R 1172, V 1172 of 1200, 0 wrong | 28 / 28 |
| `its_ch180_6mbps_20msps.c16` | 2,400,000,000 | `47fb59b1b3f8c5e312296d9e50cdb221` | Mayhem twin of the above (Mayhem refuses > 5.5 MS/s) | A 1085, R 1172, 0 wrong | 115 / 115 |
| `its_ch180_6mbps_20msps.txt` | 49 | `f0f58c3565141182578bbad809fee752` | `center_frequency=5900000000`, `sample_rate=20000000` | | |
| `its_ch180_3mbps_20msps.cs8` | 1,200,000,000 | `238ab3f79651272fef0fdb56c7379110` | the same 1200 frames at 3 Mb/s (BPSK 1/2), duty cycle 2.20 %, PAPR 12.4 dB | A 1043, P 1007 (union 1102), R 1155, V 1155, 0 wrong | 98 / 98 |
| `its_ch180_3mbps_20msps.c16` | 2,400,000,000 | `0497bc76d687198dcdd8e16cbc52819c` | Mayhem twin | A 1089, 0 wrong | 111 / 111 |
| `its_ch180_3mbps_20msps.txt` | 49 | `f0f58c3565141182578bbad809fee752` | as above | | |
| `its_ch180_12mbps_20msps.cs8` | 1,200,000,000 | `6304069b309176b01253590a273f2293` | the same 1200 frames at 12 Mb/s (16-QAM 1/2), duty cycle 0.69 %, PAPR 11.5 dB | A 1200, P 1200, R 1200, V 1200, 0 wrong | - |
| `its_ch180_12mbps_20msps.c16` | 2,400,000,000 | `5d2e8dfb1d1467697f65b5473197fd8b` | Mayhem twin | A 1200, 0 wrong | - |
| `its_ch180_12mbps_20msps.txt` | 49 | `f0f58c3565141182578bbad809fee752` | as above | | |
| `its_ch180_6mbps_20msps_single.cs8` | 4,000,000 | `4b08eb5e4727a1ac4a06ceda64402699` | one repo CAM (123 octets with FCS) at 6 Mb/s, 10 ms in, in a 100 ms file (loops at 10 Hz with `-R`) | A 1, P 1, R 1, V 1 of 1 | - |
| `its_ch180_6mbps_20msps_single.c16` | 8,000,000 | `dea9fb01db788ec22b48300c9e56944d` | Mayhem twin | A 1, R 1 of 1 | - |
| `its_ch180_6mbps_20msps_single.txt` | 49 | `f0f58c3565141182578bbad809fee752` | as above | | |
| `its_ch180_6mbps_20msps_single.cf32` | 16,000,000 | `e55f2855df4be08dd42422884ae7f716` | the same for GNU Radio | A 1, R 1 of 1 | - |
| `its_ch180_scenario_30s.pcap` | 259,524 | `d22b9909e77fe729073e87e0162bbf8b` | the 1200 input MPDUs (link type 127, no FCS) | | |
| `its_ch180_single_cam.pcap` | 175 | `3f5809d01e1d588eb7180b44061de2aa` | the single CAM | | |
| `*.json` | 1.6 kB - 785 kB | (in `work/out_md5.txt`; 1.0's in `work/v10/out_md5_v1.0.txt`) | every burst: start sample, length, seed (register state) and scrambler_init, PSDU | | |
| `generate.log` | | | the generator's output for all of them (1.1; 1.0's is `work/v10/generate_v1.0.log`, the same apart from the version and run times) | | |

**At 12.5 MS/s** (`make_test_files.py --msps 12.5 --out OUT12P5`, version 1.2): the same frames,
scrambler seeds and timing, `--fs 12.5e6 --formats cs8`, 750 MB per 30 s, for a host that cannot feed
40 MB/s. RMS and peak as above, nothing clipped, int8 quantisation SNR 31.4-33.5 dB. They were checked
by `check/test_rates.py`, not yet by gr-ieee802-11.

| file | bytes | md5 |
|---|---|---|
| `its_ch180_6mbps_12p5msps.cs8` | 750,000,000 | `987ee6793f4702e224e5fb282d7a9c73` |
| `its_ch180_3mbps_12p5msps.cs8` | 750,000,000 | `c92f0115c5051109e31e380fa80c2bb0` |
| `its_ch180_12mbps_12p5msps.cs8` | 750,000,000 | `3f91e11e91364cafdd0fb86eee3a35b9` |
| `its_ch180_6mbps_12p5msps_single.cs8` | 2,500,000 | `d80d3c3c9e3541e913e221bef2b15ae8` |

Every frame of every delivered IQ file has been decoded byte-exactly by gr-ieee802-11. Most were
decoded in the stream. The rest were decoded alone, cut sample for sample from the very file
(`check/isolate_out.py`, `check/selfcheck2_delivered.log`, `check/selfcheck2_delivered_isolated.log`).
No decode was ever wrong. Every burst missed in a stream has 2 pad bits, the gr-ieee802-11 defect
described under "Why gr-ieee802-11 misses them"; the ESP32-C5's hardware receiver is not expected
to share it, but that is what the cabled test is for.

**1.1 re-decode (V).** After regenerating the files with 1.1 (byte-identical), the `.cs8` files were
decoded again with gr-ieee802-11 and the reviewer's front end (`check/gr_decode_v11.py` = the
reviewer's `review/gr_decode.py` with the full list of misses; `check/run_all.sh delivered`; `check/decode_v11.sh`, one container
at a time, `--cpus=2 --memory=4g`, SNR 50 dB; results `logs/decode_v11.jsonl`, log
`logs/decode_v11.log`): 6 Mb/s **1172/1200**, 3 Mb/s **1155/1200**, 12 Mb/s **1200/1200**, single
CAM **1/1**. Every decoded MPDU was byte-exact, none was wrong or duplicated, and the misses are the
same burst indices as in the reviewer's runs (28 CAMs at 6 Mb/s; 28 CAMs and 17 DENMs at 3 Mb/s).
The `.c16` files have the same md5 as before and were not decoded again.

## Playing them through a cable (notes for the operator)

**The procedure to follow is the wiki page Guide-Cabled-RF-Test
(`docs/wiki/Guide-Cabled-RF-Test.md`)**: safety checklist, parts, level budget, gain steps,
the control test and troubleshooting. These notes summarise it. In short (Linux; the `.exe` names
are the same on Windows):

```
hackrf_biast -R -t off -o off -b 0      # once per session: clear any bias-T rule, antenna power off
hackrf_transfer -t its_ch180_6mbps_20msps.cs8 -f 5900000000 -s 20000000 -x 0 -a 0 -p 0 -n 1200000000 -R -B
hackrf_transfer -t its_ch180_6mbps_12p5msps.cs8 -f 5900000000 -s 12500000 -b 10000000 -x 0 -a 0 -p 0 -n 750000000 -R -B
```

* **USB rate.** hackrf_transfer's line every second must show 2 x the sample rate in MB/s (40.0 at
  20 MS/s, 25.0 at 12.5 MS/s). On the first cabled bench (2026-11-24) a Windows PC reached only about
  26-30 MB/s with every Windows build tried, even for a plain tone (`-c`), so the 20 MS/s files
  underran; an underrun corrupts the bursts in flight, long frames first (363-octet frames 1 %). The
  12.5 MS/s files (`--fs 12.5e6`) are for such a PC.
* **`-n`** stops a run after that many samples (60 s here), so it ends by itself: on Windows a
  hackrf_transfer killed from outside stayed stuck, holding the HackRF until it was unplugged.
* **Flags** (`host/hackrf-tools/src/hackrf_transfer.c` usage text, lines 673-692, at hackrf commit
  8540a765). `-x` is the TX VGA (IF) gain, 0-47 dB in 1 dB steps. `-a 0`/`-a 1` switches the RF amp
  off/on. `-p 0` switches antenna port power off. `-R` repeats the file, and `-B` prints buffer
  statistics, including underruns. `-b` sets the baseband filter; the default (the largest setting
  ≤ 0.75 × sample rate, i.e. 15 MHz at 20 MS/s) is right for these files. Prefer the 20 MS/s files:
  at 10 MS/s the default filter would be ≤ 7.5 MHz.
* **Always pass `-a` and `-p`.** hackrf_transfer sets the amp only when `-a` is given and the port
  power only when `-p` is given (same file, lines 1282-1306); otherwise the board keeps its previous
  state.
* **Tools, and more than one HackRF.** These commands need the HackRF tools of release 2024.02.1 or
  later (radioconda, conda-forge `hackrf`, a release build): PothosSDR's older `hackrf_transfer`
  (libhackrf 0.6) refuses `-B` (`invalid option -- B`) and sends nothing, and it has no
  `hackrf_biast`. Without `-d <serial>` each tool opens the first HackRF it finds, so with several on
  the PC unplug the others or pass `-d` of the one cabled to the board to `hackrf_biast` and every
  `hackrf_transfer` (Guide-Cabled-RF-Test S8, 6.3).
* **Antenna power (bias-T) off.** A HackRF that is also used to power an LNA may have a bias-T
  rule set. `hackrf_biast` can
  store a rule that switches the bias-T on whenever the HackRF enters TX (`-t on`; usage text of
  `host/hackrf-tools/src/hackrf_biast.c` at 8540a765). Such a rule acts when TX starts, after
  `-p 0`, and would put 3.3 V DC through resistive attenuators onto the C5's RF pin.
  `hackrf_biast -R -t off -o off -b 0` resets the rules to the device default, sets "off" for TX
  and OFF, and switches the bias-T off at once. libhackrf's `hackrf.h` says that by default the
  firmware switches the bias-T off when the radio goes idle, so this matters only if a rule was set,
  but it costs nothing. With a PortaPack, switch Mayhem's antenna bias off before entering HackRF
  mode. An SMA DC block in the chain is a cheap extra safeguard.
* **Level: 30 dB of attenuation, not 50 or 60 dB, and expect to need the amp.** On the first cabled
  bench (2026-11-24) 60 dB gave no reception at all, and through 30 dB the 12.5 MS/s main file gave
  996 of 1200 frames, all byte-exact, at `-x 40 -a 1`; the estimate below is an upper bound. Through
  30 dB a HackRF One at its documented maximum (0 dBm at 4-6 GHz, amp on, full scale) puts at most
  -30 dBm on the C5, 35 dB under its +5 dBm maximum input (Guide-Cabled-RF-Test section 3).
  * HackRF One's *maximum* TX power at 4000-6000 MHz is "-10 dBm to 0 dBm, generally decreasing as
    frequency increases", so close to -10 dBm at 5.9 GHz
    (https://github.com/greatscottgadgets/hackrf/blob/main/docs/source/hackrf_one.rst, "Typical
    maximum transmit power", lines 49-58 at 8540a765).
  * The amp gives about 11 dB, "less gain at higher frequencies", and the TX VGA 0-47 dB
    (https://github.com/greatscottgadgets/hackrf/blob/main/docs/source/setting_gain.rst).
  * The bursts of these files are 16.9 dB (6 Mb/s), 18.4 dB (3 Mb/s) and 17.0 dB (12 Mb/s) under a
    full-scale tone (`out/generate.log`, which `make_test_files.py` writes).
  * So the burst power at the HackRF port is about `-10 - 17 - (47 - x) - (11 if -a 0)` dBm, and at
    the C5 about 1.5 dB of cable and adapter loss less, minus the attenuation:

    | HackRF setting | HackRF port | C5 through 30 dB | C5 through 60 dB |
    |---|---|---|---|
    | `-a 0 -x 0` (start) | ≈ -85 dBm | ≈ -117 dBm | ≈ -147 dBm |
    | `-a 0 -x 47` | ≈ -38 dBm | ≈ -70 dBm | ≈ -100 dBm |
    | `-a 1 -x 30` | ≈ -44 dBm | ≈ -76 dBm | ≈ -106 dBm |
    | `-a 1 -x 40` | ≈ -34 dBm | ≈ -66 dBm | ≈ -96 dBm |
    | `-a 1 -x 47` (maximum) | ≈ -27 dBm | ≈ -59 dBm | ≈ -89 dBm |

    This is an estimate with an uncertainty of ±5-10 dB, not a measurement, and the bench came out
    below it: through 60 dB at `-a 1 -x 47` it predicts -89 dBm, yet nothing was received; through
    30 dB reception came at `-a 1 -x 40`.
  * For comparison, the ESP32-C5's typical 802.11a sensitivity is -94 dBm at 6 Mb/s and -92 dBm at
    12 Mb/s (ESP32-C5 datasheet v1.5, Table 6-10), but 5900 MHz is outside its specified 5 GHz
    range of 5180-5885 MHz (Table 6-7), and its 802.11p mode is undocumented.
  * Steps (Guide-Cabled-RF-Test section 5): 30 dB; sweep `-x` 0 → 47 with `-a 0`; then `-a 1` with
    `-x` 20 → 47. Never go below 30 dB. Stop TX before touching the cabling.
  * A hotter file, if 30 dB at full gain is still not enough: the same command line with
    `--backoff-db 1` puts the peaks at -1 dBFS, +5 dB, still without clipping (the script counts
    clipped samples):

    ```
    python its11p_iq.py OUT/its_ch180_scenario_30s.pcap -o OUT/its_ch180_6mbps_20msps_hot --rate 6 \
        --fs 20e6 --timing pcap --duration-s 30 --seed random --random-seed 180 --backoff-db 1 --formats cs8
    ```
* **Control test, if ITS mode shows nothing.** `wifi11a_ch177_12mbps_play20msps.cs8`
  (md5 `e993f992b4848df95e6efde719b5ca3e`) holds the same 1200 MPDUs, made by this generator at
  `--fs 10e6`; `make_test_files.py` makes it with

  ```
  python3 its11p_iq.py OUT/its_ch180_scenario_30s.pcap -o OUT/wifi11a_ch177_12mbps_play20msps --rate 6 \
      --fs 10e6 --timing pcap --duration-s 30 --seed random --random-seed 177 --backoff-db 6 --formats cs8 \
      --center-freq 5.885e9 --quiet
  ```
 Played at 20 MS/s, that is a standard 20 MHz 802.11a waveform at 12 Mb/s, 15 s per
  loop. Lock the C5 in its ordinary Wi-Fi mode on channel 177 (5885 MHz, inside the datasheet range)
  and play it with `-f 5885000000 -s 20000000 -b 20000000` (a 20 MHz signal: it needs a host that
  sustains 40 MB/s). If the control is received and ITS is
  not, the HackRF, the cabling and the level are fine and the C5's 802.11p mode is the problem. If
  neither is received, look at the chain first (Guide-Cabled-RF-Test sections 8 and 9). Regenerated with
  1.1, it has the same md5; gr-ieee802-11 decoded 1167/1200 of it byte-exactly in the stream, and the
  33 it missed are all 2-pad-bit CAMs (see SELF-CHECK 2).
* **DC null.** All real 802.11 OFDM transmitters leave subcarrier 0 empty, and the HackRF's LO
  leakage lands on that same DC null. `--freq-offset` can move the signal off the LO if wanted, but
  the 15 MHz baseband filter then limits how far.
* **Clock error.** The HackRF's crystal error appears as CFO: 10 ppm is 59 kHz at 5.9 GHz.
  `hackrf_transfer -C ppm` corrects a known error. 802.11 receivers acquire up to ±312.5 kHz at
  10 MHz from the STF (16-sample period).
* **Checking what the C5 receives.** `compare_capture.py` compares Kismet's pcapng with
  `its_ch180_scenario_30s.pcap` frame by frame, duplicates included; the `.json` says which burst
  carried which MPDU. Judge reception by the source's packet count, not by device counts (see
  "Looping and Kismet's duplicate filter" above). Records with the radiotap bad-FCS flag (0x40),
  which the board's NGV detector passes on with `ngv=on` or `all`, are counted on their own line and
  not compared (`check/test_inputs.py` checks both cases).

## Known limits

* Only the clause 17 OFDM PHY at 10 MHz. There is no 5 MHz spacing, no HT/VHT, and no 802.11bd
  (NGV). The 20 MHz numerology is used only for the Annex check.
* The time window is the standard example's minimal one (T_TR = 2 samples, w = 0.5 on the
  overlapping sample). A longer, smoother T_TR is not offered.
* **The spectrum of the delivered files is set by int8 rounding, not by the waveform.** The float
  waveform (Welch, 6 Mb/s bursts at 20 MS/s) is down 26 dB at ±5 MHz and 62 dB at ±5.5 MHz, and
  about -84 to -87 dBr from ±6 MHz (-93 dBr at ±7 MHz). The `.cs8` files the HackRF plays are
  rounded to 8 bits: at the 6 dB backoff their quantisation SNR is about 33 dB over 20 MS/s, which
  puts a flat floor at about **-37 dBr from ±5.5 MHz to ±10 MHz** (-34 dBr at ±9.9 MHz in the 3 Mb/s
  file, whose bursts are 1.5 dB weaker). Welch with 100 kHz bins over 150 bursts:
  `check/spectrum_floor.py`, log `logs/spectrum_floor.log` (`check/run_all.sh delivered`); the reviewer's `../review/file_check.log`
  found the same (-38 / -34 dBr). All files are still inside the 802.11-2024 17.3.9.3 10 MHz mask out
  to ±10 MHz (-20 dBr at 5.5 MHz, -28 dBr at 10 MHz), the closest margin 3.6 dB (3 Mb/s at ±10 MHz).
  A smaller `--backoff-db` lowers the floor relative to the signal by the same number of dB. The
  `.c16` (8 more bits, so a floor about 48 dB lower) and the `.cf32` do not have this floor. The
  HackRF's own DAC noise, nonlinearity and LO leakage come on top of all of this.
* Only 10, 12.5 and 20 MS/s. Other rates would need another resampler.
* The only impairments are AWGN and CFO. There is no sampling-clock offset, multipath, or phase
  noise.
* PortaPack Mayhem's Replay refuses anything above 5.5 MS/s (see above).
* gr-ieee802-11's receiver has these limits, and they are not the waveform's:
  * it false-triggers in digital silence;
  * it places the FFT window right after the CP with no back-off, so a half-sample timing offset
    (the odd decimation phase of a 20 MS/s file) costs 64-QAM frames;
  * its Viterbi decoder reads 40 trellis steps past the frame into a buffer that still holds an
    earlier frame's bits, so in a stream it loses some frames with very few pad bits (2 in 642 of 645
    misses on record). Which ones depends on what it decoded before. Frames with a few dozen pad bits
    are safe; see "Why gr-ieee802-11 misses them";
  * with GNU Radio's file_source, the end of stream can overtake the last MPDU messages.
* gr-ieee802-11 accepts PSDUs of at most 1528 octets (`MAX_PSDU_SIZE`), so only lengths up to that
  were decoded. The generator itself takes up to 4095 octets.
* With `--timing pcap --repeat N`, each repetition starts one `--period-ms` after the capture's span
  (from its first to its latest timestamp). Records without a timestamp (pcapng Simple Packet
  Blocks) cannot be placed by time; they get `--gap-ms` before and after them instead.
* Only the radiotap Flags (FCS 0x10, bad FCS 0x40, padding 0x20) and Rate fields are read. Records
  with 802.11 header padding are skipped. A PSDU can be at most 4095 octets (the 12-bit LENGTH).
* In the scenario, all CAMs keep the vector's reference position, and the DENM keeps its content
  except for the sequence number.

## Changes in 1.2 (2026-11-27)

* `--fs 12.5e6`: the bursts are made at 10 MS/s as before and resampled 5/4 (`lowpass_50msps_taps`,
  `resample_poly`, `interpolate_12p5`, `to_output_rate`); the `.json`'s `burst_offset` is then 30.
  Checked by `check/test_rates.py` (run by `check/run_all.sh check1`). Before 1.2 `--fs 12.5e6` was
  refused, so the test fails on 1.1 at its CLI checks.
* `make_test_files.py --msps 12.5` makes the 12.5 MS/s set ("Ready test files").
* Everything else is unchanged: regenerated with 1.2, every delivered `.cs8`, `.c16`, `.cf32`, `.txt`
  and `.pcap` and the control `.cs8` has the md5 of the table above; the `.json` sidecars differ in
  the version string only.
* `make_its_pcap.py --repo` compares the Duration/ID octets too (`DURATION_ID`).
* `check/run_all.sh`: each step's exit status is the checks' (the logs are no longer piped into
  `tee`); `fetch` uses `curl -f`, downloads gr-ieee802-11's `wifi_phy_hier.grc` at the pinned commit
  and md5-checks every download (`check/research.md5`), so check1 needs no Docker; `annex_check.py`
  reports missing gr-ieee802-11 sequences as a failed check, not a traceback.

## Changes in 1.1 (review of 2026-11-23)

The generator's waveform did not change. Regenerated with 1.1, every delivered `.cs8`, `.c16`,
`.cf32`, `.txt` and `.pcap` (and the control `.cs8`) has the same md5 as before; only the `.json`
sidecars changed. `check/test_v11.py` (log `check/test_v11.log`) also checks 1.0 against 1.1 byte for
byte on five other option sets, and the input-parsing tests still pass (`check/test_inputs_v11.log`).
The 1.1 re-decode of `out/` gave the same results as before ("1.1 re-decode (V)" above).
In the repository, `check/run_all.sh check1` and `check/run_all.sh delivered` run the checks again
that do not need the 1.0 generator (`test_v11.py` compared 1.0 with 1.1 and stayed with the review).

| # | review finding | what changed |
|---|---|---|
| 1 | The operator notes said 40-60 dB, "keep `-a 0`" and -60 to -75 dBm at the C5. With the amp off the best is about -80 dBm through 40 dB and -100 dBm through 60 dB | "Playing them through a cable" rewritten: 40-50 dB and never 60 dB, a sweep with the amp off and then on, the level table, and the optional `--backoff-db 1` file. The intro says 40-50 dB |
| 2 | The TX command had no `-p 0`, and nothing cleared a stored bias-T rule | `-p 0` in the command, `hackrf_biast -R -t off -o off -b 0` once per session, Mayhem antenna bias off, an optional DC block |
| 3 | The loop is seamless in RF, but it repeats identical frames, and Kismet's duplicate filter stalls per-device counts below about 85 % reception | "Looping and Kismet's duplicate filter" under "Ready test files": judge by the source count, UART0 or `compare_capture.py`; a 60 s scenario would lower the threshold to about 43 % |
| 4 | The explanation of gr-ieee802-11's misses was wrong | "Why gr-ieee802-11 misses them": a stale-buffer defect in its Viterbi decoder that hits frames with very few pad bits (`check/pad_analysis.py`) |
| 5 | There was no control test | The control file (made by the reviewer with this generator) and how to read it |
| 6 | The "-87 dBr" spectrum figure is the float waveform's, not the int8 files' | Known limits give the int8 floor of about -37 dBr (`check/spectrum_floor.py`) |
| 7 | `--seed` is the old register-state convention, not the 2016+ SCRAMBLER_INITIAL_VALUE | The docstring and `--help` say so; new `--scrambler-init`; `scrambler_init` in the `.json` |
| 8 | `--timing pcap` wrote records without a timestamp back to back | They now get `--gap-ms` of silence before and after them, and the script logs how many |
