This page holds the JSON contracts of the Android app's RTL-SDR decoders: for each record type the app sends Kismet, which source sends it, which fields it may have, in which JSON types, units and ranges, what is never sent, and what Kismet makes of it. It is for anyone who writes or checks a consumer of these records, or changes a decoder in the app. How Kismet shows the devices is in [Aircraft and Radiosondes](Aircraft-and-Radiosondes); the presets and the dongle's card are in [Android App](Android-App).

The contracts are the app's: its adapters build every record field by field from these tables and refuse one that breaks them, and Kismet's extension holds each record to the same tables. The example and hostile records of each are in `tests/sdr/` (`<name>.jsonl` and `<name>_hostile.jsonl`); `tests/c/run_adsb_ext.sh` and `tests/c/run_radiosonde.sh` check Kismet's parsers against them, and `tests/sdr_e2e.sh` replays them into a Kismet ([Development and Testing](Development-and-Testing#the-aircraft-and-radiosonde-tests)). Positions on this page are made up or moved near 0N 0E, and every identity is a test identity, but for the HFDL ground stations' published locations.

## The record types

| JSON type | Preset in the app | Decoder on the phone | Source type in Kismet | Kismet phy | Examples |
|---|---|---|---|---|---|
| `uat978` | *UAT 978 MHz (aircraft, US only)* | dump978's decoder, in the app's native library | `rtladsb` | `ADSB` | `tests/sdr/uat978.jsonl` |
| `RADIOSONDE` | *Radiosondes 400-406 MHz* | kr-sonde with rs1729's decoders | `rtl433` | `RADIOSONDE` | `tests/sdr/radiosonde.jsonl` |
| `vdl2`, `acars` | *VDL2 Europe 136.725-136.975 MHz*, *VDL2 North America 136.650-136.975 MHz*, *VHF ACARS Europe 131.525-131.850 MHz* | dumpvdl2, acarsdec | `rtladsb` | `ADSB` | `tests/sdr/airband.jsonl` |
| `adsl`, `ogn`, `flarm` | *FLARM/OGN/ADS-L Europe 868 MHz*, *FLARM/OGN/ADS-L 916.2 MHz* | the app's FLARM-band decoder (`flarm.c`) | `rtladsb` | `ADSB` | `tests/sdr/flarm.jsonl` |
| `hfdl`, `hfdl_gs` | *HFDL 8.9 MHz (aircraft, HF)* | dumphfdl | `rtladsb` | `ADSB` | `tests/sdr/hfdl.jsonl` |
| `satcom` (`link` `iridium`), `iridium_sat`, `iridium_activity` | *Iridium 1626 MHz (satellites, ACARS)* | iridium-sniffer | `rtladsb` | `ADSB`; `IRIDIUM` for the satellites and the activity | `tests/sdr/iridium.jsonl` |
| `satcom` (`link` `aero`) | *Inmarsat Aero 1545 MHz (aircraft via satellite)* | kr-aero | `rtladsb` | `ADSB` | `tests/sdr/aero.jsonl` |

The ADS-B preset (1090 MHz) sends Kismet's own `adsb` records (`{"adsb": "*<hex>;"}`), as Kismet's rtladsb helper does, and the rtl_433 presets rtl_433's own `RTL433` records: those are Kismet's formats, not the app's, and are not on this page.

## What every contract shares

- **Transport.** Each record is one packet of a remote capture source, external protocol v3: a `KDS_PACKET` with a JSON block, `type` the record type, `ts_s`/`ts_us` the phone's time when the app handed the record over, `json` the record, one JSON object on one line ([Remote Capture](Remote-Capture)). The source's UUID is the one Kismet's own rtladsb or rtl433 helper gives the same dongle.
- **Timestamps.** Kismet stamps a remote source's packets with its own clock on arrival, unless the server sets `override_remote_timestamp=false` ([Remote Capture](Remote-Capture#start-up-time-latency-and-timestamps)); the app's source definitions set no such option. Records that carry a time of their own say so (`rx_time_ms` and the like).
- **The GPS block is the receiver's**: the phone's fix when it is less than 10 s old, else no block. It is never an aircraft's, a sonde's or a satellite's position; those are in the record's own fields.
- **Absent never means 0.** A field is left out when the frame does not carry it, marks it invalid or gives a value outside the contract's range.
- **Identifiers, positions and link metadata only.** No contract has a field for message text, CPDLC, voice, pager text, SBD payloads, TMSIs or handset positions, and nothing is sent to any aggregator: only to the Kismet the app is set up for.
- **Changes.** Fields may be added; none is renamed or given another unit. A consumer ignores a field it does not know, except where a contract says to refuse the record (the FLARM band, Inmarsat Aero, Iridium): there an unknown field could hold content that must not be stored.
- **A Kismet without this project's extension** ignores every type on this page: the records reach only the kismetdb's `data` table, and no device is made.

## `uat978`: UAT 978 MHz

- **From:** the UAT preset; dump978's demodulator and decoder (`android/native/uat.c`), checked by `UatAdapter.kt`.
- **Source:** `rtladsb-<serial>:name=<node>-uat-<serial>`, channel `978MHz`.
- **One record** per downlink frame (Basic or Long UAT ADS-B) that passed its Reed-Solomon check. Uplink frames (FIS-B weather, NOTAMs, TIS-B heartbeats) are counted and dropped and never reach Kismet. UAT downlink has no free text, and no time of its own that dump978 decodes.

The values come from dump978's `struct uat_adsb_mdb` (named in the last column), but for the fields dump978 reads wrongly or by DO-282A alone: those the app reads from the frame itself, as DO-282B and dump978-fa read them, and the last column says "frame" (its bytes numbered from 1).

| Field | JSON type | Unit / values | Present | Meaning | dump978 |
|---|---|---|---|---|---|
| `address` | string | 6 lowercase hex digits | always | The 24-bit target address | `address` |
| `address_qualifier` | int | 0-7 | always | DO-282B address qualifier, as sent | `address_qualifier` |
| `address_type` | string | `adsb_icao` (0), `adsb_other` (1), `tisb_icao` (2), `tisb_trackfile` (3), `vehicle` (4), `fixed_beacon` (5), `adsr_other` (6), `reserved` (7) | always | The qualifier's name | (from the qualifier) |
| `icao` | bool | | always | true for qualifiers 0 and 2: `address` is an ICAO 24-bit address | (from the qualifier) |
| `relay` | string | `none`, `tisb_or_adsr` (2), `tisb` (3), `adsr` (6) | always | Whether a ground station relayed the target rather than the aircraft sending it | (from the qualifier) |
| `payload_type` | int | 0-31 | always | MDB payload type code | `mdb_type` |
| `freq_khz` | int | 978000 | always | The frequency it was heard on | (fixed) |
| `rs_errors` | int | 0-7 | always | Symbol errors Reed-Solomon corrected | dump978's `rs=` |
| `lat`, `lon` | number | degrees, WGS-84, 6 decimals | only when the position is valid | The target's reported position | `lat`, `lon` (`position_valid`) |
| `nic` | int | 0-15 | with SV | Navigation integrity category | `nic` |
| `alt_baro_ft` | int | feet, pressure altitude | when the primary altitude is barometric | | `altitude` (`ALT_BARO`) |
| `alt_geo_ft` | int | feet, geometric (GNSS) | when the primary altitude is geometric | | `altitude` (`ALT_GEO`) |
| `airground` | string | `airborne_subsonic`, `airborne_supersonic`, `ground`, `reserved` | with SV | Air/ground state | `airground_state` |
| `ns_vel_kt` | int | knots, + north | airborne, when valid | North/south velocity | `ns_vel` |
| `ew_vel_kt` | int | knots, + east | airborne, when valid | East/west velocity | `ew_vel` |
| `gs_kt` | int | knots: airborne 0-5782 (from the velocities); on the ground 0-1022 | when valid | Ground speed | airborne `speed`; on the ground the frame's 10-bit ground speed (bytes 13-14), 0 = none. dump978 reads 11 bits there, the reserved bit too, and gives 65535 for a frame that sets it and sends no speed |
| `track_deg` | int | degrees true, 0-359 | when the track is a true track | Track over ground | `track` (`TT_TRACK`) |
| `heading_deg` | int | degrees, 0-359 | on the ground, when a heading is sent instead of a track | Heading | `track` (`TT_MAG_HEADING`, `TT_TRUE_HEADING`) |
| `heading_ref` | string | `magnetic`, `true` | with `heading_deg` | Reference of `heading_deg` | `track_type` |
| `vert_rate_fpm` | int | feet/minute, + up | when valid | Vertical rate | `vert_rate` |
| `vert_rate_src` | string | `baro`, `geo` | with `vert_rate_fpm` | Source of the vertical rate | `vert_rate_source` |
| `length_m`, `width_m` | number | metres, the upper bounds of the size category (DO-282B Table 2-35): length 15, 25, 35 ... 85; width 23-90. The largest code is 85 x 90 m, meaning "longer than 85, wider than 80" | on the ground, when the A/V length and width code is not 0 ("no data") | Size category | frame byte 16, the 4-bit A/V code: length 15 + 10 x (code >> 1), width by DO-282B's table. dump978's `length` takes the code's low 3 bits instead of its high 3, and it sends code 0 as 15 x 11.5 m |
| `position_offset` | bool | | on the ground, only when the frame's GPS antenna offset field is a longitudinal offset (bit 16,7 set) whose code (bits 16,8-17,4) is not 0 ("no data"); absent for a lateral offset and for no data | GPS antenna position offset applied by the sensor: true for longitudinal code 1, false for codes 2-31 (an offset of (code - 1) x 2 m, not applied) | frame bytes 16-17 by DO-282B, as dump978-fa's uat_message.cc reads them. dump978's `position_offset` is DO-282A's bit 16,6, which DO-282B has not |
| `tisb_site_id` | int | 0-15 | with SV, qualifiers 2, 3 and 6 (targets a ground station relays: TIS-B and ADS-R) | TIS-B/ADS-R site ID | frame byte 17, bits 5-8 (dump978's `tisb_site_id`, which it gives for 2 and 3 only) |
| `utc_coupled` | bool | | with SV, qualifiers 0, 1, 4 and 5; never 6 or 7 | UTC coupled | frame byte 17, bit 5 (`utc_coupled`) |
| `emitter_category` | int | 0-39: set × 8 + code. A0-A7 = 0-7, B0-B7 = 8-15, C0-C7 = 16-23, D0-D7 = 24-31; 32-39 are reserved and have no letter | with MS (payload types 1, 3) | Emitter category, as dump978 decodes it (`(v/1600) % 40`, uat_decode.c:279). The sets are those of 1090 MHz ADS-B: dump978's uat2esnt.c:532-548 maps 0-7 to set A, 8-15 to B, 16-23 to C and 24-31 to D (and 32-39 to A0, as reserved). For example 9 is B1 (glider) and 1 is A1 (light) | `emitter_category` |
| `emitter_category_code` | string | `A0`-`A7`, `B0`-`B7`, `C0`-`C7`, `D0`-`D7` | with `emitter_category`, when it is 0-31 (never for 32-39) | The same category by its 1090 MHz ADS-B name, made from `emitter_category` as above, so that Kismet can show what Kismet shows for the aircraft's 1090 MHz category without converting | (from `emitter_category`) |
| `callsign` | string | 1 to 8 of `0-9A-Z` and space (no trailing space) | with MS, when it is a call sign of those characters. A text with base-40 code 37 before its padding, or 38-39 anywhere, is sent as neither `callsign` nor `squawk`, and so is one of padding only | Flight ID / call sign | `callsign` (`CS_CALLSIGN`); dump978 names codes 37-39 a space and '.', dump978-fa '*' and '?' |
| `squawk` | string | 4 octal digits (`0000`-`7777`) | with MS, when the frame sends a flight plan ID instead of a call sign and that ID is a Mode 3/A code. A flight plan ID of other characters (dump978 calls any a squawk) is sent as neither `squawk` nor `callsign` | Squawk (flight plan ID) | `callsign` (`CS_SQUAWK`), kept only as dump978-fa keeps one |
| `emergency` | int | 0-7 | with MS | Emergency/priority status | `emergency_status` |
| `uat_version` | int | 0-7 | with MS | UAT MOPS version | `uat_version` |
| `sil` | int | 0-3 | with MS | Source integrity level | `sil` |
| `transmit_mso` | int | 0-63 | with MS | Transmit MSO | `transmit_mso` |
| `nac_p` | int | 0-15 | with MS | Navigation accuracy category, position | `nac_p` |
| `nac_v` | int | 0-7 | with MS | Navigation accuracy category, velocity | `nac_v` |
| `nic_baro` | int | 0-1 | with MS | Barometric altitude integrity | `nic_baro` |
| `acas` | bool | | with MS | Capability code: TCAS/ACAS installed and operational (DO-282A's "TCAS/ACAS", DO-282B's "TCAS operational") | frame byte 27: 0x40 for MOPS versions 0-1, 0x20 for 2 and later |
| `acas_ra_active` | bool | | with MS | Operational mode: a TCAS/ACAS resolution advisory is active | byte 27: 0x20 (versions 0-1), 0x10 (2+) |
| `ident` | bool | | with MS | Operational mode: the pilot's IDENT switch is active | byte 27: 0x10 (versions 0-1), 0x08 (2+) |
| `atc_services` | bool | | with MS | Operational mode: receiving ATC services | byte 27: 0x08 (versions 0-1), 0x04 (2+) |
| `cdti` | bool | | with MS, `uat_version` 0 or 1 only | Capability code: CDTI (a traffic display) | byte 27: 0x80 (`has_cdti`) |
| `ms_heading_ref` | string | `true`, `magnetic` | with MS, `uat_version` 0 or 1 only (DO-282B's MS has no such flag) | The heading reference flag of the MS | byte 27: 0x04 (`heading_type`) |
| `uat_in`, `es_in` | bool | | with MS, `uat_version` 2 or later only | Capability codes: the aircraft receives UAT ADS-B (UAT IN), 1090ES ADS-B (1090ES IN) | byte 27: 0x80, 0x40 |
| `alt_secondary_baro_ft`, `alt_secondary_geo_ft` | int | feet | with AUXSV, when valid | The secondary altitude, of the other kind than the primary | `sec_altitude` |

**The mode-status flags by the MOPS version.** frame by DO-282A (MOPS version 1). DO-282B (version 2, which most aircraft now send) has three capability codes (UAT IN, 1090ES IN, TCAS operational) where DO-282A has two (CDTI, TCAS/ACAS), so from its second flag on each is a bit later, and it has no heading flag. Read DO-282A's way, a version-2 aircraft whose TCAS is operational showed an active resolution advisory, an active RA showed IDENT, IDENT showed "receiving ATC services", and that showed a magnetic heading. The app reads each frame by its own version (`uat_version`): `acas`, `acas_ra_active`, `ident` and `atc_services` mean the same for every version; `cdti` and `ms_heading_ref` are only in a version 0-1 frame, `uat_in` and `es_in` only in a version 2+ frame.

SV, MS and AUXSV are the frame's state-vector, mode-status and auxiliary state-vector elements; which a frame has follows from `payload_type`:

- 0, 4, 7-10: SV;
- 1: SV + MS + AUXSV;
- 2, 5, 6: SV + AUXSV;
- 3: SV + MS.

**In Kismet** (the ADSB phy's extension, [Aircraft: UAT 978 MHz](Aircraft-and-Radiosondes#aircraft-uat-978-mhz)): `icao` true is the ADSB phy's own device for the address, the same as on 1090 MHz; every other qualifier a device in a MAC range of its own, never looked up in the ICAO database, and never linked to an identity. `relay` gives **Heard via** (`UAT`, `TIS-B`, `ADS-R`, `TIS-B/ADS-R`); `lat`/`lon` are the aircraft's own position, never the phone's; the frequency is `freq_khz`. A record over 4096 bytes, not a JSON object or without a valid `address` is refused; a field of the wrong type or out of range is dropped and the rest used.

Examples. An airborne target with an ICAO address, a state vector only (dump978's sample data through the app's decoder, its position moved near 0N 0E for this page):

```json
{"address":"a66ef1","address_qualifier":0,"address_type":"adsb_icao","icao":true,"relay":"none","payload_type":0,"freq_khz":978000,"rs_errors":0,"lat":0.453380,"lon":-0.096429,"nic":9,"alt_baro_ft":1000,"airground":"airborne_subsonic","ns_vel_kt":-99,"ew_vel_kt":65,"gs_kt":118,"track_deg":146,"vert_rate_fpm":-192,"vert_rate_src":"geo","utc_coupled":true}
```

The shape of a record with mode status and a secondary altitude (payload type 1, MOPS version 2: `uat_in` and `es_in`, no `cdti` or `ms_heading_ref`), made up:

```json
{"address":"a8c2b1","address_qualifier":2,"address_type":"tisb_icao","icao":true,"relay":"tisb_or_adsr","payload_type":1,"freq_khz":978000,"rs_errors":1,"lat":0.5,"lon":-0.1,"nic":7,"alt_baro_ft":5000,"airground":"airborne_subsonic","tisb_site_id":3,"emitter_category":1,"emitter_category_code":"A1","callsign":"TEST01","emergency":0,"uat_version":2,"sil":3,"transmit_mso":12,"nac_p":9,"nac_v":1,"nic_baro":1,"uat_in":true,"es_in":false,"acas":true,"acas_ra_active":false,"ident":false,"atc_services":false,"alt_secondary_geo_ft":5100}
```

A ground vehicle of A/V size code 1, a length up to 15 m and a width up to 23 m (the cabled test file's TEST04; its GPS antenna offset field is 0, no data, so no `position_offset`):

```json
{"address":"d7e574","address_qualifier":1,"address_type":"adsb_other","icao":false,"relay":"none","payload_type":0,"freq_khz":978000,"rs_errors":0,"lat":0.001802,"lon":-0.004334,"nic":8,"alt_baro_ft":0,"airground":"ground","gs_kt":12,"heading_deg":50,"heading_ref":"true","length_m":15.0,"width_m":23.0,"utc_coupled":true}
```

## `RADIOSONDE`: radiosondes, 400-406 MHz

- **From:** the radiosonde preset; kr-sonde (`android/native/krsonde.c`) runs rs1729's decoders, and `SondeAdapter.kt` maps their output to the fields below.
- **Source:** `rtl433-<serial>:name=<node>-sonde-<serial>`, the channel the first window's centre, such as `404.850000MHz`. The type collides with no phy of Kismet's own: its RFSENSOR phy takes only `RTL433`, its meter phy only rtl_433's meter records.
- The record carries no reception time of its own; the sonde's own time is `datetime`.

- One record per frame a decoder decoded: about one a second per sonde (DFM: one per GPS second).
- A frame whose serial is not known yet is not sent: an empty `id`, or dfm09mod's placeholder
  `DFM-xxxxxxxx`, which it writes until the serial, sent a piece per frame, is whole.
- kr-sonde forwards only decoder lines that are one whole JSON object with an `id` key; anything
  else a decoder prints is not a frame.
- **Content:** identifiers, positions and weather data only. These are left out:
  - the decoders' auxiliary payloads (`aux`: XDATA of ozone and other instruments);
  - configuration dumps (`rs41_conf*`, `rs41_calconf*`, `rs41_mainboard*`, `rs41_subfrm`);
  - `version`, `rawid`, `aprsid`, `diff_GPS_MSL`, `gpsutc_leapsec`.
- **Nothing is uploaded anywhere.** There is no SondeHub upload and no listener position; the
  records go only to the user's own Kismet.
- A field is **absent** when the decoder does not give it, or gives it as "none", or gives a value
  outside what a sonde can measure. Absent never means 0. The values dropped (SondeAdapter.kt) are:
  - a temperature at or below -273 °C, or at or above 100 °C;
  - a humidity below 0 % or above 110 %;
  - a pressure at or below 0 hPa, or at or above 1200 hPa;
  - a battery voltage at or below 0 V;
  - a heading outside 0-360 degrees;
  - an RS41 burst timer of 65535 (or a negative one), and a `tx_frequency` at or below 0;
  - `nan` or `inf`;
  - a `datetime` that is not a real date or time of day, such as rs41mod's
    `0000-00-00T00:00:00.000Z` of a frame without GPS (and `datetime_ref` with it);
  - **the whole GPS group** (`lat`, `lon`, `alt_m`, `position_ref`, `vel_h_ms`, `vel_v_ms`,
    `heading_deg`, `sats`) when the frame has no GPS fix. Each decoder shows that its own way
    (SondeAdapter.noFix):
    - an encrypted RS41-SGM (`encrypted` true). It sends its own block in place of the GPS
      blocks, which rs41mod never decodes, yet it prints the frame with every GPS field 0 and the
      date 0000-00-00 (rs41mod.c:2305-2309);
    - an **M10 with no satellites** (`sats` 0), or at m10m20mod's empty position, 90 N 0 E (its
      GPS's empty value, 0x40000000, read as degrees: m10m20mod.c:448). m10m20mod then prints
      lat 90, lon 0, alt 150, speeds and heading 0, and the GPS receiver's placeholder date,
      `2019-04-07T00:00:00.000Z` (GPS week 2048 with the 18 s of leap seconds taken off). Its
      `datetime` and `datetime_ref` are absent too. Its `frame` stays: a GPS count that does not
      change while there is no fix;
    - an **iMet-4 with no satellites** (`sats` 0). imet4iq prints the position the GPS packet
      holds whenever its CRC is good (imet4iq.c:1086-1126): in radiosonde_auto_rx's sample, a
      sonde on the ground is printed 1,300 km away and 10 km up, jumping by a degree between
      frames. Its `datetime` stays: its GPS clock runs on, a second a frame, and the
      app's name for it is made of it;
    - a position of exactly 0, 0 (no fix), whose altitude, speeds and satellites are zeros too;
    - a position out of range.

    `sats` 0 alone is not the rule for the other decoders: rs41mod leaves the satellite count
    out on newer RS41 firmware (rs41mod.c:1155 and :1210-1212, a TODO), so an RS41 can print 0
    with a real fix, which is kept.

| Field | JSON type | Unit / values | Present | Meaning | From the decoder's |
|---|---|---|---|---|---|
| `serial` | string | | always | The sonde's serial, the key, as its decoder prints its `id`: `S1234567` (RS41), `DFM-123456` (DFM), `M10-805-2-12345` (M10), `M20-105-1-12345` (M20; an M20 that sends no serial number gets `M20-000-0-00000-NNN`, whose last digits are its GPS count less its frame counter, modulo 256: the same for one sonde, frame after frame, m10m20mod.c:426 and :623-627), `IMET5-55667788` (iMet-54), `MTS01-10010365` (MTS-01: 8 characters after `MTS01-`, mts01mod.c:67 and :197); for iMet-4 see `serial_derived`. (m10m20mod's `aprsid`, such as `ME0123456`, is not the serial and is not sent) | `id` |
| `serial_derived` | bool | true | iMet-4 only (`type` `IMET4`, which an iMet-1-RS is too, named the same way) | The iMet-4 sends no serial (imet4iq names each one `iMet`). The app makes one: `IMET4-<MHz to 0.1>-<switch-on time, UTC>`, such as `IMET4-402.0-20261123T111820Z`. The switch-on time is the frame's time less its frame count, taken from the GPS time scale imet4iq gives (`ref_datetime` `GPS`) to UTC by the 18 s GPS runs ahead (SondeAdapter.GPS_UTC_S). A frame without a time gives `IMET4-<kHz>`, the frequency alone, such as `IMET4-401994` (see "For the Kismet side") | (the app's) |
| `type` | string | `RS41`, `DFM`, `M10`, `M20`, `IMET4`, `IMET54`, `MTS01` | always | kr-sonde's name for the family dft_detect found, which is not always dft_detect's own: its `DFM9` is sent as `DFM`, `IMET5` as `IMET54`, and `IMET1RS` (the iMet-1-RS, which kr-sonde has imet4iq decode as it does the iMet-4, without imet4iq's `--imet1`) as `IMET4` (krsonde.c SONDES). So an iMet-1-RS is a `type` `IMET4` with `decoder` `imet4iq`, no `subtype`, and an iMet-4's made-up name (`serial_derived`): Kismet cannot tell the two apart from the record | (kr-sonde's) |
| `subtype` | string | as the decoder prints it: `RS41-SGP`, `RS41-SGM`, `0xA:DFM09P`, `0x20`, `IMET54` ... | when the decoder gives one | Model or variant | `subtype` |
| `decoder` | string | `rs41mod`, `dfm09mod`, `m10m20mod`, `imet4iq`, `imet54mod`, `mts01mod` | always | The program that decoded the frame | (kr-sonde's) |
| `freq_hz` | int | Hz, **393 000 000-413 000 000** (the card's window centres, 395-411 MHz, and the widest usable half width, 1.6 MHz at 3.2 MS/s, rounded out; 394.05-411.95 MHz at the default ±0.95 MHz). A frame outside it is not sent (and the card says so); none is expected, as kr-sonde refuses a `--channel` of the card's more options that is not within the usable half width of every window, such as `--channel 433M:RS41`. Sondes fly in 400.15-406 MHz; Kismet should take the whole range | always | Where the app heard it: the channel's centre after dft_detect's offset estimate, measured anew at each detection, or the frequency of a `--channel` (always within the usable half width of the window the dongle is on, so never an alias of another frequency) | (kr-sonde's) |
| `snr_db` | number | dB, finite, 0 or more: at least the card's `--snr` threshold (0-60, default 10) for a channel kr-sonde found, 0 for one given on the command line; no upper bound kept | always | The peak over the median noise in the 2048-point spectrum (1.17 kHz bins) when the channel was found; 0 for a channel given on the command line | (kr-sonde's) |
| `frame` | int | | when given | The decoder's frame number: the RS41's frame counter, DFM's GPS seconds, M10/M20's GPS count, the iMet-4's frame counter, MTS-01's frame number. **iMet-54: its UTC time of day in seconds, 0-86400** (imet54mod.c:585-587, hours x 3600 + minutes x 60 + seconds, rounded), which drops back to 0 at 00:00 UTC: not a counter, and not monotonic for a sonde in the air at midnight (every 00Z sounding). Order a sonde's frames by when they arrived (or by `datetime` with a date), not by `frame` | `frame` |
| `datetime` | string | ISO 8601 with a `Z` suffix, **in the time scale `datetime_ref` names**: `YYYY-MM-DDTHH:MM:SS.sssZ`; time of day only, `HH:MM:SS[.sss]Z`, from iMet-4 and iMet-54 | when given, and a real date or time; not an M10's without a fix (a placeholder) | The sonde's own time | `datetime` |
| `datetime_ref` | string | `GPS`, `UTC` | with `datetime` | `GPS`: the GPS time scale, leap seconds not applied (18 s ahead of UTC since 2017); `UTC`: UTC. RS41: GPS or UTC, as its firmware sends it; DFM, M10, MTS-01, iMet-54: UTC; M20, iMet-4: GPS (each decoder's `ref_datetime`) | `ref_datetime` |
| `lat`, `lon` | number | degrees, WGS-84 | when given, in range and with a fix: not 0, 0, not an M10 or iMet-4 with no satellites; never for an encrypted RS41 | The sonde's reported position | `lat`, `lon` |
| `alt_m` | number | metres, finite, as the decoder prints it: no range kept by the app (below 0 is possible near the sea, the GPS's error) | when given, with a fix; never for an encrypted RS41 | The sonde's reported altitude, by `position_ref` | `alt` |
| `position_ref` | string | `GPS`, `MSL` | with `alt_m` | `GPS`: `alt_m` is the height above the WGS-84 ellipsoid; `MSL`: above mean sea level | `ref_position` |
| `vel_h_ms` | number | m/s | when given, with a fix | Horizontal speed | `vel_h` |
| `vel_v_ms` | number | m/s, + up | when given, with a fix | Vertical speed: + ascending, - descending after burst | `vel_v` |
| `heading_deg` | number | degrees true, 0-360 | when given, with a fix | Direction of travel | `heading` |
| `temp_c` | number | °C | when valid | Air temperature | `temp` |
| `humidity_pct` | number | % relative humidity, 0-110 | when valid | Relative humidity | `humidity` |
| `pressure_hpa` | number | hPa | when valid | Air pressure (measured, or derived from GPS height on RS41-SG) | `pressure` |
| `sats` | int | 0 or more, as the decoder prints it: no upper bound kept by the app | when given, with a fix | GPS satellites used | `sats` |
| `batt_v` | number | volts | when given | Battery voltage | `batt` |
| `burst_timer_s` | int | seconds | RS41, only while its timer runs | Time left on the burst/kill timer | `bt` |
| `encrypted` | bool | | **RS41-SGM only** (true or false) | true for an encrypted RS41-SGM, whose GPS is then absent (above); false for an SGM that does not encrypt. Never present for RS41-SG/SGP | `encrypted` |
| `tx_freq_khz` | int | kHz | RS41, when given | The frequency the sonde is set to send on | `tx_frequency` |

Which decoder gives which field:

| Decoder | Its fields |
|---|---|
| rs41mod | all of the above but `serial_derived`; `encrypted` for an RS41-SGM only; no GPS fields when encrypted |
| dfm09mod | no humidity or pressure |
| m10m20mod | M10: **no humidity or pressure** (m10m20mod prints an M10's humidity only at `-vv`, m10m20mod.c:1175-1179, which kr-sonde does not pass); with no satellites, no GPS group and no `datetime`. M20: **no `sats`** (m10m20mod.c:1105-1123 prints none; M10 does, :1165) |
| imet4iq (iMet-4, and the iMet-1-RS, sent as `IMET4`) | time-of-day `datetime`, no serial, no speeds or heading; with no satellites, no GPS group |
| imet54mod | position, temperature and humidity only; its `frame` is its time of day in seconds (UTC, 0-86400), the same time as its `datetime` (`HH:MM:SS.sssZ`), and restarts at 00:00 UTC |
| mts01mod | no humidity, pressure, vertical speed or **`sats`** (mts01mod.c:254-266) |

**iMet-4 names.** The iMet-4 sends no serial. The app names it by its switch-on time (its time less its frame count, put in UTC) and its frequency to 100 kHz; the date comes from the phone's clock, as the sonde sends its time of day only, and is the one that puts the time no more than an hour ahead of the phone's clock, so a sonde in the air at 00:00 UTC keeps its name. Within a run of the app one sonde keeps one name: a frame within 2 s of a known iMet-4's switch-on time and 100 kHz of its last frequency gets that sonde's name, whichever source hears it (the app keeps the last 32). A frame with no time gives `IMET4-<kHz>`, which stands for "an iMet-4 near that frequency", not one sonde. Across runs of the app the name is normally the same; it can differ when the frame and its time disagree by a second or the frequency lies near a 50 kHz boundary. Kismet treats `serial_derived` names of one type whose switch-on times are within a few seconds and frequencies within 100 kHz as one sonde.

**Frame order.** `frame` is each decoder's own number: for the iMet-54 it is the time of day, which goes back to 0 at 00:00 UTC. Order a sonde's frames by when they arrived, or by `datetime` with a date, never by keeping only frames above the last `frame`.

**The interim RFSENSOR form** (the card's *Also as rtl_433 sensors (RFSENSOR)*, off by default): each frame is also sent as an `RTL433` record, which Kismet's RFSENSOR phy shows with no change to Kismet. `model` is the `type`, `id` the `serial`, `freq` in MHz; `temperature_C` and `humidity` (an integer) only when valid; no position (RFSENSOR places the device at the receiver), and no `speed` or `direction_deg`, which would make it a weather station. Turn it off on a Kismet with the RADIOSONDE phy.

```json
{"model":"RS41","id":"S1234567","freq":405.300054,"temperature_C":-54.3,"humidity":12}
```

**In Kismet** (the `RADIOSONDE` phy, [Radiosondes](Aircraft-and-Radiosondes#radiosondes)): one device per `serial`, its MAC from a hash of the serial, the same whatever decoder or dongle heard it; the device at the sonde's own position by default, or at the phone's with `radiosonde_location=receiver`; a track of its positions. A record over 4096 bytes or not a JSON object, without a valid serial or with an unknown `type` is refused; a field out of range is dropped and the rest used.

Examples (values made up, in the decoders' formats; positions near 0N 0E). An RS41-SGP (rs41mod prints no `encrypted` for an SGP):

```json
{"serial":"S1234567","type":"RS41","subtype":"RS41-SGP","decoder":"rs41mod","freq_hz":405300054,"snr_db":23.4,"frame":5052,"datetime":"2026-11-23T11:32:18.999Z","datetime_ref":"GPS","lat":0.66937,"lon":0.87883,"alt_m":28560.22311,"position_ref":"GPS","vel_h_ms":17.55852,"vel_v_ms":6.83796,"heading_deg":267.70507,"temp_c":-54.3,"humidity_pct":12.1,"pressure_hpa":15.02,"sats":8,"batt_v":2.7,"tx_freq_khz":405300}
```

An encrypted RS41-SGM, without its GPS group:

```json
{"serial":"T2310123","type":"RS41","subtype":"RS41-SGM","decoder":"rs41mod","freq_hz":403000100,"snr_db":23.4,"frame":4321,"batt_v":2.9,"encrypted":true,"tx_freq_khz":403000}
```

An iMet-4:

```json
{"serial":"IMET4-402.0-20261123T111820Z","serial_derived":true,"type":"IMET4","decoder":"imet4iq","freq_hz":401994200,"snr_db":23.4,"frame":812,"datetime":"11:32:10Z","datetime_ref":"GPS","lat":-0.08,"lon":0.71,"alt_m":5432,"position_ref":"MSL","sats":10,"temp_c":-12.34,"humidity_pct":33.21,"pressure_hpa":512.3,"batt_v":5.1}
```

## `vdl2` and `acars`: aircraft datalink on VHF

- **From:** the VDL2 and VHF ACARS presets; dumpvdl2 2.7.0 and acarsdec 4.7, each with libacars 2.2.3, each a program of its own fed the dongle's samples; `Vdl2Adapter.kt` and `AcarsAdapter.kt` build each record afresh from the fields below and check it.
- **Source:** `rtladsb-<serial>:name=<node>-vdl2-<serial>` or `...-acars-<serial>`, the channel the dongle's centre (`136.850000MHz` for VDL2 Europe, `136.820000MHz` for North America, `131.687500MHz` for the ACARS preset). A record's own frequency is `freq_khz`, and its reception time by the phone's clock `rx_time_ms`. A record is under 1 KiB.

- **vdl2:** one record per AVLC frame dumpvdl2 decoded (its CRC good) that has an **aircraft** at
  one end (source or destination address type "Aircraft"). Frames between ground stations, and a
  ground station's frames to all stations (GSIF), are counted on the card and not sent.
- **acars:** one record per ACARS block acarsdec decoded (its block check good, or corrected:
  `errors`) whose address field names an aircraft (a registration of the charset below). Blocks
  without a block id or with an empty or all-dots address are counted and not sent.
- **Never sent, by construction** (the adapters copy only the fields of the tables below into a
  new object, and refuse a record with any other field):
  - the ACARS message text, its message number (`msgno`), sublabel and MFI, and everything
    acarsdec reads out of the text (departure, destination, ETA, OOOI times);
  - CPDLC, ADS-C groups other than the basic report's position and time (no intent, no
    meteorological, no predicted route), MIAM, X.25/CLNP/IDRP payloads, the XID's ground-station
    lists and every other XID parameter but the aircraft's location;
  - the raw frame, its octets, or any hex dump;
  - the phone's position for the aircraft.
- A field is **absent** when the frame does not carry it, or carries it outside the contract's
  charset or range; absent never means 0 or "".
- Nothing is ever sent to an aggregator (airframes.io or any other): the only receiver is the
  Kismet server the app is configured for.

### `vdl2` fields

| Field | JSON type | Unit / values | Present | Meaning | dumpvdl2 JSON |
|---|---|---|---|---|---|
| `address` | string | 6 lowercase hex digits, not `000000` | always | The aircraft's AVLC address: its ICAO 24-bit address | `avlc.src.addr` or `avlc.dst.addr` of type `Aircraft` |
| `icao` | bool | `true` only | always | The address is an ICAO address (VDL2's aircraft address type 1 is the ICAO address, ICAO Doc 9776). Kept as a field for a future non-ICAO address type; the app never sends `false` and its own check refuses a record with it | (fixed) |
| `direction` | string | `air_to_ground`, `ground_to_air`, `air_to_air`, `air_to_all` | always | Which way the frame went. `ground_to_air`: the aircraft is the destination | `avlc.src.type`, `avlc.dst.type` |
| `airborne` | bool | | with `air_to_*` only | The aircraft's own air/ground bit, sent in its frames | `avlc.src.status` (`Airborne`, `On ground`) |
| `gs_address` | string | 6 lowercase hex digits | when the other end is a ground station | The ground station's 24-bit address. An identifier of the station, not a device | `avlc.src.addr`/`avlc.dst.addr` of type `Ground station` |
| `freq_khz` | int | kHz, 118000-137000 | always | The channel the frame was heard on | `vdl2.freq` (Hz) / 1000, rounded |
| `rx_time_ms` | int | Unix ms | always | When dumpvdl2 received the burst (the phone's clock) | `vdl2.t.sec`, `vdl2.t.usec` |
| `sig_level_db` | number | dB (dBFS-like, dumpvdl2's), 1 decimal, -150..30 | always | Signal level | `vdl2.sig_level` |
| `noise_level_db` | number | dB, 1 decimal, -150..30 | always | Noise level | `vdl2.noise_level` |
| `freq_skew_ppm` | number | ppm, 1 decimal, -1000..1000 | always | The burst's frequency error: the dongle's error plus the aircraft's. A dongle with `-p` set right shows near 0 | `vdl2.freq_skew` |
| `fec_octets` | int | 0-255 | when dumpvdl2 says | Octets the Reed-Solomon code corrected | `vdl2.octets_corrected_by_fec` |
| `frame_type` | string | `I`, `S`, `U` | always | AVLC frame type | `avlc.frame_type` |
| `command` | string | 1-32 of `A-Za-z0-9 ()_x` | S and U frames | The S/U command (`XID`, `RR`, `DM` ...) | `avlc.cmd` |
| `xid_type` | string | 1-32 of `A-Z0-9_` | XID frames | The XID's kind (`GSIF`, `XID_CMD_LE`, `XID_RSP_LE`, `XID_CMD_HO`, `XID_CMD_LCR` ...); its parameters are not sent, but the aircraft location | `avlc.xid.type` |
| `registration` | string | 1-7 of `A-Z0-9-`, starting with `A-Z0-9` | when an ACARS message in the frame has one | The aircraft's registration, the ACARS address without its leading dots | `avlc.acars.reg` |
| `flight` | string | 1-6 of `A-Z0-9` | ACARS messages from the aircraft (`air_to_*`) with one | Flight id | `avlc.acars.flight` |
| `label` | string | 2 printable ASCII characters | with an ACARS message | ACARS label (`H1`, `B6`, `_d` ...: the second character DEL is written `d`) | `avlc.acars.label` |
| `block_id` | string | 1 printable character | with an ACARS message | ACARS block id: `0`-`9` from the aircraft, `A`-`Z`/`a`-`z` from the ground | `avlc.acars.blk_id` |
| `mode` | string | 1 printable character | with an ACARS message | ACARS mode character (`2` for VDL2 Category B ...) | `avlc.acars.mode` |
| `ack` | string | 1 printable character, or `NAK` | with an ACARS message | Technical acknowledgement (the block id acknowledged), `NAK` for none | `avlc.acars.ack` (`!` = NAK) |
| `datalink_position` | object | below | when the frame carries a position the aircraft sent | Where the aircraft said it was | XID `ac_location`, or ADS-C basic report |

`datalink_position`:

| Field | JSON type | Unit / values | Present | Meaning |
|---|---|---|---|---|
| `source` | string | `xid`, `adsc` | always | `xid`: the XID's aircraft location parameter (ICAO Doc 9776: 0.1 degree, 1000 ft); `adsc`: an ADS-C basic or emergency basic report in an ARINC 622 message whose CRC was good |
| `lat`, `lon` | number | degrees WGS-84, 6 decimals, -90..90, -180..180 | always | The reported position |
| `alt_ft` | int | feet, -2000..130000 | always | The reported altitude (XID: to 1000 ft; ADS-C: pressure altitude, 4 ft steps) |
| `report_ts_s` | number | seconds past the hour, 0..3599.875 | ADS-C only | The report's own time stamp (ADS-C counts in 1/8 s within the hour). The report may be minutes old: Kismet must treat it as the time of the position, not `rx_time_ms` |
| `accuracy_nm` | number | nautical miles, 0..30 | ADS-C, when given | Figure of merit's position accuracy |

Rules (the app's check, `Vdl2Adapter.problem`, refuses a record that breaks one): a record from an aircraft (`air_to_*`) has `airborne`, one to an aircraft (`ground_to_air`) has not; `datalink_position` and `flight` only in a record whose source is the aircraft (an uplink never carries a position: a ground station's ADS-C contract request has none, and an XID to the aircraft is not its report; the adapter reads neither from a frame to the aircraft); `icao` is `true`.

### `acars` fields

| Field | JSON type | Unit / values | Present | Meaning | acarsdec JSON |
|---|---|---|---|---|---|
| `registration` | string | 1-7 of `A-Z0-9-`, starting with `A-Z0-9` | always | The aircraft's registration: the ACARS address without its leading dots | `tail` |
| `direction` | string | `downlink`, `uplink` | always | `downlink` when the block id is `0`-`9` (the aircraft's), else `uplink` | (from `block_id`) |
| `flight` | string | 1-6 of `A-Z0-9` | downlinks with one | Flight id | `flight` |
| `label` | string | 2 printable ASCII characters | always | ACARS label (`_d` for `_`+DEL) | `label` |
| `block_id` | string | 1 printable character | always | ACARS block id | `block_id` |
| `mode` | string | 1 printable character | always | ACARS mode character (`2` Category A, `@`-`]` Category B ...) | `mode` |
| `ack` | string | 1 printable character, or `NAK` | when acarsdec gives one | Technical acknowledgement | `ack` (`false` = NAK) |
| `freq_khz` | int | kHz, 118000-137000 | always | The channel | `freq` (MHz) x 1000, rounded |
| `rx_time_ms` | int | Unix ms | always | When acarsdec received the block (the phone's clock; acarsdec is run with `-T`) | `timestamp` |
| `level_db` | number | dB, 1 decimal, -150..30 | always | Signal level | `level` |
| `noise_db` | number | dB, 1 decimal, -150..30 | when given | Noise level | `noise` |
| `errors` | int | 0-255 | when given | Bit errors the block check corrected | `error` |
| `datalink_position` | object | as for `vdl2`, but `source` is `adsc` only (VHF ACARS has no XID) | downlinks with an ADS-C basic report (ARINC 622, CRC good) | Where the aircraft said it was | `libacars` ... `arinc622` ... `basic_report` |

Rules (the app's check, `AcarsAdapter.problem`, refuses a record that breaks one): `flight` and `datalink_position` only in a downlink; a position's `source` is `adsc`.

**Numbers the decoder left out.** A level, a frequency, a coordinate or a time the decoder's line lacks, gives as `null` (cJSON's way of printing a non-finite number) or as a string is treated as absent: a field the contract has always (`sig_level_db`, `noise_level_db`, `freq_skew_ppm`, `level_db`, `freq_khz`) makes the app refuse the line; a position with a part missing is left out; `report_ts_s` and `noise_db` are left out alone; a missing `rx_time_ms` of acarsdec is the phone's time. A refused line is counted on the card; it is never passed on.

**In Kismet** (the ADSB phy's extension, [Aircraft: the other links](Aircraft-and-Radiosondes#aircraft-the-other-links)):

- `vdl2`: the ADSB phy's own device for `address`, the same as on 1090 MHz and UAT, heard via `VDL2`. `gs_address` is a property of the record, not a device.
- `acars`: VHF ACARS carries no ICAO address. The record goes on its registration's device, `02:31:H2:H1:H0:A0` ([The registration key](#the-registration-key)), heard via `ACARS`, until a VDL2, Inmarsat Aero or HFDL record pairs that registration with an ICAO address that passes Kismet's pairing check; its later records then go on the ICAO device.
- `datalink_position` goes into the sub-record `adsb.ext.datalink_position` and never moves the device. An ADS-C `report_ts_s` is resolved to the latest such time no later than a minute after the record was received.
- **Copies on a neighbouring channel.** Both decoders let a strong signal through to their other channels, 21-50 dB down, and decode it there too. Kismet keeps the strongest record of each block within a second (VDL2: address, direction, frame type, command or label, block id; ACARS: registration, label, block id, mode) and counts the others as `copies`, adding no frequency from them.
- **Refused whole:** a record over 4096 bytes, not a JSON object or with a key twice (`rejected_json`); one without a valid `address` (`vdl2`: 6 lowercase hex digits) or `registration` (`acars`) (`rejected_address`). A field of the wrong type, range or charset is dropped and the rest used; a field Kismet does not know is never kept or shown.

Examples, from the app's adapters on the decoders' output for generated test signals (test identities, positions near 0N 0E). An XID from the aircraft, with its location (`vdl2`):

```json
{"address":"f00001","icao":true,"direction":"air_to_ground","airborne":true,"gs_address":"1f0001","freq_khz":136725,"rx_time_ms":1797242433497,"sig_level_db":-5.9,"noise_level_db":-3.7,"freq_skew_ppm":0.2,"fec_octets":0,"frame_type":"U","command":"XID","xid_type":"XID_CMD_LE","datalink_position":{"source":"xid","lat":0.1,"lon":0.2,"alt_ft":10000}}
```

An ACARS B6 message in a VDL2 frame, with an ADS-C basic report; its text is not sent (`vdl2`):

```json
{"address":"f00001","icao":true,"direction":"air_to_ground","airborne":true,"gs_address":"1f0001","freq_khz":136725,"rx_time_ms":1797242433497,"sig_level_db":-5.9,"noise_level_db":-3.7,"freq_skew_ppm":0.2,"fec_octets":0,"frame_type":"I","registration":"TEST01","flight":"TST001","label":"B6","block_id":"1","mode":"2","ack":"NAK","datalink_position":{"source":"adsc","lat":0.123425,"lon":0.234489,"alt_ft":35000,"report_ts_s":0,"accuracy_nm":8}}
```

A VHF ACARS H1 downlink; its text is not sent (`acars`):

```json
{"registration":"TEST05","direction":"downlink","flight":"TST005","label":"H1","block_id":"1","mode":"2","ack":"NAK","freq_khz":131550,"rx_time_ms":1797243899216,"level_db":-5.5,"noise_db":-80.9,"errors":0}
```

## `adsl`, `ogn` and `flarm`: the FLARM band

- **From:** the FLARM-band presets; the app's own decoder (`android/native/flarm.c`, in the app's native library, run in the app's process as the UAT decoder is), whose records `FlarmAdapter.kt` checks before anything is sent.
- **Source:** `rtladsb-<serial>:name=<node>-flarm-<serial>`, the channel the first channel decoded (`868.200000MHz` for the Europe preset, `916.200000MHz` for the 916.2 MHz one). The JSON block's `type` is the record's `protocol`. The records reach Kismet within about 0.1 s of the decode; ADS-L and OGN records may carry the sender's own second within the minute (`time_qs`, `time_s`).
- **The radio side.** The dongle runs at 2 MS/s, tuned so that every channel is 250-800 kHz from its centre; at most 4 channels, at least 200 kHz apart, within 1.6 MHz of each other, whole kHz, in 863-870 or 902-928 MHz. Every channel is searched for ADS-L's M-band, OGNTP and FLARM; a channel in 869.4-869.65 MHz is ADS-L's O-band low data rate instead. Not decoded: ADS-L's O-band high data rate and its FEC packets, FANET, PilotAware.

- **`adsl`**: one record per ADS-L **Traffic** packet (payload type 2) whose CRC-24 checked out,
  M-band or O-band LDR, network-header version 0 or 1, key index 0 (XXTEA with the zero key,
  "scrambled") or 3 (unscrambled). The sender's address and AMT, its position, motion, category and
  accuracy fields as the packet gives them.
- **`ogn`**: one record per OGNTP **position** packet whose header parity and LDPC (208,160) checked
  out, not encrypted, not an "Other" (status, info, weather) packet. **Only from a build with OGN's
  LDPC table, which the APK does not have** (the table is GPL-3.0, from SoftRF):
  the APK never sends an `ogn` record; it counts OGN packets as unverified.
- **`flarm`**: one record per FLARM packet whose CRC-16 checked out and whose clear header says it is
  an Air V7 position (type 2) and not NoTrack: **the identity only** (address, address type,
  stealth flag). FLARM's payload is encrypted; it is never decrypted, and no FLARM position, speed,
  altitude or track is ever sent.
- **Never sent, never kept** (each counted in the decoder's stats, `withheld`):
  - FLARM packets with the **NoTrack** bit, and every FLARM packet that is not type 2 (V6 and
    others carry NoTrack inside their encrypted part, so the app cannot honour it: they are all
    withheld);
  - OGN packets with the **Encrypted** bit, and OGN "Other" packets;
  - ADS-L payloads other than Traffic (status, FIS-B, ...), ADS-L packets with a reserved key index
    (1, 2: encryption) or a network-header version above 1;
  - OGN packets from a build without the LDPC table.
- A stealth sender (**FLARM's stealth bit, OGN's stealth bit**): its identity is sent with
  `stealth: true`; an OGN stealth record carries **no position group**. (FLARM never has one.)
- Random and anonymous addresses (ADS-L AMT 0, OGN and FLARM address type 0, FLARM 3) are sent
  as they are and are never linked to another address or an identity by the app; Kismet does not
  either (see Device keys).
- The app does not use the OGN DDB (devices database), and so does not look up or apply its
  no-track/no-ident flags; a Kismet consumer that adds a lookup must honour them.
- Nothing is sent to any aggregator (OGN APRS, glidernet, others): only to the user's own Kismet.
- A field is **absent** when it is unknown or invalid in the packet. Absent never means 0.

### Common fields (every record)

| Field | JSON type | Values | Meaning |
|---|---|---|---|
| `protocol` | string | `adsl`, `ogn`, `flarm` | the protocol; also the JSON block's `type` |
| `address` | string | 6 lowercase hex digits | the 24-bit address the packet gives |
| `address_type` | string | per protocol, below | what kind of address it is |
| `icao` | boolean | | true exactly when `address_type` is `icao` |
| `freq_khz` | integer | 863000-870000 or 902000-928000 | the channel it was decoded on |
| `level_dbfs` | number | -120.0 to 0.0 | the packet's level, dB of the dongle's full scale (0: full scale or above) |
| `snr_db` | number | -20.0 to 80.0 | the level over the channel's noise floor (in 400 kHz) |
| `freq_err_khz` | number | -60.0 to 60.0 | the carrier's offset from the channel; a packet further off is taken for a neighbour's leakage and dropped |

Readers must not rely on the order of the fields.

### `adsl`

| Field | JSON type | Values | Present | Meaning (ADS-L SRD-860 Issue 2) |
|---|---|---|---|---|
| `address_type` | string | `random` (AMT 0), `reserved` (1-4), `icao` (5), `flarm` (6), `ogn` (7), `fanet` (8), `manufacturer` (9-63) | always | from the AMT alone |
| `amt` | integer | 0-63 | always | the address mapping table entry |
| `relayed` | boolean | | always | the relay bit |
| `protocol_version` | integer | 0-1 | always | the network header's version (0: Issue 1, 1: Issue 2) |
| `band` | string | `M`, `O-LDR` | always | `O-LDR` exactly when `freq_khz` is 869400-869650 |
| `time_qs` | integer | 0-59 | when valid | the time of the position, quarter-seconds into the 15 s period |
| `flight_state` | string | `undefined`, `ground`, `airborne`, `reserved` | always | |
| `aircraft_category` | integer | 0-31 | always | the ADS-L aircraft category code |
| `emergency` | integer | 0-7 | always | the emergency status code |
| `lat`, `lon` | number | -90..90, -180..180 | together, when the packet has a position | degrees, WGS84 |
| `gs_ms` | number | 0-238 | when valid | ground speed, m/s |
| `alt_wgs84_m` | integer | -320 to 61104 | when valid | altitude above the WGS84 ellipsoid, m |
| `vert_rate_ms` | number | -118 to 119 | when valid | vertical rate, m/s, up positive |
| `track_deg` | number | 0-359.3 | when `gs_ms` is present and above 0 | true track, degrees |
| `sil`, `sda` | integer | 0-3 | always | source integrity, design assurance |
| `nic` | integer | 0-15 | always | navigation integrity category |
| `nac_p` | integer | 0-7 | always | horizontal position accuracy (HFOM code) |
| `gva` | integer | 0-3 | always | vertical accuracy (VFOM code) |
| `nac_v` | integer | 0-3 | always | velocity accuracy |

### `ogn`

| Field | JSON type | Values | Present | Meaning (OGN tracking protocol) |
|---|---|---|---|---|
| `address_type` | string | `random`, `icao`, `flarm`, `ogn` | always | the header's address type 0-3 |
| `relay_count` | integer | 0-3 | always | |
| `emergency` | boolean | | always | |
| `stealth` | boolean | | always | when true, no position group |
| `fec_corrected` | integer | 0-6 | always | bits the LDPC decoder corrected |
| **position group** | | | all of `lat`, `lon`, `fix_quality`, `fix_3d`, `dop`, `gs_ms`, `track_deg`, `aircraft_type`, `aircraft_type_name`, or none | never with `stealth: true` |
| `lat`, `lon` | number | -90..90, -180..180 | group | degrees |
| `fix_quality` | integer | 1-3 | group | (0, no fix, gives no group) |
| `fix_3d` | boolean | | group | |
| `dop` | number | 1.0-24.6 | group | dilution of precision |
| `gs_ms` | number | 0-383.6 | group | ground speed, m/s |
| `track_deg` | number | 0-359.7 | group | |
| `aircraft_type` | integer | 0-15 | group | |
| `aircraft_type_name` | string | `unknown`, `glider`, `tow_plane`, `helicopter`, `parachute`, `drop_plane`, `hang_glider`, `paraglider`, `powered`, `jet`, `ufo`, `balloon`, `airship`, `uav`, `reserved`, `static` | group | the name of `aircraft_type`, in that order |
| `time_s` | integer | 0-59 | with the group, when valid | the second of the fix |
| `alt_msl_m` | integer | 0-61436 | with the group, only when `fix_3d` | GNSS altitude, m |
| `alt_std_m` | integer | -256 to 61691 | only with `alt_msl_m` | pressure (standard) altitude, m |
| `climb_ms` | number | -95.6 to 95.6 | with the group, when given | |
| `turn_dps` | number | -47.6 to 47.6 | with the group, when given | turn rate, degrees/s |

The maxima of `dop`, `gs_ms`, `alt_msl_m`, `alt_std_m`, `climb_ms` and `turn_dps` are the top codes
of OGN's variable-resolution encoding, which adds half a step within each range above the first
(for example `gs_ms`: code 0x3FF is 383.6 m/s, not 383.2). The packet fixture `ogn_topcodes`
(address `0e0006`) carries every one of them.

### `flarm`

| Field | JSON type | Values | Present | Meaning |
|---|---|---|---|---|
| `address_type` | string | `random`, `icao`, `flarm`, `anonymous` | always | the clear header's address type 0-3 |
| `stealth` | boolean | | always | the clear header's stealth bit |

No other field. A `flarm` record never has a position, speed, altitude or track.

### Rules a consumer must check

1. The record is one flat JSON object of strict JSON (RFC 8259: quoted names, `:`, nothing after
   it; the app reads the line itself for this, `FlarmAdapter.flatProblem`, since Android's org.json
   keeps the last of a key given twice and takes unquoted names and `=`), with no key twice, no field outside its protocol's table and every
   field of the "always" rows; each field of its JSON type (integers are integers, not `1.0`;
   booleans are `true`/`false`, not 0/1) and within its values.
2. `icao` is true exactly when `address_type` is `icao`.
3. `adsl`: `address_type` follows `amt`; `lat` and `lon` together; `track_deg` only with
   `gs_ms` > 0; `band` follows `freq_khz`.
4. `ogn`: the position group whole or absent; no optional position field without the group;
   no group with `stealth: true`; `alt_msl_m` only with `fix_3d`; `alt_std_m` only with
   `alt_msl_m`; `aircraft_type_name` follows `aircraft_type`.
5. `flarm`: nothing beyond the table.

A record that breaks one of them is not taken (the app does not send it, and says so on the card
and in Kismet's messages once a minute). `tests/sdr/flarm_hostile.jsonl` holds a line for each rule, with what each must give.

### Device keys

The same aircraft may be heard on 1090 MHz, UAT, ADS-L and OGN under one ICAO address: one device. Kismet keys the records so:

| Record | Device key | `adsb.ext.address_namespace` | Heard via |
|---|---|---|---|
| any protocol, `address_type` `icao` | the ADSB phy's own MAC for the ICAO address (`icao_to_mac`) | `icao` | `FLARM`, `OGN` or `ADS-L` |
| any protocol, `address_type` `flarm` | `02:21:A2:A1:A0:A0` (`ns_flarm`, sub 0) | `flarm` | the protocol's |
| any protocol, `address_type` `ogn` | `02:22:A2:A1:A0:A0` (`ns_ogn`, sub 0) | `ogn` | the protocol's |
| `flarm`, `random` | `02:21:..:A1` (sub 1) | `flarm_random` | `FLARM` |
| `flarm`, `anonymous` | `02:21:..:A3` (sub 3) | `flarm_anonymous` | `FLARM` |
| `ogn`, `random` | `02:22:..:A1` (sub 1) | `ogn_random` | `OGN` |
| `adsl`, `random` | `02:23:..:A1` (sub 1) | `adsl_random` | `ADS-L` |
| `adsl`, `reserved` (AMT 1-4) | `02:23:..:AA` to `02:23:..:AD` (subs 10-13, AMT 1-4) | `adsl_reserved` | `ADS-L` |
| `adsl`, `fanet` | `02:23:..:A8` (sub 8) | `fanet` | `ADS-L` |
| `adsl`, `manufacturer` (AMT 9-63) | `02:23:..:A9` (sub 9) | `adsl_manufacturer` | `ADS-L` |

- A FLARM ID heard as ADS-L (AMT 6), OGN (address type 2) and FLARM is one device (`ns_flarm`
  sub 0); likewise an OGN ID heard as ADS-L (AMT 7) and OGN (type 3). This reads ADS-L's AMT 6/7
  and OGN's types 2/3 as naming the same address spaces as FLARM's and OGN's own IDs; it has not
  been checked against real devices.
- ADS-L manufacturer addresses (AMT 9-63) share one sub-namespace: two manufacturers' equal
  addresses would meet in one device.
- Sub-namespaces of `ns_adsl` (the MAC's last byte is `0xA0` | sub): 1 random (AMT 0), 8 FANET,
  9 manufacturer (AMT 9-63), 10-13 the reserved AMTs 1-4. Each kind of address has a sub of its
  own, so a random address never shares a device with a reserved or other address of the same
  24 bits. Subs 0 and 2-7 are unused (AMT 5-7 go to `icao_to_mac`, `ns_flarm` and `ns_ogn`).
- Random addresses change by design: a device per address, never linked to any other.
- Only ICAO addresses are looked up in Kismet's ICAO database.
- An `ogn` or `adsl` position is a direct one (`position_class::direct`); `relayed`/`relay_count`
  do not change that.

**In Kismet** (the ADSB phy's extension, [Aircraft: the other links](Aircraft-and-Radiosondes#aircraft-the-other-links)): heard via `FLARM`, `OGN` or `ADS-L`, keyed as in the table. A record that breaks a rule above is refused whole (`rejected_rule`), one without a valid `address` too (`rejected_address`). ADS-L and OGN positions are the aircraft's own; a `flarm` record has none.

Examples, from the decoder on packet fixtures (test identities near 0N 0E):

```json
{"protocol":"adsl","address":"f00001","address_type":"icao","icao":true,"amt":5,"relayed":false,"protocol_version":1,"band":"M","time_qs":12,"flight_state":"airborne","aircraft_category":4,"emergency":1,"lat":0.049997,"lon":0.069995,"gs_ms":30.00,"alt_wgs84_m":500,"vert_rate_ms":1.500,"track_deg":45.0,"sil":0,"sda":0,"nic":0,"nac_p":5,"gva":2,"nac_v":2,"freq_khz":868200,"level_dbfs":-40.0,"snr_db":30.0,"freq_err_khz":0.0}
{"protocol":"flarm","address":"ee0003","address_type":"flarm","icao":false,"stealth":true,"freq_khz":868200,"level_dbfs":-40.0,"snr_db":30.0,"freq_err_khz":0.0}
```

## `hfdl` and `hfdl_gs`: HFDL, aircraft on HF

- **From:** the HFDL preset; dumphfdl 1.7.0 with libacars 2.2.3, a program of its own, its JSON lines turned into records by `HfdlAdapter.kt`.
- **Source:** `rtladsb-<serial>:name=<node>-hfdl-<serial>`, the channel the window's centre, such as `8.901000MHz`. `type` is `hfdl` (an aircraft) or `hfdl_gs` (a ground station).
- Each record carries **`rx_time_ms`**, the phone's time, in ms since 1970 UTC, that dumphfdl gives the frame: the time to order records by, and the time a position's age is reckoned from.

- **Sent:** one `hfdl` record for each PDU (LPDU) that passed its CRC and that an aircraft sent
  (downlink) or was sent (uplink). One `hfdl_gs` record for each squitter (SPDU) that passed its
  CRC, and for each uplink frame. An uplink frame to several aircraft makes one `hfdl_gs` record
  and one `hfdl` record for each aircraft.
- **Never sent:**
  - message content: ACARS message text, sublabel and MFI; anything libacars decodes from
    ACARS (CPDLC, ADS-C, the MIAM and media-advisory applications, and the rest);
  - the system table's content when a ground station uplinks it;
  - the PDU statistics in performance data;
  - the other stations listed in a squitter;
  - frames with a CRC error;
  - dumphfdl's line itself. The app builds each record from the fields below and refuses a
    record with any other field.
- **The app's log** never holds a decoder line. It holds only what the app made of the line, for
  example `a line that is not JSON (123 characters), not sent`.
- **Nothing leaves the phone** except to the user's own Kismet. Nothing goes to airframes.io or
  any other aggregator.
- dumphfdl is run with only `--output decoded:json:file:path=-`. It is not given
  `--output-corrupted-pdus`, `--output-mpdus`, `--raw-frames`, `--station-id` or StatsD. It writes
  no file and opens no network connection.
- A field is **absent** when the PDU does not carry it, or carries a value outside the field's
  range. Absent never means 0.

### `hfdl`: an aircraft

| Field | JSON type | Unit / values | Present | Meaning | From dumphfdl |
|---|---|---|---|---|---|
| `direction` | string | `downlink` (the aircraft sent it), `uplink` (a ground station sent it to the aircraft) | always | | `lpdu.src.type` / `dst.type` = `Aircraft` |
| `ac_id` | int | 0-255 | always | The HFDL aircraft id. A ground station assigns it at logon, for that station and frequency. 0 means not logged on yet, in a logon request; 255 is the broadcast id, every aircraft. A record of id 0 or 255 always has `icao`: without one it is no one aircraft, and the app does not send it | the aircraft entity's `id` |
| `link_id` | string | 6 lowercase hex digits | always | The key of the link: FNV-1a (32 bits) of `"<gs_id>/<freq_khz>/<ac_id>"`, its low 24 bits | computed by the app |
| `icao` | string | 6 lowercase hex digits, not `000000` or `ffffff` | when known | The aircraft's ICAO 24-bit address | `lpdu.ac_info.icao`, else the entity's `ac_info.icao` |
| `icao_source` | string | `pdu` (the PDU carries it: logon request, confirm, resume, logoff, denied), `cache` (dumphfdl learnt the `ac_id` from a logon it heard on that frequency) | with `icao` | Where the address comes from. A `cache` address can be wrong after a logoff that was not heard | |
| `gs_id` | int | 1-127 | always | The ground station it talks to | the GS entity's `id` |
| `gs_name` | string | letters, digits, space, `.,'()-`, 1-64 characters | when the system table has the station | The station's name, for example `Shannon, Ireland` | system table |
| `freq_khz` | int | 2000-30000 | always | The HFDL frequency it was heard on | `freq` / 1000 |
| `bit_rate` | int | 300, 600, 1200, 1800 | when one of those | | `bit_rate` |
| `slot` | string | `single`, `double` | when given | Frame length: 1 or 2 TDMA slots | `slot` `S`/`D` |
| `lpdu_type` | string | `logon_request`, `logon_request_dls`, `logon_confirm`, `logon_resume`, `logon_resume_confirm`, `logon_denied`, `logoff_request`, `unnumbered_data`, `unnumbered_acked_data`, `other` | always | | `lpdu.type.id` |
| `hfnpdu_type` | string | `performance_data`, `frequency_data`, `system_table`, `system_table_request`, `delayed_echo`, `enveloped_data` (ACARS), `other` | with an `unnumbered_data` or `unnumbered_acked_data` LPDU that carries an HFNPDU | | `hfnpdu.type.id` |
| `assigned_ac_id` | int | 1-255 | `logon_confirm`, `logon_resume_confirm` | The id given | `assigned_ac_id` |
| `sig_level_db`, `noise_level_db`, `snr_db` | number | dB of the decoder's full scale, 1 decimal; `snr_db` = sig − noise. All three or none | downlinks only, when both levels are finite and within −200..50 | The aircraft's signal. An uplink's levels belong to the ground station and go in its `hfdl_gs` record | `sig_level`, `noise_level` |
| `freq_skew_hz` | number | Hz, −100..100, 1 decimal | downlinks, when given | Frequency offset | `freq_skew` |
| `flight` | string | `A-Z0-9`, 2-8 characters, spaces trimmed | when the PDU carries one | Flight id. HFDL gives 6 characters (dumphfdl cuts longer ones), ACARS up to 8 | `hfnpdu.flight_id`, else `acars.flight` |
| `reg` | string | `A-Z0-9-`, 1-7 characters, the leading dots (ACARS padding) taken off | ACARS whose CRC is good | Registration | `acars.reg` |
| `acars_label` | string | 2 characters: `A-Z0-9_` then `A-Za-z0-9`. DEL after `_` is written `d` (`_d`) | ACARS whose CRC is good | The ACARS label: the kind of message, not its content | `acars.label` |
| `pos_lat`, `pos_lon` | number | degrees WGS-84, 6 decimals | downlink `performance_data` / `frequency_data` with a position in range and not exactly 0,0 | The position the aircraft **reported** | `hfnpdu.pos` |
| `pos_time` | string | `YYYY-MM-DDTHH:MM:SSZ` | with `pos_lat` | When the aircraft was there. The PDU gives only the time of day; the date is the latest that puts it at most 300 s after `rx_time_ms` | `hfnpdu.time` (performance data), `hfnpdu.utc_time` (frequency data) |
| `pos_age_s` | int | −300..86400 | with `pos_lat` | `rx_time_ms`/1000 − `pos_time`. HFDL positions are often minutes old | |
| `pos_source` | string | `performance_data`, `frequency_data` | with `pos_lat` | Equal to `hfnpdu_type` | |
| `rx_time_ms` | int | ms since 1970 UTC | always | Reception, by the phone's clock | `t.sec`, `t.usec` |

### `hfdl_gs`: a ground station heard

| Field | JSON type | Unit / values | Present | Meaning |
|---|---|---|---|---|
| `gs_id` | int | 1-127 | always | |
| `gs_name` | string | as in `hfdl` | when in the system table | |
| `freq_khz` | int | 2000-30000 | always | The frequency it was heard on |
| `heard_via` | string | `squitter`, `uplink` | always | |
| `bit_rate`, `slot` | | as in `hfdl` | when given | |
| `sig_level_db`, `noise_level_db`, `snr_db`, `freq_skew_hz` | number | as in `hfdl` | when finite and in range | The station's signal |
| `utc_sync` | bool | | squitters | Whether the station says it is synchronised to UTC: its own entry of the squitter's status list |
| `active_freqs_khz` | array of int | each 2000-30000 | squitters | The frequencies the station says it is using now |
| `systable_version` | int | 0-4095 | squitters | The system table version the station sends |
| `gs_lat`, `gs_lon` | number | degrees, 6 decimals | when in the system table | The station's **published** location, from dumphfdl's system table (version 52 in the APK). The location is fixed and public. It does not come from the frame |
| `rx_time_ms` | int | ms since 1970 UTC | always | |

`utc_sync`, `active_freqs_khz` and `systable_version` appear in squitter records only.

**In Kismet** (the ADSB phy's extension, [Aircraft: the other links](Aircraft-and-Radiosondes#aircraft-the-other-links)):

- **Aircraft.** With `icao`, the ADSB phy's own device for the address, heard via `HFDL`. Without it, a device of its own from `link_id`, `02:41:L2:L1:L0:A1` (sub-namespace 1 of the datalink namespace, apart from VDL2's non-ICAO addresses), which lasts from one logon to the next: one heard again after `adsb_ext_hfdl_link_expiry` seconds starts afresh. Never looked up in the ICAO database. An address from dumphfdl's cache (`icao_source` `cache`) keys the device but does not teach the registration map; one from the PDU does.
- **Positions.** `pos_lat`/`pos_lon` go into the sub-record `adsb.ext.datalink_position`, the newest by `pos_time`, and never move the device. The phone's position never goes on an aircraft.
- **Ground stations.** An `hfdl_gs` record makes a device `02:51:00:00:GS:A0`, named `HFDL GS <gs_id> <gs_name>`, type `HFDL ground station`, at `gs_lat`/`gs_lon`.
- **Levels.** An uplink's levels are the ground station's: an `uplink` `hfdl` record that had them anyway would be kept, its levels ignored and not counted as dropped fields.
- **Refused** (`rejected_json`): a record over 4096 bytes, not a JSON object, or without one of its required fields, or with one of the wrong type or out of range (`hfdl`: `direction`, `ac_id`, `link_id`, `gs_id`, `freq_khz`, `lpdu_type`, `rx_time_ms`; `hfdl_gs`: `gs_id`, `freq_khz`, `heard_via`, `rx_time_ms`). **Refused** (`rejected_address`): an `icao` that is not 6 lowercase hex digits or is `000000` or `ffffff`, a `link_id` that is not 6 lowercase hex digits, an `ac_id` of 0 or 255 without `icao`. Any optional field out of range or of the wrong type is dropped; a position, a ground station location and the levels go as a unit.

Examples, from the app's adapter on dumphfdl's output for a generated test signal (test identities, aircraft positions near 0N 0E; a ground station's location is the published one of dumphfdl's system table). A squitter (`hfdl_gs`):

```json
{"systable_version":52,"snr_db":14.4,"freq_skew_hz":0,"gs_lat":26.308529,"freq_khz":8885,"utc_sync":true,"slot":"single","active_freqs_khz":[8885],"gs_id":15,"bit_rate":600,"gs_name":"Al Muharraq, Bahrain","heard_via":"squitter","noise_level_db":-36.5,"rx_time_ms":1797240829518,"sig_level_db":-22.1,"gs_lon":50.472318}
```

Performance data of flight TST001, whose ICAO address dumphfdl learnt from the logon it heard (`hfdl`):

```json
{"flight":"TST001","pos_lon":0.399972,"snr_db":28.5,"freq_skew_hz":0,"freq_khz":8885,"slot":"single","pos_age_s":83629,"lpdu_type":"unnumbered_data","link_id":"66c29a","gs_id":15,"bit_rate":1200,"pos_lat":0.249939,"gs_name":"Al Muharraq, Bahrain","pos_source":"performance_data","icao_source":"cache","hfnpdu_type":"performance_data","noise_level_db":-50.7,"rx_time_ms":1797240829787,"icao":"f0f0f1","sig_level_db":-22.1,"ac_id":33,"pos_time":"2026-12-13T10:20:00Z","direction":"downlink"}
```

An ACARS message: its address fields only, never its text (`hfdl`):

```json
{"flight":"TST001","snr_db":28.5,"freq_skew_hz":0,"freq_khz":8885,"slot":"double","lpdu_type":"unnumbered_data","link_id":"66c29a","gs_id":15,"bit_rate":1800,"gs_name":"Al Muharraq, Bahrain","reg":"TEST01","icao_source":"cache","hfnpdu_type":"enveloped_data","noise_level_db":-50.6,"rx_time_ms":1797240829982,"icao":"f0f0f1","sig_level_db":-22.1,"ac_id":33,"acars_label":"Q0","direction":"downlink"}
```

## `satcom` (Iridium), `iridium_sat` and `iridium_activity`: Iridium

- **From:** the Iridium preset; iridium-sniffer (GPL-3.0-or-later) built as a program of its own with the app's patch, whose `--kr-json` output prints only the fields below; `IridiumAdapter.kt` turns its lines into records.
- **Source:** `rtladsb-<serial>:name=<node>-iridium-<serial>`, the channel the dongle's centre, `1625.500000MHz` (the source takes a centre within 1615-1627.5 MHz, but the card has no field for one: its *Custom* frequency moves the dongle to rtl_433). The app sends each record as the decoder prints its line. The records carry no time of their own.

- **`satcom`**: one record per ACARS block an aircraft sent or was sent over Iridium (SBD carrying
  ACARS, reassembled from IDA bursts), whose CRC and parity checked out. The aircraft's
  registration, the flight (only from the aircraft), the label, mode and block id, and the link's
  direction, frequency and level. **Never the message text**, its sequence number or its
  acknowledgement: the decoder's `--kr-json` does not print them, and the adapter builds each
  record from the fields below alone.
- **`iridium_sat`**: a satellite and its spot beam, from ring alerts (IRA, simplex 1626.27 MHz)
  and broadcasts (IBC, duplex), with the satellite's own position when a ring alert gives it. At
  most one record per satellite, beam and source every 10 s, with the count of its frames since
  the last record (`frames`). **Never a ring alert's pages** (the TMSI and MSC of handsets being
  paged): the decoder does not print them.
- **`iridium_activity`**: every 60 s (and when the source is stopped from the phone or loses its
  dongle), the counts and levels of the bursts heard, by direction, and the counts of what was
  decoded. No frequency or time of any one burst and no position; the levels are each
  direction's mean and its strongest burst's (`ul_level_db_max`, `dl_level_db_max`), so in a
  minute with one uplink burst they are that burst's level.
- **Never sent, never kept:** voice (VOC), pager and messaging text (IMS/MSG), SBD payloads other
  than the ACARS fields above, TMSIs and IMSIs, handset positions, the ACARS text and anything
  parsed out of it (positions, waypoints, CPDLC, ADS-C). The decoder's `--kr-json` refuses to run
  with any output that carries those (`--voice`, `--acars-json`, `--parsed`, `--position`,
  `--web`, `--gsmtap`, `--save-bursts`, `--feed`, `--zmq`, `--basestation`, `--diagnostic`,
  `--station`, a libacars build), exit status 2. The adapter drops any line that is not one of the
  decoder's `kr` kinds (logging its length only) and refuses any field outside this contract.
- **Frames outside the band** (1615.964-1626.536 MHz, the band with the satellites' Doppler
  shift): a centre near the band's edge hears beyond it (another L-band transmitter, a spur). The
  app drops them and counts them in its log only: no record, and not in the activity's counts.
- Nothing is sent to any aggregator (airframes.io, acarshub or others): only to the user's own
  Kismet.
- A field is **absent** when it is unknown. Absent never means 0.

### `satcom` with `"link": "iridium"`

| Field | JSON type | Unit / values | Present | Meaning | iridium-sniffer |
|---|---|---|---|---|---|
| `link` | string | `iridium` | always | The datalink: Iridium SBD | (fixed) |
| `registration` | string | 1-7 of `A-Z0-9-`, the first a letter or digit | always | The aircraft's registration as ACARS gives it, its padding dots taken off (`.N12345` is `N12345`) | ACARS address field (7 characters) |
| `direction` | string | `air_to_ground`, `ground_to_air` | always | Iridium uplink (from the aircraft) or downlink (to it) | the SBD header (0x0C uplink, 0x09 downlink) |
| `flight` | string | 2-6 of `A-Z0-9` | `air_to_ground` only, when the aircraft sent one | The flight number, its padding spaces taken off. A field the aircraft left blank, or that is no flight number (lower case, other characters), is left out and the block still goes | ACARS flight field (uplink) |
| `label` | string | 2 printable ASCII characters (`_d` is `_` + DEL) | always | The ACARS label, the kind of message | ACARS label |
| `mode` | string | 1 printable ASCII character | always | The ACARS mode character | ACARS mode |
| `block_id` | string | 1 printable ASCII character | when not a space | The ACARS block id | ACARS block id |
| `more` | bool | | always | true: the block ended with ETB, more blocks follow | ETX/ETB |
| `freq_khz` | int | 1615964-1626536 | always | The frequency of the burst that completed the block | `freq_hz` / 1000 |
| `level_db` | number | dB, 2 decimals, -200..200 | always | The burst's magnitude as the decoder measures it (relative, not dBm) | `mag_db` |

### `iridium_sat`

| Field | JSON type | Unit / values | Present | Meaning | iridium-sniffer |
|---|---|---|---|---|---|
| `sat_id` | int | 0-127 | always | The satellite id the frame names (Iridium's own numbering, not a NORAD id) | IRA/IBC `sat` |
| `beam_id` | int | 1-48 | always | The spot beam | IRA/IBC `beam` |
| `source` | string | `ira`, `ibc` | always | The kind of frame: ring alert or broadcast | |
| `frames` | int | 1 and up | always | Frames of this satellite, beam and source since its last record | (counted by the app) |
| `freq_khz` | int | 1615964-1626536 | always | The last frame's frequency | `freq_hz` / 1000 |
| `level_db` | number | dB, 2 decimals | always | The last frame's magnitude | `mag_db` |
| `lat`, `lon` | number | degrees, 2 decimals | `ira` only, when its position is the satellite's (altitude 500-1500 km) | The satellite's sub-satellite point, from the ring alert's ECEF position | IRA `lat`, `lon` |
| `alt_km` | int | 500-1500 | with `lat`/`lon` | The satellite's altitude | IRA `alt_km` |

`lat`, `lon` and `alt_km` come together or not at all, and never with `source` `ibc`.

### `iridium_activity`

| Field | JSON type | Unit / values | Present | Meaning |
|---|---|---|---|---|
| `interval_s` | int | 1-86400 | always | The seconds the counts cover |
| `center_khz`, `span_khz` | int | 1000000-2000000; 1000-20000 | together, once the decoder has started | The band the counts cover: the dongle's centre and sample rate |
| `bursts_dl` | int | 0 and up | always | Bursts heard with a downlink unique word (from satellites) |
| `bursts_ul` | int | 0 and up | always | Bursts heard with an uplink unique word (from handsets and aircraft) |
| `bursts_other` | int | 0 and up | always | Bursts whose direction was not found |
| `ul_level_db_max`, `ul_level_db_mean` | number | dB | together, exactly when `bursts_ul` > 0 | The uplink bursts' highest and mean magnitude |
| `dl_level_db_max` | number | dB | exactly when `bursts_dl` > 0 | The downlink bursts' highest magnitude |
| `ira`, `ibc`, `acars` | int | 0 and up | always | Ring alerts, broadcasts and ACARS blocks decoded |
| `satellites` | int | 0-128 | always | Distinct satellite ids heard |

**In Kismet:**

- `satcom`: an aircraft in the ADSB phy, heard via `SATCOM`, on its registration's device `02:31:H2:H1:H0:A0` ([The registration key](#the-registration-key)), or on the aircraft's ICAO device once a VDL2, Aero or HFDL record has paired the registration. **No position**, and never the phone's. A field outside the table refuses the record (`rejected_rule`).
- `iridium_sat`: a device per `sat_id` in the `IRIDIUM` phy, `02:53:00:00:SS:A0`, named `Iridium <sat_id>`, type `Satellite`, at the sub-satellite point of its last ring alert.
- `iridium_activity`: a device per receiving source in the `IRIDIUM` phy, `02:52:H2:H1:H0:A0`, named `Iridium activity <source name>`, type `Iridium receiver`, at the receiver's GPS (it describes what the receiver heard). H2 H1 H0 are the low 24 bits of Kismet's own Adler-32 (`adler32_checksum` in Kismet's util.cc, whose sums start at 0 and are never reduced: not zlib's) of the source's UUID as Kismet writes it, 36 upper-case characters with the hyphens. Test vectors: `00000000-0000-0000-0000-000000000001` gives `02:52:EB:06:B5:A0`, `AAAAAAAA-BBBB-CCCC-DDDD-EEEEEEEEEEEE` gives `02:52:AE:09:1C:A0`.

Examples, from the PC build of the decoder on a synthetic bench recording, through the adapter (test identities, satellites near 0N 0E). An aircraft's ACARS block:

```json
{"link":"iridium","registration":"TEST01","direction":"air_to_ground","flight":"TST001","label":"H1","mode":"2","block_id":"1","more":false,"freq_khz":1625865,"level_db":20.65}
```

A satellite from a ring alert:

```json
{"sat_id":120,"beam_id":7,"source":"ira","freq_khz":1626262,"level_db":24.85,"lat":0.39,"lon":-0.29,"alt_km":781,"frames":1}
```

The activity of the whole recording, sent when the source stopped:

```json
{"interval_s":19,"center_khz":1625500,"span_khz":2400,"bursts_dl":185,"bursts_ul":162,"bursts_other":0,"ul_level_db_max":24.77,"ul_level_db_mean":21.27,"dl_level_db_max":27.94,"ira":108,"ibc":54,"acars":11,"satellites":4}
```

`level_db` is the decoder's own burst magnitude: relative, comparable between records of one receiver and gain, not dBm.

## `satcom` (Inmarsat Aero): aircraft via satellite

- **From:** the Inmarsat Aero preset; kr-aero (`android/native/kraero.cpp`), built from JAERO's demodulators and Aero decoder (inmarsat-sniffer's `jaero_dsp`, MIT) and libcorrect's convolutional decoder (BSD-3-Clause); `AeroAdapter.kt` turns its lines into records.
- **Source:** `rtladsb-<serial>:name=<node>-aero-<serial>`, the channel the dongle's centre, `1545.600000MHz` (another centre may be set; every channel of the plan must then lie within the 1.536 MHz the dongle hears). The app sends each record as kr-aero prints its line. The records carry no time of their own.
- **Shared with Iridium:** the same record type, `satcom`, with `"link": "aero"`; the two links use the same names for the fields they share (`link`, `direction`, `registration`, `label`, `mode`, `block_id`, `freq_khz`). A consumer picks the link's rules by `link`.

- **One record per message** kr-aero decodes on a P-channel: a classic Aero P-channel (600 or
  1200 bps) or an Aero-H P-channel (10500 bps). P-channels are the satellite's forward link, so
  every message is **ground to aircraft**. (The R and T channels are the aircraft's return link,
  which this preset does not hear.) It holds:
  - who was addressed: the aircraft's AES ID, which is its ICAO 24-bit address, and the ground
    earth station that sent it;
  - for an ACARS message: the registration, label, block id and mode, and whether it had text;
  - the channel's frequency, bit rate and levels.
- **Never the message text.** kr-aero does not print the text, and the adapter builds each record
  field by field. The record never holds:
  - any user data;
  - anything parsed out of the text (positions, waypoints, CPDLC, ADS-C, ARINC 622 contents);
  - the ACARS message sequence number, flight or acknowledgement.
- **Never voice.** kr-aero refuses to decode C-channels (8400 bps; `--channels HZ:8400` is
  exit 2). The C-channel assignments that set up a call are counted in kr-aero's stats and never
  sent.
- Signal units that are neither an ACARS message nor user data are not sent: log-on, log-on
  confirm, system tables, acknowledgements, fill-in and the like.
- The adapter refuses any field outside this contract and any value outside its range. The record
  is then not sent, and the card and log say why.
- Nothing goes to any aggregator (airframes.io, acarshub, others). Records go only to the user's
  own Kismet.
- A field is **absent** when it is unknown. Absent never means 0.

### Fields

| Field | JSON type | Unit / values | Present | Meaning | kr-aero |
|---|---|---|---|---|---|
| `link` | string | `aero` | always | The datalink: Inmarsat Aero classic (its P-channels) | (fixed) |
| `kind` | string | `acars`, `data` | always | An ACARS message, or user data of another application (no ACARS header) | `kind` |
| `direction` | string | `ground_to_air` | always | The forward link only: the L-band P-channels carry ground-to-aircraft traffic | (fixed) |
| `address` | string | 6 lowercase hex digits, not `000000` | always | The AES ID: the aircraft earth station's address, which **is** the aircraft's ICAO 24-bit address | `aes` |
| `icao` | bool | `true` | always | `address` is an ICAO 24-bit address (as `uat978`'s `icao`) | (fixed) |
| `ges` | int | 0-255 | always | The ground earth station's ID that sent the message | `ges` |
| `registration` | string | 1-7 of `A-Z0-9-` | `acars`, when the message gives one | The aircraft's registration as the ACARS message gives it, with its padding dots taken off (`.TEST01` is `TEST01`) | `reg` |
| `label` | string | 2 printable ASCII characters, but space, `"` and `\`. DEL is written as `d` (`_d` is `_` + DEL) | `acars`, when valid | The ACARS label: the kind of message | `label` |
| `block_id` | string | 1 character, the same set | `acars`, when valid | The ACARS uplink block id | `bi` |
| `mode` | string | 1 character, the same set | `acars`, when valid | The ACARS mode character | `mode` |
| `has_text` | bool | | `acars`: always | true when the message had text after its header. The text itself is never sent | `text` |
| `freq_khz` | int | 1525000-1559000 | always | The channel's frequency in the plan, to the kHz (not the frequency measured: see below) | `freq_hz` / 1000, rounded |
| `bps` | int | `600`, `1200`, `10500` | always | The channel's bit rate: a P-channel of 600 or 1200 bps, or an Aero-H P-channel of 10500 bps | `bps` |
| `snr_db` | number | dB, 1 decimal, -50..100 | when measured | The channel's power over the noise in a bandwidth of its bit rate. kr-aero measures it from its filter bank, every 2 s | `snr_db` |
| `ebno_db` | number | dB, 1 decimal, -50..100 | when the demodulator gives it | Eb/N0 as JAERO's demodulator estimates it. It saturates at 50.0 on a clean signal | `ebno_db` |

- `registration`, `label`, `block_id`, `mode` and `has_text` are **only** in `acars` records.
  A `data` record has none of them.
- `kind` and `direction` take only the values above. New values may come later (`air_to_ground`
  from another link or band); a consumer should treat an unknown value as a record to refuse.
- **`freq_khz` is the plan's frequency.** It is the frequency of the channel kr-aero decoded the
  message on, after it corrected the dongle's error. The record is of a message, not a
  measurement of the satellite's carrier. When the dongle's error is larger than kr-aero's search
  (`--search`, 3 kHz by default), its error can come close to the spacing of two channels. kr-aero
  can then take one channel for its neighbour. The message is still right, but its frequency is
  the neighbour's. On the bench, with the dongle 23.5 kHz off and the default search, kr-aero
  found an error of 1781 Hz and decoded 13 messages. All 13 were named 1545189244 Hz, the channel
  25.3 kHz below the one they were sent on. With `--search 30000` it found -23531 Hz and named all
  83 messages it decoded rightly. A HackRF One without its optional TCXO can be 10-20 ppm off,
  15-30 kHz here, so a bench run with one sets `--search 30000`. On the PC, the
  strong bench file with the HackRF 18 kHz off gave 214 of 215 that way, all on the right
  channel, and 35 named with a neighbour's channel with the default search.

**Reserved names.** A later link that sends an aircraft's reported position in a `satcom` record is to use `report_lat`, `report_lon`, `report_alt_ft`, `report_time_s` and `report_source`. `aero` never sends them: the L-band forward link carries no aircraft reports, and the app never parses message text. A consumer of this contract refuses an `aero` record that has any of them, as it refuses any other field outside the table.

**In Kismet:** `address` is an ICAO address: the ADSB phy's own device for it, the same as on 1090 MHz and UAT, heard via `SATCOM`. **No position**: the aircraft may be thousands of kilometres from the receiver, and the phone's position is never put on it. Its `registration` is shown, and learned as a pair with the address, only when the pair passes Kismet's pairing check. A field outside the table, a value of the wrong type or out of range, or an `acars`-only field in a `data` record refuses the whole record (`rejected_rule`).

Examples, from the PC build of kr-aero on a synthetic bench recording (test identities). An ACARS uplink on the 1200 bps P-channel:

```json
{"link":"aero","kind":"acars","direction":"ground_to_air","address":"f00001","icao":true,"ges":126,"registration":"TEST01","label":"H1","block_id":"A","mode":"2","has_text":true,"freq_khz":1545124,"bps":1200,"snr_db":11.9,"ebno_db":11.0}
```

User data that is not ACARS:

```json
{"link":"aero","kind":"data","direction":"ground_to_air","address":"f00005","icao":true,"ges":126,"freq_khz":1545124,"bps":1200,"snr_db":11.9,"ebno_db":11.0}
```

## The registration key

`acars` and Iridium `satcom` records name an aircraft by its registration only. Until its ICAO address is known, Kismet keys such an aircraft by a MAC made from the registration:

- normalise: the registration without `-`, `.` and spaces (`G-TEST`, `.GTEST` and `GTEST` are one);
- `h` = FNV-1a 32 of its ASCII bytes (offset `0x811C9DC5`, prime `0x01000193`);
- `H` = `(h >> 24) ^ (h & 0xFFFFFF)`, 24 bits;
- the MAC is `02:31:H2:H1:H0:A0`.

Test vectors: `TEST01` gives h `0x2C80845A` and `02:31:80:84:76:A0`; `TEST02` `0x2B8082C7` and `02:31:80:82:EC:A0`; `TEST05` `0x28807E0E` and `02:31:80:7E:26:A0`; `N0TEST` `0x2D682B67` and `02:31:68:2B:4A:A0`; `G-TEST` and `GTEST` `0xBC96094E` and `02:31:96:09:F2:A0`.

The VHF airband contract hashes the registration as the app sends it, and the Iridium one removes `-` first; Kismet removes `-`, `.` and spaces for every link, so that one aircraft's ACARS and Iridium records meet. The app sends registrations without their padding dots, so the two agree on every example ([Where the contracts disagree](Aircraft-and-Radiosondes#where-the-contracts-disagree)).

## See also

- [Aircraft and Radiosondes](Aircraft-and-Radiosondes): what Kismet shows of these records, its settings, REST API and web UI
- [Android App](Android-App): the presets and the dongle's card
- [Remote Capture](Remote-Capture): how a remote source reaches Kismet
- [Development and Testing](Development-and-Testing#the-aircraft-and-radiosonde-tests): the replay tool and the tests
