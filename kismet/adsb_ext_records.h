// SPDX-License-Identifier: GPL-2.0-or-later
/*
    This file is part of Kismet

    Kismet is free software; you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation; either version 2 of the License, or
    (at your option) any later version.

    Kismet is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with Kismet; if not, write to the Free Software
    Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
*/

#ifndef __ADSB_EXT_RECORDS_H__
#define __ADSB_EXT_RECORDS_H__

/* The records of the ADS-B phy's extension (phy_adsb_ext.h), with nothing of Kismet's in them, so
 * that tests/c/test_adsb_ext.cc can test them on their own: the links an aircraft is heard on
 * ("heard via"), the MAC address namespaces of addresses that are no ICAO address, and the parser
 * of the "uat978" JSON records (UAT 978 MHz downlink, which the Android app's UAT decoder sends
 * over an rtladsb source; its contract is the app's docs, "the uat978 JSON contract").
 *
 * A record is taken as the contract has it, and no further: an int field takes a JSON integer
 * only (8.0 is not one), a number field any finite number, a bool field a bool and a string
 * field a string, each in its range or charset. A field that is not is dropped, and counted, and
 * the rest of the record is used; only the address and its qualifier, the record's identity,
 * reject a whole record. Fields the contract does not have are ignored. The address type, the
 * ICAO flag, the relay and the emitter category's code are made from the qualifier and the
 * category, never taken from the record. */

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <initializer_list>
#include <optional>
#include <string>

#include "nlohmann/json.hpp"

namespace adsb_ext {

/* ---------------------------------------------------------------------------------------------
 * Heard via: one bit for each link an aircraft can be heard on. Each link's positions are of a
 * class: direct (the aircraft's own broadcast), relayed (a ground station's rebroadcast of what
 * it heard or saw on radar: TIS-B, ADS-R), or datalink (a position in a message, minutes old:
 * ADS-C, ACARS position reports), which never touches the device's location. */

enum class position_class { direct, relayed, datalink };

struct via_info {
    uint32_t bit;
    const char *name;
    position_class pclass;
};

enum : uint32_t {
    via_1090 = 1u << 0,
    via_uat = 1u << 1,
    via_tisb = 1u << 2,
    via_adsr = 1u << 3,
    via_tisb_adsr = 1u << 4,
    // Reserved for the link types to come; each is one row of the extension's type table
    via_flarm = 1u << 5,
    via_ogn = 1u << 6,
    via_adsl = 1u << 7,
    via_vdl2 = 1u << 8,
    via_acars = 1u << 9,
    via_hfdl = 1u << 10,
    via_satcom = 1u << 11,
};

inline constexpr via_info vias[] = {
    { via_1090, "1090", position_class::direct },
    { via_uat, "UAT", position_class::direct },
    { via_tisb, "TIS-B", position_class::relayed },
    { via_adsr, "ADS-R", position_class::relayed },
    { via_tisb_adsr, "TIS-B/ADS-R", position_class::relayed },
    { via_flarm, "FLARM", position_class::direct },
    { via_ogn, "OGN", position_class::direct },
    { via_adsl, "ADS-L", position_class::direct },
    { via_vdl2, "VDL2", position_class::datalink },
    { via_acars, "ACARS", position_class::datalink },
    { via_hfdl, "HFDL", position_class::datalink },
    { via_satcom, "SATCOM", position_class::datalink },
};

/* The row of one via bit; nullptr for a value that is not exactly one known bit */
inline const via_info *via_by_bit(uint32_t bit) {
    for (const auto& v : vias)
        if (v.bit == bit)
            return &v;
    return nullptr;
}

/* The names of the bits set in a mask, in bit order: "1090, UAT" */
inline std::string via_names(uint32_t mask) {
    std::string out;

    for (const auto& v : vias) {
        if ((mask & v.bit) == 0)
            continue;
        if (!out.empty())
            out += ", ";
        out += v.name;
    }
    return out;
}

/* ---------------------------------------------------------------------------------------------
 * 1090 MHz: what phy_adsb made of a packet, for the extension's 1090 tag. */

/* The link of a 1090 MHz Mode S frame, from its hex text as phy_adsb takes it ("*8d...;" or
 * "8d..."): DF18 with a control field of 2, 3 or 5 is TIS-B, 6 ADS-R, 4 and 7 (management,
 * reserved) one of the two; every other frame (DF18 CF 0 and 1 are ADS-B of a device without a
 * transponder, the aircraft's own broadcast) and a text that is no frame are 1090. */
inline uint32_t mode_s_via(const std::string& hex) {
    size_t i = (!hex.empty() && hex[0] == '*') ? 1 : 0;

    if (hex.size() < i + 2)
        return via_1090;
    auto nib = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    int h = nib(hex[i]), l = nib(hex[i + 1]);
    if (h < 0 || l < 0)
        return via_1090;
    int b0 = (h << 4) | l;
    if ((b0 >> 3) != 18)
        return via_1090;
    switch (b0 & 7) {
        case 2:
        case 3:
        case 5: return via_tisb;
        case 6: return via_adsr;
        case 4:
        case 7: return via_tisb_adsr;
        default: return via_1090;
    }
}

/* The CPR halves phy_adsb keeps of an aircraft (adsb.device's even and odd raw positions and
 * their times). phy_adsb decodes a position when a packet sets one half and the other is less
 * than 10 s older (its calc_coords): so a packet gave the aircraft a 1090 MHz position when the
 * halves changed with it and are then both set, within 10 s of each other. */
struct cpr_halves {
    int64_t even_ts = 0, odd_ts = 0;
    double even_lat = 0, even_lon = 0, odd_lat = 0, odd_lon = 0;

    bool operator==(const cpr_halves& o) const {
        return even_ts == o.even_ts && odd_ts == o.odd_ts && even_lat == o.even_lat &&
            even_lon == o.even_lon && odd_lat == o.odd_lat && odd_lon == o.odd_lon;
    }
};

inline bool cpr_position_decoded(const cpr_halves& before, const cpr_halves& after) {
    if (after == before || after.even_ts == 0 || after.odd_ts == 0)
        return false;
    int64_t d = after.even_ts - after.odd_ts;
    return (d < 0 ? -d : d) < 10;
}

/* The relayed-position hold: a relayed position (TIS-B, ADS-R) is not used within 10 s of the
 * last direct POSITION the device took (1090 MHz or UAT), whatever else was heard directly. An
 * aircraft heard directly without a position (Mode S replies, identification or velocity only)
 * still takes the positions a ground station relays of it. Times in microseconds, 0: never. */
inline constexpr uint64_t relayed_hold_us = 10000000;

inline bool relayed_position_held(uint64_t direct_position_us, uint64_t us) {
    return direct_position_us != 0 && us <= direct_position_us + relayed_hold_us;
}

/* ---------------------------------------------------------------------------------------------
 * Device MAC addresses. An ICAO address is keyed through the ADS-B phy's own icao_to_mac(), so
 * that the aircraft is one device whichever link it is heard on. Every other kind of address gets
 * a namespace of its own:
 *
 *     02:NS:A2:A1:A0:Ax
 *
 * 0x02 (locally administered, unicast), the namespace byte, the 24-bit address big-endian (so
 * that the MAC shows it) and 0xA0 | a sub-namespace of 0-15. icao_to_mac()'s last byte is
 * (4*b0 + 3*b1 + 2*b2) >> 8 for the address's bytes b0-b2 (Kismet's Adler-32, which starts at 0
 * and is never reduced), at most 8: no namespace MAC is any ICAO address's MAC. */

enum : uint8_t {
    ns_uat_other = 0x11,           // UAT qualifier 1: self-assigned or anonymous
    ns_uat_tisb_trackfile = 0x13,  // UAT qualifier 3: a TIS-B track file number; sub = site ID
    ns_uat_vehicle = 0x14,         // UAT qualifier 4: surface vehicle
    ns_uat_fixed_beacon = 0x15,    // UAT qualifier 5: fixed ADS-B beacon
    ns_uat_adsr_other = 0x16,      // UAT qualifier 6: ADS-R of a non-ICAO address
    ns_uat_reserved = 0x17,        // UAT qualifier 7: reserved
    // Reserved for the link types to come
    ns_flarm = 0x21,               // FLARM IDs that are no ICAO address
    ns_ogn = 0x22,                 // OGN tracker IDs
    ns_adsl = 0x23,                // ADS-L addresses that are no ICAO address
    ns_registration = 0x31,        // registrations (ACARS, VDL2, HFDL, SATCOM tails), hashed to 24 bits
    ns_datalink = 0x41,            // datalink addresses that are no ICAO address
};

inline std::array<uint8_t, 6> ns_mac(uint8_t ns, uint32_t address, uint8_t sub) {
    return { 0x02, ns, (uint8_t) ((address >> 16) & 0xFF), (uint8_t) ((address >> 8) & 0xFF),
        (uint8_t) (address & 0xFF), (uint8_t) (0xA0 | (sub & 0x0F)) };
}

/* phy_adsb.cc's icao_to_mac(), done again for the unit test, which cannot link Kismet: the
 * address's low 16 bits little-endian with the locally administered bit set, then Kismet's
 * Adler-32 (util.cc adler32_append_checksum, from 0, unreduced) of its 4 bytes, little-endian.
 * The extension itself always keys through the phy's own function. */
inline std::array<uint8_t, 6> icao_mac_reference(uint32_t icao) {
    uint32_t b0 = icao & 0xFF, b1 = (icao >> 8) & 0xFF, b2 = (icao >> 16) & 0xFF,
             b3 = (icao >> 24) & 0xFF;
    uint32_t ls1 = b0 + b1 + b2 + b3;
    uint32_t ls2 = 4 * b0 + 3 * b1 + 2 * b2 + b3;
    uint32_t sum = (ls1 & 0xFFFF) + (ls2 << 16);

    return { (uint8_t) (b0 | 0x02), (uint8_t) b1, (uint8_t) (sum & 0xFF),
        (uint8_t) ((sum >> 8) & 0xFF), (uint8_t) ((sum >> 16) & 0xFF),
        (uint8_t) ((sum >> 24) & 0xFF) };
}

inline std::string mac_text(const std::array<uint8_t, 6>& m) {
    char buf[18];

    snprintf(buf, sizeof(buf), "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4],
            m[5]);
    return buf;
}

/* ---------------------------------------------------------------------------------------------
 * UAT: what each DO-282B address qualifier means here */

inline bool uat_is_icao(uint8_t q) {
    return q == 0 || q == 2;
}

inline const char *uat_address_type(uint8_t q) {
    static const char *const names[8] = { "adsb_icao", "adsb_other", "tisb_icao",
        "tisb_trackfile", "vehicle", "fixed_beacon", "adsr_other", "reserved" };
    return names[q & 7];
}

/* A ground station's relay: TIS-B (radar targets), ADS-R (1090 MHz targets on UAT), or one of the
 * two, which qualifier 2 does not tell apart */
inline const char *uat_relay(uint8_t q) {
    switch (q) {
        case 2: return "tisb_or_adsr";
        case 3: return "tisb";
        case 6: return "adsr";
        default: return "none";
    }
}

inline uint32_t uat_via(uint8_t q) {
    switch (q) {
        case 2: return via_tisb_adsr;
        case 3: return via_tisb;
        case 6: return via_adsr;
        default: return via_uat;
    }
}

/* The namespace byte of a qualifier that is no ICAO address; 0 for the ICAO ones */
inline uint8_t uat_namespace(uint8_t q) {
    switch (q) {
        case 1: return ns_uat_other;
        case 3: return ns_uat_tisb_trackfile;
        case 4: return ns_uat_vehicle;
        case 5: return ns_uat_fixed_beacon;
        case 6: return ns_uat_adsr_other;
        case 7: return ns_uat_reserved;
        default: return 0;
    }
}

/* adsb.ext.address_namespace */
inline const char *uat_namespace_name(uint8_t q) {
    switch (q) {
        case 0:
        case 2: return "icao";
        case 1: return "uat_other";
        case 3: return "uat_tisb_trackfile";
        case 4: return "uat_vehicle";
        case 5: return "uat_fixed_beacon";
        case 6: return "uat_adsr_other";
        default: return "uat_reserved";
    }
}

/* The first word of a non-ICAO device's name, "UAT ~a66ef1" */
inline const char *uat_label(uint8_t q) {
    switch (q) {
        case 3: return "TIS-B";
        case 4: return "UAT vehicle";
        case 5: return "UAT beacon";
        case 6: return "ADS-R";
        default: return "UAT";
    }
}

/* The 1090 MHz ADS-B name of a UAT emitter category: 0-31 are A0-A7, B0-B7, C0-C7, D0-D7 (set =
 * v / 8, code = v % 8); 32-39 are reserved and have none ("") */
inline std::string emitter_code(int v) {
    if (v < 0 || v > 31)
        return "";
    return std::string(1, (char) ('A' + v / 8)) + std::string(1, (char) ('0' + v % 8));
}

/* The Kismet device type of a non-ICAO aircraft by its emitter category's code; nullptr when the
 * code says nothing (A0, B0, B5, C0, C6-C7, D*, none) */
inline const char *emitter_device_type(const std::string& code) {
    if (code.size() != 2)
        return nullptr;
    char s = code[0];
    int c = code[1] - '0';

    if (s == 'A' && c >= 1 && c <= 6) return "Airplane";
    if (s == 'A' && c == 7) return "Helicopter";
    if (s == 'B' && (c == 1 || c == 4)) return "Glider";
    if (s == 'B' && c == 2) return "Balloon";
    if (s == 'B' && c == 3) return "Parachute";
    if (s == 'B' && c == 6) return "UAV";
    if (s == 'B' && c == 7) return "Spacecraft";
    if (s == 'C' && (c == 1 || c == 2)) return "Ground vehicle";
    if (s == 'C' && c >= 3 && c <= 5) return "Obstacle";
    return nullptr;
}

/* ---------------------------------------------------------------------------------------------
 * The uat978 record */

/* A JSON block longer than this is dropped unparsed */
inline constexpr size_t max_json = 4096;

enum class status { ok, rejected_json, rejected_address };

inline const char *status_name(status s) {
    switch (s) {
        case status::ok: return "ok";
        case status::rejected_json: return "rejected_json";
        default: return "rejected_address";
    }
}

/* The bits of adsb.uat.have and adsb.uat.have_last: which fields a record had */
enum : unsigned int {
    have_payload_type = 0, have_rs_errors, have_position, have_nic, have_alt_baro_ft,
    have_alt_geo_ft, have_airground, have_ns_vel_kt, have_ew_vel_kt, have_gs_kt, have_track_deg,
    have_heading_deg, have_heading_ref, have_vert_rate_fpm, have_vert_rate_src, have_length_m,
    have_width_m, have_position_offset, have_tisb_site_id, have_utc_coupled,
    have_emitter_category, have_callsign, have_squawk, have_emergency, have_uat_version, have_sil,
    have_transmit_mso, have_nac_p, have_nac_v, have_nic_baro, have_cdti, have_acas,
    have_acas_ra_active, have_ident, have_atc_services, have_ms_heading_ref,
    have_alt_secondary_baro_ft, have_alt_secondary_geo_ft,
    // Added with the contract's 2026-11-24 revision: DO-282B's (MOPS version 2+) capability codes
    have_uat_in, have_es_in,
    have_count
};

struct uat978_record {
    std::string address;        // 6 lowercase hex digits
    uint32_t address_n = 0;
    uint8_t qualifier = 0;
    uint32_t freq_khz = 978000;

    std::optional<int> payload_type, rs_errors, nic, alt_baro_ft, alt_geo_ft, ns_vel_kt,
        ew_vel_kt, gs_kt, track_deg, heading_deg, vert_rate_fpm, tisb_site_id,
        emitter_category, emergency, uat_version, sil, transmit_mso, nac_p, nac_v, nic_baro,
        alt_secondary_baro_ft, alt_secondary_geo_ft;
    std::optional<double> lat, lon, length_m, width_m;
    std::optional<bool> position_offset, utc_coupled, cdti, acas, acas_ra_active, ident,
        atc_services, uat_in, es_in;
    std::optional<std::string> airground, heading_ref, vert_rate_src, callsign, squawk,
        ms_heading_ref;

    uint64_t have = 0;
    unsigned int dropped = 0;

    bool has(unsigned int bit) const {
        return (have >> bit) & 1;
    }
};

namespace detail {

/* A JSON integer in [lo, hi]; a number_unsigned beyond int64 never wraps */
inline bool int_in(const nlohmann::json& v, int64_t lo, int64_t hi, int& out) {
    if (v.is_number_unsigned()) {
        uint64_t u = v.get<uint64_t>();
        if (hi < 0 || u > (uint64_t) hi || (int64_t) u < lo)
            return false;
        out = (int) u;
        return true;
    }
    if (v.is_number_integer()) {
        int64_t s = v.get<int64_t>();
        if (s < lo || s > hi)
            return false;
        out = (int) s;
        return true;
    }
    return false;
}

/* A finite JSON number in [lo, hi] */
inline bool num_in(const nlohmann::json& v, double lo, double hi, double& out) {
    if (!v.is_number())
        return false;
    double d = v.get<double>();
    if (!std::isfinite(d) || d < lo || d > hi)
        return false;
    out = d;
    return true;
}

inline bool one_of(const nlohmann::json& v, std::initializer_list<const char *> names,
        std::string& out) {
    if (!v.is_string())
        return false;
    const auto& s = v.get_ref<const std::string&>();
    for (const char *n : names) {
        if (s == n) {
            out = s;
            return true;
        }
    }
    return false;
}

inline bool hex_digit(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

class fields {
public:
    fields(const nlohmann::json& j, uat978_record& r) : j(j), r(r) { }

    void int_field(const char *name, int64_t lo, int64_t hi, std::optional<int>& dst,
            unsigned int bit) {
        auto it = j.find(name);
        if (it == j.end())
            return;
        int v;
        if (int_in(*it, lo, hi, v)) {
            dst = v;
            r.have |= 1ull << bit;
        } else {
            r.dropped++;
        }
    }

    void num_field(const char *name, double lo, double hi, std::optional<double>& dst,
            unsigned int bit) {
        auto it = j.find(name);
        if (it == j.end())
            return;
        double v;
        if (num_in(*it, lo, hi, v)) {
            dst = v;
            r.have |= 1ull << bit;
        } else {
            r.dropped++;
        }
    }

    void bool_field(const char *name, std::optional<bool>& dst, unsigned int bit) {
        auto it = j.find(name);
        if (it == j.end())
            return;
        if (it->is_boolean()) {
            dst = it->get<bool>();
            r.have |= 1ull << bit;
        } else {
            r.dropped++;
        }
    }

    void enum_field(const char *name, std::initializer_list<const char *> names,
            std::optional<std::string>& dst, unsigned int bit) {
        auto it = j.find(name);
        if (it == j.end())
            return;
        std::string v;
        if (one_of(*it, names, v)) {
            dst = v;
            r.have |= 1ull << bit;
        } else {
            r.dropped++;
        }
    }

    const nlohmann::json& j;
    uat978_record& r;
};

}

/* A parsed JSON value to a record: status::ok with r filled, or status::rejected_address (no valid
 * address or qualifier: r says nothing). A value that is not an object is rejected_address here;
 * uat978_parse_text() makes it rejected_json first. */
inline status uat978_parse(const nlohmann::json& j, uat978_record& r) {
    r = uat978_record();

    if (!j.is_object())
        return status::rejected_address;

    // The identity: an address of exactly 6 hex digits and its qualifier, 0-7
    auto a = j.find("address");
    if (a == j.end() || !a->is_string())
        return status::rejected_address;
    const auto& as = a->get_ref<const std::string&>();
    if (as.size() != 6)
        return status::rejected_address;
    std::string addr;
    for (char c : as) {
        if (!detail::hex_digit(c))
            return status::rejected_address;
        addr += (char) ((c >= 'A' && c <= 'F') ? c - 'A' + 'a' : c);
    }
    auto qi = j.find("address_qualifier");
    int q;
    if (qi == j.end() || !detail::int_in(*qi, 0, 7, q))
        return status::rejected_address;

    r.address = addr;
    r.address_n = (uint32_t) std::stoul(addr, nullptr, 16);
    r.qualifier = (uint8_t) q;

    detail::fields f(j, r);

    // Made from the qualifier; a record that says otherwise loses the field, and it is counted
    auto at = j.find("address_type");
    if (at != j.end() && !(at->is_string() &&
                at->get_ref<const std::string&>() == uat_address_type(r.qualifier)))
        r.dropped++;
    auto ic = j.find("icao");
    if (ic != j.end() && !(ic->is_boolean() && ic->get<bool>() == uat_is_icao(r.qualifier)))
        r.dropped++;
    // relay and emitter_category_code are made from the qualifier and the category, and the
    // record's own are not looked at

    auto fq = j.find("freq_khz");
    if (fq != j.end()) {
        int v;
        if (!detail::int_in(*fq, 978000, 978000, v))
            r.dropped++;
    }

    f.int_field("payload_type", 0, 31, r.payload_type, have_payload_type);
    f.int_field("rs_errors", 0, 7, r.rs_errors, have_rs_errors);

    // The position: both, finite, in range, and not both 0 (which no aircraft sends); one alone
    // or a bad pair is one dropped field
    auto la = j.find("lat"), lo = j.find("lon");
    if (la != j.end() || lo != j.end()) {
        double lat, lon;
        if (la != j.end() && lo != j.end() && detail::num_in(*la, -90, 90, lat) &&
                detail::num_in(*lo, -180, 180, lon) && !(lat == 0 && lon == 0)) {
            r.lat = lat;
            r.lon = lon;
            r.have |= 1ull << have_position;
        } else {
            r.dropped++;
        }
    }

    f.int_field("nic", 0, 15, r.nic, have_nic);
    f.int_field("alt_baro_ft", -1000, 101350, r.alt_baro_ft, have_alt_baro_ft);
    f.int_field("alt_geo_ft", -1000, 101350, r.alt_geo_ft, have_alt_geo_ft);
    f.enum_field("airground", { "airborne_subsonic", "airborne_supersonic", "ground", "reserved" },
            r.airground, have_airground);
    f.int_field("ns_vel_kt", -4096, 4096, r.ns_vel_kt, have_ns_vel_kt);
    f.int_field("ew_vel_kt", -4096, 4096, r.ew_vel_kt, have_ew_vel_kt);
    f.int_field("gs_kt", 0, 6000, r.gs_kt, have_gs_kt);
    f.int_field("track_deg", 0, 359, r.track_deg, have_track_deg);
    f.int_field("heading_deg", 0, 359, r.heading_deg, have_heading_deg);
    f.enum_field("heading_ref", { "magnetic", "true" }, r.heading_ref, have_heading_ref);
    f.int_field("vert_rate_fpm", -32768, 32768, r.vert_rate_fpm, have_vert_rate_fpm);
    f.enum_field("vert_rate_src", { "baro", "geo" }, r.vert_rate_src, have_vert_rate_src);
    f.num_field("length_m", 0, 100, r.length_m, have_length_m);
    f.num_field("width_m", 0, 100, r.width_m, have_width_m);
    f.bool_field("position_offset", r.position_offset, have_position_offset);
    f.int_field("tisb_site_id", 0, 15, r.tisb_site_id, have_tisb_site_id);
    f.bool_field("utc_coupled", r.utc_coupled, have_utc_coupled);
    f.int_field("emitter_category", 0, 39, r.emitter_category, have_emitter_category);

    // Up to 8 of 0-9, A-Z and space (the ICAO aircraft identification set; uat978.md,
    // 2026-11-24: never '.'), right-trimmed; nothing left is no call sign
    auto cs = j.find("callsign");
    if (cs != j.end()) {
        bool ok = cs->is_string();
        std::string s;
        if (ok) {
            s = cs->get<std::string>();
            ok = !s.empty() && s.size() <= 8;
            for (char c : s)
                ok = ok && ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || c == ' ');
        }
        if (!ok) {
            r.dropped++;
        } else {
            auto e = s.find_last_not_of(' ');
            if (e != std::string::npos) {
                r.callsign = s.substr(0, e + 1);
                r.have |= 1ull << have_callsign;
            }
        }
    }

    auto sq = j.find("squawk");
    if (sq != j.end()) {
        bool ok = sq->is_string() && sq->get_ref<const std::string&>().size() == 4;
        if (ok)
            for (char c : sq->get_ref<const std::string&>())
                ok = ok && c >= '0' && c <= '7';
        if (ok) {
            r.squawk = sq->get<std::string>();
            r.have |= 1ull << have_squawk;
        } else {
            r.dropped++;
        }
    }

    f.int_field("emergency", 0, 7, r.emergency, have_emergency);
    f.int_field("uat_version", 0, 7, r.uat_version, have_uat_version);
    f.int_field("sil", 0, 3, r.sil, have_sil);
    f.int_field("transmit_mso", 0, 63, r.transmit_mso, have_transmit_mso);
    f.int_field("nac_p", 0, 15, r.nac_p, have_nac_p);
    f.int_field("nac_v", 0, 7, r.nac_v, have_nac_v);
    f.int_field("nic_baro", 0, 1, r.nic_baro, have_nic_baro);
    f.bool_field("cdti", r.cdti, have_cdti);
    f.bool_field("acas", r.acas, have_acas);
    f.bool_field("acas_ra_active", r.acas_ra_active, have_acas_ra_active);
    f.bool_field("ident", r.ident, have_ident);
    f.bool_field("atc_services", r.atc_services, have_atc_services);
    f.enum_field("ms_heading_ref", { "true", "magnetic" }, r.ms_heading_ref, have_ms_heading_ref);
    f.int_field("alt_secondary_baro_ft", -1000, 101350, r.alt_secondary_baro_ft,
            have_alt_secondary_baro_ft);
    f.int_field("alt_secondary_geo_ft", -1000, 101350, r.alt_secondary_geo_ft,
            have_alt_secondary_geo_ft);
    // In a version 2+ frame (DO-282B): UAT IN and 1090ES IN; cdti and ms_heading_ref are then
    // absent, being DO-282A's (versions 0-1). Neither is checked against uat_version: each field
    // is taken when the record has it.
    f.bool_field("uat_in", r.uat_in, have_uat_in);
    f.bool_field("es_in", r.es_in, have_es_in);

    return status::ok;
}

/* A JSON block's text to a record: rejected_json when it is longer than max_json, does not parse
 * (NaN, Infinity and a number too large for a double, 1e999, do not), or is not an object */
inline status uat978_parse_text(const std::string& text, uat978_record& r) {
    r = uat978_record();

    if (text.size() > max_json)
        return status::rejected_json;

    nlohmann::json j;
    try {
        j = nlohmann::json::parse(text);
    } catch (const std::exception&) {
        return status::rejected_json;
    }
    if (!j.is_object())
        return status::rejected_json;

    try {
        return uat978_parse(j, r);
    } catch (const std::exception&) {
        r = uat978_record();
        return status::rejected_json;
    }
}

/* The position a record gives Kismet: degrees, metres (the barometric altitude first, else the
 * geometric one, 0 for none), km/h (ground speed) and degrees (the track, else the heading) */
struct position {
    double lat = 0, lon = 0, alt_m = 0, speed_kmh = 0, heading = 0;
    bool has_alt = false;
};

inline std::optional<position> uat978_position(const uat978_record& r) {
    if (!r.has(have_position))
        return std::nullopt;
    position p;
    p.lat = *r.lat;
    p.lon = *r.lon;
    if (r.alt_baro_ft) {
        p.alt_m = *r.alt_baro_ft * 0.3048;
        p.has_alt = true;
    } else if (r.alt_geo_ft) {
        p.alt_m = *r.alt_geo_ft * 0.3048;
        p.has_alt = true;
    }
    if (r.gs_kt)
        p.speed_kmh = *r.gs_kt * 1.852;
    if (r.track_deg)
        p.heading = *r.track_deg;
    else if (r.heading_deg)
        p.heading = *r.heading_deg;
    return p;
}

}

#endif
