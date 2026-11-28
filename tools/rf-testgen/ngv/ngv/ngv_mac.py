# SPDX-License-Identifier: MIT
"""
NGV MAC side of the test vectors: MPDUs and the A-MPDU that an NGV PPDU carries.

- An NGV PPDU always carries an A-MPDU (9.7.3: a PPDU whose FORMAT is NGV holds its MPDUs as A-MPDU
  subframes).
- What the A-MPDU may contain (9.7.3): one RA, one TA, one Duration/ID value for all MPDUs.  A
  group-addressed A-MPDU of an NGV STA solicits no response, so it is in the "Data Enabled No
  Immediate Response" context (Table 9-660) whose permitted contents (Table 9-662) are QoS Data frames
  with a TID that has no block ack agreement, Ack Policy No Ack and A-MSDU Present = 0.  The TIDs must
  belong to the AC that obtained the TXOP (10.23.2.8: frames of other ACs shall not be transmitted in
  it; Table 10-1 maps UP to AC).  So every MPDU here is a QoS Data frame (Table 9-10 QoS Control: TID
  B0-B3, B4 0, Ack Policy B5-B6 = No Ack (Table 9-13: B5 = 1, B6 = 0), A-MSDU Present B7 = 0, B8-B15 0).
- A-MPDU subframe = MPDU delimiter (4 octets) + MPDU + 0-3 padding octets (9.7.1, Figure 9-1328); the
  final subframe is not padded in an NGV PPDU (9.7.1).
- MPDU delimiter (Figure 9-1329, Table 9-659): B0 EOF/Tag, B1 reserved, B2-B15 MPDU Length (Figure
  9-1330: B2-B3 Length High, B4-B15 Length Low; L = L_low + 4096 L_high), B16-B23 CRC-8 of B0-B15
  (9.7.2, Figure 9-1332, c7 at B16), B24-B31 the signature 0x4E.
- Minimum MPDU start spacing: 31.2.3 (at least 2 us between neighbouring MPDUs of an NGV STA's
  A-MPDU), applied with Equation (10-12) (N >= t_MMSS x r / 8 octets between
  MPDU starts, padding with zero-length delimiters, 10.12.3).
- Maximum NGV MPDU length: Table 31-1, enforced by build_ampdu (given BW/NGV-MCS) and by NgvPpdu.
- Frame body: an MPDU in an NGV PPDU carries EPD (EtherType 0x8947 directly after the MAC header,
  ETSI EN 303 797 V2.1.1 cl. 4.5; also IEEE 802.11-2024 E.2.3/E.2.4), a NON_NGV_10 MPDU carries
  LLC/SNAP (EN 303 797 cl. 4.5).
- A NON_NGV_10 group-addressed frame from an NGV STA has Duration/ID = 2 (31.2.1).

Original code (MIT).
"""

import struct
from math import ceil

import numpy as np

from .common import bits_to_bytes, bytes_to_bits, crc8_ht, fcs, fcs_ok, int_to_bits

ETHERTYPE_GN = 0x8947
LLC_SNAP = bytes.fromhex("aaaa03000000")
BROADCAST = b"\xff" * 6
SIGNATURE = 0x4E

# Table 31-1: maximum NGV MPDU length (octets), [NGV-MCS] -> (1SS 10, 2SS 10, 1SS 20, 2SS 20)
MAX_MPDU = {m: (7991, 7991, 7991, 7991) for m in range(1, 9)}
MAX_MPDU[0] = (4524, 7991, 7991, 7991)
MAX_MPDU[9] = (None, None, 7991, 7991)
MAX_MPDU[15] = (2192, 4524, 4386, 7991)


def max_mpdu_length(mcs, bw, nss=1):
    return MAX_MPDU[mcs][(0 if bw == 10 else 2) + (nss - 1)]


def check_mpdu_lengths(lengths, mcs, bw, nss=1):
    """31.2.3: an NGV STA may send no MPDU longer than the maximum NGV MPDU length of Table 31-1."""
    lim = max_mpdu_length(mcs, bw, nss)
    if lim is None:
        raise ValueError("NGV-MCS %d is not valid at %d MHz with %d SS (Table 31-1 N/A)" % (mcs, bw, nss))
    for n in lengths:
        if n > lim:
            raise ValueError("MPDU of %d octets exceeds the maximum NGV MPDU length %d for NGV-MCS %d, "
                             "%d MHz, %d SS (31.2.3, Table 31-1)" % (n, lim, mcs, bw, nss))


# ----------------------------------------------------------------------------------------------------
# QoS: user priority / access category (Table 10-1) and the QoS Control field (Table 9-10)
# ----------------------------------------------------------------------------------------------------

UP_TO_AC = {1: "AC_BK", 2: "AC_BK", 0: "AC_BE", 3: "AC_BE", 4: "AC_VI", 5: "AC_VI", 6: "AC_VO",
            7: "AC_VO"}                                        # Table 10-1
# GeoNetworking traffic class ID (TC field B0-B5 of the GN Common Header) -> ITS-G5 access category:
# the usual ETSI mapping TC 0 = AC_VO, 1 = AC_VI, 2 = AC_BE, 3 = AC_BK (ETSI TS 102 636-4-2; not
# re-checked against that document here).  The UP used per AC is a choice; AC_BE -> UP 3 as in the
# repository's captured signed CAM (QoS Control 0x0023: TID 3, No Ack).
GN_TC_TO_AC = {0: "AC_VO", 1: "AC_VI", 2: "AC_BE", 3: "AC_BK"}
AC_TO_UP = {"AC_VO": 6, "AC_VI": 5, "AC_BE": 3, "AC_BK": 1}
ACK_POLICY_NO_ACK = 1                                          # Table 9-13: B5 = 1, B6 = 0
QOS_NO_ACK = ACK_POLICY_NO_ACK << 5


def qos_control(tid):
    """Table 9-10 QoS Control of a QoS Data frame from a non-AP STA: TID (B0-B3), B4 = 0, Ack Policy
    Indicator No Ack (B5-B6), A-MSDU Present 0 (B7), TXOP Duration Requested 0 (B8-B15)."""
    if not 0 <= tid <= 7:
        raise ValueError("TID 0..7 (a UP, Table 10-1)")
    return struct.pack("<H", tid | QOS_NO_ACK)


def frame_info(frame):
    """Fields of an 802.11 Data frame (with or without FCS) that the A-MPDU rules look at."""
    fc0, fc1 = frame[0], frame[1]
    info = {"type": (fc0 >> 2) & 3, "subtype": fc0 >> 4, "to_from_ds": fc1 & 3,
            "duration": struct.unpack_from("<H", frame, 2)[0], "ra": bytes(frame[4:10]),
            "ta": bytes(frame[10:16]), "qos": None}
    if info["type"] == 2 and info["subtype"] & 0x8:
        off = 30 if info["to_from_ds"] == 3 else 24
        q = struct.unpack_from("<H", frame, off)[0]
        info["qos"] = {"tid": q & 0x0F, "ack_policy": (q >> 5) & 3, "amsdu_present": (q >> 7) & 1}
    return info


def gn_traffic_class(frame):
    """The GeoNetworking traffic class ID of an 802.11 data frame carrying GN (LLC/SNAP or EPD) with
    an unsecured GN packet (Basic Header NH = 1, Common Header byte 2 = TC), else None."""
    h = header_length(frame)
    if frame[h:h + 8] == LLC_SNAP + struct.pack(">H", ETHERTYPE_GN):
        g = h + 8
    elif frame[h:h + 2] == struct.pack(">H", ETHERTYPE_GN):
        g = h + 2
    else:
        return None
    if len(frame) < g + 8 or (frame[g] & 0x0F) != 1:          # NH 1 = Common Header; 2 = secured
        return None
    return frame[g + 4 + 2] & 0x3F


def user_priority(frame):
    """The UP (= TID) a frame is sent with: its own QoS TID if it is a QoS Data frame, else the UP of the
    AC its GN traffic class selects."""
    fi = frame_info(frame)
    if fi["qos"] is not None:
        return fi["qos"]["tid"]
    tc = gn_traffic_class(frame)
    if tc is None or tc not in GN_TC_TO_AC:
        raise ValueError("no QoS TID and no unsecured GN traffic class to derive a UP from")
    return AC_TO_UP[GN_TC_TO_AC[tc]]


# ----------------------------------------------------------------------------------------------------
# MPDU
# ----------------------------------------------------------------------------------------------------


def mac_header(ta, ra=BROADCAST, bssid=BROADCAST, duration=0, seq=0, qos_tid=None):
    """A Data (or QoS Data, No Ack) frame header for OCB (To DS = From DS = 0, Address 3 the wildcard
    BSSID)."""
    subtype = 8 if qos_tid is not None else 0
    fc = struct.pack("<BB", (subtype << 4) | (2 << 2), 0)
    h = fc + struct.pack("<H", duration) + bytes(ra) + bytes(ta) + bytes(bssid) + \
        struct.pack("<H", (seq & 0xFFF) << 4)
    if qos_tid is not None:
        h += qos_control(qos_tid)
    return h


def header_length(frame):
    fc0 = frame[0]
    ftype = (fc0 >> 2) & 3
    subtype = fc0 >> 4
    if ftype != 2:
        raise ValueError("not a Data frame")
    n = 24
    if frame[1] & 0x03 == 0x03:
        n += 6
    if subtype & 0x8:
        n += 2
    if frame[1] & 0x80 and subtype & 0x8:
        n += 4                                 # +HTC
    return n


def mpdu(header, body, with_fcs=True):
    m = bytes(header) + bytes(body)
    return m + fcs(m) if with_fcs else m


def body_epd(payload, ethertype=ETHERTYPE_GN):
    """EtherType Protocol Discrimination: the EtherType right after the MAC header."""
    return struct.pack(">H", ethertype) + bytes(payload)


def body_llc_snap(payload, ethertype=ETHERTYPE_GN):
    return LLC_SNAP + struct.pack(">H", ethertype) + bytes(payload)


def set_duration(frame, duration):
    f = bytearray(frame)
    struct.pack_into("<H", f, 2, duration)
    return bytes(f)


def split_llc_frame(frame):
    """An 802.11 data frame without FCS that carries LLC/SNAP -> (header, ethertype, payload)."""
    h = header_length(frame)
    if frame[h:h + 6] != LLC_SNAP:
        raise ValueError("no LLC/SNAP header")
    et = struct.unpack(">H", frame[h + 6:h + 8])[0]
    return bytes(frame[:h]), et, bytes(frame[h + 8:])


def llc_to_epd(frame):
    """The same MSDU as an NGV PPDU carries it: LLC/SNAP replaced by EPD."""
    h, et, payload = split_llc_frame(frame)
    return h + body_epd(payload, et)


# ----------------------------------------------------------------------------------------------------
# ITS payload vectors: the repository's own test frames (tools/fake_board.py: ITS_CAM, ITS_DENM with
# the speed patch at offset 68, ITS_CAM_SIGNED), 802.11 OCB data frames without FCS carrying
# LLC/SNAP + GeoNetworking.  Copied as data from the project this tool belongs to.
# ----------------------------------------------------------------------------------------------------

ITS_CAM = bytes.fromhex(
    "08000000ffffffffffff021a2b3c4d5effffffffffffc0abaaaa0300000089471100050120500280002f0100"
    "1400021a2b3c4d5e425b1988131fd40814bb4810856d0384333fa00007d1000002020012d687198840591897a"
    "11000a3420258190708318f9e00384122b68402c08a8333ffe1fffa010000")
_denm = bytearray.fromhex(
    "08000000ffffffffffff021a2b3c4d5effffffffffffd0abaaaa0300000089471100050a2040818000340a0000"
    "0000001400021a2b3c4d5e425b19ec131fd40814bb481080000384131fd40814bb481003e800000000000007d2"
    "000002010012d687c700096b43800094e84b633d853a12d8cf648c4bd0880051a1012c0c838418c7cf8000781412f0000000")
struct.pack_into(">H", _denm, 68, 0x856D)
ITS_DENM = bytes(_denm)
ITS_CAM_SIGNED = bytes.fromhex(
    "88000000fffffffffffffe384ce0b890ffffffffffff30122300aaaa030000008947120005010381004003805620"
    "500280003201001400fe384ce0b890bf6b33441f45284006640c7081ae03bd0000a00007d1000002024ce0b890357"
    "1005a9d4225ee35bbfc824a2446d835a354583be121008302968aaf33f081fe9a103fa01419804001240001c80bbac"
    "916ae8101018003008056dfd6d627a362dc108300000000001ddff7b58400a8010280012481040301000080012581"
    "050401901a258080820427bb27c998c1eca2b10e7107980244518b3c50a3a327b5b190d090f1451f3d808083c2f3ca"
    "ebc7fa35945c030a5ae01a417adf6dffd541ccd2d92bfeb63dc15689cbd6b8e32bd5e866d9faa2fe5595e2dbb9be3e9"
    "65a7094258b4a249dfb758a078082f44cc3c3b10cf77cd90c40fee73040ad0bb4f834558137a6968178e0530906f74f"
    "14434688296e22febb6f8e21ad517eb0819a39f2aad33751f3abdedd69feaf")
VECTORS = {"cam": ITS_CAM, "denm": ITS_DENM, "cam_signed": ITS_CAM_SIGNED}

# Offsets in the vectors (LLC/SNAP form): the GN source position vector's MID (the station's MAC) -
# CAM: SHB extended header at 44, GN_ADDR 44-51, MID 46-51; DENM: GBC extended header at 44 (SN 44-45,
# reserved 46-47, GN_ADDR 48-55, MID 50-55); the CAM ItsPduHeader stationID at 78.
CAM_GN_MID, DENM_GN_MID, DENM_GN_SN, CAM_STATION_ID = 46, 50, 44, 78
# The signed CAM's GN header (MID fe:38:4c:e0:b8:90) and its CAM stationID (0x4CE0B890) are inside the
# IEEE 1609.2 signed data, so they cannot be patched: that frame keeps its own transmitter address and
# is "station S" wherever it is used.
SIGNED_CAM_MAC = ITS_CAM_SIGNED[10:16]
SIGNED_CAM_STATION_ID = 0x4CE0B890
assert ITS_CAM_SIGNED[55:61] == SIGNED_CAM_MAC
assert ITS_CAM[CAM_GN_MID:CAM_GN_MID + 6] == ITS_CAM[10:16] == ITS_DENM[DENM_GN_MID:DENM_GN_MID + 6]


def its_station_cam(mac, station_id, seq=0):
    """The unsecured CAM sent by another (fictitious) vehicle: its MAC as transmitter and in the
    GeoNetworking source position vector, its station ID in the CAM's ItsPduHeader (offsets as the
    repository's fake board patches them), LLC/SNAP form, no FCS."""
    f = bytearray(ITS_CAM)
    f[10:16] = mac
    f[CAM_GN_MID:CAM_GN_MID + 6] = mac
    struct.pack_into(">I", f, CAM_STATION_ID, station_id)
    struct.pack_into("<H", f, 22, (seq & 0xFFF) << 4)
    return bytes(f)


def its_frame(kind, mac=None, station_id=None, seq=None):
    """One of the ITS vectors (LLC/SNAP form, no FCS) as sent by the station with this MAC.  The MAC goes
    into the 802.11 TA and into the GN source address (CAM, DENM), so both layers name one station; a
    DENM also gets GN sequence number = seq.  The signed CAM keeps its own MAC (its GN header is
    signed): asking for another MAC raises."""
    f = ITS_CAM if kind == "cam" else VECTORS[kind]
    if kind == "cam" and mac is not None:
        f = its_station_cam(mac, station_id, 0 if seq is None else seq)
    elif kind == "cam_signed":
        if mac is not None and bytes(mac) != SIGNED_CAM_MAC:
            raise ValueError("the signed CAM's GN source address (%s) is inside its signature: it is "
                             "only sent by that station" % SIGNED_CAM_MAC.hex(":"))
    elif kind == "denm":
        g = bytearray(f)
        if mac is not None:
            g[10:16] = mac
            g[DENM_GN_MID:DENM_GN_MID + 6] = mac
        if seq is not None:
            struct.pack_into(">H", g, DENM_GN_SN, seq & 0xFFFF)
        f = bytes(g)
    if seq is not None:
        g = bytearray(f)
        struct.pack_into("<H", g, 22, (seq & 0xFFF) << 4)
        f = bytes(g)
    return f


def to_qos_data(frame, tid=None):
    """A Data frame as a QoS Data frame (subtype 8) with QoS Control = TID, No Ack, A-MSDU Present 0
    (Table 9-10).  tid None: the frame's own TID if it already is QoS Data (its Ack Policy must then be
    No Ack and A-MSDU Present 0), else the UP its GN traffic class selects (user_priority)."""
    fi = frame_info(frame)
    if fi["type"] != 2:
        raise ValueError("not a Data frame")
    h = header_length(frame)
    if fi["qos"] is not None:
        q = fi["qos"]
        if q["ack_policy"] != ACK_POLICY_NO_ACK or q["amsdu_present"]:
            raise ValueError("QoS Data frame without No Ack / with A-MSDU Present (Table 9-662)")
        if tid is None or tid == q["tid"]:
            return bytes(frame)
        g = bytearray(frame)
        g[h - 2:h] = qos_control(tid)
        return bytes(g)
    if tid is None:
        tid = user_priority(frame)
    if fi["subtype"] != 0:
        raise ValueError("only plain Data frames are converted")
    g = bytearray(frame[:h])
    g[0] = (g[0] & 0x0F) | (8 << 4)                            # subtype 8: QoS Data
    return bytes(g) + qos_control(tid) + bytes(frame[h:])


def ngv_mpdu(llc_frame, tid=None):
    """MPDU (with FCS) for an NGV PPDU: QoS Data, No Ack, A-MSDU Present 0 (Table 9-662; see the module
    notes), EPD body, Duration/ID 0 (a group-addressed frame in an NGV PPDU; 31.2.1 asks for 2 only in
    non-NGV PPDUs)."""
    return mpdu(b"", llc_to_epd(to_qos_data(llc_frame, tid)))


def check_ngv_mpdus(mpdus):
    """The 9.7.3 / Table 9-662 / 10.23.2.8 rules for the MPDUs of one group-addressed NGV A-MPDU; raises
    ValueError naming every violation."""
    errs = []
    infos = [frame_info(m) for m in mpdus]
    for i, fi in enumerate(infos):
        if fi["type"] != 2 or fi["subtype"] != 8:
            errs.append("MPDU %d is not a QoS Data frame (Table 9-662)" % i)
        elif fi["qos"]["ack_policy"] != ACK_POLICY_NO_ACK:
            errs.append("MPDU %d: Ack Policy is not No Ack (Table 9-662)" % i)
        elif fi["qos"]["amsdu_present"]:
            errs.append("MPDU %d: A-MSDU Present = 1 (Table 9-662)" % i)
        elif fi["qos"]["tid"] > 7:
            errs.append("MPDU %d: TID %d is a TSID, not an EDCA UP (Table 10-1)" % (i, fi["qos"]["tid"]))
        if not fi["ra"][0] & 1:
            errs.append("MPDU %d: individually addressed (only the group-addressed, no-response "
                        "context of Table 9-662 is modelled)" % i)
    if infos:
        for key, rule in (("ra", "same RA (9.7.3)"), ("ta", "same TA (9.7.3)"),
                          ("duration", "same Duration/ID (9.7.3)")):
            if len({fi[key] for fi in infos}) > 1:
                errs.append("MPDUs do not all have the " + rule)
        acs = {UP_TO_AC[fi["qos"]["tid"]] for fi in infos if fi["qos"] is not None and fi["qos"]["tid"] < 8}
        if len(acs) > 1:
            errs.append("TIDs of more than one AC %s (10.23.2.8)" % sorted(acs))
    if errs:
        raise ValueError("; ".join(errs))


def non_ngv_10_mpdu(llc_frame, from_ngv_sta=True):
    """MPDU (with FCS) for a NON_NGV_10 PPDU: LLC/SNAP body; Duration/ID = 2 on the group-addressed
    frames an NGV STA sends as non-NGV PPDUs (31.2.1), 0 for a plain 802.11p station."""
    return mpdu(b"", set_duration(llc_frame, 2 if from_ngv_sta else 0))


# ----------------------------------------------------------------------------------------------------
# A-MPDU
# ----------------------------------------------------------------------------------------------------


def delimiter(length, eof=0):
    if not 0 <= length < (1 << 14):
        raise ValueError("MPDU length must fit 14 bits")
    b = [eof & 1, 0] + list(int_to_bits(length >> 12, 2)) + list(int_to_bits(length & 0xFFF, 12))
    b += crc8_ht(b)
    b += list(int_to_bits(SIGNATURE, 8))
    return bits_to_bytes(b)


def parse_delimiter(d4):
    """-> (valid, eof, length)."""
    if len(d4) < 4:
        return False, 0, 0
    bits = list(bytes_to_bits(d4[:4]))
    ok = bits[16:24] == crc8_ht(bits[0:16]) and d4[3] == SIGNATURE
    length = (d4[0] >> 4) | (d4[1] << 4) | ((d4[0] & 0x0C) << 10)
    return ok, d4[0] & 1, length


def start_spacing_octets(rate_mbps, t_mmss_us=2.0):
    """Equation (10-12): N >= t_MMSS x r / 8 octets between the starts of consecutive MPDUs."""
    return ceil(t_mmss_us * rate_mbps / 8.0 - 1e-12)


def build_ampdu(mpdus, rate_mbps=None, t_mmss_us=2.0, bw=None, mcs=None, nss=1, check=True):
    """The A-MPDU pre-EOF padding (its length is the TXVECTOR APEP_LENGTH): one subframe per MPDU
    (MPDUs with their FCS), nonfinal subframes padded to 4 octets, zero-length delimiters inserted for
    the 2 us minimum MPDU start spacing of 31.2.3 when rate_mbps is given.  check: the MPDUs must
    follow check_ngv_mpdus (9.7.3, Table 9-662, 10.23.2.8); with bw and mcs, each MPDU must also fit
    Table 31-1."""
    if check:
        check_ngv_mpdus(mpdus)
    if bw is not None and mcs is not None:
        check_mpdu_lengths([len(m) for m in mpdus], mcs, bw, nss)
    out = bytearray()
    nmin = start_spacing_octets(rate_mbps, t_mmss_us) if rate_mbps else 0
    for i, m in enumerate(mpdus):
        start = len(out) + 4
        out += delimiter(len(m)) + bytes(m)
        if i + 1 < len(mpdus):
            out += bytes((-len(out)) % 4)
            while (len(out) + 4) - start < nmin:
                out += delimiter(0)
    return bytes(out)


def ampdu_mpdu_lengths(ampdu):
    """Walk an A-MPDU pre-EOF padding subframe by subframe from octet 0 (delimiter, MPDU, padding to 4
    octets except after the last; zero-length delimiters allowed) -> the MPDU lengths.  Raises
    ValueError when the octets are not such an A-MPDU."""
    out = []
    off, n = 0, len(ampdu)
    while off < n:
        ok, eof, length = parse_delimiter(ampdu[off:off + 4])
        if not ok or eof:
            raise ValueError("no valid MPDU delimiter at octet %d of the A-MPDU" % off)
        off += 4
        if length:
            if off + length > n:
                raise ValueError("MPDU at octet %d runs past the A-MPDU" % off)
            out.append(length)
            off += length
            if off < n:
                off += (-off) % 4
    if off != n or not out:
        raise ValueError("not an A-MPDU with at least one MPDU")
    return out


def fill_psdu(ampdu, psdu_length):
    """Fill the PSDU to PSDU_LENGTH (32.3.9.1: the PSDU handed over by the MAC fills the octets the Data
    field has room for).  For NGV the standard defines no EOF Padding field (9.7.1) although
    Table 32-1 calls APEP_LENGTH the "A-MPDU pre-EOF padding" length; this follows the VHT/HE layout of
    10.12.6 / Figure 9-1327: the last MPDU subframe padded to 4 octets, EOF padding subframes
    (delimiters with MPDU Length 0 and EOF 1), then 0-3 zero octets.  See README, open points."""
    out = bytearray(ampdu)
    if len(out) > psdu_length:
        raise ValueError("A-MPDU longer than PSDU_LENGTH")
    if len(out) == psdu_length:
        return bytes(out)
    pad = (-len(out)) % 4
    if len(out) + pad <= psdu_length:
        out += bytes(pad)
    while len(out) + 4 <= psdu_length:
        out += delimiter(0, eof=1)
    out += bytes(psdu_length - len(out))
    return bytes(out)


def deaggregate(psdu):
    """A-MPDU de-aggregation (the delimiter scan of Annex O.2 in outline): walk 4-octet boundaries,
    take a delimiter when its CRC and signature check, skip 4 octets otherwise.
    -> list of dict(offset, mpdu, fcs_ok, eof) for the subframes with an MPDU."""
    out = []
    off = 0
    n = len(psdu)
    while off + 4 <= n:
        ok, eof, length = parse_delimiter(psdu[off:off + 4])
        if not ok:
            off += 4
            continue
        if length == 0:
            off += 4
            continue
        if off + 4 + length > n:
            off += 4
            continue
        m = bytes(psdu[off + 4:off + 4 + length])
        out.append({"offset": off, "mpdu": m, "fcs_ok": fcs_ok(m), "eof": eof})
        off += 4 + length
        off += (-off) % 4
    return out
