This guide is a cabled receive test of an ESP32-C5 board in the firmware's ITS-G5 mode: a HackRF One plays test files into the board's antenna connector through a coaxial cable and 30 dB of attenuators. It answers two questions that only a real signal can: does the board receive 802.11p frames on channel 180 (5900 MHz, 10 MHz wide), and what does it do with an 802.11bd (NGV) packet ([the NGV detector](ITS-G5-Capture#the-ngv-detector-experimental)). A first bench on 2026-11-24 answered the first: a board received the 802.11p file on channel 180, 996 of 1200 frames byte for byte (section 3). The second has not been tried with RF yet.

The HackRF is used **only as a signal generator, over a cable, through attenuators, with no antenna anywhere**; it never receives in this test, and the board never transmits. The test files come from the project's test-signal generators in `tools/rf-testgen/`, which only write files: nothing in this repository transmits. Playing a file is transmitting, with a signal source of your own, so it needs the right to use 5.9 GHz where you are. The 5855 to 5925 MHz band is reserved for ITS, which is safety-related: everything here stays inside the coax.

This guide covers the board's ITS-G5 mode only. The Android app's RTL-SDR presets (UAT, the radiosondes and the aircraft links) were tested on a bench of the same kind, a HackRF playing test recordings over a cable through 60 dB of attenuators into an RTL-SDR dongle, with nothing sent over the air: the results are on [Aircraft and Radiosondes](Aircraft-and-Radiosondes#what-has-been-checked-and-what-has-not). Those recordings, and the programs that made them, are not in the repository.

The sections are in the order to follow. Do not skip the safety checklist (section 1); it is repeated as a gate just before the transmit command (6.5). The test files' own notes (`NAME.json` of the NGV files) point at these section numbers.

> **Note:** Generate the test files into a local folder on an SSD, outside the repository and outside any cloud-synced folder (OneDrive, Dropbox and the like), such as `D:\rf-test\`. Each 30 s file is 1.2 GB, and `hackrf_transfer` reads it at 40 MB/s (25 MB/s for the 12.5 MS/s files); a synced or slow drive can starve it. Both generators write only to the folder given with `--out`, the 802.11p one refuses a folder inside the repository, and the repository's `.gitignore` keeps IQ files out of it.

> **Note:** A 20 MS/s file needs a PC that keeps `hackrf_transfer` fed at **40 MB/s**, without a break. On the first cabled bench (2026-11-24) a Windows PC delivered only about 26 to 30 MB/s with every Windows build of the HackRF tools tried (PothosSDR 2021, radioconda 2024.02.1, conda-forge 2026.01.3), on a hub or a root port alike, so every 20 MS/s file underran, and even a 9.6 MS/s file did. An underrun silently corrupts frames, long ones first. Check the rate first (6.6). For such a PC the 802.11p files and the 10 MHz NGV files also come at **12.5 MS/s** (25 MB/s), the same frames resampled; a 5/8 resample of the 20 MS/s file gave 996 of 1200 802.11p frames byte-exact there. The 20 MHz files (`ngv20` and the control file) need a host that sustains 40 MB/s, Linux for example.

## 1. Safety checklist

Read it first, and tick every line before every transmit.

| # | Check |
|---|---|
| S1 | **No antenna** on the HackRF's ANTENNA port, on the board's antenna connector, or anywhere in the chain. Remove the board's own FPC or whip antenna; a U.FL socket takes one plug only. |
| S2 | **Attenuators in place before any transmit command: at least 30 dB in total**, every part rated to 6 GHz, between the HackRF and the board (section 3 has the worst case). |
| S3 | **Never transmit into an open port.** The HackRF's ANTENNA port is connected through the whole chain to the board whenever `hackrf_transfer -t` runs. Never run it "just to see" with nothing connected, or with only a cable hanging off it. |
| S4 | **Antenna power (bias-T) off.** Once per session, run `hackrf_biast -R -t off -o off -b 0` (6.3), then pass `-p 0` in every command. `hackrf_transfer` sets the port's power only when `-p` is given, and a bias-T rule set earlier with `hackrf_biast -t on` (for example to power an LNA) switches the bias-T on whenever the HackRF starts to transmit, after `-p 0`. In PortaPack Mayhem, switch antenna bias off before entering HackRF mode. Optional: an SMA DC block in the chain. |
| S5 | **Start at minimum gain**: `-x 0 -a 0`. Raise it in steps, and only as far as needed (section 5). |
| S6 | **The frequency typed exactly**, in Hz: `-f 5900000000` for ITS-G5 and the 10 MHz NGV files, `-f 5905000000` for `ngv20`, `-f 5885000000` for the control test. A dropped zero puts the signal somewhere else entirely. |
| S7 | **Stop before touching the cabling.** Let the run end (`-n`) or press Ctrl+C, then unplug the HackRF's USB, and only then change the cabling (6.7). |
| S8 | **The HackRF's ANTENNA port** (the SMA marked ANTENNA), not CLKIN or CLKOUT, **of the HackRF cabled to the board**: with more than one HackRF on the PC, unplug the others, or pass `-d <serial>` of that one to `hackrf_biast` and to every `hackrf_transfer` (6.3). |

HackRF One is not certified for any transmission ([HackRF One documentation](https://github.com/greatscottgadgets/hackrf/blob/main/docs/source/hackrf_one.rst)).

## 2. Parts

| Part | What to use | Notes |
|---|---|---|
| Signal source | HackRF One (with or without a PortaPack), USB cable to the PC | A PortaPack must be in **HackRF mode** (6.3) |
| Attenuators | **30 dB in total: one 30 dB pad, or 20 dB + 10 dB**, SMA, **rated DC to 6 GHz** | For example Mini-Circuits VAT-20+ and VAT-10+ (DC to 6 GHz, 1 W, SMA male to female; [K1-VAT+ kit datasheet](https://www.mouser.com/datasheet/2/1030/K1_VAT_2b-1826374.pdf)). The total never goes below **30 dB**. 50 or 60 dB is too much at 5.9 GHz: through 60 dB the board received nothing on the first bench (section 3). A 3 dB or 6 dB pad is handy for finer steps. |
| Cable | One short SMA male to male coaxial cable rated to 6 GHz, such as RG316 or a semi-rigid jumper | The attenuators can also stack straight onto the HackRF's port, the cable last |
| Adapter to a U.FL board | **U.FL (IPEX MHF I) plug to SMA female pigtail**, 1.13 mm or 1.37 mm cable, 10 to 15 cm, rated to 6 GHz | The Seeed XIAO ESP32-C5's connector is a U.FL socket on the chip's RF input ([Seeed wiki](https://wiki.seeedstudio.com/xiao_esp32c5_getting_started/)). A U.FL plug clicks on; pull it straight off with a U.FL tool, not by the cable. U.FL is rated for only about 30 matings. |
| Adapter to an SMA board | SMA male to male barrel, or the cable straight in | **Check SMA against RP-SMA.** Many Wi-Fi boards have RP-SMA, and an SMA plug in an RP-SMA jack has no centre pin and passes almost nothing |
| Optional | SMA DC block (inner and outer), rated to 6 GHz | Protects the board from a forgotten bias-T (S4) |
| Optional | SMA 50 Ω terminator | Caps the HackRF's port whenever the chain is not connected |
| For the UART0 log | **USB-to-UART adapter with 3.3 V logic** (CP2102, CH340 or FT232 type) and three jumper wires | The board logs to UART0, not to its USB port ([Firmware Protocol](Firmware-Protocol#uart0-log)): 115200 baud, 8N1, TX on GPIO11, RX on GPIO12. On the **Seeed XIAO ESP32-C5** they are pads **D6 (GPIO11, TX)** and **D7 (GPIO12, RX)** ([Seeed's pin table](https://wiki.seeedstudio.com/xiao_esp32c5_getting_started/)): adapter RX to D6, adapter TX to D7, GND to GND, and the adapter's 3.3 V or 5 V pin left unconnected, as the board is powered from its USB-C. The log is then on **the adapter's own serial port** (a second COM port, or `/dev/ttyUSB0`), read with any terminal at 115200; the board's USB-C port carries the capture to Kismet. A devkit with two USB connectors has UART0 on the one marked UART |
| Not used | **No antennas** | |

The chain, with nothing else in it:

```text
HackRF ANTENNA port - 30 dB (or 20 dB - 10 dB) - [DC block] - SMA cable - U.FL pigtail - board's antenna socket
```

## 3. Level budget

### Sources

| Quantity | Value | Source |
|---|---|---|
| HackRF One maximum TX power, 4000 to 6000 MHz | **-10 dBm to 0 dBm, falling as the frequency rises**, so close to -10 dBm at 5.9 GHz | [hackrf_one.rst](https://github.com/greatscottgadgets/hackrf/blob/main/docs/source/hackrf_one.rst), typical maximum transmit power |
| HackRF TX gain stages | RF amp: off, or **about 11 dB**, less at high frequencies; IF (TX VGA, `-x`): **0 to 47 dB in 1 dB steps** | [setting_gain.rst](https://github.com/greatscottgadgets/hackrf/blob/main/docs/source/setting_gain.rst) |
| Level of the test files | Bursts **16.9 dB** (6 Mb/s), 18.4 dB (3 Mb/s) and 17.0 dB (12 Mb/s) under a full-scale tone; peaks 6 dB under full scale. The NGV files are at the same level (RMS -16 to -18 dBFS) | The generators' own output (`generate.log`, `NAME.json`) |
| ESP32-C5 5 GHz receive sensitivity (20 MHz 802.11a) | 6 Mb/s **-94 dBm**, 12 Mb/s -92 dBm, 24 Mb/s -87 dBm (typical) | [ESP32-C5 datasheet v1.5](https://documentation.espressif.com/esp32-c5_datasheet_en.pdf), Table 6-10 |
| ESP32-C5 maximum receive level | **+5 dBm** (802.11a 6 Mb/s), 0 dBm (54 Mb/s) | Datasheet v1.5, Table 6-11 (no damage level is given) |
| ESP32-C5 5 GHz centre frequencies | **5180 to 5885 MHz**, so 5900 MHz is outside the datasheet's range | Datasheet v1.5, Table 6-7 |
| 802.11 minimum sensitivity, 10 MHz channels | 3 Mb/s -85 dBm, 6 Mb/s -82 dBm, 12 Mb/s -77 dBm | IEEE Std 802.11-2024, 17.3.10.2, Table 17-21 |
| 802.11 receiver maximum input level | -30 dBm | IEEE Std 802.11-2024, 17.3.10.5 |

A 10 MHz 802.11p signal is the 20 MHz 802.11a waveform at half the clock. It has half the noise bandwidth, so an ideal receiver gains 3 dB: 6 Mb/s at 10 MHz would sit near the 12 Mb/s 802.11a figure less 3 dB, about -95 dBm. That holds only if the board's undocumented 802.11p mode works as intended at a frequency outside its specification; this test finds out.

### Estimate

The estimate is the burst power at the HackRF's port, taking the maximum as -10 dBm at full scale with the amp on and `-x 47`:

`P_HackRF ≈ -10 - 17 - (47 - x) - (11 if the amp is off) dBm`

The level at the board is `P_board = P_HackRF - attenuation - about 1.5 dB` (cable, pigtail and adapters at 5.9 GHz).

| HackRF setting | At the HackRF's port | Board, **30 dB** | Board, 40 dB | Board, 60 dB |
|---|---|---|---|---|
| `-a 0 -x 0` (start) | ≈ -85 dBm | ≈ -117 | ≈ -127 | ≈ -147 |
| `-a 0 -x 20` | ≈ -65 dBm | ≈ -97 | ≈ -107 | ≈ -127 |
| `-a 0 -x 47` | ≈ -38 dBm | ≈ -70 | ≈ -80 | ≈ -100 |
| `-a 1 -x 30` | ≈ -44 dBm | ≈ -76 | ≈ -86 | ≈ -106 |
| `-a 1 -x 40` | ≈ -34 dBm | ≈ **-66** | ≈ -76 | ≈ -96 |
| `-a 1 -x 47` (maximum) | ≈ -27 dBm | ≈ **-59** | ≈ -69 | ≈ -89 |

- **The table is an upper bound; the bench came out lower.** On the first cabled bench (2026-11-24, one HackRF One with a PortaPack, a Seeed XIAO ESP32-C5 on a U.FL pigtail):
  - through **60 dB** the board received **nothing**, not even at `-a 1 -x 47`, at 5745 MHz in its ordinary Wi-Fi mode, where the table predicts about -89 dBm, 5 dB above the datasheet's sensitivity; the board heard real access points on other 5 GHz channels at the time;
  - through **30 dB** the 802.11p file on channel 180 gave **996 of 1200 frames, all byte-exact, at `-a 1 -x 40`** (the 12.5 MS/s file; 123-octet CAMs 89 %, 144-octet DENMs 87 %, the 363-octet signed CAMs 68 %, a pattern that the host's not quite full USB rate may explain as much as the level).

  The HackRF's documentation gives a 10 dB range, the amp's gain falls with frequency, nothing was measured with a power meter, and the board's 802.11p mode works outside its datasheet range. So plan on **30 dB at 5.9 GHz**, the amp on, and `-x` up to the 40s.
- **At minimum gain the board sees nothing.** That is expected: `-x 0 -a 0` only proves that the chain is safe.
- **No risk of damage through 30 dB: the worst case.** HackRF One's documented maximum at 4 to 6 GHz is 0 dBm at most (the top of its -10 to 0 dBm range), with the amp on, full gain and a full-scale tone. Through 30 dB that is **-30 dBm at the board** before any cable loss: 35 dB under the ESP32-C5's +5 dBm maximum receive level and no more than 802.11's -30 dBm receiver maximum input. The test files' bursts are 17 dB under full scale, so they reach at most about -47 dBm. Even a unit 15 dB stronger than its documented maximum, +15 dBm (the most HackRF One is documented for at any frequency, below 2150 MHz), would put -15 dBm on the board, still 20 dB under +5 dBm. The attenuators set the level and keep the RF in the coax; never use less than 30 dB.
- **A hotter file is optional.** The test files back off 6 dB. A peak at -1 dBFS gives 5 dB more with no clipping: the generator scales to the largest peak and counts clipped samples (it prints `clipped samples: cs8 0`). Make one only if 30 dB at full gain is still not enough (never take out attenuation instead), from the repository root:

  ```bash
  python tools/rf-testgen/its11p/its11p_iq.py tools/rf-testgen/vectors/its11p/its_ch180_scenario_30s.pcap -o D:/rf-test/its/its_ch180_6mbps_20msps_hot --rate 6 --fs 20e6 --timing pcap --duration-s 30 --seed random --random-seed 180 --backoff-db 1 --formats cs8
  ```

  For a PC that plays only the 12.5 MS/s files (6.6), the same at 12.5 MS/s, played with `-s 12500000 -b 10000000 -n 750000000` like the other 12.5 MS/s files:

  ```bash
  python tools/rf-testgen/its11p/its11p_iq.py tools/rf-testgen/vectors/its11p/its_ch180_scenario_30s.pcap -o D:/rf-test/its12p5/its_ch180_6mbps_12p5msps_hot --rate 6 --fs 12.5e6 --timing pcap --duration-s 30 --seed random --random-seed 180 --backoff-db 1 --formats cs8
  ```
- **Kismet's dBm in ITS-G5 mode is not calibrated**: the driver does not know the radio was retuned to 10 MHz ([ITS-G5 Capture](ITS-G5-Capture#limits)). Note it, but trust the packet counts.

## 4. Files

### Generate the files first

The files are not in the repository; they are made from it, the same bytes every time. You need Python 3 with numpy (they were made with Python 3.13.2 and numpy 2.5.4 on Windows). From the repository root:

```bash
python tools/rf-testgen/its11p/make_test_files.py --out D:/rf-test/its
python tools/rf-testgen/ngv/tools/make_outputs.py --seconds 30 --out D:/rf-test/ngv
```

For a PC that cannot feed 40 MB/s (6.6), the 12.5 MS/s sets, each into its own folder:

```bash
python tools/rf-testgen/its11p/make_test_files.py --msps 12.5 --out D:/rf-test/its12p5
python tools/rf-testgen/ngv/tools/make_outputs.py --seconds 30 --fs 12.5e6 --out D:/rf-test/ngv12p5
```

| Command | Writes | Size | Time on the test PC |
|---|---|---|---|
| `make_test_files.py` | the 802.11p files, the control file, their input pcaps and `generate.log` | about 11.4 GB; 4.2 GB with `--no-c16`, which leaves out the PortaPack Mayhem twins that Mayhem cannot play anyway (6.3) | under a minute (36 s) |
| `make_test_files.py --msps 12.5` | the same four 802.11p files at 12.5 MS/s, `.cs8` only, named `…_12p5msps`; no control file (a 20 MHz signal needs 20 MS/s) | about 2.3 GB | 20 s |
| `make_outputs.py` | the NGV files with `NAME.json` and `NAME.expected_11p.pcap` each, two small pcaps and `manifest.json` | about 18 GB; about 6 GB with `--no-c16` | about 8 minutes |
| `make_outputs.py --fs 12.5e6` | the four 10 MHz NGV files at 12.5 MS/s, `.cs8` only, named `NAME_12p5msps`; no `ngv20` (a 20 MHz signal) | about 3 GB | under 3 minutes |

Both scripts write only files. `tools/rf-testgen/its11p/README.md` and `tools/rf-testgen/ngv/README.md` document every option and how each file was checked.

### What to play

All in `D:\rf-test\its\` and `D:\rf-test\ngv\`. Check each copy's MD5 with `certutil -hashfile D:\rf-test\its\its_ch180_6mbps_20msps.cs8 MD5` in PowerShell, or `md5sum` on Linux.

| File | What it is | MD5 |
|---|---|---|
| `its_ch180_6mbps_20msps.cs8` | **Main file.** 30.000 s at 20 MS/s, 6 Mb/s (the ITS-G5 default rate on channel 180), three stations, 40 frames a second | `97baccf08829c8b446243f2341627fbd` |
| `its_ch180_3mbps_20msps.cs8` | The same frames at 3 Mb/s (BPSK 1/2, the most robust) | `238ab3f79651272fef0fdb56c7379110` |
| `its_ch180_12mbps_20msps.cs8` | The same frames at 12 Mb/s (16-QAM 1/2) | `6304069b309176b01253590a273f2293` |
| `its_ch180_6mbps_20msps_single.cs8` | One CAM in a 100 ms file (10 a second with `-R`) | `4b08eb5e4727a1ac4a06ceda64402699` |
| `its_ch180_scenario_30s.pcap` | The 1200 frames in every 30 s file, for `compare_capture.py`; also in `tools/rf-testgen/vectors/its11p/` | `d22b9909e77fe729073e87e0162bbf8b` |
| `wifi11a_ch177_12mbps_play20msps.cs8` | **Control file**: the same 1200 frames as a standard 20 MHz 802.11a signal at 12 Mb/s. Played at 20 MS/s on Wi-Fi channel 177 (5885 MHz), 15.000 s a loop, 80 frames a second (section 8) | `e993f992b4848df95e6efde719b5ca3e` |
| `ngv10_mcs0.cs8`, `ngv10_mcs3.cs8`, `ngv10_dcm.cs8`, `mixed.cs8`, `ngv20.cs8` | The NGV files (section 10) | in section 10 |

The 12.5 MS/s files, in `D:\rf-test\its12p5\` (`hackrf_transfer -s 12500000 -b 10000000`, 25 MB/s): the same frames, scrambler seeds and timing, resampled 5/4 from 10 MS/s, 750 MB per 30 s.

| File | What it is | MD5 |
|---|---|---|
| `its_ch180_6mbps_12p5msps.cs8` | **Main file** at 12.5 MS/s | `987ee6793f4702e224e5fb282d7a9c73` |
| `its_ch180_3mbps_12p5msps.cs8` | 3 Mb/s at 12.5 MS/s | `c92f0115c5051109e31e380fa80c2bb0` |
| `its_ch180_12mbps_12p5msps.cs8` | 12 Mb/s at 12.5 MS/s | `3f91e11e91364cafdd0fb86eee3a35b9` |
| `its_ch180_6mbps_12p5msps_single.cs8` | The single CAM at 12.5 MS/s | `d80d3c3c9e3541e913e221bef2b15ae8` |

The `.c16` and `.txt` twins are in PortaPack Mayhem's capture format, but Mayhem's Replay cannot play them (6.3).

What is in the 802.11p frames:

| Station (802.11 TA) | Station ID | Sends | Reports |
|---|---|---|---|
| `02:1A:2B:3C:4D:5E` | 1234567 (`0012D687`), passengerCar | a CAM every 100 ms, and its DENM 2 ms later: **20 frames a second** | 32.0853, 34.7818; 13.89 m/s (50 km/h); heading 90°; DENM cause stationaryVehicle (94/0) |
| `02:E5:C5:00:00:B1` | 3854893233 (`E5C500B1`) | a CAM every 100 ms: **10 frames a second** | the same position, speed and heading (a copy of the first car's CAM) |
| `FE:38:4C:E0:B8:90` | 1289795728 (`4CE0B890`) | a **signed** CAM every 100 ms: **10 frames a second** | 52.462597, 10.722045; ITS-AID 36; signer `127cff384ce0b890` |

All three are fictitious, the frames of the [fake board](Development-and-Testing#the-fake-board). A 30 s loop has 600 + 300 + 300 = **1200 frames**, all broadcast OCB data frames with GeoNetworking (EtherType 0x8947).

**All three send Duration/ID 0 here.** The fake board sends the signed CAM of `FE:38:4C:E0:B8:90` with Duration/ID 2, so that in the demo it stands for an 802.11bd station (Rel. 2 "yes" in the V2X tab). The 802.11p files keep the vector's 0, on purpose, so here all three are Release 1 stations: their Rel. 2 cell stays empty (its tooltip reads `No sign: Duration/ID 0 in N group-addressed frames ...`); the column only ever shows "yes" or nothing. The Release 2 check is section 10's `mixed` file. (`make_its_pcap.py --repo` checks the copied frames against the fake board's, that octet included.)

## 5. Gain steps

The gain cannot change while `hackrf_transfer` runs: each step is one run, which `-n` ends by itself after 60 s (two loops; 6.6), and then the same command with the next value. Write down Kismet's packet count for the source before and after each step, and report the difference: **Kismet's counts are cumulative** over its run, so a reading after a step includes every earlier step's frames. Reading the source's rate (frames a second) during the step does as well.

**Each station's reception comes from `compare_capture.py` on that step's own pcapng, not from the device counts.** On a Kismet at `cfe427074` (R1 differs, section 7), Kismet's duplicate filter (section 7) carries over from step to step, and every step plays the same 1200 frames (the 3 and 12 Mb/s files too). After one step with partial reception, which an upward sweep always has where reception begins, the stations' device counts stay well under what the board received (often a fifth to a half) at every later step, even at full reception, from the step's first second. Even on a Kismet started afresh, a step received at under about 90 % undercounts in its second loop (section 7), and those are the steps where reception starts and the sensitivity sweep. So for the station figures, restart Kismet before each step with pcapng logging on (`-T kismet,pcapng`, section 7), so each step has its own `Kismet-….pcapng`, and run `compare_capture.py` on that file with `--seconds 60`: it counts duplicates. It reads the whole file and cannot pick a part of it; a pcapng that covers several steps must first be cut, for example with Wireshark's `editcap -A "<step start>" -B "<step end>" Kismet-….pcapng step.pcapng`. Device counts are good only for the first 30 s after a fresh start, or for a step received at 90 % or more. Without restarts, judge each step by the source's count or UART0's `captured`, which keep duplicates.

1. **30 dB in the chain.** `-a 0` with `-x` = 0, 10, 20, 30, 36, 40, 44, 47.
2. **Still 30 dB, amp on.** `-a 1` with `-x` = 20, 30, 36, 40, 44, 47. On the first bench reception came at `-a 1 -x 40`.
3. **Nothing even at `-a 1 -x 47`:** do not take out attenuation (never below 30 dB). Check the USB rate (6.6), the cabling and the frequency, and run the control test (section 8).
4. Once frames come in steadily (about 40 a second), stop raising it. An optional sensitivity sweep: lower `-x` 1 dB at a time, 60 s a step, and note where the counts fall below 90 % (the source's count, or per station `compare_capture.py` on each step's own pcapng, as above).

## 6. Procedure

### 6.1 Before any cabling (no RF)

1. **Generate and check the files** (section 4).
2. **A Kismet with the ITSG5 phy**: one built with the current `kismet/add-to-kismet.sh` ([Building Kismet with ESP32-C5 Support](Building-Kismet-with-ESP32-C5-Support)), or a Docker image built from the current files ([Docker Reference](Docker-Reference)). The published images from `0.2.0` on (`0.3.0`, `latest`) have it; the v0.1.0 images do not. At start Kismet logs `Registered PHY handler 'ITSG5'`.
3. **The board on the current firmware**, which has the ITS-G5 mode and the NGV detector ([Flashing the Firmware](Flashing-the-Firmware)).
4. **Start the board's source in ITS-G5 mode on channel 180** and check that it is idle. Use your board's port:
   - Linux: `kismet -c esp32c5its-ttyACM0:name=v2x,type=esp32c5`
   - Windows, with the board on `COM5` and Kismet on another machine (API key in `KISMET_CAP_APIKEY`): `python -m esp32c5_kismet.remote --connect <kismet-host>:2501 --source esp32c5its-COM5:name=v2x`
   - Docker: `KISMET_SOURCES=esp32c5-ttyACM0:mode=its,name=v2x,type=esp32c5`, or `ESP32C5_MODE=its`, which names each board it finds after its port
   - The Android app: the board card's **V2X** chip, with *Off* under *802.11bd (NGV) detector*.

   Expect Kismet's message `v2x capturing (its)`: the first word is the source's name, which is the port's (such as `esp32c5its-COM5` or `esp32c5-ttyACM0`) when no `name=` is given. Expect also the source UUID `E5C50004-0000-0000-0000-<MAC>`. On UART0 ([Firmware Protocol](Firmware-Protocol#uart0-log)) the board logs `802.11p on, channel 180 (5900 MHz), receive only`, then every 10 s a line `ITS-G5 ch 180 of 1 (... ms) | captured N | dropped: ...`. Note N now: it should stay flat, since nothing is on the air. (UART0 needs the USB-to-UART adapter of section 2.)
5. **Stop the source, or unplug the board,** before cabling.

### 6.2 Cabling

Everything unpowered: the HackRF's USB unplugged, the board's USB unplugged.

1. Remove any antenna from the board and from the HackRF (S1).
2. Screw the attenuators onto the HackRF's **ANTENNA** port (S8): 30 dB in all (one 30 dB pad, or 20 dB and 10 dB). Add the DC block if you have one.
3. The SMA cable from the last attenuator to the pigtail's SMA end, or to the board's SMA jack (check SMA against RP-SMA).
4. Click the U.FL plug straight onto the board's socket, and relieve the cable's strain: tape the pigtail down, because a U.FL socket tears off easily.
5. Tighten SMA joints by hand, or with an 8 mm torque wrench (about 0.6 N·m). A loose SMA joint at 5.9 GHz loses several dB.

### 6.3 HackRF, antenna power off

1. Plug in the HackRF's USB. With a PortaPack: in Mayhem, check that antenna bias is off, then enter **HackRF mode** from the main menu, so that the PC drives it as a plain HackRF.
2. Run `hackrf_info` and check that one board is found. **If it lists more than one HackRF**, unplug the others, or note the `Serial number` of the one cabled to the board and add `-d <serial>` to the `hackrf_biast` command below and to every `hackrf_transfer` command in this guide and in the `NAME.json` files. Without `-d`, each tool opens whichever HackRF it finds first, so the bias-T reset and the transmission could go to a HackRF that is not the one cabled to the board, and need not go to the same one.
3. **Clear any bias-T rule**, and switch antenna power off now:

   ```bash
   hackrf_biast -R -t off -o off -b 0
   ```

   `-R` resets the bias-T settings to the device's default, `-t off` and `-o off` keep the bias-T off on entering TX and OFF, and `-b 0` switches it off at once (the usage text of `hackrf_biast`). By default the firmware switches the bias-T off when the radio goes idle, so this matters only if a rule was set, but it costs nothing. Every command below also has `-p 0` (S4).

   - **Which HackRF tools:** this guide's commands need the HackRF tools of release 2024.02.1 or later, as in radioconda's and conda-forge's `hackrf` package, or a build of the [HackRF release](https://github.com/greatscottgadgets/hackrf/releases): they have `hackrf_biast`, and `hackrf_transfer` there has `-B`. PothosSDR's older tool set (libhackrf 0.6) has no `hackrf_biast`, cannot set a bias-T rule, and its `hackrf_transfer` refuses `-B` (`invalid option -- B`, then its usage text, and nothing is sent). Use the newer tools. If PothosSDR's are all there is, leave `-B` off every command (no underrun count then, so judge the rate by the MB/s figure alone) and rely on `-p 0`; if a bias-T rule may have been set earlier with newer tools (to power an LNA, for example), clear it once with those tools.
   - **`hackrf_set_user_bias_t_opts() failed: feature not supported by installed firmware (-1005)` (exit status 1)**, libhackrf's text for `HACKRF_ERROR_USB_API_VERSION`, means current tools on HackRF firmware older than USB API 0x0108 (before 2024.02.1, or an older firmware inside a PortaPack's Mayhem). `hackrf_biast` has already switched antenna power off with `-b 0` before that step, and such firmware cannot hold a bias-T rule, so S4 is met: carry on with `-p 0` in every command, or update the HackRF's firmware (`hackrf_info` shows its version and API). With a PortaPack, Mayhem's antenna-bias setting still applies. On firmware older than USB API 0x0106 (before 2022.09.1), `hackrf_transfer -B` also prints `hackrf_get_m0_state() failed: feature not supported by installed firmware (-1005)` on a line of its own after each second's MB/s line, and once more at the end, instead of the underrun count and the `Transfer statistics`; the transmission is not affected. Leave `-B` off (judge the rate by the MB/s figure alone) or update the firmware.

**PortaPack Mayhem's Replay cannot play these signals.** Its Replay and Playlist apps take a `.C16` or `.C8` file with a `.TXT` of `center_frequency=` and `sample_rate=`, which the `.c16`/`.txt` twins are. But Mayhem refuses any sample rate above 5.5 MS/s, with **"Unsupported Replay sample rate."**, and sets a TX filter of at most 2.5 MHz, while an 802.11p signal needs at least 10 MS/s and about 8.3 MHz of filter (the details and the source lines are in `tools/rf-testgen/its11p/README.md`). If you open one anyway, the Replay screen's TX gain field and amp box act like `-x` and `-a`: set the gain to 0 and the amp off, and expect the refusal. **Use the PortaPack in HackRF mode with `hackrf_transfer` instead.**

### 6.4 The board in ITS-G5 mode on channel 180

1. Plug the board's USB back in and start its source as in 6.1, step 4.
2. Wait for `v2x capturing (its)` (or `<name> capturing (its)`), and on UART0 the status line on `ch 180`.
3. Open Kismet's web UI: the **Data Sources** panel, the device list, and the **V2X** tab.

### 6.5 Gate before transmitting

Go down S1 to S8 once more, saying each line aloud. Check the chain: attenuators, cable, pigtail, board, and no antenna anywhere.

### 6.6 Transmit, starting at minimum gain

In the folder that holds the files. Linux:

```bash
hackrf_transfer -t its_ch180_6mbps_20msps.cs8 -f 5900000000 -s 20000000 -x 0 -a 0 -p 0 -n 1200000000 -R -B
```

Windows PowerShell, with `hackrf_transfer.exe` from radioconda, conda-forge's `hackrf` package or the HackRF release, 2024.02.1 or later (use your path; PothosSDR's is too old for `-B`, 6.3):

```powershell
& "C:\Program Files\HackRF\bin\hackrf_transfer.exe" -t D:\rf-test\its\its_ch180_6mbps_20msps.cs8 -f 5900000000 -s 20000000 -x 0 -a 0 -p 0 -n 1200000000 -R -B
```

The same at 12.5 MS/s, for a PC that cannot feed 40 MB/s:

```bash
hackrf_transfer -t its_ch180_6mbps_12p5msps.cs8 -f 5900000000 -s 12500000 -b 10000000 -x 0 -a 0 -p 0 -n 750000000 -R -B
```

The flags, as `hackrf_transfer`'s usage text gives them:

| Flag | Meaning |
|---|---|
| `-t <file>` | Transmit from a file of interleaved signed 8-bit I/Q, which is what `.cs8` is |
| `-f 5900000000` | Centre frequency in Hz: channel 180 |
| `-s 20000000` | 20 MS/s, the rate the files were made for (`-s 12500000` for the `…_12p5msps` files). The default is 10 MS/s, which would play them at the wrong speed and width |
| `-x 0` | TX VGA (IF) gain, 0 to 47 dB in 1 dB steps |
| `-a 0` | RF amp off (`-a 1` on, about 11 dB) |
| `-p 0` | **Antenna port power (bias-T) off.** `hackrf_transfer` sets the port's power only when `-p` is given, and the amp only when `-a` is given; without them the board keeps its previous state, so always pass both. Do the `hackrf_biast` reset of 6.3 as well: a "TX: on" bias-T rule acts when the transmission starts |
| `-n 1200000000` | Stop after this many samples: 60 s at 20 MS/s (`-n 750000000` at 12.5 MS/s), so each run ends by itself. On Windows, a `hackrf_transfer` killed from outside (`taskkill`) stopped transmitting but stayed stuck, holding the HackRF until its USB was unplugged; `-n` or Ctrl+C avoid that |
| `-R` | Repeat: loops the file until `-n` samples are sent, or Ctrl+C. The 30.000 s files loop seamlessly: every station keeps its 100 ms period (± 2 ms of designed jitter) across the loop point too |
| `-B` | Prints buffer statistics with the line it prints every second, **underruns** among them (tools 2024.02.1 or later; an older `hackrf_transfer` refuses it, 6.3) |
| `-b` | Not needed for the 10 MHz files at 20 MS/s: the baseband filter defaults to the largest setting at or under 0.75 × the sample rate, **15 MHz** at 20 MS/s, which passes the ±4.2 MHz signal. `ngv20` and the control file need `-b 20000000`, the 12.5 MS/s files `-b 10000000` (the default there would be 9 MHz) |

What the console should show, once a second:

```text
40.0 MB / 1.000 sec = 40.0 MB/second, average power -36.2 dBfs, ... 0 underruns, ...
```

**Check the rate before judging reception.** It must be 2 × the sample rate in MS/s, every second: **40.0** at 20 MS/s, **25.0** at 12.5 MS/s, with **0 underruns** in the `-B` statistics. (Older tools, libhackrf 0.6 as in PothosSDR, refuse `-B`; run without it, as 6.3 says, they print the same figure labelled `MiB` and `amplitude` in place of `average power`, and no underrun count.) A lower rate means the PC cannot keep the HackRF fed: the HackRF then runs out of samples, and the bursts it was sending are corrupted, long frames first. On the first bench a Windows PC reached only 26 to 30 at 20 MS/s, even with `-c` (a plain tone, no file), with every Windows build tried and on a hub or a root port alike: 802.11p's 363-octet frames then came through at 1 %, the 123-octet ones a little better. If yours shows less than 40.0, use the 12.5 MS/s files, or a PC (Linux, for example) that sustains 40 MB/s for `ngv20` and the control file. Stop other heavy USB traffic and play from a local SSD either way.

The average power is -36.2 dBfs (6 Mb/s), -35.0 (3 Mb/s), -38.6 (12 Mb/s) or -35.9 (control). That is low because the bursts fill only about 1.2 % of the time.

Then step the gain as in section 5. Each step is one run of 60 s, then the same command with the next `-x` or `-a`. For another file, change the file's name; the single CAM is `its_ch180_6mbps_20msps_single.cs8` (10 frames a second from `02:1A:2B:3C:4D:5E`). Every repeat is the same frame, so on a Kismet at `cfe427074` the duplicate filter keeps that station's device count at 1 (section 7): judge that file by the source's count and UART0's `captured`, and measure reception with the main file.

### 6.7 Stop

- **Normally:** the run ends by itself after `-n` samples, or press Ctrl+C in the `hackrf_transfer` window. It prints `Exiting...`, and the HackRF's TX LED goes out. Do not kill it from another window (`taskkill`, Task Manager): on Windows that left a `hackrf_transfer` stuck, holding the HackRF until it was unplugged.
- **If it does not stop:** unplug the HackRF's USB cable. A HackRF One is powered from USB and stops at once. **A PortaPack with a battery (for example an H4M) keeps running on its battery**: switch it off with its power button as well.
- Only then touch the cabling (S7). Before taking the chain apart, unplug the HackRF, and cap its port with the terminator.

## 7. What success looks like

At a working level (frames steady, about -80 to -65 dBm by the estimate):

| Where | Expect |
|---|---|
| **Kismet's messages** | `Detected new ITS-G5 (V2X) station 02:1A:2B:3C:4D:5E, station ID 1234567`, and the same for `02:E5:C5:00:00:B1` (3854893233) and `FE:38:4C:E0:B8:90` (1289795728) |
| **Data Sources panel** | the ITS-G5 source's packet count rising by about **40 a second (1200 per 30 s)** |
| **Device list** | 3 **V2X Vehicle** devices: `passengerCar 0012D687`, `passengerCar E5C500B1`, and the signed station `… 4CE0B890`, on channel **180**, 5900 MHz. Their packets rise by about **20, 10 and 10 a second**. With `itsg5_hide_dot11=false`, the default, each also appears as a bare **Wi-Fi Client** under IEEE802.11 |
| **V2X tab** | the 3 stations in the table. The two unsigned cars both at 32.0853, 34.7818, 50 km/h, heading 90°, as arrows; the signed one at 52.462597, 10.722045. The first car's last message alternates between CAM and DENM |
| **Device details, V2X (ITS-G5)** | car 1: DENM cause `stationaryVehicle` (94/0). The signed station: ITS-AID 36, signer `127cff384ce0b890`, secured |
| **UART0** | `captured N` rising by about 400 every 10 s |
| **Signal** | Kismet's dBm rises with `-x`, though not necessarily 1:1 (section 3) |
| **Byte for byte** | after the run, from the repository root: `python tools/rf-testgen/its11p/compare_capture.py tools/rf-testgen/vectors/its11p/its_ch180_scenario_30s.pcap <Kismet-….pcapng> --seconds <play time>` says `RESULT: byte-exact`, with a reception ratio for each station (the same pcap is also in whichever folder `make_test_files.py` wrote, `D:\rf-test\its\` or `D:\rf-test\its12p5\`). Records that the board passed on with errors (the NGV detector's, if the source has `ngv=on` or `all`) carry the radiotap bad-FCS flag; `compare_capture.py` counts them on a line of their own, `not compared`. **Kismet writes no pcapng by default**, only its `.kismet` log: start it with `-T kismet,pcapng` (or put `log_types+=pcapng` in `kismet_site.conf`), or convert the `.kismet` log afterwards with `kismetdb_to_pcap -i Kismet-….kismet -o capture.pcapng` ([Guide: Exporting to Wireshark](Guide-Exporting-to-Wireshark)). Both keep the duplicates |
| **Rel. 2** | an empty cell for all three stations (the tooltip: `No sign: Duration/ID 0 in N group-addressed frames ...`): all send Duration/ID 0 in these files (section 4) |

**Kismet's duplicate filter and the loop** (a Kismet at `cfe427074`, the commit the project built before, which the bench used; R1 differs, below). Kismet drops a packet as a duplicate when it matches one of the last 1024 ([Kismet Configuration](Kismet-Configuration#filters-and-names)). A duplicate still counts in the source's packet count, the kismetdb and the pcapng, but not in a **device's** count. The file repeats every 30 s, with 1199 other frames between a frame and its repeat. So on a freshly started Kismet, if the board receives **less than 85 %** of them (1024 of 1199), the repeats of the second and later loops fall inside the window, and the device counts stall while the source's count goes on. **The window carries over** from run to run and from file to file for as long as Kismet runs, and all the 802.11p files and the control file carry the same 1200 frames: after a step with partial reception, the device counts stay low (often a fifth to a half of what was received; a step received at about 85 % or better leaves the next step's counts nearly intact) even at full reception, from the start of every later step, until Kismet is restarted (section 5). Unique packets from Kismet's other sources move the window on too, so with other boards capturing the threshold is lower. **A file whose loop holds fewer than 1024 distinct frames stalls the device counts from the second loop on at any reception**, because the whole first loop is still in the window: the single-CAM file (one frame, repeated, so its station's device count stays at 1) and `mixed` of section 10 (about 600 frames a loop, so `02:BD:00:00:00:0A` stops at 150 and `02:11:00:00:00:0C` at 300 at full reception). Measure reception by the **source's count**, UART0's `captured`, or `compare_capture.py` on the pcapng, which keeps duplicates; the device counts serve only for the first 30 s after Kismet was started afresh.

**On `kismet-2026-10-R1`**, the release the project builds now, a packet is a duplicate only when the same frame reached Kismet within 1 s of the earlier copy (upstream commit `d764e9379`). So the repeats of a 30 s loop, of a step or of another file count as new packets, and the stalls above should not happen there. That is read from R1's source; it has not been tried on the bench.

**What counts as a pass.** The three stations appear with their decoded fields, the source's count runs at about 40 a second at the higher gain steps, and `compare_capture.py` says byte-exact. A partial pass is some frames at the highest levels only. Write down the level step where reception starts.

**What to report back:** for each gain step, the source's packet count over that step and each station's reception ratio from `compare_capture.py` on that step's own pcapng (Kismet restarted with pcapng on before that step, section 5; otherwise leave the station figures out; do not report device counts for a step received at under 90 %), Kismet's signal in dBm, UART0's `captured` and `dropped`, and the MB/s figure `hackrf_transfer` printed. Also the attenuation, the cable parts, the board's MAC, the sample rate of the file, the PortaPack model if used, and what `compare_capture.py` printed.

## 8. Control test: the same chain in the board's Wi-Fi mode

If ITS-G5 mode shows nothing, this tells whether the HackRF and the cabling work. It is a standard 20 MHz 802.11a signal on Wi-Fi channel 177 (5885 MHz): inside the ESP32-C5's datasheet range, 15 MHz from 5900, and received by the board's ordinary Wi-Fi mode. It is played at 20 MS/s, so it needs a PC that sustains 40 MB/s (6.6); there is no 12.5 MS/s form of a 20 MHz signal.

1. Transmission off. Put the board in Wi-Fi mode, locked on channel 177:
   - Linux: `kismet -c 'esp32c5-ttyACM0:name=wifi,type=esp32c5,channel=177,channel_hop=false'`
   - Windows: `python -m esp32c5_kismet.remote --connect <kismet-host>:2501 --source 'esp32c5-COM5:name=wifi,channel=177,channel_hop=false'`

   `type=esp32c5` skips Kismet's probe of the port, which now and then crashed Kismet at start at `cfe427074`, and does on R1 without `kismet/patches/` ([Source Definitions](Source-Definitions#probing-and-when-to-add-typeesp32c5)).

   `channel=` alone does not lock a Wi-Fi source; `channel_hop=false` does ([Channel Control](Channel-Control#locking-a-source-on-one-channel)).
2. The gate S1 to S8, with `-f 5885000000`. Then:

   ```bash
   hackrf_transfer -t wifi11a_ch177_12mbps_play20msps.cs8 -f 5885000000 -s 20000000 -b 20000000 -x 0 -a 0 -p 0 -n 1200000000 -R -B
   ```

   - The file was made at 10 MS/s. Played at 20 MS/s it is the 20 MHz 802.11a waveform: 12 Mb/s, ±8.3 MHz wide, 15.000 s a loop, 80 frames a second.
   - `-b 20000000` opens the baseband filter to 20 MHz (±10 MHz); the 15 MHz default would trim the outer subcarriers.
3. Step the gain as in section 5. Expect the same three MACs as Wi-Fi Clients, at 40, 20 and 20 frames a second, on channel 177. The ITSG5 phy decodes GeoNetworking from any 802.11 source, so the V2X tab should list them too, at 5885 MHz. **Judge by the three test MACs, not the source's packet count:** a board in Wi-Fi mode also hears real networks through its pigtail and cable (on the first bench, about 540 real frames a second on 2.4 GHz channel 6), and those count in the source's total.
4. Read the result:
   - **The control works, ITS-G5 does not:** the HackRF, the cabling and the levels are good; the board's 802.11p mode is what fails.
   - **Neither works:** look at the chain, the port and the levels first (section 9).

## 9. Troubleshooting

| Symptom | Likely cause | What to do |
|---|---|---|
| `hackrf_open() failed` or `No HackRF boards found` | not plugged in, PortaPack not in HackRF mode, or (Windows) no WinUSB driver | `hackrf_info`; enter Mayhem's HackRF mode; install the WinUSB driver (Zadig); try another cable or port |
| `hackrf_info` lists more than one HackRF | several HackRFs on the PC | Unplug the others, or pass `-d <serial>` of the one cabled to the board to `hackrf_biast` and every `hackrf_transfer` (6.3, S8) |
| `Couldn't transfer any bytes for one second.` | a USB stall | Unplug and replug; use a USB port on the PC, not a hub |
| Rate under 40.0 MB/s (25.0 at 12.5 MS/s), or underruns above 0 (`-B`) | the PC, its USB path or the disk cannot feed the HackRF | Use the 12.5 MS/s files (section 4); play from a local SSD, not a cloud-synced or network folder; stop other heavy USB traffic; try a Linux PC. Bursts with underruns are corrupted, long frames first: judge no reception at a short rate |
| `hackrf_biast` not found | an older tool set, such as PothosSDR's | Get the tools from radioconda or conda-forge's `hackrf`, or the HackRF release, 2024.02.1 or later (6.3); with no `hackrf_biast`, `-p 0` in every command is enough |
| `invalid option -- B`, then the usage text, and nothing sent | an older `hackrf_transfer`, such as PothosSDR's (libhackrf 0.6) | Use the 2024.02.1 or later tools (6.3), or leave `-B` off the command with that tool: it then shows no underrun count |
| `hackrf_set_user_bias_t_opts() failed: feature not supported by installed firmware (-1005)` | HackRF firmware older than USB API 0x0108 (`HACKRF_ERROR_USB_API_VERSION`) | Antenna power is already off (`-b 0` ran first) and the firmware cannot hold a bias-T rule: carry on with `-p 0`, or update the firmware (6.3) |
| `hackrf_get_m0_state() failed: feature not supported by installed firmware (-1005)` each second, no underrun count | `-B` on HackRF firmware older than USB API 0x0106 (before 2022.09.1) | The transmission still runs: leave `-B` off and judge by the MB/s figure, or update the firmware (6.3) |
| `hackrf_info` does not list the HackRF after a run was killed | a stuck `hackrf_transfer` (Windows) | Unplug the HackRF's USB and plug it back; end runs with `-n` or Ctrl+C, never by killing the process |
| The source never says `capturing (its)` | old firmware without ITS-G5 mode, an ESP32-S3 board, or an old Kismet helper | [Troubleshooting](Troubleshooting#an-its-g5-source-never-captures-its-firmware-has-no-v2x-its-g5-mode); flash the current firmware |
| `captured` flat, no packets at any step with 50 or 60 dB | far too much attenuation for a HackRF at 5.9 GHz (section 3) | Use 30 dB |
| Nothing even at 30 dB with `-a 1 -x 47` | (a) the USB rate (6.6); (b) the cabling: U.FL not clicked home, SMA into RP-SMA, the wrong HackRF port (CLKOUT), a loose SMA; (c) the wrong `-f`; (d) the board's 802.11p mode does not receive | Check the MB/s line; re-seat and check each joint; check `hackrf_transfer`'s `call hackrf_set_freq(5900000000 Hz/5900.000 MHz)` line; run the **control test** (section 8) to tell (a) to (c) from (d). Never go below 30 dB |
| The control works, ITS-G5 does not | the 802.11p setting of the PHY does not give reception at 5900 MHz, outside the datasheet's 5885 MHz top | Report it with the counts. Try the 3 Mb/s file. Try `-f 5899980000` and `-f 5900020000` (±20 kHz) in case of a large frequency offset |
| Some frames, well under 40 a second | close to the sensitivity, or a USB rate short of 2 × the sample rate | Check the MB/s line first (6.6): underruns hit long frames hardest too. Then raise the level. The long signed CAM (363 octets) fails first near the sensitivity, the CAMs (123) last |
| The source's count far above 40 a second in Wi-Fi mode | real networks heard through the pigtail and cable | Count the three test MACs only (section 8) |
| Station counts stop after about 30 s, the source's count goes on | Kismet's duplicate filter at the loop point (a Kismet at `cfe427074`; R1 counts a repeat after 1 s again): with the 1200-frame 802.11p files, reception under 85 %; with the single-CAM file (count stays at 1) and `mixed` (150 and 300), at any reception, as their loops hold fewer than 1024 distinct frames (section 7) | Judge by the source's count, UART0, `compare_capture.py`, or the first 30 s of device counts after a fresh start of Kismet (for `mixed`, also the NGV panel, which counts every frame of the source) |
| Station counts low from the start of a step (well under what the source's count says the board received, often a fifth to a half), while the source's count runs at about 40 a second | Kismet's duplicate filter (at `cfe427074`; section 7) left over from an earlier step or file with partial reception in the same Kismet run: every 802.11p file plays the same 1200 frames (sections 5 and 7) | Restart Kismet (with pcapng on) before each step and judge each station by `compare_capture.py` on that step's own pcapng; or judge by the source's count or UART0's `captured` |
| Frames under IEEE802.11 (Wi-Fi Clients) but no V2X devices | a Kismet without the ITSG5 phy | A Kismet built with the current `add-to-kismet.sh`, a published image from `0.2.0` on, or an image built from the current files |
| `compare_capture.py` reports MISMATCHES | a corrupted frame that passed the FCS check, or a capture from another test | Send its output; it should never happen. (Frames the board passed on with a bad FCS, with `ngv=on` or `all`, are not mismatches: it counts them apart, `not compared`) |
| Kismet's dBm does not follow `-x` | ITS-G5 mode's signal level is not calibrated | Use the packet counts |
| A frequency offset suspected | each ppm of crystal error is 5.9 kHz at 5.9 GHz; 802.11 allows ±20 ppm at each end (IEEE 802.11-2024, 17.3.9.5) | GNU Radio's decoder tolerated a +59 kHz (10 ppm) offset in the generator's checks; try the ±20 kHz steps above. `hackrf_transfer -C <ppm>` corrects a known error |

## 10. The NGV (802.11bd) detector test

This part tells what the board does with an NGV packet, which is still unknown ([what has been checked, and what has not](ITS-G5-Capture#what-has-been-checked-and-what-has-not)). Run it after the 802.11p test of sections 6 and 7 has shown that the chain works, with the same cabling, levels and gain steps. The NGV files are at the same level as the 802.11p files, so section 3's table applies.

### The NGV files

Made by `make_outputs.py` (section 4), each 30.000 s at 20 MS/s (the 10 MHz ones also at 12.5 MS/s, below), an NGV burst every 100 ms, with fictitious stations: NGV stations `02:BD:00:00:00:0A` and `02:BD:00:00:00:0D`, and a plain 802.11p station `02:11:00:00:00:0C`. Next to each file are `NAME.json`, with every burst and its playback line, and `NAME.expected_11p.pcap`, what an ideal 802.11p receiver on channel 180 delivers for each burst. `tools/rf-testgen/ngv/README.md`, section 6, describes them in full.

| File | Content | If the detector works, the newest NGV-SIG in Kismet | MD5 |
|---|---|---|---|
| `ngv10_mcs0.cs8` | 10 MHz NGV-MCS 0 (BPSK 1/2), NGV-LTF-2x, midamble 8, one CAM from `02:BD:00:00:00:0A`; L-SIG length 144 | `10 MHz, NGV-MCS 0, LTF 2x, midamble 8` | `62dfb11547df10adc106e6801dd063e9` |
| `ngv10_mcs3.cs8` | the same at NGV-MCS 3 (16-QAM 1/2); length 48 | `10 MHz, NGV-MCS 3, LTF 2x, midamble 8` | `e213d7b1c3d9b4dc944b288ffb1931ab` |
| `ngv10_dcm.cs8` | NGV-MCS 15 (BPSK-DCM), NGV-LTF-2x-Repeat, midamble 8; length 297 | `10 MHz, NGV-MCS 15, LTF 2x-rep, midamble 8` | `4b4dee79448f8e5b40c13a2430de9c67` |
| `mixed.cs8` | `02:BD:00:00:00:0A` alternates an NGV packet (NGV-MCS 3) with an 802.11p-format CAM with Duration/ID 2, and `02:11:00:00:00:0C` sends a plain 802.11p CAM (Duration/ID 0) 50 ms after each: 600 bursts | `10 MHz, NGV-MCS 3, LTF 2x, midamble 8`; in the V2X tab `02:BD:00:00:00:0A` is Rel. 2 "yes" and `02:11:00:00:00:0C`'s cell is empty | `ff3c5c0af476326f90c1043598236e76` |
| `ngv20.cs8` | 20 MHz NGV-MCS 5 (64-QAM 2/3), NGV-LTF-1x, midamble 4, two DENMs from `02:BD:00:00:00:0D`; channels 180 and 182, centre 5905 MHz | `20 MHz, NGV-MCS 5, LTF 1x, midamble 4; seen through one 10 MHz half` | `5047d65143e42f160c7b501ac70224c2` |

The 12.5 MS/s files (`make_outputs.py --fs 12.5e6`, in `D:\rf-test\ngv12p5\`): the same bursts, resampled 5/4. There is none of `ngv20`, a 20 MHz signal, which needs a PC that sustains 40 MB/s.

| File | MD5 |
|---|---|
| `ngv10_mcs0_12p5msps.cs8` | `40f3cd502514d1b1478b4c752860340d` |
| `ngv10_mcs3_12p5msps.cs8` | `91315504ba96ecc52dd6849f292942bd` |
| `ngv10_dcm_12p5msps.cs8` | `1d260f4cc088c69c27692d136e694eb0` |
| `mixed_12p5msps.cs8` | `31b2cea7308e1e9b34d69c8ea58af920` |

The playback lines, as each `NAME.json` gives them (the 10 MHz files and `mixed` like the first; S1 to S8 and the `hackrf_biast` reset of 6.3 before the first). Each run ends by itself after 90 s (`-n`):

```bash
hackrf_transfer -t ngv10_mcs0.cs8 -f 5900000000 -s 20000000 -x 0 -a 0 -p 0 -n 1800000000 -R -B
hackrf_transfer -t ngv10_mcs3.cs8 -f 5900000000 -s 20000000 -x 0 -a 0 -p 0 -n 1800000000 -R -B
hackrf_transfer -t ngv10_dcm.cs8 -f 5900000000 -s 20000000 -x 0 -a 0 -p 0 -n 1800000000 -R -B
hackrf_transfer -t mixed.cs8 -f 5900000000 -s 20000000 -x 0 -a 0 -p 0 -n 1800000000 -R -B
hackrf_transfer -t ngv20.cs8 -f 5905000000 -s 20000000 -b 20000000 -x 0 -a 0 -p 0 -n 1800000000 -R -B
```

At 12.5 MS/s, for example:

```bash
hackrf_transfer -t mixed_12p5msps.cs8 -f 5900000000 -s 12500000 -b 10000000 -x 0 -a 0 -p 0 -n 1125000000 -R -B
```

`ngv20` needs `-b 20000000`: the 20 MHz packet spans ±9.06 MHz, and the default 15 MHz filter cuts its outer tones. The board stays on channel 180 and hears the lower half.

### The board's settings

Give the ITS-G5 source the detector ([Turning it on](ITS-G5-Capture#turning-it-on)): first `ngv=all`, which passes on every frame received with errors and every report with no frame, to see what arrives at all; then `ngv=on`, which passes on only the frames the radio reports at 3 Mb/s.

- Linux: `kismet -c 'esp32c5its-ttyACM0:name=v2x,type=esp32c5,ngv=all'`
- Windows: `python -m esp32c5_kismet.remote --connect <kismet-host>:2501 --source esp32c5its-COM5:name=v2x --ngv all`
- Docker: `ESP32C5_MODE=its` with `ESP32C5_NGV=all`; or, with `KISMET_SOURCES` (6.1), add `ngv=all` to the definition there, `KISMET_SOURCES=esp32c5-ttyACM0:mode=its,name=v2x,type=esp32c5,ngv=all`, because `ESP32C5_NGV` is not applied to `KISMET_SOURCES`
- The Android app: the *All* chip under *802.11bd (NGV) detector* on the V2X board's card, then *Candidates* for `ngv=on` ([Android App](Android-App#v2x)). Not yet tried on a phone with a board.

Kismet's messages then say `v2x capturing (its, NGV detector all)` (or `on`; the first word is the source's name, the port's without `name=`). The board needs the current firmware; older firmware gives `the board's firmware has no NGV (802.11bd) detector` ([Troubleshooting](Troubleshooting#the-ngv-detector-the-boards-firmware-has-no-ngv-80211bd-detector)).

**Run each file for more than 60 s** (the commands' `-n` gives 90 s), or read the result from the board's UART0, which prints a line every 10 s while the detector is on, `NGV CAND since START: seen <n> (errored <n>, misc <n>, candidates <n>) | passed on <n> | ...` (`NGV ALL ...` with `ngv=all`; [Firmware Protocol](Firmware-Protocol#uart0-log)). Kismet's stats message comes at the start of each stream and counts only from it, so it usually says `heard 0` then; a changed one follows at most once a minute. On UART0, check also the line `promiscuous filter 0x0000007f`.

**The counts add up over a Kismet run.** The panel's counts and `/phy/ITSG5/ngv_activity.json` are kept per source and frequency, and the stations' Rel. 2 marks per station, from the moment Kismet started, not per file (restarting only the source resets neither), and the NGV alert comes once per source and frequency in a run. So a count read after the second file includes the first file's. For each file and setting, either **restart Kismet** before it (the cleaner way, and the only one that shows the alert for that file), or **write down every count before and after the run** and report the differences. UART0's NGV line counts since the last `START` of the stream, so it starts again when the source is restarted.

### Steps

1. `mixed` with `ngv=all`, at the gain step where the 802.11p test received steadily, with the same USB rate check (6.6). Its 802.11p-format frames show that the signal reaches the board, and the Rel. 2 column shows the Duration/ID rule on real hardware. A loop of `mixed` holds only about 600 distinct frames, so from the second loop on, at `cfe427074`, Kismet's duplicate filter stops both stations' device counts (at 150 and 300 at full reception) and the Rel. 2 tooltip's frame count, at any reception (section 7): judge reception by the source's count, UART0's `captured`, the NGV panel (it counts duplicates too) or the device counts of the first 30 s after a Kismet restart.
2. `ngv10_mcs0`, `ngv10_mcs3`, `ngv10_dcm` and `ngv20` with `ngv=all`, each for more than 60 s.
3. The same with `ngv=on`.
4. If NGV packets match: step the attenuation and gain as in section 5 and note the matches against the NGV bursts sent (10 a second, 5 in `mixed`) at each step.

Read every run in the outcome table of [A test with a real NGV signal](ITS-G5-Capture#a-test-with-a-real-ngv-signal), which says what each count in Kismet and on UART0 means: the signal does not reach the board, nothing arrives, metadata only, frames arrive but none matches, matches, or the board resets. Two checks need the generator's files:

- **Candidates that do not match.** Compare their first 7 octets, in the kismetdb's packets, with the same burst's frame in `NAME.expected_11p.pcap`. Kismet's check requires a length that a transmitter keeping to clause 32 would send; the reference implementation in `tools/rf-testgen/ngv/ngv/ngv_as_11p.py` can run the same check without that rule, `ngv_signature(frame, require_conformant=False)` ([the NGV signature](ITS-G5-Capture#the-ngv-detector-experimental)).
- **The board resets with `ngv=all`.** Keep the backtrace from UART0, and go on with `ngv=on` or `off`.

**What to report back:** for each file and setting, the panel's counts (`fcs_failed`, `short`, `other_rate`, `bad_length`, `candidates`, `matches`, `strict_matches`, `alt_length_matches`, `cut_matches`, from the tooltips or `/phy/ITSG5/ngv_activity.json`) as the differences over that run, or after a Kismet restart (above), UART0's NGV line and filter line, the newest NGV-SIG, the alerts, the attenuation and gain, the file's sample rate and the MB/s figure.

## 11. How the files were checked

In short, from the generators' READMEs:

- **802.11p** (`tools/rf-testgen/its11p/README.md`): the generator reproduces the IEEE 802.11 worked OFDM example (the 802.11a annex example, now IEEE 802.11-2024 Annex I.1) table by table, and an independent second encoder sample for sample at all 8 rates. gr-ieee802-11, run as an independent receiver, decoded every frame of every test file byte for byte, in the stream or cut out alone, and never a wrong one; the frames it missed in a stream are its own decoder's fault, not the waveform's. The waveforms also equal gr-ieee802-11's own transmitter's, sample for sample.
- **NGV** (`tools/rf-testgen/ngv/README.md`): 97 tests with 5178 cases when given the generated files and the reference LDPC header (4972 without them), among them known answers from the standard, a transmitter-to-receiver loopback over noise, offsets and channels, and an independent transmit chain. gr-ieee802-11 delivered the same first 7 octets of NGV packets as the generator's 802.11p receiver model.
- **12.5 MS/s** (`its11p/check/test_rates.py` and the NGV suite's `test_rates`): the 5/4 resampler's filter, the resampled bursts against an exact band-limited resampling, and every burst brought back to 10 MS/s decoded byte for byte by an independent receiver.
- Both: `python tools/rf-testgen/test_vectors.py` checks that the small fixtures in `tools/rf-testgen/vectors/`, which the repository's own tests use, regenerate byte for byte (the JSON's line ends aside, and on another platform the octets after the first 7 of the NGV frames, which the tests do not use). How to run each suite is in [Development and Testing](Development-and-Testing#test-signal-generators).

## See also

- [ITS-G5 (V2X) Capture](ITS-G5-Capture): the mode, the NGV detector and its outcome table
- [Firmware Protocol](Firmware-Protocol#the-ngv-detector-start--ngv): the detector's `START` word and records
- [Development and Testing](Development-and-Testing#test-signal-generators): the generators' tests
- [Troubleshooting](Troubleshooting#the-ngv-detector-finds-nothing)
