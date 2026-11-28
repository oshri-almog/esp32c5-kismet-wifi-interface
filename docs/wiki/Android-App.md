The Android app, **Kismet Remote**, turns a phone into a remote capture node: ESP32-C5 or ESP32-S3 sniffer boards and RTL-SDR dongles (rtl_433 sensors, or ADS-B from aircraft) on a USB hub plugged into the phone, each one a source of a Kismet server elsewhere, with every packet placed where the phone's GPS says it was. It also flashes the sniffer firmware onto the boards, from the phone. This page covers what it needs, how to set it up, what Kismet sees, the flasher, how it works inside and how to build it.

> **Note:** Only capture on networks and devices you own or are authorised to test, and only flash boards you own.

## What it does

| | |
|---|---|
| **ESP32 boards** | Each board on the hub is an `esp32c5` source, on Wi-Fi, Bluetooth LE, 802.15.4 or V2X (ITS-G5, ESP32-C5 only), the same as under the [C helper or the Python remote helper](Remote-Capture). Kismet hops its channels; a V2X source stays on 180 unless told otherwise ([V2X](#v2x)). |
| **RTL-SDR dongles** | Each dongle runs [rtl_433](https://github.com/merbanan/rtl_433) on a frequency you choose (a preset or your own), as an `rtl433` source: Kismet's own source type for rtl_433, built into every Kismet server. Or, on the **ADS-B** preset, it receives aircraft on 1090 MHz as an `rtladsb` source, Kismet's own type for ADS-B. |
| **Phone GPS** | Every packet carries the phone's position in Kismet's GPS block, so Kismet places each device where the phone was when it heard it. |
| **Remote capture** | Kismet's websocket on its web port (2501), with an API key that has the `datasource` role, or a Kismet login. One connection per board or dongle, which comes back by itself when it drops. |
| **Flasher** | Writes the sniffer firmware to a board on the hub through its native USB port, as esptool does: the build bundled with the app, the one the [web flasher](https://oshri-almog.github.io/esp32c5-kismet-wifi-interface/) publishes, or a `.bin` file on the phone. |
| **Runs with the screen off** | A foreground service with a notification, which holds a wake lock and a Wi-Fi lock while it captures. |

<p>
  <img src="https://raw.githubusercontent.com/oshri-almog/esp32c5-kismet-wifi-interface/main/docs/images/android-capture.png" width="260" alt="Capture tab: the Kismet server, the phone GPS card and an RTL-SDR dongle on the UAT 978 MHz preset">
  <img src="https://raw.githubusercontent.com/oshri-almog/esp32c5-kismet-wifi-interface/main/docs/images/android-rtl-presets.png" width="260" alt="An RTL-SDR card with its presets: ISM bands, ADS-B 1090 MHz, UAT 978 MHz, radiosondes and a custom frequency">
  <img src="https://raw.githubusercontent.com/oshri-almog/esp32c5-kismet-wifi-interface/main/docs/images/android-flash.png" width="260" alt="Flash tab: a board on the hub and the firmware bundled with the app">
</p>

*The Capture tab, an RTL-SDR dongle's presets and the Flash tab, on a Samsung Galaxy S10 (2026-11-28). The Kismet address and the GPS position are covered in the first picture.*

## What was tested

On 2026-11-22, with a Samsung Galaxy S10 (SM-G973F, Android 12, arm64) and a powered USB hub that also charged the phone. On the hub: five ESP32-C5 boards and two RTL-SDR dongles (Realtek RTL2838UHIDIR, R820T tuner, serials `00000315` with a 315 MHz antenna and `00000433` with a 433.92 MHz one). Kismet ran on a PC in the project's Docker image (`ghcr.io/oshri-almog/esp32c5-kismet:latest`), which the phone reached over Tailscale.

- **Flasher.** The five boards were running another firmware: each answered every command with `ERR command`. The app flashed all five, one after another, with its bundled build of the sniffer firmware: each in about 14 s from the button (the 1.08 MB app in about 10 s of it), every region checked by MD5, and each board came back running the sniffer firmware with no replugging. *Detect chip* read each one as an ESP32-C5.
- **Capture.** Four boards on Wi-Fi and one on Bluetooth LE, all at once: all five sources were capturing within a few seconds of the start. Kismet hopped the four Wi-Fi boards across all 42 channels at 5 per second, the list split between them. In the first 50 s Kismet had 191 devices, 165 Wi-Fi and 26 Bluetooth LE, and 98 of them already had a location: the phone's, from a 13-satellite fix.
- **rtl_433.** Both dongles opened through the app and fed rtl_433 at 1024 kS/s. A recording first: rtl_433 reading `Acurite_899_457mm_short_433.92M_250k.cu8` from the [rtl_433 test set](https://github.com/merbanan/rtl_433_tests), through the app, made Kismet create the device `Acurite-Rain899-15536` (Kismet's RFSENSOR phy), with the phone's location. Then a real remote, which the Mayhem app on the same phone decoded as *Princeton, ID 42A98*, and the first version of the app did not: two causes, both found from the samples the app recorded (rtl_433's `-w`). The tuner's automatic gain, rtl_433's default, ran the R820T so hot that about a tenth of all samples clipped, noise alone, all the time; a fixed gain of 30 to 40 dB left them clean (none clipped). And the remote's timing (pulses of 350 and 1045 µs) lies outside rtl_433's own decoder for these remotes (*Generic Remote*: 464 and 1404 µs, ±200). With a 40 dB gain, now the default, and the app's decoder for these remotes, the presses reached Kismet as the device `Princeton-42A98`, from both dongles, at the phone's position.
- **A board's switch while capturing.** One Wi-Fi board switched off: Kismet showed its source in error with *turned off on the phone*, and the other six sources went on; the Flash tab then read its chip while the others captured; switched on again, it was capturing within a second, under the same uuid, hopping as before. Another board moved from Wi-Fi to BLE and back while capturing: each time the source of the old radio stopped (*restarting with new settings from the phone*) and the one of the new radio started, the Wi-Fi source going on with its packet count.
- **Changing a dongle's frequency while capturing.** The 315 MHz dongle from 433.92 MHz to the 315 MHz preset, to a custom 315.05 MHz and back: each time Kismet showed the new frequency as the source's channel within 10 s, under the same uuid, and the other six sources went on.
- **ADS-B.** Checked in parts. The app's demodulator, built on a PC from the same source, found 133 Mode S frames with a good CRC in dump1090's recording `testfiles/modes1.bin` (CI runs this check). Those frames, sent to Kismet as the app sends them, as an `rtladsb` source, became the aircraft `4d2023` in Kismet's ADSB phy. On the phone the 433.92 MHz dongle switched to the ADS-B preset while capturing: Kismet showed it as an `rtladsb` source on `1090MHz`, and the app fed the demodulator at 1963 kS/s (2 MS/s asked). It heard no aircraft in about 4 minutes, at automatic and at the highest gain, as there were none in range: no aircraft flew within about 100 km of the test site, and the antenna was made for 433 MHz and indoors. So **ADS-B from the air has not been received by the app yet**; for that, an antenna for 1090 MHz with a view of the sky, somewhere aircraft fly.
- **Logins.** A web login, and an API key with the `datasource` role made with `auth/apikey/generate.cmd` (see [Remote Capture](Remote-Capture)).
- **Kismet restarting.** With all seven sources running, `docker restart` of the Kismet container: all seven were back within 6 s, under the same names and uuids.
- **Load.** With the screen off, the app used about 46% of one CPU core for the five boards (about 600 packets a second together), and each rtl_433 about 10% at 1024 kS/s.

Not tested yet: ESP32-S3 boards on the phone, in capture and in the flasher (the flasher's S3 steps follow esptool's, but have not run); 802.15.4 (Zigbee, Thread) on the phone; V2X on the phone or on any board (it came after this run, and its unit tests are all that has run of it); TLS (`wss://`); unplugging and replugging a board or a dongle while the capture runs; a board that reboots into another USB address; long runs on battery; other phones and other Android versions; a phone without a hub of its own power.

## What you need

- **An Android phone with USB host (OTG)**, Android 8 or newer, 64-bit ARM (`arm64-v8a`; the app is built for that only). Most phones from the last years have both.
- **A powered USB hub.** A phone cannot power several boards and dongles by itself. A hub that also charges the phone (USB-C with power delivery) lets it run for as long as there is power.
- **Boards with the sniffer firmware**, which the app can flash itself (see "The flasher"), and RTL-SDR dongles that librtlsdr supports (RTL2832U with an R820T/R828D, E4000, FC0012, FC0013 or FC2580 tuner).
- **A Kismet server with the `esp32c5` source type** for the boards: the project's Docker image, or Kismet built as [Building Kismet with ESP32-C5 Support](Building-Kismet-with-ESP32-C5-Support) shows. The `rtl433` type is in every Kismet; no rtl_433 or librtlsdr is needed on the server, as the phone runs them.
- **A network path from the phone to Kismet's web port**: the same Wi-Fi, a VPN such as Tailscale or WireGuard, or the phone's mobile data to a Kismet that can be reached from there. The capture crosses it unencrypted unless Kismet is behind TLS (see [Remote Capture](Remote-Capture), "Security and firewalls").

## Install

**Download:** each version's APK, `kismet-remote-<version>.apk`, is on the project's [Releases](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/releases) page, with its SHA-256 and the corresponding source of the GPL programs in it. Open the release on the phone, tap the APK, and allow installs from the browser when Android asks; or install it from a computer with `adb install kismet-remote-<version>.apk`. A release APK is signed with the project's release key, so a newer one installs over it and keeps its settings.

Every push to `main` also builds the APK in the workflow `.github/workflows/android.yml` (the artifact `android-app` of each run; downloading it needs a GitHub login), and you can build it by hand (see "Building the app"). Those builds are signed with a debug key unless the build is given the release keystore (`KR_KEYSTORE`, `KR_KEYSTORE_PASSWORD`, `KR_KEY_ALIAS`, `KR_KEY_PASSWORD`), so to switch between a release APK and such a build, uninstall the app first.

## Set it up

1. **Settings.** The Kismet server's address and web port (2501), and the login: an API key with the `datasource` role (recommended; [Remote Capture](Remote-Capture), "Step 1: Create an API key", shows how to make one) or a Kismet user and password. The **node name** starts the name of each source, so that Kismet tells this phone's sources from others'; it defaults to the phone's model. **Send the phone's GPS position with every packet** is on by default.
2. **Allow the location permission** when the app asks, for the GPS. Without it the capture runs without positions.
3. **Allow background running** (Settings, the button at the bottom) so that Android does not stop the capture to save battery.
4. **Capture.** The tab lists every board and dongle on the hub. The first time, each needs Android's permission: press **Allow** on its card, or let the start ask for them one by one. Ticking *Always open Kismet Remote when ... is connected* in Android's dialog makes Android give the app the device by itself from then on, also when a board comes back after a reboot.
   - **A board:** its switch, on or off, and its radio: Wi-Fi, BLE, Zigbee or V2X. Both apply at once while the capture runs: switched off, the board's source stops (Kismet shows it in error, *turned off on the phone*) and the app lets the board go, so it can be flashed meanwhile; switched on, it starts again under the same uuid; on another radio, it restarts on that radio, under that radio's uuid. The other boards go on undisturbed. For Wi-Fi, Zigbee and V2X, the channels Kismet is to hop, as a list or ranges (`1,6,11`, `1-13`, `36-64`); empty means every channel of the radio, but on V2X the control channel 180 alone ([V2X](#v2x)). A list is kept when the radio changes only if it still parses for the new radio, and never to or from V2X. Optionally its name in Kismet. The channels and the name change while the board is off, or before the start, and apply when it is switched on.
   - **A dongle:** on or off; its frequency, one of the presets (315, 345, 433.92, 868.3 and 915 MHz for rtl_433, and **ADS-B 1090 MHz** for aircraft) or **Custom**, any frequency from 1 MHz to 6 GHz written as `303.875M`, `868.95MHz` or in Hz; and its **gain**: Auto, 20, 30, **40** (the default) or 49.6 dB. A new frequency or gain takes effect at once, while the capture runs: that dongle's source restarts on it, and the others go on. The card shows the signal level the dongle delivers and how many samples clip, and says when the gain is too high (*the signal clips*) or too low (*very weak*): see "When rtl_433 decodes nothing" below. *More options* holds rtl_433's sample rate (`-s`, 1024k by default, as Kismet's own rtl433 source uses) and any further rtl_433 options, which come after the app's (a `-g` there wins over the chips) and apply from the next start. On ADS-B the dongle runs at 2 MS/s, and `-p <ppm>` there corrects the frequency.
5. **Start capture.** A notification stays while it runs, with the number of sources and packets; its **Stop** button, or the app's, ends it.

A board or a dongle plugged in while the capture runs is started when it appears, unless its switch is off. A source that cannot start (a channel list that does not parse, say) says why on its card.

## What Kismet sees

| | ESP32 board | RTL-SDR dongle, rtl_433 | RTL-SDR dongle, ADS-B |
|---|---|---|---|
| Source type | `esp32c5` | `rtl433` | `rtladsb` |
| Name | `<node>-<last 4 digits of the MAC>`, or the name you gave | `<node>-rtl433-<serial>`, or the name you gave | `<node>-adsb-<serial>`, or the name you gave |
| Definition | `esp32c5-<MAC>:name=...,mode=wifi`, `esp32c5btle-<MAC>:name=...,mode=btle`, `esp32c5zigbee-<MAC>:name=...,mode=zigbee` or `esp32c5its-<MAC>:name=...,mode=its`, the MAC without colons, with `channels="..."` when you set them | `rtl433-<serial>:name=...` | `rtladsb-<serial>:name=...` |
| UUID | `E5C5000M-0000-0000-0000-<MAC>`, M being 1 for Wi-Fi, 2 for 802.15.4, 3 for BLE, 4 for V2X: the one the C helper and the Python helper give the same board, so a board moved from a Pi to the phone is the source Kismet already knows | The one Kismet's own rtl433 helper gives the dongle, from its USB strings and serial number | The one Kismet's own rtladsb helper gives it, likewise |
| Channel | Kismet's, hopped as for any `esp32c5` source ([Channel Control](Channel-Control)) | The frequency, such as `433.920000MHz`; Kismet cannot change it, the app does | `1090MHz` |
| Packets | Radiotap Wi-Fi and V2X, BLE with the radio pseudo-header, 802.15.4 without FCS, as the helpers send them | One JSON record for each line rtl_433 prints, which Kismet's rtl433 phy turns into devices (RFSENSOR) | One JSON record `{"adsb": "*<hex>;"}` for each Mode S frame with a good CRC, as Kismet's rtladsb helper sends it, which Kismet's ADSB phy turns into aircraft |

A dongle that changes between rtl_433 and ADS-B changes its source type, and with it its uuid: Kismet shows the other one as a source in error until Kismet restarts.

Each packet carries the phone's last GPS fix, when it is less than 10 s old: latitude, longitude, altitude, speed, heading and accuracy. Kismet uses it as it would a GPS on its own machine, to place the devices.

## V2X

The **V2X** chip on a board's card puts the board on ITS-G5, the V2X radio of European vehicles and roadside units (IEEE 802.11p at 5.9 GHz). It only receives, and it has not been tried on the phone or on any board yet: see [ITS-G5 Capture](ITS-G5-Capture) for what it receives, what Kismet makes of it and what is still unknown. The Kismet server needs this project's ITSG5 phy to decode the stations; the `rtl433` and `rtladsb` types need nothing extra.

- **The card.** Under the chips, a V2X board's card says *V2X receives ITS-G5 (802.11p, 5.9 GHz) and never transmits. It needs an ESP32-C5 with current firmware.* An ESP32-S3 has no 5 GHz radio, but on USB it looks the same as a C5, so every board is offered V2X; only a board the flasher has just found to be an S3 (by **Detect chip** or a flash) has the chip greyed, with the line *The flasher found this board to be an ESP32-S3, which has no 5 GHz radio: no V2X.*
- **The channels.** The field reads *Channels Kismet hops (empty: 180 alone)*, with `180, or 172-184` as its example and the hint *The even channels 172 to 184 (5860 to 5920 MHz); 180 is the control channel*. Empty, the source offers Kismet the control channel alone, so it stays there. A list or range (`176`, `176,180`, `172-184`) goes to Kismet as the source's `channels=`, which Kismet hops. A channel that is not a V2X one is refused on the card, as in *173 is not a V2X (ITS-G5) channel*. The card shows the channel the source is on, `180`, rather than *hopping 1 channels*.
- **What Kismet sees.** The source `esp32c5its-<MAC>:name=...,mode=its`, with the UUID `E5C50004-0000-0000-0000-<MAC>`, which the C helper and the Python remote helper give the same board. Its packets are the board's radiotap records, handed over as link type 127 with the channel (`180`) and the frequency in the signal block, and the phone's position in the GPS block.
- **What the board is told.** The app sends `MODE ITS`, then `CHANNELS 180` and `START`. Kismet hops a source's one channel five times a second, so on V2X the app does not send the board the channel it was last told on the open port; after a `MODE`, a lost sync, a port that went away or a write that failed, it sends the next one again. The other radios get every hop, as before.
- **A board without the mode.** Firmware from before V2X mode, or an ESP32-S3, goes on answering in the link type of the radio it is on: 127 for Wi-Fi, 256 for Bluetooth LE, 283 for 802.15.4. The card and Kismet then show `<name>: lost sync (the board sends link type 127, not 147); its firmware has no V2X (ITS-G5) mode: flash the current sniffer firmware, on an ESP32-C5 (an ESP32-S3 has no 5 GHz radio)`, in the same words as the C helper and the Python helper, and after 15 s `<name>: no capture from the board <MAC> for 15 seconds: it answers in link type 127, not 147; its firmware has no V2X (ITS-G5) mode: ...`. Flash the board from the Flash tab: the firmware bundled with an app built from the current source has the mode.

The unit tests cover the radio's channels and its link types, the record Kismet is handed (byte for byte against the Python helper's), the definition and UUID, a board without the mode, and when the board is told its channel again. Two of them run the board's own thread against a simulated board behind a stand-in for Android's USB: the handshake, a hop lost while the board reboots, a panic, an unplug and a replug at another address, and a board without the mode left on Bluetooth LE.

## The flasher

The **Flash** tab writes the sniffer firmware to a board on the hub. While the capture runs, it holds the boards that are switched on (the Flash tab marks them *capturing*): switch a board off on the Capture tab to flash it, and the other boards go on capturing. While a board is being flashed, its switch on the Capture tab cannot be turned on.

1. Choose the board.
2. Choose the firmware: the build **bundled with the app** (the ESP32-C5 and, when the app was built with it, the ESP32-S3 build of `firmware/`), **the project's web flasher** (its manifest is downloaded, and each image checked against the SHA-256 in it), or **a `.bin` file on the phone** with its offset (`0x0` for a merged image). The app reads which chip a file is for from its image header.
3. **Switch the board to Wi-Fi first** is on by default: it sends the sniffer firmware's `MODE WIFI` before flashing, as [Flashing the Firmware](Flashing-the-Firmware) advises, because a board flashed while on 802.15.4 can come back deaf to Wi-Fi. A board on other firmware ignores it.
4. **Flash.** The app resets the board into its ROM loader through its USB port (DTR and RTS, as esptool does), asks the ROM which chip it is, refuses a firmware built for another chip, writes each part compressed, checks each against its MD5 and resets the board into the new firmware. **Detect chip** does only the first steps and resets the board back.

The bundled build writes the bootloader, the partition table and the app, and leaves the rest of the flash, the board's stored radio among it, as it was; a merged image at `0x0`, as the web flasher's, erases the stored radio. If a board does not come back after flashing, unplug it and plug it in again. If it does not answer in its ROM loader at all, hold its BOOT button while you plug it in and flash again.

## How it works

```mermaid
flowchart LR
    subgraph phone["Phone: Kismet Remote"]
        B["ESP32 board"] -->|"USB CDC: MODE, CHANNELS, START; PCAP stream"| L["board link (the Python helper's rules)"]
        R["RTL-SDR dongle"] -->|"USB file descriptor"| N["librtlsdr, patched, and an rtl_tcp server on 127.0.0.1"]
        N -->|"rtl_tcp"| P["rtl_433 process: -F json"]
        R -.->|"on 1090 MHz instead"| D["ADS-B demodulator (native)"]
        D -->|"Mode S frames"| S
        G["phone GPS"] --> S
        L --> S["one Kismet source per device"]
        P -->|"JSON lines"| S
    end
    S -->|"websocket on 2501, protocol v3: PACKET with a GPS block"| K["Kismet server"]
```

- **Boards.** Android lets an app at a USB device only through its USB host API, so the app speaks to the board's CDC-ACM interface directly: its bulk endpoints for the stream and the commands, and the control line request only in the flasher. It never touches DTR and RTS while capturing, as they reset the chip. The stream is read by the rules of the Python helper (`esp32c5_kismet/board.py`) and the C helper, step for step: the same handshake, nonce, sync and resync, and the same timings. The Kismet side is a port of the Python helper's `remote.py`: the same open, probe and channel answers, the same hopping and the same messages to Kismet. Unit tests check the frames byte for byte against the Python helper's.
- **Dongles' decoders and level.** rtl_433 runs with `-g <gain>` (40 dB unless the card says otherwise), its own decoders, and `-X` with the app's flex decoder for fast Princeton/EV1527 remotes (`n=Princeton,m=OOK_PWM,s=350,l=1045,r=5000,g=1300,t=200,bits>=24,invert`), whose decodes get the remote's address as `id` before they go to Kismet. The native server counts the clipped samples and the samples' power as it sends them, for the card.
- **Dongles.** An app may not open `/dev/bus/usb` itself. Android hands it a file descriptor of the device, which librtlsdr cannot take as it is: the app's librtlsdr has one function more, `rtlsdr_open_fd()` (`android/native/patches/rtl-sdr-open-fd.patch`), which wraps the descriptor with libusb's `libusb_wrap_sys_device()`. The dongle is then served in the rtl_tcp protocol on a port of 127.0.0.1 of its own, and rtl_433, unmodified and installed with the app, runs as a separate process with `-d rtl_tcp:127.0.0.1:<port>`. A dongle per rtl_433, each in its own process, where rtl_433's global state and its `exit()` cannot touch the app. rtl_433 that exits is started again 3 s later.
- **ADS-B.** rtl_433 does not decode it, so a dongle on the ADS-B preset bypasses rtl_433 and the rtl_tcp server: the app's native library opens it the same way, tunes it to 1090 MHz at 2 MS/s and runs the demodulator of Kismet's rtladsb helper (librtlsdr's `rtl_adsb`, in `android/native/adsb.c`) on every buffer, with its settings: quality 10, five bit errors allowed, only frames whose CRC checks out. The app takes the frames ten times a second and sends each to Kismet.
- **GPS.** Android's GPS provider, once a second.

## Building the app

The app is in `android/`: a Gradle project in Kotlin and Jetpack Compose, and its native parts in `android/native/`. The native sources are not in the repository: `android/native/fetch-sources.sh` fetches them at the versions `android/native/sources.env` pins (libusb 1.0.29, rtl-sdr 2.0.2 with the patch above, rtl_433 25.12) and `android/native/build-native.sh` builds them with the NDK.

The build environment is a Docker image, from Linux, macOS or Windows (Docker Desktop):

```bash
docker build -t esp32c5-kismet-android-build android/build-env
mkdir -p android/dist
docker run --rm -v "$PWD:/src:ro" -v "$PWD/android/dist:/out" esp32c5-kismet-android-build sh /src/android/build-env/build.sh /src
```

`build.sh` builds the native parts, bundles the firmware builds it finds (`firmware/build_c5` and `firmware/build_s3`, ESP-IDF build directories of `firmware/`, or those in `FIRMWARE_BUILDS`), runs the unit tests and leaves `kismet-remote-<version>.apk` in `android/dist`. The first run downloads about 2 GB (the Android SDK and NDK, Gradle and the libraries) and takes about 15 minutes. Without firmware builds the app has no bundled firmware, and its flasher offers the web flasher's and a file.

To build with Android Studio instead, run `android/native/build-native.sh` once (with `ANDROID_HOME` set), then open `android/`.

The ADS-B demodulator can be checked on a PC, without a phone or a dongle, against a recording of 8-bit I/Q at 2 MS/s such as dump1090's `testfiles/modes1.bin`:

```bash
cc -O2 -o adsb_test android/native/test/adsb_test.c -lpthread
./adsb_test modes1.bin
```

It prints each frame it finds and how many; CI runs it on every build. `android/native/` is GPL-2.0-or-later, and so is the APK as a whole, since it holds librtlsdr and rtl_433 ([`android/native/COPYING.md`](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/blob/main/android/native/COPYING.md)).

## Troubleshooting

| What you see | Why, and what to do |
|---|---|
| A board's source says *no capture from the board ... for 15 seconds*, and the log (with *Debug lines in the log* on) shows the board answering `ERR command` | The board runs another firmware. Flash it in the Flash tab. |
| A V2X board's card says *lost sync (the board sends link type 127, not 147); its firmware has no V2X (ITS-G5) mode ...*, or 256 or 283 in place of 127 | The board's firmware is from before V2X mode, or the board is an ESP32-S3. Flash an ESP32-C5 in the Flash tab, or use another radio on an S3 ([V2X](#v2x)). |
| A card says *The app needs permission to use it* | Press **Allow**, and allow it in Android's dialog. Tick *Always open ...* so it is not asked again. |
| *Kismet refused the websocket: 401 Unauthorized* | The API key or the login is wrong, or the key lacks the `datasource` role. |
| *Kismet could not find a datasource driver for incoming remote source 'esp32c5'* in Kismet's messages | The Kismet server lacks the `esp32c5` type: use the project's Docker image or build Kismet with it. |
| *dropped (slow uplink)* on a card | The network does not keep up with the packets; the app drops packets rather than fall behind. Fewer boards, or a faster link. |
| A dongle's card says *nothing decoded yet*, or another app decodes what Kismet does not get | See "When rtl_433 decodes nothing" below. |
| A dongle's card says *the signal clips: lower the gain* | More than 1% of the samples are at the ADC's limits: the receiver is overloaded, and decodes fail. Choose a lower gain (30 or 20 dB). |
| A dongle's card says *the signal is very weak: raise the gain* | The samples barely move: choose a higher gain. |
| A dongle on ADS-B says *no aircraft heard yet* | The card's sample rate should be near 2000 kS/s. Then: are aircraft in range (a flight-tracking site shows them), and does the antenna suit 1090 MHz and see the sky? Try `-g 49.6` under *More options*. |
| The capture stops after a while with the screen off | Allow background running (Settings), and on some phones also exempt the app in the phone's own battery settings. |

### When rtl_433 decodes nothing

1. **The level and the clipping on the card.** The level is the root mean square of the 8-bit samples (0 to 127): 10 to 40 is good. Clipping over 1% means an overloaded receiver, which garbles every signal; Auto can do that next to a phone and a hub, which is why the default is 40 dB. Try 30 dB.
2. **The frequency.** A remote is often a few tens of kHz off its nominal frequency, which rtl_433 copes with at 1024 kS/s; the wrong band is another matter (315 against 433.92 MHz).
3. **The decoder.** rtl_433 25.12 has 284 decoders (31 of them off unless asked for with `-R <number>`), not one for every device. The app adds a decoder for the Princeton PT2262 and EV1527 remotes that run faster than rtl_433's own *Generic Remote* decoder takes; Kismet shows them as `Princeton-<address>`, the 20-bit address as Mayhem shows it. For another device, record what the dongle hears with `-w test_433.92M_1024k.cu8` in *More options*, analyse it on a PC with `rtl_433 -r test_433.92M_1024k.cu8 -A`, and give the flex decoder (`-X ...`) the analysis suggests in *More options*. A decode whose JSON has no `id` field becomes one device in Kismet per model.

## Related pages

- [Remote Capture](Remote-Capture): the API key, and how remote sources behave in Kismet.
- [Source Definitions](Source-Definitions): the options of an `esp32c5` source.
- [ITS-G5 Capture](ITS-G5-Capture): V2X in Kismet.
- [Flashing the Firmware](Flashing-the-Firmware): the other ways to flash a board.
- [Firmware Protocol](Firmware-Protocol): what the app and the helpers say to a board.
