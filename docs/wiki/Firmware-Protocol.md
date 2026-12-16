The board speaks a small line protocol over its native USB port: text commands in, a PCAP stream out. This page is for people who write their own host software for the board, or debug one with a serial terminal. It covers the commands, what the board sends back, the byte layout of the stream for each radio, the 802.11bd (NGV) detector of ITS-G5 mode, and the board's habits: the reboot on a change of radio, the reset lines, throughput and the remembered radio. The C helper and the Python remote helper are two implementations of the host side; the rules they follow are summed up in [Syncing on the stream](#syncing-on-the-stream).

The firmware is one C file: [firmware/main/esp32c5_sniffer.c](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/blob/main/firmware/main/esp32c5_sniffer.c). The protocol is the same as in the sibling project esp32c5-wireshark-sniffer, so a board flashed for one is expected to work with the other. A board on the sibling's published 1.2.0 firmware captured all three radios under this project's helpers in the tests; a board on this project's firmware has not been tried in the sibling's Wireshark extcap. Differences in older builds are listed below.

## The link

| | |
|---|---|
| Port | The board's native USB port: Espressif's USB-Serial-JTAG, USB ID `303a:1001` |
| Port names | `COM14` (Windows), `/dev/ttyACM0` (Linux), `/dev/cu.usbmodem1101` (macOS), `/dev/cuaU0` (FreeBSD, OpenBSD) |
| Line settings | Ignored. Any baud rate works. |
| Board identity | The board reports its MAC as its USB serial number. |
| Logs | Not on this port. They go to UART0 (see [UART0 log](#uart0-log)). |

- **Every Espressif chip with a native USB-Serial-JTAG port has the ID `303a:1001`**: the ESP32-C3, C5, C6, H2, S3, P4 and others. A host cannot tell a sniffer from another ESP32 by its USB ID. If there is no answer to `START`, it is not a sniffer (or not a current one).
- The USB port carries only the capture stream (board to host) and your command lines (host to board). No logs, replies or status messages share it, so the stream stays parseable.

### DTR and RTS reset the board

On this port the DTR and RTS lines drive the chip's reset and boot-mode pins. Releasing DTR while RTS is still asserted resets the chip. A program that opens the port with its default line settings can reboot the board, or leave it in the ROM download mode.

Open the port with both lines low:

- **Linux, macOS:** open the port, then clear RTS first and DTR second. Clearing them in the other order passes through "DTR released, RTS asserted", which resets the chip. Do not set HUPCL (hang up on close). The C helper opens with `O_RDWR | O_NOCTTY | O_NONBLOCK`, sets raw mode with `CLOCAL | CREAD`, no flow control, and 115200 baud as a placeholder.
- **Windows:** set DTR and RTS low before the port is opened. With pyserial, set `ser.dtr = False` and `ser.rts = False` on an unopened `serial.Serial()`, then call `open()`. On Windows, the last test saw two boards briefly vanish from the bus after an open with pyserial's defaults.
- A pseudo-terminal (the fake board, socat, ser2net) has no modem lines. Ignore the `EINVAL` or `ENOTTY` you get when you try to clear them.

Serial terminals and monitors differ in what they do with these lines. In a test on Linux, none of pyserial's miniterm, picocom 3.1, screen 4.9.1 and minicom 2.10 reset an idle board when it opened the port; PuTTY and `idf.py monitor` have not been tried. If a board resets or stops answering when a terminal opens it, this is why. [esp32c5_kismet/board.py](https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/blob/main/esp32c5_kismet/board.py) (`open_serial`) is a working example of both recipes.

### One program at a time

A board can serve one host at a time. On Linux and the other POSIX systems, both helpers take an exclusive `flock` on the device node before they touch the port, and then put the tty in exclusive mode (`TIOCEXCL`; on Linux, not on a pseudo-terminal, which it skips). On Linux the kernel keeps that mode with the tty, so every other open of the port fails with `EBUSY` while a helper has it, even through another device node for the same tty, as in a container. A process with `CAP_SYS_ADMIN`, such as esptool run with sudo, is let in all the same. All of this was tried on Linux only; nothing has been tried on macOS or the BSDs. Both helpers report a locked or busy port as "already in use".

In your own host, take the same `flock`, and treat `EBUSY` on open as "in use", so that it and the helpers keep out of each other's way. If you set `TIOCEXCL` too, end it with `TIOCNXCL` before you close the port. On Windows a COM port is exclusive anyway: a second open fails with "Access is denied".

Serial terminals differ here too. In the Linux test above, picocom and miniterm took the `flock` and screen set the exclusive mode, so a helper was refused while one of them had the board. minicom takes neither: a helper opens the board under it, and the capture fails. With a helper holding the board, all four terminals were refused.

## Commands (host to board)

Commands are ASCII lines ending in `\n`.

- Tokens are separated by spaces or tabs. A trailing `\r` is ignored, so CRLF line ends work. Empty lines are ignored.
- **Command words are case-sensitive**: `START`, `CAPS`, `CHANNELS` (or `CHANNEL`), `DWELL`, `MODE`, `TXTEST`. A lower-case `start` is refused as `unknown command 'start'`. The arguments of `MODE`, and `AUTO`, are not case-sensitive.
- A line may hold up to **255 characters** before the `\n`. A longer line is ignored entirely, without a word.
- **The board answers `START` and `CAPS`.** Every other result, accepted or refused, shows up only as a log line on UART0. A refused command leaves the previous state unchanged. Firmware from before the `CAPS` reply ([below](#caps)) answers nothing to it.
- One task handles the commands, in the order they arrive. `TXTEST` holds that task while it transmits.

| Command | What it does | Answer on USB |
|---|---|---|
| `START [<unix time in µs>\|0] [<nonce>] [NGV=OFF\|CAND\|ALL]` | Restart the stream: marker line, PCAP global header, records. Optionally set the clock, and in ITS-G5 mode turn the NGV detector on. | yes |
| `CAPS` (also `CAP`, `IDENTIFY`) | Name the board: the chip, the radios it can capture, and on HaLow firmware the region. | yes (one line) |
| `CHANNELS <spec>` (also `CHANNEL`) | Set the channel list: one channel locks, several hop. `0` or `AUTO` restores the built-in list. | no |
| `REGION <cc>\|ALL` | HaLow monitor firmware only: choose the regulatory channel plan. | no |
| `DWELL <ms>` | Time on each channel of a list: 20 to 60000 ms. | no |
| `MODE WIFI\|802154\|BLE\|ITS` | Choose the radio. Another radio than the current one reboots the board. | no (the board reboots and restarts the stream) |
| `TXTEST [n]` | Transmit `n` 802.15.4 test frames. 802.15.4 mode only. | no |

### START

```text
START [<unix time in µs>|0] [<nonce>] [NGV=OFF|CAND|ALL]
```

- **Time**: decimal digits only, non-zero. When valid, packet timestamps are wall-clock time from now on, run on by the board's crystal. When it is absent, `0` or invalid, the clock is left as it was: counting from boot after a reset, or from the last valid `START` time. Nothing tells the board the time again while it captures: a host whose clock may be set meanwhile should move the packet times by the step itself, as both helpers do ([How It Works](How-It-Works#the-boards-clock)), rather than send `START` again, which restarts the stream.
- **Nonce**: 1 to 16 characters, letters and digits only. Anything else is ignored, and the answer then carries no nonce. To send a nonce without a time, write `START 0 <nonce>`.
- **`NGV=`**: the 802.11bd (NGV) detector for this stream. It is read only as the third word, after a time (`0` counts) and a valid nonce, and its value in any case. Without it the detector is off and the answer is what it always was. See [The NGV detector](#the-ngv-detector-start--ngv).

What happens:

1. The request goes into a queue that holds one. Of several `START`s close together, only the last one counts.
2. The board's writer task picks it up within about 100 ms.
3. It **discards every frame already buffered**: those belong to the previous stream.
4. It applies the time as of when the line was read. The command task notes the board's clock as the line's last bytes arrive, and from then on the board's clock reads the time `START` gave, counted from that moment. So it runs behind the host's only by the time the line took to cross USB, estimated at about a millisecond (not measured), and not by the writer task's wait. Firmware from before the NGV detector took the time when the writer picked the request up, up to about 0.1 s later on a quiet channel.
5. It sends the answer, in one USB write:

```text
\n<<START>> <nonce>\n           followed by the 24-byte PCAP global header
\n<<START>>\n                   (without a nonce)
\n<<START>> <nonce> NGV=CAND\n  (to a START with NGV=: the mode taken, OFF, CAND or ALL, or NO)
```

Note the **leading `\n`** before the marker. PCAP records follow. The last test measured about 0.11 s from `START` to the answer.

Use a fresh nonce for every `START`, and sync only on the marker with your own nonce. Anything before it is boot text, or an older stream. The helpers send 8 lower-case hex characters.

UART0 logs `stream restarted by host, NGV OFF`, or `stream restarted by host, clock synchronised, NGV OFF` for a `START` with a time; the last word is the detector's mode, or `NO`. If the answer cannot be written because nobody reads the port, it logs `start marker not sent, is the host reading the port?`.

### The NGV detector: START ... NGV=

An ESP32-C5 cannot decode an 802.11bd (NGV) packet, but its 802.11p receiver probably delivers one as a 3 Mb/s frame whose FCS fails, and whose first 7 octets give the packet away ([ITS-G5 Capture](ITS-G5-Capture#the-ngv-detector-experimental)). The firmware normally drops every frame received with errors. The detector makes it pass them on, in records of their own, so that the host can look at them. It is a mode of the stream, which each host chooses with each `START`, and the board never stores it.

| Word | Mode | What the board passes on, besides its usual records |
|---|---|---|
| none | off | nothing: the stream is what it always was |
| `NGV=OFF` | off | the same, with the answer `NGV=OFF` |
| `NGV=CAND` | candidates | frames received with errors (`rx_state` not 0), not metadata only, that the radio reports at rate code `0x0B` (L-SIG RATE 3 Mb/s at 10 MHz, `WIFI_PHY_RATE_6M`), with at least 7 octets |
| `NGV=ALL` | all | every callback the usual path drops: every frame received with errors, and every metadata-only (MISC) callback |

**The answer.** To a `START` with the word, the marker ends with the mode the board took: `\n<<START>> <nonce> NGV=CAND\n`, then the global header. `NO` is a refusal, with a reason on UART0: `NGV needs the ITS-G5 radio` in another mode, also on an ESP32-S3, whose build has no detector at all; `NGV needs OFF, CAND or ALL` for another value. A `START` without the word gets the plain answer, so firmware from before the detector, which ignores the word, answers a plain marker, and that is how a host knows it.

**Turning it on and off.**

- Only in ITS-G5 mode. Wi-Fi, 802.15.4 and Bluetooth LE never change.
- On, the firmware widens the promiscuous filter to MGMT, CTRL, DATA, MISC, DATA_MPDU, DATA_AMPDU and FCSFAIL (`0x7F`), and the control-frame filter to every subtype, without turning promiscuous mode off and on. CTRL is needed because a frame received with errors is typed by its damaged frame-control field. Espressif documents `WIFI_PROMIS_FILTER_MASK_FCSFAIL` as not to be opened in general. Good frames go on as before: a good control frame is still dropped in a build without `SNIFFER_CAPTURE_CTRL_FRAMES`.
- Off again, it puts both filters back as they were: `0x37` with this project's build.
- The mode changes only at a `START`. `CHANNELS` and `DWELL` leave it alone, and the records carry the channel the board is on. A reboot, a change of radio with `MODE` included, comes back with it off. So does a host that sends `START` without the word.
- A record of the detector's already queued when it goes off is dropped by the writer task.

**What is passed on.**

- **Errored frames** (vendor type 1): `min(sig_len, 4095)` octets, FCS included. 4095 is the largest L-SIG length, so an NGV packet is never cut that way. When the radio's reception ended early, so that `dump_len` + 4 is below `sig_len`, the driver's copy holds only the `dump_len` octets the MAC wrote, and only those are passed on, without an FCS. Nor is more passed on than the driver's block holds: the firmware takes the block's size from the heap (`heap_caps_get_allocated_size()`; the driver allocates a block for each callback, its 64-byte `rx_ctrl` and the octets written, and frees it after the callback) and cuts the frame to the block less 64, for a reception cut within the FCS or a `dump_len` that says more than was written. The heap may hand out a block up to 15 octets larger than asked (the TLSF heap of this build), so such a record may end in up to 15 octets the radio did not write, and when they reach `sig_len` it has Flags `0x50`; nothing past the block is read. Every cut is counted as `truncated`.
- **Metadata only** (vendor type 2, `ngv=all` alone): the receive details without a frame.
- **The detector's counters** (vendor type 3): the first record after the marker, then every 5 s, written straight to the port. The counters are cleared, and the detector set to the new mode, just before the marker is written, so the first record is usually all zero but may count a frame heard meanwhile.
- **Rate limit**: two token buckets for each stream, records (50 a second, bursts of 100) and bytes (record header, radiotap and frame: 65536 a second, bursts of 65536). A record needs a token from both; one that misses either is dropped and counted as rate-limited. The board's usual records are never limited.

The layouts are under [NGV detector records](#ngv-detector-records). UART0 says the mode at each `START` (above), the filter as read back at the first `START` and whenever it changes, `promiscuous filter 0x0000007f`, and every 10 s, while the detector is on, a line of its counters after the usual status line:

```text
I (123456) sniffer: NGV CAND since START: seen 120 (errored 120, misc 0, candidates 24) | passed on 24 | rate-limited 0, buffer full 0, truncated 0 | last: rx_state 0x01 rate 0x0b format 1 type 2 sig_len 144 dump_len 140 block 208 | filter 0x0000007f
```

`block` is the size of the driver's block for the last callback: 64 plus the octets in it, as the heap rounds it up; 0 after a `START`. With the whole frame there it should be about 64 + `sig_len`, which is what the host test's model of the driver gives; on a board it has not been looked at yet.

None of this has run on a board: whether the radio passes frames with a bad FCS to the firmware at all, with their octets, and whether the filter change takes effect at once, are not known. The detector's code was checked by building both targets and by running the firmware's source on a PC against the fake board's records, in `tests/c/run_fw.sh` ([Development and Testing](Development-and-Testing#the-firmware-host-test)), whose Wi-Fi driver is a model.

### CAPS

```text
CAPS
```

`CAPS` (also `CAP`, and `IDENTIFY` in any case) asks the board to name itself. It is the one command besides `START` that the board answers on the USB port, and it answers in a single line, with a **leading `\n`** before the marker as `START` has:

```text
\n<<CAPS>> v=1 chip=<idf-target> radios=<csv>[ region=<cc> regions=<csv>,ALL]\n
```

Sync on `<<CAPS>>` the way you sync on the `START` marker. The whole line is a compile-time constant on this project's firmware, so it comes in one USB write.

- **`v=1`** — the reply's version, so a host knows how to read the rest of the line. Later firmware may raise it and add words; read past the ones you know and ignore the rest.
- **`chip=`** — the ESP-IDF target the firmware was built for: `esp32c5`, `esp32s3`, and so on.
- **`radios=`** — a comma-separated list, in no fixed order, of the radios this build can capture. The tokens are `wifi`, `ble`, `802154` (Zigbee and Thread), `its` (V2X, ITS-G5) and `halow` (Wi-Fi HaLow). A host offers only the radios on the list, rather than offering every `MODE` and learning from a refusal which ones the chip lacks ([MODE](#mode)).
- **`region=` and `regions=`** — only on the HaLow monitor firmware. `region=` is the regulatory region in force now, a two-letter code or `ALL`; `regions=` lists every region the firmware offers, with `ALL` last. Every other build leaves both words out. See [REGION](#region) and [Wi-Fi HaLow Capture](Wi-Fi-HaLow-Capture).

Examples:

| Board and firmware | Reply |
|---|---|
| ESP32-C5 sniffer | `<<CAPS>> v=1 chip=esp32c5 radios=wifi,ble,802154,its` |
| ESP32-S3 sniffer (the same source, fewer radios) | `<<CAPS>> v=1 chip=esp32s3 radios=wifi,ble` |
| HaLow monitor firmware | `<<CAPS>> v=1 chip=esp32s3 radios=halow region=US regions=AU,CA,EU,GB,IN,JP,KR,NZ,US,ALL` |

**Firmware without `CAPS` answers nothing**, or logs `unknown command 'CAPS'` on UART0 and sends nothing on USB. A host must tolerate that: send `CAPS`, wait briefly for a line that begins `<<CAPS>>`, and when none comes treat the board's capabilities as unknown and fall back to offering every radio, as the Kismet helpers do for a board that cannot say what it is. `CAPS` changes nothing on the board and is safe to send before `START`.

### CHANNELS

```text
CHANNELS <spec>
CHANNELS 0
CHANNELS AUTO
```

`CHANNELS` with no argument, `0` or `AUTO` restores the built-in list of the current radio. Otherwise the spec **replaces the channel list at once**: the board starts again at its first entry and logs `scanning <n> channel(s): <list>`. A spec that does not parse is logged as `cannot use channel list '<spec>'`, and the old list stays.

- **One channel is a lock.** The board tunes once and stays. If the radio refuses the channel, the board retries every second, with a `channel <n> not set: <error>` warning each time.
- **Several channels hop**, `DWELL` ms on each, in the order given. A channel the radio refuses is logged once and skipped for the rest of that list.
- **The lock the board is already on changes nothing.** A one-channel spec that names the channel the board is locked on and tuned to is passed over, without a log line; the hosts resend the channel they are on. A lock the radio has not reached yet is set again, which retries it at once.
- The list is not stored: every boot starts with the built-in list.

**Spec grammar:**

```text
spec  = item { "," item }
item  = N | N "-" M
```

| Rule | Example |
|---|---|
| Decimal numbers, 1 to 177; in ITS-G5 mode 1 to 184. `0` inside a list, or a number over that, refuses the whole spec. | `CHANNELS 1,0` is refused; Wi-Fi: `CHANNELS 1-184` is refused |
| No spaces inside the spec: the command is split on spaces. | `CHANNELS 1, 6` reads only `1,` and gives `[1]` |
| A single number must be a channel of the current radio, or the whole spec is refused. | Wi-Fi: `CHANNELS 1,6,20` is refused |
| A range keeps only the valid channels inside it. It needs `M >= N`. | Wi-Fi: `36-64` gives 36, 40, ..., 64 |
| A range with no valid channel adds nothing. The spec is refused only if the final list is empty. | 802.15.4: `1-177` gives 11-26 |
| Duplicates are dropped; the order given is kept. | `6,1,6,11` gives 6, 1, 11 |
| A trailing comma is accepted. | `1,6,11,` |
| At most 42 channels. More refuses the spec rather than cutting it short (with duplicates removed this cannot happen). | |

Examples in Wi-Fi mode: `6`, `1,6,11`, `1-11`, `1-13,36,149-165`, `1-177` (all 42). In 802.15.4 mode: `15`, `11-26`. In ITS-G5 mode: `180`, `176,180`, `172-184` (all 7).

**Channels per radio:**

| Radio | Channels | Frequency |
|---|---|---|
| Wi-Fi 2.4 GHz | 1-14 | 2407 + 5 × ch MHz; channel 14 is 2484 MHz |
| Wi-Fi 5 GHz | 36-64, 100-144, 149-177, in steps of 4 (28 channels) | 5000 + 5 × ch MHz (36 is 5180, 177 is 5885) |
| 802.15.4 | 11-26, page 0 | 2405 + 5 × (ch − 11) MHz |
| Bluetooth LE | 37 only | stands for all three advertising channels |
| ITS-G5 | 172-184, in steps of 2 (7 channels) | 5000 + 5 × ch MHz (172 is 5860, 180 is 5900, 184 is 5920), 10 MHz wide |

- Wi-Fi is 20 MHz wide on 2.4 GHz. On 5 GHz the driver picks the secondary channel itself.
- Wi-Fi takes only the channels of the build's bands, `SNIFFER_BAND` ([Build-time settings](#build-time-settings)). A chip without the 5 GHz radio, such as the ESP32-S3 the same source builds for, and an ESP32-C5 built for 2.4 GHz alone, refuse 5 GHz numbers: `CHANNELS 36` is refused, and so is `1-13,36,149-165`, whose 36 is no channel of the build, while a range keeps its 2.4 GHz channels (`1-177` gives 1-14). An ESP32-C5 built for 5 GHz alone refuses 2.4 GHz numbers the same way: `CHANNELS 6` is refused, and `1-177` gives the 28 channels of 5 GHz. The Wi-Fi examples above are for this project's build, which has both bands.
- The helpers cannot tell which bands a board has, and offer Kismet all 42 Wi-Fi channels for every board. On a board with one band, a hop to a channel of the other is refused without a word to the host, and the board stays where it was. Give such a board a `channels=` list of its own band ([Channel Control](Channel-Control#channel-lists)).
- ITS-G5's channels are even, Wi-Fi's 173 and 177 odd: in ITS-G5 mode `CHANNELS 177` is refused, and in Wi-Fi mode `CHANNELS 180`. In ITS-G5 mode the PHY is tuned straight to the frequency, never through the Wi-Fi driver, and it takes any frequency it is handed, so the parser is the only check.
- In one field test Kismet's channel tracker on the Pi reported frequencies up to 2484 MHz (channel 14); no packet on 2484 MHz is in the kept logs. Whether the board tunes to channels 144 and 169–177 and receives on them has not been tested (no traffic was ever seen there).
- 802.15.4 channels outside 11-26 are refused by the parser, because the radio driver would assert and panic the board.
- Bluetooth LE: the controller scans advertising channels 37, 38 and 39 together and cannot be restricted to one. `CHANNELS 37` is the only valid list; `38` and `39` are refused.

**Built-in lists** (what the board uses after boot, and what `0` or `AUTO` restores), as built with this project's settings:

| Radio | Built-in list | At boot |
|---|---|---|
| Wi-Fi | `6` | locked on 6 |
| 802.15.4 | `11-26` | hopping 11, 12, ..., 26 at 250 ms each |
| Bluetooth LE | `37` | all three advertising channels |
| ITS-G5 | `180` | locked on 180, the control channel, whatever the build's Wi-Fi settings |

A host that never sends `CHANNELS` gets exactly this. The Kismet helpers send one channel at a time, and Kismet does the hopping.

### REGION

```text
REGION <cc>
REGION ALL
REGION *
```

**HaLow monitor firmware only.** `REGION` chooses the regulatory channel plan the board captures under: a two-letter region code such as `US`, `EU` or `JP`, or `ALL` (also `*`) for every region at once. The main sniffer firmware has no HaLow radio and logs `unknown command 'REGION'`; `CAPS` tells a host which firmware it is talking to (`region=`/`regions=` present), so it sends `REGION` only to a board that has it.

Wi-Fi HaLow channel numbers are unique only within a region — `US` channel 1 is 902.5 MHz, `EU` channel 1 is 863.5 MHz — so the region has to be set before a channel list means anything:

- Under a specific region, `CHANNELS <numbers>` takes that region's channel numbers.
- Under `REGION ALL`, the numbers collide across regions, so `CHANNELS *` sweeps the cross-region union of channels by frequency instead; a list of plain numbers has no single meaning there.
- The region also fixes the default scan set — the region's 8 MHz channels, or every channel where the region has none that wide.
- A 4 or 8 MHz channel number is scanned as the region's 2 MHz channels inside it (`CHANNELS 44` under `US` dwells on 38, 42, 46 and 50), because the modem's scan tunes only 1 and 2 MHz channels; frames carry the frequency of the 2 MHz channel they were heard on. Firmware built before 2026-12-16 does not do this and stays on one frequency for a set of wide channels ([Wide channels](Wi-Fi-HaLow-Capture#wide-channels-4-and-8-mhz)).

The Android app drives all of this: as you pick a region, a bandwidth and a channel set, it sends `REGION <code>` and then `CHANNELS <numbers>` or `CHANNELS *` ([Android App](Android-App)). The regions and their channels are set out in [Channel Control](Channel-Control#wi-fi-halow-regions-and-sub-ghz-channels), and the capture as a whole in [Wi-Fi HaLow Capture](Wi-Fi-HaLow-Capture).

### DWELL

```text
DWELL <ms>
```

- 20 to 60000, decimal digits only (`250ms` is refused). Default 250, set at build time.
- It takes effect at once. UART0 logs `dwell time <ms> ms`, or `DWELL needs a time in ms between 20 and 60000`.
- Not stored: 250 again after every boot.
- It has no effect on a single-channel lock.

### MODE

```text
MODE WIFI
MODE 802154
MODE BLE
MODE ITS
```

| Radio | Words accepted (any case) | Link type after the switch |
|---|---|---|
| Wi-Fi | `WIFI` | 127 |
| 802.15.4 (Zigbee, Thread) | `802154`, `ZIGBEE`, `THREAD` | 283 |
| Bluetooth LE advertising | `BLE`, `BT`, `BLUETOOTH` | 256 |
| ITS-G5 (V2X, IEEE 802.11p), receive only | `ITS`, `V2X`, `ITSG5`, `80211P` | 147 |

`802.15.4` with dots is not accepted by the firmware (`unknown mode '802.15.4'`). The helpers accept it in source definitions and send `802154`. For ITS-G5 they send `ITS`.

- **A chip without the radio refuses its word and stays where it is.** The same source builds for the ESP32-S3, which has neither the 5 GHz radio nor 802.15.4: there `MODE ITS` (or `V2X`, `ITSG5`, `80211P`) logs `ITS-G5 (802.11p) is not supported on this chip; it has no 5 GHz radio`, and `MODE 802154` logs `802.15.4 (Zigbee/Thread) is not supported on this chip; it has no such radio`. Nothing reboots, and the stream keeps the link type of the radio the board is on, which is how a host learns of it. Firmware from before ITS-G5 mode, such as this project's `v0.1.0`, logs `unknown mode 'ITS'` and does the same.
- **ITS-G5 is the Wi-Fi radio retuned**, not a radio of its own: see [ITS-G5 records](#its-g5-records-link-type-147-radiotap) and [Boot sequence](#boot-sequence). Leaving it, the board turns promiscuous mode off, hands the PHY back from 802.11p to Wi-Fi and stops Wi-Fi before it stores the new radio and reboots. Whether Wi-Fi then comes up healthy has not been tried on a board.

- **The radio already running:** nothing happens, no reboot.
- **Another radio:** the board shuts the current radio down cleanly, stores the new one, logs `restarting to capture with the <radio> radio`, waits 50 ms and reboots.
- The board comes back about **0.53 s** after the `MODE` line (0.53 to 0.54 s on four boards) and sends its boot marker, `\n<<START>>\n` without a nonce, and a PCAP global header with the new link type.
- **Its USB port usually stays enumerated through the reboot.** But in the tests a switch sometimes made a board drop off USB and come back 0.3 to 2.5 s later, so handle a port that goes away and comes back, possibly under another name.
- **A known issue, cause not established:** one test board sometimes dropped off USB during a switch, came back, and then never answered `START` until it was reset with esptool or unplugged; after the reset it came up in the new radio, so the `MODE` had been stored ([Troubleshooting](Troubleshooting#a-board-stops-answering-after-a-radio-switch)).
- **Anything sent while the board reboots is lost.** Send `MODE`, wait until the board is back, then send `START`. The helpers wait 0.8 s.
- Send `MODE` before `START`: the radio decides the link type of the stream.
- If the new radio cannot be stored, the board logs `cannot open NVS to remember the mode: <error>` or `cannot remember the mode: <error>`, **still reboots**, and comes back in the old radio. Check the link type in the global header.

Why a reboot: switching the radio at run time left the radio in a state that no reset clears. Two boards switched to 802.15.4 and back captured no Wi-Fi at all until they were unplugged. So the firmware picks its radio once, at boot.

### TXTEST

```text
TXTEST [n]
```

> **Warning:** This is the only command that makes the board transmit. Nothing else ever transmits: Wi-Fi runs receive-only, Bluetooth LE scans passively, 802.15.4 receives in promiscuous mode, and ITS-G5 only receives; nothing ever transmits at 5.9 GHz. Use `TXTEST` only where you are allowed to transmit on the 2.4 GHz band, and only on networks and devices you own or are authorised to test.

It sends 802.15.4 test frames, so that a second board can prove its receive path when there is no Zigbee or Thread equipment around.

- **802.15.4 mode only.** In another radio it logs `TXTEST only works in 802.15.4 mode` and sends nothing.
- `n` defaults to 10. Anything outside 1 to 1000, a non-number included, becomes 10.
- Frames go out 20 ms apart, without a clear-channel check, on the channel the board is on at that moment. The built-in 802.15.4 list hops, so lock a channel first: `CHANNELS 20`.
- It holds the command task for n × 20 ms, up to 20 s. A transmit error stops it with `transmit failed: <error>`. At the end it logs `sent <n> test frames on channel <ch>`, with the count asked for even if it stopped early.

Each frame:

| Field | Value |
|---|---|
| Frame control | `41 88`: data frame, PAN ID compression, short destination and source addresses |
| Sequence number | the frame's index, 0, 1, 2, ... |
| Destination PAN | `0x1234` |
| Destination address | `0xFFFF` (broadcast) |
| Source address | `0x0001` |
| Payload | `esp32c5-wireshark-sniffer self test` and its terminating NUL, 36 bytes |
| FCS | added by the radio |

Measured: four boards on channel 20, each receiving `TXTEST 50` from each of the other three, gave 50 of 50 frames for all 12 pairs. Into Kismet, `TXTEST 200` gave 200 of 200 packets. See [Guide: Zigbee and Thread Networks](Guide-Zigbee-and-Thread-Networks).

## The stream (board to host)

```text
"\n<<START>>[ <nonce>]\n"      marker line
PCAP global header             24 bytes, once per stream
PCAP record header + payload   16 bytes + incl_len bytes, once per frame
PCAP record header + payload
...
```

Everything is little-endian. A stream starts:

- **at boot**, with `\n<<START>>\n` and no nonce, timestamps counting from boot;
- **on every `START`**, with your nonce.

**Every record is sent whole or dropped whole**, by one task, and a stream only restarts between records or at a reboot. The stream never loses its framing on the board's side.

### PCAP global header (24 bytes)

| Offset | Size | Field | Value |
|---|---|---|---|
| 0 | 4 | magic | `0xA1B2C3D4` (bytes `d4 c3 b2 a1`): microsecond timestamps |
| 4 | 2 | version major | 2 |
| 6 | 2 | version minor | 4 |
| 8 | 4 | thiszone | 0 |
| 12 | 4 | sigfigs | 0 |
| 16 | 4 | snaplen | 65535 |
| 20 | 4 | network (link type) | **127** Wi-Fi, **283** 802.15.4, **256** Bluetooth LE, **147** ITS-G5 |

### PCAP record header (16 bytes)

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | ts_sec |
| 4 | 4 | ts_usec |
| 8 | 4 | incl_len |
| 12 | 4 | orig_len |

`incl_len` equals `orig_len`: frames are never truncated. The one exception is an [NGV detector record](#ngv-detector-records) of a frame longer than 4095 octets, or of a reception that ended early, which has `incl_len` below `orig_len`. Timestamps are taken when the frame reaches the firmware (the Wi-Fi callback, the 802.15.4 interrupt, the Bluetooth host task), not the time on air. They count from boot until a `START` with a time makes them wall-clock time.

### Wi-Fi records (link type 127, radiotap)

Each record is a 16-byte radiotap header and the 802.11 frame **without its FCS**.

| Offset | Size | Field | Value |
|---|---|---|---|
| 0 | 1 | it_version | 0 |
| 1 | 1 | it_pad | 0 |
| 2 | 2 | it_len | 16 |
| 4 | 4 | it_present | `0x0000006A`: Flags, Channel, dBm antenna signal, dBm antenna noise |
| 8 | 1 | Flags | 0 (no FCS in the frame) |
| 9 | 1 | pad | 0 (aligns Channel) |
| 10 | 2 | Channel frequency | MHz |
| 12 | 2 | Channel flags | 2.4 GHz: `0x0080` plus `0x0020` (CCK, 802.11b frames) or `0x0040` (OFDM); 5 GHz: `0x0100` plus `0x0040` |
| 14 | 1 | dBm antenna signal | signed |
| 15 | 1 | dBm antenna noise | signed, the noise floor |

- Captured: management, data and control frames (ACK, RTS, CTS, Block Ack, PS-Poll, CF-End).
- Not captured: frames the radio received with errors, including every frame with a bad FCS. A Wi-Fi capture never holds bad-FCS frames; only ITS-G5 mode, with the NGV detector on, passes them on ([NGV detector records](#ngv-detector-records)).
- No rate, MCS, bandwidth, HT/VHT/HE, TSFT or antenna fields.
- Frames over 11454 bytes (after the FCS is removed) are dropped and counted as "oversize". The longest record is 11486 bytes.

### ITS-G5 records (link type 147, radiotap)

ITS-G5 mode is the Wi-Fi radio with its PHY switched to 802.11p, so each record is a Wi-Fi record: the same 16-byte radiotap header, `it_present` `0x0000006A`, and the 802.11 frame **without its FCS**. Three things differ:

| Field | In ITS-G5 mode |
|---|---|
| PCAP link type | **147** (`LINKTYPE_USER0`), not 127 |
| Channel frequency | 5000 + 5 × the channel the firmware tuned the PHY to, in MHz: 5900 for channel 180. Never the driver's channel: the driver goes on believing it is on Wi-Fi channel 140 (5700 MHz) |
| Channel flags | `0x4140`: 5 GHz (`0x0100`), OFDM (`0x0040`) and half rate (`0x4000`), for the 10 MHz channel |

Flags stay 0 (no FCS), and the signal and noise come from the Wi-Fi driver as in Wi-Fi mode, which has not been checked at 10 MHz. On channel 180 the header is `00 00 10 00 6a 00 00 00 00 00 0c 17 40 41`, then the signal and noise bytes. A build whose Wi-Fi link type is plain 802.11 (105) still sends this header in ITS-G5 mode.

- **Why 147.** The bytes are radiotap all the same, and the hosts relabel them 127 on the way to Kismet. But firmware without the mode, and an ESP32-S3, ignore or refuse `MODE ITS` and go on sending in the link type of the radio they are on, Wi-Fi's 127 as a rule; a link type of its own is how a host knows the board really switched. The helpers say `lost sync (the board sends link type 127, not 147)` and what the board lacks ([Troubleshooting](Troubleshooting#an-its-g5-source-never-captures-its-firmware-has-no-v2x-its-g5-mode)).
- **What arrives**: whatever the radio receives in promiscuous mode on the channel, with the same filter as Wi-Fi mode, unless the NGV detector is on. ITS-G5 stations send 802.11 data frames outside any BSS, to the broadcast address, holding LLC/SNAP and GeoNetworking (ethertype `0x8947`). What Kismet makes of them is on [ITS-G5 Capture](ITS-G5-Capture).
- **The frames are passed on as received**, the MAC header with its Duration/ID included, which is how Kismet tells a Release 2 (802.11bd) station ([ITS-G5 Capture](ITS-G5-Capture#release-2-stations-the-durationid-rule)).
- **Not shown on hardware.** No board has received an ITS-G5 frame with this firmware yet. The layout above was checked against the fake board's byte for byte, from the firmware's own `fill_radiotap()` compiled on a PC.

### NGV detector records

With the [NGV detector](#the-ngv-detector-start--ngv) on, an ITS-G5 stream also carries records of three more kinds, under the same link type, 147. Each has a radiotap header of its own, 100 bytes long (80 for the counters), which ends in a vendor-namespace field (radiotap TLV type 30), then the frame for an errored one. The usual 16-byte header has no such field, so a host tells them apart by the radiotap length, and by the Flags, which in a usual record are 0. Everything is little-endian.

| Offset | Size | Field | Value |
|---|---|---|---|
| 0 | 1 | it_version | 0 |
| 1 | 1 | it_pad | 0 |
| 2 | 2 | it_len | 100 (types 1 and 2); 80 (type 3) |
| 4 | 4 | it_present | `0x1000006E`: Flags, Rate, Channel, dBm antenna signal, dBm antenna noise, and TLVs (bit 28) |
| 8 | 1 | Flags | `0x50` (FCS at the end, and FCS failed) when the whole frame is there, with its FCS; `0x40` (FCS failed) otherwise, and in types 2 and 3 |
| 9 | 1 | Rate | in 500 kb/s, from the radio's L-SIG rate code at half rate: `0x0B` 6 (3 Mb/s), `0x0F` 9, `0x0A` 12, `0x0E` 18, `0x09` 24, `0x0D` 36, `0x08` 48, `0x0C` 54; 0 for any other code, and in type 3 |
| 10 | 2 | Channel frequency | MHz, as in an ITS-G5 record |
| 12 | 2 | Channel flags | `0x4140` |
| 14 | 1 | dBm antenna signal | the radio's; -128 in type 3 |
| 15 | 1 | dBm antenna noise | the radio's noise floor; -128 in type 3 |
| 16 | 2 | TLV type | 30: vendor namespace |
| 18 | 2 | TLV length | 80 (types 1 and 2); 60 (type 3) |
| 20 | 3 | OUI | `02 E5 C5`: a locally administered placeholder, which the IEEE never assigns; the project holds no OUI of its own |
| 23 | 1 | sub-namespace | 0 |
| 24 | 2 | vendor type | 1 an errored frame, 2 metadata only, 3 the detector's counters |
| 26 | 2 | reserved | 0 |
| 28 | | vendor data | below |

**Types 1 and 2** (72 bytes of vendor data, at offset 28): version (1 byte, 1); the mode (1 byte: 1 `CAND`, 2 `ALL`); the packet type the driver gave (1 byte: 0 MGMT, 1 CTRL, 2 DATA, 3 MISC); 1 byte 0; the callback's number in this stream (4 bytes, from 1); then, from offset 36, the driver's `wifi_pkt_rx_ctrl_t` as it is, 64 bytes (ESP-IDF v5.5.5, the ESP32-C5's layout). Type 1 then has the frame, from offset 100.

| Record | `incl_len` | `orig_len` |
|---|---|---|
| Type 1 | 100 + `min(sig_len, 4095)`, or 100 + `dump_len` when `dump_len` + 4 < `sig_len` and `dump_len` is the smaller; never more than 100 + the driver's block less 64 | 100 + `sig_len` |
| Type 2 | 100 | 100 |
| Type 3 | 80 | 80 |

Some offsets in the 64 bytes of `rx_ctrl`, for tools that read them: `rssi` 0; the rate code, byte 1, bits 0 to 4; `rxend_state` 8; `timestamp` 12 to 15; `noise_floor` 20; the driver's channel 28 (140 in ITS-G5 mode); `cur_bb_format`, byte 37, bits 4 to 7; `sig_len` 56 to 57 and `dump_len` 58 to 59, 14 bits each; `rx_state` 60. Two fields no header names are thought to be the L-SIG's length (bytes 2 to 3, bits 0 to 11) and its first 7 bits (byte 31, bits 1 to 7), from Espressif's debug output; that is not confirmed.

**Type 3, the counters** (52 bytes of vendor data, no frame): version (1 byte, 1); the mode (1 byte); 2 bytes 0; the board's uptime in ms (4 bytes); then 4 bytes each, counted since the stream's `START`: `seen` (every callback the detector looked at), `errored` (`rx_state` not 0), `misc` (metadata only), `candidates` (the `CAND` rule), `forwarded` (types 1 and 2 queued), `rate_limited`, `ring_full` and `truncated` (frames cut at 4095 octets, at `dump_len` or at the driver's block); then the last callback's `rx_state`, rate code, `cur_bb_format` and packet type (1 byte each), its `sig_len` and `dump_len` (2 bytes each); and the promiscuous filter as read back (4 bytes; 0 when it could not be read). A `START` clears the counters and the last callback's fields, so a stream's first record has them all 0.

A host recognises type 3 by every fixed byte, all but the frequency: `incl_len` 80, bytes 0 to 9 `00 00 50 00 6E 00 00 10 40 00`, bytes 12 to 15 `40 41 80 80`, bytes 16 to 27 `1E 00 3C 00 02 E5 C5 00 03 00 00 00`, and byte 28 `01`. Both helpers turn it into a message for Kismet and never pass it on as a packet. They pass types 1 and 2 to Kismet as they are, as radiotap (127); Kismet reads Flags, Rate, Channel and the two signals, and goes past the vendor field by `it_len`.

### 802.15.4 records (link type 283, IEEE 802.15.4 TAP)

Each record is a 48-byte TAP header and the MAC frame **without its FCS**: the radio checks the FCS and never hands it over. The frame is at most 125 bytes.

The TAP header is a 4-byte preamble and five TLVs. Each TLV is a type (2 bytes), a length (2 bytes) and a value, padded to 4 bytes. `tap_len` counts the preamble too.

| Offset | Content |
|---|---|
| 0 | version (1 byte) = 0, reserved (1 byte) = 0, tap_len (2 bytes) = 48 |
| 4 | TLV type 0, **FCS type**, length 1: value 0 (no FCS), 3 bytes padding |
| 12 | TLV type 1, **RSS**, length 4: float32, dBm |
| 20 | TLV type 3, **channel assignment**, length 3: channel (2 bytes), page (1 byte) = 0, 1 byte padding |
| 28 | TLV type 10, **LQI**, length 1: value, 3 bytes padding |
| 36 | TLV type 5, **start-of-frame timestamp**, length 8: nanoseconds (uint64) |

- The start-of-frame timestamp is the radio driver's microsecond clock times 1000. It counts from boot and is **not** shifted by `START <time>`, unlike the PCAP record time.
- Why TAP and not a plain 802.15.4 link type: with no FCS in the frame, a link type that claims one makes Wireshark mark every frame bad; and a plain link type has nowhere to record the channel.
- Kismet reads a TAP header as a fixed 28 bytes and would misread this one. The Kismet helpers therefore take the channel and signal out of the TLVs and pass the bare frame to Kismet as link type 230 (802.15.4 without FCS). Kismet's own pcapng stream held the test frames as link type 230 in the hardware run. Wireshark reads link type 283 as it is.

### Bluetooth LE records (link type 256, LE link layer with pseudo-header)

Each record is a 10-byte pseudo-header, the 4-byte access address, the PDU (2-byte header and payload) and the 3-byte CRC: 10 + 4 + n + 3 bytes, with n at most 45, so at most 62 bytes. The pseudo-header is the one Nordic's nRF Sniffer produces, so Wireshark's Bluetooth dissectors read it as they are.

| Offset | Size | Field | Value |
|---|---|---|---|
| 0 | 1 | RF channel | **0** always: the RF index of advertising channel 37 |
| 1 | 1 | signal | dBm, signed, from the scan report |
| 2 | 1 | noise | 0 (not valid) |
| 3 | 1 | access address offenses | 0 |
| 4 | 4 | reference access address | `0x8E89BED6` |
| 8 | 2 | flags | **`0x0C13`**: dewhitened (0x0001), signal valid (0x0002), reference access address valid (0x0010), **CRC checked** (0x0400), **CRC valid** (0x0800) |

Then the access address `0x8E89BED6` (bytes `d6 be 89 8e`), the PDU, and the CRC.

- **Every packet is recorded as channel 37.** The controller scans 37, 38 and 39 together and does not say which channel a packet came on. Kismet and Wireshark show every advertisement on 37 (2402 MHz).
- **The PDU is rebuilt from the controller's advertising report.** The PDU type comes from the report's event type: ADV_IND 0x0, ADV_DIRECT_IND 0x1, ADV_NONCONN_IND 0x2, SCAN_RSP 0x4, ADV_SCAN_IND 0x6. TxAdd (bit 6) is set for a random advertiser address, RxAdd (bit 7) for a directed advertisement to a random address. ChSel (bit 5) and RFU (bit 4) are always recorded clear, because the report does not carry them. The payload is the advertiser address (6 bytes), then either the target address (6 bytes, directed) or the advertising data (up to 31 bytes).
- **The CRC is computed by the firmware** over the rebuilt PDU: 24 bits, polynomial x^24 + x^10 + x^9 + x^6 + x^4 + x^3 + x + 1, preset 0x555555, least significant bit first, sent least significant byte first. The controller only reports packets whose CRC checked out, so the "CRC checked" and "CRC valid" flags are true. For ADV_IND and ADV_DIRECT_IND from devices that use channel selection algorithm #2 (many BLE 5 devices), the recorded header has ChSel clear, and the CRC matches the recorded bytes, not the ones that were on the air.
- Test vector: PDU `40 0e 11 22 33 44 55 c6 02 01 06 04 09 45 53 50` (ADV_IND, random address, flags and the short name "ESP") has CRC `f1 c0 26`.
- The scan is passive (it never transmits) and reports every packet, not one per device.
- Only legacy advertising is captured. BLE 5 extended advertising and the Coded PHY are not, because extended scanning is off in this build, and a report with more than 31 bytes of advertising data is dropped and counted as `oversize`. The test captures held none, but no device known to use extended advertising was nearby.
- A scan response normally does not occur, because a passive scan sends no scan requests. The test captures held none in 12,695 advertisements.

Why the CRC flags matter: Kismet trusts a packet's CRC only when "CRC checked" is set. Otherwise it checks the CRC itself and drops the packet when that fails, which a zeroed CRC always does.

## Syncing on the stream

How the helpers read the stream; a robust host does the same:

1. After sending `START <time> <nonce>`, discard everything until `<<START>> <nonce>` followed by `\n` or `\r\n`. Only your own nonce counts. After a `START` with `NGV=`, the nonce may be followed by ` NGV=OFF`, ` NGV=CAND`, ` NGV=ALL` or ` NGV=NO` before the line end; any other word after the nonce makes it no marker of yours. No answer at all means firmware without the detector.
2. Read 24 bytes and check that they start `d4 c3 b2 a1 02 00 04 00`, and that the link type at offset 20 is the one you asked for. A different link type means the board is still on another radio (or its firmware lacks that radio, or the chip does, as an ESP32-S3 lacks ITS-G5): send `MODE` again. For ITS-G5 that check is the whole reason for link type 147: a 127 there is Wi-Fi, from a board that did not switch.
3. Read records. Treat a record as damaged, and look for your marker again, when `ts_usec` is not below 1000000, `incl_len` is 0 or over 16384, or `incl_len` is greater than `orig_len`.
4. **Never read anything inside a record as protocol.** A Wi-Fi frame can carry the bytes `<<START>>` and a PCAP header in its payload; anyone on the air can send one.
5. A marker between records means the stream restarted: the board rebooted, or answered another `START`. Treat it as lost sync, and send `CHANNELS` and `START` with a new nonce (with `MODE` first if the header shows another radio). Do not carry on with the new stream as it is: a boot marker has no nonce, its timestamps count from boot, and the board is back on its built-in channel list. The helpers log this as `lost sync (the board restarted the stream)`.

```mermaid
sequenceDiagram
    participant H as Host
    participant B as Board
    H->>B: MODE 802154
    Note over B: stores the radio, reboots (about 0.53 s)
    B-->>H: \n<<START>>\n + global header (link type 283)
    Note over H: wait 0.8 s after MODE
    H->>B: CHANNELS 15
    H->>B: START 1790000000000000 3fa91c07
    Note over B: drops buffered frames, sets the clock
    B-->>H: \n<<START>> 3fa91c07\n + global header
    B-->>H: record, record, record ...
    H->>B: CHANNELS 20
    B-->>H: records from channel 20 (no reply)
```

The helpers' timings, which suit the board:

| What | Value |
|---|---|
| From `MODE` to `CHANNELS` + `START` | 0.8 s (the board is deaf for about 0.5 s) |
| Repeat `MODE`/`CHANNELS`/`START` while not synced | every 2 s, even while bytes arrive |
| Reopen the port when not synced and nothing at all arrives | after 6 s |
| Give up when not synced | after 15 s |
| Once synced | silence is a quiet channel, not an error |

The helpers always send `MODE` in the first handshake after opening the port. On a later resync they skip it when the last global header already had the right link type. They send `CHANNELS <n>` and `START` together in one write. In ITS-G5 mode, between `START`s, they send `CHANNELS` only for a channel the board was not last told ([Channel Control](Channel-Control#its-g5-one-channel-by-default)). A write that failed may have left the start of a line behind, so the next one begins with a `\n` of its own, which the board takes as an empty line.

## The remembered radio

The board stores its radio in NVS (namespace `sniffer`, key `mode`, one byte: 0 Wi-Fi, 1 802.15.4, 2 Bluetooth LE, 3 ITS-G5) and boots into it. A board that has never been told, or whose value is missing or unreadable, boots Wi-Fi. So does a chip that lacks the stored radio: an ESP32-S3 reads 1 and 3 as Wi-Fi.

| Action | Stored radio |
|---|---|
| Reset, power cycle | kept |
| `idf.py flash` | kept |
| Flashing the merged image at 0x0 | erased: Wi-Fi |
| `erase_flash` | erased: Wi-Fi |
| This project's web flasher | erased: Wi-Fi |
| The Android app's flasher | kept with the build bundled with the app; erased (Wi-Fi) with a merged image at 0x0 |
| The sibling project's browser flasher | erased: Wi-Fi |

A board left on 802.15.4 or Bluetooth LE boots into it, sends `<<START>>` and a header with that link type, and then says nothing on the Wi-Fi channels you expected. It reads as a hang. **Always send `MODE` before the first `START`**, even when you think the board is on the right radio; it costs nothing when it is. The Kismet helpers always do, in the first handshake after they open the port.

> **Note:** A board flashed while it is on 802.15.4 can come back deaf to Wi-Fi: it answers `START` with link type 127 but sends no records, and a reset does not clear it. `MODE BLE` followed by `MODE WIFI` does. Removing power should also clear it, as it did for boards left in the same state by an old firmware's run-time switch, but after a flash only the `MODE` cycle was tried. The likely cause: flashing the merged image erases the stored radio, so the board boots straight into Wi-Fi without the clean shutdown of the 802.15.4 radio that `MODE` does before its reboot. To avoid it, send `MODE WIFI` before you flash. See [Flashing the Firmware](Flashing-the-Firmware).

## Boot sequence

1. Start the USB driver (TX buffer 32 KB, RX buffer 256 bytes).
2. Initialise NVS and read the stored radio.
3. Set the link type in the PCAP global header: 127, 283, 256 or 147.
4. Create the ring buffer and the default channel list for the radio.
5. Start the writer task, which **sends `\n<<START>>\n` and a global header at once**, with no nonce and timestamps counting from boot. So a reset on its own also starts a capture.
6. Start only the radio of this boot. The others are never started.
7. Start the hop task and the command task.
8. Log `capturing with the <Wi-Fi|802.15.4|Bluetooth LE|ITS-G5> radio`, then a status line every 10 s.

Wi-Fi starts in receive-only mode (no beacons, probes or association), in dual-band mode, then promiscuous. 802.15.4 starts promiscuous on channel 15, then hops the built-in list. Bluetooth LE starts a passive scan when the controller is ready.

ITS-G5 starts Wi-Fi the same way, in both bands whatever the build's band setting, then moves it to 802.11p before promiscuous mode starts:

1. `esp_wifi_set_channel(140)`: the Wi-Fi driver onto a 5 GHz channel. Why 140 in particular is not known; it is what the other ESP32-C5 ITS-G5 receivers do.
2. `phy_11p_set(1, 0)`: the PHY to 802.11p.
3. `phy_change_channel(5900, 1, 0, 0)`: the PHY to channel 180. Every later retune in this mode, hops included, is this call alone, `phy_change_channel(5000 + 5 × channel, 1, 0, 0)`, never the Wi-Fi driver.
4. Log `802.11p on, channel 180 (5900 MHz), receive only`.

`phy_11p_set` and `phy_change_channel` are functions of Espressif's PHY library, `libphy.a`, that no header declares and no document describes. What is known of them comes from a disassembly of ESP-IDF v5.5.5's library, the version the CI builds with, and is written down next to the calls in the firmware's source; the 802.11p setting survives every retune, as the library's own channel change applies it again. Whether the board then receives 802.11p has not been shown on hardware.

## Throughput and drops

Frames go from the radio into a 64 KB ring buffer, one whole PCAP record per entry. A writer task takes them out and writes them to the USB driver's 32 KB buffer, and the host reads them from there.

- The firmware's notes put the USB-Serial-JTAG link at a few hundred kB/s; that figure has not been measured. On a busy channel the board drops whole frames rather than block, so the stream stays valid.
- Measured: Wi-Fi on channel 6 gave 410 to 778 records in 8 s per board.
- A record that cannot be queued to USB within 100 ms is dropped. This is what happens when **no host is reading**.
- `START` empties the ring buffer.
- Control frames, roughly one ACK per data frame, raise the drop rate on busy channels. A build with `SNIFFER_CAPTURE_CTRL_FRAMES` off leaves them out.

The board counts its drops in three counters:

| Counter | Meaning |
|---|---|
| `buffer` | The ring buffer was full: the host or USB could not keep up, or a burst. |
| `usb` | A record could not be queued to USB within 100 ms. |
| `oversize` | A frame too long for its format. |

The counters are shown **only on UART0**, in the status line every 10 s. Nothing reports them over USB, so no host, Kismet included, can see drops on the board. The NGV detector's own counters, its rate limit and full buffer among them, are the exception: they come in its counters record every 5 s, and the helpers say them in Kismet's messages ([NGV detector records](#ngv-detector-records)).

## UART0 log

The firmware logs to UART0, not to the USB port: 115200 baud, 8N1, TX on GPIO11, RX on GPIO12. On development boards this is often a second USB connector marked UART. On boards with only the native USB-C port, such as the Seeed Studio XIAO ESP32C5, you need a USB-to-UART adapter on those two pins.

<!-- VERIFY: which header pins carry GPIO11/GPIO12 on the XIAO ESP32C5 -->

Lines look like `I (<ms since boot>) sniffer: <text>`. The standard ESP-IDF boot lines come first, including `App version:`, which tells you which firmware build the board runs.

| Level | Message | When |
|---|---|---|
| I | `capturing with the Wi-Fi radio` (or `802.15.4`, `Bluetooth LE`, `ITS-G5`) | boot |
| I | `802.11p on, channel 180 (5900 MHz), receive only` | ITS-G5 boot |
| I | `Wi-Fi ch   6 of 1 (250 ms) \| captured 1234 \| dropped: buffer 0, usb 0, oversize 0` (in ITS-G5 mode `ITS-G5 ch 180 of 1 ...`) | every 10 s |
| I | `scanning <n> channel(s): <list>` | a new channel list |
| W | `cannot use channel list '<spec>'` | a refused `CHANNELS` |
| W | `channel <ch> not set: <error>` | the radio refused a channel |
| I | `dwell time <ms> ms` | `DWELL` accepted |
| W | `DWELL needs a time in ms between 20 and 60000` | `DWELL` refused |
| W | `MODE needs WIFI, 802154, BLE or ITS` | `MODE` without an argument |
| W | `unknown mode '<word>'` | `MODE` refused |
| W | `ITS-G5 (802.11p) is not supported on this chip; it has no 5 GHz radio` | `MODE ITS` on a chip without 5 GHz, such as the ESP32-S3 |
| W | `802.15.4 (Zigbee/Thread) is not supported on this chip; it has no such radio` | `MODE 802154` on a chip without 802.15.4, such as the ESP32-S3 |
| I | `restarting to capture with the 802.15.4 radio` (or `Bluetooth LE`, `Wi-Fi`, `ITS-G5`) | `MODE` to another radio |
| E | `cannot open NVS to remember the mode: <error>`, `cannot remember the mode: <error>` | the radio could not be stored |
| W | `TXTEST only works in 802.15.4 mode` | `TXTEST` in another radio |
| W | `transmit failed: <error>` | `TXTEST` stopped |
| I | `sent <n> test frames on channel <ch>` | `TXTEST` done |
| W | `unknown command '<word>'` | anything else |
| I | `stream restarted by host, NGV OFF` (`stream restarted by host, clock synchronised, NGV OFF`; the mode, or `NO`, last) | `START` |
| I | `promiscuous filter 0x0000007f` | the first host `START` in ITS-G5 mode, and each later one after which the filter, read back, has changed: `0x0000007f` with the NGV detector on, `0x00000037` with it off (this project's build) |
| I | `NGV CAND since START: seen <n> (errored <n>, misc <n>, candidates <n>) \| passed on <n> \| rate-limited <n>, buffer full <n>, truncated <n> \| last: rx_state 0x.. rate 0x.. format <n> type <n> sig_len <n> dump_len <n> block <n> \| filter 0x........` (or `NGV ALL ...`) | every 10 s while the NGV detector is on |
| W | `NGV needs the ITS-G5 radio` | `START ... NGV=` in another radio, or on a chip without the detector |
| W | `NGV needs OFF, CAND or ALL` | `START ... NGV=` with another value |
| W | `start marker not sent, is the host reading the port?` | `START` answer not written |
| I | `Bluetooth controller ready, scanning all three advertising channels` | Bluetooth LE boot |
| W | `Bluetooth scan did not start: rc=<n>` | the scan failed to start |
| E | `out of memory` | boot failed |

Builds from before these two texts were corrected print `MODE needs WIFI or 802154`, and say "Wi-Fi" in the restart line when switching to Bluetooth LE. The image on the four test boards already has the corrected texts. Builds from before ITS-G5 mode print `MODE needs WIFI, 802154 or BLE`.

## Differences from older firmware

Boards flashed from the sibling project's browser flasher, or with its older builds, speak the same protocol with these differences:

| Build | Radios | Differences that matter to a host |
|---|---|---|
| This project, `v0.4.0` | Wi-Fi, 802.15.4, BLE, ITS-G5 | none |
| This project, `v0.2.0` and `v0.3.0` (the same firmware) | Wi-Fi, 802.15.4, BLE, ITS-G5 | no `CAPS` reply: `CAPS` is logged as `unknown command 'CAPS'` on UART0 and nothing comes back on USB, so a host falls back to offering every radio |
| This project, ITS-G5 builds from before the NGV detector | Wi-Fi, 802.15.4, BLE, ITS-G5 | no NGV detector: `START`'s `NGV=` is ignored and the answer is a plain marker; `START`'s time is taken when the writer task picks the request up, up to about 0.1 s late |
| This project's `v0.1.0` | Wi-Fi, 802.15.4, BLE | no ITS-G5: `MODE ITS` is refused as `unknown mode 'ITS'`, and the stream keeps its link type; `CHANNELS` that repeats the lock logs a line every time |
| Sibling 1.2.0 (the sibling's browser flasher) | Wi-Fi, 802.15.4, BLE | BLE flags `0x0013` and a zeroed CRC; command lines at most 63 characters; channel lists cut at 39 entries, so `CHANNELS 1-177` loses 169, 173 and 177; two of four boards on it did not answer `START` in one test (below) |
| Sibling 1.1.0 | Wi-Fi, 802.15.4 | no BLE: `MODE BLE` is ignored, with no reboot, and the stream keeps its link type; the default partition table |
| Sibling 1.0.0 | Wi-Fi only | no `MODE`, no `TXTEST`; the default partition table; on the test board it answered `START` but sent no Wi-Fi records at all (the board had been on 802.15.4 when flashed; cause not isolated) |

- With 1.2.0, Kismet would drop every BLE packet, because the CRC flags are clear. Both Kismet helpers detect this, fill in the CRC and the flags, and say so once each time the source opens. In the tests a board on the published 1.2.0 image captured Wi-Fi, 802.15.4 and BLE under the C helper, local and remote, and under the Python remote helper, with its BLE packets put right this way.
- In an earlier hardware run, all four boards came with the sibling's 1.2.0 build (app version `5cdab32-dirty`, the same build as the sibling's browser flasher image). In the flashing script's 3 s check, two of them answered `START` and two streamed Wi-Fi but did not answer it. The cause is unknown. After this project's firmware was flashed (a development build), all four worked. They now run the firmware of `v0.1.0`, an image (SHA-256 starting `01a50bd6`) that differed from a build of the source of the time only in what it prints on UART0, such as its version and build time. It has no ITS-G5 mode (the table above): for ITS-G5, flash a build of the current source. The board flashed back to 1.2.0 for the later test answered `START` every time.
- With 1.0.0 and 1.1.0, the missing radios never sync: the board keeps sending the old link type. The helpers report `<name>: lost sync (the board sends link type 127, not 256)` (or `127, not 283`, or `283, not 256`), never `capturing`, and give up after 15 s.
- Every firmware before ITS-G5 mode, the sibling's and `v0.1.0` included, does the same for an ITS-G5 source, and so does an ESP32-S3: `<name>: lost sync (the board sends link type 127, not 147); its firmware has no V2X (ITS-G5) mode: flash the current sniffer firmware, on an ESP32-C5 (an ESP32-S3 has no 5 GHz radio)`.
- Upgrading 1.0.0 or 1.1.0 needs the new partition table: flash the merged image at 0x0 (this project's web flasher does), not the app alone.

There is no command to ask the board for its firmware version. Read the `App version:` line on UART0, or watch for the helpers' one-time BLE message under Kismet. See [Flashing the Firmware](Flashing-the-Firmware).

## Build-time settings

`idf.py menuconfig`, under **Packet Sniffer Configuration**, sets the defaults a host sees:

| Option | This project | Meaning |
|---|---|---|
| `SNIFFER_CHANNEL_HOPPING` | off | Built-in Wi-Fi list: every channel of the band (on) or the start channel only (off). ITS-G5 always starts on 180 alone |
| `SNIFFER_HOP_INTERVAL_MS` | 250 | Default dwell. menuconfig allows 50 to 60000; `DWELL` at run time allows 20 to 60000 |
| `SNIFFER_START_CHANNEL` | 6 | Wi-Fi channel after boot |
| `SNIFFER_2G_MAX_CHANNEL` | 13 | Top of the 2.4 GHz part of the built-in hop list (hopping on only) |
| `SNIFFER_BAND` | DUAL | 2.4 GHz, 5 GHz or both, in Wi-Fi mode: the driver's band mode, and the only channels `CHANNELS` takes ([CHANNELS](#channels)). ITS-G5 mode always runs the driver in both bands, so a 2.4 GHz build still has it |
| `SNIFFER_LINKTYPE` | RADIOTAP (127) | Wi-Fi link type. The Kismet helpers need 127 and refuse a 105 build. ITS-G5 is always 147, with the radiotap header, whatever is chosen here |
| `SNIFFER_CAPTURE_CTRL_FRAMES` | on | Capture control frames too |
| `SNIFFER_RINGBUF_SIZE` | 65536 | Capture ring buffer, bytes |
| `SNIFFER_USB_TX_BUF_SIZE` | 32768 | USB driver transmit buffer, bytes |

With hopping on, the built-in 5 GHz list has 25 channels and leaves out 169, 173 and 177; they are reachable only by asking for them.

## Related pages

- [How It Works](How-It-Works): where the board, the helpers and Kismet fit together.
- [Flashing the Firmware](Flashing-the-Firmware): building and flashing, backups, erasing.
- [Channel Control](Channel-Control): channels as Kismet drives them.
- [ITS-G5 Capture](ITS-G5-Capture): what Kismet makes of the ITS-G5 records, and what is not yet known about the mode.
- [Wi-Fi HaLow Capture](Wi-Fi-HaLow-Capture): the separate HaLow monitor firmware, its regions and its sub-GHz S1G channels.
- [Troubleshooting](Troubleshooting): boards that stay quiet, reset, or disappear.
- [Development and Testing](Development-and-Testing): the fake board, which speaks this protocol on a pseudo-terminal.
