# Sniffer firmware

One ESP-IDF project, `esp32c5_sniffer`, that streams what one radio hears as a live PCAP over the
board's native USB port to the Kismet helpers. It builds for more than one chip from the same
source; which radios a build has depends on the chip.

| Target | Wi-Fi 2.4 GHz | Wi-Fi 5 GHz | 802.15.4 (Zigbee/Thread) | Bluetooth LE adv. | ITS-G5 (802.11p, receive only) | ESP-IDF |
|---|---|---|---|---|---|---|
| **ESP32-C5** (default) | yes | yes | yes | yes | yes, untested on air | 5.5, built and tested with v5.5.5; ITS-G5 rests on that version's `libphy.a` |
| **ESP32-S3** | yes | — | — | yes | — | 5.5, built with v5.5.5, not yet run on a board |

Other ESP-IDF versions have not been tried. CI builds the ESP32-C5 only, in the `espressif/idf:v5.5.5` container.

ITS-G5 mode (`MODE ITS`) is the C5's Wi-Fi radio switched to 802.11p through two undocumented
functions of Espressif's PHY library, `phy_11p_set` and `phy_change_channel`, on the 10 MHz channels
172–184 (default 180, 5900 MHz, with no hopping unless the host asks). It only ever receives.
Its records are the Wi-Fi ones, radiotap and the 802.11 frame without FCS, under link type 147
instead of 127, so that a host can tell the mode from Wi-Fi. What is known and not known about
those calls is written down next to them in `main/esp32c5_sniffer.c`; they were checked against
ESP-IDF v5.5.5, the version the CI builds with, so keep that pin when changing ESP-IDF. No board
has received an ITS-G5 frame with this firmware yet. The wiki's
[ITS-G5 Capture](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/ITS-G5-Capture)
page has what Kismet makes of it and what is still unknown.

In ITS-G5 mode a host can also turn on an experimental 802.11bd (NGV) detector for the stream it
starts, with `START <time> <nonce> NGV=CAND` (or `NGV=ALL`). The firmware then opens its receive
filter to frames with a bad FCS, which Espressif documents as not to be opened in general, and
passes them on, rate-limited, in records of their own with the driver's whole `rx_ctrl`; the host
looks in them for NGV packets, which the C5 cannot decode. The mode is never stored: a reboot, or a
`START` without the word, turns it off. It is compiled only where the chip has 5 GHz Wi-Fi and HE
(the C5); the S3 answers `NGV=NO`. Whether the C5 passes such frames on at all has not been tried on
a board. `tests/c/run_fw.sh` builds this source for a PC, with stand-ins for ESP-IDF and a model of
the Wi-Fi driver, and checks its ITS-G5 stream, its NGV detector's records and its counters against
the fake board's byte for byte; Wi-Fi-mode headers, 802.15.4 and BLE records are not checked there.
The wiki's
[Firmware Protocol](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Firmware-Protocol#the-ngv-detector-start--ngv)
page has the command and the record layouts.

Both speak the same [firmware protocol](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Firmware-Protocol),
and to Kismet both are an `esp32c5` source: the helpers key on the USB-Serial-JTAG device id
(`303a:1001`, shared by the C5, C6, H2, S3 and more) and the PCAP stream, not on the chip. So an S3
board plugs into the same remote-capture setup with no helper or server change.

## Build and flash — ESP32-C5

```bash
cd firmware
idf.py set-target esp32c5      # once; the common sdkconfig.defaults already names this target
idf.py -p <PORT> flash monitor
```

## Build and flash — ESP32-S3

```bash
cd firmware
idf.py set-target esp32s3      # applies sdkconfig.defaults + sdkconfig.defaults.esp32s3
idf.py -p <PORT> flash monitor
```

`<PORT>` is the board's native USB port (`COMx` on Windows, `/dev/ttyACMx` on Linux). Run
`idf.py set-target` before the first build of each target (it rewrites `sdkconfig`); switch targets
later with the same command.

### What the S3 build leaves out, and why

The ESP32-S3 has no 5 GHz Wi-Fi radio and no 802.15.4 radio. The source compiles those paths out
when the chip's `CONFIG_SOC_IEEE802154_SUPPORTED` / `CONFIG_SOC_WIFI_SUPPORT_5G` capability flags are
0 — nothing to configure. At run time:

- `MODE WIFI` and `MODE BLE` work as on the C5.
- `MODE 802154` / `MODE ZIGBEE` / `MODE THREAD` is refused with a log line (the chip has no such
  radio); the board stays on its current radio.
- `TXTEST` (802.15.4 self-test transmit) is refused for the same reason.
- `MODE ITS` / `MODE V2X` / `MODE ITSG5` / `MODE 80211P` is refused with a log line too: ITS-G5
  needs the 5 GHz radio. The board stays on its current radio, so a host sees the old link type
  instead of ITS mode's 147. A `START` with `NGV=` is answered `NGV=NO`, with
  `NGV needs the ITS-G5 radio` on UART0.
- `CHANNELS` on Wi-Fi accepts 2.4 GHz channels only (1–13/14). A 5 GHz channel is not a valid
  channel for this build: a spec that names one (`CHANNELS 36`) is refused with a log line, and the
  board stays on its list, while a range keeps only the 2.4 GHz channels in it (`1-177` gives 1–14).

This is why the project's Pi-based 2.4 GHz channel-split deployments (e.g. three boards hopping
`channels="2,3,4"`, `"5,6,7,8"`, `"9,10,11"`) run equally well on S3 or C5 boards.

## Files

| File | Purpose |
|---|---|
| `main/esp32c5_sniffer.c` | the firmware; target differences are `#if CONFIG_SOC_*` guards |
| `main/CMakeLists.txt` | requires the `ieee802154` component only on chips that have the radio |
| `sdkconfig.defaults` | common defaults; names ESP32-C5 as the default target, dual band |
| `sdkconfig.defaults.esp32s3` | S3 overrides: 2.4 GHz band only (merged after the common file) |
| `partitions.csv` | custom table: the Wi-Fi + BLE (+ 802.15.4 on the C5) stacks exceed the default app partition |

Build-time options (bands, hop interval, control-frame capture, buffer sizes) are under
`idf.py menuconfig` → *Packet Sniffer Configuration*. The bands (`SNIFFER_BAND`) also limit what
`CHANNELS` takes in Wi-Fi mode: a C5 built for 2.4 GHz alone refuses 5 GHz channels as the S3
does, and one built for 5 GHz alone refuses 2.4 GHz channels. ITS-G5 mode is not affected.
