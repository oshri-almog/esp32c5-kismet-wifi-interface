This page covers what Kismet shows of the two newer RTL-SDR decoders of the [Android app](Android-App): aircraft on UAT 978 MHz, and radiosondes, the instruments weather balloons carry. It says how the app sends them, how Kismet keys their devices, the **Heard via** column, where Kismet places a device, the settings, the REST API and the web UI, and what has been checked and what has not. It is for anyone who runs the app's UAT or radiosonde preset into a Kismet, or works on that Kismet code.

> **Note:** Nothing here has been tried on the air yet. Kismet's side was checked with records replayed into Kismet the way the app sends them, and once with the app on a phone and a dongle receiving test signals over a cable ([What has been checked, and what has not](#what-has-been-checked-and-what-has-not)), not with a real aircraft or sonde.

> **Warning:** Receive only. Nothing on the phone or in Kismet transmits. Aircraft and radiosonde broadcasts say where an aircraft or a balloon is; recording them may be restricted where you are. Only capture where you are authorised to.

## At a glance

| | Aircraft on UAT 978 MHz | Radiosondes |
|---|---|---|
| From the app | its UAT preset, *UAT 978 MHz (aircraft, US only)*: dump978's decoder on the phone | its radiosonde preset, *Radiosondes 400-406 MHz*: rs1729's decoders on the phone |
| Source type in Kismet | `rtladsb`, the type of the app's ADS-B (1090 MHz) preset | `rtl433`, the type of the app's rtl_433 presets |
| Channel the source shows | `978MHz` | the first window's centre, such as `404.850000MHz` |
| JSON record type | `uat978` | `RADIOSONDE` |
| The record's fields | as the app sends them; examples in `tests/sdr/uat978.jsonl` | as the app sends them; examples in `tests/sdr/radiosonde.jsonl` |
| Kismet phy | `ADSB`, Kismet's own, with this project's extension: one device per aircraft, whichever way it was heard | `RADIOSONDE`, which this project adds: one device per sonde |
| Device key | the ICAO address, as on 1090 MHz; other addresses in MAC ranges of their own | a MAC made from the serial |
| Device location | the aircraft's own position, never the phone's (on the Kismet commit this project builds) | the sonde's own position by default; the phone's with `radiosonde_location=receiver` |
| Web UI | a **Heard via** column in the device list and an **Aircraft: heard via** section in the device details; Kismet's own ADS-B tab shows the aircraft too | a **Radiosondes** tab (a map and a table) and a **Radiosonde** section in the device details |
| Counters | `/phy/ADSB/ext/status.json` | `/phy/RADIOSONDE/status.json` |

## What you need

- **The Android app** with its UAT and radiosonde presets, and an RTL-SDR dongle with an antenna for the band: 978 MHz for UAT, which is used in the United States only, or 400-406 MHz for radiosondes ([Android App](Android-App)).
- **A Kismet with this project's extension of the ADSB phy and its RADIOSONDE phy**: one built with the current `add-to-kismet.sh` ([Building Kismet with ESP32-C5 Support](Building-Kismet-with-ESP32-C5-Support)), or the Docker image built from the current files. The published `v0.1.0` images, and a Kismet built with an earlier script, have neither. Such a Kismet ignores both record types: by the app's contracts, the records then reach only the kismetdb's `data` table, and no device is made.
- **Nothing else on the Kismet machine.** The decoders run on the phone; the server needs no librtlsdr, dump978 or radiosonde decoder. `rtladsb` and `rtl433` are source types every Kismet has, also for remote sources.

**An updated Kismet tree.** The script adds two objects to Kismet's `Makefile.in`. In a tree that was configured before, Kismet's Makefile only prints `You should re-run 'configure'` and keeps its old list of objects, so the link of `kismet` then fails, with `kis_adsb_ext` and `kis_radiosonde_phy` undefined. Run `configure` again with the options you used before, or `./config.status Makefile` in the tree, then `make` ([Guide: Updating](Guide-Updating#kismet-and-the-c-helper-native-build)). The script's changes recompile `phy_adsb.cc`, `datasource_rtladsb.cc` and `kismet_server.cc`, compile the two new files and link `kismet` again; the rest of Kismet stays as it is.

## How the app sends them

Each decoded frame is one packet of a remote capture source, with a JSON block, as the app sends its rtl_433 and ADS-B records ([Remote Capture](Remote-Capture)):

| | UAT | Radiosondes |
|---|---|---|
| Source definition | `rtladsb-<serial>:name=<node>-uat-<serial>` | `rtl433-<serial>:name=<node>-sonde-<serial>` |
| UUID | the one Kismet's own rtladsb helper gives the dongle, the same as for its ADS-B source | the one Kismet's own rtl433 helper gives the dongle |
| One record | per UAT downlink frame that passed its Reed-Solomon check; uplink frames (weather, NOTAMs) never reach Kismet | per frame a decoder decoded, about one a second per sonde; not before the sonde's serial is known |
| The packet's GPS block | the phone's fix, when it is less than 10 s old: the receiver's, never the aircraft's | the same: the receiver's, never the sonde's |

A packet takes the time it reached Kismet, not the phone's, unless Kismet keeps a remote source's own times ([Remote Capture](Remote-Capture#start-up-time-latency-and-timestamps)). The records carry no reception time of their own.

## Aircraft: UAT 978 MHz

UAT (Universal Access Transceiver) is the second ADS-B link of the United States, on 978 MHz, used mostly by general aviation below 18,000 ft. Its ground stations also relay other aircraft to UAT receivers: radar targets as TIS-B, and 1090 MHz ADS-B targets as ADS-R.

Kismet keys a device by its phy's name and its MAC address. A phy of its own for UAT would therefore make a second device of an aircraft that is heard on 1090 MHz too. So UAT goes into Kismet's own `ADSB` phy, through an extension that `add-to-kismet.sh` hooks into it. It has a packet chain handler of its own, which runs after the ADSB phy's, and leaves the ADSB phy's handling of 1090 MHz frames as it was.

### One device per aircraft

Each `uat978` record names a 24-bit address and an address qualifier, 0 to 7, which says what kind of address it is:

| Qualifier | Address | Device key | `adsb.ext.address_namespace` | Heard via |
|---|---|---|---|---|
| 0 | the aircraft's ICAO address | the ADSB phy's own MAC for that ICAO address: **the same device as on 1090 MHz** | `icao` | `UAT` |
| 2 | an ICAO address, relayed by a ground station | the same | `icao` | `TIS-B/ADS-R` |
| 1 | self-assigned or anonymous | `02:11:A2:A1:A0:A0` | `uat_other` | `UAT` |
| 3 | a TIS-B track file number | `02:13:A2:A1:A0:Ax`, x the TIS-B site ID (0 when the record has none) | `uat_tisb_trackfile` | `TIS-B` |
| 4 | a surface vehicle | `02:14:A2:A1:A0:A0` | `uat_vehicle` | `UAT` |
| 5 | a fixed beacon | `02:15:A2:A1:A0:A0` | `uat_fixed_beacon` | `UAT` |
| 6 | ADS-R of an address that is not an ICAO one | `02:16:A2:A1:A0:A0` | `uat_adsr_other` | `ADS-R` |
| 7 | reserved | `02:17:A2:A1:A0:A0` | `uat_reserved` | `UAT` |

A2, A1 and A0 are the address's bytes, so the MAC shows it: qualifier 1 with address `a66ef1` is `02:11:A6:6E:F1:A0`. The ICAO address `a66ef1` is `F3:6E:05:02:5A:06`, whether it was heard on 1090 MHz or on UAT.

- **No mix-ups.** The ADSB phy's MAC for an ICAO address always ends in a byte from `00` to `08`, and these MACs end in `A0` to `AF`, so the two kinds never meet. This was checked for all 2^24 addresses.
- **Only ICAO addresses are looked up in Kismet's ICAO database**, which gives the registration, model, operator and aircraft type. Any other address is not, even when the record says it is an ICAO one: the qualifier decides, not the record's `icao` or `address_type` field. Such a device's `adsb.device.icao` is `~` and the 6 digits (`~a66ef1`), as dump1090 writes a non-ICAO address, and its ICAO record is Kismet's unknown one (registration `Unknown`).
- **Names and types.** An aircraft with an ICAO address is named and typed exactly as the ADSB phy names and types it from 1090 MHz, `ADSB a66ef1`, or with a database record its call sign, model and operator, so the name and the type stay the same whichever link was heard last. Any other device is named by its kind and address, `UAT ~a66ef1`, `TIS-B ~123456`, `UAT vehicle ~...`, `UAT beacon ~...` or `ADS-R ~...`, with its call sign after when it has one, and typed by its emitter category (`Airplane`, `Helicopter`, `Glider`, `Balloon`, `Parachute`, `UAV`, `Spacecraft`, `Ground vehicle`, `Obstacle`), or else `Ground vehicle` (qualifier 4), `Beacon` (5) or `Aircraft`.
- **Frequency** 978000 kHz, and no channel, as the 1090 MHz path sets none either. The manufacturer is `ADSB`, as for every aircraft of the ADSB phy. An aircraft heard on both links has both frequencies, 1090000 and 978000 kHz.
- **Kismet's log** says `Detected new ADSB device ICAO a66ef1, heard via UAT N123AB` for an aircraft first heard on UAT, or for any other address `Detected new ADSB device UAT ~a66ef1 (uat_other address), heard via UAT`.

### Heard via

Every aircraft the extension has seen gets an `adsb.ext` record with the links it was heard on, as a bit mask, `adsb.ext.heard_via`, and by name, `adsb.ext.heard_via_names`, such as `1090, UAT`. The device list's **Heard via** column shows the names.

| Bit | Name | Kind of position | Set by |
|---|---|---|---|
| 1 | `1090` | direct | any other 1090 MHz Mode S frame the ADSB phy made something of |
| 2 | `UAT` | direct | a `uat978` record of qualifier 0, 1, 4, 5 or 7 |
| 4 | `TIS-B` | relayed | qualifier 3; a 1090 MHz DF18 frame with control field 2, 3 or 5 |
| 8 | `ADS-R` | relayed | qualifier 6; a DF18 frame with control field 6 |
| 16 | `TIS-B/ADS-R` | relayed | qualifier 2, which does not say which of the two it is; a DF18 frame with control field 4 or 7 |
| 32 to 2048 | `FLARM`, `OGN`, `ADS-L`, `VDL2`, `ACARS`, `HFDL`, `SATCOM` | | reserved for decoders to come; nothing sets them yet |

- **1090 MHz devices are tagged too.** On a Kismet with the extension, an aircraft the ADSB phy makes from a 1090 MHz frame, as the app's ADS-B preset sends them, gets the record with `1090`, whether UAT ever heard it or not.
- **A DF18 frame** comes from a ground station that rebroadcasts another target, or from a device without a transponder: control fields 0 and 1 are the target's own broadcast and count as `1090`.
- **The other fields of `adsb.ext`:** `last_via`, the link of the newest record; `address`, 6 lowercase hex digits; `address_namespace`; `icao`, 1 for an ICAO address; `last_direct_time` and `last_relayed_time`, when the aircraft was last heard directly (1090 MHz, UAT) and when a ground station last relayed it (0 for never); `position_via`, the link of the last position the extension gave the device (empty when there is none, or when the ADSB phy has given a 1090 MHz one since).

### Where an aircraft is

A UAT position is the device's, as the ADSB phy places an aircraft from a 1090 MHz one: on the Kismet commit this project builds (`cfe427074`), the device's location is where the aircraft says it is, with its altitude (the pressure altitude, else the geometric one), ground speed and track. **The phone's GPS never goes on an aircraft**, and a record without a position leaves the location as it was. The record's own position is kept in `adsb.uat.lat` and `adsb.uat.lon` as well.

- **Relayed positions wait for direct ones.** A position a ground station relays (TIS-B or ADS-R, from a UAT record of qualifier 2, 3 or 6) is not used while the aircraft gave a position directly, on 1090 MHz or UAT, less than 10 s before; it is counted in `relayed_held` instead. An aircraft heard directly without a position, one that only answers Mode S interrogations, takes the relayed positions. The ADSB phy's own handling of 1090 MHz frames is unchanged.
- **On Kismet's newer `kismet-2026-10-R1` release**, which this project does not build yet, the ADSB phy itself keeps an aircraft's position in the device's *reported* location and puts the receiver's GPS in its location. The extension does the same there, so that 1090 MHz and UAT agree: there the device location of a UAT aircraft is the phone's position, and the aircraft's own is its reported location. Whether that should change is an open question.

### What Kismet keeps of a UAT record

The device's `adsb.ext` record has a sub-record `adsb.ext.uat` with what its UAT records said, in fields named as the app's records name them: `adsb.uat.lat`, `adsb.uat.alt_baro_ft`, `adsb.uat.gs_kt`, `adsb.uat.callsign`, `adsb.uat.squawk`, and so on, each the last value received. Besides them:

| Field | What it holds |
|---|---|
| `adsb.uat.address_qualifier` | the qualifier, 0 to 7 |
| `adsb.uat.address_type`, `adsb.uat.relay`, `adsb.uat.emitter_category_code` | worked out from the qualifier and the emitter category (`adsb_icao`, `tisb_or_adsr`, `A1` ...), not taken from the record |
| `adsb.uat.have` | a bit for each field any record has given; `have_last`, for the last record's. A field whose bit is clear was never sent, and its 0 is no value |
| `adsb.uat.packets`, `adsb.uat.last_time` | the UAT records taken, and when the last came |

The ADSB phy's own `adsb.device` record gets the address (`adsb.device.icao`), the ICAO database record and the call sign, as a 1090 MHz frame would set them. The ADS-B tab of Kismet's web UI reads that record, so it lists UAT aircraft with the others.

**What Kismet refuses.** A record over 4096 bytes, one that is not a JSON object, and one without a valid `address` (6 hex digits) and `address_qualifier` (0 to 7) is not taken. A field of the wrong JSON type, out of its range, or a call sign longer than 8 characters or of anything but `A-Z`, `0-9` and space is dropped, and the rest of the record is used. A `freq_khz` other than 978000 is ignored, and 978000 used. Fields Kismet does not know are ignored. The counters say how many of each: [REST API](#rest-api).

### A fix to the ADSB phy's JSON records

`add-to-kismet.sh` also fixes a bug of Kismet's own, in how the ADSB phy reads an `RTLadsb` or `adsb` JSON record that names its aircraft in an `icao` field, as Kismet's own Python rtladsb helper sends them. Kismet refused an address given as a string, the form that helper sends, so none of its records made a device; and one given as a number made a device, then threw a JSON `type_error.302`, leaving an aircraft without its address. Both forms are taken now, a number from 0 to 0xFFFFFF or 1 to 6 hex digits. Where that code of Kismet's has changed, the script leaves it alone and prints `phy_adsb.cc: json_to_rtl's ICAO address code has changed, its fix not applied`. The app's own ADS-B records, `{"adsb": "*<hex>;"}`, never went that way and are not affected. The fix has not been sent to Kismet's authors yet.

## Radiosondes

A radiosonde hangs under a weather balloon and sends its position, the temperature, humidity and pressure, at about 400-406 MHz, for an hour or two until the balloon bursts. National weather services launch them, most twice a day at fixed times. The app's decoders tell the RS41, DFM, M10, M20, iMet-4, iMet-54 and MTS-01 apart.

The `RADIOSONDE` phy takes the JSON records of that type, exactly, from any source; Kismet's RFSENSOR phy, which takes rtl_433's `RTL433` records from the same source type, and its METER phy (`RTLamr` and `RTL433`) take only their own types and leave these alone, and the RADIOSONDE phy ignores every other type, `radiosonde` in lower case too. It is registered after the ITSG5 phy, so no phy of Kismet's own changes its ID: Kismet logs `Registered PHY handler 'RADIOSONDE' as ID 12` at the commit this project builds.

### One device per sonde

A sonde's device is keyed by its serial: its MAC is `52` and then 5 bytes of a hash (FNV-1a, 64 bits) of the serial. It is the same whatever decoder, dongle, phone or Kismet run heard the sonde: `S1234567` is always `52:7C:8F:48:4E:2C`.

- **Names.** The device's name is the serial, its type `Radiosonde`, and its manufacturer the sonde's type as the decoder named it (`RS41`, `DFM`, `M10`, `M20`, `IMET4`, `IMET54`, `MTS01`), or `Radiosonde` for any other. An iMet-1-RS comes from the app as an `IMET4`, and Kismet cannot tell the two apart.
- **iMet-4s** send no serial. The app names each one by its frequency and the time it was switched on, such as `IMET4-402.0-20261123T111820Z`, and the name can come out a little different for the same sonde, as when the app's process starts again during the flight. Kismet keeps such names together: a name whose switch-on time is within 3 s of one it knows, on a frequency within 100 kHz, goes to the first name's device. It remembers the last 64 such sondes, and forgets them when Kismet stops. A name of the frequency alone, such as `IMET4-401994`, which the app sends for a frame without a time, stands for "an iMet-4 near that frequency": its device is the 100 kHz step's, `IMET4-402.0`.
- **The frequency** is the record's `freq_hz` to the nearest 10 kHz, as the device's frequency and channel: `405.300MHz`.
- **Kismet's log** says `Detected new radiosonde S1234567 (RS41)`.

### Where a sonde is: radiosonde_location

| | `radiosonde_location=target` (the default) | `radiosonde_location=receiver` |
|---|---|---|
| The device's location | where the sonde says it is, from each record with a position, with its altitude, speed and heading. Never the phone's: a sonde with no fix yet, such as an encrypted RS41-SGM, has no location | where the phone was when it heard the sonde, from each record with the phone's GPS, as the ITSG5 phy places a V2X station |
| The sonde's position | in `radiosonde.device.reported_lat`, `reported_lon`, `reported_alt`, the track and the highest altitude | the same |
| The phone's position | in `radiosonde.device.receiver_lat`, `receiver_lon`, `receiver_alt` | the same |

**Why target is the default.** Which of the two a sonde's device should be has not been decided yet. A sonde is miles from the receiver within minutes, and up to about 35 km high, so its own position is what a map of sondes wants, as a map of aircraft does; a map of where things were heard from wants the receiver's. The default may change. Either way, both positions are in the device's record. On Kismet's `kismet-2026-10-R1` release the sonde's position also goes into the device's reported location, in both modes.

### The radiosonde.device record

| Field | What it holds |
|---|---|
| `radiosonde.device.serial`, `serial_key`, `serial_derived` | the last serial as sent; the one the device is keyed by (another for a merged iMet-4 name); 1 for a name the app made (iMet-4) |
| `radiosonde.device.type`, `subtype`, `decoder` | the family (`RS41` ...), the model (`RS41-SGP` ...) and the app's decoder (`rs41mod` ...) |
| `radiosonde.device.freq_hz`, `snr_db`, `tx_freq_khz` | the frequency the app measured, in Hz; its signal-to-noise ratio; the frequency the sonde is set to send on, when it says |
| `radiosonde.device.frame`, `frames` | the last frame number, as the decoder numbers frames (for an iMet-54, the time of day); how many records were taken |
| `radiosonde.device.datetime`, `datetime_ref` | the sonde's own time, as text, and its time scale, `GPS` or `UTC` |
| `radiosonde.device.reported_lat`, `reported_lon`, `reported_alt`, `reported_time`, `position_ref` | where the sonde says it is, when it said it (0 for never), and whether its altitude is above the ellipsoid (`GPS`) or sea level (`MSL`) |
| `radiosonde.device.vel_h`, `vel_v`, `heading` | horizontal and vertical speed, m/s, and heading, degrees |
| `radiosonde.device.temp`, `humidity`, `pressure`, `weather_time` | °C, % and hPa, and when the last of them came |
| `radiosonde.device.sats`, `batt`, `encrypted` | GPS satellites, battery in V, and 1 for an encrypted RS41-SGM |
| `radiosonde.device.burst_timer`, `burst_timer_time` | the burst timer, s, and when it was read |
| `radiosonde.device.max_alt`, `max_alt_time` | the highest altitude it reported, and when |
| `radiosonde.device.receiver_lat`, `receiver_lon`, `receiver_alt`, `receiver_time` | where the phone was, from the packets' GPS (0 for no GPS yet) |
| `radiosonde.device.track` | up to 60 points of `radiosonde.track.time`, `lat`, `lon` and `alt`, at least `radiosonde_track_interval` seconds apart (10 by default), the oldest dropped |
| `radiosonde.device.have`, `have_last` | a bit for each field any record has given, and the last record's: a field whose bit is clear was never sent |

**What Kismet refuses.** A record over 4096 bytes or not a JSON object, one without a serial of 1 to 48 printable characters and no space, and one without a type of 1 to 16 of `A-Z`, `a-z`, `0-9`, `_` and `-` is not taken. A field of the wrong JSON type or out of its range is dropped and the rest used: `freq_hz` must lie in 393-413 MHz, the latitude and longitude come together (0, 0 is no fix), and `alt_m` must lie within -10,000 km to +10,000 km (-1e7 to 1e7 m). Each value is taken only from a record no older than the one it came from, as Kismet's packet threads can finish records out of order.

### The interim RFSENSOR form

The app can also send each frame as an rtl_433 record, `RTL433`, which Kismet's RFSENSOR phy shows as a sensor named such as `RS41-S1234567`, at the receiver's position (the card's *Also as rtl_433 sensors (RFSENSOR)*, off by default). With the RADIOSONDE phy, turn it off: else each sonde is two devices, the radiosonde and the sensor. The RADIOSONDE phy changes nothing of RFSENSOR's devices.

## The web UI

- **Heard via.** A column of the device list, the links each aircraft was heard on (`1090, UAT`); empty for any other device. It is not among the columns Kismet shows by default, even in a browser that has not saved its own choice: add it in the device list's column settings.
- **Aircraft: heard via** in an aircraft's device details: the links, the last link, the address and what kind it is (`ICAO`, `self-assigned or anonymous (UAT qualifier 1)`, `TIS-B track file (UAT qualifier 3), site 3` ...), where the position came from, when it was last heard directly and last relayed, and a group of what its UAT records said, each row only when a record gave it.
- **Kismet's own ADS-B tab** lists the UAT aircraft with the 1090 MHz ones.
- **The Radiosondes tab**: a map of the sondes' reported positions, each with its track, beside a table of the sondes heard in the last 3 hours by Kismet's clock (serial, type, model, MHz, last heard, altitude, highest altitude, vertical speed, temperature, humidity, pressure, battery, satellites, frames). The line above the table says how many there are, how many with a position, and where Kismet places them (`radiosonde_location`). A click on a row centres its sonde on the map and opens its device details. The tab asks Kismet for the sondes every 2 s, only while it is shown.
- **Radiosonde** in a sonde's device details: the fields above that its records gave, with units, the reported and the receiver's position with a link to OpenStreetMap, an RS41's burst timer as the time left, and where Kismet places the device. A sonde's device has a cloud icon in the device list, and its serial can be searched for.

> **Note:** The map's tiles come from the OpenStreetMap servers: your browser connects to them, and the area it asks for says where the sondes, and so the receiver, are. The tab asks before it loads them, as the V2X tab does, and offers *Don't warn me again*. Kismet ships the map library (Leaflet) itself.

## REST API

No new device endpoints: the aircraft are in the ADSB phy's view, the sondes in the RADIOSONDE phy's (change the address and the login to yours):

```bash
curl -s -u admin:PASSWORD http://192.168.1.50:2501/devices/views/phy-ADSB/devices.json
curl -s -u admin:PASSWORD http://192.168.1.50:2501/devices/views/phy-RADIOSONDE/devices.json
```

Two counters endpoints, for any logged-in user:

| Endpoint | Fields |
|---|---|
| `/phy/ADSB/ext/status.json` | `adsb.ext.status.records` (records of the extension's types, `uat978`, whatever became of them), `records_uat978`, `rejected_json`, `rejected_address`, `rejected_capped`, `fields_dropped`, `relayed_held`, `tagged_1090` (1090 MHz packets tagged), `positions_1090` (1090 MHz packets the ADSB phy decoded a position from), `max_devices` |
| `/phy/RADIOSONDE/status.json` | `radiosonde.status.records`, `rejected_json`, `rejected_serial`, `rejected_type`, `rejected_capped`, `fields_dropped`, `imet4_merged` (iMet-4 records that went to another name's device), `max_devices`, `track_interval`, `location` (`target` or `receiver`) |

## Settings

Four settings in `kismet_site.conf` concern these devices: `adsb_ext_max_devices`, `radiosonde_location`, `radiosonde_max_devices` and `radiosonde_track_interval`. [Kismet Configuration](Kismet-Configuration#aircraft-and-radiosondes) has them, with the lines Kismet logs at start.

## What has been checked, and what has not

Checked, on 2026-11-24, and again on 2026-11-28 with the same counts after the ITS-G5 changes of those days were merged, in Docker containers on a Windows 11 PC:

- **Replays into a real Kismet.** `tests/sdr_e2e.sh` starts a Kismet built from the project's Kismet commit (`cfe427074`) with these changes, connects to it as a remote `rtladsb` or `rtl433` source the way the app does, replays records from `tests/sdr/`, and checks what Kismet made of them through its REST API: 466 checks, all passed (the last run is in [Development and Testing](Development-and-Testing#the-aircraft-and-radiosonde-tests)). Among them:
  - an aircraft heard on 1090 MHz (a DF17 frame with a valid CRC, as the app's ADS-B preset sends it) and on UAT, with the same ICAO address, is one device, on 1090000 and 978000 kHz, heard via `1090, UAT`, with its ICAO database record, at the aircraft's position and not the phone's; in either order;
  - a non-ICAO UAT address of the same digits is a device of its own, with no database record;
  - relayed positions held while direct ones come, and taken from an aircraft heard directly without one;
  - one device per sonde serial, with its fields, for each of the seven types; iMet-4 names merged and kept apart as above; a track of 60 points; both `radiosonde_location` modes; the same MAC after a restart of Kismet and from another decoder;
  - RFSENSOR's devices the same as on a Kismet without these changes; unknown record types ignored; records out of range or malformed, refused or with the field dropped, as documented, and Kismet still running; the device caps (`adsb_ext_max_devices=20`, `radiosonde_max_devices=100` against 2,000 sondes, Kismet under 1 GiB of memory);
  - records that arrive out of order (an older record after a newer one, with `override_remote_timestamp=false`) change nothing newer, for aircraft and sondes;
  - with the default `radiosonde_track_interval` of 10 s, records at T, T+5, T+12 and T+25 s give 4 frames and track points at T, T+12 and T+25 only;
  - the ADSB phy's 1090 MHz devices the same as without the extension, and the JSON `icao` fix.
- **The record parsers** on their own, `tests/c/run_adsb_ext.sh` (790 checks) and `tests/c/run_radiosonde.sh` (4084 checks), with 10,000 records changed at random each, under the address and undefined-behaviour sanitizers: all passed.
- **Kismet's `kismet-2026-10-R1` release.** The parts of `add-to-kismet.sh` for these phys apply to it too, and the replays of the groups that need no options of their own passed: 364 checks, 3 skipped (those that read the Kismet log or compare with a Kismet without these changes). On a fresh R1 tree the script as it is stops earlier, at the ITS-G5 phy's `Makefile.in` line, which R1 changed; with the project's prepared move to R1, which is not in the repository yet, it applies there, twice without a change the second time.
- **Nothing else changed.** `tests/kismet_e2e.sh`, `tests/remote_e2e.sh`, the Docker smoke test, `tests/c/run.sh` and `tests/c/run_its.sh` gave the counts they gave before.
- **The web UI** in headless Microsoft Edge, with every request for the map's tiles blocked: the **Heard via** column, the aircraft details and the ADS-B tab with the UAT aircraft in it; the Radiosondes tab, its table, its map after **Show the map** (a marker and a track) and the sonde details, in the dark and the light theme; and names with HTML characters in them, shown as text. The aircraft details' *Address type* row was added after that run, and has been checked only in the module's code.
- **The app into this Kismet, over a cable**, on 2026-11-27. A HackRF played UAT and radiosonde test signals over a cable, through 60 dB of attenuators, into an RTL-SDR dongle on a phone running the app, which sent its records to a Kismet built from these files ([Guide: Cabled RF Test](Guide-Cabled-RF-Test)). Nothing was sent over the air. UAT: the test file's 120 records reached Kismet, none refused, as 4 ADSB devices, `UAT ~d7e571 TEST01` to `UAT ~d7e574`, heard via `UAT`, with the address namespace `uat_other`; the fourth on the ground, heading 66. Radiosondes: 458 records, none refused, as 7 RADIOSONDE devices, one of each type: RS41 `N3920808`, `M20-911-2-00269`, `IMET4-404.6-20261127T053613Z`, `DFM-637797`, `IMET5-55064062`, `M10-803-2-10732` (no fix) and `MTS01-10010365` (11 frames, as many as the app's detector gave of it).

Not checked:

- **The app itself into this Kismet, beyond the cabled run.** The tests use `tools/sdr_replay.py`, which frames records as the app does, not the app on a phone. No real UAT frame or radiosonde has been received by the app yet, and one aircraft heard by the app on both 1090 MHz and UAT, made one device, has been checked only in the replays.
- **The kismetdb.** The tests run Kismet with logging off: what these devices and records leave in a kismetdb has not been looked at.
- **The Docker image from `docker/Dockerfile`.** The images tested were built from the same files by a Dockerfile of the tests' own, on an earlier build of the project's Kismet layer, to save the hour a whole build takes. Only the stand-in step of `docker/Dockerfile` was tried; its first whole build is CI's.
- **CI** runs none of the new tests.
- **The web UI on `kismet-2026-10-R1`**, with the map's tiles loaded, and with many aircraft or sondes. In the headless run, a click on a row of Kismet's own ADS-B tab put a Tabulator error in the browser's console; it has not been looked into.
- **Long runs.** The device caps bound the memory; nothing has run for hours.

## Limits

- **Where an aircraft is on `kismet-2026-10-R1`**: the phone's position, as that release's ADSB phy does for 1090 MHz ([Where an aircraft is](#where-an-aircraft-is)).
- **`radiosonde_location` defaults to target** until its default is decided ([Why target is the default](#where-a-sonde-is-radiosonde_location)).
- **iMet-4 names are merged in memory only**: after a Kismet restart, a sonde whose name changed during the flight can get a second device.
- **Call signs.** The 1090 MHz path keeps a call sign's trailing spaces (`N123AB  `), UAT's is trimmed, so the name of an aircraft with a database record can change by its spaces from one link to the other.
- **The manufacturer** of a sonde's device is the decoder's name for its type, not the maker's name.
- **The caps count roughly.** `adsb_ext_max_devices` and `radiosonde_max_devices` are compared with the phy's device count, read while records are handled, so a few more devices than the cap can get in.
- **The ICAO database's cache** keeps every address ever looked up. The extension looks up only the ICAO addresses of the devices its cap lets in; a flood on 1090 MHz is Kismet's own matter.
- **Decoders to come.** FLARM, OGN, ADS-L, VDL2, ACARS, HFDL and satellite datalinks have bits and address ranges kept for them, but nothing sends them yet.

## See also

- [Android App](Android-App): the presets and the dongle's card
- `tests/sdr/uat978.jsonl` and `tests/sdr/radiosonde.jsonl`: example records of every field the app sends
- [Kismet Configuration](Kismet-Configuration#aircraft-and-radiosondes): the four settings
- [Development and Testing](Development-and-Testing#the-aircraft-and-radiosonde-tests): the replay tool and the tests
- [Remote Capture](Remote-Capture): how a remote source reaches Kismet
- [ITS-G5 Capture](ITS-G5-Capture): the other phy this project adds, which places its devices at the receiver
