This page covers what Kismet shows of the newer RTL-SDR decoders of the [Android app](Android-App): aircraft on UAT 978 MHz and on the other aircraft links (VDL2, VHF ACARS, HFDL, the FLARM band, Inmarsat Aero and Iridium), Iridium satellites, and radiosondes, the instruments weather balloons carry. It says how the app sends them, how Kismet keys their devices, the **Heard via** column, where Kismet places a device, the settings, the REST API and the web UI, and what has been checked and what has not. It also says what the app sends of each of the other links and what was checked of its decoders. It is for anyone who runs the app's aircraft or radiosonde presets into a Kismet, or works on that Kismet code.

> **Note:** Nothing here has been tried on the air yet. Kismet's side was checked with records replayed into Kismet the way the app sends them, and with the app on a phone and a dongle receiving test signals over a cable: UAT and radiosondes on 2026-11-27, every preset on 2026-12-14, and every preset again on the release build on 2026-12-15 ([What has been checked, and what has not](#what-has-been-checked-and-what-has-not)). Not with a real aircraft, satellite or sonde.

> **Warning:** Receive only. Nothing on the phone or in Kismet transmits. Aircraft and radiosonde broadcasts say where an aircraft or a balloon is; recording them may be restricted where you are. Only capture where you are authorised to.

<p>
  <img src="https://raw.githubusercontent.com/oshri-almog/esp32c5-kismet-wifi-interface/main/docs/images/kismet-devices.png" width="80%" alt="Kismet's device list with aircraft (ADSB), Iridium satellites and an Iridium receiver, V2X vehicles and Drone / UAV devices, and the ADSB Live, V2X, Radiosondes and Iridium tabs this project adds">
</p>

<p>
  <img src="https://raw.githubusercontent.com/oshri-almog/esp32c5-kismet-wifi-interface/main/docs/images/kismet-aircraft.png" width="31%" alt="An aircraft's Aircraft: heard via details: Heard via VDL2, SATCOM, with the VDL2 and SATCOM link fields">
  <img src="https://raw.githubusercontent.com/oshri-almog/esp32c5-kismet-wifi-interface/main/docs/images/kismet-drone-remoteid.png" width="31%" alt="A Drone / UAV device's Remote ID details: serial, F3411-22 protocol, position and altitude">
  <img src="https://raw.githubusercontent.com/oshri-almog/esp32c5-kismet-wifi-interface/main/docs/images/kismet-iridium.png" width="31%" alt="The Iridium tab: a table of satellites heard with their positions, and a table of each receiver's Iridium activity">
</p>

*The web UI of a Kismet built with this project's phys, showing test signals (test identities, positions near 0N 0E) played over a cable. Top: the device list. Below: one aircraft heard over VDL2 and Inmarsat Aero as a single device; a drone's decoded Remote ID; and the Iridium tab's satellite and activity tables. The GPS shown to Kismet was 0N 0E for these pictures.*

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
| Device location | the aircraft's own position, never the phone's: on `kismet-2026-10-R1` the reported location, with the location left empty (the ADSB phy's own 1090 MHz aircraft excepted, [Where an aircraft is](#where-an-aircraft-is)) | the sonde's own position by default; the phone's with `radiosonde_location=receiver` |
| Web UI | a **Heard via** column in the device list and an **Aircraft: heard via** section in the device details; Kismet's own ADS-B tab shows the aircraft too | a **Radiosondes** tab (a map and a table) and a **Radiosonde** section in the device details |
| Counters | `/phy/ADSB/ext/status.json` | `/phy/RADIOSONDE/status.json` |

The other aircraft links (VDL2, VHF ACARS, HFDL, ADS-L, OGN, FLARM, Inmarsat Aero and Iridium) go into the same `ADSB` devices, and Iridium satellites into an `IRIDIUM` phy: [Aircraft: the other links](#aircraft-the-other-links).

## What you need

- **The Android app** with its aircraft and radiosonde presets, and an RTL-SDR dongle with an antenna for the band ([Hardware](Hardware#rtl-sdr-dongles-for-the-android-app) lists them): 978 MHz for UAT, which is used in the United States only, or 400-406 MHz for radiosondes ([Android App](Android-App)). The presets of the other links (VDL2, VHF ACARS, the FLARM band, HFDL, Iridium, Inmarsat Aero) are in the app from `v0.3.0` (`kismet-remote-0.3.0.apk`); the `v0.2.0` app has only UAT and the radiosondes. For HFDL, an RTL-SDR Blog V4 or V4 Lite, or a Blog V3, which the app samples by direct sampling on its Q branch; a generic R820T dongle hears nothing on HF ([Android App](Android-App#hfdl)).
- **A Kismet with this project's extension of the ADSB phy and its RADIOSONDE and IRIDIUM phys**: one built with the current `add-to-kismet.sh` ([Building Kismet with ESP32-C5 Support](Building-Kismet-with-ESP32-C5-Support)), or the project's Docker image from `v0.3.0` on (`ghcr.io/oshri-almog/esp32c5-kismet:0.3.0`, `latest` or `demo`). The published `v0.1.0` images have none of them; the `v0.2.0` images have the UAT and radiosonde parts, but not the other aircraft links or the IRIDIUM phy; a Kismet built with an earlier script lacks what that script did not add. Such a Kismet ignores the record types it lacks: by the app's contracts, the records then reach only the kismetdb's `data` table, and no device is made.
- **Nothing else on the Kismet machine.** The decoders run on the phone; the server needs no librtlsdr, dump978 or radiosonde decoder. `rtladsb` and `rtl433` are source types every Kismet has, also for remote sources.

**An updated Kismet tree.** The script adds the objects of the ADS-B extension and the RADIOSONDE and IRIDIUM phys (and the ITSG5 phy's two) to Kismet's `Makefile.in`. In a tree that was configured before, Kismet's Makefile only prints `You should re-run 'configure'` and keeps its old list of objects, so the link of `kismet` then fails, with `kis_adsb_ext`, `kis_radiosonde_phy` or `kis_iridium_phy` undefined. Run `configure` again with the options you used before, or `./config.status Makefile` in the tree, then `make` ([Guide: Updating](Guide-Updating#kismet-and-the-c-helper-native-build)). The script's changes recompile `phy_adsb.cc`, `datasource_rtladsb.cc` and `kismet_server.cc`, compile the three new files and link `kismet` again; the rest of Kismet stays as it is.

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
| 32 | `FLARM` | none (identity only) | a `flarm` record |
| 64 | `OGN` | direct | an `ogn` record |
| 128 | `ADS-L` | direct | an `adsl` record |
| 256 | `VDL2` | datalink | a `vdl2` record |
| 512 | `ACARS` | datalink | an `acars` record |
| 1024 | `HFDL` | datalink | an `hfdl` record |
| 2048 | `SATCOM` | datalink | a `satcom` record, Inmarsat Aero or Iridium |

- **1090 MHz devices are tagged too.** On a Kismet with the extension, an aircraft the ADSB phy makes from a 1090 MHz frame, as the app's ADS-B preset sends them, gets the record with `1090`, whether UAT ever heard it or not.
- **A DF18 frame** comes from a ground station that rebroadcasts another target, or from a device without a transponder: control fields 0 and 1 are the target's own broadcast and count as `1090`.
- **The other fields of `adsb.ext`:** `last_via`, the link of the newest record; `address`, 6 lowercase hex digits; `address_namespace`; `icao`, 1 for an ICAO address; `last_direct_time` and `last_relayed_time`, when the aircraft was last heard directly (1090 MHz, UAT) and when a ground station last relayed it (0 for never); `position_via`, the link of the last position the extension gave the device (empty when there is none, or when the ADSB phy has given a 1090 MHz one since).

### Where an aircraft is

A UAT position goes where the ADSB phy puts a 1090 MHz one. On the release this project builds (`kismet-2026-10-R1`), that is the device's *reported* location: where the aircraft says it is, with its altitude (the pressure altitude, else the geometric one), ground speed and track. **The phone's GPS never goes on a UAT aircraft**: the extension leaves the device's location empty. R1's ADSB phy differs for the 1090 MHz aircraft it makes itself: it puts the receiver's GPS in their location, and the extension cannot change the base's phy. So an aircraft heard on 1090 MHz has the phone's position as its location on R1 (its own position is still the reported location), and one heard only on UAT or the other links has none. A record without a position leaves the reported location as it was. The record's own position is kept in `adsb.uat.lat` and `adsb.uat.lon` as well.

- **Relayed positions wait for direct ones.** A position a ground station relays (TIS-B or ADS-R, from a UAT record of qualifier 2, 3 or 6) is not used while the aircraft gave a position directly, on 1090 MHz or UAT, less than 10 s before; it is counted in `relayed_held` instead. An aircraft heard directly without a position, one that only answers Mode S interrogations, takes the relayed positions. The ADSB phy's own handling of 1090 MHz frames is unchanged.
- **On the earlier commit this project built, `cfe427074`**, Kismet had no reported location: the ADSB phy put the aircraft's position in the device's location and the phone's GPS never went on an aircraft, and the extension did the same. The extension still builds that way on such a Kismet (it checks for `UCD_UPDATE_REPORTED_LOCATION`). Up to v0.3.0's release candidates, the extension followed R1's ADSB phy on R1 and put the phone's position in a UAT aircraft's location; it no longer does.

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

## Aircraft: the other links

The app's other aircraft presets send their records into the same `ADSB` phy, through the same extension: VDL2 and VHF ACARS (*Airband*), HFDL (HF), the FLARM band (ADS-L, OGN and FLARM, 868 MHz), Inmarsat Aero (L-band) and Iridium ACARS. An aircraft has one device whichever links heard it. Iridium satellites and a receiver's Iridium activity are not aircraft: they go into a phy of their own, `IRIDIUM`.

Each preset is a remote source of type `rtladsb`, like the ADS-B and UAT ones: `rtladsb-<serial>:name=<node>-vdl2-<serial>`, `-acars-`, `-hfdl-`, `-flarm-`, `-aero-` or `-iridium-`. Each JSON record type has a contract, which says which fields it may have and what to do with any other field. The contracts are the app's, and their examples are `tests/sdr/airband.jsonl`, `hfdl.jsonl`, `flarm.jsonl`, `aero.jsonl` and `iridium.jsonl`.

| JSON type | Link | Heard via | Device key |
|---|---|---|---|
| `vdl2` | VDL Mode 2, 136 MHz: an AVLC frame with an aircraft at one end | `VDL2` (256) | its ICAO address when `icao` is true, else `02:41:A2:A1:A0:A0` |
| `acars` | VHF ACARS, 129-137 MHz: one block | `ACARS` (512) | its registration: the aircraft's ICAO device through the learned map, else a registration device |
| `hfdl` | HFDL, 2.9-22 MHz: one PDU with an aircraft at one end | `HFDL` (1024) | its ICAO address when the record has one, else its link id (6 hex digits): `02:41:L2:L1:L0:A1` |
| `hfdl_gs` | HFDL: a ground station's squitter or uplink | | `02:51:00:00:GS:A0`, a ground station's device, not an aircraft |
| `adsl` | ADS-L, 868 MHz | `ADS-L` (128) | ICAO address, or `02:23:A2:A1:A0:Ax` by its address type |
| `ogn` | OGN tracker, 868 MHz | `OGN` (64) | ICAO address, FLARM ID `02:21:...:A0`, OGN ID `02:22:...:A0`, random `02:22:...:A1` |
| `flarm` | FLARM, 868 MHz: the identity only | `FLARM` (32) | ICAO address, FLARM ID `02:21:...:A0`, random `02:21:...:A1`, anonymous `02:21:...:A3` |
| `satcom` | Inmarsat Aero (`link` `aero`) or Iridium ACARS (`iridium`) | `SATCOM` (2048) | Aero: its AES ID, which is the ICAO address. Iridium: its registration, as for `acars` |
| `iridium_sat` | an Iridium satellite's ring alert or broadcast frame | | `IRIDIUM` phy, `02:53:00:00:SS:A0` |
| `iridium_activity` | a receiver's Iridium burst counts each interval | | `IRIDIUM` phy, `02:52:` and the low 24 bits of Kismet's Adler-32 of the source's UUID, `:A0` |

### Keys: ICAO addresses and everything else

- **An ICAO address** (VDL2 with `icao` true, HFDL's `icao`, an Aero AES ID, a FLARM-band address of type `icao`) is the ADSB phy's own MAC for it: **the same device as on 1090 MHz and UAT**. It is looked up in Kismet's ICAO database.
- **Anything else is never looked up in the ICAO database**: a VDL2 address that is not an ICAO one, an HFDL link id, a FLARM ID, an OGN ID, a random, anonymous, reserved, FANET or manufacturer address, a registration. Each has a MAC range of its own, `02:NS:...:Ax`, which never meets an ICAO address's MAC (that ends in `00` to `08`). Its device is named by the link and the address (`VDL2 ~123456`, `HFDL ~0f0a01`, `FLARM ~ee0002`, `OGN ~0e0001`, `ADS-L ~5a5a01`, `FANET ~...`), with its call sign after when it has one.
- **A FLARM ID is one address** whether FLARM or OGN names it (both `02:21:...:A0`), as is an OGN ID (`02:22:...:A0`). **A random or anonymous address is a device of its own**, never linked to any other or to an identity.
- **The ADS-L sub-namespaces** (the last byte's low digit): 1 random, 8 FANET, 9 any manufacturer address, 10-13 reserved (address mapping table entries 1-4). Each manufacturer's addresses share sub 9, because ADS-L gives the manufacturer's table entry (9-15) and the record does not say which manufacturer.
- **A registration** (ACARS and Iridium records) is keyed by its letters and digits without `-`, `.` or spaces: FNV-1a 32 of that key, folded to 24 bits (`(h >> 24) ^ (h & 0xFFFFFF)`), in namespace `02:31:...:A0`. TEST01 is `02:31:80:84:76:A0`. Such a device is named by its registration and typed `Aircraft`, until the map below knows its ICAO address.

### Registrations: the learned map

ACARS and Iridium records name an aircraft by its registration only. A VDL2 frame names both: its AVLC address, which is the aircraft's ICAO address, and the registration of the ACARS message inside it. An Inmarsat Aero message names both too (AES ID and registration), as does an HFDL PDU whose ICAO address comes from the PDU itself (`icao_source` `pdu`; one from the decoder's cache does not teach). The extension learns these pairs at run time, and puts later ACARS and Iridium records of that registration on the aircraft's ICAO device.

- **Bounded and in memory only.** At most `adsb_ext_reg_map_max` pairs (4096); when it is full, the pair confirmed least recently goes. Each pair is forgotten `adsb_ext_reg_map_expiry` seconds (6 hours) after it was last confirmed. A registration heard with another address takes the newer one (`reg_changed`). The map is never written anywhere: a pair comes from a radio message anyone can send. `adsb_ext_reg_map_max=0` turns it off; ACARS and Iridium then stay on registration devices.
- **The pairing check.** A pair is shown and learned only when it is plausible. An N-number must be its own address: the FAA gives the addresses a00001-adf7c7 to the N-numbers in order, and the extension works the address out from the N-number. An address in that block must have its own N-number. When Kismet's ICAO database lists the address, its registration must be the one sent. When the database lists the registration (outside the US block) under other addresses only, the pair is not plausible either, even if the database has no registration for the address sent: otherwise one forged VDL2 or Aero frame could point that registration's ACARS and Iridium records at another aircraft's device for as long as the map keeps the pair. Anything else is withheld (`reg_withheld`): the registration is neither shown on the device, nor learned, nor written to the kismetdb (the record's logged block keeps the address and leaves the registration out). This way a privacy (PIA) address is never linked to a registration that is not its own. The N-number algorithm agrees with all 318,110 US rows of Kismet's ICAO database.
- **The registration index.** For that last test the extension reads Kismet's ICAO database (`icaofile`, unless `icao_lookup=false`) once at start, and keeps the registrations outside the US block with their addresses, as a 32-bit hash and the address: some 35,000, under 300 kB (`reg_index_size`). Two registrations with one hash look like one, which can only withhold a pair, never let one through. Kismet logs `ADS-B: <n> registrations outside the US block indexed from the ICAO database: ...` at start.
- **When the pair comes after the registration device.** ACARS of `TEST05` heard before any VDL2 frame of it makes the registration device `TEST05`. When a pair `f00005`/`TEST05` is learned later:
  - every later ACARS or Iridium record of `TEST05` goes to `f00005`'s ICAO device (`reg_attached`);
  - the registration device stays as it was, with the records it got. It is not merged or deleted, because Kismet's device list has no way to merge two devices. Its `adsb.ext.now_icao` is set to `f00005`, so it says where the aircraft went;
  - a registration device made after the pair is forgotten is the same device again (the same MAC).

  `tests/sdr_e2e.sh` checks this (case L3).
- **The registration is shown** on the device as `adsb.ext.registration`, and in the link's sub-record. The datalink flight id is kept in the link's sub-record only, never as the ADSB phy's call sign: the call sign stays what 1090 MHz and UAT broadcast.

### Positions: direct and datalink

- **Direct positions** are what the aircraft broadcasts about itself: ADS-L, and OGN with a position. They go where 1090 MHz and UAT positions go (the device's reported location on R1, with `adsb.ext.position_via` `ADS-L` or `OGN`). A FLARM record never has a position: the app does not decode FLARM's encrypted positions. A stealth OGN sender's record has none either.
- **Datalink positions** come from messages: a VDL2 XID frame's location, an ADS-C report inside ACARS, an HFDL performance or frequency data report. They go to the sub-record `adsb.ext.datalink_position`, with their source, the link, the time and the frequency, and **never move the device**. An ADS-C report gives only seconds past the hour; the extension takes the latest such time no later than a minute after the record was received (`own_time` 1). A position no newer than the one kept is counted in `datalink_positions_older` and not used.
- **The receiver's GPS never goes on an aircraft from these links**, not even as the device's location on R1, where the 1090 MHz path puts it there. A satellite or HF receiver's aircraft may be thousands of kilometres away. An aircraft heard only on these links has no device location.

### Frequencies and copies

Each record carries its own `freq_khz`, and the device gets that frequency. A record that names none in its link's band adds no frequency.

`acarsdec` and `dumpvdl2` let a strong signal through to their other channels, 21-50 dB down, and decode it there too: the same block, on another frequency. The extension keeps, for a second, the strongest record of each block (VDL2: address, direction, frame type, command or label, block id; ACARS: registration, label, block id, mode). A weaker one within that second is a copy: it is counted in `copies` and not used. A stronger one after it is the block itself: it is taken, and the copy's frequency is taken back off the device. At most 4096 blocks are remembered.

### HFDL aircraft known by link id

An HFDL record without an ICAO address is keyed by its link id, which the app makes from the ground station, the frequency and the aircraft id the station gave at logon. That id lasts from one logon to the next: after a logoff, another aircraft can get it. Kismet has no way for an extension to remove a device, so such a device stays, but when one is heard again after `adsb_ext_hfdl_link_expiry` seconds (1800; `0`: never), its HFDL fields (`adsb.ext.hfdl`), its datalink position and its registration (`adsb.ext.registration`) are cleared before the new record is applied, as another logon (`hfdl_link_restarts`). Its packet counts, first time and frequencies stay. It is capped, like every device of the phy, by `adsb_ext_max_devices`.

### HFDL ground stations

An `hfdl_gs` record makes a device of type `HFDL ground station`, named `HFDL GS 15 <name>`, at the location the system table publishes for it (the device's reported location; the location stays empty). It is not an aircraft and has no `adsb.device` record. Its `adsb.hfdl_gs` record has its id and name, the frequencies its last squitter said are active, when each frequency was last heard and its SNR, whether it is synchronised to UTC, its system table version, and the counts of squitters and uplinks.

### Iridium: the IRIDIUM phy

The `IRIDIUM` phy, which `add-to-kismet.sh` adds, holds two kinds of device:

- **A satellite** per `sat_id`, named `Iridium 120`, type `Satellite`, with the beams it was heard on, its frames (`ira_frames`, `ibc_frames`) and, from a ring alert, the sub-satellite point. That point is the device's location and reported location.
- **A receiver's activity**, one device per source, named `Iridium activity <source name>`, type `Iridium receiver`, at the receiver's GPS. It has the burst counts of the last interval and their totals since Kismet started. These counts are of bursts, never of their content: a burst's position, its handset, its text and its voice are never sent.

At most `iridium_max_devices` devices (256). Counters: `/phy/IRIDIUM/status.json`.

### What Kismet keeps, and never keeps

The contracts keep identifiers, positions, link and channel metadata, and levels, never content. The extension holds to that:

- **Never stored:** message text, CPDLC, ADS-C beyond the position, voice, pager text, SBD payloads, TMSIs, handset positions, FLARM payloads and NoTrack records. A field outside a record's contract is never kept. Depending on the contract, the field is dropped, or the whole record is refused (`rejected_rule`).
- **The kismetdb.** Kismet logs every JSON record's block in the kismetdb's `data` table. For these types (`uat978` too) the extension rewrites that block before it is logged: a record that was taken is logged with only the fields that were kept (of a `uat978` record, its address and qualifier and the fields its parser took, without the ones Kismet makes from the qualifier), a refused one as `{"refused":"<why>"}`, and one the extension failed on as `{"refused":"error"}`. A packet Kismet itself does not pass on, a duplicate (Kismet logs duplicates by default), one in error or a filtered one, is logged as `{"refused":"duplicate"}`, `"error"` or `"filtered"`. A registration next to an ICAO address (VDL2 `registration`, HFDL `reg`, Aero `registration`) is logged only when the pair passed the pairing check; a withheld pair, a copy and a record over the device cap, which never reach the check, are logged without it. A record of a type nothing takes (say a future `iridium_voc`) is still logged by Kismet as it came.
- **Refusals**, as in the contracts. These are refused whole:
  - a record over 4096 bytes, one that is not a JSON object, and one with a key twice (`rejected_json`);
  - one without a valid address or registration (`rejected_address`);
  - one that breaks a rule its contract calls fatal (`rejected_rule`), such as a field outside the FLARM, Aero or Iridium contracts.

  A field of the wrong type or out of range in a record whose contract says so is dropped (`fields_dropped`), and the rest of the record is used. This is how UAT works.

### Where the contracts disagree

Choices the extension made where two contracts, or a contract and its hostile examples, disagree:

- **The registration key.** The Iridium contract removes `-` before hashing a registration; the airband contract hashes it as sent. The extension removes `-`, `.` and spaces for every link, so that one aircraft's ACARS and Iridium records meet. The two hashes agree on every example in the contracts.
- **Unknown fields in an Iridium `satcom` record.** The contract's text says to ignore them; its hostile examples expect the record to be refused. The extension refuses it.
- **HFDL addresses from the decoder's cache** are used as the device key, but they do not teach the map.
- **A stronger copy** counts in `copies` too, as well as being taken.
- **Hex digits.** The airband and HFDL contracts give addresses (`address`, `gs_address`, `icao`, `link_id`) as lowercase hex, and the extension holds to that: an upper-case `address`, `icao` or `link_id` refuses the record (`rejected_address`), an upper-case `gs_address` is dropped. The FLARM-band and Aero contracts say the same and are held to it the same way.
- **An Aero registration starting with `-`** is refused, as for every other link, although the Aero contract's character set alone would allow one.

## Aircraft datalink: VDL Mode 2 and VHF ACARS

Aircraft send short datalink messages to ground stations: position reports, flight plans, weather requests and messages between the crew and their company. On VHF they go two ways, **VHF ACARS** (2400 bit/s, AM, on channels such as 131.525 and 131.725 MHz in Europe, 131.550 and 130.025 MHz in North America) and **VDL Mode 2** (31.5 kbit/s, D8PSK, on 136.650-136.975 MHz). The app decodes both on a dongle, with the decoders the community uses: [dumpvdl2](https://github.com/szpajder/dumpvdl2) 2.7.0 for VDL2 and [acarsdec](https://github.com/f00b4r0/acarsdec) 4.7 for ACARS, each with [libacars](https://github.com/szpajder/libacars) 2.2.3, each a program of its own on the phone.

> **Warning:** These are messages between aircraft and their airline or air traffic control. The app sends Kismet **who** was heard and where the aircraft said it was, never **what** was said: no message text, no CPDLC, no free text of any kind ([What the app sends](#what-the-app-sends-of-a-message)). Receiving them may still be restricted where you are; some countries forbid listening to aeronautical traffic at all, or passing on what was heard. Only capture where you are authorised to. Nothing is sent to any aggregator.

| | VDL Mode 2 | VHF ACARS |
|---|---|---|
| From the app | its presets *VDL2 Europe 136.725-136.975 MHz* (136.725, .775, .825, .875 and .975) and *VDL2 North America 136.650-136.975 MHz* (136.650, .700, .800 and .975), or channels of your own | its preset *VHF ACARS Europe 131.525-131.850 MHz* (131.525, .550, .725, .825 and .850), or channels of your own |
| The dongle | at 1.05 MS/s, its centre between the channels (136.850 MHz for Europe, 136.820 for North America) | at 960 kS/s (131.6875 MHz for the preset), a dongle of its own |
| Source type in Kismet | `rtladsb`, as for 1090 MHz and UAT | `rtladsb` |
| Channel the source shows | the dongle's centre, such as `136.850000MHz` | such as `131.687500MHz` |
| JSON record type | `vdl2` | `acars` |
| One record | per frame with an aircraft at one end; frames between ground stations are counted on the card and not sent | per message the decoder took with a good block check, downlink or uplink |
| The aircraft | its ICAO 24-bit address (a VDL2 aircraft's AVLC address is its ICAO address), with the registration and flight number when an ACARS message inside the frame has them | its registration and, from the aircraft, flight number; VHF ACARS carries no ICAO address |

**In Kismet.** The ADSB phy's extension takes both: a VDL2 aircraft on the same device as its 1090 MHz ADS-B and UAT, by its ICAO address, heard via `VDL2`; a VHF ACARS one by its registration, on a registration device of its own until a VDL2, Aero or HFDL record pairs that registration with an ICAO address, and then on the ICAO device, heard via `ACARS` ([Aircraft: the other links](#aircraft-the-other-links)).

### What the app sends of a message

The app builds each record afresh from the decoder's line, from these fields only, and refuses one with any other field:

- **Who:** the aircraft's ICAO address (VDL2), whether it was airborne, the ground station's address (VDL2), the registration and the flight number.
- **The message's envelope:** the ACARS label (such as `H1` or `B6`, two characters that say what kind of message it is), block id, mode character and acknowledgement; for VDL2 the frame type and, for an XID, its kind.
- **The channel:** the frequency, the signal and noise levels, and for VDL2 the frequency skew in ppm, by which the dongle's correction (`-p`) can be set.
- **Where the aircraft said it was:** the position a VDL2 XID frame carries (to 0.1 degree and 1000 ft), and the basic report of an ADS-C message (ARINC 622, label B6 and others, its check passed), with its time within the hour. This is a *datalink* position, given by the aircraft minutes before at worst, and marked so (`datalink_position`, with its `source`, `xid` or `adsc`).

Never sent: the message text, CPDLC and any other application data, ADS-C's other groups (intent, weather), MIAM, the ground station's position lists, and the phone's position for the aircraft (the packet's GPS block is the phone's, as for every record).

### What was checked of VDL2 and ACARS

Checked on 2026-12-14, on a PC in Docker containers, with nothing transmitted and no phone or dongle: dumpvdl2 and acarsdec built for the PC from the same pinned sources and the same build file as the app's (`android/native/programs/CMakeLists.txt`), their JSON lines through the app's adapters, every record checked against the contract.

- **The decoders' own test recordings.** dumpvdl2's (`test/vdl2_model_16b_1050kHz.wav`, 16-bit I/Q at 1.05 MS/s), turned into the dongle's 8-bit I/Q: the same 2 frames as from the 16 bits, the 2 its CI looks for; their content (a TAF and a METAR as X.25 data) in dumpvdl2's output, none of it in the 2 records. acarsdec's (`test.wav`, four channels of audio), amplitude-modulated onto four frequencies at 960 kS/s: 7 messages, as many as acarsdec takes from the audio itself.
- **Generated test signals** (test identities only, positions near 0N 0E), as files. VDL2: 160 of 160 frames decoded at an Es/N0 of 20 and 30 dB, 136 at 16 dB, 4 at 14 dB, none at 12 dB and below; in three blocks 10 dB apart, 480 of 480. ACARS: 12 of 12 messages at a carrier-to-noise ratio of 8 to 30 dB in 12 kHz, 9 at 6 dB; in three blocks, 108 of 108. Every frame and message became a record, none outside the contract; no record held a message text, a message number or the ground station's address in the ADS-C text; the XID and ADS-C positions came out as sent, to the decoder's rounding.
- **The bench files**, the HackRF's for a cabled test, through a simulated dongle at the app's rate and centre: 480 of 480 VDL2 frames and 108 of 108 ACARS messages.
- **The programs for the phone** built with the NDK (arm64-v8a, Android 8.0 and up): position-independent executables that need only Android's libc, libm and libdl.
- The app's JVM tests: the adapters on the decoders' real lines and on lines made wrong on purpose (numbers missing, null or not finite, positions in frames to the aircraft; a decoder line the adapter fails on costs that line only, never the decoder's reader), the presets and the dongle's centre, the command lines, and the end-to-end path (the recordings through the decoder programs, the app's command line and adapters, to the Kismet packet).

On the phone, on a cabled bench on 2026-12-14: 480 of 480 VDL2 frames and 108 of 108 ACARS messages reached Kismet ([The app on a cabled bench](#the-app-on-a-cabled-bench-2026-12-14)). Not checked: a real aircraft.

**Copies on a neighbouring channel.** Both decoders let a strong signal through to their other channels, about 30 dB down, and decode it there when it is still strong enough: a second record of the same frame, on another frequency, 21-50 dB weaker (median 31 dB). In the test files: none with a noise floor 30 dB under the strongest signal; with no noise at all, 10 VDL2 copies for 480 frames and 343 ACARS copies for 108 messages, 108 of those on the other planned channel, so a copy is not told apart by its frequency. The app does not remove them; Kismet's extension keeps the strongest record of each block and counts the others as copies ([Frequencies and copies](#frequencies-and-copies)). In a test of the app alone, count its records as messages, the same identity and frame within half a second being one (on the bench simulations played in real time, 490 records gave the 480 VDL2 frames sent and 451 the 108 ACARS messages). A neighbour 25 kHz away costs acarsdec its weakest messages too: its own test recording on the preset's neighbouring channels gave 6 of its 7.

## Aircraft: FLARM, OGN and ADS-L

The app's FLARM-band presets, *FLARM/OGN/ADS-L Europe 868 MHz* and *FLARM/OGN/ADS-L 916.2 MHz*, decode the light-aircraft links of the SRD bands on the phone, with the app's own decoder (`android/native/flarm.c`, in the app's native library, as UAT's is):

| | |
|---|---|
| **ADS-L** | EASA's ADS-L over SRD-860: Traffic packets of the M-band (868.2 and 868.4 MHz, GFSK 100 kchip/s) and of the O-band's low data rate (869.525 MHz, 38.4 kchip/s); CRC-24 checked, the zero-key scrambling undone |
| **OGN** | the OGN tracking protocol's position packets: header parity and LDPC checked, the whitening undone. **Not in the APK**: the LDPC table exists only in SoftRF (GPL-3.0), so the app's build cannot verify an OGN packet and sends none; the PC test build decodes them ([Limits](#limits)) |
| **FLARM** | the clear header of FLARM's packets: **the identity only** (address, address type, stealth). FLARM's payload is encrypted; the app never decrypts it, and sends no FLARM position |

- **Channels.** Europe: 868.2, 868.4 and 869.525 MHz from one dongle at 2 MS/s, tuned to 868.8625 MHz. 916.2 MHz (a FLARM and OGN channel of the 902-928 MHz band): the dongle on 916.6 MHz. Every channel is searched for ADS-L, OGN and FLARM; a channel in 869.4-869.65 MHz is ADS-L's O-band low rate. *More options* on the card takes other channels: up to 4, whole kHz, in 863-870 or 902-928 MHz, at least 200 kHz apart (a packet is heard up to 60 kHz off its channel, so closer channels would each send it) and within 1.6 MHz of each other; the dongle is then tuned so that every channel is 250-800 kHz from its centre, off its DC spike.
- **Kept back on the phone, never sent:** FLARM packets with NoTrack, and every FLARM packet that is not an Air V7 position (their NoTrack bit is encrypted, so it cannot be honoured); OGN packets with the Encrypted bit, and OGN status and info packets; ADS-L payloads other than Traffic, and ADS-L packets with a reserved key or version. A stealth sender is sent as its identity with `stealth: true`, and a stealth OGN record has no position. The card's status line counts what was kept back since the dongle opened: `kept back: N withheld (NoTrack, encrypted, other kinds), N OGN unverified (not sent), N failed CRC`.
- **Records.** JSON records of type `adsl`, `ogn` or `flarm` (the record's `protocol`) on the dongle's `rtladsb` source, `rtladsb-<serial>:name=<node>-flarm-<serial>`, its channel the first channel decoded (`868.200000MHz`). Each record has `address` (6 lowercase hex digits), `address_type`, `icao`, `freq_khz`, `level_dbfs`, `snr_db` and `freq_err_khz`, and its protocol's fields:
  - `adsl`: `amt`, `relayed`, `protocol_version`, `band` (`M` or `O-LDR`), `flight_state`, `aircraft_category`, `emergency`, `sil`, `sda`, `nic`, `nac_p`, `gva`, `nac_v`; when the packet gives them, `time_qs`, `lat` and `lon`, `gs_ms`, `alt_wgs84_m`, `vert_rate_ms`, `track_deg`;
  - `ogn`: `relay_count`, `emergency`, `stealth`, `fec_corrected`, and a position group (`lat`, `lon`, `fix_quality`, `fix_3d`, `dop`, `gs_ms`, `track_deg`, `aircraft_type`, `aircraft_type_name`, with `time_s`, `alt_msl_m`, `alt_std_m`, `climb_ms`, `turn_dps` when given), whole or not at all;
  - `flarm`: `stealth`, nothing else.
- **The contract.** `FlarmAdapter.kt` in the app and `android/native/test/flarm_contract.py` check every record against the same rules (each field's type and range, `icao` following `address_type`, ADS-L's address type following its AMT, `band` following the frequency, no position of a stealth OGN sender, no field outside the contract): a record that breaks one is not sent, and the card says so.
- **In Kismet.** The ADSB phy's extension takes all three types, heard via `FLARM`, `OGN` or `ADS-L`: an ICAO address on the same device as on 1090 MHz and UAT, every other address in a range of its own (`02:21:...` FLARM IDs, `02:22:...` OGN IDs, `02:23:...` ADS-L's other addresses), a random or anonymous address never linked to anything. ADS-L and OGN positions are the aircraft's own; a FLARM record has none ([Aircraft: the other links](#aircraft-the-other-links)).
- **Nothing goes to OGN's servers** or any other aggregator; the app does not use the OGN devices database.

## HFDL: aircraft on HF

HFDL (the HF data link, ARINC 635) is how aircraft send data over oceans and deserts, out of reach of VHF: some 16 ground stations around the world, each on a few of 105 frequencies from 2.9 to 22 MHz, and the aircraft logged on to them. The app's **HFDL 8.9 MHz (aircraft, HF)** preset decodes it with dumphfdl on the phone ([Android App](Android-App#hfdl)), and sends two record types on an `rtladsb` source:

| | `hfdl` | `hfdl_gs` |
|---|---|---|
| What | an aircraft: one record a PDU it sent (downlink) or was sent (uplink) | a ground station: one record a squitter it sent, or a frame it sent aircraft |
| Who | its HFDL aircraft id (`ac_id`, which the ground station gives it at logon), its ICAO address when known (`icao`, 6 lowercase hex digits), its flight (`flight`) and, from ACARS, its registration (`reg`) | its id (`gs_id`, 1 to 127) and name from dumphfdl's system table |
| Where | a position the aircraft reported (`pos_lat`, `pos_lon`), with that position's own time (`pos_time`) and age (`pos_age_s`): HFDL positions are often minutes old | the station's published location, from the system table (`gs_lat`, `gs_lon`) |
| Link | `gs_id`, `freq_khz`, `bit_rate`, `slot`, the PDU's types; the levels (`sig_level_db`, `noise_level_db`, `snr_db`) of a downlink only, which are the aircraft's | `freq_khz`, the levels, and from a squitter `utc_sync`, the frequencies it says it uses (`active_freqs_khz`) and the system table's version |

**Never sent.** No message text: no ACARS text, sublabel or MFI, no CPDLC or ADS-C content, nothing of a message's body. The app builds each record from its list of fields, never from dumphfdl's whole output, and refuses a record outside the contract. Nothing goes to any aggregator.

**In Kismet.** The ADSB phy's extension takes both types ([Aircraft: the other links](#aircraft-the-other-links)):

- **One device per aircraft**: by its ICAO address the ADSB phy's own device, so an aircraft heard on 1090 MHz and on HFDL is one device, heard via `HFDL`; without an address, a device of its own from the record's `link_id` (`02:41:L2:L1:L0:A1`), a hash of the ground station, the frequency and the aircraft id, which holds only from one logon to the next ([HFDL aircraft known by link id](#hfdl-aircraft-known-by-link-id)). The app sends no aircraft record for ids 0 (not logged on) and 255 (a broadcast to every aircraft) without an ICAO address: those are no one aircraft.
- **Positions apart.** A reported HFDL position goes into the datalink sub-record `adsb.ext.datalink_position`, with its time, never into the device's location: it is old, and an aircraft's 1090 MHz position must not jump back to it. The phone's position is never put on an aircraft.
- **Ground stations** as devices of their own (`02:51:00:00:GS:A0`), at their published location, with the frequencies and levels heard ([HFDL ground stations](#hfdl-ground-stations)).

## Iridium: satellites and aircraft ACARS

The app's Iridium preset, *Iridium 1626 MHz (satellites, ACARS)*, runs iridium-sniffer (alphafox02, GPL-3.0-or-later) on the phone, on a dongle at 1625.5 MHz and 2.4 MS/s: the whole simplex band, 1626.0-1626.5 MHz, where the satellites' ring alerts are, and the top 1.5 MHz of the duplex band. Iridium is weak on the ground: it needs an L-band antenna that passes 1626 MHz (an active GPS antenna often does, through the dongle's bias-T, `-T`) with the sky in view.

The source is an `rtladsb` source, `rtladsb-<serial>:name=<node>-iridium-<serial>`, with the dongle's rtladsb UUID and the channel `1625.500000MHz`. It sends three JSON record types, each a packet with the phone's GPS block (the receiver's, never an aircraft's or a satellite's):

| Record type | One record | What it holds |
|---|---|---|
| `satcom` | per ACARS block an aircraft sent or was sent over Iridium, whose checks passed | the aircraft's registration, the flight (from the aircraft only), the ACARS label, mode and block id, the direction (`air_to_ground`, `ground_to_air`), frequency and level |
| `iridium_sat` | per satellite, beam and kind of frame, at most every 10 s, with the frames since the last | the satellite and beam ids, ring alert or broadcast, frequency and level, and from a ring alert the satellite's own position and altitude |
| `iridium_activity` | every 60 s | the bursts heard up and down, their mean level and the strongest burst's level in each direction, and how many ring alerts, broadcasts and ACARS blocks were decoded; no frequency or time of any one burst |

**What is never sent.** No message text of any kind: not the ACARS text (and so no position parsed out of it), not pager or messaging text, not voice, not SBD payloads, not the TMSIs that ring alerts page handsets with, not any handset's position. The app builds iridium-sniffer with an option of its own, `--kr-json`, that prints only the fields above, and refuses to run with any of its outputs that would print more; the app's adapter then rebuilds each record from those fields alone and drops anything else. iridium-sniffer's voice decoder is never built. Nothing goes to any aggregator, only to your Kismet.

**In Kismet.** A `satcom` record is an aircraft in the ADSB phy, heard via `SATCOM`, keyed by its registration (no ICAO address travels on Iridium ACARS), on the aircraft's ICAO device once the registration is paired, and **without a position** (the device is never placed at the phone). The satellites and the activity go into the `IRIDIUM` phy: a device per satellite, at its sub-satellite point, and one per receiving source for the activity ([Iridium: the IRIDIUM phy](#iridium-the-iridium-phy)).

**Checked** on a PC, on 2026-12-14: iridium-sniffer built from the same sources and patch as the app's decoded a synthetic recording (test satellites near 0N 0E, test registrations `TEST01` and `TEST02`), played at six signal-to-noise ratios, and the app's adapter, in its unit tests, turned real decoder lines into records that hold to the contract, with no test TMSI, text or payload in any of them. On the phone, on a cabled bench on 2026-12-14: 10 of 10 ACARS messages and 4 satellites with their positions ([The app on a cabled bench](#the-app-on-a-cabled-bench-2026-12-14)). Not checked: a real Iridium signal.

## Aircraft via satellite: Inmarsat Aero

Airliners over oceans and remote land talk to their airline and to air traffic control through Inmarsat satellites. On L band, 1525-1559 MHz, a receiver hears the satellite's side: what ground stations send aircraft (uplinks). The app's preset *Inmarsat Aero 1545 MHz (aircraft via satellite)* decodes the P-channels (600 and 1200 bps) and the Aero-H channels (10500 bps) of one satellite's beam, and sends Kismet who was addressed: the aircraft's AES ID, which is its ICAO 24-bit address, the ground station, and for an ACARS message its registration, label and block ID, never its text.

> **Note:** Not received from a satellite yet. kr-aero, the app's decoder, was checked on a PC on JAERO's own sample recordings and on synthetic recordings ([What has been checked](#what-has-been-checked-of-inmarsat-aero)), and on the phone with a HackRF playing the bench file over a cable: 215 of 215 messages ([The app on a cabled bench](#the-app-on-a-cabled-bench-2026-12-14)).

| | Inmarsat Aero |
|---|---|
| From the app | its preset *Inmarsat Aero 1545 MHz (aircraft via satellite)*: kr-aero on the phone, JAERO's demodulators and decoder |
| Source type in Kismet | `rtladsb`, as the ADS-B and UAT presets |
| Channel the source shows | the dongle's centre, `1545.600000MHz` |
| JSON record type | `satcom`, with `"link": "aero"`: [What the app sends](#what-the-app-sends) |
| Device key | the AES ID, an ICAO 24-bit address: the same aircraft as on 1090 MHz and UAT, heard via `SATCOM` |
| Device location | none from these records: an uplink says nothing of where the aircraft is |

### What you need

- **An L-band antenna with a view of the satellite**: a patch or helix for 1.5 GHz, with a low-noise amplifier (LNA) and a filter at the antenna. A plain whip does not hear it. The card's `-T` powers an LNA from the dongle (bias-T) where the dongle can.
- **The satellite**: the preset's channel plan is that of Inmarsat's Alphasat, at 25 degrees east, as the SDRReceiver project lists it (eleven 600 bps and one 1200 bps P-channel near 1545.0-1545.23 MHz, six 10500 bps channels near 1546.0-1546.12 MHz). For another satellite, give kr-aero its plan with `--channels HZ:BPS,...` in the card's extra options, and its centre in the card's frequency.
- **A dongle that holds its frequency**: an RTL-SDR with a TCXO (about 1 ppm, 1.5 kHz at 1545 MHz). kr-aero finds the dongle's error itself, by default within 3 kHz; for a dongle further off, `--search 20000` (up to 50000 Hz). Beyond its search kr-aero can take a channel for its neighbour, 5 kHz away, and name the messages with the neighbour's frequency; on a bench with a HackRF One without its TCXO (10-20 ppm, 15-30 kHz here), use `--search 30000`.

### What the app sends

One `satcom` record for each message kr-aero decodes, built field by field (`AeroAdapter`): `link` (`aero`), `kind` (`acars` or `data`), `direction` (always `ground_to_air`), `address` (the AES ID, 6 lowercase hex digits) and `icao` (true), `ges` (the ground station), for ACARS `registration` (as the message gives it, `A-Z`, `0-9`, `-`), `label`, `block_id`, `mode` and `has_text` (whether the message had text, not the text), the channel's `freq_khz` and `bps`, and its levels `snr_db` and `ebno_db`. Examples, real kr-aero output of test identities, are in `tests/sdr/aero.jsonl`.

Never sent, nor printed by kr-aero: a message's text and any other user data; C-channel voice (8400 bps channels, which kr-aero refuses to decode) and the C-channel assignments that set up a call (counted only); nothing goes anywhere but your own Kismet. These channels carry no position reports: the reports aircraft send (ADS-C) go from aircraft to ground, on another band.

### What has been checked of Inmarsat Aero

On a PC, 2026-12-14, kr-aero built from the same sources as for the app:

- **JAERO's Aero-H recording** (4 minutes, `samples/10.5k_sample.ogg` of JAERO's repository): 159 messages (117 ACARS) by kr-aero's audio test mode; its first minute placed on a channel of the plan in a 1.536 MS/s dongle stream, all 36 messages the audio gave, through the whole of kr-aero (CI runs this).
- **JAERO's P-channel recording** (600 bps, two channels): 11 and 4 messages by audio, 10 and 3 of them through the dongle stream, which loses the first message of a channel while it locks; the same with `--search 30000`, which finds the same dongle error.
- **Synthetic P-channel recordings** made for the tests, test identities only, never transmitted: every message sent was decoded down to an Eb/N0 of 5 dB (84 of 84), 80 of 84 at 4 dB, 41 at 3 dB, none wrong; with the dongle 1.8 kHz off, and 23.5 kHz off with `--search 30000`.
- **The bench file** a HackRF would play over a cable, as an RTL dongle would record it: 215 of 215 messages, also with `--search 30000`; with the HackRF 18 kHz off and `--search 30000`, 214 of 215 (the default 3 kHz search then names 35 messages with a neighbour channel's frequency).

On the phone, on a cabled bench on 2026-12-14, with `--search 30000`: 215 of 215 messages ([The app on a cabled bench](#the-app-on-a-cabled-bench-2026-12-14)).

Not checked: a real satellite; how much of the phone's CPU kr-aero takes (on a PC, about half a core for the whole plan, a quarter without the Aero-H channels: `--no-10500`). Kismet's side was checked with the contract's records replayed into it ([What has been checked](#what-has-been-checked-and-what-has-not)).

### Limits of Inmarsat Aero

- **One beam's plan.** The preset decodes the channels of the Alphasat plan; other satellites need `--channels`.
- **The first seconds.** kr-aero needs a few seconds to lock on each channel; when its decoder loses a channel whose demodulator still holds the signal it starts it again, and says so in the log.
- **Channels heard.** The card's *N of 18 channels heard* counts a channel 3 dB over the noise and within 25 dB of the strongest. A strong signal's sidebands raise the empty channels about 5 kHz from it over the noise, some 34 dB under it; they are not counted, the search for the dongle's error does not count them either, and their decoders are not started again (their demodulators never lock).
- **Aero-H's lock.** JAERO's demodulator for 10500 bps channels does not always lock at the first try: kr-aero starts a channel's decoder again after 5 s without a good signal unit, so a few seconds of it can be lost.

## Radiosondes

A radiosonde hangs under a weather balloon and sends its position, the temperature, humidity and pressure, at about 400-406 MHz, for an hour or two until the balloon bursts. National weather services launch them, most twice a day at fixed times. The app's decoders tell the RS41, DFM, M10, M20, iMet-4, iMet-54 and MTS-01 apart.

The `RADIOSONDE` phy takes the JSON records of that type, exactly, from any source; Kismet's RFSENSOR phy, which takes rtl_433's `RTL433` records from the same source type, and its METER phy (`RTLamr` and `RTL433`) take only their own types and leave these alone, and the RADIOSONDE phy ignores every other type, `radiosonde` in lower case too. It is registered after the ITSG5 phy, so no phy of Kismet's own changes its ID: Kismet logs `Registered PHY handler 'RADIOSONDE'` (as ID 12 at `cfe427074`, the commit the project built before; on R1, by the order in its source, 17).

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

**What Kismet refuses.** A record over 4096 bytes or not a JSON object, one without a serial of 1 to 48 printable characters and no space, and one without a type of 1 to 16 of `A-Z`, `a-z`, `0-9`, `_` and `-` is not taken. A field of the wrong JSON type or out of its range is dropped and the rest used: `freq_hz` must lie in 393-413 MHz, the latitude and longitude come together (0, 0 is no fix), and `alt_m` must lie within -1000 m to 60,000 m (one outside is dropped and the altitude is unknown). Each value is taken only from a record no older than the one it came from, as Kismet's packet threads can finish records out of order.

### The interim RFSENSOR form

The app can also send each frame as an rtl_433 record, `RTL433`, which Kismet's RFSENSOR phy shows as a sensor named such as `RS41-S1234567`, at the receiver's position (the card's *Also as rtl_433 sensors (RFSENSOR)*, off by default). With the RADIOSONDE phy, turn it off: else each sonde is two devices, the radiosonde and the sensor. The RADIOSONDE phy changes nothing of RFSENSOR's devices.

## The web UI

- **Heard via.** A column of the device list, the links each aircraft was heard on (`1090, UAT`); empty for any other device. It is not among the columns Kismet shows by default, even in a browser that has not saved its own choice: add it in the device list's column settings.
- **Aircraft: heard via** in an aircraft's device details: the links, the last link, the address and what kind it is (`ICAO`, `self-assigned or anonymous (UAT qualifier 1)`, `TIS-B track file (UAT qualifier 3), site 3` ...), where the position came from, when it was last heard directly and last relayed, and a group of what its UAT records said, each row only when a record gave it.
- **Kismet's own ADS-B tab** lists the UAT aircraft with the 1090 MHz ones, and the aircraft of the other links that have an ICAO address.
- **The other links in the aircraft details.** *Aircraft: heard via* also shows the registration (when the pairing check let it through) and, on a registration device whose aircraft has been paired since, *Now on ICAO device*. Its groups *FLARM band (ADS-L, OGN, FLARM)*, *VDL2*, *VHF ACARS*, *HFDL* and *SATCOM* show what each link's last record said, and *Datalink position (reported, not the device's location)* shows the newest datalink position, its source and the time it was reported for.
- **HFDL ground station** in a ground station's device details: its id and name, the frequencies heard and those its squitter says are in use, UTC synchronisation, system table version and published location.
- **The Iridium tab**: a table of the satellites heard in the last hour by Kismet's clock (satellite id, beams heard, last seen, the latitude, longitude and altitude of the last ring alert's sub-satellite point and when it was given, frames) and one of the receiving sources' activity (bursts per minute up and down, ring alerts, broadcasts, ACARS blocks, satellites, last record; counts only, nothing of any one handset). The tab asks Kismet for them every 5 s while it is shown. **Iridium satellite** and **Iridium activity** sections in those devices' details; a satellite's position older than 60 s is marked *(over 60 s old: it has moved on)*.
- **The Radiosondes tab**: a map of the sondes' reported positions, each with its track, beside a table of the sondes heard in the last 3 hours by Kismet's clock (serial, type, model, MHz, last heard, altitude, highest altitude, vertical speed, temperature, humidity, pressure, battery, satellites, frames). The line above the table says how many there are, how many with a position, and where Kismet places them (`radiosonde_location`). A click on a row centres its sonde on the map and opens its device details. The tab asks Kismet for the sondes every 2 s, only while it is shown.
- **Radiosonde** in a sonde's device details: the fields above that its records gave, with units, the reported and the receiver's position with a link to OpenStreetMap, an RS41's burst timer as the time left, and where Kismet places the device. A sonde's device has a cloud icon in the device list, and its serial can be searched for.

> **Note:** The map's tiles come from the OpenStreetMap servers: your browser connects to them, and the area it asks for says where the sondes, and so the receiver, are. The tab asks before it loads them, as the V2X tab does, and offers *Don't warn me again*. Kismet ships the map library (Leaflet) itself.

## REST API

No new device endpoints: the aircraft and HFDL ground stations are in the ADSB phy's view, the sondes in the RADIOSONDE phy's, the Iridium satellites and activity in the IRIDIUM phy's (change the address and the login to yours):

```bash
curl -s -u admin:PASSWORD http://192.168.1.50:2501/devices/views/phy-ADSB/devices.json
curl -s -u admin:PASSWORD http://192.168.1.50:2501/devices/views/phy-RADIOSONDE/devices.json
curl -s -u admin:PASSWORD http://192.168.1.50:2501/devices/views/phy-IRIDIUM/devices.json
```

Three counters endpoints, for any logged-in user:

| Endpoint | Fields |
|---|---|
| `/phy/ADSB/ext/status.json` | `adsb.ext.status.records` (records of all the extension's types, whatever became of them), `records_uat978`, `rejected_json` (over 4096 bytes, not JSON, not a JSON object, a name repeated in one object, or an `hfdl` or `hfdl_gs` record with a required field missing or bad), `rejected_address`, `rejected_capped`, `fields_dropped`, `relayed_held`, `tagged_1090` (1090 MHz packets tagged), `positions_1090` (1090 MHz packets the ADSB phy decoded a position from), `max_devices`; for the other links `records_vdl2`, `records_acars`, `records_hfdl`, `records_hfdl_gs`, `records_adsl`, `records_ogn`, `records_flarm`, `records_satcom`, `rejected_rule` (refused whole by a contract's rule), `copies`, `datalink_positions`, `datalink_positions_older`, and the registration map's `reg_map_size`, `reg_map_max`, `reg_map_expiry`, `reg_learned`, `reg_changed`, `reg_withheld` (pairs the pairing check refused), `reg_attached` (records put on an ICAO device through the map), `reg_index_size` (registrations indexed from the ICAO database), and `hfdl_link_expiry` and `hfdl_link_restarts` (HFDL link-id devices started afresh) |
| `/phy/IRIDIUM/status.json` | `iridium.status.records_sat`, `records_activity`, `rejected_json`, `rejected_rule`, `rejected_capped`, `max_devices` |
| `/phy/RADIOSONDE/status.json` | `radiosonde.status.records`, `rejected_json`, `rejected_serial`, `rejected_type`, `rejected_capped`, `fields_dropped`, `imet4_merged` (iMet-4 records that went to another name's device), `max_devices`, `track_interval`, `location` (`target` or `receiver`) |

## Settings

Eight settings in `kismet_site.conf` concern these devices: `adsb_ext_max_devices`, `adsb_ext_reg_map_max`, `adsb_ext_reg_map_expiry`, `adsb_ext_hfdl_link_expiry`, `iridium_max_devices`, `radiosonde_location`, `radiosonde_max_devices` and `radiosonde_track_interval`. [Kismet Configuration](Kismet-Configuration#aircraft-and-radiosondes) has them, with the lines Kismet logs at start.

## What has been checked, and what has not

Checked, on 2026-11-24, and again on 2026-11-28 with the same counts after the ITS-G5 changes of those days were merged, in Docker containers on a Windows 11 PC:

- **Replays into a real Kismet.** `tests/sdr_e2e.sh` starts a Kismet built from the project's Kismet commit (`kismet-2026-10-R1`) with these changes, connects to it as a remote `rtladsb` or `rtl433` source the way the app does, replays records from `tests/sdr/`, and checks what Kismet made of them through its REST API: on R1, 459 checks passed and 2 were skipped (see the R1 item below); on the earlier commit `cfe427074` it gave 466 checks, all passed (the last run there is in [Development and Testing](Development-and-Testing#the-aircraft-and-radiosonde-tests)); on 2026-12-14, with the other links, the whole suite gave 606 checks, all passed (below). Among them:
  - an aircraft heard on 1090 MHz (a DF17 frame with a valid CRC, as the app's ADS-B preset sends it) and on UAT, with the same ICAO address, is one device, on 1090000 and 978000 kHz, heard via `1090, UAT`, with its ICAO database record, at the aircraft's position and not the phone's; in either order;
  - a non-ICAO UAT address of the same digits is a device of its own, with no database record;
  - relayed positions held while direct ones come, and taken from an aircraft heard directly without one;
  - one device per sonde serial, with its fields, for each of the seven types; iMet-4 names merged and kept apart as above; a track of 60 points; both `radiosonde_location` modes; the same MAC after a restart of Kismet and from another decoder;
  - RFSENSOR's devices the same as on a Kismet without these changes; unknown record types ignored; records out of range or malformed, refused or with the field dropped, as documented, and Kismet still running; the device caps (`adsb_ext_max_devices=20`, `radiosonde_max_devices=100` against 2,000 sondes, Kismet under 1 GiB of memory);
  - records that arrive out of order (an older record after a newer one, with `override_remote_timestamp=false`) change nothing newer, for aircraft and sondes;
  - with the default `radiosonde_track_interval` of 10 s, records at T, T+5, T+12 and T+25 s give 4 frames and track points at T, T+12 and T+25 only;
  - the ADSB phy's 1090 MHz devices the same as without the extension, and the JSON `icao` fix.
- **The record parsers** on their own, `tests/c/run_adsb_ext.sh` (790 checks) and `tests/c/run_radiosonde.sh` (4084 checks), with 10,000 records changed at random each, under the address and undefined-behaviour sanitizers: all passed.
- **Kismet's `kismet-2026-10-R1` release, which the project now builds.** On 2026-11-29, `add-to-kismet.sh` ran clean on a fresh R1 tree with `kismet/patches/` applied (ITS-G5, the ADS-B extension and UAT, RADIOSONDE), the image built, and the whole `tests/sdr_e2e.sh` run on it passed: 459 checks, 2 skipped (those that compare with a Kismet without these changes, which need `BASELINE_IMAGE`). Before the move, a partial run on R1 had passed 364 checks.
- **Nothing else changed.** `tests/kismet_e2e.sh`, `tests/remote_e2e.sh`, the Docker smoke test, `tests/c/run.sh` and `tests/c/run_its.sh` gave the counts they gave before.
- **The web UI** in headless Microsoft Edge, with every request for the map's tiles blocked: the **Heard via** column, the aircraft details and the ADS-B tab with the UAT aircraft in it; the Radiosondes tab, its table, its map after **Show the map** (a marker and a track) and the sonde details, in the dark and the light theme; and names with HTML characters in them, shown as text. The aircraft details' *Address type* row was added after that run, and has been checked only in the module's code.
- **The app into this Kismet, over a cable**, on 2026-11-27. A HackRF played UAT and radiosonde test signals over a cable, through 60 dB of attenuators, into an RTL-SDR dongle on a phone running the app, which sent its records to a Kismet built from these files ([Guide: Cabled RF Test](Guide-Cabled-RF-Test)). Nothing was sent over the air. UAT: the test file's 120 records reached Kismet, none refused, as 4 ADSB devices, `UAT ~d7e571 TEST01` to `UAT ~d7e574`, heard via `UAT`, with the address namespace `uat_other`; the fourth on the ground, heading 66. Radiosondes: 458 records, none refused, as 7 RADIOSONDE devices, one of each type: RS41 `N3920808`, `M20-911-2-00269`, `IMET4-404.6-20261127T053613Z`, `DFM-637797`, `IMET5-55064062`, `M10-803-2-10732` (no fix) and `MTS01-10010365` (11 frames, as many as the app's detector gave of it).

- **The other aircraft links and the IRIDIUM phy**, on 2026-12-14, in images built from `docker/Dockerfile` on R1 with them:
  - The parsers alone (`tests/c/run_adsb_ext.sh`, now 1543 checks, with and without the sanitizers): every example and hostile record of the five contracts as its `# expect` line says, and 3,200 examples changed at random, none of which kept a field outside its contract.
  - The `links`, `linksdb` and `linksexp` groups of `tests/sdr_e2e.sh` (135 checks, all passed):
    - VDL2 frames of `f00001` merged into its 1090 MHz and ADS-L device;
    - their datalink positions kept in `adsb.ext.datalink_position`, newest by their own time, without moving the device;
    - ACARS of a registration on its own device, then on the ICAO device once a VDL2 frame paired them, with `now_icao` on the registration device;
    - ACARS of an already paired registration on its ICAO device;
    - copies on a neighbouring channel adding no frequency, in either order;
    - a US address with a registration that is not its own neither shown, nor learned, nor in the kismetdb;
    - a registration of the ICAO database (picked from it at run time) with an address the database does not list it under withheld, and with its own address shown;
    - an HFDL link-id device heard again after `adsb_ext_hfdl_link_expiry` started afresh (group `linksexp`);
    - HFDL ground stations at their published locations;
    - every kind of FLARM-band address on a device of its own;
    - no position from a FLARM or stealth record;
    - Inmarsat Aero by AES ID;
    - Iridium ACARS on the ICAO devices;
    - the Iridium satellites and the activity in the IRIDIUM phy;
    - every hostile record refused or cut as its contract says, with the counters to match;
    - in a kismetdb, every record of these types logged with only its kept fields or as refused, and none of the denied markers (message text, CPDLC, TMSI, voice, NoTrack, payloads).
  - The rest of `tests/sdr_e2e.sh` (606 checks in all, `ALL OK`), `rid_e2e.sh`, the Docker smoke test and the C tests on the same images ([Development and Testing](Development-and-Testing#the-aircraft-and-radiosonde-tests)).
- **The parsers again, with the changes made after the bench**, on 2026-12-15: `tests/c/run_adsb_ext.sh` 1588 checks (now with what the kismetdb logs of a `uat978` record) and `tests/c/run_radiosonde.sh` 4086, with and without the sanitizers, all passed.

Not checked:

- **The app itself into this Kismet, beyond the cabled runs.** The tests use `tools/sdr_replay.py`, which frames records as the app does, not the app on a phone. No real UAT frame, radiosonde or other link's signal has been received by the app yet, and one aircraft heard by the app on both 1090 MHz and UAT, made one device, has been checked only in the replays.
- **The kismetdb.** The tests run Kismet with logging off, except `linksdb`, which reads only the `data` table's rows of the other links' types and, since the changes after the bench, of `uat978` (case L11). The bench re-run of 2026-12-15 had every type in one kismetdb, and its `data` rows' JSON blocks were checked for content that must not be kept ([Re-run on the release build](#re-run-on-the-release-build-2026-12-15)). The device rows of these phys in a kismetdb have not been looked at.
- **The new web UI parts.** On 2026-12-15, on the release build, the device list (the device types and tabs), an aircraft's **Aircraft: heard via** details with the links' groups, a Drone / UAV device's Remote ID details and the **Iridium** tab were looked at in headless Microsoft Edge and are the screenshots at the top of this page. Not checked in a browser: the HFDL ground station details, the *Datalink position* group, the light theme of these, and names with HTML characters in the new tabs (only a syntax check, `node --check`, and that Kismet serves them).
- **CI's runs.** The images tested on 2026-12-14 were built from `docker/Dockerfile` on a PC (on 2026-11-29, when the project moved to R1, only the Dockerfile's stand-in step had been tried); CI builds its own images from it. CI runs the parser tests (`tests/c/run_adsb_ext.sh`, `run_radiosonde.sh`), `tests/rid_e2e.sh` in the demo image and the app's tests (`android/native/test/run-native-tests.sh` and the Gradle unit tests), but not `tests/sdr_e2e.sh`: the replays into Kismet ran on a PC only.
- **The web UI with the map's tiles loaded, and with many aircraft or sondes.** The 2026-12-15 headless run on the release build blocked the map tiles (they would reveal the receiver's area) and used the handful of test devices above. In the earlier headless run on `cfe427074`, a click on a row of Kismet's own ADS-B tab put a Tabulator error in the browser's console; it has not been looked into.
- **Long runs.** The device caps bound the memory; nothing has run for hours.

### The app on a cabled bench, 2026-12-14

Every preset of the app ran on a phone (the Samsung Galaxy S10 of [Android App](Android-App#what-was-tested)) into a Kismet over Wi-Fi. Both were the integration builds from before the release's last fixes: the APK from the integration tree plus the HF direct-sampling fix found on the bench (below), and a Kismet image built from the integration tree's files on 2026-12-14. What changed after the bench is listed under *Changed since the bench*; the whole bench then ran again on the release build ([Re-run on the release build](#re-run-on-the-release-build-2026-12-15)). A HackRF played each test recording once into one RTL-SDR dongle (an R820T, a Blog V3 type) over a cable through 60 dB of attenuators; nothing was sent over the air. The recordings hold test identities only, every position in them near 0N 0E; the programs that made them are not in the repository.

| Preset | What reached Kismet |
|---|---|
| HFDL 8.9 MHz | 33 records (21 `hfdl`, 12 `hfdl_gs`): all 27 PDUs, at each of the file's three levels, the R820T by direct sampling on the Q branch |
| VHF ACARS | 108 of 108 messages, as 329 records, 221 of them copies on a neighbouring channel ([Frequencies and copies](#frequencies-and-copies)); none with a location |
| VDL2 | 480 of 480 frames; the four test aircraft's registrations learned |
| FLARM/OGN/ADS-L Europe 868 MHz | 809 of 810 records (540 `adsl`, 269 `flarm`); none of the senders the app must keep back |
| FLARM/OGN/ADS-L 916.2 MHz | 630 of 630 records (360 `adsl`, 270 `flarm`) |
| Inmarsat Aero 1545 MHz, with `--search 30000` | 215 of 215 messages; the file's 43 C-channel assignments counted on the phone, not sent |
| Iridium 1626 MHz | 152 ring alerts and 78 broadcasts; 10 of 10 ACARS messages, on their aircraft's ICAO device through the registration learned from VDL2; 4 satellites with their positions |
| UAT 978 MHz, again on librtlsdr 2.0.3 | 240 of 240 records (the file played twice) |
| Radiosondes, again on librtlsdr 2.0.3, 90 s | RS41 85, M20 85, iMet-4 83 and DFM 57 frames |

- **One device per aircraft.** Each test aircraft heard on several links was one device: `f00001` on ADS-L, VDL2 and SATCOM, `f00003` on FLARM, VDL2 and SATCOM, `f00004` on ADS-L, VDL2 and SATCOM.
- **Locations.** Only positions an aircraft reported directly (ADS-L) went into a device's reported location. An aircraft heard only on datalinks had none, and none of the aircraft in the bench kismetdb (VDL2, ACARS, HFDL, the FLARM band, Inmarsat Aero and Iridium ACARS) had the phone's position. The kismetdb holds no UAT aircraft and no sondes: the UAT and radiosonde rows of the table were counted in Kismet's devices and counters during their runs, and their locations were not checked on the bench. The bench Kismet still put the receiver's GPS on a UAT aircraft on R1 (`UCD_UPDATE_LOCATION`), the bug fixed after the bench; that a UAT aircraft gets the aircraft's position and not the phone's is checked by the replays of `tests/sdr_e2e.sh`, and was checked on the bench in the re-run below.
- **Nothing refused, nothing kept that must not be.** Kismet's counters of refused records stayed at 0. Of the JSON blocks of the kismetdb's 2,536 `data` rows (of the types in the table but `uat978` and the sondes'), none held message text, a TMSI, SBD data, pager text or the phone's position. (Each row's `lat` and `lon` columns hold the receiver's position, as for every packet Kismet logs: the phone's, for 2,524 of these rows.)
- **One bug found, and fixed.** On an R820T, librtlsdr reports an HF frequency as set while the tuner's PLL has not locked, so the HFDL preset heard nothing and gave no error. The app now samples HF on an R820T directly on the Q branch ([Android App](Android-App#hfdl)), and the native tests check that choice; the HFDL row above is from the fixed app.

**Changed since the bench**, checked by the unit, native and replay tests, and then on the bench in the re-run below:

- in Kismet: no receiver GPS on a UAT aircraft on R1; the JSON block of a packet the extension or the IRIDIUM phy does not take (in error, filtered, a duplicate) rewritten to only why, before the kismetdb can log it; an HFDL link restart clears the registration too; the IRIDIUM satellites' MACs moved to a namespace of their own (`02:53:…`, from `02:51:…`, which HFDL ground stations use), so a satellite's device on the bench had another MAC; a `uat978` record's block logged in the kismetdb with only the fields taken, and a refused one as refused;
- in the app's native code (`iqsrc.c`): HF direct sampling never on a Blog V4 or V4 Lite (known by its USB strings), and the gain and filter set again after a retune to or from direct sampling;
- in the app: a decoder that ends five times in a row within 10 s of its start, or whose options are refused, stops its source for good (no reconnect); Iridium's pending frames and partial activity sent before the source's SHUTDOWN when it is stopped from the phone; an HFDL check ended by a signal no longer taken for a refusal; the HFDL and Inmarsat Aero centre on the card; a decoder line the app fails on left out on Android too, where org.json's errors are checked exceptions; kr-aero's unknown lines logged by their length only;
- in the build: FFTW's NEON patch applied in a git checkout too (CI's build had skipped it), the native programs built without the build machine's paths, and iridium-sniffer built without the build machine's libacars or libzmq (an iridium-sniffer with libacars refuses `--kr-json`).

#### Re-run on the release build, 2026-12-15

The same bench ran again with every change above: the APK (a debug build) and the Kismet image were both built from this release's source in its final check. Every row of the table was repeated, with the same chain and settings:

| Preset | What reached Kismet |
|---|---|
| HFDL 8.9 MHz | 33 records (21 `hfdl`, 12 `hfdl_gs`): all 27 PDUs, the R820T by direct sampling on the Q branch |
| VHF ACARS | 108 of 108 messages (339 records, 231 of them copies) |
| VDL2 | 480 of 480 frames; the four registrations learned |
| FLARM/OGN/ADS-L Europe 868 MHz | 810 of 810 records (540 `adsl`, 270 `flarm`); none of the senders the app must keep back |
| FLARM/OGN/ADS-L 916.2 MHz | 630 of 630 records (360 `adsl`, 270 `flarm`) |
| Inmarsat Aero 1545 MHz, with `--search 30000` | 215 of 215 messages |
| Iridium 1626 MHz | 153 ring alerts and 78 broadcasts; 9 of 10 ACARS messages, on their aircraft's ICAO device; 4 satellites with their positions; the activity record sent when the source stopped |
| UAT 978 MHz | 240 of 240 records (the file played twice) |
| Radiosondes, 90 s | RS41 85, M20 85, iMet-4 83 and DFM 57 frames |

This time one Kismet and one kismetdb took every type, UAT included. No aircraft had the phone's position: the only devices of the ADSB phy with a location away from 0N 0E were the two HFDL ground stations, at their published locations. Kismet refused no record. None of the JSON blocks of the kismetdb's 2,781 `data` rows held message text, a TMSI, SBD data, pager text or the phone's position.

Not checked: real-world reception. There is no traffic of most of these links at the test site, so no real aircraft, satellite or sonde has been received by the app on them; nor HF on a Blog V4 or V4 Lite, as the bench dongle was a V3-type R820T.

## Limits

- **Where an aircraft is**: on `kismet-2026-10-R1`, the release this project builds, an aircraft's own position is its reported location. Its location is empty, except on an aircraft heard on 1090 MHz: R1's own ADSB phy puts the phone's position there, which the extension cannot change ([Where an aircraft is](#where-an-aircraft-is)).
- **`radiosonde_location` defaults to target** until its default is decided ([Why target is the default](#where-a-sonde-is-radiosonde_location)).
- **iMet-4 names are merged in memory only**: after a Kismet restart, a sonde whose name changed during the flight can get a second device.
- **Call signs.** The 1090 MHz path keeps a call sign's trailing spaces (`N123AB  `), UAT's is trimmed, so the name of an aircraft with a database record can change by its spaces from one link to the other.
- **The manufacturer** of a sonde's device is the decoder's name for its type, not the maker's name.
- **The caps count roughly.** `adsb_ext_max_devices` and `radiosonde_max_devices` are compared with the phy's device count, read while records are handled, so a few more devices than the cap can get in.
- **The ICAO database's cache** keeps every address ever looked up. The extension looks up only the ICAO addresses of the devices its cap lets in; a flood on 1090 MHz is Kismet's own matter.
- **The other links have not been received on the air.** Their records have reached a Kismet from the app on a phone only on a cabled bench, from test recordings ([The app on a cabled bench](#the-app-on-a-cabled-bench-2026-12-14)); real traffic may hold what the recordings do not.
- **HFDL link-id devices are not removed** when their logon ends: Kismet has no way for an extension to remove a device. One heard again after `adsb_ext_hfdl_link_expiry` starts afresh, but keeps its counts and first time; within that time, another aircraft given the same link id would land on it.
- **The pairing check knows only what the ICAO database knows.** A registration the database does not list can be paired with any non-US address a frame names, until the map forgets the pair.
- **The registration map is learned from the air** and kept in memory only: after a restart, ACARS and Iridium records go on registration devices until a VDL2, Aero or HFDL record pairs them again. A registration device made before its pair stays a device of its own, with `now_icao` pointing at the aircraft; Kismet cannot merge two devices.
- **ADS-L manufacturer addresses** share one sub-namespace, whatever the manufacturer: two manufacturers' equal addresses would be one device.
- **Record types nothing takes** are logged in the kismetdb as they came: only this extension's and the IRIDIUM phy's types are cut down to what their contracts keep.
- **FLARM, OGN and ADS-L in the app.** Tested on a PC build of the decoder, with synthetic recordings and packet fixtures, and on the phone with the same kind of recordings over a cable: no real FLARM, OGN or ADS-L device has been received, so the bit order and field positions of real devices are unchecked (FLARM's clear header is taken from SoftRF's reading of it, not from FLARM's own description). OGN is not decoded in the APK (no LDPC table). ADS-L's O-band high data rate and its FEC packets are not decoded.

## See also

- [Android App](Android-App): the presets and the dongle's card
- `tests/sdr/uat978.jsonl` and `tests/sdr/radiosonde.jsonl`: example records of every field the app sends; `airband.jsonl`, `hfdl.jsonl`, `flarm.jsonl`, `aero.jsonl` and `iridium.jsonl` those of the other links, with their `_hostile.jsonl`; `aircraft_links.jsonl` the records the tests use across links
- [Kismet Configuration](Kismet-Configuration#aircraft-and-radiosondes): the eight settings
- [Development and Testing](Development-and-Testing#the-aircraft-and-radiosonde-tests): the replay tool and the tests
- [JSON Contracts](JSON-Contracts): every RTL-SDR record type the app sends, field by field
- [Remote Capture](Remote-Capture): how a remote source reaches Kismet
- [ITS-G5 Capture](ITS-G5-Capture): the other phy this project adds, which places its devices at the receiver
