# ESP32-C5 Kismet Interface

**ESP32-C5 boards as Kismet capture sources: dual-band Wi-Fi, Zigbee/Thread, Bluetooth LE advertising and, not yet shown on hardware, ITS-G5 (V2X). An Android app adds RTL-SDR dongles at a phone, for sensors, aircraft, Iridium satellites and radiosondes.**

[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)
[![kismet/: GPL-2.0-or-later](https://img.shields.io/badge/kismet%2F-GPL--2.0--or--later-blue.svg)](kismet/COPYING.md)
![Chip](https://img.shields.io/badge/chip-ESP32--C5-red)
![Chip](https://img.shields.io/badge/chip-ESP32--S3-red)
![Kismet](https://img.shields.io/badge/Kismet-2026--10--R1%2C%20built%20from%20source-orange)
![Kismet host](https://img.shields.io/badge/Kismet%20host-Linux%20%7C%20Raspberry%20Pi%20%7C%20Docker-lightgrey)
![Boards on](https://img.shields.io/badge/boards%20on-Linux%20%7C%20Windows-lightgrey)

Plug an ESP32-C5 board into the machine that runs Kismet, or into a Windows PC on the same network, and Kismet gets a new capture source: 802.11 on 2.4 and 5 GHz, IEEE 802.15.4 for Zigbee and Thread, Bluetooth LE advertising, or ITS-G5, the V2X radio of European vehicles (IEEE 802.11p at 5.9 GHz), whichever the source asks for. A board listens with one radio at a time, so add boards to cover more radios and channels. Kismet hops their channels and logs their packets like those of any other source. It keeps one source per board and radio across reboots and reconnects, because a source's ID comes from the board's MAC. Kismet has no release with this source in it yet: you build Kismet's `kismet-2026-10-R1` release from source with this project's script and four upstream fixes, or run the Docker image, which does that for you. The same build adds Kismet phys of the project's own for V2X stations, Iridium satellites and radiosondes, and an extension of Kismet's ADSB phy for aircraft heard on links other than 1090 MHz; the records for all but the V2X stations come from the decoders of the [Android app](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Android-App) on a phone.

**Documentation: [the wiki](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki).**

## What it does

| | |
|---|---|
| **Four radios per board** | Wi-Fi on 2.4 and 5 GHz, IEEE 802.15.4 for Zigbee and Thread, Bluetooth LE advertising, or ITS-G5 / V2X: one at a time, chosen by the source definition (`esp32c5-ttyACM0`, `esp32c5zigbee-ttyACM0`, `esp32c5btle-ttyACM0`, `esp32c5its-ttyACM0`). |
| **V2X (ITS-G5)** | IEEE 802.11p on the 10 MHz channels 172–184 at 5.9 GHz, 180 by default, receive only, ESP32-C5 only. A Kismet phy of the project's own, `ITSG5`, decodes the GeoNetworking, CAM and DENM content into a device per station, with the position, speed and station ID it reports, and adds a V2X tab with a map. Tested with a fake board and with recorded captures, checked against Wireshark; **not yet shown on hardware**: the mode rests on undocumented functions of Espressif's PHY library, and there is no ITS-G5 traffic near the test site. See [ITS-G5 Capture](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/ITS-G5-Capture). |
| **802.11bd (ITS-G5 Release 2)** | Release 2 stations are marked as such from the Duration/ID of their 802.11p-format frames (IEEE 802.11-2024 clause 31.2.1), and frames in NGV's EPD framing are decoded. NGV-format packets, which no ESP32-C5 can decode, can be counted per channel, with their NGV-SIG, by an experimental detector (`ngv=on`) that has the board pass on frames received with a bad FCS. Tested with the fake board, pcaps and the project's own NGV test vectors only; no NGV traffic exists to test against yet. See [Release 2](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/ITS-G5-Capture#release-2-ieee-80211bd-ngv). |
| **Both Wi-Fi bands** | 42 channels: 1–14, 36–64, 100–144 and 149–177. Kismet hops them, and boards on the same radio hop the list from different starting points, so they are not on the same channel at once. |
| **Wi-Fi HaLow (802.11ah)** | The Android app drives a Morse Micro MM6108 HaLow board (a Heltec HT-HC32 or a XIAO ESP32-S3 with a HaLow module) as a sub-GHz S1G capture source. A regulatory-region picker — US, CA, AU, NZ, JP, KR, EU, GB, IN or all regions — sets the channel plan, and the board hops by region, bandwidth and channel. The HaLow monitor firmware is a separate project, not in this repo, because it links Morse Micro's `morselib` under the Morse Micro Binary Distribution License. See [Wi-Fi HaLow Capture](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Wi-Fi-HaLow-Capture). |
| **A normal Kismet source** | Source type `esp32c5`. Boards appear under *Data Sources* in Kismet's web UI, and their packets go into the device list, the logs and the REST API like any other source's. The tests checked this through the REST API; of the web UI, the V2X tab, the device list, the aircraft, drone (Remote ID) and Iridium details and the Iridium tab were looked at in headless Edge. |
| **Boards on another machine** | Kismet's remote capture feeds boards from wherever they are plugged in: the C helper `kismet_cap_esp32c5` from Linux, the Python remote helper from Windows or anything else with Python. |
| **Boards on a phone** | The Android app, Kismet Remote, feeds boards and RTL-SDR dongles (as rtl_433; or aircraft on ADS-B, UAT, VDL2, VHF ACARS, the FLARM band, HFDL, Iridium and Inmarsat Aero; or radiosondes) on a USB hub at the phone to a Kismet elsewhere, with the phone's GPS position on every packet, and flashes the firmware onto the boards. The aircraft and radiosonde decoders run on the phone, and only identifiers, positions and link metadata reach Kismet, never a message's text. See [Android App](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Android-App). |
| **Board capability detection** | The app asks a board what it can capture (a `CAPS` reply from the firmware) and offers only those radios: a plain ESP32-C5 reports Wi-Fi, 802.15.4, BLE and V2X (not HaLow); an ESP32-S3 reports Wi-Fi and BLE; a HaLow board reports HaLow and its regions. Boards on firmware from before this reply fall back to offering every radio. See [Firmware Protocol](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Firmware-Protocol). |
| **Aircraft and radiosondes in Kismet** | This project's extension of Kismet's ADSB phy makes one device per aircraft, keyed by its ICAO address, whichever of these links heard it, and its **Heard via** column says which. A registration map learned from VDL2, Inmarsat Aero and HFDL puts VHF ACARS and Iridium records, which name an aircraft by its registration only, on the same device. A datalink position never moves a device, and the extension never puts the receiver's GPS position on an aircraft (Kismet R1's own ADSB phy still does, on 1090 MHz). A RADIOSONDE phy makes one device per sonde. Checked by replays into Kismet and with the app on a phone over a cable, on 2026-12-14 and again with builds of the `v0.3.0` source on 2026-12-15; nothing has been received on the air yet. See [Aircraft and Radiosondes](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Aircraft-and-Radiosondes). |
| **Iridium satellites** | An `IRIDIUM` phy and web tab: a device per satellite heard, with its beams and, from a ring alert, the point below it, and a device per receiving source with its burst counts. No handset, message text or voice is ever sent. See [Iridium: the IRIDIUM phy](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Aircraft-and-Radiosondes#iridium-the-iridium-phy). |
| **Drone Remote ID** | Kismet `kismet-2026-10-R1` decodes Open Drone ID (ASTM F3411) itself, so a board on Wi-Fi or Bluetooth LE shows a drone that broadcasts Remote ID in Wi-Fi beacons or legacy BLE advertisements as a *Drone / UAV* device. `tests/rid_e2e.sh`, which CI runs on each architecture's demo image, checks that path with the fake board, and on 2026-12-13 a board received Remote ID over the air from a second ESP32-C5 running a test firmware that is not part of this project, on Wi-Fi and on BLE ([Wi-Fi Capture](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Wi-Fi-Capture#drone-remote-id), [Bluetooth LE Capture](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Bluetooth-LE-Capture#drone-remote-id)). It has not been tried with a real drone. |
| **Stable identity** | A board reports its MAC as its USB serial number. Its source keeps the same UUID when the port name changes, the board reboots or the helper reconnects, so Kismet does not collect duplicates. |
| **Radio metadata** | Channel, frequency and signal with every packet: radiotap for Wi-Fi and ITS-G5, a signal block for 802.15.4, the LE pseudo-header for BLE. |
| **Receive only** | The boards never transmit, except an 802.15.4 self-test you have to ask for by hand. Nothing ever transmits at 5.9 GHz. The app's RTL-SDR dongles only receive. <!-- VERIFY: whether the ESP32-C5 802.15.4 driver sends automatic ACKs in promiscuous mode --> |
| **Docker** | One image with Kismet, the C helper and the project's phys for amd64 and arm64, published at `ghcr.io/oshri-almog/esp32c5-kismet` (tags `0.4.0`, `0.4` and `latest`), and a demo image (`demo`, `0.4.0-demo`) with a fake board that needs no hardware. |
| **Flash from the browser** | The [web flasher](https://oshri-almog.github.io/esp32c5-kismet-wifi-interface/) installs the firmware from Chrome or Edge, with nothing to install. It detects the chip and flashes the matching build: an **ESP32-C5** (all four radios) or an **ESP32-S3** (Wi-Fi 2.4 GHz and BLE only). A ready-made image for each chip can also be downloaded for esptool, from the flasher or from each release since `v0.1.0` (the S3 image from `v0.4.0`); the images are separate builds of the same firmware, each with its own SHA-256. ESP-IDF 5.5 builds them from `firmware/`. |

## Supported setups

| Setup | Kismet runs on | Boards plug into | Tested | Install guide |
|---|---|---|---|---|
| Raspberry Pi | The Pi | The Pi | Raspberry Pi 4, 8 GB, Debian 13 arm64, four boards on a powered hub, four sources at once | [Install on Raspberry Pi](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Install-on-Raspberry-Pi) |
| Linux PC | The PC | The PC | WSL2 Ubuntu 24.04 with the fake board. Fedora and Arch not tested | [Install on Linux](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Install-on-Linux) |
| Docker | A container on Linux or a Pi | The host | On a Raspberry Pi 4 (arm64), with the image as of `v0.1.0`: four boards ran in a container as Wi-Fi, 802.15.4 and BLE sources, and the `helper` role fed a Kismet outside it. That image passed its smoke test with the fake board on amd64 and arm64; so has the `v0.3.0` image, in CI, with ITS-G5 and the Remote ID test as well, but it has not run with boards plugged into its host | [Install with Docker](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Install-with-Docker) |
| Windows | WSL2, Docker Desktop, a Pi or a Linux machine | Windows COM ports, through the Python remote helper | Windows 11 feeding Kismet in WSL2, in Docker Desktop, and on a Raspberry Pi across the LAN | [Install on Windows](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Install-on-Windows), [Install on WSL2](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Install-on-WSL2) |
| Android phone | A Pi, a Linux machine or Docker, reachable from the phone | A USB hub at the phone, through the Android app | Samsung Galaxy S10 (Android 12) with five ESP32-C5 boards and two RTL-SDR dongles on a powered hub, feeding Kismet in Docker over Tailscale, on 2026-11-22; the app also flashed the five boards. Its aircraft and radiosonde presets ran on the same phone with one R820T dongle on a cabled bench on 2026-12-14, and again with builds of the `v0.3.0` source on 2026-12-15 | [Android App](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Android-App) |
| macOS, BSD | Untested | Untested | Not tested | [Install on macOS and BSD](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Install-on-macOS-and-BSD) |

The current helpers have passed their tests against a real Kismet with the fake board. The helpers as of `v0.1.0`, before the ITS-G5 changes and the following of a step of the clock, which have run with the fake board only, ran with real boards on the Raspberry Pi on 2026-10-02, four sources at once among the runs. The Docker image as of `v0.1.0` ran with the Pi's boards that day too. The current image has run with the fake board only, on amd64 and arm64 (CI's run for `v0.3.0`), and gives each board it finds `type=esp32c5`, which has not been tried with a real board. On Windows the Python remote helper as of `v0.1.0` ran with a board that day, feeding Kismet in WSL2. Its run across the LAN to a Pi used the version from just before that day's changes, and the run with Docker Desktop an earlier image and an earlier version of the helper.

Kismet itself runs on Linux: natively, in WSL2 or in a container. Docker Desktop cannot see USB boards by itself, so the tested way on Windows is the Python remote helper (attaching boards to WSL with usbipd has not been tried). [Choosing a setup](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Choosing-a-Setup) compares the options.

### The Android app

<p>
  <img src="docs/images/android-capture.png" width="260" alt="Capture in progress: an RTL-SDR dongle decoding HFDL (an aircraft heard via the ground station Al Muharraq) and a V2X board capturing ITS-G5">
  <img src="docs/images/android-rtl-presets.png" width="260" alt="An RTL-SDR card's presets, including VDL2, VHF ACARS, FLARM/OGN/ADS-L, HFDL, Iridium and Inmarsat Aero">
  <img src="docs/images/android-v2x.png" width="260" alt="A V2X board's card with the 802.11bd (NGV) detector set to Candidates">
  <img src="docs/images/android-flash.png" width="260" alt="Flash tab: a board on the hub and the firmware bundled with the app">
</p>

*Capturing aircraft and V2X, the RTL-SDR preset list, a V2X board's card and the Flash tab, on a Samsung Galaxy S10. Test identities only; the GPS was off for these pictures.*

## Quick start

### Try it without hardware

Needs Docker with Compose.

```bash
git clone https://github.com/oshri-almog/esp32c5-kismet-wifi-interface
cd esp32c5-kismet-wifi-interface
docker compose --profile demo up demo
```

Open http://localhost:2501 and log in as `demo` / `demo`. A fake board shows three access points, one on 2.4 GHz and two on 5 GHz. For the other radios, put `ESP32C5_DEMO=zigbee` or `ESP32C5_DEMO=btle` in front of the last command:

```bash
ESP32C5_DEMO=btle docker compose --profile demo up demo
```

With `sudo`, as on a Raspberry Pi, the variable goes after it (`sudo ESP32C5_DEMO=btle docker compose ...`); in front of `sudo` it never reaches Compose, and the demo starts on Wi-Fi.

In PowerShell, set the variable first; it stays set until you close the window:

```powershell
$env:ESP32C5_DEMO = "btle"
docker compose --profile demo up demo
```

Or, in any shell, put the line `ESP32C5_DEMO=btle` in a file named `.env` next to `compose.yaml`.

`ESP32C5_DEMO=its` shows ITS-G5 (V2X) stations. The published images have ITS-G5 from `v0.2.0` on; a `demo` image pulled before that, from `v0.1.0`, has none, so pull the current one first with `docker pull ghcr.io/oshri-almog/esp32c5-kismet:demo`. To try your own changes, build the image with `docker build -f docker/Dockerfile --target demo -t ghcr.io/oshri-almog/esp32c5-kismet:demo .` before `docker compose`, which then uses the local build.

The first start pulls the published demo image, `ghcr.io/oshri-almog/esp32c5-kismet:demo`, about 76 MB for `0.3.0` (the `v0.1.0` one was about 60 MB), with no login. It is built for amd64 and arm64, so a Raspberry Pi needs a 64-bit OS. <!-- VERIFY: the demo's pull on the Pi (arm64); it was run on Docker Desktop (amd64) only -->

### Raspberry Pi or Linux, boards plugged in

1. Get this repository:

   ```bash
   git clone https://github.com/oshri-almog/esp32c5-kismet-wifi-interface ~/esp32c5-kismet-wifi-interface
   ```

2. Give your user access to the boards' ports. On Debian and Raspberry Pi OS, `/dev/ttyACM*` belongs to the `dialout` group; without it, flashing on this machine in step 3 stops with `Permission denied` and a source fails with `cannot open /dev/ttyACM0: Permission denied`. If `id` does not list `dialout`, add yourself, then log out and back in so the change applies (the test Pi's user was in the group already, so this step was not needed there):

   ```bash
   sudo usermod -aG dialout $USER
   ```

3. Flash each board. The easiest way is the [web flasher](https://oshri-almog.github.io/esp32c5-kismet-wifi-interface/), which needs nothing installed: open it in Chrome or Edge 89 or newer on a desktop computer, plug the board in by its native USB port, press **Install**, choose the board's port and wait until it is done. The computer does not have to be the Pi: you can flash on a PC and move the board to the Pi afterwards. Stop anything that has the board's port open first, and back up the board's flash if you may want its old firmware back; [Flashing the firmware](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Flashing-the-Firmware) shows how, and how to write a release's image with esptool instead. A board last used for Zigbee or Thread can come up deaf to Wi-Fi after the flash: run a Wi-Fi source on it before you flash it, or afterwards run a BLE source on it and then the Wi-Fi source.

   Or build and flash the firmware on this machine, from an ESP-IDF 5.5 shell. Change `/dev/ttyACM0` to the board's port:

   ```bash
   cd ~/esp32c5-kismet-wifi-interface/firmware
   idf.py set-target esp32c5
   idf.py -p /dev/ttyACM0 flash
   ```

   To flash on another machine with ESP-IDF instead, run the same `idf.py` commands from its copy of `firmware/`, with its port name, for example `COM14` on Windows.

   A board flashed from the [Wireshark project's browser flasher](https://oshri-almog.github.io/esp32c5-wireshark-sniffer/) (its firmware 1.2.0) works too: a test board with the 1.2.0 image the flasher installs, written with esptool, captured Wi-Fi, 802.15.4 and BLE under both helpers, with earlier versions of them; that browser flasher itself was not used in the tests. A board that streams but never gets in sync with the helper needs this project's firmware.

4. Build Kismet with the `esp32c5` source and install it into your home directory. The `make` step took about 78 minutes on a Raspberry Pi 4 with 8 GB:

   ```bash
   sudo apt-get update
   sudo apt-get install -y build-essential git pkg-config autoconf automake python3 libwebsockets-dev zlib1g-dev libnl-3-dev libnl-genl-3-dev libcap-dev libpcap-dev libnm-dev libdw-dev libsqlite3-dev libsensors-dev libusb-1.0-0-dev libmosquitto-dev libpcre2-dev libssl-dev
   git clone https://github.com/kismetwireless/kismet.git ~/src/kismet
   git -C ~/src/kismet checkout kismet-2026-10-R1
   git -C ~/src/kismet apply ~/esp32c5-kismet-wifi-interface/kismet/patches/*.patch
   sh ~/esp32c5-kismet-wifi-interface/kismet/add-to-kismet.sh ~/src/kismet
   cd ~/src/kismet
   ./configure --prefix=$HOME/kismet-install --disable-python-tools --disable-librtlsdr --disable-ubertooth --disable-bladerf --disable-btgeiger
   nice make -j4
   make install INSTUSR=$(id -un) INSTGRP=$(id -gn) SUIDGROUP=$(id -gn)
   ```

   The package list has not been tried on a freshly installed system, where more may be missing; `configure` names any library it cannot find. Kismet's compiler needs about 1.5 GB of memory per job; with less than 8 GB, use fewer jobs than `-j4`.

5. Set Kismet's web login before the first start. Change `admin` and the password:

   ```bash
   mkdir -p ~/.kismet
   printf 'httpd_username=%s\nhttpd_password=%s\n' admin 'choose-a-long-password' > ~/.kismet/kismet_httpd.conf
   chmod 600 ~/.kismet/kismet_httpd.conf
   ```

6. Start Kismet with one board on Wi-Fi, in a folder of its own, because Kismet writes its log into the folder it starts in:

   ```bash
   mkdir -p ~/kismet-logs
   cd ~/kismet-logs
   ~/kismet-install/bin/kismet --no-ncurses -c esp32c5-ttyACM0
   ```

   Use `esp32c5zigbee-ttyACM0`, `esp32c5btle-ttyACM0` or `esp32c5its-ttyACM0` for the other radios, and one `-c` per board. Then open `http://<the Pi's address>:2501` and log in.

> **Warning:** until a login is set, the first person to open Kismet's web page chooses it. Step 5 sets it; if you skipped it, open the page yourself straight away.

### Boards on Windows, Kismet elsewhere

You need boards with this project's firmware (the [web flasher](https://oshri-almog.github.io/esp32c5-kismet-wifi-interface/) installs it from Chrome or Edge on this PC), a Kismet with the `esp32c5` source running somewhere this PC can reach (a Pi, a Linux machine, WSL2 or Docker Desktop), and an API key from it with the `datasource` role. In PowerShell, with Python 3.10 or newer:

```powershell
git clone https://github.com/oshri-almog/esp32c5-kismet-wifi-interface
cd esp32c5-kismet-wifi-interface
python -m pip install -r requirements.txt
python -m esp32c5_kismet.remote --list
$env:KISMET_CAP_APIKEY = "3F9A6C1E07B24D58A1C9E2F4608B7D35"
python -m esp32c5_kismet.remote --connect 192.168.1.50:2501 --source esp32c5-COM14
```

Change `192.168.1.50` to the Kismet machine's address (`127.0.0.1` for Kismet in WSL2 or Docker Desktop on the same PC; [Guide: Windows boards to a Pi](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Guide-Windows-Boards-to-a-Pi) feeds a Pi across the network), `3F9A6C1E07B24D58A1C9E2F4608B7D35` to your key, and `COM14` to the port `--list` shows. The key goes in an environment variable to keep it off the helper's command line, which Task Manager can show. A Kismet login works too; [Install on Windows](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Install-on-Windows) shows both. Add a `--source` for each board: `esp32c5zigbee-COM15` or `esp32c5btle-COM15` for the other radios. Stop the helper with Ctrl+C. [Remote capture](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Remote-Capture) shows how to make the key.

### Boards and dongles on an Android phone, Kismet elsewhere

You need a Kismet with the `esp32c5` source type that the phone can reach (the Docker image, or a source build), an API key from it with the `datasource` role, and a powered USB hub at the phone with the boards and RTL-SDR dongles on it.

1. Install `kismet-remote-<version>.apk` from the [Releases](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/releases) page.
2. In the app's **Settings**, give the Kismet server's address, its web port (2501) and the API key, and allow the location permission and background running.
3. On the **Capture** tab, press **Allow** on each board's and dongle's card, choose each board's radio and each dongle's preset, and press **Start capture**. A board without the firmware can be flashed from the **Flash** tab first.

[Android App](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Android-App) has every setting, and what Kismet sees.

## Documentation

The [wiki](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki) covers installation on each platform, every feature and step-by-step guides. Good places to start:

- [Choosing a setup](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Choosing-a-Setup) and [Hardware](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Hardware)
- [Flashing the firmware](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Flashing-the-Firmware): the [web flasher](https://oshri-almog.github.io/esp32c5-kismet-wifi-interface/), a release's image with esptool, or your own build
- [Try it without hardware](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Try-It-Without-Hardware) and [First capture](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Guide-First-Capture)
- [Building Kismet with ESP32-C5 support](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Building-Kismet-with-ESP32-C5-Support)
- [Wi-Fi](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Wi-Fi-Capture), [Zigbee and Thread](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Zigbee-and-Thread-Capture), [Bluetooth LE](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Bluetooth-LE-Capture) and [ITS-G5 (V2X)](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/ITS-G5-Capture) capture
- The [Android app](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Android-App), [Aircraft and radiosondes](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Aircraft-and-Radiosondes) and the app's [JSON contracts](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/JSON-Contracts)
- [Source definitions](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Source-Definitions), [Channel control](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Channel-Control) and [Remote capture](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Remote-Capture)
- [How it works](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/How-It-Works), the [FAQ](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/FAQ) and [Troubleshooting](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Troubleshooting)

The wiki's source lives in [`docs/wiki/`](docs/wiki) in this repository; changes to the documentation go there.

## What is in here

| Path | What it is |
|---|---|
| [`firmware/`](firmware) | ESP-IDF 5.5 project for the board: one radio per boot, a line protocol over the native USB port |
| [`kismet/`](kismet) | The Kismet side, GPL-2.0-or-later: `datasource_esp32c5.h` (the `esp32c5` source type for the server), `capture_esp32c5/` (the C helper `kismet_cap_esp32c5`), the ITSG5 phy for ITS-G5 (V2X: `phy_itsg5.cc` with its decoder `its_decode.c`), the extension of Kismet's ADSB phy for the app's aircraft links (`phy_adsb_ext.cc`), the RADIOSONDE and IRIDIUM phys (`phy_radiosonde.cc`, `phy_iridium.cc`), their web UI modules in `http_data/`, `add-to-kismet.sh`, which adds all of them to a Kismet source tree and fixes seven upstream bugs in Kismet's capture framework and one in its ADSB phy's JSON path, and `patches/`, four upstream Kismet fixes from after `kismet-2026-10-R1` |
| [`esp32c5_kismet/`](esp32c5_kismet) | The Python remote helper, `python -m esp32c5_kismet.remote`, for boards on Windows or any other OS with Python |
| [`android/`](android) | The Android app, Kismet Remote (Kotlin): ESP32 boards and RTL-SDR dongles on a phone's USB hub as Kismet remote sources, and a firmware flasher. `android/native/` builds libusb, librtlsdr (with a patch to open a device from Android's file descriptor), rtl_433 and the app's other decoders for it; `android/build-env/` is its build environment |
| [`docker/`](docker), [`compose.yaml`](compose.yaml) | The Docker image (Kismet with the C helper and the project's phys, and a demo target with the fake board) and its Compose file |
| [`tools/fake_board.py`](tools/fake_board.py) | A fake board on a POSIX pseudo-terminal, for trying things without hardware |
| [`tools/sdr_replay.py`](tools/sdr_replay.py) | Replays the app's JSON records into Kismet as a remote RTL-SDR source, for testing Kismet's side without a phone or a dongle |
| [`tools/rf-testgen/`](tools/rf-testgen) | Writes the 802.11p and 802.11bd (NGV) test files for the [cabled RF test](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Guide-Cabled-RF-Test); it writes files only and transmits nothing |
| [`tests/`](tests) | Offline tests of the Python remote helper, a C test harness for the C helper, the ITS-G5 decoder's tests, the aircraft and radiosonde record parsers' tests, Kismet end-to-end tests for both helpers with the fake board, the replays of the app's records into Kismet (`sdr_e2e.sh`, with the records in `tests/sdr/`), the Remote ID test (`rid_e2e.sh`) and a Docker smoke test |
| [`web/`](web) | The web flasher: its page and manifest, which the firmware workflow fills in and publishes to GitHub Pages |
| [`docs/wiki/`](docs/wiki) | The source of the wiki |
| [`.github/workflows/docker.yml`](.github/workflows/docker.yml) | CI: runs the ITS-G5 decoder's tests and the aircraft and radiosonde record parsers' tests; builds the image for amd64 and arm64, runs the smoke test and the Remote ID test in each, and publishes it to `ghcr.io/oshri-almog/esp32c5-kismet` for version tags and manual runs (first for `v0.1.0`) |
| [`.github/workflows/firmware.yml`](.github/workflows/firmware.yml) | CI: builds the firmware and the web flasher's site, publishes the site from `main`, and attaches the merged image to the release of each version tag |
| [`.github/workflows/wiki.yml`](.github/workflows/wiki.yml) | Copies `docs/wiki/` to the GitHub wiki whenever it changes on `main` |
| [`.github/workflows/android.yml`](.github/workflows/android.yml) | CI: builds the firmware for the ESP32-C5 (and the ESP32-S3 when configured), then the Android app with it bundled, runs the ADS-B demodulator and the native decoders on recordings and the app's unit tests, and uploads the APK as the `android-app` artifact; for a version tag it attaches the APK, the corresponding source of its GPL programs and their SHA-256 sums to the release |
| [`requirements.txt`](requirements.txt) | The Python packages the remote helper needs |

## Requirements

- **Boards:** ESP32-C5 boards connected by their native USB port (USB-Serial-JTAG, USB ID `303a:1001`), with at least 2 MB of flash. For several boards, a powered USB hub.
- **Kismet server:** Linux. Either Kismet built from source at `kismet-2026-10-R1` (with the upstream fixes in `kismet/patches/`) with `kismet/add-to-kismet.sh` applied (needs `autoconf`, `automake` and `python3` besides Kismet's own build dependencies, and about 1.5 GB of memory per compile job), or Docker on amd64 or arm64 (a 64-bit OS on a Raspberry Pi).
- **Python remote helper:** Python 3.10 or newer, with `pyserial>=3.5`, `msgpack>=1.0` and `websocket-client>=1.9.1` from [`requirements.txt`](requirements.txt). The helper has run with real boards on Python 3.13 (3.13.2 on Windows 11, 3.13.5 on the Pi), and its tests also on 3.12.3; an earlier version of it also passed its tests and captured on the Pi on 3.10, 3.11 and 3.12. On Debian and Ubuntu, install the packages with pip into a virtual environment: the distributions' websocket-client is older than this.
- **Android app:** a phone with Android 8 or newer, 64-bit ARM (`arm64-v8a`) and USB host (OTG), a powered USB hub, and, for the RTL-SDR presets, dongles that librtlsdr supports, each with an antenna for its band. HF (HFDL) needs an RTL-SDR Blog V4 or V4 Lite, or a dongle such as the Blog V3 that the app can sample directly on the RTL2832U's Q branch ([Hardware](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Hardware#rtl-sdr-dongles-for-the-android-app)). Kismet takes ADS-B (1090 MHz) and rtl_433 records by itself. UAT and the radiosondes need a Kismet built from `v0.2.0` or later, and the other aircraft links and the IRIDIUM phy one built from `v0.3.0` (the `0.3.0` or `latest` image, or a source build with this version's `add-to-kismet.sh`); a Kismet without them keeps those records only in the kismetdb's `data` table.
- **Flashing:** Chrome or Edge 89 or newer on a desktop computer for the [web flasher](https://oshri-almog.github.io/esp32c5-kismet-wifi-interface/), or esptool for a release's image. Nothing to build.
- **Firmware build**, only to build it yourself: [ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/release-v5.5/esp32c5/get-started/index.html) 5.5 (the firmware was built with 5.5.5). <!-- VERIFY: the Espressif release-v5.5 get-started link resolves for the ESP32-C5 (the same link as on Flashing-the-Firmware) -->

## Known limitations

- **One radio and one channel at a time per board.** Use several boards to watch several radios or channels at once.
- **Not in a Kismet release yet.** Kismet has to be built from source with `add-to-kismet.sh` and the upstream fixes in `kismet/patches/`, or run from the Docker image.
- **Kismet does not run on Windows**, and Docker Desktop cannot see USB boards by itself. On Windows the tested route is the Python remote helper, feeding a Kismet in WSL2, in Docker Desktop or on another machine such as a Raspberry Pi; attaching boards to WSL with usbipd has not been tried.
- **ITS-G5 (V2X) is not yet shown on hardware.** It relies on undocumented functions of Espressif's PHY library, and no board has received an ITS-G5 frame yet; signal and noise at 10 MHz, and hopping between its channels, are unchecked. It needs an ESP32-C5 (an ESP32-S3 has no 5 GHz radio), and C-V2X (LTE-V2X, 5G NR-V2X) cannot be received at all. The ESP32-C5's datasheet specifies its 5 GHz radio up to 5885 MHz only; the ITS-G5 control channel is at 5900 MHz.
- **802.11bd (NGV) packets cannot be decoded**, with any firmware: only the 802.11p-format frames of Release 2 stations are, and the experimental NGV detector, which can at most count NGV packets, has not been tried with an NGV signal.
- **The aircraft, satellite and radiosonde links have not been received on the air.** The app's decoders and Kismet's side were checked with test recordings, replays and a cabled bench only; real traffic may hold what the recordings do not. HF has not been tried on a Blog V4 or V4 Lite, and OGN is not decoded in the APK. [Aircraft and Radiosondes](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Aircraft-and-Radiosondes#limits) has the rest.
- **Bluetooth LE is advertising only**, and legacy advertising at that: no connections, no BLE 5 extended advertising, and no Bluetooth Classic. Every BLE packet is reported on channel 37, and Kismet counts repeated advertisements as duplicates, so per-device packet counts stay low.
- **Throughput.** The USB link carries a few hundred kB/s (the firmware's estimate, not measured). On a busy channel the board drops whole frames, and its drop counters are only on its UART log.
- **Wi-Fi metadata** is channel, frequency, signal and noise; no data rate, MCS or bandwidth. Frames with a bad checksum are not captured.
- **Every Espressif chip on native USB has the same USB ID.** With other ESP32 boards plugged in, name the board's port in the source definition.
- **macOS and the BSDs are untested.** The C helper finds boards by itself only on Linux; elsewhere you name the port.
- **A board that was on 802.15.4, mainly one flashed while on it, can come up deaf to Wi-Fi**: its source says it is capturing, but no packet arrives. A reset does not clear it; switching the board to BLE and back does, for example by running a BLE source on it once and then the Wi-Fi source again. To avoid it, run a Wi-Fi source on a board before you flash it.
- **A radio switch can hang a board.** On the test Pi one board sometimes stopped answering after a radio switch, mostly at a Kismet start with sources for mixed radios, until it was reset with esptool or replugged; the cause is not known ([Troubleshooting](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Troubleshooting#a-board-stops-answering-after-a-radio-switch)).
- **Kismet's own limits.** Its kismetdb log stores frequency 0 for every 802.15.4 and BLE packet (the device records are right); a remote source closed in Kismet comes back when its helper reconnects, so stop the helper instead; and a BLE advertiser whose advertising data ends in zero padding never becomes a device. [Troubleshooting](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Troubleshooting) has these and more.

## Help needed

Most of this project has been tested in a lab, not in the field. The boards and dongles have been fed from a fake board, from recorded captures, and from a HackRF playing synthetic signals **over a cable through attenuators** — never over the air, because transmitting on these frequencies is illegal and, for the aircraft and drone links, dangerous. What is missing is **reception of real signals in the places where they actually occur**. If you are somewhere these signals are on the air and you are authorised to receive them, your reports would help the most.

The end-to-end test harness, the hardware, the wiring and the procedures are in **[`tests/e2e/`](tests/e2e/)**. The automated, no-hardware tests are the `tests/*.sh` scripts, run by CI.

**Real-world (not lab) tests still needed**, roughly in order of how useful they are:

- **ITS-G5 / V2X on hardware.** No ESP32-C5 has yet received a real 802.11p frame — there is no V2X traffic near the test site. Needed: a board near real ITS-G5 traffic (a motorway with equipped vehicles or roadside units in Europe), to confirm reception, signal and noise at 10 MHz, and channel hopping. And, where an 802.11bd (NGV) station transmits, whether the experimental NGV detector counts its packets.
- **Aircraft on the air.** ADS-B (1090 MHz) has been received live; the newer links have not. Needed, near real traffic: **UAT 978 MHz** (used in the United States only), **VDL2**, **VHF ACARS**, **HFDL**, **FLARM/OGN/ADS-L** (near a gliding site), **Inmarsat Aero** and **Iridium**. Real traffic may hold fields, message types and edge cases the synthetic recordings do not. OGN is not decoded in the APK (no LDPC table); confirming that OGN packets are seen but not sent is useful too.
- **Radiosondes on the air.** Live reception of an RS41, M20, iMet or DFM sonde during a real launch (meteorological offices launch twice a day), to confirm the decoders and the track on Kismet's map.
- **HF on a Blog V4 / V4 Lite dongle.** The bench dongle was a Blog V3 (R820T, direct sampling). The V4's built-in upconverter path for HFDL has not been tried on hardware.
- **Drone Remote ID from a real drone.** Kismet R1 decodes Open Drone ID from the boards' Wi-Fi and BLE captures; this was checked with the fake board and one board-to-board test, not a commercial drone.
- **The field setups.** Longer runs on battery, more phones and Android versions, a Raspberry Pi in a vehicle, ESP32-S3 boards on a phone, and 802.15.4 (Zigbee/Thread) near real traffic.
- **Other platforms.** Kismet and the helpers on macOS, the BSDs, Fedora and Arch; boards attached to WSL with usbipd.

Reports of what worked and what did not, captures (where you may share them), and fixes are all welcome — see [Contributing](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Contributing). Please do not transmit any of these signals to test reception: receive real ones, or use the cabled bench in [`tests/e2e/`](tests/e2e/).

## Changes from the Wireshark project's firmware

The firmware started as that of [esp32c5-wireshark-sniffer](https://github.com/oshri-almog/esp32c5-wireshark-sniffer) (its release 1.2.0), and the board speaks the same line protocol in both projects. This project's [web flasher](https://oshri-almog.github.io/esp32c5-kismet-wifi-interface/) and releases install the firmware with these changes; that project's flasher installs its 1.2.0. The changes made here:

- **Bluetooth LE CRC.** The firmware computes each advertising packet's CRC and marks it "CRC checked" and "CRC valid". Kismet drops BLE packets whose CRC it cannot trust; the helpers repair packets from the older firmware, which leaves the CRC zeroed.
- **Longer command lines:** up to 255 characters, from 63.
- **All 42 Wi-Fi channels fit in one list.** The list held 39, so a full range lost channels 169, 173 and 177.
- **A channel list that does not fit is refused**, instead of being cut short without a word.
- **ITS-G5 mode** (`MODE ITS`), receive only, with its own link type, 147, so that a host can tell it from Wi-Fi, and an experimental 802.11bd (NGV) detector that a host turns on with `START ... NGV=CAND` or `NGV=ALL`.
- **The same source builds for the ESP32-S3** (2.4 GHz Wi-Fi and BLE only); see [`firmware/README.md`](firmware/README.md).

The serial stream code of the Python remote helper, `esp32c5_kismet/board.py`, started as that project's `host/sniffer.py`.

## Funding needed

Adding new features to this project requires funding. It pays for:

- **AI credits** used to develop the new features.
- **Hardware** to develop and test them on.

**Donate with Bitcoin** (Bitcoin network only):

```
bc1q4k3rq77p53gj8c92789mrc4t92hp73zqrldvfe
```

**Gift a Claude subscription:** buy one at [claude.ai/gift](https://claude.ai/gift) and have it emailed to
[Sponsorships.GitHub@almog.me](mailto:Sponsorships.GitHub@almog.me). Please don't post gift links in public issues.

Community requests are welcome. To suggest or fund a feature, or to donate hardware, please open an
[issue](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/issues) and say which feature you are interested in.

## Licence and credits

MIT, see [LICENSE](LICENSE), except the [`kismet/`](kismet) directory, which is GPL-2.0-or-later because it is written to become part of Kismet and links against Kismet's capture framework; see [`kismet/COPYING.md`](kismet/COPYING.md). The Docker image contains Kismet and is GPL-2.0-or-later too. So is [`android/native/`](android/native), which builds librtlsdr, rtl_433 and the app's other decoders into the Android app (but for one patch to a GPL-3.0-or-later decoder, which is GPL-3.0-or-later too). The app's APK is an aggregate of programs under their own licences: the app MIT, its native library GPL-2.0-or-later, the decoders GPL-2.0-only, GPL-3.0 or GPL-3.0-or-later, with MIT, BSD and Apache-2.0 parts; see [`android/native/COPYING.md`](android/native/COPYING.md).

Built on [Kismet](https://www.kismetwireless.net/docs/readme/intro/kismet/) by Mike Kershaw (dragorn) and contributors, and on Espressif's ESP-IDF. The web flasher runs on ESPHome's [ESP Web Tools](https://esphome.github.io/esp-web-tools/). Prior art and everything this project stands on are in [CREDITS.md](CREDITS.md).

Only capture on networks and devices you own or are authorised to test.
