# rf-testgen: test-signal generators for the cabled RF test

The files the cabled receive test of an ESP32-C5 board plays through a HackRF One
([Guide: Cabled RF Test](../../docs/wiki/Guide-Cabled-RF-Test.md) in the wiki): IEEE 802.11p
(ITS-G5) frames on channel 180, a Wi-Fi control signal on channel 177, and IEEE 802.11bd (NGV)
packets for the firmware's NGV detector.

**These tools write files and nothing more.** None of them transmits, opens a radio, or talks to a
HackRF. Playing a file is transmitting, and is the operator's job, under these rules:

- **Cabled only.** HackRF ANTENNA port, then coax and attenuators, then the board's antenna connector.
  No antenna anywhere in the chain, and never transmit into an open port. 5855-5925 MHz is the ITS
  band: nothing goes over the air.
- **Attenuators: 30 dB at 5.9 GHz** (one 30 dB pad, or 20 dB + 10 dB, every part rated DC-6 GHz),
  never below 30 dB. Through 30 dB even a HackRF One at its documented maximum puts at most -30 dBm on
  the board, 35 dB under the ESP32-C5's +5 dBm maximum input; 50 or 60 dB is too much at 5.9 GHz (on
  the first cabled bench, 60 dB gave no reception at all, and 30 dB needed `-x 40 -a 1`).
- **Minimum gain first**: `-x 0 -a 0 -p 0` in every `hackrf_transfer` command, then the gain steps of
  the guide. `-n` in every command, so that each run ends by itself.
- **The USB rate**: hackrf_transfer's line every second must show 2 x the sample rate in MB/s (40.0 at
  20 MS/s). A PC that cannot keep up corrupts frames silently; use the 12.5 MS/s files there.
- **Bias-T off**: `hackrf_biast -R -t off -o off -b 0` once per session, before any transmit (the
  HackRF may also be used to power LNAs).
- The HackRF is a signal generator here, never a receiver. The guide's safety checklist (S1-S8) comes
  before every transmit.

## What is here

| Path | What |
|---|---|
| `its11p/` | The 802.11p IQ generator (`its11p_iq.py`), the input pcaps from the repository's ITS-G5 test frames (`make_its_pcap.py`), the exact recipe of every test file and of the 802.11a control file (`make_test_files.py`), the after-test check of a Kismet capture (`compare_capture.py`), and the two self-checks (`check/`). [its11p/README.md](its11p/README.md) |
| `ngv/` | The NGV generator, reference receiver and 802.11p view (package `ngv/ngv/`), its test suite (`ngv/tests/`), the file builder (`ngv/tools/make_outputs.py`) and the gr-ieee802-11 cross-check tools (`ngv/tools/gr_*.py`). [ngv/README.md](ngv/README.md) |
| `vectors/` | Small fixtures the repository's tests and the guide use: `its11p/its_ch180_scenario_30s.pcap` and `its_ch180_single_cam.pcap` (the MPDUs inside the 802.11p files, for `compare_capture.py`), `ngv/ngv_as_11p.pcap/.json` and `ngv/ngv_capable_flag.pcap/.json` (the NGV test vectors that `tests/c/test_its_decode.c`, `tools/fake_board.py` and `tests/kismet_e2e.sh` take their values from, and that `tests/c/run_its.sh` replays) |
| `its11p/check/test_rates.py`, `ngv/tests/test_rates.py` | The 12.5 MS/s output (`make_test_files.py --msps 12.5`, `make_outputs.py --fs 12.5e6`): the 5/4 resampler's filter, the bursts against an exact resampling, and every burst brought back to 10 MS/s decoded byte for byte |
| `test_vectors.py` | Regenerates every file in `vectors/` in a temporary folder and compares them byte for byte (the JSON with LF line ends, as git keeps them; only off the platform the vectors were made on, Windows with numpy 2.5.4, may the octets after the first 7 of the `ngv_as_11p.pcap` frames, the model receiver's reading of NGV symbols, differ: they did on Linux, and the file then gets a `WARN` line instead of `PASS`) |

## Requirements

- **Python 3 with numpy** for everything that makes or checks files (made and tested with Python
  3.13.2 and numpy 2.5.4 on Windows 11; the GNU Radio parts of the 802.11p self-checks run under
  the Python 3.12 of their Linux container). `compare_capture.py` needs no package.
- **Optional, only for the oracle cross-checks:** GNU Radio 3.10 with gr-ieee802-11 and gr-foo,
  installed by `its11p/check/run_all.sh conda` into the Docker volume `hwtest-conda` and run in
  capped throw-away containers (`docker run --rm --cpus=2 --memory=4g`, the volume read-only).

## Where the files go

The IQ files are large: about 11.4 GB for the 802.11p set (4.2 GB without the `.c16` twins, which
PortaPack Mayhem cannot play) and about 18 GB for the NGV set (about 6 GB with `--no-c16`). A
repository is often in a cloud-synced folder (OneDrive, Dropbox and the like), and `hackrf_transfer`
reads 40 MB/s, so every generator takes an explicit output folder; use a local folder on an SSD,
outside the repository and outside any synced folder, such as `C:\hwtest\`:

```
python tools/rf-testgen/its11p/make_test_files.py --out C:/hwtest/its
python tools/rf-testgen/ngv/tools/make_outputs.py --seconds 30 --out C:/hwtest/ngv
```

For a PC that cannot feed hackrf_transfer 40 MB/s (on the first cabled bench, a Windows PC managed
only 26-30 MB/s with every Windows build tried), the 802.11p files and the 10 MHz NGV files at
12.5 MS/s (25 MB/s), `.cs8` only, each set in its own folder (about 2.3 GB and 3 GB):

```
python tools/rf-testgen/its11p/make_test_files.py --msps 12.5 --out C:/hwtest/its12p5
python tools/rf-testgen/ngv/tools/make_outputs.py --seconds 30 --fs 12.5e6 --out C:/hwtest/ngv12p5
```

They are played with `-s 12500000 -b 10000000`. The 20 MHz signals (`ngv20`, the 802.11a control
file) have no 12.5 MS/s form: they need a host that sustains 40 MB/s.

`make_test_files.py` refuses a folder inside the repository. As a backstop, `.gitignore` keeps
`out/`, `work/` and IQ files (`.cs8`, `.c16`, `.cu8`, `.cf32`) under `tools/rf-testgen/` out of git.
The self-checks' downloads, intermediate files and logs go to a work folder outside the repository
too, `RFTEST_WORK`.

## Running the suites

From the repository root:

| Suite | Command | Needs |
|---|---|---|
| The fixtures | `python tools/rf-testgen/test_vectors.py` | Python, numpy |
| The NGV tests | `cd tools/rf-testgen/ngv && python tests/run_tests.py`: 97 tests, 4972 cases without the variables. With `NGV_OUT` set to the `make_outputs.py --out` folder and `NGV_TAVILDAR_H` to a copy of tavildar/LDPC's `LdpcC/WiFiLDPC.h` ([ngv/README.md](ngv/README.md) section 5), 5178 cases; without them the tests of the generated files and that cross-check are skipped | Python, numpy |
| 802.11p SELF-CHECK 1 | `RFTEST_WORK=C:/hwtest/work sh tools/rf-testgen/its11p/check/run_all.sh fetch`, then `... run_all.sh check1`: the IEEE 802.11 worked OFDM example (56 checks; `fetch` downloads and md5-checks liquid-wlan's tables, the 1999 draft and gr-ieee802-11's `wifi_phy_hier.grc` at the pinned commit), the input parsing and `test_rates.py`. Each step's exit status is non-zero if a check fails | Python, numpy, curl, a POSIX shell (Git Bash); no Docker |
| 802.11p SELF-CHECK 2 | `... run_all.sh conda` once, then `... run_all.sh check2`: gr-ieee802-11 as an independent receiver and transmitter | Docker and the volume above |
| The generated 802.11p files | `RFTEST_WORK=... RFTEST_OUT=C:/hwtest/its sh tools/rf-testgen/its11p/check/run_all.sh delivered`: the int8 spectrum floor and a gr-ieee802-11 re-decode of every `.cs8` | Docker and the volume above |

No CI job runs them.

## Licence and provenance

MIT, like the rest of the repository (see [LICENSE](../../LICENSE)); each source file carries the
line `SPDX-License-Identifier: MIT`. The code was written for this project from IEEE Std
802.11-2024 and ETSI EN 303 797, which are cited by clause, table and equation number and not
quoted. The ITS-G5 test frames come from `tools/fake_board.py`; the signed CAM's secured
GeoNetworking packet in them is a test packet of Vanetza (LGPL-3.0), used as test data only. The LDPC matrix prototypes in
`ngv/ngv/ldpc_tables.py` equal those of tavildar/LDPC (MIT), whose copyright notice the file
carries. GNU Radio, gr-ieee802-11 and gr-foo (GPL-3.0) are installed separately (the `gr_*` check
scripts import them at run time inside a throw-away container), and the
self-checks' reference data (liquid-wlan's tables, GPL, the public draft IEEE 802.11-99/107, and
gr-ieee802-11's `examples/wifi_phy_hier.grc`, GPL-3.0, at a pinned commit, md5-checked, whose pilot
and sync sequences SELF-CHECK 1 reads on the host, outside any container) are downloaded at check
time: none of them is in the repository ([CREDITS.md](../../CREDITS.md)).
