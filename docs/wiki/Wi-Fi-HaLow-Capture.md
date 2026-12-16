This page covers capturing Wi-Fi HaLow — IEEE 802.11ah, the sub-GHz "S1G" Wi-Fi of long-range, low-power IoT — with a Morse Micro MM6108 board: what it receives and what it cannot, the regions and their channels, how the board is driven from the Android app, what Kismet makes of the frames, and what has not been proven yet. It is for anyone running a HaLow source, or thinking of one. HaLow is a radio apart from those the ESP32-C5 and ESP32-S3 sniffer firmware offers: it needs its own modem and its own firmware.

> **Warning:** Wi-Fi HaLow runs in the licence-exempt sub-GHz bands, and those bands differ by country — 902–928 MHz in the US, 863–868 MHz in much of Europe, and others elsewhere ([Channel Control](Channel-Control#wi-fi-halow-regions-and-sub-ghz-channels)). Set the region to the one you are in, so the board stays on channels you are allowed to use. Capture is receive only — this project never transmits on HaLow — but recording other people's traffic can still be restricted where you are. Only capture where you are authorised to.

> **Note:** HaLow support is new, from `v0.4.0` (2026-12-16), and the monitor firmware is a separate project that is not hosted here. On a bench the firmware has streamed S1G records to the host over USB; capture against production HaLow networks has had little testing. A 4 or 8 MHz channel is scanned through the 2 MHz channels inside it, so the radiotap channel is a 2 MHz one rather than the width a station operates on, and monitor firmware built before 2026-12-16 does not tune 4 and 8 MHz channels at all ([Wide channels](#wide-channels-4-and-8-mhz)). See [Limits](#limits).

## At a glance

| | |
|---|---|
| What it is | Wi-Fi HaLow (IEEE 802.11ah, S1G): OFDM on narrow channels of 1, 2, 4 and 8 MHz in the licence-exempt bands around 900 MHz |
| Bands | 902–928 MHz in the US, 863–868 MHz in Europe, and others by region |
| Hardware | a Morse Micro **MM6108** 802.11ah modem over SPI on an ESP32-S3 host — the Heltec HT-HC32 ("RC32") and the Seeed/Elecrow XIAO ESP32-S3 with a HaLow module; not an ESP32-C5 or a plain ESP32-S3 |
| Firmware | a separate HaLow monitor project, not in this repository and not on the web flasher ([What you need](#what-you-need)) |
| Channels | the chosen region's S1G channels; the number alone fixes the width within a region; the default scan set is the region's 8 MHz channels (the US `12`, `28`, `44`) |
| From the board | link type 127 (radiotap): the 802.11 S1G frame, with the sub-GHz frequency it was received on in the radiotap Channel field |
| To Kismet | link type 127 (radiotap), the record unchanged |
| Kismet phy | the stock `IEEE802.11` phy reads the frames as S1G; there is no phy of its own, unlike ITS-G5 |
| Regions | US, CA, AU, NZ, JP, KR, EU, GB, IN, and *All regions*, from the Morse Micro MM-IoT-SDK regulatory database |
| Driven by | the [Android app](Android-App#wi-fi-halow): pick the HaLow radio, a region, a bandwidth and a channel set |
| Boards | HaLow (MM6108) boards only; the ESP32-C5 and ESP32-S3 sniffer firmware has no HaLow ([Hardware](Hardware#which-chip-captures-what)) |
| Transmits | never (receive only) |
| Received so far | S1G records streamed to the host on a bench (2026-12-15); a HaLow access point's beacons heard at 8, 4, 2 and 1 MHz on a bench (2026-12-16, [Wide channels](#wide-channels-4-and-8-mhz)); on production networks, little |

## What it receives, and what it cannot

A HaLow board is a Wi-Fi monitor moved down to the sub-GHz band. The MM6108 modem does the 802.11ah PHY and hands the host 802.11 S1G frames — beacons, management and data — on the channels it is scanning. Each frame reaches Kismet with the MAC addresses, the channel and the signal, the same as a 2.4/5 GHz Wi-Fi capture, only at 900 MHz and on channels 1 and 2 MHz wide as often as 4 and 8.

**Where there is traffic.** HaLow is used for long-range IoT: sensors, cameras, building and agricultural networks, and access points that reach far further than ordinary Wi-Fi at these frequencies. It is far less common than 2.4 GHz Wi-Fi, and what there is sits on the region's channels, so set the region before you look.

**What it cannot receive:**

- **Anything that is not 802.11ah.** The MM6108 is a HaLow modem, not a general sub-GHz software-defined radio. Other things that share the 900 MHz band — LoRa, sub-GHz Zigbee, proprietary ISM links, TPMS and the like — it does not decode. For those, a dongle-based source is the tool ([Hardware](Hardware)).
- **Channels outside the set region.** The board resolves a channel number against its active region and tunes only to channels that region allows. Set the region first ([REGION](Firmware-Protocol#region)).
- **Data sent across a whole 4 or 8 MHz channel.** The modem's scan tunes 1 and 2 MHz channels only, so the board listens to a wide channel through the 2 MHz channels inside it. That is where an S1G network beacons and exchanges its management and control frames, so the network and its stations are found; data frames sent the full 4 or 8 MHz wide are not received ([Wide channels](#wide-channels-4-and-8-mhz)).
- **The exact operating width from the radiotap alone.** The radiotap carries the 2 MHz (or 1 MHz) channel a frame was heard on, so a station on an 8 MHz channel shows on a narrower one. The true width is in the beacon's S1G Operation element; reading it is a Kismet-side improvement not yet made ([What Kismet shows](#what-kismet-shows)).

## What you need

- **A HaLow board** — a Morse Micro MM6108 modem on an ESP32-S3 host, such as the Heltec HT-HC32 ("RC32") or a Seeed/Elecrow XIAO ESP32-S3 with a HaLow module. A plain ESP32-C5 or ESP32-S3 has no HaLow modem and cannot capture it; a HaLow board captures HaLow alone and none of the other radios ([Hardware](Hardware#which-chip-captures-what)).
- **The HaLow monitor firmware**, which is **a separate project, not in this repository and not on the web flasher.** It statically links Morse Micro's `morselib`, distributed only as a binary under the Morse Micro Binary Distribution Licence, so it cannot be redistributed here or offered from the public flasher. You build it yourself against Morse Micro's **MM-IoT-SDK**, obtained through their developer programme, and flash the image with esptool using `--chip esp32s3` (the host MCU) — not the web flasher. [Flashing the Firmware](Flashing-the-Firmware#wi-fi-halow-80211ah) has the steps.
- **The Android app.** HaLow is driven from the app today: it reads the board's `CAPS` reply, offers the **HaLow** chip only on a board that reports `radios=halow`, and gives you the region, bandwidth and channel pickers ([Android App](Android-App#wi-fi-halow)). The standalone Kismet helpers (the C helper and the Python remote helper) do not yet carry a HaLow source type.
- **A sub-GHz antenna** for the board's band. A 2.4/5 GHz Wi-Fi antenna is the wrong size for 900 MHz.
- **A GPS or the phone's position**, if you want to know where stations were heard. Every device is placed where the receiver was, as any device is; the Android app sends the phone's position with every packet.

## Start a source

HaLow runs through the Android app, which acts as a remote radiotap source to Kismet:

1. On the app's capture tab, a HaLow board's card shows a **HaLow** chip — offered only when the board's `CAPS` reply lists `halow` ([Board capabilities](Android-App#board-capabilities)). Pick it.
2. Choose a **region** — the country or band you are in, or *All regions* to sweep every plan ([Channel Control](Channel-Control#wi-fi-halow-regions-and-sub-ghz-channels)).
3. Choose a **bandwidth** (1, 2, 4 or 8 MHz, or *All*) and, below it, the **channels** to scan. Left empty, the board scans the region's default set — its 8 MHz channels, or every channel where it has none that wide.

Under the covers the app sends the board `REGION <code>` and then `CHANNELS <numbers>`, or `CHANNELS *` under *All regions*, where channel numbers collide across regions and the board sweeps the cross-region union by frequency instead ([REGION](Firmware-Protocol#region)). The board hops the set itself, and the app offers Kismet the same channels to hop or lock. The source's UUID is `E5C50005-0000-0000-0000-<MAC>`: digit 5 is HaLow ([Source Definitions](Source-Definitions#what-kismet-shows-for-a-source)).

## Regions and channels

Wi-Fi HaLow has a different channel plan in each regulatory region, and a channel **number means nothing without the region**: the US channel 1 is 902.5 MHz, the EU channel 1 is 863.5 MHz. The project knows ten plans — US, CA, AU, NZ, JP, KR, EU, GB, IN and *All regions* — taken from the Morse Micro MM-IoT-SDK regulatory database, so a number the app sends resolves to the same physical channel on the board.

- **Within a region the number fixes the width.** In the US plan, `12`, `28` and `44` are the 8 MHz channels; others are 4, 2 or 1 MHz. A region with no 8 MHz channel (India, for one) is narrower throughout.
- **The default scan set** is the region's 8 MHz channels, or every channel where the region has none that wide.
- **All regions** sweeps the cross-region union of every distinct channel by frequency, for finding HaLow on an unknown plan; a single region keeps you within one country's channels.

[Channel Control](Channel-Control#wi-fi-halow-regions-and-sub-ghz-channels) has the full picture, and [REGION](Firmware-Protocol#region) the command the app sends.

## Wide channels (4 and 8 MHz)

The MM6108's scan, which the monitor firmware uses to hop, tunes only 1 and 2 MHz channels: the Morse Micro SDK leaves every 4 and 8 MHz channel out of the list it gives the modem, without an error. So the firmware scans a wide channel through the region's 2 MHz channels that lie inside it (1 MHz ones where a region has no 2 MHz channel there). The US 8 MHz channel 44, 920–928 MHz, is scanned as the 2 MHz channels 38, 42, 46 and 50 (921, 923, 925 and 927 MHz), and the default US set 12, 28 and 44 as the twelve 2 MHz channels from 905 to 927 MHz.

- **What is heard.** An S1G network beacons, and sends its management and control frames, on a 1 or 2 MHz primary channel inside its band, so the board finds the network and its stations on whichever 2 MHz channel holds the primary. Data frames sent the full 4 or 8 MHz wide are not received.
- **What the frequency says.** Each frame carries the 2 MHz channel it was heard on: an access point on the US 8 MHz channel 44 with its primary on channel 42 shows at 923 MHz.
- **Firmware built before 2026-12-16** passes the wide channels to the modem as they are, so a scan set of 4 and 8 MHz channels alone — the default set included — leaves the modem on whatever it was last tuned to, about 915 MHz on the boards tested, whichever wide channel was asked for. Frames still arrive, from whatever is on that frequency, so the fault is easy to take for the primary-channel labelling above. Rebuild the monitor firmware and flash it again ([Flashing the Firmware](Flashing-the-Firmware#wi-fi-halow-80211ah)).
- **Tested** on a bench on 2026-12-16 against a HaLow access point moved between US 8 MHz channel 28, 4 MHz channel 40, 2 MHz channel 18, 1 MHz channel 37 and 8 MHz channel 44: with the board on the access point's channel, and hopping every channel of that width, its beacons were heard each time, always on a frequency inside its channel; on a channel of the same width elsewhere, none were.

## What Kismet shows

HaLow frames reach Kismet as radiotap (link type 127), the same framing as Wi-Fi, so Kismet reads them under its stock **IEEE802.11** phy — there is no phy of its own, unlike ITS-G5. The devices appear among the Wi-Fi devices:

- **Devices** are made by their 802.11 address, as any Wi-Fi device is: access points, their clients, and whatever else is on the HaLow network.
- **Channel and frequency** come from the radiotap Channel field the board fills with the sub-GHz frequency the frame was received on: for a 1 or 2 MHz channel its own centre, and for a 4 or 8 MHz channel the 2 MHz channel inside it that the frame was heard on — 921, 923, 925 or 927 MHz for the US 8 MHz channel 44, not its 924 MHz centre ([Wide channels](#wide-channels-4-and-8-mhz)). Kismet shows these as 802.11ah channels. The board's channel numbers resolve against its active region.
- **Location** is where the receiver was when it heard the station — Kismet's GPS, or the phone's from the Android app — never a position the station itself reports.
- **Signal** is the board's, in dBm.

> **Note:** The frequency Kismet shows is the narrow channel an S1G frame was received on, because that is what the radiotap carries; a station on an 8 MHz channel beacons on its 1 or 2 MHz primary, and the board listens to wide channels through their 2 MHz channels, so Kismet labels it with the narrow channel rather than the 8 MHz one it operates on. The true operating width and the base channel are in the beacon's S1G Operation element; reading that out is a Kismet-side dissector improvement that has not been made yet ([Channel Control](Channel-Control#wi-fi-halow-regions-and-sub-ghz-channels)).

## Limits

- **New, and thinly tested on the air.** HaLow arrived in `v0.4.0` (2026-12-16). On a bench the monitor firmware streamed S1G records to the host over USB (2026-12-15), which proves the capture and streaming path; capturing a production HaLow network in Kismet has had little testing.
- **A separate, closed firmware.** The monitor firmware is not in this repository and cannot be, because it links Morse Micro's `morselib` under the Morse Micro Binary Distribution Licence. You build it from the MM-IoT-SDK and flash it with esptool ([What you need](#what-you-need)); the web flasher does not touch it.
- **S1G only.** The MM6108 decodes 802.11ah and nothing else on the band — it is not a general sub-GHz receiver.
- **Wide channels through their 2 MHz channels.** A 4 or 8 MHz channel is scanned as the 2 MHz channels inside it: the network is found, but data sent across the whole width is not received, and the channel shown is the narrow one, as above, until the S1G Operation element is read. Monitor firmware built before 2026-12-16 does not tune wide channels at all and needs rebuilding ([Wide channels](#wide-channels-4-and-8-mhz)).
- **The USB stream.** The monitor firmware writes its PCAP stream by polling the USB-serial-JTAG FIFO directly, because driving it through the IDF driver while the MM6108 SPI link is busy could starve the transmit path; this was the fix that first got a clean S1G stream to the host.

## Related pages

- [Channel Control](Channel-Control#wi-fi-halow-regions-and-sub-ghz-channels): the regions and their sub-GHz channels, in full.
- [Firmware Protocol](Firmware-Protocol): the line protocol, the [CAPS](Firmware-Protocol#caps) reply that advertises `halow`, and the [REGION](Firmware-Protocol#region) command.
- [Hardware](Hardware#which-chip-captures-what): which chip and board captures what.
- [Flashing the Firmware](Flashing-the-Firmware#wi-fi-halow-80211ah): building the separate HaLow firmware and flashing it with esptool.
- [Android App](Android-App#wi-fi-halow): the region, bandwidth and channel pickers that drive a HaLow board.
- [ITS-G5 Capture](ITS-G5-Capture): the other radio that rides the Wi-Fi path with a link type of its own.
