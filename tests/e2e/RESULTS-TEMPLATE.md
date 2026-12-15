# Conducted bench results

Copy this file, fill in the environment block and the table, and note anything
unexpected below. One row per feature; "Result" is the count you measured, "Pass
mark" the criterion from [PROCEDURE.md](PROCEDURE.md), "Pass" a tick or cross.

## Environment

| Field | Value |
|---|---|
| Date | |
| Tester | |
| HackRF | model / serial, TX gain (`-x`), amp (`-a`), bias-T off |
| Attenuation (HackRF -> dongle) | ___ dB total (>= 60) |
| RTL-SDR dongle | model + tuner (e.g. Blog V4, or R820T direct-sampling for HF); serial |
| Phone | Android phone + powered USB hub |
| App build | versionName / APK |
| Kismet | image / version, container, port |
| Logging | on (kismetdb kept) |

## Results

| Feature | Recording (centre / rate) | Result | Pass mark | Pass |
|---|---|---|---|---|
| 1. HFDL 8.9 MHz | 8.55 MHz / 2 MS/s | ___ records (__ hfdl + __ hfdl_gs) | >= 22 records (18 PDUs) | |
| 2. VHF ACARS 131 MHz | 131.200 MHz / 2.4 MS/s | ___ / 108 messages | >= 72 | |
| 3. VDL2 136 MHz | 136.400 MHz / 2.1 MS/s | ___ / 480 frames; reg_learned ___ | >= 320 | |
| 4. FLARM Europe 868 | 868.8625 MHz / 2 MS/s | ___ (adsl ___, flarm ___) | >= 540 | |
| 5. FLARM 916.2 | 916.6 MHz / 2 MS/s | ___ (adsl ___, flarm ___) | >= 420 | |
| 6. Inmarsat Aero 1545 | 1545.700 MHz / 2 MS/s (`--search 30000`) | ___ / 215 satcom | >= 144 | |
| 7. Iridium 1626 | 1625.000 MHz / 4 MS/s | ira ___, ibc ___, ACARS ___/10, ___ sats | ira >= 150, acars >= 8, 4 sats | |
| 8. UAT 978 (regression) | 978 MHz / 4.166668 MS/s | ___ / 240 | 240 | |
| 9. Radiosondes (regression) | 404.850 MHz / 2.4 MS/s | RS41 ___, M20 ___, iMet-4 ___, DFM ___ | decode all 4 | |
| 10. Remote ID (board to board) | Wi-Fi + BLE, 30 dB pad | Wi-Fi: ___  BLE: ___ | Drone/UAV on both | |

## Common pass criteria

| Check | Result |
|---|---|
| `rejected_json` / `rejected_address` / `rejected_rule` all 0 | |
| App card reported no refused record | |
| No aircraft/sonde given the phone's position (all near 0N 0E or none) | |
| Identity merges as expected (f00001 ADS-L+VDL2+SATCOM, etc.) | |
| kismetdb `data` rows: no message text (`TEST MESSAGE`, `/TESTGSA`), no TMSI/SBD/pager, no phone coordinates | |
| Total kismetdb `data` rows | ___ |

## Notes

(Anything unexpected: silent HF tune failures, channel-search misses, dongle
clipping, device-count stalls, and so on.)
