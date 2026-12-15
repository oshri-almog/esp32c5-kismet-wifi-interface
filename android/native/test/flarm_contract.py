#!/usr/bin/env python3
"""
Holds JSON lines to the FLARM-band contract (docs/wiki/Aircraft-and-Radiosondes.md): the
"flarm", "ogn" and "adsl" records. The same rules as the app's FlarmAdapter.kt, written again
here (Python) so that each checks the other. Usage: flarm_contract.py FILE.jsonl [--expect N]  -> exit 0 when every line holds.
Prints the first problem of each refused line.
"""
# SPDX-License-Identifier: GPL-2.0-or-later
import json
import re
import sys

HEX6 = re.compile(r"^[0-9a-f]{6}$")


def whole(lo, hi):
    return lambda v: isinstance(v, int) and not isinstance(v, bool) and lo <= v <= hi


def real(lo, hi):
    return lambda v: isinstance(v, (int, float)) and not isinstance(v, bool) and lo <= v <= hi


def one_of(*vals):
    return lambda v: isinstance(v, str) and v in vals


FLAG = lambda v: isinstance(v, bool)  # noqa: E731

COMMON = {
    "protocol": one_of("flarm", "ogn", "adsl"),
    "address": lambda v: isinstance(v, str) and bool(HEX6.match(v)),
    "icao": FLAG,
    "freq_khz": lambda v: whole(863000, 870000)(v) or whole(902000, 928000)(v),
    "level_dbfs": real(-120, 0),
    "snr_db": real(-20, 80),
    "freq_err_khz": real(-60, 60),
}
OGN_AIRCRAFT = ["unknown", "glider", "tow_plane", "helicopter", "parachute", "drop_plane", "hang_glider", "paraglider",
                "powered", "jet", "ufo", "balloon", "airship", "uav", "reserved", "static"]
SPECS = {
    "flarm": {
        "address_type": one_of("random", "icao", "flarm", "anonymous"),
        "stealth": FLAG,
    },
    "ogn": {
        "address_type": one_of("random", "icao", "flarm", "ogn"),
        "relay_count": whole(0, 3), "emergency": FLAG, "stealth": FLAG, "fec_corrected": whole(0, 6),
        "lat": real(-90, 90), "lon": real(-180, 180), "fix_quality": whole(1, 3), "fix_3d": FLAG,
        "time_s": whole(0, 59), "dop": real(1.0, 24.6), "alt_msl_m": whole(0, 61436), "alt_std_m": whole(-256, 61691),
        "gs_ms": real(0, 383.6), "track_deg": real(0, 359.7), "climb_ms": real(-95.6, 95.6), "turn_dps": real(-47.6, 47.6),
        "aircraft_type": whole(0, 15), "aircraft_type_name": one_of(*OGN_AIRCRAFT),
    },
    "adsl": {
        "address_type": one_of("random", "reserved", "icao", "flarm", "ogn", "fanet", "manufacturer"),
        "amt": whole(0, 63), "relayed": FLAG, "protocol_version": whole(0, 1), "band": one_of("M", "O-LDR"),
        "time_qs": whole(0, 59), "flight_state": one_of("undefined", "ground", "airborne", "reserved"),
        "aircraft_category": whole(0, 31), "emergency": whole(0, 7), "lat": real(-90, 90), "lon": real(-180, 180),
        "gs_ms": real(0, 238), "alt_wgs84_m": whole(-320, 61104), "vert_rate_ms": real(-118, 119),
        "track_deg": real(0, 359.3), "sil": whole(0, 3), "sda": whole(0, 3), "nic": whole(0, 15), "nac_p": whole(0, 7),
        "gva": whole(0, 3), "nac_v": whole(0, 3),
    },
}
REQUIRED = {
    "flarm": {"stealth"},
    "ogn": {"relay_count", "emergency", "stealth", "fec_corrected"},
    "adsl": {"amt", "relayed", "protocol_version", "band", "flight_state", "aircraft_category", "emergency", "sil", "sda",
             "nic", "nac_p", "gva", "nac_v"},
}
OGN_POSITION = {"lat", "lon", "fix_quality", "fix_3d", "dop", "gs_ms", "track_deg", "aircraft_type", "aircraft_type_name"}
OGN_OPTIONAL = {"time_s", "alt_msl_m", "alt_std_m", "climb_ms", "turn_dps"}


def amt_type(amt):
    return ("random" if amt == 0 else "reserved" if amt <= 4 else "icao" if amt == 5 else "flarm" if amt == 6
            else "ogn" if amt == 7 else "fanet" if amt == 8 else "manufacturer")


def no_duplicates(pairs):
    keys = [k for k, _ in pairs]
    if len(set(keys)) != len(keys):
        raise ValueError("a duplicate key")
    return dict(pairs)


def problem(line):
    try:
        # a key twice: JSON readers differ on which value wins (Android's org.json keeps the last)
        o = json.loads(line, object_pairs_hook=no_duplicates)
    except ValueError as e:
        return "not JSON" if "duplicate" not in str(e) else "a duplicate key"
    if not isinstance(o, dict):
        return "not a JSON object"
    proto = o.get("protocol")
    if proto not in SPECS:
        return "no protocol"
    specs = dict(COMMON, **SPECS[proto])
    for k in list(COMMON) + ["address_type"] + sorted(REQUIRED[proto]):
        if k not in o:
            return "lacks " + k
    for k, v in o.items():
        if k not in specs:
            return "a field outside the contract: " + k
        if not specs[k](v):
            return "%s is %r" % (k, v)
    if o["icao"] != (o["address_type"] == "icao"):
        return "icao does not follow address_type"
    if proto == "ogn":
        pos = OGN_POSITION & set(o)
        if pos and pos != OGN_POSITION:
            return "a partial position group: " + ",".join(sorted(OGN_POSITION - pos))
        if not pos and OGN_OPTIONAL & set(o):
            return "motion without a position"
        if o["stealth"] and pos:
            return "a stealth aircraft with a position"
        if "alt_msl_m" in o and not o.get("fix_3d"):
            return "an altitude of a 2D fix"
        if "alt_std_m" in o and "alt_msl_m" not in o:
            return "alt_std_m without alt_msl_m"
        if pos and OGN_AIRCRAFT[o["aircraft_type"]] != o["aircraft_type_name"]:
            return "aircraft_type_name does not follow aircraft_type"
    if proto == "adsl":
        if amt_type(o["amt"]) != o["address_type"]:
            return "address_type does not follow amt"
        if ("lat" in o) != ("lon" in o):
            return "lat without lon"
        if "track_deg" in o and not o.get("gs_ms"):
            return "a track without a ground speed"
        ldr = 869400 <= o["freq_khz"] <= 869650
        if (o["band"] == "O-LDR") != ldr:
            return "band does not follow freq_khz"
    return None


def main():
    path = sys.argv[1]
    expect = int(sys.argv[sys.argv.index("--expect") + 1]) if "--expect" in sys.argv else None
    n = bad = 0
    for line in open(path):
        line = line.strip()
        if not line or line.startswith("stats "):
            continue
        n += 1
        p = problem(line)
        if p:
            bad += 1
            if bad <= 10:
                print("REFUSED (%s): %s" % (p, line[:200]))
    print("%d lines, %d hold to the contract, %d refused" % (n, n - bad, bad))
    ok = bad == 0 and (expect is None or n == expect)
    if expect is not None and n != expect:
        print("expected %d lines" % expect)
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
