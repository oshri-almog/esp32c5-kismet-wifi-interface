ESP32-C5 Kismet Interface turns ESP32-C5 boards into Kismet capture sources: dual-band Wi-Fi, Zigbee/Thread (IEEE 802.15.4), Bluetooth LE advertising and, not yet shown on hardware, ITS-G5 (V2X), from a small board that needs nothing but a USB port. Its Android app, Kismet Remote, feeds boards and RTL-SDR dongles on a phone's USB hub to a Kismet elsewhere, and decodes aircraft, Iridium satellites and radiosondes on the phone, which Kismet, built with this project's script, makes devices of. This wiki is for anyone setting it up, from a first look without hardware to a survey with several boards.

## What it does

| | |
|---|---|
| **Four radios on one board** | Wi-Fi on 2.4 and 5 GHz, IEEE 802.15.4 for Zigbee and Thread, Bluetooth LE advertising, or ITS-G5, the V2X of European vehicles and roadside units (IEEE 802.11p at 5.9 GHz, receive only, not yet shown on hardware). A board listens with one radio at a time; the source definition picks which. |
| **V2X in Kismet** | The ITSG5 phy, which this project adds to Kismet, decodes ITS-G5 frames into a device per station, with what the station reports about itself, and a V2X tab in the web UI with a map. |
| **802.11bd (Release 2)** | Release 2 stations are marked as such by the Duration/ID of their 802.11p-format frames. NGV-format packets, which no ESP32-C5 can decode, can be counted per channel by an experimental detector (`ngv=on`). Not yet shown on hardware, and there is no NGV traffic anywhere to test against: see [Release 2](ITS-G5-Capture#release-2-ieee-80211bd-ngv). |
| **Aircraft and radiosondes** | The [Android app](Android-App) decodes aircraft (UAT 978 MHz, VDL2, VHF ACARS, the FLARM band, HFDL, Iridium and Inmarsat Aero) and radiosondes on RTL-SDR dongles at the phone, and Kismet, with this project's extension of its ADSB phy and its RADIOSONDE and IRIDIUM phys, makes one device per aircraft, whichever link heard it, and one per sonde. Receive only; identifiers, positions and link metadata only, never a message's text. A datalink position never moves a device, and the extension never puts the receiver's GPS position on an aircraft (Kismet R1's own ADSB phy still does, on 1090 MHz). Checked on recordings, replays and a cabled bench with the app on a phone, not yet on the air: [Aircraft and Radiosondes](Aircraft-and-Radiosondes), [JSON Contracts](JSON-Contracts). |
| **Iridium satellites** | The IRIDIUM phy and its web tab: a device per satellite heard, with its beams and, from a ring alert, the point below it, and a device per receiving source with its burst counts; no handset, message text or voice ([Iridium: the IRIDIUM phy](Aircraft-and-Radiosondes#iridium-the-iridium-phy)). |
| **Drone Remote ID** | Kismet `kismet-2026-10-R1` decodes Open Drone ID (ASTM F3411) itself, so a board on Wi-Fi or Bluetooth LE shows a drone that broadcasts Remote ID in Wi-Fi beacons or legacy BLE advertisements as a *Drone / UAV* device. `tests/rid_e2e.sh`, which CI runs, checks that path with the fake board ([Development and Testing](Development-and-Testing#testsrid_e2esh-drone-remote-id)), and on 2026-12-13 a board received Remote ID over the air from a second ESP32-C5 running a test firmware that is not part of this project, on Wi-Fi and on BLE ([Wi-Fi Capture](Wi-Fi-Capture#drone-remote-id), [Bluetooth LE Capture](Bluetooth-LE-Capture#drone-remote-id)). Not yet tried with a real drone. |
| **Boards and dongles on a phone** | The [Android app](Android-App) runs ESP32 boards and RTL-SDR dongles on a USB hub at the phone as remote sources of a Kismet elsewhere, puts the phone's GPS position on every packet, and flashes the firmware onto the boards. Its dongles run rtl_433, ADS-B or the aircraft and radiosonde presets above. |
| **Board capability detection** | The app asks a board what it is — a `CAPS` reply naming its chip and the radios it has — and offers only those radios, so a plain ESP32-C5 is not offered HaLow and an ESP32-S3 is not offered 5 GHz or 802.15.4. Firmware too old to answer falls back to offering every radio. See [Firmware Protocol](Firmware-Protocol#caps). |
| **Both Wi-Fi bands** | 42 channels: 1–14, 36–64, 100–144 and 149–177. Kismet hops them, and boards on the same radio hop the list from different starting points, so they are not on the same channel at once. |
| **Wi-Fi HaLow (802.11ah)** | Sub-GHz S1G, on separate hardware: a Morse Micro MM6108 modem on an ESP32-S3 host, running monitor firmware that is not part of this project (it links Morse Micro's `morselib`, under their Binary Distribution Licence, so no HaLow image is published here). The [Android app](Android-App) runs such a board as a remote source and picks the regulatory region (US, EU, JP and the rest, or all at once); Kismet makes a device per S1G station. See [Wi-Fi HaLow Capture](Wi-Fi-HaLow-Capture). |
| **An ordinary Kismet source** | Source type `esp32c5`. Boards appear under *Data Sources* in Kismet's web UI, once per radio, and their packets go into the normal device list, logs and REST API. <!-- VERIFY: the web UI's Data Sources panel in a browser. Kismet's REST interface list (list_interfaces) was checked on the Pi: three rows per board (esp32c5-, esp32c5zigbee-, esp32c5btle-<tty>), and all three gone while a source holds the board (hw2 n10) --> |
| **Boards anywhere** | Plug the boards into the machine that runs Kismet, or into another one and feed them over Kismet's remote capture: the C helper from Linux, the Python remote helper from Windows or anything else with Python. |
| **Stable identity** | A board is known by its MAC, which it reports as its USB serial number. Its source keeps the same UUID across port names, reboots and reconnects, so Kismet keeps one source per board and radio. |
| **Rides out reboots** | Switching radio reboots the board. The helpers wait for it, resynchronise the stream, and find a board that comes back under another port name. <!-- VERIFY: a board coming back under another port name, on hardware. Both helpers' tests cover it (tests/c/test_parser.c "now holds another board" / "is on", tests/test_board.py "board ... is on P2 now"); in the Pi runs no board changed its tty name --> |
| **Radio metadata** | Channel, frequency and signal strength with every packet: radiotap for Wi-Fi and ITS-G5, a signal block for 802.15.4, the LE pseudo-header for BLE. |
| **Docker** | One image with Kismet, the C helper and the project's phys built in, for amd64 and arm64, and a demo image with a fake board. |
| **Try it without hardware** | The fake board speaks the firmware's protocol on a pseudo-terminal and makes up access points on both bands, two Zigbee nodes, a BLE advertiser and V2X stations. |
| **Flash from the browser** | The [web flasher](https://oshri-almog.github.io/esp32c5-kismet-wifi-interface/) installs the firmware from Chrome or Edge, with nothing to install. It detects the chip and installs the matching build — ESP32-C5 (all four radios) or ESP32-S3 (Wi-Fi 2.4 GHz and BLE). A ready-made image can also be downloaded for esptool, from the flasher or from each release since `v0.1.0` (the ESP32-S3 image from `v0.4.0` on); the browser and download images are separate builds of the same firmware, each with its own SHA-256. HaLow boards are flashed separately, not from this page ([Wi-Fi HaLow Capture](Wi-Fi-HaLow-Capture)). ESP-IDF 5.5 builds it from source. |

## How the pieces fit

The board runs this project's firmware and streams what its radio hears over its native USB port. A capture helper reads that stream and hands the packets to the Kismet server, which has been built with the `esp32c5` source type.

```mermaid
flowchart LR
    subgraph local["Machine running Kismet with the boards: Linux, Raspberry Pi, or Docker on Linux"]
        A["Board<br/>/dev/ttyACM0"] -->|"USB: commands in,<br/>PCAP stream out"| C["C helper<br/>kismet_cap_esp32c5"]
        C -->|"Kismet external<br/>protocol v3"| K["Kismet server<br/>source type esp32c5"]
    end
    subgraph remote["Windows PC with the boards"]
        W["Board<br/>COM14"] -->|USB| P["Python remote helper"]
        KW["Kismet server in WSL2<br/>or Docker Desktop"]
    end
    P -->|"remote capture<br/>websocket on port 2501"| K
    P -->|"or remote capture<br/>to 127.0.0.1:2501"| KW
    K --> U["Web UI, REST API<br/>and kismetdb logs"]
    KW --> U
```

- **Local:** Kismet starts one C helper per source. It is the usual setup on a Raspberry Pi or a Linux PC.
- **Remote:** a helper connects to Kismet's web port and offers its boards there. The C helper does this from Linux (`--connect`), the Python remote helper from Windows or any OS with Python. On Windows, the Kismet server can be on another machine or on the same PC, in WSL2 or Docker Desktop; either way the boards reach it by remote capture.

[How It Works](How-It-Works) explains the protocol, the stream and why Kismet has to be patched.

## The four radios

| Radio | What it captures | Channels | Source name for the board on `/dev/ttyACM0` | Link type Kismet receives |
|---|---|---|---|---|
| Wi-Fi (`wifi`) | 802.11 management, control and data frames | 1–14, 36–64, 100–144, 149–177 | `esp32c5-ttyACM0` | radiotap (127) |
| Zigbee and Thread (`zigbee`) | IEEE 802.15.4 frames | 11–26 | `esp32c5zigbee-ttyACM0` | 802.15.4 without FCS (230) |
| Bluetooth LE (`btle`) | Advertising packets, all three advertising channels at once, all reported as channel 37 | 37 | `esp32c5btle-ttyACM0` | LE link layer with pseudo-header (256) |
| ITS-G5 / V2X (`its`) | IEEE 802.11p frames with GeoNetworking: CAM, DENM and the other ITS messages. ESP32-C5 only; not yet shown on hardware | 172–184, the even ones; 180 alone by default | `esp32c5its-ttyACM0` | radiotap (127); the board sends it as 147 |

On Windows the same names end in the COM port: `esp32c5-COM14`, `esp32c5zigbee-COM14`, `esp32c5btle-COM14`, `esp32c5its-COM14`. The full syntax is on [Source Definitions](Source-Definitions).

Each radio has its own page: [Wi-Fi Capture](Wi-Fi-Capture), [Zigbee and Thread Capture](Zigbee-and-Thread-Capture), [Bluetooth LE Capture](Bluetooth-LE-Capture) and [ITS-G5 Capture](ITS-G5-Capture). BLE capture covers advertising only, not connections, and the ESP32-C5 has no Bluetooth Classic. ITS-G5 is receive only, and rests on undocumented functions of Espressif's radio library; no board has received an ITS-G5 frame with it yet, as there is no such traffic near the test site.

## Supported setups

| Setup | Kismet runs on | Boards plug into | Helper | Tested | Page |
|---|---|---|---|---|---|
| Raspberry Pi | The Pi, built from source | The Pi | C helper | Yes: Raspberry Pi 4, 8 GB, Debian 13 arm64, four boards on a powered hub, four sources at once | [Install on Raspberry Pi](Install-on-Raspberry-Pi) |
| Linux PC | The PC, built from source | The PC | C helper | Built and run in WSL2 Ubuntu 24.04 with the fake board. Fedora and Arch not tested | [Install on Linux](Install-on-Linux) |
| Docker on Linux or a Pi | A container | The host | C helper, in the container | Yes: on the Raspberry Pi 4 (arm64), with the image as of `v0.1.0`, four boards captured in a container, and the `helper` role fed a Kismet outside it. That image passed its smoke test with the fake board on amd64 and arm64; so has the `v0.3.0` image, with ITS-G5 and the Remote ID test, in CI, but it has not run with boards | [Install with Docker](Install-with-Docker) |
| Windows with WSL2 | WSL2 | Windows COM ports | Python remote helper | Yes: Windows 11, boards on COM ports, Kismet in WSL2 | [Install on Windows](Install-on-Windows), [Install on WSL2](Install-on-WSL2) |
| Windows with Docker Desktop | A container | Windows COM ports | Python remote helper | Yes: Windows 11 feeding Kismet in Docker Desktop | [Install on Windows](Install-on-Windows), [Install with Docker](Install-with-Docker) |
| Boards on Windows, Kismet on a Pi | The Pi | Windows | Python remote helper | Yes: Windows 11, one board on a COM port feeding Kismet on the Raspberry Pi 4 across the LAN, each of the three radios | [Guide: Windows Boards to a Pi](Guide-Windows-Boards-to-a-Pi) |
| Android phone | A Pi, a Linux machine or Docker, reachable from the phone | A USB hub at the phone | The Android app | Yes: a Samsung Galaxy S10 (Android 12) with five ESP32-C5 boards and two RTL-SDR dongles on a powered hub, feeding Kismet in Docker, on 2026-11-22; the aircraft and radiosonde presets with one R820T dongle on a cabled bench on 2026-12-14, and again with builds of the `v0.3.0` source on 2026-12-15 | [Android App](Android-App) |
| macOS, FreeBSD, OpenBSD, NetBSD | Untested | Untested | Either helper, naming the port | Not tested | [Install on macOS and BSD](Install-on-macOS-and-BSD) |

None of the runs with real boards used the code as it is now:

- **Raspberry Pi:** the helpers as of `v0.1.0`, with that day's changes to how they treat redirects and proxies, the websocket's `Host` header and some messages, ran with the Pi's boards on 2026-10-02, four sources at once among them. The four-board Wi-Fi survey and the 30 minutes of logging that day used the helpers as of commit `f8e6792`, just before those changes.
- **Windows:** on 2026-10-02 one board fed Kismet on the Pi and in WSL2, with the Python remote helper as of commit `f8e6792`. Later that day the helper as of `v0.1.0` ran with the same board, feeding Kismet in WSL2; it has not yet fed the Pi across the LAN.
- **Docker on the Pi:** the image as of `v0.1.0` ran with the four boards on 2026-10-02.
- **Docker Desktop on Windows:** an earlier version of the Python remote helper, and an image built from earlier Docker files.
- **Android phone:** the app ran with five boards and two dongles on 2026-11-22, before its V2X mode and its newer aircraft presets were added. On 2026-12-15 an app built from the `v0.3.0` source ran its RTL-SDR presets on a cabled bench, with a dongle and no boards ([Android App](Android-App#what-was-tested)).
- **Since then,** the ITS-G5 (V2X) changes to the firmware, both helpers, the Kismet side and the image, and the helpers' following of a step of the clock, have run with the fake board and recorded captures only, not with boards. The image has run with the fake board on amd64 and arm64, in CI's run for `v0.3.0`. That includes the `type=esp32c5` the image's `kismet` role now gives each board it finds.

> **Note:** Windows is covered only as the place the boards plug into. Kismet itself runs on Linux: natively, in WSL2 or in a container.

Docker Desktop on Windows cannot see USB boards by itself, so the tested way on Windows is the Python remote helper (attaching boards to WSL with usbipd has not been tried). [Choosing a Setup](Choosing-a-Setup) compares the options.

## Start here

1. [Choosing a Setup](Choosing-a-Setup): which setup fits your machines and boards.
2. [Try It Without Hardware](Try-It-Without-Hardware): the Docker demo with the fake board, to see what Kismet shows before you buy or flash anything.
3. [Guide: First Capture](Guide-First-Capture): flash a board, start Kismet with it, and watch devices appear. For boards on a Windows PC, see its section [Boards on a Windows PC](Guide-First-Capture#boards-on-a-windows-pc), or [Guide: Windows Boards to a Pi](Guide-Windows-Boards-to-a-Pi) for Kismet on a Raspberry Pi.

Before the first capture you need a board ([Hardware](Hardware)) with the firmware on it: the [web flasher](https://oshri-almog.github.io/esp32c5-kismet-wifi-interface/) installs it from Chrome or Edge, and [Flashing the Firmware](Flashing-the-Firmware) has the other ways. Questions that come up often are in the [FAQ](FAQ); problems are in [Troubleshooting](Troubleshooting).

## Status

- **Kismet.** No Kismet release includes the `esp32c5` source yet. You build Kismet from source at the `kismet-2026-10-R1` release, with the upstream fixes in `kismet/patches/` and [`kismet/add-to-kismet.sh`](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/blob/main/kismet/add-to-kismet.sh) applied, as described in [Building Kismet with ESP32-C5 Support](Building-Kismet-with-ESP32-C5-Support), or use the Docker image, which does the same. The code in `kismet/` is written to become part of Kismet.
- **Docker images.** The project's CI publishes them at `ghcr.io/oshri-almog/esp32c5-kismet` when a version is tagged, for amd64 and arm64: the Kismet image as `<version>`, `<major>.<minor>` and `latest` (now `0.4.0`, `0.4` and `latest`), the demo image as `<version>-demo` and `demo`. The first was `v0.1.0`; ITS-G5 is in the images from `v0.2.0` on, the aircraft links other than UAT and the IRIDIUM phy from `v0.3.0` on. `docker compose` pulls them without a login.
- **Firmware.** The [web flasher](https://oshri-almog.github.io/esp32c5-kismet-wifi-interface/) installs this project's firmware from Chrome or Edge 89 or newer on a desktop computer; it detects the chip and installs the ESP32-C5 or ESP32-S3 build. Both are built by GitHub Actions with ESP-IDF 5.5.5 from `firmware/` on `main`, and can be downloaded from the flasher for esptool; each release from `v0.1.0` on carries an ESP32-C5 image built from its tag as well, and from `v0.4.0` on an ESP32-S3 image too, each a separate build of the same firmware with its own SHA-256. To change the firmware, build it with ESP-IDF 5.5. [Flashing the Firmware](Flashing-the-Firmware) covers all three. A board flashed from the Wireshark project's browser flasher (its firmware 1.2.0) works on all three radios, because the helpers repair its BLE packets: a test board on 1.2.0 captured Wi-Fi, 802.15.4 and BLE under both helpers. Its older firmware does less, and a board that streams but never gets in sync with the helper needs this project's firmware. The [FAQ](FAQ) lists the differences.
- **Tested on:** a Raspberry Pi 4 (8 GB, Debian 13 trixie arm64) with four boards on a powered USB hub, all four running at once, natively and in Docker, without errors apart from one board that sometimes hung when it changed radio at the same moment as others (see [Troubleshooting](Troubleshooting#a-board-stops-answering-after-a-radio-switch)); the 802.15.4 one received nothing, as no Zigbee or Thread traffic was nearby. Windows 11 with boards on COM ports feeding Kismet in WSL2, in Docker Desktop and on the Pi across the LAN. WSL2 Ubuntu 24.04 with the fake board. The latest runs with boards were on 2026-10-02, with this project's firmware (image 01a50bd6). **Not tested:** macOS, the BSDs, Fedora and Arch, and most of Kismet's web UI in a browser (the tests checked its REST API); the parts looked at in headless Edge are the V2X tab, the device list, the aircraft, drone (Remote ID) and Iridium device details and the Iridium tab.
- **ITS-G5 (V2X).** New since `v0.1.0`, and in the firmware and images from `v0.2.0` on. The firmware's mode builds for the ESP32-C5, and the helpers, the ITSG5 phy and the Android app pass their tests with the fake board, in Docker and with recorded captures checked against Wireshark. The 802.11bd (NGV) support passes the same kinds of tests, and the project's own NGV test vectors as well; the Android app has the detector's *Off*, *Candidates* and *All* chips on a V2X board's card from `v0.3.0` on, so far tried in its unit tests only. No board has received an ITS-G5 frame yet: the mode rests on undocumented functions of Espressif's PHY library, and there is no ITS-G5 traffic near the project's test site to try it on. See [ITS-G5 Capture](ITS-G5-Capture#limits).
- **Aircraft, radiosondes and Iridium.** The app's UAT and radiosonde presets came with `v0.2.0`; VDL2, VHF ACARS, the FLARM band, HFDL, Iridium and Inmarsat Aero, and the IRIDIUM phy, with `v0.3.0`. They were checked with the decoders' own and synthetic recordings, replays into a real Kismet (`tests/sdr_e2e.sh`), and the app on a phone with one R820T dongle receiving test recordings over a cable through attenuators. No aircraft, satellite or sonde has been received on the air yet, and HF on an RTL-SDR Blog V4 or V4 Lite has not been tried ([Aircraft and Radiosondes](Aircraft-and-Radiosondes#what-has-been-checked-and-what-has-not)).
- **Drone Remote ID.** Decoded by Kismet `kismet-2026-10-R1` itself; `tests/rid_e2e.sh` checks it through the C helper with the fake board, in CI on amd64 and arm64, and a board received it over the air from a second ESP32-C5 on 2026-12-13. Not yet tried with a real drone.
- **Board capability detection and Wi-Fi HaLow.** New in `v0.4.0`. The firmware answers a `CAPS` query with its chip and radios, and the Android app offers only the radios a board reports (it passes its unit tests; an ESP32-C5 sniffer reports `wifi,ble,802154,its`, an ESP32-S3 `wifi,ble`). HaLow is received by Morse Micro MM6108 hardware running a separate monitor firmware that is not part of this project; the app picks the regulatory region and runs the board as a remote source, and the S1G stream has been proven from the board to the host. The app's HaLow region picker and the region channel plans pass their unit tests; the end-to-end HaLow path has not been run through Kismet on the air here, and Kismet shows the S1G primary sub-channel rather than the wider operating channel (see [Channel Control](Channel-Control)). See [Wi-Fi HaLow Capture](Wi-Fi-HaLow-Capture).

## Licence

MIT, except the [`kismet/`](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/tree/main/kismet) directory, which is GPL-2.0-or-later because it becomes part of Kismet; see [`kismet/COPYING.md`](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/blob/main/kismet/COPYING.md). The Docker image contains Kismet and is therefore GPL-2.0-or-later as well. [`android/native/`](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/tree/main/android/native) is GPL-2.0-or-later too (but for one patch, GPL-3.0-or-later), and the Android app's APK is an aggregate of programs under their own licences, GPL-3.0-or-later among them; see [`android/native/COPYING.md`](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/blob/main/android/native/COPYING.md). Prior art and credits are in [`CREDITS.md`](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/blob/main/CREDITS.md).

## Legal note

Only capture on networks and devices you own or are authorised to test. The boards only listen (the one exception is an 802.15.4 self-test that transmits when you ask for it; nothing ever transmits at 5.9 GHz, in ITS-G5 mode or any other), but recording other people's traffic can still be against the law where you are. <!-- VERIFY: whether ESP-IDF's 802.15.4 driver sends an automatic ACK for a frame that requests one while the firmware listens in promiscuous mode (firmware sets promiscuous on, coordinator off: esp32c5_sniffer.c sniffer_154_init); no test looked for ACKs on air -->
