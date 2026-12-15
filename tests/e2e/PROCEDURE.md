# Conducted-bench procedure

> **Conducted only, never over the air.** HackRF -> at least 60 dB of attenuators
> -> RTL-SDR dongle -> phone (Kismet Remote app) -> Kismet. No antenna anywhere.
> See [HARDWARE.md](HARDWARE.md) and the safety checklist in the wiki's
> [Guide: Cabled RF Test](../../docs/wiki/Guide-Cabled-RF-Test.md).

Each file below is a **synthetic** recording with test identities: ICAO addresses
`f0xxxx`, registrations `TEST01`-`TEST08`, flights `TST00x`, all positions within
one degree of 0N 0E. The recordings are not in this repository (see
[README.md](README.md)); produce them from the private generator or your own
source so each matches the plan given. They are interleaved signed 8-bit I/Q
(`.cs8`) at the stated centre frequency and sample rate.

## HackRF command form

Every `hackrf_transfer` line below is given as the file, centre frequency (`-f`,
Hz), sample rate (`-s`), and sample count (`-n`, the whole file once). **Add the
level and port flags yourself:** `-p 0` (bias-T off), the TX gain (`-x`, start low
and raise only as needed), and `-a 1` (amp on) for the chain. Add `-d
$HACKRF_SERIAL` if more than one HackRF is on the PC; otherwise omit it.

```sh
hackrf_transfer -t <recording>.cs8 -f <freq_hz> -s <rate> -n <samples> \
    -p 0 -x <tx-gain> -a 1          # [-d "$HACKRF_SERIAL"]
```

## App and Kismet setup

1. **Kismet**: an ESP32-C5-aware build, with logging on (the kismetdb's `data`
   table is the record of what arrived). The examples use the login
   `${KISMET_USER}` / `${KISMET_PASSWORD}` (e.g. `kismet` / `kismet`).
2. **The app**: open the RTL-SDR dongle's card. For each feature, set the mode and
   preset given, start the dongle's source **before** the HackRF, and wait for the
   card to say it is running.
3. The helper scripts automate steps on the phone. For example, to set the dongle
   and press Start (see [scripts/env.example](scripts/env.example) for the vars):

   ```sh
   ADB=<phone-adb-address> DONGLE_SERIAL=00000001 \
       sh scripts/start-capture.sh VDL2 136850k 40 "" false
   ```

4. Note the counters before each run with [scripts/status.sh](scripts/status.sh):
   it prints `/phy/ADSB/ext/status.json` and `/phy/IRIDIUM/status.json`.

The order below goes up in frequency, so the HackRF and the dongle retune once per
feature; the HF set-up (the only one with a different dongle path) comes first.

## Common pass criteria (every link)

- Kismet's `rejected_json`, `rejected_address` and `rejected_rule` stay **0**.
- The app's card reports **no refused record**.
- **No aircraft (or sonde) gets the phone's position.** Direct positions sit near
  0N 0E; datalink-only aircraft have none.
- The kismetdb's `data` rows of these types hold **no message text** (`TEST
  MESSAGE`, `/TESTGSA`, ACARS/SBD/pager text) and **no TMSI**.
- **Identity merge is expected, not a fault.** `f00001` is on purpose a VDL2, an
  ADS-L and an Inmarsat Aero aircraft; in Kismet it is one ADSB device whose
  *Heard via* grows with each run (`VDL2`, then `ADS-L`, then `SATCOM`). Likewise
  `f00003` and `f00004`.

---

## 1. HFDL (8.9 MHz)

- **Recording:** centre 8.55 MHz, 2 MS/s, `.cs8`, ~84 s (3 passes at 0, -10, -20 dB).
- **HackRF:** `-f 8550000 -s 2000000 -n 168000000`. The HackRF is weak below 10 MHz;
  raise `-x` if nothing is heard.
- **Dongle:** must reach HF — a Blog V4 (built-in upconverter) or a V3/R820T by
  direct sampling (Q branch), **not** a plain R820T. See
  [HARDWARE.md](HARDWARE.md). This is the one link with a different dongle path.
- **App:** mode **HFDL**, preset **HFDL 8.9 MHz (aircraft, HF)**, centre `8901k`,
  250 kS/s, gain 30 (lower it if the card says the signal clips).
- **Kismet:** source channel `8.901000MHz`. Devices: ICAO aircraft `f0f0f1` heard
  via `HFDL`, with a datalink position near 0.25N 0.40E in *Aircraft: heard via*
  (never as its location); a link-id aircraft `HFDL ~b5c9c6` (flight `TST002`,
  datalink position near 0.30S 0.60E); two ground stations, `HFDL GS 15 Al
  Muharraq, Bahrain` and `HFDL GS 7 Shannon, Ireland`, at their published
  locations. Counters `records_hfdl`, `records_hfdl_gs`.
- **Pass:** at least **18 PDUs** (22 records: 7 `hfdl` + 4 `hfdl_gs` per pass) from
  the 0 and -10 dB passes; 27 PDUs (33 records) if the -20 dB pass is above the
  floor. No ACARS text anywhere.

## 2. VHF ACARS (131 MHz)

- **Recording:** centre 131.200 MHz, 2.4 MS/s, `.cs8`, ~58.8 s (levels 0, -10,
  -20 dB, 36 messages each).
- **HackRF:** `-f 131200000 -s 2400000 -n 141200000`.
- **App:** mode **ACARS**, preset **VHF ACARS Europe 131.525-131.850 MHz**; the
  dongle goes to **131.6875 MHz** at 960 kS/s. Add `-p N` in the extra options if
  the dongle has a known ppm error.
- **Kismet:** four registration devices `TEST05`-`TEST08` (type `Aircraft`), heard
  via `ACARS`, each on 131550 and/or 131725 kHz; 36 downlinks carry an ADS-C
  datalink position near 0N 0E. Copies on neighbouring channels count in `copies`
  and add no frequency.
- **Pass:** at least **72 of 108** messages (the 0 and -10 dB levels); 108 if the
  -20 dB level is above the decoder's floor. Count messages, not records
  (`records_acars` minus `copies`).

## 3. VDL Mode 2 (136 MHz)

- **Recording:** centre 136.400 MHz, 2.1 MS/s, `.cs8`, ~37.7 s (3 levels, 160
  frames each).
- **HackRF:** `-f 136400000 -s 2100000 -n 79246400`.
- **App:** mode **VDL2**, preset **VDL2 Europe 136.725-136.975 MHz**; the dongle
  goes to **136.850 MHz** at 1.05 MS/s.
- **Kismet:** ADSB devices `f00001`-`f00004` heard via `VDL2`, each with its
  registration `TEST01`-`TEST04` shown (the pairing check lets them through: not
  US addresses, not in the ICAO database); XID/ADS-C datalink positions near 0N 0E
  in the details, never as the device's location. `reg_map_size` grows by 4.
- **Pass:** at least **320 of 480** frames (0 and -10 dB levels); 480 if -20 dB is
  above the floor. 120 are uplinks with no position.

## 4. FLARM band, Europe (868 MHz)

- **Recording:** centre 868.8625 MHz, 2 MS/s, `.cs8`, ~12.8 s (30 cycles at 0,
  -10, -20 dB).
- **HackRF:** `-f 868862500 -s 2000000 -n 25634280`.
- **App:** mode **FLARM**, preset **FLARM/OGN/ADS-L Europe 868 MHz** (868.2, 868.4,
  869.525 MHz; the dongle on 868.8625 MHz at 2 MS/s).
- **Kismet:**
  - Heard via `ADS-L`, with positions near 0N 0E: `f00001` (the ICAO device, the
    same as VDL2's), `f00004` (ICAO), FLARM ID `ee0001`, OGN ID `0e0002`, randoms
    `5a5a01` and `5a5a02` (never linked to anything).
  - Heard via `FLARM`, identity only, no position: `ee0002`, `ee0003` (stealth),
    `f00003` (ICAO).
  - **Never in Kismet:** `ee0004` (NoTrack), `ee0005` (not V7), `f00006` (ADS-L
    payload 5), `0e0004` (encrypted OGN); and no `ogn` record at all (the app has
    no OGN LDPC table).
- **Pass:** 270 records per fully-decoding level (180 `adsl`, 90 `flarm`), so
  **540 from the 0 and -10 dB levels**, 810 with -20 dB too. The card's *kept back*
  grows by 90 withheld and 150 OGN-unverified per level. Failed-CRC count is not a
  criterion.

## 5. FLARM band, 916.2 MHz

- **Recording:** centre 916.6 MHz, 2 MS/s, `.cs8`, ~10.6 s (same 3 levels).
- **HackRF:** `-f 916600000 -s 2000000 -n 21272700`.
- **App:** mode **FLARM**, preset **FLARM/OGN/ADS-L 916.2 MHz** (the dongle on
  916.6 MHz).
- **Kismet:** as for Europe without the O-band ADS-L senders — `adsl` from
  `f00001`, `ee0001`, `5a5a01`, `0e0002`; `flarm` from `ee0002`, `ee0003`,
  `f00003`; the same four never.
- **Pass:** 210 records per level (120 `adsl`, 90 `flarm`): **420 from the two
  upper levels**, 630 with all three.

## 6. Inmarsat Aero (1545 MHz)

- **Recording:** centre 1545.700 MHz, 2 MS/s, `.cs8`, ~90 s (steps of 30 s at 0,
  -10, -20 dB, with 65, 79 and 71 messages).
- **HackRF:** `-f 1545700000 -s 2000000 -n 180000000`.
- **App:** mode **Inmarsat Aero**, preset **Inmarsat Aero 1545 MHz (aircraft via
  satellite)**, frequency left at **1545.6 MHz**, and **`--search 30000`** in the
  extra options, always (a HackRF without a TCXO can be 15-30 kHz off here). No
  `-T` (no LNA on a cable). Start the source first and give the decoder a few
  seconds to find the error and lock each channel; the card's offset line then
  shows the HackRF's error.
- **Kismet:** ADSB devices `f00001`-`f00005` heard via `SATCOM`, no location from
  these records; registrations `TEST01`-`TEST04` on `f00001`-`f00004` (pairs
  learned, the same as VDL2's). `records_satcom` grows by the messages decoded.
  Every record's `freq_khz` is one of the five plan channels the file uses (a
  wrong-channel name means the search was too narrow).
- **Pass:** at least **144 of 215** (the 0 and -10 dB steps), all on the right
  channels; 215 (or 214 with the HackRF far off) in full. The 43 C-channel
  assignments never appear.

## 7. Iridium (1626 MHz)

- **Recording:** centre 1625.000 MHz, 4 MS/s, `.cs8`, ~30 s (three 10 s levels).
  4 MS/s is 8 MB/s, under the Windows TX limit.
- **HackRF:** `-f 1625000000 -s 4000000 -n 120000000`.
- **App:** mode **Iridium**, preset **Iridium 1626 MHz (satellites, ACARS)** (centre
  1625.5 MHz, 2.4 MS/s), gain 40 or 49.6 dB, no extra options, no `-T`.
- **Kismet:**
  - In the **IRIDIUM** phy (the Iridium tab): satellites `Iridium 120`-`Iridium
    123`, each at a sub-satellite point near 0N 0E and 778-781 km; one `Iridium
    activity <source name>` device at the phone's GPS.
  - In the **ADSB** phy: `TEST02` heard via `SATCOM` (`ground_to_air`, label SA) —
    on the ICAO device `f00002` if the Aero run before paired TEST02 with it
    (Kismet not restarted in between), otherwise on the registration device.
    `TEST01` (uplink) seldom, if at all.
- **Pass:** per 30 s pass about 163 ring alerts, 82 broadcasts and 10 ACARS blocks
  of TEST02 (`iridium_activity`'s `ira`, `ibc`, `acars`); pass at **150 or more
  ring alerts**, **all four satellites with positions**, and **at least 8 of the 10
  TEST02 blocks**. No TMSI, text or message number in any record.

## 8. UAT 978 MHz (regression)

- **Recording:** centre 978 MHz, ~4.166668 MS/s, `.cs8`. Played twice (loop with
  `-R`).
- **HackRF:** `-f 978000000 -s 4166668 -R -n <two-loops>` (set `-n` to two passes,
  or stop with Ctrl+C after two loops).
- **App:** the dongle's **UAT 978 MHz** preset (an `rtladsb` source on 978 MHz).
- **Kismet:** UAT aircraft in the ADSB phy, heard via `UAT`; ICAO addresses share
  a device with any 1090 MHz hearing, other address kinds get their own device.
- **Pass:** **240 of 240** records.

## 9. Radiosondes (regression)

- **Recording:** centre 404.850 MHz, 2.4 MS/s, `.cs8`, ~90 s. Loop with `-R`.
- **HackRF:** `-f 404850000 -s 2400000 -R -n <~90s>`.
- **App:** the dongle's **radiosonde** preset (an `rtl433` source at 404.850 MHz).
- **Kismet:** RADIOSONDE phy devices — one each for RS41, M20, iMet-4 and DFM, at
  the sonde's position (near 0N 0E / the plan's test positions), on the
  Radiosondes tab.
- **Pass:** **all four decoders** produce a device (the bench saw RS41 ~85, M20
  ~85, iMet-4 ~83, DFM ~57 frames over 90 s).

## 10. Remote ID, board to board (no HackRF, no dongle)

This path uses **two ESP32-C5 boards**, not the HackRF or a dongle: one board
transmits drone Open Drone ID (ASTM F3411), the other receives it. Both antenna
connectors are cabled through a **single 30 dB pad** (see [HARDWARE.md](HARDWARE.md));
no antenna, minimum transmit power, a short run.

- **TX board:** sends a fixed Basic ID and a Location message at a test position
  near 0N 0E (the bench used 0, 0), on **Wi-Fi** (a beacon vendor element) and in
  **BTLE** (legacy advertisements).
- **RX board / app:** a Wi-Fi source and a BLE source feeding Kismet, as the app
  offers them. Kismet must be a build whose phys decode Open Drone ID
  (kismet-2026-10-R1 or later).
- **Kismet:** for each radio, a **Drone / UAV** device with the TX board's serial
  number and that telemetry position (within ~0.001 deg, altitude within ~2 m of
  the plan). One device under IEEE802.11 (Wi-Fi), one under BTLE.
- **Pass:** both the Wi-Fi and the BLE device appear as a Drone / UAV with the
  serial and the test position. (The automated, no-hardware version of this check
  is `tests/rid_e2e.sh`.)

## After the last file

Stop the dongle's source, then export the kismetdb's `data` rows of the types
`uat978`, `vdl2`, `acars`, `adsl`, `ogn`, `flarm`, `hfdl`, `hfdl_gs`, `satcom`,
`iridium_sat` and `iridium_activity`, and keep the two status JSONs; the counts
above are checked against them. Confirm the common pass criteria: rejects 0, no
phone coordinates on any aircraft, no message text or TMSI in any `data` row.
Fill in [RESULTS-TEMPLATE.md](RESULTS-TEMPLATE.md).
