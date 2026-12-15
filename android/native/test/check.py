#!/usr/bin/env python3
# Checks for run-native-tests.sh, on the outputs of the PC builds of the app's native parts.
#
#   check.py uat-json FILE COUNT     the UAT decoder's "uat978" records: COUNT of them, each JSON
#                                    with the contract's fields only, in their types, values and
#                                    ranges, and by its rules (which fields go with which payload
#                                    type, qualifier, air/ground state and MOPS version)
#   check.py uat-craft OUT           frames made for the fields dump978's uat_decode.c reads
#                                    wrongly or by DO-282A alone (the mode-status flags of MOPS
#                                    version 2, a ground target's size and speed, ADS-R's site ID,
#                                    a squawk that is not one), as dump978 prints frames: frame
#                                    bytes for the frame decoder (uat_test -t), not a signal
#   check.py uat-crafted FILE        the app's records of those frames: each as DO-282B gives it
#   check.py sonde REF KR [TYPE [F]] [--superset]
#                                    kr-sonde's frames (KR) against the decoder's own (REF): the
#                                    same (serial, frame) pairs (dfm09mod's placeholder serial
#                                    matching the same frame's serial), and of each serial at least
#                                    as many frames as the decoder alone gave (a sonde without a
#                                    fix repeats one frame number: the pairs alone would pass with
#                                    one frame of it); TYPE, the type kr-sonde must name; F, only
#                                    kr-sonde's channel within 20 kHz of F Hz; --superset, more
#                                    frames than the decoder alone allowed
#   check.py scan KR CHECKS...       kr-sonde's events: tune=N (at least N retunes), firsttune=T
#                                    (the first retune at T s or before), peak=F (a
#                                    peak at F Hz), nopeak=F, detect=F (a detection there),
#                                    type=T (a detection naming T, with no decoder for it),
#                                    frames=N (exactly N frames), detects=N (exactly N detections),
#                                    lost=TEXT (a channel lost for a reason holding TEXT),
#                                    error=TEXT (an error whose message holds TEXT), end=1 (its
#                                    last line, at the end of its input), unreadable=N (exactly N
#                                    lines that are not JSON), framespan=S (its frames'
#                                    times, the samples it had read by each, at least S s apart:
#                                    a decoder that prints fast does not stop its input)
#   check.py cutwav IN OUT SECONDS   the first SECONDS of a WAV file
#   check.py aero-json KR MIN [ACARS_MIN]
#                                    kr-aero's lines: each one JSON object of its kinds (start,
#                                    offset, msg, stats; never error), a message with kr-aero's
#                                    fields only, in their types and ranges (an AES ID of 6 hex
#                                    digits, never 000000; a channel in the L band; a registration,
#                                    label, block ID and mode of the characters they may hold), and
#                                    no text: nothing longer than a registration in any string. At
#                                    least MIN messages, ACARS_MIN of them ACARS
#   check.py aero-same A B FRACTION  B's messages (AES ID, kind, registration, label, block ID) are
#                                    A's, at least FRACTION of A's count and none that A lacks
#   check.py aero-offset KR HZ       kr-aero found the dongle's error, and every error it gave is
#                                    within HZ of 0 (a recording made without one): not a channel
#                                    spacing (some 5 kHz) away
#   check.py aero-manifest MANIFEST KR
#                                    (local only) kr-aero's messages against the manifest of a
#                                    synthetic recording: every message sent, decoded, and none
#                                    that was not sent
#
# SPDX-License-Identifier: GPL-2.0-or-later
import collections
import json
import sys
import wave

UAT_FIELDS = {
    "address": str, "address_qualifier": int, "address_type": str, "icao": bool, "relay": str,
    "payload_type": int, "freq_khz": int, "rs_errors": int, "lat": float, "lon": float, "nic": int,
    "alt_baro_ft": int, "alt_geo_ft": int, "airground": str, "ns_vel_kt": int, "ew_vel_kt": int,
    "gs_kt": int, "track_deg": int, "heading_deg": int, "heading_ref": str, "vert_rate_fpm": int,
    "vert_rate_src": str, "length_m": float, "width_m": float, "position_offset": bool,
    "tisb_site_id": int, "utc_coupled": bool, "emitter_category": int, "emitter_category_code": str,
    "callsign": str, "squawk": str,
    "emergency": int, "uat_version": int, "sil": int, "transmit_mso": int, "nac_p": int, "nac_v": int,
    "nic_baro": int, "cdti": bool, "uat_in": bool, "es_in": bool, "acas": bool, "acas_ra_active": bool,
    "ident": bool, "atc_services": bool, "ms_heading_ref": str, "alt_secondary_baro_ft": int,
    "alt_secondary_geo_ft": int,
}
UAT_REQUIRED = {"address", "address_qualifier", "address_type", "icao", "relay", "payload_type", "freq_khz", "rs_errors"}
UAT_QUALIFIERS = ["adsb_icao", "adsb_other", "tisb_icao", "tisb_trackfile", "vehicle", "fixed_beacon", "adsr_other", "reserved"]
UAT_RELAYS = ["none", "none", "tisb_or_adsr", "tisb", "none", "none", "adsr", "none"]
UAT_ENUMS = {
    "airground": {"airborne_subsonic", "airborne_supersonic", "ground", "reserved"},
    "heading_ref": {"magnetic", "true"}, "vert_rate_src": {"baro", "geo"}, "ms_heading_ref": {"magnetic", "true"},
}
# The contract's ranges: the fields' bit widths as dump978 scales them (altitudes -1000 to
# 101350 ft in 25 ft; velocities 1022 kt, 4 times that supersonic; vertical rate 510 x 64 fpm)
UAT_RANGES = {
    "address_qualifier": (0, 7), "payload_type": (0, 31), "rs_errors": (0, 7), "nic": (0, 15),
    "alt_baro_ft": (-1000, 101350), "alt_geo_ft": (-1000, 101350), "alt_secondary_baro_ft": (-1000, 101350),
    "alt_secondary_geo_ft": (-1000, 101350), "ns_vel_kt": (-4088, 4088), "ew_vel_kt": (-4088, 4088),
    "gs_kt": (0, 5782), "track_deg": (0, 359), "heading_deg": (0, 359), "vert_rate_fpm": (-32640, 32640),
    "tisb_site_id": (0, 15), "emitter_category": (0, 39), "emergency": (0, 7), "uat_version": (0, 7), "sil": (0, 3),
    "transmit_mso": (0, 63), "nac_p": (0, 15), "nac_v": (0, 7), "nic_baro": (0, 1),
}
# A ground target's size (DO-282B Table 2-35): length 15 + 10 * (code >> 1), the width by the code
UAT_SIZES = {(15 + 10 * (c >> 1), w) for c, w in enumerate([0, 23, 28.5, 34, 33, 38, 39.5, 45, 45, 52, 59.5, 67, 72.5, 80, 80, 90]) if c}
UAT_SV = {"lat", "lon", "nic", "alt_baro_ft", "alt_geo_ft", "airground", "ns_vel_kt", "ew_vel_kt", "gs_kt", "track_deg",
          "heading_deg", "heading_ref", "vert_rate_fpm", "vert_rate_src", "length_m", "width_m", "position_offset",
          "tisb_site_id", "utc_coupled"}
UAT_MS = {"emitter_category", "emitter_category_code", "callsign", "squawk", "emergency", "uat_version", "sil",
          "transmit_mso", "nac_p", "nac_v", "nic_baro", "cdti", "uat_in", "es_in", "acas", "acas_ra_active", "ident",
          "atc_services", "ms_heading_ref"}
UAT_MS_ALWAYS = {"emitter_category", "emergency", "uat_version", "sil", "transmit_mso", "nac_p", "nac_v", "nic_baro",
                 "acas", "acas_ra_active", "ident", "atc_services"}


def fail(msg):
    print("FAIL: " + msg)
    sys.exit(1)


def uat_problem(r):
    """Why a uat978 record does not keep to the contract (uat978.md), or None"""
    missing = UAT_REQUIRED - set(r)
    if missing:
        return "it lacks %s" % sorted(missing)
    for k, v in r.items():
        t = UAT_FIELDS.get(k)
        if t is None:
            return "a field outside the contract: %s" % k
        if t is float and isinstance(v, int) and not isinstance(v, bool):
            v = float(v)
        if not isinstance(v, t) or (t is int and isinstance(v, bool)):
            return "%s is %r, not %s" % (k, v, t.__name__)
        if k in UAT_ENUMS and v not in UAT_ENUMS[k]:
            return "%s %r is none of %s" % (k, v, sorted(UAT_ENUMS[k]))
        if k in UAT_RANGES and not UAT_RANGES[k][0] <= v <= UAT_RANGES[k][1]:
            return "%s %r is out of %s" % (k, v, UAT_RANGES[k])
    a, q, t = r["address"], r["address_qualifier"], r["payload_type"]
    if len(a) != 6 or any(c not in "0123456789abcdef" for c in a):
        return "address %r" % a
    if r["freq_khz"] != 978000:
        return "freq_khz %r" % r["freq_khz"]
    if r["address_type"] != UAT_QUALIFIERS[q] or r["relay"] != UAT_RELAYS[q]:
        return "address_type %r and relay %r do not follow qualifier %d" % (r["address_type"], r["relay"], q)
    if r["icao"] != (q in (0, 2)):
        return "icao does not follow the qualifier"
    # which elements the payload type carries (uat_decode_adsb_mdb): SV for 0-10, MS for 1 and 3
    if set(r) & UAT_SV and t > 10:
        return "SV fields in payload type %d" % t
    if (set(r) & UAT_MS) and t not in (1, 3):
        return "MS fields in payload type %d" % t
    if t in (1, 3) and not UAT_MS_ALWAYS <= set(r):
        return "an MS without %s" % sorted(UAT_MS_ALWAYS - set(r))
    if t <= 10 and not {"nic", "airground"} <= set(r):
        return "an SV without nic or airground"
    if ("lat" in r) != ("lon" in r):
        return "half a position"
    if "lat" in r and not (-90 <= r["lat"] <= 90 and -180 <= r["lon"] <= 180):
        return "position %r %r" % (r["lat"], r["lon"])
    if ("heading_deg" in r) != ("heading_ref" in r) or ("vert_rate_fpm" in r) != ("vert_rate_src" in r):
        return "a heading or vertical rate without its reference"
    if "track_deg" in r and "heading_deg" in r:
        return "both a track and a heading"
    if "alt_baro_ft" in r and "alt_geo_ft" in r:
        return "two primary altitudes"
    ground = r.get("airground") == "ground"
    if ("length_m" in r) != ("width_m" in r) or (("length_m" in r or "position_offset" in r) and not ground):
        return "a size or position offset not of one ground target"
    if "length_m" in r and (r["length_m"], r["width_m"]) not in UAT_SIZES:
        return "size %r x %r is no A/V code's" % (r["length_m"], r["width_m"])
    if ground and ("ns_vel_kt" in r or "ew_vel_kt" in r):
        return "velocities on the ground"
    if ("alt_secondary_baro_ft" in r or "alt_secondary_geo_ft" in r) and t not in (1, 2, 5, 6):
        return "a secondary altitude in payload type %d, which has no AUXSV" % t
    if ground and r.get("gs_kt", 0) > 1022:
        return "ground speed %r" % r["gs_kt"]
    if "airground" in r:
        if ("tisb_site_id" in r) != (q in (2, 3, 6)):
            return "tisb_site_id %s for qualifier %d" % ("present" if "tisb_site_id" in r else "absent", q)
        if ("utc_coupled" in r) != (q in (0, 1, 4, 5)):
            return "utc_coupled %s for qualifier %d" % ("present" if "utc_coupled" in r else "absent", q)
    elif "tisb_site_id" in r or "utc_coupled" in r:
        return "tisb_site_id or utc_coupled without an SV"
    if "uat_version" in r:
        v1 = r["uat_version"] <= 1
        if v1 != ("cdti" in r) or v1 != ("ms_heading_ref" in r) or (not v1) != ("uat_in" in r) or (not v1) != ("es_in" in r):
            return "the mode-status flags of the wrong MOPS version for version %d" % r["uat_version"]
    if "squawk" in r and (len(r["squawk"]) != 4 or any(c not in "01234567" for c in r["squawk"])):
        return "squawk %r is not 4 octal digits" % r["squawk"]
    # the contract's alphabet, 1 to 8, no trailing space (so not of padding only)
    if "callsign" in r and (not 1 <= len(r["callsign"]) <= 8 or r["callsign"].endswith(" ")
                            or any(c not in "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ " for c in r["callsign"])):
        return "callsign %r" % r["callsign"]
    if "callsign" in r and "squawk" in r:
        return "both a callsign and a squawk"
    if "emitter_category" in r:
        c = r["emitter_category"]
        code = "ABCD"[c // 8] + str(c % 8) if c < 32 else None
        if r.get("emitter_category_code") != code:
            return "emitter category %r named %r, not %r" % (c, r.get("emitter_category_code"), code)
    elif "emitter_category_code" in r:
        return "an emitter category's name without the category"
    return None


def uat_json(path, count):
    n = 0
    qualifiers, positions, callsigns, categories, versions = {}, 0, 0, {}, {}
    for line in open(path):
        line = line.strip()
        if not line:
            continue
        r = json.loads(line)
        n += 1
        why = uat_problem(r)
        if why:
            fail("record %d: %s: %s" % (n, why, line))
        if "lat" in r:
            positions += 1
        if "emitter_category" in r:
            code = r.get("emitter_category_code")
            categories[code] = categories.get(code, 0) + 1
        if "uat_version" in r:
            versions[r["uat_version"]] = versions.get(r["uat_version"], 0) + 1
        callsigns += "callsign" in r
        qualifiers[r["address_qualifier"]] = qualifiers.get(r["address_qualifier"], 0) + 1
    if n != count:
        fail("%d records, not %d" % (n, count))
    print("ok: %d uat978 records, %d with a position, %d with a callsign, qualifiers %s, MOPS versions %s, emitter categories %s"
          % (n, positions, callsigns, dict(sorted(qualifiers.items())), dict(sorted(versions.items())),
             dict(sorted(categories.items(), key=str))))


# ---- crafted UAT frames: the fields dump978's uat_decode.c reads wrongly, and the contract's rules
BASE40 = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ  .."


def uat_frame(payload_type, q, address, ag=0, gs=None, ground_bit=0, av=0, site=0, version=2, flags=0x02, text="N123AB",
              codes=None, gps=None, bit_16_6=0):
    """A downlink frame's data bytes (Basic 18, Long 34), its fields put at their DO-282B places
    (byte and bit numbered from 1, the most significant bit first). codes: the call sign's 8
    base-40 codes, in place of text; gps: a ground target's GPS antenna offset (bit 16,7, the code
    in bits 16,8-17,4); bit_16_6: DO-282A's "position offset applied" bit, which DO-282B has not"""
    b = bytearray(34 if payload_type else 18)

    def put(byte, bit, n, v):
        start = (byte - 1) * 8 + (bit - 1)
        for i in range(n):
            if (v >> (n - 1 - i)) & 1:
                b[(start + i) // 8] |= 0x80 >> ((start + i) % 8)

    put(1, 1, 5, payload_type)
    put(1, 6, 3, q)
    put(2, 1, 24, address)
    put(5, 1, 23, int(32.5 * 16777216 / 360))  # 32.5 N
    put(7, 8, 24, int(34.9 * 16777216 / 360))  # 34.9 E
    put(11, 1, 12, (2000 + 1000) // 25 + 1)  # 2000 ft, barometric
    put(12, 5, 4, 8)  # NIC
    put(13, 1, 2, ag)
    if ag == 2:
        put(13, 4, 1, ground_bit)  # reserved on the ground
        if gs is not None:
            put(13, 5, 10, gs + 1)
        put(14, 7, 2, 3)  # true heading
        put(15, 1, 9, 64)  # 45 degrees
        put(16, 2, 4, av)
        put(16, 6, 1, bit_16_6)
        if gps is not None:
            put(16, 7, 1, gps[0])
            put(16, 8, 5, gps[1])
    else:
        put(13, 5, 10, 101)  # 100 kt north
        put(14, 8, 10, 1)  # 0 kt east
    put(17, 5, 4, site)
    if payload_type in (1, 3):
        c = codes or [BASE40.index(ch) for ch in (text + " " * 8)[:8]]
        put(18, 1, 16, 1 * 1600 + c[0] * 40 + c[1])
        put(20, 1, 16, c[2] * 1600 + c[3] * 40 + c[4])
        put(22, 1, 16, c[5] * 1600 + c[6] * 40 + c[7])
        put(24, 4, 3, version)
        put(24, 7, 2, 3)  # SIL
        put(26, 1, 4, 9)  # NACp
        put(27, 1, 8, flags)
    return bytes(b)


# (what the frame tests, the frame, the fields the record must have, the fields it must not)
def uat_crafted_cases():
    v2 = {"cdti": None, "ms_heading_ref": None}
    off2 = {"uat_in": False, "es_in": False, "acas": False, "acas_ra_active": False, "ident": False, "atc_services": False}
    off1 = {"cdti": False, "acas": False, "acas_ra_active": False, "ident": False, "atc_services": False, "ms_heading_ref": "true"}
    cases = [
        ("v2 UAT IN", uat_frame(1, 0, 0xa00001, flags=0x82), dict(off2, uat_in=True), v2),
        ("v2 1090ES IN", uat_frame(1, 0, 0xa00002, flags=0x42), dict(off2, es_in=True), v2),
        ("v2 TCAS operational", uat_frame(1, 0, 0xa00003, flags=0x22), dict(off2, acas=True), v2),
        ("v2 TCAS RA active", uat_frame(1, 0, 0xa00004, flags=0x12), dict(off2, acas_ra_active=True), v2),
        ("v2 IDENT", uat_frame(1, 0, 0xa00005, flags=0x0a), dict(off2, ident=True), v2),
        ("v2 receiving ATC services", uat_frame(1, 0, 0xa00006, flags=0x06), dict(off2, atc_services=True), v2),
        ("v1 CDTI", uat_frame(1, 0, 0xa00011, version=1, flags=0x82), dict(off1, cdti=True), {"uat_in": None, "es_in": None}),
        ("v1 ACAS", uat_frame(1, 0, 0xa00012, version=1, flags=0x42), dict(off1, acas=True), {"uat_in": None}),
        ("v1 RA active", uat_frame(1, 0, 0xa00013, version=1, flags=0x22), dict(off1, acas_ra_active=True), {}),
        ("v1 IDENT", uat_frame(1, 0, 0xa00014, version=1, flags=0x12), dict(off1, ident=True), {}),
        ("v1 ATC services", uat_frame(1, 0, 0xa00015, version=1, flags=0x0a), dict(off1, atc_services=True), {}),
        ("v1 magnetic heading", uat_frame(3, 0, 0xa00016, version=1, flags=0x06), dict(off1, ms_heading_ref="magnetic"), {}),
        ("a squawk", uat_frame(1, 0, 0xa00021, flags=0x00, text="1200"), {"squawk": "1200"}, {"callsign": None}),
        ("text sent as a squawk", uat_frame(1, 0, 0xa00022, flags=0x00, text="TEST01"), {}, {"squawk": None, "callsign": None}),
        ("digits sent as a squawk, not octal", uat_frame(1, 0, 0xa00023, flags=0x00, text="1289"), {}, {"squawk": None}),
        ("a call sign", uat_frame(1, 0, 0xa00024, flags=0x02, text="N123AB"), {"callsign": "N123AB"}, {"squawk": None}),
        # base-40 codes 37-39 are no call-sign character (dump978 names 37 a space, 38-39 '.')
        ("a call sign with code 38", uat_frame(1, 0, 0xa00025, codes=[23, 1, 38, 10, 11, 36, 36, 36]), {}, {"callsign": None, "squawk": None}),
        ("a call sign with code 39", uat_frame(1, 0, 0xa00026, codes=[23, 1, 10, 11, 39, 36, 36, 36]), {}, {"callsign": None}),
        ("a call sign with code 37 inside", uat_frame(1, 0, 0xa00027, codes=[23, 1, 37, 10, 11, 36, 36, 36]), {}, {"callsign": None}),
        ("a call sign padded with code 37", uat_frame(1, 0, 0xa00028, codes=[23, 1, 10, 11, 37, 37, 37, 37]), {"callsign": "N1AB"}, {}),
        ("a call sign with a space inside", uat_frame(1, 0, 0xa00029, codes=[23, 1, 36, 10, 11, 36, 36, 36]), {"callsign": "N1 AB"}, {}),
        ("a squawk padded with code 37", uat_frame(1, 0, 0xa0002a, flags=0x00, codes=[1, 2, 0, 0, 37, 37, 37, 37]), {"squawk": "1200"}, {}),
        ("a squawk with code 38", uat_frame(1, 0, 0xa0002b, flags=0x00, codes=[1, 2, 0, 0, 38, 36, 36, 36]), {}, {"squawk": None, "callsign": None}),
        ("padding only", uat_frame(1, 0, 0xa0002c, codes=[37] * 8), {}, {"callsign": None, "squawk": None}),
    ]
    sizes = {0: None, 1: (15.0, 23.0), 2: (25.0, 28.5), 3: (25.0, 34.0), 4: (35.0, 33.0), 7: (45.0, 45.0),
             8: (55.0, 45.0), 13: (75.0, 80.0), 14: (85.0, 80.0), 15: (85.0, 90.0)}
    for code, size in sizes.items():
        f = uat_frame(0, 4, 0xb00000 + code, ag=2, gs=12, av=code)
        if size:
            cases.append(("A/V size code %d" % code, f, {"length_m": size[0], "width_m": size[1], "gs_kt": 12}, {"position_offset": None}))
        else:
            cases.append(("A/V size code 0, no data", f, {"gs_kt": 12}, {"length_m": None, "width_m": None, "position_offset": None}))
    # The GPS antenna offset, by DO-282B as dump978-fa reads it: bit 16,7 set, a longitudinal code
    # of 1 is "position offset applied", 2-31 an offset not applied; code 0 and a lateral offset
    # (bit 16,7 clear) say nothing of it; DO-282A's bit 16,6 is not that flag
    cases += [
        ("GPS offset: longitudinal code 1, applied", uat_frame(0, 4, 0xe00001, ag=2, gs=12, av=1, gps=(1, 1)), {"position_offset": True}, {}),
        ("GPS offset: longitudinal code 4, 6 m, not applied", uat_frame(0, 4, 0xe00002, ag=2, gs=12, av=1, gps=(1, 4)), {"position_offset": False}, {}),
        ("GPS offset: longitudinal code 31", uat_frame(0, 4, 0xe00003, ag=2, gs=12, av=1, gps=(1, 31)), {"position_offset": False}, {}),
        ("GPS offset: longitudinal, no data", uat_frame(0, 4, 0xe00004, ag=2, gs=12, av=1, gps=(1, 0)), {}, {"position_offset": None}),
        ("GPS offset: lateral", uat_frame(0, 4, 0xe00005, ag=2, gs=12, av=1, gps=(0, 0b01000)), {}, {"position_offset": None}),
        ("GPS offset: DO-282A's bit 16,6 alone", uat_frame(0, 4, 0xe00006, ag=2, gs=12, av=1, bit_16_6=1), {}, {"position_offset": None}),
        ("GPS offset: bit 16,6 and code 1", uat_frame(0, 4, 0xe00007, ag=2, gs=12, av=1, bit_16_6=1, gps=(1, 1)), {"position_offset": True}, {}),
    ]
    cases += [
        ("no ground speed, the reserved bit set", uat_frame(0, 4, 0xb00100, ag=2, ground_bit=1, av=1), {"airground": "ground"}, {"gs_kt": None}),
        ("ground speed, the reserved bit set", uat_frame(0, 4, 0xb00101, ag=2, gs=12, ground_bit=1, av=1), {"gs_kt": 12}, {}),
        ("qualifier 0: UTC coupled", uat_frame(0, 0, 0xc00000, site=0x8), {"utc_coupled": True}, {"tisb_site_id": None}),
        ("qualifier 1", uat_frame(0, 1, 0xc00001, site=0x0), {"utc_coupled": False}, {"tisb_site_id": None}),
        ("qualifier 2: TIS-B or ADS-R", uat_frame(0, 2, 0xc00002, site=0xb), {"tisb_site_id": 11}, {"utc_coupled": None}),
        ("qualifier 3: TIS-B track file", uat_frame(0, 3, 0xc00003, site=0x5), {"tisb_site_id": 5}, {"utc_coupled": None}),
        ("qualifier 5: fixed beacon", uat_frame(0, 5, 0xc00005, site=0x8), {"utc_coupled": True}, {"tisb_site_id": None}),
        ("qualifier 6: ADS-R, not ICAO", uat_frame(0, 6, 0xc00006, site=0xb), {"tisb_site_id": 11, "relay": "adsr"}, {"utc_coupled": None}),
        ("qualifier 7: reserved", uat_frame(0, 7, 0xc00007, site=0xb), {"address_type": "reserved"}, {"utc_coupled": None, "tisb_site_id": None}),
    ]
    return cases


def uat_craft(out):
    """The crafted frames, as dump978 prints them, for the app's frame decoder (uat_test -t)"""
    with open(out, "w") as f:
        for _, frame, _, _ in uat_crafted_cases():
            f.write("-%s;\n" % frame.hex())
    print("ok: %d crafted UAT frames in %s" % (len(uat_crafted_cases()), out))


def uat_crafted(path):
    """The app's records of the crafted frames, in order: each with the fields its case names, none
    of those it must not have, and kept to the contract"""
    records = [json.loads(l) for l in open(path) if l.strip()]
    cases = uat_crafted_cases()
    if len(records) != len(cases):
        fail("%d records of %d crafted frames" % (len(records), len(cases)))
    bad = []
    for (what, frame, want, absent), r in zip(cases, records):
        if r["address"] != frame[1:4].hex():
            fail("the records are not in the frames' order (%s: %s)" % (what, r["address"]))
        wrong = {k: r.get(k) for k, v in want.items() if r.get(k) != v}
        there = {k: r[k] for k in absent if k in r}
        why = uat_problem(r)
        if wrong or there or why:
            bad.append("%s: %s%s%s" % (what, "has %s, not %s; " % (wrong, {k: want[k] for k in wrong}) if wrong else "",
                                       "should not have %s; " % there if there else "", why or ""))
    for b in bad:
        print("  " + b)
    if bad:
        fail("%d of %d crafted frames decoded wrongly" % (len(bad), len(cases)))
    print("ok: all %d crafted frames decoded by DO-282B and kept to the contract" % len(cases))


def frames(path, wrapped, near=None):
    pairs, types, other, counts = set(), set(), 0, collections.Counter()
    for line in open(path, errors="replace"):
        line = line.strip()
        if not line.startswith("{"):
            continue
        try:
            o = json.loads(line)
        except ValueError:
            other += 1
            continue
        if wrapped:
            if o.get("kr") != "frame":
                continue
            if near is not None and abs(o.get("freq_hz", 0) - near) > 20000:
                continue
            types.add(o.get("type"))
            o = o["json"]
        if "frame" in o:
            pairs.add((str(o.get("id", "")), int(o["frame"])))
            counts[str(o.get("id", ""))] += 1
    return pairs, types, other, counts


def placeholder(serial):
    """dfm09mod's DFM-xxxxxxxx: a serial not yet whole"""
    return "xxxx" in serial.lower()


def matches(pair, other):
    """A (serial, frame) in the other set: the same, or the same frame where one side's serial
    is a placeholder (dfm09mod assembles a serial over several frames, so where it is whole
    depends on where the decoder started)"""
    s, f = pair
    if pair in other:
        return True
    return any(f == f2 and (placeholder(s) or placeholder(s2)) for s2, f2 in other)


def sonde(ref_path, kr_path, want_type=None, near=None, superset=False):
    ref, _, _, ref_counts = frames(ref_path, False)
    kr, types, bad, kr_counts = frames(kr_path, True, near)
    if not ref:
        fail("the decoder alone decoded nothing from the sample")
    missing = {p for p in ref if not matches(p, kr)}
    extra = {p for p in kr if not matches(p, ref)}
    ids = sorted({i for i, _ in ref})
    print("decoder alone: %d frames (%d lines) of %s; through kr-sonde: %d (%d lines; %d missing, %d extra, %d unreadable lines), types %s"
          % (len(ref), sum(ref_counts.values()), ids, len(kr), sum(kr_counts.values()), len(missing), len(extra), bad,
             sorted(t for t in types if t)))
    if want_type and types != {want_type}:
        fail("kr-sonde named the type %s, not %s" % (sorted(types), want_type))
    if missing:
        fail("frames the decoder alone decodes are missing: %s" % sorted(missing)[:10])
    # Of each serial, at least as many frame lines as the decoder alone: kr-sonde plays the
    # recording twice, so it has more. A placeholder serial (DFM-xxxxxxxx) is not counted
    few = {i: (kr_counts[i], n) for i, n in ref_counts.items() if not placeholder(i) and kr_counts[i] < n}
    if few:
        fail("fewer frames of a serial than the decoder alone gives (kr-sonde's, the decoder's): %s" % few)
    if extra and not superset:
        fail("frames the decoder alone does not decode: %s" % sorted(extra)[:10])
    if extra:
        print("ok: all %d of the decoder's frames, and %d more it does not decode alone: %s"
              % (len(ref), len(extra), sorted({s for s, _ in extra})))
    else:
        print("ok: the same %d frames and serials, and of each serial at least the decoder's %d lines" % (len(ref), sum(ref_counts.values())))


def scan(path, checks):
    events, unreadable = [], 0
    for line in open(path, errors="replace"):
        if not line.startswith("{"):
            continue
        try:
            events.append(json.loads(line))
        except ValueError:
            # a frame line that holds a decoder's line that is not JSON still counts as a frame
            unreadable += 1
            if line.startswith('{"kr":"frame"'):
                events.append({"kr": "frame", "unreadable": True})
    tunes = [e for e in events if e.get("kr") == "tune"]
    peaks = {p["freq_hz"] for e in events if e.get("kr") == "scan" for p in e.get("peaks", [])}
    detects = {e["freq_hz"] for e in events if e.get("kr") == "detect"}
    undecoded = {e.get("type") for e in events if e.get("kr") == "detect" and e.get("decoder") is None}
    nframes = sum(1 for e in events if e.get("kr") == "frame")
    frame_ts = [e["t"] for e in events if e.get("kr") == "frame" and "t" in e]
    for c in checks:
        if c.startswith("lost="):
            reasons = [e.get("reason", "") for e in events if e.get("kr") == "lost"]
            if not any(c[5:] in r for r in reasons):
                fail("no channel lost for %r (%s)" % (c[5:], reasons))
            continue
        if c.startswith("error="):
            errors = [e.get("message", "") for e in events if e.get("kr") == "error"]
            if not any(c[6:] in m for m in errors):
                fail("no error %r (%s)" % (c[6:], errors[:3]))
            continue
        if c == "end=1":
            if not events or events[-1].get("kr") != "end":
                fail("kr-sonde did not end at the end of its input")
            continue
        if c.startswith("type="):
            if c[5:] not in undecoded:
                fail("no detection of %s without a decoder (%s)" % (c[5:], sorted(t for t in undecoded if t)))
            continue
        k, v = c.split("=")
        if k == "framespan":
            span = max(frame_ts) - min(frame_ts) if frame_ts else 0.0
            if span < float(v):
                fail("the frames span %.2f s of input, not %s s or more: a decoder printing fast held kr-sonde from its input" % (span, v))
            continue
        if k == "firsttune":
            if not tunes or tunes[0].get("t", 1e9) > float(v):
                fail("the first retune at %s, not by %s s" % (tunes[0].get("t") if tunes else None, v))
            continue
        v = int(float(v))
        if k == "tune" and len(tunes) < v:
            fail("%d retunes, wanted %d or more" % (len(tunes), v))
        if k == "peak" and not any(abs(p - v) < 5000 for p in peaks):
            fail("no peak at %d (peaks %s)" % (v, sorted(peaks)))
        if k == "nopeak" and any(abs(p - v) < 10000 for p in peaks):
            fail("a peak at %d, which is never scanned" % v)
        if k == "detect" and not any(abs(p - v) < 5000 for p in detects):
            fail("no detection at %d (%s)" % (v, sorted(detects)))
        if k == "unreadable" and unreadable != v:
            fail("%d lines that are not JSON, not %d" % (unreadable, v))
        if k == "frames" and nframes != v:
            fail("%d frames, not %d" % (nframes, v))
        if k == "detects" and len([e for e in events if e.get("kr") == "detect"]) != v:
            fail("%d detections, not %d" % (len([e for e in events if e.get("kr") == "detect"]), v))
    print("ok: %d retunes %s, peaks %s, detections at %s, %d frames, %d unreadable lines"
          % (len(tunes), [t["freq_hz"] for t in tunes][:6], sorted(peaks), sorted(detects), nframes, unreadable))


AERO_MSG = {
    "kr": str, "kind": str, "freq_hz": int, "bps": int, "aes": str, "ges": int, "reg": str, "label": str, "bi": str,
    "mode": str, "text": bool, "snr_db": float, "ebno_db": float,
}
AERO_KINDS = {"start", "offset", "msg", "stats"}
AERO_PLAIN = set(chr(c) for c in range(0x21, 0x7F)) - {'"', "\\"}


def aero_lines(path):
    out = []
    for n, line in enumerate(open(path, encoding="utf-8", errors="strict"), 1):
        line = line.rstrip("\n")
        try:
            o = json.loads(line)
        except ValueError:
            fail("%s:%d: not JSON: %.80s" % (path, n, line))
        if not isinstance(o, dict) or o.get("kr") not in AERO_KINDS:
            fail("%s:%d: not a kr-aero line: %.80s" % (path, n, line))
        out.append((n, o))
    return out


def aero_msg_problem(o):
    for k, v in o.items():
        t = AERO_MSG.get(k)
        if t is None:
            return "field " + k
        if t is float and isinstance(v, int) and not isinstance(v, bool):
            v = float(v)
        if not isinstance(v, t) or (t is int and isinstance(v, bool)):
            return "%s is a %s" % (k, type(v).__name__)
        if isinstance(v, str) and len(v) > 12:
            return "%s: a long string (text?)" % k
    for k in ("kind", "freq_hz", "bps", "aes", "ges"):
        if k not in o:
            return "no " + k
    if o["kind"] not in ("acars", "data"):
        return "kind " + o["kind"]
    if not (len(o["aes"]) == 6 and all(c in "0123456789abcdef" for c in o["aes"]) and o["aes"] != "000000"):
        return "aes " + o["aes"]
    if o["freq_hz"] != 0 and not 1525000000 <= o["freq_hz"] <= 1559000000:
        return "freq_hz %d" % o["freq_hz"]
    if o["bps"] not in (600, 1200, 10500):
        return "bps %d" % o["bps"]
    if not 0 <= o["ges"] <= 255:
        return "ges %d" % o["ges"]
    if o["kind"] == "data" and any(k in o for k in ("reg", "label", "bi", "mode", "text")):
        return "ACARS fields on a data message"
    if o["kind"] == "acars" and "text" not in o:
        return "an ACARS message without text true/false"
    if "reg" in o and not (1 <= len(o["reg"]) <= 7 and all(c.isascii() and (c.isupper() or c.isdigit() or c == "-") for c in o["reg"])):
        return "reg " + o["reg"]
    if "label" in o and not (len(o["label"]) == 2 and set(o["label"]) <= AERO_PLAIN):
        return "label " + o["label"]
    for k in ("bi", "mode"):
        if k in o and not (len(o[k]) == 1 and o[k] in AERO_PLAIN):
            return k + " " + o[k]
    for k in ("snr_db", "ebno_db"):
        if k in o and not -50 <= o[k] <= 100:
            return "%s %s" % (k, o[k])
    return None


def aero_json(path, least, acars_least=0):
    msgs = []
    for n, o in aero_lines(path):
        if o["kr"] != "msg":
            continue
        p = aero_msg_problem(o)
        if p:
            fail("%s:%d: %s" % (path, n, p))
        msgs.append(o)
    acars = sum(1 for o in msgs if o["kind"] == "acars")
    if len(msgs) < least or acars < acars_least:
        fail("%d messages (%d ACARS), not at least %d (%d)" % (len(msgs), acars, least, acars_least))
    print("ok: %d kr-aero messages, %d ACARS, %d aircraft" % (len(msgs), acars, len({o["aes"] for o in msgs})))


def aero_key(o):
    return (o["aes"], o["kind"], o.get("reg"), o.get("label"), o.get("bi"))


def aero_same(a_path, b_path, fraction):
    a = collections.Counter(aero_key(o) for _, o in aero_lines(a_path) if o["kr"] == "msg")
    b = collections.Counter(aero_key(o) for _, o in aero_lines(b_path) if o["kr"] == "msg")
    extra = b - a
    if extra:
        fail("%d messages that %s lacks, such as %s" % (sum(extra.values()), a_path, next(iter(extra))))
    if sum(b.values()) < fraction * sum(a.values()):
        fail("%d messages, not at least %.0f %% of %d" % (sum(b.values()), 100 * fraction, sum(a.values())))
    print("ok: %d of %d messages" % (sum(b.values()), sum(a.values())))


def aero_offset(path, limit):
    offsets = [o["offset_hz"] for _, o in aero_lines(path) if o["kr"] == "offset"]
    if not offsets:
        fail("%s: no offset found" % path)
    if any(abs(f) > limit for f in offsets):
        fail("%s: offsets %s, not all within %d Hz of 0" % (path, offsets, limit))
    print("ok: offsets %s Hz" % offsets)


def aero_manifest(manifest_path, kr_path):
    m = json.load(open(manifest_path))
    sent = collections.Counter()
    for s in m["sent"]:
        if s["kind"] in ("acars", "data"):
            sent[(s["freq_hz"], s["bps"]) + aero_key(s)] += 1
    got = collections.Counter()
    for _, o in aero_lines(kr_path):
        if o["kr"] == "msg":
            p = aero_msg_problem(o)
            if p:
                fail(p)
            got[(o["freq_hz"], o["bps"]) + aero_key(o)] += 1
    if got - sent:
        fail("%d messages not sent, such as %s" % (sum((got - sent).values()), next(iter(got - sent))))
    if sent - got:
        fail("%d of %d messages sent not decoded" % (sum((sent - got).values()), sum(sent.values())))
    print("ok: all %d messages sent, decoded" % sum(sent.values()))


def cutwav(src, dst, seconds):
    with wave.open(src, "rb") as w:
        params = w.getparams()
        frames = w.readframes(int(seconds * w.getframerate()))
    with wave.open(dst, "wb") as o:
        o.setparams(params)
        o.writeframes(frames)
    print("ok: %s, %.1f s" % (dst, len(frames) / params.sampwidth / params.nchannels / params.framerate))


if __name__ == "__main__":
    cmd = sys.argv[1]
    if cmd == "uat-json":
        uat_json(sys.argv[2], int(sys.argv[3]))
    elif cmd == "uat-craft":
        uat_craft(sys.argv[2])
    elif cmd == "uat-crafted":
        uat_crafted(sys.argv[2])
    elif cmd == "sonde":
        args = [a for a in sys.argv[2:] if a != "--superset"]
        sonde(args[0], args[1], args[2] if len(args) > 2 else None,
              int(args[3]) if len(args) > 3 and args[3] else None, "--superset" in sys.argv)
    elif cmd == "scan":
        scan(sys.argv[2], sys.argv[3:])
    elif cmd == "cutwav":
        cutwav(sys.argv[2], sys.argv[3], float(sys.argv[4]))
    elif cmd == "aero-json":
        aero_json(sys.argv[2], int(sys.argv[3]), int(sys.argv[4]) if len(sys.argv) > 4 else 0)
    elif cmd == "aero-same":
        aero_same(sys.argv[2], sys.argv[3], float(sys.argv[4]))
    elif cmd == "aero-offset":
        aero_offset(sys.argv[2], float(sys.argv[3]))
    elif cmd == "aero-manifest":
        aero_manifest(sys.argv[2], sys.argv[3])
    else:
        fail("unknown check " + cmd)
