#!/usr/bin/env python3
"""A stand-in for an ESP32-C5 sniffer board, on a pseudo-terminal. POSIX only (Linux, WSL).

For developing and testing the Kismet helpers without hardware: tests/kismet_e2e.sh (the C helper,
kismet_cap_esp32c5), tests/remote_e2e.sh (the Python remote helper) and the Docker demo image, where
docker/entrypoint.sh starts it from /opt/esp32c5/fake_board.py (tests/docker_smoke.sh). It speaks
the firmware's line protocol and streams made-up traffic that depends on the channel it is tuned
to, so hopping and both Wi-Fi bands can be seen working in Kismet:

    python3 tools/fake_board.py /tmp/esp32c5-fake            creates the port, Wi-Fi to start with
    kismet -c esp32c5:device=/tmp/esp32c5-fake

The C helper also takes the pseudo-terminal by its name (esp32c5-pts/3). Run this as the user that
Kismet, or the helper opening the port, runs as: the pseudo-terminal is its maker's (mode 0620), and
kismet_cap_esp32c5 drops every capability, root's power to open other users' files included. A
Kismet started with sudo needs this started with sudo as well.

    Wi-Fi     three access points: ESP32C5-FAKE-24 on channel 6, -5LOW on 36, -5HIGH on 149
    802.15.4  a node sending data frames on channel 15, and another on 25
    BTLE      an advertiser called ESP32C5-FAKE (the radio scans 37-39 together, so always)
    ITS-G5    on channel 180 (5900 MHz) a vehicle sending CAMs and DENMs, another sending signed
              CAMs, and a station whose frames are no GeoNetworking; on 176 a third vehicle. The
              signed CAMs' station, fe:38:4c:e0:b8:90, is an 802.11bd (NGV) one: its group-addressed
              802.11p frames carry Duration/ID 2, where a Release 1 station's carry 0
              (IEEE 802.11-2024 clause 31.2.1)

With the NGV detector on (START ... NGV=CAND or NGV=ALL, ITS-G5 only, as the firmware takes it) the
board also "hears" what an 802.11p receiver makes of 802.11bd PPDUs: per 10 frames on 180 one of the
14 PPDUs of the NGV test vectors on 5900 MHz, as an FCS-failed frame whose first 7 octets are the
RL-SIG, NGV-SIG and RNGV-SIG, and four errored frames that are none (a candidate that does not match,
one at another rate, a metadata-only one and one of 3 octets); on 182 the two PPDUs on 5910 MHz. It
forwards them as the firmware does (CAND: candidates at 3 Mb/s; ALL: everything), rate-limited, with
the firmware's stats record first after the marker and every 5 s.

At start it prints a line of boot text (ESP-ROM:esp32c5-fake), which the helpers have to skip, then
its boot marker and a PCAP header. Like the firmware it remembers its radio, and asking for another
one reboots it. As on the real board, whose USB-Serial-JTAG port stays enumerated through a software
reset, the port stays open: the board is deaf for about half a second, drops whatever it is sent
meanwhile, then prints its boot marker and a PCAP header in the new link type. With --vanish the
port goes away instead, for two seconds, and comes back as a new pseudo-terminal behind the same path.

Where it differs from the firmware (the wiki's Firmware-Protocol page has the real thing): it
remembers its radio only while it runs, so each start boots in the radio on its command line; it
reads command words in any case; it ignores TXTEST and commands it does not know, and refuses
CHANNELS 0 and AUTO; its timestamps are wall-clock time whatever START says (unless
--firmware-clock); in 802.15.4 it starts
locked on channel 15, where the firmware's built-in list hops 11-26; and it has no MAC and no UART
log: its "[fake]" lines on standard output take the log's place. Those say every CHANNELS it takes,
the one channel it is locked on already included, which the firmware passes over without a word, so
that the tests can count what a helper sent.

Options for testing the helpers' stream handling:
    --garble N          every Nth record gets a header no stream can contain
    --inject N          every Nth record is a frame whose payload holds the whole restart signature,
                        "<<START>>\\n" and a PCAP header, as anyone on the air could send
    --restart-every N   every Nth record the board restarts its stream in place, as after a reset
                        that keeps the port: every other time right after a record, otherwise after
                        a record cut short
    --old-firmware      BTLE records the way older firmware sends them (esp32c5-wireshark-sniffer
                        1.2.0): no CRC flags, CRC zeroed, which the helpers have to fill in
    --lacks RADIO       firmware without that radio (BLE or 802154), as the sibling's 1.0.0 and 1.1.0
                        are, or without ITS-G5 (ITS), as firmware from before that mode and the
                        ESP32-S3's, which has no 5 GHz radio, are: MODE for it is ignored, so START is
                        answered in the link type of the radio the board is on, which the helpers
                        have to refuse. --lacks NGV is firmware from before the NGV detector: START's
                        NGV= is ignored, and the marker has no answer
    --firmware-clock    timestamps as the firmware keeps them: its own clock (from 0 at boot) plus
                        the difference to the time a START gave, taken when its line was read
    --silent            says nothing at all and ignores what it is sent, as a board with other
                        firmware, or stuck in its ROM's download mode, does

The Nth record is counted from the last START answered, so each of these lands in a stream a helper
asked for and is reading, never in what the board sends before anyone has the port open.

Stop it with Ctrl+C. https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Development-and-Testing
describes it in full.
"""

import os
import random
import re
import select
import struct
import sys
import time
import tty
import zlib

MODES = {"WIFI": ("wifi", 127), "802154": ("802154", 283), "ZIGBEE": ("802154", 283),
         "THREAD": ("802154", 283), "BLE": ("ble", 256), "BT": ("ble", 256),
         "BLUETOOTH": ("ble", 256), "ITS": ("its", 147), "V2X": ("its", 147),
         "ITSG5": ("its", 147), "80211P": ("its", 147)}
# ITS-G5 is radiotap and 802.11 as in Wi-Fi, under LINKTYPE_USER0 (147), as the firmware sends it
LINKTYPE = {"wifi": 127, "802154": 283, "ble": 256, "its": 147}
START_CHANNEL = {"wifi": 6, "802154": 15, "ble": 37, "its": 180}
# About 100 records a second while tuned to a channel with traffic. Kismet hops 42 Wi-Fi channels
# and only 3 have an access point, so a hopping source still sees a few hundred records a minute.
RECORD_INTERVAL = 0.01
# Time on each channel of a list, as DWELL sets it on the firmware
DEFAULT_DWELL_MS = 250
# The firmware's scan list holds every channel it can tune to: 1-14, 36-64, 100-144, 149-177
MAX_SCAN_CHANNELS = 14 + 8 + 12 + 8
# From MODE to the boot marker on the real board, with the port staying open
REBOOT_S = 0.53

WIFI_APS = {6: ("ESP32C5-FAKE-24", b"\x02\xe5\xc5\x00\x00\x06"),
            36: ("ESP32C5-FAKE-5LOW", b"\x02\xe5\xc5\x00\x00\x24"),
            149: ("ESP32C5-FAKE-5HIGH", b"\x02\xe5\xc5\x00\x00\x95")}
ZIGBEE_NODES = {15: 0x1001, 25: 0x2501}

# What --inject puts on the air: the restart signature as it appears on the wire
PCAP_MAGIC_VER = struct.pack("<IHH", 0xA1B2C3D4, 2, 4)
INJECT_BSSID = b"\x02\xe5\xc5\x00\x00\x99"
INJECT_SSID = b"FAKE-INJECT<<START>>\n" + PCAP_MAGIC_VER


def channel_ok(mode, ch):
    if mode == "ble":
        return ch == 37
    if mode == "802154":
        return 11 <= ch <= 26
    if mode == "its":
        return 172 <= ch <= 184 and ch % 2 == 0
    return (1 <= ch <= 14 or (36 <= ch <= 64 and (ch - 36) % 4 == 0)
            or (100 <= ch <= 144 and (ch - 100) % 4 == 0) or (149 <= ch <= 177 and (ch - 149) % 4 == 0))


def parse_spec(spec, mode):
    """The firmware's rule: "6", "1,6,11", "1-11", "1-13,36,149-165", "172-184". A single number has
    to be a channel of the radio; a range keeps the ones inside it. A number above 177, Wi-Fi's highest,
    refuses the spec, but in ITS-G5 mode, whose channels run to 184. None when the spec is no good, or
    holds more channels than the scan list, which the firmware refuses rather than cut short."""
    highest = 184 if mode == "its" else 177
    out = []
    for part in spec.split(","):
        lo_s, dash, hi_s = part.partition("-")
        try:
            lo = int(lo_s)
            hi = int(hi_s) if dash else lo
        except ValueError:
            return None
        if not 1 <= lo <= hi <= highest or (not dash and not channel_ok(mode, lo)):
            return None
        for ch in range(lo, hi + 1):
            if channel_ok(mode, ch) and ch not in out:
                if len(out) == MAX_SCAN_CHANNELS:
                    return None
                out.append(ch)
    return out or None


def beacon(ch, seq, ssid, bssid, extra=b""):
    freq = (2484 if ch == 14 else 2407 + 5 * ch) if ch <= 14 else 5000 + 5 * ch
    chan_flags = (0x0080 | 0x0020) if ch <= 14 else (0x0100 | 0x0040)
    radiotap = struct.pack("<BBHIBBHHbb", 0, 0, 16, (1 << 1) | (1 << 3) | (1 << 5) | (1 << 6),
                           0, 0, freq, chan_flags, -40 - (seq % 10), -95)
    body = struct.pack("<QHH", seq * 102400, 100, 0x0431)
    body += bytes([0, len(ssid)]) + ssid
    body += bytes([1, 4, 0x82, 0x84, 0x8B, 0x96])
    body += bytes([3, 1, ch])
    body += extra
    header = struct.pack("<HH", 0x0080, 0) + b"\xff" * 6 + bssid + bssid + struct.pack("<H", (seq & 0xFFF) << 4)
    return radiotap + header + body


def wifi_frame(ch, seq):
    ap = WIFI_APS.get(ch)
    if ap is None:
        return None
    ssid, bssid = ap
    return beacon(ch, seq, ssid.encode(), bssid)


def wifi_inject(ch, seq):
    # The SSID carries "<<START>>\n" and the PCAP magic; a vendor element carries a whole stream
    # start, marker with a nonce and a complete global header
    vendor = b"\x00\xe5\xc5\x01" + b"\n<<START>> 0badc0de\n" + global_header("wifi")
    return beacon(ch, seq, INJECT_SSID, INJECT_BSSID, bytes([221, len(vendor)]) + vendor)


def tap_header(ch, seq):
    tap = struct.pack("<BBH", 0, 0, 48)
    tap += struct.pack("<HHB3x", 0, 1, 0)                      # FCS type: none
    tap += struct.pack("<HHf", 1, 4, -55.0 - (seq % 5))        # RSS, dBm
    tap += struct.pack("<HHHBx", 3, 3, ch, 0)                  # channel, page 0
    tap += struct.pack("<HHB3x", 10, 1, 200)                   # LQI
    tap += struct.pack("<HHQ", 5, 8, time.time_ns())           # start of frame
    return tap


def zigbee_frame(ch, seq):
    node = ZIGBEE_NODES.get(ch)
    if node is None:
        return None
    mac = struct.pack("<BBBHHH", 0x41, 0x88, seq & 0xFF, 0x1234, 0xFFFF, node) + b"esp32c5 fake node"
    return tap_header(ch, seq) + mac


def zigbee_inject(ch, seq):
    mac = struct.pack("<BBBHHH", 0x41, 0x88, seq & 0xFF, 0x1234, 0xFFFF, 0x0999)
    return tap_header(ch, seq) + mac + b"\n<<START>>\n" + global_header("802154")


def ble_crc(pdu):
    state = 0xAAAAAA
    for cur in pdu:
        for _ in range(8):
            nxt = (state ^ cur) & 1
            cur >>= 1
            state >>= 1
            if nxt:
                state |= 1 << 23
                state ^= 0x5A6000
    return struct.pack("<I", state)[:3]


def ble_record(adva, data, seq, old_firmware):
    pdu = bytes([0x40, len(adva) + len(data)]) + adva + data
    flags = 0x0001 | 0x0002 | 0x0010
    crc = b"\0\0\0"
    if not old_firmware:
        flags |= 0x0400 | 0x0800
        crc = ble_crc(pdu)
    phdr = struct.pack("<BbbBIH", 0, -62 - (seq % 6), 0, 0, 0x8E89BED6, flags)
    return phdr + struct.pack("<I", 0x8E89BED6) + pdu + crc


def ble_frame(ch, seq, old_firmware=False):
    data = b"\x02\x01\x06" + bytes([1 + len(b"ESP32C5-FAKE"), 0x09]) + b"ESP32C5-FAKE"
    return ble_record(b"\x5a\xe5\xc5\x00\x00\xc6", data, seq, old_firmware)


def ble_inject(ch, seq, old_firmware=False):
    signature = b"<<START>>\n" + PCAP_MAGIC_VER
    data = b"\x02\x01\x06" + bytes([1 + 2 + len(signature), 0xFF, 0xE5, 0xC5]) + signature
    return ble_record(b"\x5a\xe5\xc5\x00\x00\x99", data, seq, old_firmware)


# --remote-id: a drone's Open Drone ID (ASTM F3411-22a), as fixed test bytes, at the neutral test position
# 0.5, 0.5, 120 m (100 m above take-off), heading 90, 5 m/s: a Basic ID message (serial number
# ESP32C5FAKERID000001, a multirotor) and a Location message, 25 bytes each. On Wi-Fi channel 6 a
# beacon from 02:e5:c5:00:00:d1 carries both in a message pack, in the vendor element ASTM gives
# (OUI FA:0B:BC, type 0x0D); in BTLE d1:00:00:c5:e5:5a (sent least significant byte first)
# advertises them in turn, one message per legacy advertisement, as service data of UUID 0xFFFA
# (app code 0x0D). Constants, not a generator.
RID_BASIC = bytes.fromhex("02124553503332433546414b45524944303030303031000000")
RID_LOCATION = bytes.fromhex("12205a1400404b4c00404b4c00c008c00898083a3270170100")
RID_BSSID = bytes.fromhex("02e5c50000d1")
RID_ADVA = bytes.fromhex("5ae5c50000d1")


def rid_wifi_frame(ch, seq):
    pack = bytes([0xF2, 25, 2]) + RID_BASIC + RID_LOCATION
    vendor = bytes.fromhex("fa0bbc0d") + bytes([seq & 0xFF]) + pack
    return beacon(ch, seq, b"ESP32C5-FAKE-RID", RID_BSSID, bytes([221, len(vendor)]) + vendor)


def rid_ble_frame(ch, seq, old_firmware=False):
    msg = RID_LOCATION if seq % 4 >= 2 else RID_BASIC
    data = bytes([3 + 2 + len(msg), 0x16, 0xFA, 0xFF, 0x0D, seq & 0xFF]) + msg
    return ble_record(RID_ADVA, data, seq, old_firmware)


# ITS-G5: 802.11 OCB data frames without FCS, as the firmware hands them over, from the station to
# the broadcast address with the wildcard BSSID, then LLC/SNAP and GeoNetworking (ethertype 0x8947).
# The first three are the frames the ITS-G5 parser of the ESP32-C5 ITS receiver (esp32-c5-its,
# its-net/ItsParserTest.kt) is tested with, which were checked against tshark there: a CAM and a
# DENM, unsecured, from station 1234567 (02:1a:2b:3c:4d:5e, a passenger car), a single-hop broadcast
# on BTP-B port 2001 and a GeoBroadcast on port 2002; and a CAM signed as ETSI TS 103 097 has it
# (IEEE 1609.2), in a QoS data frame, from fe:38:4c:e0:b8:90, a test fixture of the vanetza stack.
ITS_CAM = bytes.fromhex(
    "08000000ffffffffffff021a2b3c4d5effffffffffffc0abaaaa0300000089471100050120500280002f0100"
    "1400021a2b3c4d5e425b1988131fd40814bb4810856d0384333fa00007d1000002020012d687198840591897a"
    "11000a3420258190708318f9e00384122b68402c08a8333ffe1fffa010000")
ITS_DENM = bytearray.fromhex(
    "08000000ffffffffffff021a2b3c4d5effffffffffffd0abaaaa0300000089471100050a2040818000340a0000"
    "0000001400021a2b3c4d5e425b19ec131fd40814bb481080000384131fd40814bb481003e800000000000007d2"
    "000002010012d687c700096b43800094e84b633d853a12d8cf648c4bd0880051a1012c0c838418c7cf8000781412f0000000")
# The DENM is as tested there but for the speed in its GeoBroadcast source position vector (PAI and
# speed, at 68), which said 0 where the CAM's, from the same place 100 ms before, says 13.89 m/s: the
# fake board sends both in turn, and Kismet showed the car at 50 and 0 km/h by turns. It is set to
# the CAM's, 0x856D.
struct.pack_into(">H", ITS_DENM, 68, 0x856D)
ITS_DENM = bytes(ITS_DENM)
ITS_CAM_SIGNED = bytes.fromhex(
    "88000000fffffffffffffe384ce0b890ffffffffffff30122300aaaa030000008947120005010381004003805620"
    "500280003201001400fe384ce0b890bf6b33441f45284006640c7081ae03bd0000a00007d1000002024ce0b890357"
    "1005a9d4225ee35bbfc824a2446d835a354583be121008302968aaf33f081fe9a103fa01419804001240001c80bbac"
    "916ae8101018003008056dfd6d627a362dc108300000000001ddff7b58400a8010280012481040301000080012581"
    "050401901a258080820427bb27c998c1eca2b10e7107980244518b3c50a3a327b5b190d090f1451f3d808083c2f3ca"
    "ebc7fa35945c030a5ae01a417adf6dffd541ccd2d92bfeb63dc15689cbd6b8e32bd5e866d9faa2fe5595e2dbb9be3e9"
    "65a7094258b4a249dfb758a078082f44cc3c3b10cf77cd90c40fee73040ad0bb4f834558137a6968178e0530906f74f"
    "14434688296e22febb6f8e21ad517eb0819a39f2aad33751f3abdedd69feaf")
# Its station is an 802.11bd (NGV) one, which sends Duration/ID 2 in the group-addressed frames it sends in
# 802.11p PPDUs (IEEE 802.11-2024 clause 31.2.1); a Release 1 station has a TXOP limit of 0 and sends 0, as the
# other stations here do. Kismet's ITSG5 phy marks the station "NGV capable" by it.
ITS_CAM_SIGNED = ITS_CAM_SIGNED[:2] + struct.pack("<H", 2) + ITS_CAM_SIGNED[4:]


def its_vehicle(mac, station_id):
    """The unsecured CAM as another vehicle sends it: its MAC as the transmitter and in the
    GeoNetworking source address, its station ID in the CAM's header"""
    frame = bytearray(ITS_CAM)
    frame[10:16] = mac            # 802.11 address 2, the transmitter
    frame[46:52] = mac            # the MAC in the source position vector's GN_ADDR, after M, ST and 10 bits
    struct.pack_into(">I", frame, 78, station_id)  # ItsPduHeader: protocol version, message ID, station ID
    return bytes(frame)


ITS_CAM_176 = its_vehicle(b"\x02\xe5\xc5\x00\x00\xb0", 0xE5C500B0)
# A frame of the same shape that is no GeoNetworking: its basic header says version 15, which no ITS
# station sends. Kismet's ITS-G5 phy has to leave it alone; its 802.11 phy sees it as any frame.
ITS_NOT_GN = (bytes.fromhex("08000000ffffffffffff02e5c50000b4ffffffffffff0000aaaa030000008947f1000501")
              + b"not GeoNetworking")
ITS_STATIONS = {180: (ITS_CAM, ITS_CAM_SIGNED, ITS_DENM, ITS_NOT_GN), 176: (ITS_CAM_176,)}


def its_radiotap(ch, seq):
    """The firmware's radiotap header in ITS-G5 mode: Wi-Fi's 16 bytes, with 5000 + 5 * channel MHz
    and 5 GHz, OFDM and half rate (the 10 MHz channels) in the Channel field"""
    return struct.pack("<BBHIBBHHbb", 0, 0, 16, (1 << 1) | (1 << 3) | (1 << 5) | (1 << 6),
                       0, 0, 5000 + 5 * ch, 0x0100 | 0x0040 | 0x4000, -70 - (seq % 10), -97)


def its_record(ch, seq, frame):
    # A sequence number of its own in every frame: Kismet drops a frame the same as one of the
    # last 1024 it took as a duplicate, and these few would be nothing else
    frame = bytearray(frame)
    struct.pack_into("<H", frame, 22, (seq & 0xFFF) << 4)
    return its_radiotap(ch, seq) + bytes(frame)


def its_frame(ch, seq):
    frames = ITS_STATIONS.get(ch)
    if frames is None:
        return None
    return its_record(ch, seq, frames[seq % len(frames)])


def its_inject(ch, seq):
    # A CAM followed by a whole stream start, marker with a nonce and a complete global header: bytes
    # past the end of the GeoNetworking packet, which its own length leaves out
    frame = its_vehicle(INJECT_BSSID, 0xE5C50099) + b"\n<<START>> 0badc0de\n" + global_header("its")
    return its_record(ch, seq, frame)


# ----------------------------------------------------------------------------------------------
# The NGV (802.11bd) detector, as the firmware's (esp32c5_sniffer.c, ngv_seen and ngv_send_stats)
# ----------------------------------------------------------------------------------------------

# The 16 FCS-failed frames of the NGV test vectors, tools/rf-testgen/vectors/ngv/ngv_as_11p.pcap of the project's
# own (MIT) NGV generator: what an 802.11p receiver decodes of 802.11bd PPDUs, as (L-SIG LENGTH, first 7 octets, MHz).
# The 7 octets are the RL-SIG, NGV-SIG and RNGV-SIG an 802.11p receiver makes of the PPDU, which Kismet's ITSG5 phy
# recognises; the rest of each frame is made up here (ngv_vector_frame). Records 11 and 14 are the 20 MHz PPDUs of
# records 10 and 13 seen through the upper 10 MHz half, on 5910 MHz.
NGV_VECTORS = (
    (144, "95626e1ceec011", 5900),
    (324, "9762ab1eee0513", 5900),
    (189, "2f5c3d8b151db9", 5900),
    (48, "957aee1ff64012", 5900),
    (57, "2f74f2883dd2ba", 5900),
    (30, "e127d236216144", 5900),
    (57, "2f6c31892511bb", 5900),
    (27, "5b7982a1babfec", 5900),
    (297, "2f2c328b6512b9", 5900),
    (405, "2d2cfb8865dbba", 5900),
    (78, "e10b1e360dad44", 5900),
    (78, "e10b1e360dad44", 5910),
    (42, "e32b1a372da945", 5900),
    (30, "e1439935452a47", 5900),
    (30, "e1439935452a47", 5910),
    (291, "5b4587a386baee", 5900),
)
NGV_5900 = tuple(i for i, v in enumerate(NGV_VECTORS) if v[2] == 5900)
NGV_5910 = tuple(i for i, v in enumerate(NGV_VECTORS) if v[2] == 5910)

NGV_OFF, NGV_CAND, NGV_ALL = "OFF", "CAND", "ALL"
NGV_MODE_BYTE = {NGV_CAND: 1, NGV_ALL: 2}
RATE_3M = 0x0B             # L-SIG RATE 1101: 3 Mb/s at 10 MHz (WIFI_PHY_RATE_6M)
RATE_6M = 0x0A             # 6 Mb/s at 10 MHz
NGV_RATE_500K = {0x0B: 6, 0x0F: 9, 0x0A: 12, 0x0E: 18, 0x09: 24, 0x0D: 36, 0x08: 48, 0x0C: 54}
NGV_RT_LEN, NGV_RT_STATS_LEN, NGV_MAX_PAYLOAD = 100, 80, 4095
NGV_RECORDS_PER_S, NGV_RECORDS_BURST, NGV_BYTES_PER_S, NGV_BYTES_BURST = 50, 100, 65536, 65536
NGV_STATS_PERIOD_S = 5.0
NGV_FILTER = 0x7F          # MGMT|CTRL|DATA|MISC|DATA_MPDU|DATA_AMPDU|FCSFAIL, as the firmware reads it back
WIFI_PKT_MGMT, WIFI_PKT_CTRL, WIFI_PKT_DATA, WIFI_PKT_MISC = 0, 1, 2, 3


def ngv_vector_frame(index):
    """The frame of NGV vector index: its 7 octets, then made-up octets to its LENGTH (FCS included), never a valid
    FCS, since the board heard it with a bad one"""
    length, prefix, _ = NGV_VECTORS[index]
    frame = bytearray(bytes.fromhex(prefix) + random.Random(index).randbytes(length - 7))
    if struct.pack("<I", zlib.crc32(frame[:-4])) == frame[-4:]:
        frame[-1] ^= 0xFF
    return bytes(frame)


def ngv_rx_ctrl(rssi, rate, legacy_length, sig_len, rx_state, noise=-97, rxend_state=0x41, bb_format=1, dump_len=None):
    """A made-up rx_ctrl, laid out as the ESP32-C5's (IDF v5.5.5, MAC v3: 64 bytes): rssi at 0, the rate code in
    byte 1, the L-SIG LENGTH in bytes 2-3 (12 bits), rxend_state 8, noise_floor 20, the driver's channel 28 (140 in
    ITS-G5 mode), cur_bb_format byte 37 bits 4-7, sig_len 56-57, dump_len 58-59 (without the FCS; by default all of
    the frame), rx_state 60"""
    if dump_len is None:
        dump_len = max(sig_len - 4, 0)
    rx = bytearray(64)
    rx[0] = rssi & 0xFF
    rx[1] = rate & 0x1F
    struct.pack_into("<H", rx, 2, legacy_length & 0xFFF)
    rx[8] = rxend_state
    rx[20] = noise & 0xFF
    rx[28] = 140
    rx[37] = (bb_format & 0xF) << 4
    struct.pack_into("<HH", rx, 56, sig_len & 0x3FFF, dump_len & 0x3FFF)
    rx[60] = rx_state
    return bytes(rx)


class NgvHeard:
    """One callback the firmware's normal path drops, with what ngv_seen() looks at. dump_len is how many of the
    frame's octets the MAC wrote, the FCS not counted: all of them unless the reception ended early, when frame holds
    just those"""

    def __init__(self, name, pkt_type, rate, sig_len, frame, rx_state=0x01, rxend_state=0x41, legacy_length=None,
                 dump_len=None):
        self.name, self.pkt_type, self.rate, self.sig_len, self.frame = name, pkt_type, rate, sig_len, frame
        self.rx_state, self.rxend_state = rx_state, rxend_state
        self.legacy_length = sig_len if legacy_length is None else legacy_length
        self.dump_len = max(sig_len - 4, 0) if dump_len is None else dump_len

    @property
    def misc(self):
        return self.pkt_type == WIFI_PKT_MISC

    @property
    def errored(self):
        return self.rx_state != 0

    @property
    def candidate(self):
        """The CAND rule: errored, not MISC, reported at 3 Mb/s and at least 7 octets"""
        return self.errored and not self.misc and self.rate == RATE_3M and self.sig_len >= 7


def ngv_vector(index):
    length = NGV_VECTORS[index][0]
    return NgvHeard("V%d" % index, WIFI_PKT_DATA, RATE_3M, length, ngv_vector_frame(index))


def ngv_garbage():
    """What else the detector hears, none of it an NGV PPDU: G1, NGV vector 0 with its second octet flipped (a
    candidate, which the signature refuses); G2, L 100 at 6 Mb/s; G3, metadata only (MISC); G4, 3 octets at 3 Mb/s"""
    g1 = bytearray(ngv_vector_frame(0))
    g1[1] ^= 0x01
    g2 = random.Random(100).randbytes(100)
    return (NgvHeard("G1", WIFI_PKT_DATA, RATE_3M, len(g1), bytes(g1)),
            NgvHeard("G2", WIFI_PKT_MGMT, RATE_6M, len(g2), g2),
            NgvHeard("G3", WIFI_PKT_MISC, RATE_3M, 57, b"", rx_state=0x7A, rxend_state=0x7A),
            NgvHeard("G4", WIFI_PKT_DATA, RATE_3M, 3, b"\x08\x00\x00"))


NGV_GARBAGE = ngv_garbage()


def ngv_heard(ch, cycle):
    """What the board hears with errors in cycle n (every 10 frames on 180, every 10 records' time on 182)"""
    if ch == 180:
        return (ngv_vector(NGV_5900[cycle % len(NGV_5900)]),) + NGV_GARBAGE
    if ch == 182:
        return (ngv_vector(NGV_5910[cycle % len(NGV_5910)]),)
    return ()


def ngv_radiotap(it_len, flags, rate_500k, mhz, rssi, noise, vendor_type):
    """The detector records' radiotap header up to the vendor data: Flags, Rate, Channel, the two signals, and a
    vendor-namespace TLV, OUI 02:E5:C5, sub-namespace 0 (ngv_radiotap_head in the firmware)"""
    return (struct.pack("<BBHIBBHHbb", 0, 0, it_len, 0x1000006E, flags, rate_500k, mhz, 0x4140, rssi, noise)
            + struct.pack("<HH", 30, it_len - 20) + b"\x02\xe5\xc5\x00" + struct.pack("<HH", vendor_type, 0))


def ngv_record(heard, mode, seq, mhz, rssi=-61, noise=-97):
    """A type 1 (errored frame) or 2 (metadata only) record's bytes after the PCAP record header, and its orig_len"""
    rx = ngv_rx_ctrl(rssi, heard.rate, heard.legacy_length, heard.sig_len, heard.rx_state, noise,
                     heard.rxend_state, dump_len=heard.dump_len)
    if heard.misc:
        n, vendor_type, flags = 0, 2, 0x40
    else:
        n, vendor_type = min(heard.sig_len, NGV_MAX_PAYLOAD), 1
        # a reception that ended early: only the dump_len octets the MAC wrote
        if heard.dump_len + 4 < heard.sig_len:
            n = min(n, heard.dump_len)
        # nor more than the driver's block holds (frame), whatever dump_len says
        n = min(n, len(heard.frame))
        flags = 0x50 if n == heard.sig_len and n >= 4 else 0x40
    data = (ngv_radiotap(NGV_RT_LEN, flags, NGV_RATE_500K.get(heard.rate, 0), mhz, rssi, noise, vendor_type)
            + struct.pack("<BBBBI", 1, NGV_MODE_BYTE.get(mode, 0), heard.pkt_type, 0, seq) + rx + heard.frame[:n])
    return data, (NGV_RT_LEN if heard.misc else NGV_RT_LEN + heard.sig_len)


def ngv_stats_record(mode, counters, mhz, uptime_ms, last=None):
    """A type 3 record (the counters, in NGV_COUNTERS order, and the last callback's fields)"""
    bb_format = 1 if last else 0  # restart_stream() clears it, as every other last field
    last = last or NgvHeard("none", 0, 0, 0, b"", rx_state=0)
    return (ngv_radiotap(NGV_RT_STATS_LEN, 0x40, 0, mhz, -128, -128, 3)
            + struct.pack("<BBHI", 1, NGV_MODE_BYTE.get(mode, 0), 0, uptime_ms & 0xFFFFFFFF)
            + struct.pack("<8I", *(counters[k] for k in NGV_COUNTERS))
            + struct.pack("<BBBBHHI", last.rx_state, last.rate, bb_format, last.pkt_type, last.sig_len,
                          last.dump_len, NGV_FILTER))


NGV_COUNTERS = ("seen", "errored", "misc", "candidates", "forwarded", "rate_limited", "ring_full", "truncated")


def ngv_test_records():
    """The NGV test vectors and G1-G4 as the firmware's records in ALL mode: (MHz, record bytes, orig_len), for a
    DLT 127 pcap that Kismet replays (tests/kismet_e2e.sh)"""
    out = []
    for seq, heard in enumerate([ngv_vector(i) for i in range(len(NGV_VECTORS))] + list(NGV_GARBAGE), 1):
        mhz = NGV_VECTORS[int(heard.name[1:])][2] if heard.name.startswith("V") else 5900
        data, orig = ngv_record(heard, NGV_ALL, seq, mhz)
        out.append((mhz, data, orig))
    return out


def write_ngv_pcap(path, t0=1795200000):
    """ngv_test_records() as a DLT 127 pcap, one record a second from t0"""
    out = [struct.pack("<IHHiIII", 0xA1B2C3D4, 2, 4, 0, 0, 65535, 127)]
    for i, (_, data, orig) in enumerate(ngv_test_records()):
        out.append(struct.pack("<IIII", t0 + i, 0, len(data), orig) + data)
    with open(path, "wb") as f:
        f.write(b"".join(out))


class TokenBucket:
    """The firmware's: refilled from the time now, rate per second, at most burst"""

    def __init__(self, rate, burst, now):
        self.rate, self.burst, self.tokens, self.at = rate, burst, float(burst), now

    def refill(self, now):
        self.tokens = min(self.burst, self.tokens + (now - self.at) * self.rate)
        self.at = now


def global_header(mode):
    return struct.pack("<IHHIIII", 0xA1B2C3D4, 2, 4, 0, 0, 65535, LINKTYPE[mode])


FRAMES = {"wifi": wifi_frame, "802154": zigbee_frame, "ble": ble_frame, "its": its_frame}
INJECTS = {"wifi": wifi_inject, "802154": zigbee_inject, "ble": ble_inject, "its": its_inject}


def log(text):
    print("[fake] " + text, flush=True)


NONCE_RE = re.compile(r"[0-9A-Za-z]{1,16}")


class FakeBoard:
    def __init__(self, path, mode, garble_every=0, inject_every=0, restart_every=0,
                 vanish=False, old_firmware=False, lacks=None, silent=False, lacks_ngv=False,
                 firmware_clock=False, remote_id=False):
        self.lacks_ngv = lacks_ngv
        # The firmware's clock: its own (monotonic, from 0 at boot) plus what the last START with a time made of
        # it; without firmware_clock, the wall clock
        self.firmware_clock = firmware_clock
        self.remote_id = remote_id
        self.boot_us = time.monotonic_ns() // 1000
        self.clock_offset_us = 0
        # The NGV detector of this stream, its counters, buckets, cycle and stats timer (ngv_*)
        self.ngv = NGV_OFF
        self.ngv_counts = dict.fromkeys(NGV_COUNTERS, 0)
        self.ngv_last = None
        self.ngv_good = self.ngv_ticks = self.ngv_cycle = 0
        self.ngv_buckets = None
        self.ngv_stats_at = 0.0
        self.path = path
        self.mode = mode
        self.channels = [START_CHANNEL[mode]]
        self.dwell_ms = DEFAULT_DWELL_MS
        self.master = None
        self.seq = 0
        self.sent = 0
        self.streaming = False
        self.garble_every = garble_every
        self.inject_every = inject_every
        self.restart_every = restart_every
        self.restarts = 0
        self.vanish = vanish
        self.old_firmware = old_firmware
        self.lacks = lacks
        self.silent = silent
        self.reboot_to = None      # the mode being rebooted into, while the port stays open
        self.reboot_done = 0.0
        self.line = b""

    def boot(self):
        self.master, slave = os.openpty()
        # Never block on a port nobody reads: the board drops the record instead
        os.set_blocking(self.master, False)
        tty.setraw(slave)
        name = os.ttyname(slave)
        os.close(slave)  # the helper opens it by name; the master keeps it alive
        tmp = self.path + ".tmp"
        if os.path.lexists(tmp):
            os.unlink(tmp)
        os.symlink(name, tmp)
        os.replace(tmp, self.path)
        self.channels = [START_CHANNEL[self.mode]]
        self.boot_us, self.clock_offset_us, self.ngv = time.monotonic_ns() // 1000, 0, NGV_OFF
        log("booted in %s mode on %s -> %s" % (self.mode, self.path, name))
        if self.silent:
            log("silent: says nothing, and ignores what it is sent")
            return
        # what the firmware prints at boot: a plain marker and a header, then capture
        self.send(b"ESP-ROM:esp32c5-fake\r\n\n<<START>>\n" + self.global_header())
        self.streaming = True

    def global_header(self):
        return global_header(self.mode)

    def send(self, data):
        try:
            os.write(self.master, data)
        except OSError:
            pass  # nobody has the port open; the bytes are lost, as on the real board

    def reboot(self, mode):
        self.line = b""
        if self.vanish:
            log("MODE %s: rebooting, the port goes away" % mode)
            os.close(self.master)
            self.master = None
            self.mode = mode
            time.sleep(2)
            self.boot()
            return
        # The port stays; the board hears nothing until it is up again
        log("MODE %s: rebooting" % mode)
        self.streaming = False
        self.reboot_to = mode
        self.reboot_done = time.monotonic() + REBOOT_S

    def rebooted(self):
        self.mode = self.reboot_to
        self.reboot_to = None
        self.channels = [START_CHANNEL[self.mode]]
        self.dwell_ms = DEFAULT_DWELL_MS
        self.line = b""
        # a reboot starts the board's clock from 0 again, and the detector is off (it is never stored)
        self.boot_us, self.clock_offset_us, self.ngv = time.monotonic_ns() // 1000, 0, NGV_OFF
        log("rebooted in %s mode, the port stayed open" % self.mode)
        self.send(b"\n<<START>>\n" + self.global_header())
        self.streaming = True

    def now_us(self):
        """The time a record is stamped with: the wall clock, or the firmware's (--firmware-clock)"""
        if self.firmware_clock:
            return time.monotonic_ns() // 1000 - self.boot_us + self.clock_offset_us
        return time.time_ns() // 1000

    def command(self, line, read_at_us=None):
        """A command line; read_at_us is the board's clock (monotonic us) when its line end was read"""
        if read_at_us is None:
            read_at_us = time.monotonic_ns() // 1000
        parts = line.split()
        if not parts:
            return
        if self.reboot_to is not None:
            log("rebooting, lost: %s" % line)
            return
        if self.silent:
            log("silent, ignored: %s" % line)
            return
        cmd, args = parts[0].upper(), parts[1:]
        if cmd == "MODE" and args and args[0].upper() in MODES:
            mode = MODES[args[0].upper()][0]
            if mode == self.lacks:
                log("MODE %s: this firmware has no such radio, ignored" % args[0])
            elif mode != self.mode:
                self.reboot(mode)
        elif cmd in ("CHANNEL", "CHANNELS") and args:
            picked = parse_spec(args[0], self.mode)
            if picked:
                self.channels = picked
                log("CHANNELS %s: scanning %d channel(s)" % (args[0], len(picked)))
            else:
                log("cannot use channel list '%s'" % args[0])
        elif cmd == "DWELL" and args and args[0].isdigit() and 20 <= int(args[0]) <= 60000:
            self.dwell_ms = int(args[0])
        elif cmd == "START":
            nonce = args[1].encode() if len(args) > 1 else b""
            # The firmware's time: START's, as of when its line was read (L1), kept across a START without one
            if args and args[0].isdigit() and 0 < int(args[0]) <= 2 ** 63 - 1:
                self.clock_offset_us = int(args[0]) - (read_at_us - self.boot_us)
            # NGV=, only as the third word, after a time and a valid nonce, in any case: the detector of this
            # stream, ITS-G5 only. The answer follows the nonce; NO for another radio or another value.
            answer = None
            want = NGV_OFF
            if (not self.lacks_ngv and len(args) > 2 and NONCE_RE.fullmatch(args[1])
                    and args[2].upper().startswith("NGV=")):
                value = args[2][4:].upper()
                if value not in (NGV_OFF, NGV_CAND, NGV_ALL):
                    log("NGV needs OFF, CAND or ALL")
                    answer = "NO"
                elif self.mode != "its":
                    log("NGV needs the ITS-G5 radio")
                    answer = "NO"
                else:
                    want = answer = value
            self.ngv_restart(want)
            # the firmware's answer, leading line end and all
            self.send(b"\n<<START>>" + (b" " + nonce if nonce else b"")
                      + (b" NGV=" + answer.encode() if answer and nonce else b"") + b"\n" + self.global_header())
            self.streaming = True
            # --garble, --inject and --restart-every count from here: a START is the one sign that
            # a helper has the port open and is reading this stream
            self.sent = 0
            log("START answered%s" % (", NGV %s" % answer if answer else ""))
            if self.ngv != NGV_OFF:
                self.ngv_send_stats()

    # --- the NGV detector ---

    def ngv_restart(self, mode):
        """A new stream: the detector's mode, counters and buckets afresh (restart_stream in the firmware)"""
        self.ngv = mode
        self.ngv_counts = dict.fromkeys(NGV_COUNTERS, 0)
        self.ngv_last = None
        self.ngv_good = self.ngv_ticks = self.ngv_cycle = 0
        now = time.monotonic()
        self.ngv_buckets = (TokenBucket(NGV_RECORDS_PER_S, NGV_RECORDS_BURST, now),
                            TokenBucket(NGV_BYTES_PER_S, NGV_BYTES_BURST, now))
        self.ngv_stats_at = now

    def ngv_send_stats(self):
        self.ngv_stats_at = time.monotonic()
        rec = ngv_stats_record(self.ngv, self.ngv_counts, 5000 + 5 * self.current_channel(),
                               (time.monotonic_ns() // 1000 - self.boot_us) // 1000, self.ngv_last)
        now = self.now_us()
        self.send(struct.pack("<IIII", now // 1000000, now % 1000000, len(rec), len(rec)) + rec)

    def ngv_hear(self, heard, ch):
        """A callback the normal path drops: counted, and forwarded when the mode says so and both buckets allow"""
        c = self.ngv_counts
        c["seen"] += 1
        c["errored"] += heard.errored
        c["misc"] += heard.misc
        c["candidates"] += heard.candidate
        self.ngv_last = heard
        if not (self.ngv == NGV_ALL or (self.ngv == NGV_CAND and heard.candidate)):
            return
        data, orig = ngv_record(heard, self.ngv, c["seen"], 5000 + 5 * ch)
        now = time.monotonic()
        records, nbytes = self.ngv_buckets
        records.refill(now)
        nbytes.refill(now)
        size = 16 + len(data)
        if records.tokens < 1 or nbytes.tokens < size:
            c["rate_limited"] += 1
            return
        records.tokens -= 1
        nbytes.tokens -= size
        t = self.now_us()
        self.send(struct.pack("<IIII", t // 1000000, t % 1000000, len(data), orig) + data)
        c["forwarded"] += 1
        c["truncated"] += len(data) - NGV_RT_LEN < (0 if heard.misc else heard.sig_len)

    def ngv_tick(self, ch, good):
        """After each record tick in ITS-G5 mode: on 180 every 10th good frame brings a cycle of what the board
        hears with errors, on 182 every 10th tick; and the stats every 5 s"""
        if self.ngv == NGV_OFF:
            return
        self.ngv_ticks += 1
        self.ngv_good += good
        if (ch == 180 and good and self.ngv_good % 10 == 0) or (ch == 182 and self.ngv_ticks % 10 == 0):
            for heard in ngv_heard(ch, self.ngv_cycle):
                self.ngv_hear(heard, ch)
            self.ngv_cycle += 1
        if time.monotonic() - self.ngv_stats_at >= NGV_STATS_PERIOD_S:
            self.ngv_send_stats()

    def current_channel(self):
        return self.channels[int(time.monotonic() * 1000 / self.dwell_ms) % len(self.channels)]

    def record(self):
        ch = self.current_channel()
        frame = FRAMES[self.mode](ch, self.seq)
        if self.remote_id and self.seq % 2 and ((self.mode == "wifi" and ch == 6) or self.mode == "ble"):
            frame = (rid_wifi_frame if self.mode == "wifi" else rid_ble_frame)(ch, self.seq)
        self.seq += 1
        if frame is None:
            if self.mode == "its":
                self.ngv_tick(ch, False)
            return  # nothing on this channel
        self.send_record(ch, frame)
        if self.mode == "its":
            self.ngv_tick(ch, True)

    def send_record(self, ch, frame):
        self.sent += 1
        # count records actually sent: with Kismet hopping most turns send nothing
        if self.inject_every and self.sent % self.inject_every == 0:
            frame = INJECTS[self.mode](ch, self.seq)
            log("injected a frame holding the restart signature")
        elif self.mode == "ble" and self.old_firmware:
            frame = ble_frame(ch, self.seq, old_firmware=True)
        now = self.now_us()
        incl = len(frame)
        if self.garble_every and self.sent % self.garble_every == 0:
            incl = 0xFFFF  # a record header no stream can contain: the helper has to resync
        record = struct.pack("<IIII", now // 1000000, now % 1000000, incl, len(frame)) + frame
        if self.restart_every and self.sent % self.restart_every == 0:
            self.restarts += 1
            self.ngv = NGV_OFF  # as after a reset: the detector is never stored
            if self.restarts % 2:
                log("stream restarted in place (#%d), after a record" % self.restarts)
                self.send(record + b"\n<<START>>\n" + self.global_header())
            else:
                log("stream restarted in place (#%d), after a record cut short" % self.restarts)
                self.send(record[:len(record) // 2] + b"\n<<START>>\n" + self.global_header())
            return
        self.send(record)

    def run(self):
        self.boot()
        while True:
            ready, _, _ = select.select([self.master], [], [], RECORD_INTERVAL)
            if ready:
                try:
                    data = os.read(self.master, 4096)
                except OSError:
                    # EIO: no one has the port open. select() keeps saying so at once, so wait
                    # here rather than spin.
                    data = b""
                    time.sleep(RECORD_INTERVAL)
                # the board's clock when the line was read, as the firmware's command task takes it
                read_at_us = time.monotonic_ns() // 1000
                for b in data:
                    if b == 0x0A:
                        self.command(self.line.decode("ascii", "replace").strip(), read_at_us)
                        self.line = b""
                    else:
                        self.line += bytes([b])
                if self.master is None:
                    continue
            if self.reboot_to is not None and time.monotonic() >= self.reboot_done:
                self.rebooted()
            if self.streaming:
                self.record()


def main():
    import argparse
    ap = argparse.ArgumentParser(
        description="A stand-in for an ESP32-C5 sniffer board, on a pseudo-terminal (POSIX only): it "
                    "speaks the firmware's line protocol and streams made-up Wi-Fi, 802.15.4, BTLE or "
                    "ITS-G5 traffic, for trying Kismet and the helpers without hardware. Run it as the user "
                    "that Kismet or the helper runs as (with sudo for a Kismet started with sudo): "
                    "the port belongs to whoever starts this, and kismet_cap_esp32c5 does not "
                    "override file permissions, even when root starts it.",
        epilog="Example: python3 tools/fake_board.py /tmp/esp32c5-fake, then "
               "kismet -c esp32c5:device=/tmp/esp32c5-fake,mode=wifi. N counts from the last START "
               "answered. Stop it with Ctrl+C.")
    ap.add_argument("path", help="where to put the port, a link to the new /dev/pts/N (whatever is "
                                 "there is replaced), e.g. /tmp/esp32c5-fake")
    ap.add_argument("mode", nargs="?", default="WIFI",
                    help="radio to boot with: WIFI (the default), 802154 (or ZIGBEE, THREAD), BLE "
                         "(or BT, BLUETOOTH) or ITS (or V2X, ITSG5, 80211P), in any case; any other "
                         "word boots Wi-Fi")
    ap.add_argument("--garble", type=int, default=0, metavar="N",
                    help="damage every Nth record, to test resynchronisation")
    ap.add_argument("--inject", type=int, default=0, metavar="N",
                    help="make every Nth record a frame whose payload holds the restart signature")
    ap.add_argument("--restart-every", type=int, default=0, metavar="N",
                    help="restart the stream in place every Nth record, as after a reset")
    ap.add_argument("--vanish", action="store_true",
                    help="on a change of radio (MODE), close the port and come back on a new "
                         "pseudo-terminal behind the same path two seconds later")
    ap.add_argument("--old-firmware", action="store_true",
                    help="send BTLE records without CRC flags and with a zeroed CRC, as older "
                         "firmware (esp32c5-wireshark-sniffer 1.2.0) does")
    ap.add_argument("--lacks", metavar="RADIO", type=str.upper, action="append", default=[],
                    choices=["BLE", "BT", "BLUETOOTH", "802154", "ZIGBEE", "THREAD",
                             "ITS", "V2X", "ITSG5", "80211P", "NGV"],
                    help="act as firmware without this radio, BLE, 802154 or ITS (or its other "
                         "names), as the sibling's 1.0.0 and 1.1.0 are for the first two, and "
                         "firmware from before ITS-G5 mode or an ESP32-S3's (no 5 GHz radio) for "
                         "ITS: MODE for it is ignored, so the board goes on answering START in its "
                         "own radio's link type. NGV: firmware from before the 802.11bd detector, "
                         "which ignores START's NGV= and answers a plain marker. May be given twice")
    ap.add_argument("--firmware-clock", action="store_true",
                    help="stamp records as the firmware does, by its own clock from boot plus what "
                         "the last START with a time made of it (taken when the line was read), "
                         "instead of by the wall clock")
    ap.add_argument("--remote-id", action="store_true",
                    help="also be a drone sending Open Drone ID: every other record on Wi-Fi channel "
                         "6 is its beacon, and every other in BTLE its advertisement (fixed test "
                         "bytes at 0.5, 0.5)")
    ap.add_argument("--silent", action="store_true",
                    help="say nothing at all and ignore every command, as a board with other "
                         "firmware or in download mode does")
    args = ap.parse_args()
    mode = MODES.get(args.mode.upper(), ("wifi",))[0]
    radios = [MODES[r][0] for r in args.lacks if r != "NGV"]
    if len(set(radios)) > 1:
        ap.error("the board can lack one radio")
    lacks = radios[0] if radios else None
    if lacks == mode:
        ap.error("the board cannot boot in the radio it lacks")
    try:
        FakeBoard(args.path, mode, args.garble, args.inject, args.restart_every, args.vanish,
                  args.old_firmware, lacks, args.silent, lacks_ngv="NGV" in args.lacks,
                  firmware_clock=args.firmware_clock, remote_id=args.remote_id).run()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
