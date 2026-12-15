This page covers receiving ITS-G5, the V2X radio that vehicles and roadside units in Europe use, with an ESP32-C5 board: what it receives and what it cannot, the channels, what Kismet's ITSG5 phy makes of the frames, what goes into the kismetdb log, how to try it with no traffic around, what this project does with Release 2 (IEEE 802.11bd), and what has not been proven yet. It is for anyone running an ITS-G5 source, or thinking of one.

> **Warning:** ITS-G5 is receive only. The board never transmits in this mode, and nothing in this project sends at 5.9 GHz: the band is reserved for ITS equipment, and the board is approved for none of it. V2X messages say where a vehicle is, how fast it goes and where it is heading, so recording them can be against the law where you are. Only capture where you are authorised to.

> **Note:** Shown on hardware only over a cable. 802.11p reception on the ESP32-C5 rests on two undocumented functions of Espressif's PHY library. On a cabled bench on 2026-11-24 a board with this project's firmware received 802.11p frames on channel 180 from a signal generator, 996 of 1200 byte for byte ([Guide: Cabled RF Test](Guide-Cabled-RF-Test#3-level-budget)), but no board has received an ITS-G5 frame over the air yet: there is no ITS-G5 traffic where it has been tested. What this page says about Kismet was checked with the fake board and with recorded captures. See [Limits](#limits).

## At a glance

| | |
|---|---|
| What it is | ITS-G5 (ETSI EN 302 663): IEEE 802.11p, OFDM on 10 MHz channels at 5.9 GHz |
| Channels | the even ones from 172 to 184 (5860–5920 MHz); 180, the control channel, by default |
| Decoded | GeoNetworking and BTP, signed (IEEE 1609.2, ETSI TS 103 097) or not; the contents of CAMs and DENMs; SPATEM, MAPEM, IVIM, CPM and VAM counted per station |
| From the board | link type 147 (`LINKTYPE_USER0`), holding the same 16-byte radiotap header and 802.11 frame as Wi-Fi |
| To Kismet | link type 127 (radiotap), the record unchanged |
| Kismet phy | `ITSG5`, which this project adds to Kismet; `IEEE802.11` keeps the frames as well, by default |
| Start channel | 180 (5900 MHz) |
| Boards | ESP32-C5 with current firmware; the ESP32-S3 has no 5 GHz radio and refuses the mode |
| Release 2 (802.11bd) | its 802.11p-format frames decoded as any others, and their stations marked as Release 2 ones; NGV-format packets never decoded, only counted, by an experimental detector that is off by default ([Release 2](#release-2-ieee-80211bd-ngv)) |
| Transmits | never |
| Received so far | over a cable, 802.11p frames from a signal generator (2026-11-24); on the air, nothing |

## What it receives, and what it cannot

An ITS-G5 station sends 802.11 data frames outside any network (OCB, "outside the context of a BSS"), to the broadcast address, holding GeoNetworking (ethertype `0x8947`), then BTP, then an ITS message, usually signed. The messages the ITSG5 phy knows by name, and counts for each station:

| Message | What it says |
|---|---|
| CAM | Where the station is, its heading, speed and size, sent 1 to 10 times a second |
| DENM | A warning: an accident, a stationary vehicle, roadworks, and so on, with its cause |
| SPATEM, MAPEM | Traffic light phases, and the junction they belong to |
| IVIM | Road signs, sent to vehicles |
| CPM | Objects a station has seen with its sensors |
| VAM | Where a vulnerable road user, such as a pedestrian or a cyclist, is |

The phy decodes a CAM's station type, position, altitude, heading, speed, length, width and vehicle role, in CAMs of protocol version 1 and 2 alike (they differ in the width of the curvature, which the decoder reads by the version), and a DENM's cause. Every packet adds what its GeoNetworking headers carry: the sender's GeoNetworking address and position, the header type (`SHB`, `TSB`, `GBC` ...), and the hop counts.

**Where there is traffic.** On European roads: cars with ITS-G5 built in, mostly Volkswagen models with Car2X, fitted since the Golf 8; roadside units at junctions and along motorways where a country runs C-ITS; and roadworks warning trailers, which send DENMs about the works ahead. Elsewhere there is little or none.

**What it cannot receive:**

- **802.11bd (NGV) packets.** ITS-G5 Release 2 adds a packet format whose data the ESP32-C5 cannot decode with any firmware. The 802.11p-format frames that Release 2 stations also send are received like any others; NGV-format packets can at most be counted ([Release 2](#release-2-ieee-80211bd-ngv)).
- **C-V2X**: LTE-V2X and 5G NR-V2X, which stations send to each other over the 3GPP sidelink (the PC5 interface). They are cellular radios, not 802.11, and no 802.11 receiver can decode them, on any channel. ITS-G5 Release 2 is not C-V2X: it is 802.11bd, an amendment of 802.11. C-V2X is out of this project's scope.
- **802.11p that carries no GeoNetworking**, such as the WAVE short messages of the older US DSRC. The ITSG5 phy decodes GeoNetworking only; such frames would stay plain 802.11 data in Kismet. The fake board sends one station like that, and the tests check that it stays out of the ITSG5 phy.
- **What a signature proves.** The phy reads who signed a packet, but does not check the signature.

## What you need

- **An ESP32-C5 board.** ITS-G5 mode is the C5's Wi-Fi radio retuned to 5.9 GHz. The same firmware also builds for the ESP32-S3, which has no 5 GHz radio: an S3 refuses the mode, logs `ITS-G5 (802.11p) is not supported on this chip; it has no 5 GHz radio` on its UART0, and stays on the radio it was on.
- **Firmware with the ITS-G5 mode**, built from the current `firmware/`. Older firmware, the `v0.1.0` release's included, ignores `MODE ITS` and goes on sending in the link type of the radio it is on, Wi-Fi's as a rule. Either way the helpers never say `capturing` and tell you why ([Troubleshooting](Troubleshooting#an-its-g5-source-never-captures-its-firmware-has-no-v2x-its-g5-mode)). [Flashing the Firmware](Flashing-the-Firmware) has the ways to flash it; the [Android app](Android-App) bundles the firmware it was built with.
- **A Kismet with the ITSG5 phy**: built with this project's current `add-to-kismet.sh` ([Building Kismet with ESP32-C5 Support](Building-Kismet-with-ESP32-C5-Support)), or the Docker image built from the current files. The published `0.2.0` and later images (`0.3.0`, `latest`) have both; the `v0.1.0` images, and a Kismet built with an earlier script, have neither the phy nor a helper that knows the mode.
- **A GPS for Kismet**, if you want to know where stations were heard. Every V2X device is placed where the receiver was, as any device is ([What Kismet shows](#what-kismet-shows)). The Android app sends the phone's position with every packet.
- **An antenna.** How well a board's Wi-Fi antenna does at 5.9 GHz, just above the 5 GHz Wi-Fi band, has not been measured.

## Start an ITS-G5 source

`its`, `v2x`, `itsg5` and `80211p` all name this radio, in any case, between `esp32c5` and the `-` or in `mode=`.

| Where the board is | Source definition |
|---|---|
| Linux, `/dev/ttyACM0` | `esp32c5its-ttyACM0` |
| The same, with `mode=` | `esp32c5-ttyACM0:mode=its` |
| Windows `COM14`, through the Python remote helper | `esp32c5its-COM14` |
| Linux, the only board plugged in | `esp32c5its` |

To start Kismet with one ITS-G5 source, run this and change `ttyACM0` to your board's port:

```bash
kismet -c esp32c5its-ttyACM0
```

To keep it across restarts, put it in `kismet_site.conf` ([Kismet Configuration](Kismet-Configuration)):

```ini
source=esp32c5its-ttyACM0:name=v2x,type=esp32c5
```

`type=esp32c5` skips Kismet's probe for the source's type, which now and then crashed Kismet at start at `cfe427074`, and does on plain R1 without `kismet/patches/` ([Source Definitions](Source-Definitions#probing-and-when-to-add-typeesp32c5)).

From a Windows PC to Kismet elsewhere, with the API key in `KISMET_CAP_APIKEY` ([Remote Capture](Remote-Capture)):

```powershell
python -m esp32c5_kismet.remote --connect 192.168.1.50:2501 --source esp32c5its-COM14
```

- **Docker:** `ESP32C5_MODE=its` puts every board the container finds on ITS-G5, or name each source in `KISMET_SOURCES`, such as `esp32c5-ttyACM0:mode=its,type=esp32c5` ([Docker Reference](Docker-Reference)). The image gives the boards it finds `type=esp32c5` by itself.
- **The Android app:** the **V2X** chip on the board's card ([Android App](Android-App#v2x)), and under it the chips *Off*, *Candidates* and *All* of the NGV detector below.
- **The 802.11bd (NGV) detector**, experimental and off by default: `ngv=on` in the definition, such as `esp32c5its-ttyACM0:ngv=on,type=esp32c5` ([The NGV detector](#the-ngv-detector-experimental)).

The first time, the helper sends the board `MODE ITS`, and the board stores the mode and reboots into it. Kismet's messages then say `v2x capturing (its)` for a source named `v2x`. On UART0 ([Firmware Protocol](Firmware-Protocol#uart0-log)) the board logs `802.11p on, channel 180 (5900 MHz), receive only`, and then a status line every 10 s that starts `ITS-G5 ch 180 of 1`. The source's UUID is `E5C50004-0000-0000-0000-<MAC>`: digit 4 is ITS-G5 ([Source Definitions](Source-Definitions#what-kismet-shows-for-a-source)).

## Channels

| Channel | MHz | |
|---|---|---|
| 172 | 5860 | |
| 174 | 5870 | |
| 176 | 5880 | |
| 178 | 5890 | |
| 180 | 5900 | the control channel, where the CAMs are sent |
| 182 | 5910 | |
| 184 | 5920 | |

Each is 10 MHz wide, at 5000 + 5 × channel MHz. Wi-Fi's channels 173 and 177 lie between them, so a channel number means nothing without the radio. A `channel=` that is not one of the seven is refused before the port is touched. For `kismet -c esp32c5its-ttyACM0:channel=173`, Kismet shows only `Unable to find driver for 'esp32c5its-ttyACM0:channel=173'`; with `type=esp32c5` added to the definition it shows the reason, `esp32c5its-ttyACM0: channel=173 is not a channel the board can tune to in its mode`. The Python remote helper prints that reason and exits with status 2 ([Channel Control](Channel-Control#locking-a-source-on-one-channel)).

**The source offers Kismet one channel**: 180, or the one `channel=` names. Nearly all the traffic is on 180, and a source that hopped all seven would spend six turns in seven away from it. So, unlike the other radios:

- **The source does not hop by default.** Kismet still reports it as hopping, over its list of one, but the board stays on 180.
- **`channel=` alone keeps the source on that channel**, with no `channel_hop=false`. `esp32c5its-ttyACM0:channel=176` stays on 176: Kismet is offered 176 alone, and every `START` tells the board 176. The board boots on 180, though, and may still hear 180 in the first moments after each start, so a few frames from 180, labelled 180, can come in then.
- **To hop, give Kismet the channels**: `esp32c5its-ttyACM0:channels="176,180"` hops 176 and 180 at Kismet's rate. Hopping on the radio has not been tried on hardware (see [Limits](#limits)).
- **A channel set from the web UI or the REST API** to any of the seven is taken: a set to 184 moves the source there and it stays. Any other channel is refused, as on the other radios: `<name> cannot tune to channel 36 in its mode`, the call answers HTTP 200, and the capture goes on where it was ([Channel Control](Channel-Control#its-g5-one-channel-by-default)).

**The board is told its channel only when it changes.** Kismet hops a one-channel list five times a second, and every `CHANNELS` may make the firmware retune and recalibrate its radio, time in which it may hear nothing. So the C helper, the Python remote helper and the Android app do not send the board the channel it was last told. `START` always carries the channel, and after a write that failed, a lost sync or a reconnect the next hop goes out again. The firmware passes over a `CHANNELS` for the one channel it is already locked on, without a log line. In the tests the fake board received `CHANNELS 180` once per run, with `START`.

## What Kismet shows

At start, Kismet logs `Registered PHY handler 'ITSG5'` among its phys (as ID 11 at `cfe427074`, the commit the project built before; R1 registers five more phys of its own ahead of it, so by the order in its source the ID there is 16).

### Devices

The ITSG5 phy makes one device for each transmitter, by its 802.11 address (address 2):

| Device type | Stations |
|---|---|
| `V2X Vehicle` | the station types from cyclist to light VRU vehicle (moped, motorcycle, passenger car, bus, trucks, trailer, special vehicle, tram), and agricultural |
| `V2X RSU` | roadside units |
| `V2X Station` | any other, or a station whose type is not known yet |

- **Name:** the station type and the station ID in hex, as an ITS station is known: `passengerCar 0012D687` for station 1234567. Kismet's log says `Detected new ITS-G5 (V2X) station 02:1A:2B:3C:4D:5E, station ID 1234567`.
- **Location:** where the receiver was when it heard the station: Kismet's GPS, or the phone's from the Android app. It is never the position the station reports, and neither are the packets' positions, so a map of where stations were heard from, or any tool that reads a packet's position as the receiver's, stays right. What the station says about its own position is in the device's `itsg5.device` record, below.
- **Channel and frequency:** `180` and 5900 MHz (5900000 kHz), or the channel the source is on; the signal is the board's, in dBm.
- **A station heard by two sources** counts its packets once; the second source adds to its "seen by" and its signal. `kismet_e2e.sh` checks this with one pcap replayed by two sources at once.
- **A new pseudonym is a new device.** A station changes its MAC, its station ID and its certificate together from time to time, for privacy, and Kismet sees a new station each time.

By default the IEEE802.11 phy keeps a device of each station as well, a **Wi-Fi Client** with packet counts and nothing more: see [itsg5_hide_dot11](#itsg5_hide_dot11) below. That device, like the Wi-Fi device of a station whose frames are not GeoNetworking, has no channel, frequency (`kismet.device.base.frequency` is 0), signal or location. Kismet's 802.11 phy records those for a data frame only through its BSSID, or for a frame sent to an access point, and an ITS-G5 frame has the broadcast BSSID and neither DS bit set. The ITSG5 device has them, and so does every packet in the kismetdb.

### The itsg5.device record

Every ITSG5 device has an `itsg5.device` record with what the station says about itself. The fields, as the REST API names them:

| Field | What it holds |
|---|---|
| `itsg5.device.station_id`, `has_station_id` | The ITS station ID from the messages' header, and whether one was seen |
| `itsg5.device.station_type`, `station_type_name` | The station type (ETSI TS 102 894-2), such as 5 and `passengerCar`, or 15 and `roadSideUnit`, from its CAMs, or else from its GeoNetworking address |
| `itsg5.device.gn_address` | The GeoNetworking address, in hex: a manual flag, the station type and the MAC |
| `itsg5.device.mobile` | The GeoNetworking mobility flag: the station moves |
| `itsg5.device.reported_lat`, `reported_lon`, `reported_alt` | Where the station says it is, from the newest of its packets that gave a position: a CAM's reference position, or else that packet's GeoNetworking position vector (a DENM's, a beacon's ...); the altitude, in m, from the newest CAM that gave one |
| `itsg5.device.reported_speed`, `reported_heading` | Its speed in m/s and its heading in degrees from north, each from the newest of its packets that gave one: a CAM's, or else that packet's GeoNetworking position vector's, when it has a valid position |
| `itsg5.device.reported_time` | When it last reported a position; 0 for none yet |
| `itsg5.device.reported_heading_time` | When it last reported a heading; 0 for none yet, and then `reported_heading`'s 0 is no heading, not north. Before `reported_time`, the last position came with none, and `reported_heading` is an earlier one |
| `itsg5.device.reported_heading_known` | Whether `reported_heading` is the station's heading now: 1 when it came with the last reported position, or after it; 0 when that position came with none, or no heading was ever given. Told to the microsecond, so it also decides between a heading and a position in the same second, which the two times above cannot. The web UI shows a heading only when this is 1 |
| `itsg5.device.vehicle_length`, `vehicle_width`, `vehicle_role` | From its CAMs: the size in m (0 when unknown) and the role, such as `default`, `publicTransport`, `rescue` or `emergency` |
| `itsg5.device.cam_packets`, `denm_packets`, `spatem_packets`, `mapem_packets`, `ivim_packets`, `cpm_packets`, `vam_packets`, `other_packets` | Packets per message; `other` counts any other message and packets with none, such as beacons |
| `itsg5.device.last_message`, `last_message_time`, `last_header_type` | The last packet's message (`CAM`, `DENM` ...), its time and its GeoNetworking header type (`SHB`, `TSB`, `GBC` ...) |
| `itsg5.device.denm_cause`, `denm_sub_cause`, `denm_cause_name`, `denm_time` | The last DENM's cause, such as 94/0 `stationaryVehicle`, and when it came |
| `itsg5.device.secured`, `secured_packets` | Whether the last packet was signed, and how many were |
| `itsg5.device.its_aid` | The ITS-AID of the last signed packet: 36 for a CAM, 37 for a DENM |
| `itsg5.device.signer`, `signer_id` | Who signed the last signed packet, `digest`, `certificate` or `self`, and the certificate's HashedId8 in hex |
| `itsg5.device.forwarded`, `forwarded_packets` | Packets this station sent on for others |
| `itsg5.device.ngv_capable` | 1 for a Release 2 (802.11bd, NGV) station: Duration/ID 2 in a group-addressed 802.11p-format frame, in LLC/SNAP or EPD framing. Once 1, it stays 1 ([the rule](#release-2-stations-the-durationid-rule)) |
| `itsg5.device.ngv_dur2_packets`, `ngv_dur0_packets`, `ngv_dur_other_packets` | Its group-addressed packets, in either framing, with Duration/ID 2 (an NGV station's value), with 0 (an 802.11p station's), and with any other value |
| `itsg5.device.ngv_epd_packets` | Its packets in EPD framing. No sign of a Release 2 station by itself ([EPD framing](#epd-framing)) |
| `itsg5.device.ngv_last_duration` | The Duration/ID of its newest group-addressed packet |
| `itsg5.device.ngv_first_time`, `ngv_last_time` | When it first and last showed that it is an NGV station; 0 for never |

- **Signers.** A station mostly sends the HashedId8 of its certificate (`digest`) in place of the certificate. When it sends the certificate itself, the phy works the HashedId8 out from it, the last 8 bytes of its SHA-256 hash, so both forms give the same ID; a certificate issued with SHA-384 gets none.
- **Forwarded packets.** A packet counts as forwarded when a multi-hop GeoNetworking packet's remaining hop limit is below its maximum. Single-hop broadcasts and beacons never count. A forwarded packet's station ID, position, signer and DENM cause belong to the station that first sent it, so they are left out, unless its GeoNetworking address is the transmitter's own.
- **Packets out of order.** Kismet's packet threads can finish a station's packets out of order, most of all in a replay at full speed (`realtime=false`). The last message, with its time, its header type and whether it was signed or forwarded; the position; the altitude; the speed; the heading; the signer and ITS-AID; and the last DENM are each taken only from a packet no older than the one they came from. An older packet is still counted, but does not change them.

To list the V2X devices with their records over the REST API (change the address and the login to yours):

```bash
curl -s -u admin:PASSWORD http://192.168.1.50:2501/devices/views/phy-ITSG5/devices.json
```

### The web UI

The ITSG5 phy brings its own module for Kismet's web UI:

- **The device list** shows each V2X device with an icon for its station type: a car, bus, truck, motorcycle, bicycle, pedestrian or roadside unit. The station ID is searchable. A row highlight, *V2X (ITS-G5) station*, is there to switch on in the web UI's settings.
- **The device details** have a **V2X (ITS-G5)** section with the fields above: the station ID in decimal and hex, the station type, the reported position with a link to OpenStreetMap, the speed, heading and size, the message counts, the signer and certificate, and the last DENM's cause. Its **Release 2 (802.11bd)** group says whether the station is a Release 2 one, and why ([Release 2 stations](#release-2-stations-the-durationid-rule)).
- **The V2X tab** has a map of where the stations say they are, their reported positions, next to a table of the stations: the station ID (or the MAC address of a station without one, or, whole, the name you gave its device), type, speed in km/h, heading, last message, packets and **Rel. 2**, `yes` for a Release 2 station. Under the table, the **802.11bd (NGV) activity** panel shows what the [NGV detector](#in-the-web-ui) found. The text columns sort as text, and the browser's own tooltip over a Station, Type or Last cell shows all of its text. A marker's popup has the device's whole name, its type, speed and heading, and `Last: <message>, <time>`, the last message and its time, with `Position at <time>` below when the position is older, as when the station's packets since gave none. A moving station is an arrow along its heading when it gave one with its last reported position, or since (`reported_heading_known`), and any other station the icon of its kind; a heading not known is left out of the table and the marker's popup. It shows the stations heard in the last 10 minutes by Kismet's clock, and says how many there are and how many reported a position. A station that drops out of the window drops off the map. When there are none, as with a pcap replayed with its own times or a receiver that has heard nothing since, it shows the stations heard in the 10 minutes up to the last one heard instead, dimmed on the map, and says when that was: `None heard in the last 10 minutes. <n> V2X station(s) heard in the 10 minutes up to <time>, when the last was heard, <m> with a reported position`. A packet from a remote source takes the time it reached Kismet, unless the source keeps its own times, with `timestamp=false` in its definition (or by default, with Kismet's `override_remote_timestamp=false`) ([Remote Capture](Remote-Capture#start-up-time-latency-and-timestamps)). One from a board plugged into the Kismet machine has the board's time: that machine's time at the source's last `START`, which the helper sends when it opens the board or gets back in step with it, run on by the board's own clock. When that machine's clock is set after that, such as a Raspberry Pi's without a real-time clock that gets its time from NTP or GPS after Kismet started, the helper moves the board's packet times by the same step, and says so once in Kismet's messages ([How It Works](How-It-Works#the-boards-clock)); the helpers of `v0.1.0` leave them off by the step until the source is opened again. The board's own clock can still drift from that machine's, by up to about a second a day while the source stays open. Packets whose times are off keep their stations on longer (ahead of Kismet's clock) or drop them sooner (behind it). A click on a row shows its station on the map, and a click on a marker selects its row.

> **Note:** The map's tiles come from the OpenStreetMap servers: your browser connects to them, and the area it asks for says where the stations, and so the receiver, are. The tab asks before it loads them, and offers *Don't warn me again*. Kismet ships the map library (Leaflet) itself.

The module has been looked at only in headless Microsoft Edge, in Kismet's own web UI, fed by the fake board and by pcap files, with every request for the map's tiles blocked. The V2X tab, opened by a click or remembered from the last visit, showed its table and summary. After **Show the map**, the map, grey without its tiles, had a marker for each station with a reported position, an arrow or an icon as above, with its popup; a click on a row centred its station and opened the popup, a click on a marker selected its row, and the stations of a replay were dimmed. The device details showed the **V2X (ITS-G5)** section. The table's sort by station with a station ID of digits alone in the first row, names given to devices with HTML characters in them, the cells' tooltips and the popups' times were checked the same way. So were the **Rel. 2** column and the **Release 2 (802.11bd)** rows, and the NGV activity panel in each of its states, in the dark and the light theme. Apart from the blocked tiles, the browser's console showed no error. It has not been looked at with the tiles loaded, or with stations a board heard.

### itsg5_hide_dot11

The 802.11 phy, dot11, takes ITS-G5 frames for what they also are, 802.11 data frames, and makes a bare Wi-Fi Client of each station. The ITSG5 phy runs after it and, by default, leaves its work as it is. One option in `kismet_site.conf` decides:

| | `itsg5_hide_dot11=false` (the default) | `itsg5_hide_dot11=true` |
|---|---|---|
| Devices per station | an ITSG5 device, and a Wi-Fi Client under IEEE802.11 | the ITSG5 device only |
| Packets count as | IEEE802.11's | ITSG5's |
| kismetdb `packets` rows | phy `IEEE802.11`, tagged `ITSG5` | phy `ITSG5`, tagged `ITSG5` |
| Frames that are not GeoNetworking | dot11's, as always | dot11's, as always |

```ini
itsg5_hide_dot11=true
```

Kismet then logs at start: `ITS-G5 (V2X) frames are taken from the IEEE802.11 phy (itsg5_hide_dot11): their stations are V2X devices only, and their packets are logged as ITSG5`. `dot11_ap_only_survey=true`, which makes dot11 keep access points only, does the same, since dot11 would then keep none of the stations and filter their frames out; Kismet says so at start. `itsg5_hide_dot11=true` and `dot11_ap_only_survey=true` are each a case of `tests/kismet_e2e.sh`, through the C helper (cases 15 and 14). `itsg5_hide_dot11` was also run both ways through the Python remote helper and with recorded captures, by the project's review harness, which is not in the repository. See [Kismet Configuration](Kismet-Configuration#its-g5-v2x).

## kismetdb records

| Table | What an ITS-G5 packet leaves there |
|---|---|
| `packets` | One row per packet: link type 127, frequency 5900000 (kHz), the signal, and `lat`/`lon` where the receiver was. The phy is `IEEE802.11` or `ITSG5` as the table above says, and the tags hold `ITSG5`. Unlike 802.15.4 and BTLE packets, these keep their frequency. |
| `data` | One row of type `ITSG5` per packet, with the fields decoded from it as JSON in its `json` column, and the receiver's position and the signal in its own columns |
| `devices` | Each ITSG5 device, with its `itsg5.device` record |

An NGV PPDU that the [NGV detector](#in-the-kismetdb) found has rows of its own: a `packets` row with no addresses, and a `data` row of type `ITSG5NGV`.

The keys of the JSON in a `data` row, when the packet has them:

| Keys | From |
|---|---|
| `transmitter`, `secured`, `duration_id`, `group`, `framing` | every packet: `duration_id` is the MAC header's Duration/ID, `group` is true for a group-addressed frame, and `framing` is `llc_snap` or `epd` ([Release 2](#release-2-ieee-80211bd-ngv)) |
| `header_type`, `mobile`, `rhl`, `mhl`, `forwarded` | the GeoNetworking common header |
| `gn_station_type`, `gn_mid`, `gn_lat`, `gn_lon`, `gn_speed`, `gn_heading` | the sender's GeoNetworking position vector |
| `btp_port`, `message`, `station_id` | BTP and the ITS message's header |
| `its_aid`, `signer_id` | a signed packet |
| `station_type`, `reported_lat`, `reported_lon`, `reported_alt`, `reported_heading`, `reported_speed` | a CAM |
| `cause`, `sub_cause`, `event_lat`, `event_lon` | a DENM: why, and where the event is |
| `truncated` | a packet cut short |

A position that is unavailable, out of range or 0, 0 is left out, and with a `gn_` position its speed and heading too; a `gn_heading` over 360 degrees, which no heading is, is left out as well. Every position in the JSON is the station's own, and named so (`gn_`, `reported_`, `event_`); the row's `lat` and `lon` are the receiver's, as in the `packets` table. For example, from the repository's directory with a log in it:

```bash
sqlite3 Kismet-*.kismet "SELECT ts_sec, devmac, lat, lon, json FROM data WHERE type = 'ITSG5' LIMIT 5"
```

The `data` rows take nearly twice the space of the frames themselves. `itsg5_log_data=false` in `kismet_site.conf` leaves them out; the packets are still logged.

To open the frames in Wireshark, export them as for Wi-Fi ([Exporting to Wireshark](Guide-Exporting-to-Wireshark)): they are radiotap, link type 127. Wireshark decodes them as GeoNetworking, BTP and the ITS messages.

## Trying it with no traffic

There is no ITS-G5 traffic in most places, so the project tests it three ways without a station on the air.

### The fake board

`tools/fake_board.py` has an ITS-G5 mode ([Development and Testing](Development-and-Testing#the-fake-board)). On channel 180 it sends three stations, and on 176 a fourth:

| Station | Channel | What it sends | What Kismet shows |
|---|---|---|---|
| `02:1A:2B:3C:4D:5E` | 180 | CAMs and DENMs, unsigned, from station 1234567, a passenger car, with Duration/ID 0 | A `V2X Vehicle`, reporting 32.0853, 34.7818, 13.89 m/s (50 km/h) and heading 90, with the DENM cause `stationaryVehicle` (94/0). Its DENMs carry the CAM's speed in their GeoNetworking position vector, so the car keeps 50 km/h whichever of the two came last. Not a Release 2 station |
| `FE:38:4C:E0:B8:90` | 180 | Signed CAMs (a test vector of the vanetza ITS stack), with Duration/ID 2, as an 802.11bd station sends them | A `V2X Vehicle`, station 1289795728, ITS-AID 36, signed by certificate `127cff384ce0b890`, reporting 52.462597, 10.722045. A Release 2 station: `Rel. 2` yes |
| `02:E5:C5:00:00:B4` | 180 | Frames whose GeoNetworking version no station sends | No ITSG5 device: a Wi-Fi device under IEEE802.11 only |
| `02:E5:C5:00:00:B0` | 176 | CAMs from station `0xE5C500B0` | A `V2X Vehicle`, once the source is on 176 |

Run it, and give it to Kismet as an ITS-G5 source:

```bash
python3 tools/fake_board.py /tmp/esp32c5-fake
kismet -c esp32c5:device=/tmp/esp32c5-fake,mode=its
```

It boots in Wi-Fi, and the helper switches it to ITS-G5 as it would a board. `--lacks ITS` makes it act as firmware without the mode, or as an ESP32-S3, for the messages under [Troubleshooting](Troubleshooting#an-its-g5-source-never-captures-its-firmware-has-no-v2x-its-g5-mode). With the NGV detector asked for, it also hears NGV PPDUs ([Trying the detector](#trying-the-detector)).

### The demo image

The Docker demo runs the fake board in ITS-G5 with `ESP32C5_DEMO=its` ([Try It Without Hardware](Try-It-Without-Hardware#switch-the-demo-radio)). The published demo images from `0.2.0` on (`demo`, `0.3.0-demo`) have it, and so does one built from the current files; the `v0.1.0` demo has no ITS-G5. To build it:

```bash
docker build -f docker/Dockerfile --target demo -t esp32c5-kismet:demo .
docker run --rm -p 127.0.0.1:2501:2501 -e KISMET_USER=demo -e KISMET_PASSWORD=demo -e ESP32C5_DEMO=its esp32c5-kismet:demo
```

The project's Docker smoke test runs the demo this way and checks that the ITSG5 phy decodes the fake stations; then once more with `ESP32C5_NGV=on`, and checks that the phy finds NGV PPDUs among the fake board's frames ([Trying the detector](#trying-the-detector)).

### Recorded captures

Kismet replays a pcap file as a source of its own, so a capture of real ITS-G5 traffic shows what Kismet makes of it. Write the file in radiotap (link type 127), as the board's frames reach Kismet; that is the form tested. Change the path to your file:

```bash
kismet -c /path/to/its-capture.pcap:name=replay,realtime=false,type=pcapfile
```

`type=pcapfile` opens the file with Kismet's pcap driver at once, without the probe that now and then crashed Kismet at start at `cfe427074` (and on R1 without `kismet/patches/`); without it, Kismet's probe finds the same driver. To see where Kismet places the devices, give it a GPS that stays put, in `kismet_site.conf`:

```ini
gps=virtual:name=receiver,lat=48.137,lon=11.575,alt=520
```

Four sample captures of ITS-G5 traffic, 105 frames from 25 stations (not in the repository), replayed this way gave exactly those 25 ITSG5 devices, every one at the virtual receiver's position. 299 comparisons in all (about 12 per station) with Wireshark's own decoding (`tshark` 4.6.9: packet counts, the count of each message, station IDs, signers, ITS-AIDs, DENM causes, channel and frequency) all agreed, with `itsg5_hide_dot11` off and on.

The decoder can also be run on a capture by itself, with no Kismet: `sh tests/c/run_its.sh capture.pcap` decodes every frame in it, cut at every byte and with bytes changed at random, and `--dump` prints a line for each frame to set beside `tshark`'s ([Development and Testing](Development-and-Testing#the-its-g5-decoder-test)).

## Release 2 (IEEE 802.11bd, NGV)

> **Note:** New, and not shown on hardware. Everything in this section was checked with the fake board, with pcap files and with test vectors from the project's own NGV signal generator. No NGV-format traffic has been found on any public road yet, and the project's test site has no ITS-G5 at all. See [What has been checked](#what-has-been-checked-and-what-has-not).

### What Release 2 is

ITS-G5 Release 2 is the next version of the radio. It is built on IEEE 802.11bd, which the IEEE calls NGV, Next Generation V2X: an amendment of 2022 that is now part of IEEE Std 802.11-2024, as clause 31 (the MAC) and clause 32 (the PHY). ETSI's access layer for it is EN 303 797 V2.1.1 (2024).

An NGV PPDU, the packet on the air:

- **begins with the 802.11p preamble**: the same L-STF, L-LTF and L-SIG. The L-SIG says 3 Mb/s and a length chosen so that a Release 1 station keeps quiet for the whole packet. On 20 MHz each 10 MHz half repeats it;
- **then has fields of its own**: RL-SIG (a repeat of the L-SIG), NGV-SIG, which says how the rest is sent, RNGV-SIG (a repeat of NGV-SIG), and NGV training fields;
- **codes its data with LDPC only**, on a new layout of 52 data subcarriers, with a midamble every 4, 8 or 16 symbols, so that the receiver can follow a channel that changes fast. Up to 256-QAM, on 10 MHz or, optionally, 20 MHz: two adjacent 10 MHz channels.

A Release 2 station must also be able to send the old format, which the standard calls NON_NGV_10: a plain 802.11p frame. ETSI makes the format a choice for each message, NGV by default. The Car 2 Car Communication Consortium's white paper on 802.11bd has stations send their Day-1 safety messages in 802.11p format only while they detect 802.11p stations around. Where there are none, Release 2 traffic is NGV-format.

### What this project does with it

| A Release 2 station sends | The ESP32-C5 | Kismet's ITSG5 phy |
|---|---|---|
| An 802.11p-format (NON_NGV_10) frame | Receives and decodes it as any 802.11p frame, on the channel it is tuned to | An ITSG5 device, as for any station. Its group-addressed frames carry Duration/ID 2, so it shows as a Release 2 station ([the rule](#release-2-stations-the-durationid-rule)) |
| An NGV-format packet, 10 or 20 MHz | Cannot decode it, with any firmware. Its receiver probably takes the start of the packet for a 3 Mb/s 802.11p frame whose checksum fails. With the experimental detector on, the board passes such frames on | Recognises the NGV PPDU by its first 7 octets, and counts it for the source and channel, with what its NGV-SIG says ([The NGV detector](#the-ngv-detector-experimental)). No device: the sender's address is in the part that cannot be decoded |
| An NGV-format frame, from a source that can decode one, such as a pcap from another receiver | Never delivers one: it cannot decode an NGV packet | Decodes it: its GeoNetworking packet comes after an EPD header ([EPD framing](#epd-framing)). Neither the framing nor the Duration/ID rule marks its station as a Release 2 one: the rule's value 2 is for 802.11p-format frames, and in an NGV-format one a group-addressed frame carries 0, as an 802.11p station's does. A pcap does not say which format a frame came in |

In short:

- **802.11p-format frames from Release 2 stations** are received and decoded today like any other, on the channel the board is tuned to, and their stations are marked as Release 2 ones.
- **NGV-format packets** begin with the same 802.11p preamble, so the board's receiver probably notices them. Their contents, with LDPC coding only, a new subcarrier layout and midambles, are beyond the ESP32-C5 whatever its firmware: its radio has no NGV receive format, its Wi-Fi driver advertises neither LDPC nor Doppler (midamble) reception, and Espressif's PHY library for it is byte for byte the same in ESP-IDF v5.5.5, v6.1 and v6.1.1. The detector can at best count such packets for each channel, and only if the radio passes on what it made of them, which is not known yet.
- **Decoding NGV** would need a software-defined radio and a receiver written for it, which this project does not have.
- **No NGV traffic** has been found anywhere to try any of this on, and no ITS-G5 at all where the project is tested.
- **LTE-V2X and 5G NR-V2X**: no. They are cellular sidelinks, out of scope ([above](#what-it-receives-and-what-it-cannot)).

As of November 2026 we know of no other open-source receiver tool that marks 802.11bd stations or NGV PPDUs in what it captures; the open 802.11bd code we found simulates the standard (in MATLAB, ns-3, Veins or INET) or sets up 802.11p drivers for 802.11bd-like operation.

### Release 2 stations: the Duration/ID rule

IEEE 802.11-2024 clause 31.2.1 has an NGV station tell other NGV stations what it is in the Duration/ID field of the 802.11p-format (non-NGV) frames it sends. In a group-addressed frame that value is 2. An 802.11p station has a TXOP limit of 0 (clause 10.23.2.9), so each group-addressed frame it sends ends its TXOP, and carries 0 there (clause 9.2.5). The rule covers 802.11p-format frames only: in an NGV-format frame an NGV station sets the field as clause 9.2.5 says, which is 0 for a group-addressed frame too. The ITSG5 phy cannot tell from a frame which format it came in, and applies the rule to each frame it decodes whose FCS is good and that is not a duplicate:

| Frame | Counted in | Marks the station as a Release 2 one |
|---|---|---|
| Group-addressed (the group bit of the receiver address set), Duration/ID 2 | `ngv_dur2_packets` | yes |
| Group-addressed, Duration/ID 0 | `ngv_dur0_packets` | no: an 802.11p station's value, and an NGV station's in an NGV-format frame |
| Group-addressed, any other Duration/ID | `ngv_dur_other_packets` | no |
| Individually addressed | nothing | no |
| EPD framing, any address, besides the row above that applies | `ngv_epd_packets` | no, by itself ([EPD framing](#epd-framing)) |

- **Once a Release 2 station, always one.** A later frame with 0 does not clear `ngv_capable`; the counts show the mix.
- **The whole field counts**: 0x8002 is not 2.
- **Not used**: clause 31.2.1's other two signs, an Ack with Duration/ID 2, and an individually addressed frame whose Duration/ID is 4 µs plus SIFS plus the time of the Ack that answers it. An Ack names no sender, and the second value depends on the Ack's rate.
- **Repeated copies.** An NGV station may send a group-addressed frame several times, SIFS apart (NON_NGV_10 repetition, clause 31.2.4), and the Duration/ID of those copies follows other rules. A copy that is the same frame again is a duplicate to Kismet, and is counted once. A copy with another Duration/ID counts as other.
- **GeoNetworking frames only**: the frames the ITSG5 phy decodes. Other 802.11p frames stay with the IEEE802.11 phy, as always.
- **Only 802.11p-format frames can mark a station.** An ESP32-C5 delivers no other kind, so for its sources a station with Duration/ID 0 alone is an 802.11p station. A source that also decodes NGV-format frames, such as a pcap from an NGV receiver, can deliver a Release 2 station's NGV-format frames, with 0: that station is marked only if it also sends 802.11p-format frames.
- **No false Release 2 in the sample captures.** Every one of the 105 frames of the four sample captures of ITS-G5 traffic is group-addressed with Duration/ID 0. No capture of a real Release 2 station exists: the rule was checked with the generator's frames, in which two NGV stations send 2 and an 802.11p station sends 0.

In the web UI:

- **The Rel. 2 column** of the V2X tab's table: `yes` for a Release 2 station, empty for any other. Its header's tooltip says what it means, and each cell's tooltip has the line below.
- **The device details**, in the **V2X (ITS-G5)** section, have a **Release 2 (802.11bd)** group. **NGV capable** shows the first of these that applies, such as `Yes: Duration/ID 2 in 12 group-addressed frames; also Duration/ID 0 in 3`:

  | Shown | When |
  |---|---|
  | `Yes: Duration/ID 2 in <n> group-addressed frames`, with `; also Duration/ID 0 in <m>` when there are any | Duration/ID 2 seen |
  | `No sign: Duration/ID 0 in <m> group-addressed frames (an 802.11p station's value; an NGV station's too in an NGV-format frame)` | only 0 seen |
  | `Unknown: no group-addressed frames with Duration/ID 0 or 2 yet` | only other values |
  | `Unknown: no group-addressed frames yet` | none |

  **EPD frames** (`<n> frames in EPD framing`) and **Other Duration/ID** (`<n> frames (last <x>)`, with the Duration/ID of the newest group-addressed frame) show when there were any. **First NGV sign** and **Last NGV sign** are the times of a Release 2 station's first and last sign.

The fields are in the [itsg5.device record](#the-itsg5device-record), and each packet's `data` row has its `duration_id`, `group` and `framing` ([kismetdb records](#kismetdb-records)).

### EPD framing

A frame in EPD framing carries its GeoNetworking packet right after the MAC header: EtherType 0x8947 with no LLC/SNAP header in front, which is called EtherType Protocol Discrimination (EPD). ETSI EN 303 797 V2.1.1 (clause 4.5) keeps EPD for the NGV format and LLC/SNAP for the 802.11p format, but IEEE 802.11-2024 (clause 4.3.32 and Annex E) asks for EPD on every MSDU in the 5.9 GHz band, whatever the PPDU format. So a frame in EPD framing is counted in `ngv_epd_packets`, and the Duration/ID rule applies to it as to an LLC/SNAP one, but EPD alone does not mark a station as a Release 2 one. The decoder takes a frame in EPD framing only in the form an OCB station sends: a Data or QoS Data frame, not protected, with neither DS bit set, address 3 the wildcard BSSID `ff:ff:ff:ff:ff:ff`, and not a non-QoS frame with the Order bit set. After that, the frame is decoded as an LLC/SNAP one is. A frame that says it holds an A-MSDU is refused in either framing.

An ESP32-C5 delivers such a frame only when a station sends it in an 802.11p-format packet; it cannot decode an NGV-format one. The decoder takes NGV-format frames too, from a source that can decode them, such as a future receiver of NGV, or a pcap. Such a frame carries Duration/ID 0 when it is group-addressed (clause 9.2.5), so it does not mark its station ([the rule](#release-2-stations-the-durationid-rule)). `tests/kismet_e2e.sh` replays EPD frames from a station sending Duration/ID 0, from one sending 2, and from one sending 0 to the broadcast address and 2 to a single station: only the second is marked.

### The NGV detector (experimental)

What it is for: an ESP32-C5 cannot decode an NGV packet, but an 802.11p receiver that hears one probably takes its 802.11p preamble for that of a 3 Mb/s frame. It then decodes the next three symbols, RL-SIG, NGV-SIG and RNGV-SIG, as the first data symbols of that frame, and the rest as noise, so the frame's FCS fails. The first 7 octets of such a frame are fixed by the L-SIG's length and the NGV-SIG. So with the detector on, the board passes on the frames it received with errors, and Kismet's ITSG5 phy checks each one for those 7 octets.

**The check** (`its_ngv_signature()` in `kismet/its_decode.c`) undoes the scrambling of the first 7 octets, which an 802.11p receiver sets up from the RL-SIG's first bits, and requires:

- a rate of 3 Mb/s, when the source gives one, and a length that an NGV packet can have: a multiple of 3 octets, up to 4095, the FCS counted;
- octet 0 to equal the last 8 bits of the L-SIG;
- the RNGV-SIG to repeat the first 16 bits of the NGV-SIG. A **strict** match repeats its last 8 bits as well. They are the last octet of the 7, the one that a weak signal damaged first in the generator's tests, so a match need not have them;
- a valid NGV-SIG: its CRC and its tail right, PHY version 0, and a mode of operation clause 32 defines;
- a length that a transmitter that keeps to clause 32 sends with that NGV-SIG.

By the count of the project's reference implementation, a random 3 Mb/s frame with a bad FCS, of a length an NGV packet can have, passes the check with a probability below one in 10^12.

**What a match gives**: what the NGV-SIG says, that is the bandwidth (10 or 20 MHz), the NGV-MCS, the spatial streams (1 or 2), the midamble period (4, 8 or 16 data symbols), the NGV-LTF format (`2x`, `1x` or `2x-rep`), the LDPC extra symbol and whether it is an NGV ranging NDP; and from the length, the data symbols, the midambles and the packet's duration.

**What it cannot give**: who sent it, and what it said. The sender's address and the message are in the part the board cannot decode. So a match makes no device: it is a count for each source and frequency, with the NGV-SIG of the newest match.

**On 20 MHz**: a board on 180 hears the lower half of a 20 MHz packet on 180 and 182 (channel 181), whose 802.11p preamble and signal fields each half repeats, so the detector works the same; the NGV-SIG then says 20 MHz. A board on 182 hears the upper half.

#### Turning it on

The detector is off unless a source asks for it, and only an ITS-G5 source can.

| Where | How |
|---|---|
| A source definition, either helper | `ngv=on` or `ngv=all`, such as `esp32c5its-ttyACM0:ngv=on,type=esp32c5`. `ngv=off` is the default ([Source Definitions](Source-Definitions#options-the-esp32c5-helpers-read)) |
| The Python remote helper | `--ngv on` (or `all`) for each ITS-G5 `--source` that has no `ngv=` of its own; other radios ignore it ([Command-Line Reference](Command-Line-Reference#usage)) |
| Docker | `ESP32C5_NGV=on` (or `all`) for the boards the `kismet` and `helper` roles find in `ESP32C5_MODE=its`, and for an ITS-G5 demo. The definitions in `KISMET_SOURCES` take `ngv=` themselves ([Docker Reference](Docker-Reference#environment-variables)) |
| The Android app | The chips *Off*, *Candidates* and *All* under *802.11bd (NGV) detector* on a V2X board's card: `ngv=off`, `on` and `all` ([Android App](Android-App#v2x)). The source restarts at once with the detector asked for. Checked by the app's unit tests against the Python helper's `START`, not yet tried on a phone with a board |

| `ngv=` | The helper's `START` | What the board passes on, besides the frames it always does |
|---|---|---|
| `off` (the default) | as always | nothing |
| `on` | `... NGV=CAND` | frames received with errors that its radio reports at 3 Mb/s (L-SIG rate code `0x0B`), with at least 7 octets: the ones that can be NGV PPDUs |
| `all` | `... NGV=ALL` | every frame received with errors, and every report that holds no frame (metadata only): a diagnostic mode, to see what arrives at all |

- **The board.** It needs this project's current firmware. The board widens its receive filter to frames with a bad FCS, which Espressif's documentation says not to do in general, so it limits what it passes on to 50 frames a second (bursts of 100) and 64 KiB a second. Every 5 s it sends its detector's counters, which the helpers turn into a message, never a packet. The board never stores the mode: each `START` sets it, so a board left with the detector on goes back to normal for the next host, and a reboot turns it off. [Firmware Protocol](Firmware-Protocol#the-ngv-detector-start--ngv) has the details.
- **Refused before the port is touched**: `ngv=on` or `all` with any other radio, `esp32c5-ttyACM0: ngv=on needs mode its (the NGV detector is ITS-G5 only)`, and another value, `esp32c5its-ttyACM0: ngv must be off, on or all`. As with `channel=`, Kismet shows the reason only when the definition has `type=esp32c5`; the Python remote helper prints it and exits with status 2.
- **Kismet's other settings**: `itsg5_ngv_detect` and `itsg5_ngv_alert` ([Kismet Configuration](Kismet-Configuration#its-g5-v2x)).

What the helpers say in Kismet's messages:

| Message | When |
|---|---|
| `<name> capturing (its, NGV detector on)`, or `... all)` | The board took the detector. It takes the place of `<name> capturing (its)` |
| `<name>: NGV detector on: the board heard <n> frames with errors (<m> metadata only, <c> at 3 Mb/s), passed on <f>, dropped <r> over the rate limit and <b> for a full buffer` | The board's counters: the first of each stream, then when they changed, at most once a minute. The first comes with the stream's start and counts from it, so it usually says `heard 0`: only a frame heard while the board wrote the start is in it |
| `<name>: the board's firmware has no NGV (802.11bd) detector, so ngv=on does nothing: flash the current sniffer firmware` | An error, once. The capture goes on without the detector |
| `<name>: the board refused the NGV detector (NGV=NO) although it is on its ITS-G5 radio: see its UART0 log, or flash the current sniffer firmware` (`NGV=OFF` when the board answered `OFF`) | An error, once. The capture goes on without the detector |

#### What Kismet counts

The ITSG5 phy looks at every frame with a bad FCS that a source passes on from an ITS-G5 frequency, and counts it for that source and frequency in exactly one of these:

| Count | Frames |
|---|---|
| `short` | fewer than 7 octets: metadata only, or cut that short |
| `other_rate` | at a rate the source gives, other than 3 Mb/s |
| `bad_length` | of a length that no NGV packet has, with the FCS counted or not; for a frame the source cut short, its original length |
| `candidates` | the rest, which the check is run on |

So `fcs_failed` is the sum of the four. A candidate that passes the check is an NGV PPDU and counts in `matches`, and in `strict_matches` when it passes strictly. `alt_length_matches` counts the matches for which the check had to take the FCS the other way round from what the radiotap Flags say: when it equals `matches`, the board's radio leaves the FCS out of the frame's length. `ndp_matches` counts the NGV ranging NDPs. A frame the source cut short, with fewer octets than its original length (the board's record of a reception that ended early), is judged by that original length, the L-SIG's LENGTH with the FCS: its first 7 octets are there all the same. Its matches also count in `cut_matches`. A match becomes a packet of the ITSG5 phy with no device; every other frame with a bad FCS is left to the IEEE802.11 phy, which makes no device of it either.

#### In the web UI

The V2X tab's **802.11bd (NGV) activity** panel, under the stations, asks for the counts every 5 s while the tab is open. It has a row for each source and channel: **Source**, **Ch**, **FCS-failed**, **NGV PPDUs**, **Last NGV-SIG**, such as `10 MHz, NGV-MCS 0, LTF 2x, midamble 8` (with `; seen through one 10 MHz half` for a 20 MHz one), and **Last seen**, which sorts by time, not as text. The tooltips of the **FCS-failed** and **NGV PPDUs** cells have the four counts and the strict ones, and the panel's title has a tooltip that says what the panel is. With nothing to show, the panel says one of these:

| Text | When |
|---|---|
| `No FCS-failed frames from an ITS-G5 source. The NGV detector is off unless a source has ngv=on (or ngv=all) in its definition, and Kismet's itsg5_ngv_detect is true (the default).` | No source has passed on a frame with a bad FCS, or `itsg5_ngv_detect=false` |
| `FCS-failed frames arrive, but none is an 802.11bd (NGV) PPDU.` | Under the rows, when no row has a match |
| `NGV activity is not available from this Kismet server.` | The request failed, as from a Kismet without this version of the phy |

#### In the REST API

`GET /phy/ITSG5/ngv_activity.json` gives a JSON list with a record for each source and frequency, and `[]` until a source passes on a frame with a bad FCS from an ITS-G5 frequency, or always with `itsg5_ngv_detect=false`. Change the address and the login to yours:

```bash
curl -s -u admin:PASSWORD http://192.168.1.50:2501/phy/ITSG5/ngv_activity.json
```

| Field | What it holds |
|---|---|
| `itsg5.ngv.datasource`, `datasource_name` | The source's UUID and name |
| `itsg5.ngv.frequency`, `channel` | The frequency in kHz, such as 5900000, and its ITS-G5 channel, `180` |
| `itsg5.ngv.fcs_failed`, `short`, `other_rate`, `bad_length`, `candidates` | The frames with a bad FCS, and the four counts they fall into ([What Kismet counts](#what-kismet-counts)) |
| `itsg5.ngv.matches`, `strict_matches`, `alt_length_matches`, `ndp_matches`, `cut_matches` | The NGV PPDUs among the candidates; `cut_matches` those in frames the source cut short ([What Kismet counts](#what-kismet-counts)) |
| `itsg5.ngv.first_time`, `last_time` | The first and last match; 0 for none |
| `itsg5.ngv.last_fcs_failed_time` | The last frame with a bad FCS |
| `itsg5.ngv.last_signal` | The newest match's signal, in dBm |
| `itsg5.ngv.last_bw`, `last_mcs`, `last_nss`, `last_midamble`, `last_ltf`, `last_ldpc_extra`, `last_ltf_rep`, `last_n_ltf`, `last_ndp` | What the newest match's NGV-SIG says: bandwidth in MHz, NGV-MCS, spatial streams, midamble period in data symbols, NGV-LTF format (`2x`, `1x` or `2x-rep`), LDPC extra symbol, NGV-LTF repetition, NGV-LTF symbols, and whether it was an NGV ranging NDP |
| `itsg5.ngv.last_octet6_ok` | Whether the newest match was strict |
| `itsg5.ngv.last_l_length`, `last_n_sym`, `last_n_ma`, `last_txtime` | Its L-SIG length in octets, its data symbols and midambles, and its duration in µs |
| `itsg5.ngv.last_sig` | Its NGV-SIG, 24 bits in hex, bit 0 lowest |

**The `NGVACTIVITY` alert.** Kismet raises it once for each source and frequency in a Kismet run, at its first match, or at a later one when Kismet's rate limit for the alert held the first back ([Kismet Configuration](Kismet-Configuration#its-g5-v2x)), such as `802.11bd (NGV) PPDU seen on channel 180 (5900 MHz) by v2x: 10 MHz, NGV-MCS 0, NGV-LTF-2x, midamble 8`. It is in the `OTHER` class, with severity info.

#### In the kismetdb

- **A match** has a `packets` row with phy `ITSG5`, its source, destination and transmitter addresses `00:00:00:00:00:00`, the tag `ITSG5NGV`, and the whole radiotap header, the board's receive details among it ([the record](Firmware-Protocol#ngv-detector-records)).
- It also has a `data` row of type `ITSG5NGV`, unless `itsg5_log_data=false`. Its JSON has what the NGV-SIG says, with the names of the REST fields above without `last_`: `bw`, `mcs`, `nss`, `midamble`, `ltf`, `ldpc_extra`, `ltf_rep`, `n_ltf`, `ndp`, `octet6_ok`, `l_length`, `n_sym`, `n_ma`, `txtime` and `sig`; and `strict`, `signal`, `alt_length`, and `cut`, true for a frame the source cut short.
- **Every other frame with a bad FCS** is logged as Kismet logs any packet, so its bytes are there to look at again.
- **The volume.** Each frame a board passes on with a bad FCS is a `packets` row: up to 50 a second for each board, the board's rate limit, which is about 4.3 million rows a day. Each match adds a `data` row of type `ITSG5NGV` as well, so when most of them match, up to about 100 rows a second, 8.6 million a day. Keep `ngv=all` for short diagnostic runs.

```bash
sqlite3 Kismet-*.kismet "SELECT ts_sec, json FROM data WHERE type = 'ITSG5NGV' LIMIT 5"
```

#### Trying the detector

- **The demo image**, built from the current files: add `-e ESP32C5_NGV=on` to the ITS-G5 demo of [The demo image](#the-demo-image):

  ```bash
  docker run --rm -p 127.0.0.1:2501:2501 -e KISMET_USER=demo -e KISMET_PASSWORD=demo -e ESP32C5_DEMO=its -e ESP32C5_NGV=on esp32c5-kismet:demo
  ```

  The fake board then hears, for every ten frames on channel 180, one of 14 NGV PPDUs of the generator's test vectors and four frames with errors that are none, and passes them on as the firmware would. In the V2X tab, the panel gets a row for the source `demo` on channel 180, whose NGV PPDUs are all strict matches; `FE:38:4C:E0:B8:90` is a Release 2 station and `02:1A:2B:3C:4D:5E` is not; and Kismet raises one `NGVACTIVITY` alert. In the tests this took under a minute.
- **The fake board** on its own: give its ITS-G5 source `ngv=on` or `ngv=all` ([Development and Testing](Development-and-Testing#the-fake-board)). `--lacks NGV` makes it firmware without the detector, for the message above.
- **A pcap file**: `write_ngv_pcap()` in `tools/fake_board.py` writes the 16 test vectors and the four frames that are none as a radiotap pcap, in the layout of the board's detector records, which Kismet replays as any pcap ([Recorded captures](#recorded-captures)). The detector's counts need nothing from the source but a radiotap header (link type 127) with the Flags "bad FCS" and a Channel field on an ITS-G5 frequency.

### What has been checked, and what has not

Checked:

- **The check against the generator.** The 16 frames that the generator's model of an 802.11p receiver delivered for 16 NGV PPDUs all pass, strictly, and every NGV-SIG field comes out as sent; no frame with one bit changed in its octets 0 to 5 passes. How many NGV-SIGs the check accepts for each length from 9 to 4095 equals the reference implementation's count, and over 150,000 inputs, the C code and the reference agreed on every one.
- **The 7 octets themselves.** An independent 802.11p receiver, gr-ieee802-11 reading the generator's NGV packets from a file, delivered the same first 7 octets as the generator's model.
- **The whole chain without a board**: the fake board, through the C helper and the Python remote helper, into Kismet, its REST API, its kismetdb and its web UI in headless Edge; the Docker demo; replays of the generator's pcaps. In every one, a match made no device and the stations stayed as without the detector. The Wi-Fi, 802.15.4, Bluetooth LE and ITS-G5 cases with the detector off gave what they gave before it was added.
- **The firmware's code**, built for both chips, and its own source run on a PC by `tests/c/run_fw.sh`, with the address and undefined-behaviour sanitizers, against a model of the Wi-Fi driver that hands over exactly the bytes it allocates: its ITS-G5 stream, its detector's records and its counters equal the fake board's byte for byte. The copy of a frame is bounded by `dump_len` and by the size of the driver's block, so no record reads past the block, a reception that ended early and a `dump_len` that says more than was written included; as the heap may hand out a block up to 15 octets larger than asked (this build's TLSF heap), a record may end in up to 15 the radio did not write ([Development and Testing](Development-and-Testing#the-firmware-host-test)).

Not checked:

- **Real NGV traffic.** There is none to record anywhere yet. The generator and the check were both written from the IEEE text by this project, so they could share a misreading of it; only a real NGV transmitter can rule that out.
- **What the ESP32-C5 does with an NGV packet.** All of it rests on a reading of Espressif's closed Wi-Fi driver: whether frames with a bad FCS reach the firmware at all, with their octets or as metadata only; whether the filter change takes effect while the radio receives; whether reading those octets is safe; which rate code the radio reports for an NGV packet's L-SIG; whether its frame length counts the FCS; and whether it gives up on the packet at the NGV training field, as gr-ieee802-11 did with some of its settings. [A test with a real NGV signal](#a-test-with-a-real-ngv-signal) is how to find out.
- **The frequency.** The ESP32-C5 datasheet's 5 GHz range ends at 5885 MHz (datasheet v1.5, Table 6-7), so 5900 MHz, channel 180, is outside what Espressif specifies, and so are 178, 182 and 184.
- **The Android app's NGV chips** on a phone with a board: only the app's unit tests have checked them.

### A test with a real NGV signal

Short of NGV traffic, only a conducted test can show what a board does with an NGV packet: an NGV signal fed into the board's antenna connector through a cable and attenuators, never over the air. That is still transmitting, with a signal source of your own, and needs the right to use 5.9 GHz where you are; nothing in this project transmits, but its test-signal generators write the files to play, and [Guide: Cabled RF Test](Guide-Cabled-RF-Test) has the whole procedure. Run the board's source with `ngv=all`, then with `ngv=on`, and send 802.11p-format control frames before the NGV packets. Run each signal for more than a minute, or read the board's UART0 line, every 10 s, instead of the stats message, whose first one counts only from the stream's start and so usually says `heard 0`. Kismet's counts for a source and frequency are never reset while Kismet runs, and add up over every run: restart Kismet between signals, or compare each count with its value before the signal.

| Outcome | In Kismet | On the board's UART0 | What it means |
|---|---|---|---|
| The signal does not reach the board | no station from the control frames | `captured` does not grow | Fix the cable, the level or the frequency first: nothing about NGV can be judged yet |
| Nothing arrives | the control stations appear; the stats message says `heard 0 frames with errors`; the panel's no-frames text | `seen 0`, `filter 0x0000007f` | The radio drops NGV packets before the firmware sees them. A filter read back without `0x40` or `0x08` means the change of filter did not take |
| Metadata only | `fcs_failed` and `short` equal and above 0, `matches` 0 | `misc` above 0 | The radio reports them without their octets. The receive details in each kismetdb packet's radiotap header still have the L-SIG's rate and length |
| Frames arrive, none matches | `fcs_failed` above 0, `matches` 0 | `seen` above 0, the last rate and `sig_len` | Many `other_rate`: the radio reports another rate code for the L-SIG, which `ngv=on` loses and `all` keeps. Many `bad_length`: compare `sig_len` with the signal's L-SIG length. Candidates that do not match: compare their first 7 octets with what an 802.11p receiver should make of the signal. A transmitter that sets the length or the LDPC extra symbol in a way clause 32 does not allow is never matched |
| Matches | `matches` above 0, `strict_matches` close to it; the last NGV-SIG the signal's; one `NGVACTIVITY` alert; a row in the panel | `candidates` close to `passed on` | The detector works. `alt_length_matches` equal to `matches` means the radio's length leaves the FCS out. Matches against packets sent give the detection rate at each attenuation |
| Records with few or no octets | Under 7 octets: `short` most of `fcs_failed`, `matches` 0. With 7 or more: matched by their original length, `cut_matches` close to `matches` | `truncated` about equal to `passed on`; the last `dump_len` 0 or well below `sig_len` | The radio says it wrote fewer octets (`dump_len`) than the L-SIG's length, and the firmware passes on only those. Report the `sig_len` and `dump_len` values: if the radio wrote more than it says, the bound is too strict for errored frames |
| `dump_len` says more than was written | records cut short as in the row above, `cut_matches` above 0 | `truncated` grows; `block` below 64 + `dump_len` | The driver's block holds fewer octets than `dump_len` says, and the firmware cuts the record to the block (Flags `0x40`). Report the `sig_len`, `dump_len` and `block` values. For a whole frame `block` should be about 64 + `sig_len`, and change with the frame's size: a `block` that stays the same, or stays below 64 + `dump_len` for whole frames, means the bound does not work as the host test's model of the driver assumes |
| The board resets with `ngv=all` | `lost sync (the board restarted the stream)` again and again | panic or reboot lines | Something in the errored-frame path is not safe on the real chip, which the host test, whose Wi-Fi driver is a model, cannot show: keep the backtrace, and use `ngv=on` or `off` |

## Limits

- **Shown on hardware only over a cable.** An ESP32-C5 with this project's firmware has received 802.11p frames only from a signal generator over a cable ([Guide: Cabled RF Test](Guide-Cabled-RF-Test#3-level-budget)), never an ITS-G5 station on the air. The mode turns the Wi-Fi radio to 802.11p through two functions of Espressif's PHY library (`libphy.a`) that no header declares and no document describes, `phy_11p_set` and `phy_change_channel`, called the way other ESP32-C5 ITS-G5 receivers call them. What they do was read from a disassembly of ESP-IDF v5.5.5's library, the version the CI builds with; another ESP-IDF version may differ.
- **Outside the chip's specified range.** The ESP32-C5 datasheet's 5 GHz range ends at 5885 MHz (datasheet v1.5, Table 6-7); channels 178 to 184, 180 among them, lie above it.
- **Signal and noise at 10 MHz** come from the Wi-Fi driver, which does not know the radio was retuned. Whether they are right has not been checked.
- **The channel in each record** is the channel the firmware tuned the PHY to, not one the driver measured: the driver goes on believing it is on Wi-Fi channel 140.
- **Hopping is untested on hardware.** Every receiver this mode comes from tunes once, at boot. How long a retune between ITS channels takes, and whether it is safe without the driver's own shutdown of the radio, are not known. Hence the default of 180 alone.
- **Wi-Fi after ITS-G5.** Leaving the mode hands the PHY back to Wi-Fi before the reboot. Whether Wi-Fi then comes up healthy has not been tried; if it does not, see [Troubleshooting](Troubleshooting#a-board-that-ran-zigbee-captures-no-wi-fi), whose cure is the same kind of radio switch.
- **The ESP32-S3's refusal** has been checked only in the firmware's build and in the fake board, not on a real S3.
- **The web UI module** has been looked at only in headless Edge, without the map's tiles ([The web UI](#the-web-ui)). The Docker image with the phy is built and smoke-tested by CI for amd64 and arm64 (`.github/workflows/docker.yml`).
- **Decoding goes only so far.** CAMs and DENMs are decoded in part; SPATEM, MAPEM, IVIM, CPM and VAM are only counted. Signatures are not checked. For everything in a frame, export it to Wireshark.
- **One radio at a time.** A board on ITS-G5 hears no Wi-Fi, 802.15.4 or Bluetooth LE.
- **Release 2 only in part.** The 802.11p-format frames of Release 2 stations are decoded, and their stations marked; NGV-format packets never are. The NGV detector that counts them rests on behaviour of the ESP32-C5 no test has shown, and its chips in the Android app have not been tried on a phone ([What has been checked](#what-has-been-checked-and-what-has-not)).

## See also

- [Channel Control](Channel-Control): channels as Kismet drives them
- [Source Definitions](Source-Definitions): every form of the name
- [Kismet Configuration](Kismet-Configuration): `itsg5_hide_dot11`, `itsg5_log_data`, `itsg5_ngv_detect` and `itsg5_ngv_alert`
- [Firmware Protocol](Firmware-Protocol): `MODE ITS`, link type 147, the record layout, and the NGV detector's `START` and records
- [Android App](Android-App): the V2X chip and the NGV detector's chips
- [Troubleshooting](Troubleshooting)
