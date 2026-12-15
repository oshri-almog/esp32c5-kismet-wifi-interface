# End-to-end conducted-bench test harness

This folder documents the **hardware, receive/decode end-to-end test**: a phone
running the Kismet Remote app, an RTL-SDR dongle (and the ESP32-C5 boards), and a
Kismet server, fed by synthetic signals played out of a HackRF over coaxial cable.
It gathers the procedure, the hardware notes, a results template, and the helper
scripts that drive the phone and read Kismet.

It is the counterpart to the **automated** end-to-end tests in `tests/`, which
need no hardware. The two together cover the receive side of the project:

| | What it exercises | Hardware |
|---|---|---|
| `tests/sdr_e2e.sh` | Kismet's side of the dongle decoders (UAT/1090, radiosondes, VDL2, ACARS, HFDL, FLARM band, Inmarsat Aero, Iridium) by replaying JSON records into a throwaway Kismet, the way the app sends them | none |
| `tests/kismet_e2e.sh`, `tests/remote_e2e.sh` | a fake board (`tools/fake_board.py`) through the C and Python capture helpers into a real Kismet: Wi-Fi, BLE, 802.15.4, ITS-G5 and the NGV detector | none |
| `tests/rid_e2e.sh` | the fake board's drone (Open Drone ID) into Kismet as a Drone / UAV device | none |
| `tests/docker_smoke.sh` | the Docker image end to end | none |
| **this folder** | the whole chain with **real** radios: HackRF -> cable + attenuators -> dongle -> phone + app -> Kismet | HackRF, attenuators, dongle, phone, boards |

The automated tests prove the decoders and Kismet phys behave on known records.
The conducted bench proves the *radios and the app on the phone* actually receive
and decode a signal off the air interface, through the real USB and websocket path,
into Kismet.

## Safety: conducted only, never over the air

> **Read this before touching a HackRF.** Every test here is **conducted**: the
> HackRF's ANTENNA port is cabled through **at least 60 dB of attenuators** into
> the RTL-SDR dongle (and, for the Remote ID path, one board to another through a
> 30 dB pad). **No antenna anywhere in the chain. Nothing is ever transmitted over
> the air.**
>
> Most of these signals are aviation, satellite and safety-of-life systems (ACARS,
> VDL2, HFDL, FLARM, Inmarsat Aero, Iridium, drone Remote ID, radiosondes).
> **Transmitting on these frequencies is illegal**, and playing a file out of a
> HackRF is transmitting. The attenuators set the level and, more importantly, keep
> the RF inside the coax. See [HARDWARE.md](HARDWARE.md) for the chain and the level
> budget, and the wiki's [Guide: Cabled RF Test](../../docs/wiki/Guide-Cabled-RF-Test.md)
> for the full safety checklist (written for the board's ITS-G5 mode, but the rules
> are the same).

## Lab vs real world: what has and has not been received

The decoders and Kismet phys have been verified two ways: with records replayed
into Kismet (the automated `tests/sdr_e2e.sh`), and **conducted**, with the app on
a real phone and a real dongle receiving synthetic signals over the cable (this
folder; results on 2026-12-14 and re-run on the release build 2026-12-15).

**None of the aircraft, satellite or radiosonde links has been received live, off
a real transmitter, over the air.** The signals are synthetic: test identities
(ICAO `f0xxxx`, registrations `TEST01`-`TEST08`, flights `TST00x`), positions
within one degree of 0N 0E. Real traffic may carry framing, timing and edge cases
the recordings do not. UAT on 978 MHz and the radiosonde decoders have had the most
exercise; the v0.3.0 aircraft links (VDL2, VHF ACARS, HFDL, FLARM/OGN/ADS-L,
Inmarsat Aero, Iridium) have only ever been seen on the conducted bench. The wiki's
[Aircraft and Radiosondes: what has been checked, and what has not](../../docs/wiki/Aircraft-and-Radiosondes.md)
tracks this per link.

The board's own ITS-G5 (802.11p) receive path has a separate cabled test on the
wiki, [Guide: Cabled RF Test](../../docs/wiki/Guide-Cabled-RF-Test.md); its
802.11bd (NGV) detector has not been tried with RF at all.

## The transmit side is not public

The scripts and procedure here are the **receive/decode** side: they live in this
public repository because the decoders do. The **transmit-side generators and the
IQ recordings are deliberately not public** — they synthesize transmittable
waveforms for safety-of-life systems. They live in a separate private repository,
`oshri-almog/esp32c5-kismet-rf-testgen-tools`.

Where a step below needs a recording, it is written as a `<recording>.cs8`
placeholder, with the plan it must satisfy (centre frequency, sample rate, format).
Produce it with the private generator, or record your own equivalent. A recording
is interleaved signed 8-bit I/Q (`.cs8`) at the stated centre and sample rate,
carrying the test identities the procedure expects.

(The in-repo generators under `tools/rf-testgen/` are a different thing: they make
the 802.11p / 802.11bd files for the board's ITS-G5 cabled test, not the dongle
links covered here.)

## Files here

| File | What it is |
|---|---|
| [README.md](README.md) | this overview |
| [HARDWARE.md](HARDWARE.md) | the hardware, the attenuator chain, which dongles hear HF, the wiring diagram, the Windows HackRF throughput limit |
| [PROCEDURE.md](PROCEDURE.md) | the step-by-step conducted-bench procedure, per feature |
| [RESULTS-TEMPLATE.md](RESULTS-TEMPLATE.md) | a blank results table and environment block to fill in |
| [scripts/env.example](scripts/env.example) | the environment variables the scripts read |
| [scripts/set-source.sh](scripts/set-source.sh), [scripts/set-source.py](scripts/set-source.py) | write the app's dongle settings over adb, boards off |
| [scripts/start-capture.sh](scripts/start-capture.sh) | set the dongle and press Start capture in the app |
| [scripts/status.sh](scripts/status.sh) | read Kismet's ADS-B extension and IRIDIUM status counters |
| [scripts/tap.sh](scripts/tap.sh) | tap an on-screen element by its text (used to press Start) |

The scripts are POSIX `sh`, env-var driven, with no private values baked in. They
drive an Android phone over `adb` and read Kismet over its REST API. Copy
`env.example`, set your own addresses and serials, and source it before running
them.
