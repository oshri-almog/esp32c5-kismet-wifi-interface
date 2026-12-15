# Hardware and the conducted bench

> **Conducted only, never over the air.** No antenna anywhere in the chain. The
> HackRF is a signal generator into a cable; it never receives here, and no board
> ever transmits over the air. Transmitting on these aviation/satellite/safety
> frequencies is illegal — the attenuators keep the RF inside the coax.

## What you need

| Part | What to use | Notes |
|---|---|---|
| Signal source | HackRF One, USB to the PC | Plays the IQ recordings. See the Windows throughput note below |
| Attenuators (HackRF -> dongle chain) | **at least 60 dB in total**, SMA, each pad rated to the band in use (through 6 GHz for the 1.5-1.6 GHz links) | The bench used **two 30 dB pads**. Never below 60 dB into the dongle |
| Attenuator (board -> board chain) | **one 30 dB pad**, for the Remote ID board-to-board path only | A board's Wi-Fi/BLE transmit is far weaker than the HackRF; 30 dB is enough there |
| Cable | short SMA male-to-male coax rated to the band; U.FL (IPEX) pigtail to reach a board's U.FL socket | Check SMA against RP-SMA on any Wi-Fi board |
| RTL-SDR dongle | see "Which dongles hear HF" | One per link; the app addresses each by its serial |
| Android phone | any Android phone running the Kismet Remote app, plus a powered USB hub | The dongle (and boards) hang off the hub; the phone does not power them all |
| ESP32-C5 boards | for the Wi-Fi/BLE/802.15.4/ITS-G5 and Remote ID paths | Turned off in the app for the dongle-only links |
| Kismet host | a machine running Kismet built with ESP32-C5 support (or the Docker image) | The app connects to it as a remote capture source |

The phone, the hub and the Kismet host are off the RF chain entirely — only the
HackRF, attenuators, cable and dongle (or the two boards) carry RF.

## Why at least 60 dB into the dongle

A HackRF One puts out up to about 0 dBm at these frequencies with its amp on and
full gain. An RTL-SDR's front end overloads tens of dB below that, and the point
of the chain is as much to **keep the RF in the coax** as to set a sane level.
Two 30 dB pads (60 dB) put the HackRF's strongest burst comfortably below the
dongle's overload while still well above its noise floor, and leak nothing an
antenna could pick up. Use more if the dongle clips (the app's card reports it);
never less.

The Remote ID path is different: one ESP32-C5 transmits Open Drone ID and another
receives it, both low-power ESP radios, so **one 30 dB pad** between their antenna
connectors is the right level — the same pad the board's ITS-G5 cabled test uses.
The 60 dB rule is specifically for the HackRF-fed dongle chain.

> The level budget, pads, cables, U.FL handling and the full safety checklist are
> worked out on the wiki's [Guide: Cabled RF Test](../../docs/wiki/Guide-Cabled-RF-Test.md)
> (section 1 safety, section 2 parts, section 3 level budget). It is written for
> the board's ITS-G5 mode at 5.9 GHz, but the parts and the rules carry over.

## Which dongles hear HF (the 8.9 MHz HFDL link)

HFDL sits at 8.9 MHz, below an R820T/R860 tuner's range, so the dongle must reach
HF some other way:

- **RTL-SDR Blog V4 / V4 Lite**: a built-in upconverter, switched in automatically
  by librtlsdr 2.0.3 below 28.8 MHz. No external upconverter needed.
- **RTL-SDR Blog V3, or a plain R820T dongle used by this project**: no upconverter,
  reached by **direct sampling on the Q branch** below ~24 MHz. The app's HF path
  does this automatically below 24 MHz on an R820T.
- **A plain R820T dongle with no direct-sampling wiring**: cannot do HF at all.

A lesson from the bench: the cabled dongle was an **R820T (a V3-type, not a V4)**,
so the first attempt to tune 8.9 MHz failed silently (the tuner PLL would not lock
and librtlsdr returned zero). The fix was to use direct sampling on the Q branch
below 24 MHz on an R820T — now in the app. If the card shows no level on HFDL,
confirm the dongle type (the app's card names the tuner) before suspecting the
recording. The other links (131 MHz and up) work on any ordinary R820T dongle.

## Wiring

```text
  PC (HackRF tools) ── USB ── HackRF One
                                 │ ANTENNA port
                                 │
                            30 dB pad
                                 │
                            30 dB pad          (>= 60 dB total, no antenna)
                                 │
                            SMA coax
                                 │
                       RTL-SDR dongle (antenna connector)
                                 │ USB
                           powered USB hub ──── ESP32-C5 board(s)
                                 │ USB
                            Android phone  (Kismet Remote app)
                                 │ Wi-Fi / network
                            Kismet host  (ESP32-C5-aware Kismet)


  Remote ID board-to-board path (no HackRF):

     ESP32-C5 (TX, Open Drone ID) ── 30 dB pad ── ESP32-C5 (RX) ── USB ── hub ── phone ── Kismet
     antenna connector                            antenna connector
```

Nothing in either chain has an antenna. Tighten SMA joints by hand (or ~0.6 N·m);
click U.FL plugs straight on and relieve the strain.

## Windows HackRF TX throughput limit (~25 MB/s)

On the test PC (Windows), `hackrf_transfer` sustained only about **25-30 MB/s** of
TX throughput, with every Windows build of the HackRF tools tried, on a hub or a
root port alike. That caps the usable sample rate: a HackRF needs 2 bytes/sample,
so ~25 MB/s is about **12.5 MS/s**. All the dongle links here are played at
**2-4 MS/s** (4-8 MB/s), well under the limit, so Windows is fine for them.

Keep it in mind only if you make a wider recording: at 4 MS/s (the Iridium file)
the HackRF needs 8 MB/s, still comfortable; much above that on Windows will
underrun and silently corrupt the signal. Play from a local SSD, not a
cloud-synced folder, and use `-n` so each run ends by itself. A Linux host clears
the limit if you ever need a wider file.
