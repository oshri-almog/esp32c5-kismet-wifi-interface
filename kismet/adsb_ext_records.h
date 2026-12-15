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
 * over an rtladsb source; its contract is the app's docs, "the uat978 JSON contract"). The second
 * half of the file has the parsers of the other links' records -- vdl2, acars, hfdl, hfdl_gs,
 * adsl, ogn, flarm, satcom (Inmarsat Aero and Iridium), iridium_sat and iridium_activity -- and the
 * run-time registration -> ICAO address map, the neighbouring-channel copy filter and the
 * registration/address pairing check the extension uses with them.
 *
 * A record is taken as the contract has it, and no further: an int field takes a JSON integer
 * only (8.0 is not one), a number field any finite number, a bool field a bool and a string
 * field a string, each in its range or charset. A field that is not is dropped, and counted, and
 * the rest of the record is used; only the address and its qualifier, the record's identity,
 * reject a whole record. Fields the contract does not have are ignored. The address type, the
 * ICAO flag, the relay and the emitter category's code are made from the qualifier and the
 * category, never taken from the record. (The FLARM-band, satcom and Iridium contracts are
 * stricter, and take a record whole or not at all: see their parsers.) */

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <initializer_list>
#include <iterator>
#include <list>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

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
    // The other links' records (vdl2, acars, hfdl, adsl, ogn, flarm, satcom): each a row of the
    // extension's type table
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
    ns_flarm = 0x21,               // FLARM IDs that are no ICAO address; sub 1 random, 3 anonymous
    ns_ogn = 0x22,                 // OGN tracker IDs; sub 1 random
    ns_adsl = 0x23,                // ADS-L addresses that are no ICAO address (subs: adsl_sub())
    ns_registration = 0x31,        // registrations (ACARS, Iridium, ...), hashed to 24 bits
    ns_datalink = 0x41,            // datalink addresses that are no ICAO address: sub 0 VDL2,
                                   // sub 1 HFDL link ids (ns_datalink_hfdl_sub)
    ns_hfdl_gs = 0x51,             // HFDL ground stations, by their id: not aircraft
};

// The sub-namespace of ns_datalink for HFDL link ids, apart from VDL2's non-ICAO addresses (0)
inline constexpr uint8_t ns_datalink_hfdl_sub = 1;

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

/* rejected_rule: a record of a contract that takes a record whole or not at all (adsl, ogn, flarm,
 * satcom, iridium_sat, iridium_activity) that breaks one of its rules: a field it does not have,
 * a field of the wrong type or out of range, a field missing, or two that disagree */
enum class status { ok, rejected_json, rejected_address, rejected_rule };

inline const char *status_name(status s) {
    switch (s) {
        case status::ok: return "ok";
        case status::rejected_json: return "rejected_json";
        case status::rejected_rule: return "rejected_rule";
        default: return "rejected_address";
    }
}

/* The JSON block that replaces one of these types' blocks (uat978's too) in a packet the
 * extension or the IRIDIUM phy does not take, one in error, filtered or a duplicate: Kismet's
 * kismetdb logger may log such a packet's block all the same, and it may hold what must never be
 * stored. Only why it was not taken is kept. */
inline std::string untaken_block(bool error, bool filtered) {
    return error ? "{\"refused\":\"error\"}" :
        filtered ? "{\"refused\":\"filtered\"}" : "{\"refused\":\"duplicate\"}";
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

/* The block the kismetdb logs of a uat978 record that was taken: the record as it was taken, its
 * address (lowercase) and qualifier and every field the parser kept, never a field of no contract
 * nor one it dropped. The fields made from the qualifier (address_type, icao, relay,
 * emitter_category_code) are left out; freq_khz is kept when the record had it right. */
inline nlohmann::json uat978_kept(const nlohmann::json& j, const uat978_record& r) {
    nlohmann::json k = nlohmann::json::object();
    k["address"] = r.address;
    k["address_qualifier"] = r.qualifier;
    if (j.is_object()) {
        auto fq = j.find("freq_khz");
        int v;
        if (fq != j.end() && detail::int_in(*fq, 978000, 978000, v))
            k["freq_khz"] = v;
    }
    auto put = [&](const char *name, const auto& o) {
        if (o)
            k[name] = *o;
    };
    put("payload_type", r.payload_type);
    put("rs_errors", r.rs_errors);
    if (r.has(have_position) && r.lat && r.lon) {
        k["lat"] = *r.lat;
        k["lon"] = *r.lon;
    }
    put("nic", r.nic);
    put("alt_baro_ft", r.alt_baro_ft);
    put("alt_geo_ft", r.alt_geo_ft);
    put("airground", r.airground);
    put("ns_vel_kt", r.ns_vel_kt);
    put("ew_vel_kt", r.ew_vel_kt);
    put("gs_kt", r.gs_kt);
    put("track_deg", r.track_deg);
    put("heading_deg", r.heading_deg);
    put("heading_ref", r.heading_ref);
    put("vert_rate_fpm", r.vert_rate_fpm);
    put("vert_rate_src", r.vert_rate_src);
    put("length_m", r.length_m);
    put("width_m", r.width_m);
    put("position_offset", r.position_offset);
    put("tisb_site_id", r.tisb_site_id);
    put("utc_coupled", r.utc_coupled);
    put("emitter_category", r.emitter_category);
    put("callsign", r.callsign);
    put("squawk", r.squawk);
    put("emergency", r.emergency);
    put("uat_version", r.uat_version);
    put("sil", r.sil);
    put("transmit_mso", r.transmit_mso);
    put("nac_p", r.nac_p);
    put("nac_v", r.nac_v);
    put("nic_baro", r.nic_baro);
    put("cdti", r.cdti);
    put("acas", r.acas);
    put("acas_ra_active", r.acas_ra_active);
    put("ident", r.ident);
    put("atc_services", r.atc_services);
    put("ms_heading_ref", r.ms_heading_ref);
    put("alt_secondary_baro_ft", r.alt_secondary_baro_ft);
    put("alt_secondary_geo_ft", r.alt_secondary_geo_ft);
    put("uat_in", r.uat_in);
    put("es_in", r.es_in);
    return k;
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

/* =============================================================================================
 * The other links (2026-12): the records of the Android app's VDL2, VHF ACARS, HFDL, FLARM/OGN/
 * ADS-L, Inmarsat Aero and Iridium presets, each by its contract (the app's tracks' contract.md):
 *
 *     vdl2, acars        aircraft datalink, VHF            lenient: a bad field is dropped
 *     hfdl, hfdl_gs      HFDL aircraft and ground stations lenient, but a required field refuses
 *     adsl, ogn, flarm   the FLARM band                    strict: whole or not at all
 *     satcom             Inmarsat Aero ("link":"aero") and Iridium ("link":"iridium") ACARS: strict
 *     iridium_sat,       an Iridium satellite and the receiver's Iridium activity (the IRIDIUM
 *     iridium_activity   phy, phy_iridium.h): strict
 *
 * Lenient records follow uat978's rules (above): a field of the wrong type, range or charset is
 * dropped and counted, a bad identity refuses the record, a field the contract does not have is
 * ignored and never kept. The strict contracts refuse the whole record for any of those, a field
 * they do not have included: such a field may carry what must never be stored (message text,
 * CPDLC, voice, a handset's identity). Either way nothing but the contract's fields that passed is
 * ever kept: each parser builds "kept", the record as it was taken, which the extension logs in
 * place of what came (phy_adsb_ext.cc), and a refused record keeps nothing.
 *
 * Every record of these types is read by parse_text(): over max_json bytes, not JSON, not an
 * object, or with a name twice in one object (JSON readers differ on which value wins) is
 * rejected_json. */

/* ---------------------------------------------------------------------------------------------
 * Registrations: an ACARS address with its padding dots taken off. A registration of 1-7 of
 * A-Z 0-9 and '-', the first not '-'. Its key, for the device and the registration -> ICAO map,
 * is the registration without its '-' (G-ABCD and GABCD are one aircraft: the Iridium contract's
 * normalisation; the VDL2/ACARS contract hashes the text as sent, which is the same for every
 * registration without a '-', all of its test vectors included). */

inline bool registration_char(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-';
}

inline bool registration_valid(const std::string& s) {
    if (s.empty() || s.size() > 7 || s[0] == '-')
        return false;
    for (char c : s)
        if (!registration_char(c))
            return false;
    return true;
}

inline std::string registration_key(const std::string& s) {
    std::string k;
    for (char c : s)
        if (c != '-' && c != '.' && c != ' ')
            k += c;
    return k;
}

inline uint32_t fnv1a32(const std::string& s) {
    uint32_t h = 0x811c9dc5;
    for (unsigned char c : s)
        h = (h ^ c) * 0x01000193u;
    return h;
}

/* A registration key's 24 bits for ns_registration: FNV-1a 32 folded, (h >> 24) ^ (h & 0xFFFFFF).
 * TEST01 -> 808476, the contracts' vector */
inline uint32_t registration_hash24(const std::string& key) {
    uint32_t h = fnv1a32(key);
    return (h >> 24) ^ (h & 0xFFFFFF);
}

/* A US registration's ICAO address: the FAA assigns the block a00001-adf7c7 to the N-numbers in
 * order (N1, N1A, N1AA, N1AB, ... N99999), so that each N-number has exactly one address. The key
 * is the registration without '-' ("N12345", "N1A"); nullopt for one that is no N-number (1-5
 * characters after the N, the first a digit 1-9, at most two letters, last, none of them I or O).
 * Checked against every US row of Kismet's ICAO database: 318 110 of 318 110 agree. */
inline std::optional<uint32_t> n_number_icao(const std::string& key) {
    static const char letters[] = "ABCDEFGHJKLMNPQRSTUVWXYZ";
    auto letter = [](char c) -> int {
        const char *p = std::strchr(letters, c);
        return (c != 0 && p != nullptr) ? (int) (p - letters) : -1;
    };
    if (key.size() < 2 || key.size() > 6 || key[0] != 'N')
        return std::nullopt;
    std::string n = key.substr(1);
    if (n[0] < '1' || n[0] > '9')
        return std::nullopt;
    size_t digits = 0;
    while (digits < n.size() && n[digits] >= '0' && n[digits] <= '9')
        digits++;
    size_t nletters = n.size() - digits;
    if (nletters > 2 || (nletters == 2 && digits > 3))
        return std::nullopt;
    for (size_t i = digits; i < n.size(); i++)
        if (letter(n[i]) < 0)
            return std::nullopt;

    const uint32_t suffix_size = 1 + 24 * (1 + 24);       // 601
    const uint32_t bucket4 = 1 + 24 + 10;                 // 35
    const uint32_t bucket3 = 10 * bucket4 + suffix_size;  // 951
    const uint32_t bucket2 = 10 * bucket3 + suffix_size;  // 10111
    const uint32_t bucket1 = 10 * bucket2 + suffix_size;  // 101711
    auto suffix = [&](size_t at) -> uint32_t {
        uint32_t c = (24 + 1) * (uint32_t) letter(n[at]) + 1;
        if (at + 1 < n.size())
            c += (uint32_t) letter(n[at + 1]) + 1;
        return c;
    };

    uint32_t out = 0xa00001 + (uint32_t) (n[0] - '1') * bucket1;
    const uint32_t buckets[3] = { bucket2, bucket3, bucket4 };
    for (size_t i = 1; i < 4; i++) {
        if (i >= n.size())
            return out;
        if (letter(n[i]) >= 0)
            return out + suffix(i);
        out += suffix_size + (uint32_t) (n[i] - '0') * buckets[i - 1];
    }
    if (n.size() == 4)
        return out;
    int l = letter(n[4]);
    return out + 1 + (l >= 0 ? (uint32_t) l : 24 + (uint32_t) (n[4] - '0'));
}

/* Kismet's ICAO database the other way round, for the registrations outside the US block (an
 * N-number's address is n_number_icao()'s, whatever the database says): the addresses it lists
 * each registration under. Without it a pair (R, Y) would pass whenever the database has no
 * registration for Y, although it lists R under another address X: one VDL2 or Aero frame could
 * then point R's ACARS and Iridium blocks at Y's device for as long as the map keeps the pair.
 * Kept as the FNV-1a 32 hash of each registration key with its address, sorted: 8 bytes a
 * registration (some 35 000 in the database Kismet ships, under 300 kB). Two registrations of
 * one hash look like one, which can only withhold a pair, never let one through. Filled once at
 * start-up, then only read: no lock. */
class registration_index {
public:
    enum class listed {
        no,             // the database does not list the registration
        here,           // it lists it under this address (among others, maybe)
        elsewhere,      // it lists it, under other addresses only
    };

    // A registration key (registration_key()) and the address the database lists it under
    void add(const std::string& key, uint32_t icao) {
        if (!key.empty())
            v.emplace_back(fnv1a32(key), icao);
    }

    /* One line of the database file, "<address hex>\t<registration>\t<type>\t...": false when
     * it adds nothing (a comment, a US address, no registration, one no record could carry) */
    bool add_line(const char *line) {
        char *end = nullptr;
        unsigned long a = std::strtoul(line, &end, 16);
        if (end == line || *end != '\t' || a == 0 || a > 0xFFFFFF || (a >= 0xa00001 && a <= 0xadf7c7))
            return false;
        const char *r = end + 1;
        size_t n = std::strcspn(r, "\t\r\n");
        std::string key;
        for (size_t i = 0; i < n; i++) {
            char c = r[i];
            if (c >= 'a' && c <= 'z')
                c = (char) (c - 'a' + 'A');
            if (c == '"' || c == '-' || c == '.' || c == ' ')
                continue;
            if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')))
                return false;
            key += c;
        }
        if (key.empty() || key.size() > 7)
            return false;
        add(key, (uint32_t) a);
        return true;
    }

    // After the last add: sorted, each pair once
    void finish() {
        std::sort(v.begin(), v.end());
        v.erase(std::unique(v.begin(), v.end()), v.end());
        v.shrink_to_fit();
    }

    listed find(const std::string& key, uint32_t icao) const {
        uint32_t h = fnv1a32(key);
        auto i = std::lower_bound(v.begin(), v.end(), std::make_pair(h, (uint32_t) 0));
        if (i == v.end() || i->first != h)
            return listed::no;
        for (; i != v.end() && i->first == h; ++i)
            if (i->second == icao)
                return listed::here;
        return listed::elsewhere;
    }

    size_t size() const {
        return v.size();
    }

private:
    std::vector<std::pair<uint32_t, uint32_t>> v;
};

/* Whether a registration and an ICAO address may be shown together and learned as a pair. A US
 * aircraft in the FAA's privacy ICAO address programme (PIA) flies an address that is not its
 * N-number's: a datalink frame that carries both would link the two, which the programme is there
 * to prevent. So not when the registration is an N-number of another address, nor when the address
 * is in the US block and the registration is not its N-number, nor when Kismet's ICAO database
 * (db_regid: its registration for the address, "" when it has none) names another registration,
 * nor when the database lists the registration under other addresses only (index, when given). */
inline bool registration_pair_plausible(const std::string& key, uint32_t icao,
        const std::string& db_regid, const registration_index *index = nullptr) {
    auto n = n_number_icao(key);
    if (n && *n != icao)
        return false;
    if (icao >= 0xa00001 && icao <= 0xadf7c7 && !n)
        return false;
    if (!db_regid.empty()) {
        // The database lists US registrations without their N
        std::string db = registration_key(db_regid);
        if (icao >= 0xa00001 && icao <= 0xadf7c7 && (db.empty() || db[0] != 'N'))
            db = "N" + db;
        if (db != key)
            return false;
    }
    if (index != nullptr && index->find(key, icao) == registration_index::listed::elsewhere)
        return false;
    return true;
}

/* The run-time registration -> ICAO address map: pairs learned from records that carry both (a
 * VDL2 frame's AVLC address and the registration of the ACARS message in it; an Inmarsat Aero
 * message's AES ID and registration; an HFDL PDU's, when it carries the address itself), so that
 * records keyed by registration alone (VHF ACARS, Iridium) go on the aircraft's ICAO device. In
 * memory only, never published: a pair comes from a radio message anyone can send. At most cap
 * pairs (the least recently confirmed goes first; 0: no map at all), each forgotten expiry_s after
 * it was last confirmed. A registration learned with another address takes the newer one. The
 * pairs are kept in the order they were last confirmed, so that learning one is O(1) however large
 * cap is. Not thread-safe: the extension holds a mutex of its own. */
class registration_map {
public:
    enum class learned { added, refreshed, changed, off };

    registration_map(size_t cap = 4096, int64_t expiry_s = 21600) : cap(cap), expiry_s(expiry_s) { }

    void configure(size_t c, int64_t e) {
        cap = c;
        expiry_s = e;
        m.clear();
        order.clear();
    }

    learned learn(const std::string& key, uint32_t icao, int64_t now_s) {
        if (cap == 0 || key.empty())
            return learned::off;
        auto i = m.find(key);
        if (i != m.end()) {
            bool same = i->second.icao == icao;
            i->second.icao = icao;
            if (now_s > i->second.last_s)
                i->second.last_s = now_s;
            order.splice(order.end(), order, i->second.at);
            return same ? learned::refreshed : learned::changed;
        }
        // The least recently confirmed first: those expired, then one more if the map is full
        while (!order.empty() && expired(m.find(order.front())->second, now_s)) {
            m.erase(order.front());
            order.pop_front();
        }
        if (m.size() >= cap) {
            m.erase(order.front());
            order.pop_front();
        }
        order.push_back(key);
        m[key] = { icao, now_s, std::prev(order.end()) };
        return learned::added;
    }

    std::optional<uint32_t> find(const std::string& key, int64_t now_s) {
        auto i = m.find(key);
        if (i == m.end())
            return std::nullopt;
        if (expired(i->second, now_s)) {
            order.erase(i->second.at);
            m.erase(i);
            return std::nullopt;
        }
        return i->second.icao;
    }

    size_t size() const {
        return m.size();
    }

private:
    struct entry {
        uint32_t icao;
        int64_t last_s;
        std::list<std::string>::iterator at;    // its place in order
    };

    bool expired(const entry& e, int64_t now_s) const {
        return expiry_s > 0 && now_s - e.last_s > expiry_s;
    }

    std::unordered_map<std::string, entry> m;
    std::list<std::string> order;               // the keys, least recently confirmed first
    size_t cap;
    int64_t expiry_s;
};

/* Copies on a neighbouring channel: acarsdec and dumpvdl2 let a strong signal through to their
 * other channels, 21-50 dB down, and decode it there too: the same frame, another freq_khz. Of
 * the records of one key (the same identity and frame) whose reception times are within window_ms
 * of each other the strongest is the frame, the others copies, whatever the level difference:
 * check() says "copy" for a record no stronger than one before it ("first" for a new one), and
 * "stronger" for one stronger than the one before, which was the copy, with that one's frequency.
 * At most max_keys keys; those older than twice the window are dropped first. Not thread-safe. */
class copy_filter {
public:
    enum class verdict { first, copy, stronger };

    struct result {
        verdict v = verdict::first;
        uint32_t earlier_freq_khz = 0;
    };

    static constexpr int64_t window_ms = 1000;
    static constexpr size_t max_keys = 4096;

    result check(const std::string& key, int64_t rx_ms, double level, uint32_t freq_khz) {
        result r;
        if (rx_ms > newest)
            newest = rx_ms;
        auto i = m.find(key);
        if (i != m.end() && std::llabs(rx_ms - i->second.rx_ms) <= window_ms) {
            if (level <= i->second.level) {
                r.v = verdict::copy;
                return r;
            }
            r.v = verdict::stronger;
            r.earlier_freq_khz = i->second.freq_khz;
            i->second = { rx_ms, level, freq_khz };
            return r;
        }
        if (m.size() >= max_keys) {
            for (auto e = m.begin(); e != m.end(); )
                e = e->second.rx_ms < newest - 2 * window_ms ? m.erase(e) : std::next(e);
            if (m.size() >= max_keys)
                m.clear();
        }
        m[key] = { rx_ms, level, freq_khz };
        return r;
    }

    size_t size() const {
        return m.size();
    }

private:
    struct entry {
        int64_t rx_ms;
        double level;
        uint32_t freq_khz;
    };
    std::unordered_map<std::string, entry> m;
    int64_t newest = 0;
};

/* ---------------------------------------------------------------------------------------------
 * Reading a record */

namespace detail {

inline bool printable(char c) {
    return c >= 0x20 && c <= 0x7e;
}

/* A string of 6 hex digits (lower_only: lowercase only) -> its value and lowercase text */
inline bool hex6(const nlohmann::json& v, bool lower_only, uint32_t& out, std::string& text) {
    if (!v.is_string())
        return false;
    const auto& s = v.get_ref<const std::string&>();
    if (s.size() != 6)
        return false;
    std::string t;
    for (char c : s) {
        if (!hex_digit(c) || (lower_only && c >= 'A' && c <= 'F'))
            return false;
        t += (char) ((c >= 'A' && c <= 'F') ? c - 'A' + 'a' : c);
    }
    out = (uint32_t) std::stoul(t, nullptr, 16);
    text = t;
    return true;
}

/* "YYYY-MM-DDTHH:MM:SSZ" -> Unix seconds */
inline std::optional<int64_t> iso_utc(const std::string& s) {
    if (s.size() != 20 || s[4] != '-' || s[7] != '-' || s[10] != 'T' || s[13] != ':' ||
            s[16] != ':' || s[19] != 'Z')
        return std::nullopt;
    for (int i : { 0, 1, 2, 3, 5, 6, 8, 9, 11, 12, 14, 15, 17, 18 })
        if (s[i] < '0' || s[i] > '9')
            return std::nullopt;
    auto num = [&s](int at, int n) {
        int v = 0;
        for (int i = 0; i < n; i++)
            v = v * 10 + (s[at + i] - '0');
        return v;
    };
    int y = num(0, 4), mo = num(5, 2), d = num(8, 2), h = num(11, 2), mi = num(14, 2),
        se = num(17, 2);
    static const int mdays[12] = { 31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (y < 1970 || mo < 1 || mo > 12 || d < 1 || d > mdays[mo - 1] || h > 23 || mi > 59 || se > 59)
        return std::nullopt;
    bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    if (mo == 2 && d == 29 && !leap)
        return std::nullopt;
    // Howard Hinnant's days_from_civil
    int yy = y - (mo <= 2);
    int era = yy / 400;
    int yoe = yy - era * 400;
    int doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    int64_t days = (int64_t) era * 146097 + doe - 719468;
    return days * 86400 + h * 3600 + mi * 60 + se;
}

/* The fields of one record, read one by one into "kept" (the record as it is taken), each bad one
 * counted in dropped. Each reader returns whether the field was taken; an absent field is not and
 * counts nothing, one present where it may not be (allowed false) is dropped. */
class reader {
public:
    reader(const nlohmann::json& j, nlohmann::json& kept, unsigned int& dropped) :
        j(j), kept(kept), dropped(dropped) { }

    bool present(const char *name) const {
        return j.find(name) != j.end();
    }

    bool integer(const char *name, int64_t lo, int64_t hi, int64_t& out, bool allowed = true) {
        auto it = j.find(name);
        if (it == j.end())
            return false;
        if (allowed) {
            if (it->is_number_unsigned()) {
                uint64_t u = it->get<uint64_t>();
                if (hi >= 0 && u <= (uint64_t) hi && (lo <= 0 || u >= (uint64_t) lo)) {
                    out = (int64_t) u;
                    kept[name] = *it;
                    return true;
                }
            } else if (it->is_number_integer()) {
                int64_t s = it->get<int64_t>();
                if (s >= lo && s <= hi) {
                    out = s;
                    kept[name] = *it;
                    return true;
                }
            }
        }
        dropped++;
        return false;
    }

    bool integer(const char *name, int64_t lo, int64_t hi, int& out, bool allowed = true) {
        int64_t v;
        if (!integer(name, lo, hi, v, allowed))
            return false;
        out = (int) v;
        return true;
    }

    bool one_of_ints(const char *name, std::initializer_list<int> values, int& out,
            bool allowed = true) {
        auto it = j.find(name);
        if (it == j.end())
            return false;
        if (allowed && it->is_number_integer()) {
            int64_t v = it->get<int64_t>();
            for (int x : values) {
                if (v == x) {
                    out = x;
                    kept[name] = *it;
                    return true;
                }
            }
        }
        dropped++;
        return false;
    }

    bool number(const char *name, double lo, double hi, double& out, bool allowed = true) {
        auto it = j.find(name);
        if (it == j.end())
            return false;
        double v;
        if (allowed && num_in(*it, lo, hi, v)) {
            out = v;
            kept[name] = *it;
            return true;
        }
        dropped++;
        return false;
    }

    bool boolean(const char *name, bool& out, bool allowed = true) {
        auto it = j.find(name);
        if (it == j.end())
            return false;
        if (allowed && it->is_boolean()) {
            out = it->get<bool>();
            kept[name] = out;
            return true;
        }
        dropped++;
        return false;
    }

    bool one_of(const char *name, std::initializer_list<const char *> names, std::string& out,
            bool allowed = true) {
        auto it = j.find(name);
        if (it == j.end())
            return false;
        std::string v;
        if (allowed && detail::one_of(*it, names, v)) {
            out = v;
            kept[name] = v;
            return true;
        }
        dropped++;
        return false;
    }

    /* A string of min-max characters each ok(c), the first also first(c) when given */
    bool text(const char *name, size_t min, size_t max, bool (*ok)(char), std::string& out,
            bool allowed = true, bool (*first)(char) = nullptr) {
        auto it = j.find(name);
        if (it == j.end())
            return false;
        if (allowed && it->is_string()) {
            const auto& s = it->get_ref<const std::string&>();
            bool good = s.size() >= min && s.size() <= max && (first == nullptr || first(s[0]));
            for (size_t i = 0; good && i < s.size(); i++)
                good = ok(s[i]);
            if (good) {
                out = s;
                kept[name] = s;
                return true;
            }
        }
        dropped++;
        return false;
    }

    bool hex(const char *name, bool lower_only, uint32_t& out, std::string& text_out,
            bool allowed = true) {
        auto it = j.find(name);
        if (it == j.end())
            return false;
        if (allowed && hex6(*it, lower_only, out, text_out)) {
            kept[name] = text_out;
            return true;
        }
        dropped++;
        return false;
    }

    const nlohmann::json& j;
    nlohmann::json& kept;
    unsigned int& dropped;
};

inline bool upper_digit(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

inline bool command_char(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
        c == ' ' || c == '(' || c == ')' || c == '_';
}

inline bool xid_char(char c) {
    return upper_digit(c) || c == '_';
}

inline bool gs_name_char(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
        c == ' ' || c == '.' || c == ',' || c == '\'' || c == '(' || c == ')' || c == '-';
}

/* Inmarsat Aero's label, block id and mode set: printable ASCII but space, '"' and '\' */
inline bool aero_char(char c) {
    return c > 0x20 && c <= 0x7e && c != '"' && c != '\\';
}

}

/* A record's text -> its JSON object: rejected_json when it is over max_json bytes, does not
 * parse as strict JSON (RFC 8259: no NaN, no unquoted name, nothing after the value), is no
 * object, or has a name twice in one object */
inline status parse_json_object(const std::string& text, nlohmann::json& out) {
    out = nlohmann::json();
    if (text.size() > max_json)
        return status::rejected_json;

    std::vector<std::vector<std::string>> names;
    bool twice = false;
    nlohmann::json::parser_callback_t cb =
        [&names, &twice](int, nlohmann::json::parse_event_t ev, nlohmann::json& parsed) -> bool {
            switch (ev) {
                case nlohmann::json::parse_event_t::object_start:
                    names.emplace_back();
                    break;
                case nlohmann::json::parse_event_t::object_end:
                    if (!names.empty())
                        names.pop_back();
                    break;
                case nlohmann::json::parse_event_t::key:
                    if (!names.empty() && parsed.is_string()) {
                        const auto& k = parsed.get_ref<const std::string&>();
                        for (const auto& n : names.back())
                            if (n == k)
                                twice = true;
                        names.back().push_back(k);
                    }
                    break;
                default:
                    break;
            }
            return true;
        };
    try {
        out = nlohmann::json::parse(text, cb);
    } catch (const std::exception&) {
        out = nlohmann::json();
        return status::rejected_json;
    }
    if (twice || !out.is_object()) {
        out = nlohmann::json();
        return status::rejected_json;
    }
    return status::ok;
}

/* ---------------------------------------------------------------------------------------------
 * The datalink records: vdl2, acars, hfdl, satcom. Each is an aircraft, of the class "datalink":
 * a position one carries is the aircraft's own report, minutes old at worst, and goes to a
 * sub-record of its own, never to the device's location. */

/* A datalink position: where the aircraft said it was, and when */
struct datalink_position {
    double lat = 0, lon = 0;
    std::optional<int> alt_ft;
    std::optional<double> accuracy_nm;
    std::string source;         // xid, adsc, performance_data, frequency_data
    int64_t time_ms = 0;        // when the aircraft was there: its own time, else rx_time_ms (0: none)
    bool own_time = false;      // time_ms is the report's own
};

/* The bits of a datalink record's "have": its numbers and flags that were given (strings are
 * empty when not) */
enum : unsigned int {
    dl_have_level = 0, dl_have_noise, dl_have_snr, dl_have_skew, dl_have_ebno, dl_have_fec,
    dl_have_errors, dl_have_gs_id, dl_have_ac_id, dl_have_bit_rate, dl_have_assigned_ac_id,
    dl_have_ges, dl_have_bps, dl_have_airborne, dl_have_more, dl_have_has_text, dl_have_rx_time,
    dl_have_count
};

struct datalink_record {
    uint32_t via = 0;
    // The key: an ICAO address (icao_to_mac), or address in namespace ns, sub
    bool icao = false;
    uint32_t address = 0;
    uint8_t ns = 0, sub = 0;
    const char *ns_name = "icao";
    const char *name_word = "";     // the first word of a non-ICAO device's name ("" none)
    std::string address_text;       // the address as text: 6 hex digits
    std::string registration;       // as sent ("" none)
    std::string reg_key;            // registration_key(registration)
    bool teaches = false;           // its ICAO address and registration may be learned as a pair
    uint32_t freq_khz = 0;          // 0: none (out of range: no frequency added to the device)

    std::string direction, flight, ack, msg_label, block_id, mode, frame_type, command, xid_type,
        gs_address, gs_name, link_id, icao_source, lpdu_type, hfnpdu_type, slot, link, kind;
    bool airborne = false, more = false, has_text = false;
    int fec_octets = 0, errors = 0, gs_id = 0, ac_id = 0, bit_rate = 0, assigned_ac_id = 0,
        ges = 0, bps = 0;
    int64_t rx_time_ms = 0;
    double level_db = 0, noise_db = 0, snr_db = 0, freq_skew = 0, ebno_db = 0;
    uint64_t have = 0;
    std::optional<datalink_position> pos;

    // For the copy filter: the frame's identity ("" none: no reception time or level)
    std::string copy_key;

    nlohmann::json kept = nlohmann::json::object();
    unsigned int dropped = 0;

    bool has(unsigned int bit) const {
        return (have >> bit) & 1;
    }
};

/* An ADS-C report's time: report_ts_s seconds past the hour, in the hour that makes it the latest
 * time not after rx_ms + 60 s */
inline int64_t adsc_time_ms(double report_ts_s, int64_t rx_ms) {
    int64_t limit = rx_ms + 60000;
    int64_t t = (limit / 3600000) * 3600000 + (int64_t) std::llround(report_ts_s * 1000);
    if (t > limit)
        t -= 3600000;
    return t;
}

namespace detail {

/* The datalink_position object of a vdl2 or acars record, whole or not at all: its source one of
 * sources, lat, lon and alt_ft always, report_ts_s with adsc only, accuracy_nm when given */
inline std::optional<datalink_position> dl_position(const nlohmann::json& v,
        std::initializer_list<const char *> sources, int64_t rx_ms, nlohmann::json& kept) {
    if (!v.is_object())
        return std::nullopt;
    nlohmann::json k = nlohmann::json::object();
    unsigned int bad = 0;
    reader f(v, k, bad);
    datalink_position p;
    int64_t alt;
    double ts = 0, acc = 0;

    if (!f.one_of("source", sources, p.source) || !f.number("lat", -90, 90, p.lat) ||
            !f.number("lon", -180, 180, p.lon) || !f.integer("alt_ft", -2000, 130000, alt))
        return std::nullopt;
    p.alt_ft = (int) alt;
    bool adsc = p.source == "adsc";
    bool has_ts = f.number("report_ts_s", 0, 3599.875, ts, adsc);
    if (f.number("accuracy_nm", 0, 30, acc))
        p.accuracy_nm = acc;
    if (bad != 0)
        return std::nullopt;
    if (has_ts && rx_ms > 0) {
        p.time_ms = adsc_time_ms(ts, rx_ms);
        p.own_time = true;
    } else {
        p.time_ms = rx_ms;
    }
    kept = k;
    return p;
}

}

/* vdl2: an AVLC frame with an aircraft at one end. The key is the AVLC address: an ICAO address
 * (icao_to_mac) when "icao" is true, else, and when "icao" is anything else, a datalink address of
 * its own (ns_datalink, sub 0), never looked up in the ICAO database. */
inline status vdl2_parse(const nlohmann::json& j, datalink_record& r) {
    r = datalink_record();
    if (!j.is_object())
        return status::rejected_json;

    auto a = j.find("address");
    if (a == j.end() || !detail::hex6(*a, true, r.address, r.address_text) || r.address == 0) {
        r = datalink_record();
        return status::rejected_address;
    }
    r.kept["address"] = r.address_text;
    r.via = via_vdl2;

    detail::reader f(j, r.kept, r.dropped);
    bool icao = false;
    f.boolean("icao", icao);
    r.icao = icao;
    if (!icao) {
        r.ns = ns_datalink;
        r.sub = 0;
        r.ns_name = "datalink";
        r.name_word = "VDL2";
    }

    f.one_of("direction", { "air_to_ground", "ground_to_air", "air_to_air", "air_to_all" },
            r.direction);
    bool from_ac = r.direction.rfind("air_to_", 0) == 0;
    if (f.boolean("airborne", r.airborne, from_ac))
        r.have |= 1ull << dl_have_airborne;
    uint32_t gs;
    f.hex("gs_address", true, gs, r.gs_address);
    int fq;
    if (f.integer("freq_khz", 118000, 137000, fq))
        r.freq_khz = (uint32_t) fq;
    if (f.integer("rx_time_ms", 0, (int64_t) 1 << 53, r.rx_time_ms))
        r.have |= 1ull << dl_have_rx_time;
    if (f.number("sig_level_db", -150, 30, r.level_db))
        r.have |= 1ull << dl_have_level;
    if (f.number("noise_level_db", -150, 30, r.noise_db))
        r.have |= 1ull << dl_have_noise;
    if (f.number("freq_skew_ppm", -1000, 1000, r.freq_skew))
        r.have |= 1ull << dl_have_skew;
    if (f.integer("fec_octets", 0, 255, r.fec_octets))
        r.have |= 1ull << dl_have_fec;
    f.one_of("frame_type", { "I", "S", "U" }, r.frame_type);
    f.text("command", 1, 32, detail::command_char, r.command);
    f.text("xid_type", 1, 32, detail::xid_char, r.xid_type);
    if (f.text("registration", 1, 7, registration_char, r.registration, true,
                [](char c) { return c != '-'; }))
        r.reg_key = registration_key(r.registration);
    f.text("flight", 1, 6, detail::upper_digit, r.flight, from_ac);
    f.text("label", 2, 2, detail::printable, r.msg_label);
    f.text("block_id", 1, 1, detail::printable, r.block_id);
    f.text("mode", 1, 1, detail::printable, r.mode);
    if (!f.text("ack", 1, 1, detail::printable, r.ack) && r.ack.empty()) {
        // "NAK" is the one longer value (the text reader dropped it as too long: undo that)
        auto k = j.find("ack");
        if (k != j.end() && k->is_string() && k->get_ref<const std::string&>() == "NAK") {
            r.dropped--;
            r.ack = "NAK";
            r.kept["ack"] = "NAK";
        }
    }

    auto p = j.find("datalink_position");
    if (p != j.end()) {
        nlohmann::json kp;
        auto pos = from_ac ? detail::dl_position(*p, { "xid", "adsc" },
                r.has(dl_have_rx_time) ? r.rx_time_ms : 0, kp) : std::nullopt;
        if (pos) {
            r.pos = pos;
            r.kept["datalink_position"] = kp;
        } else {
            r.dropped++;
        }
    }

    r.teaches = r.icao && !r.reg_key.empty();
    if (r.has(dl_have_rx_time) && r.has(dl_have_level))
        r.copy_key = "vdl2|" + r.address_text + (r.icao ? "|i|" : "|n|") + r.direction + "|" +
            r.frame_type + "|" + (r.command.empty() ? r.msg_label : r.command) + "|" + r.block_id;
    return status::ok;
}

/* acars: a VHF ACARS block, keyed by its registration (ns_registration). Its direction is its
 * block id's (0-9 the aircraft's): a record that says otherwise loses its direction field. */
inline status acars_parse(const nlohmann::json& j, datalink_record& r) {
    r = datalink_record();
    if (!j.is_object())
        return status::rejected_json;

    auto g = j.find("registration");
    if (g == j.end() || !g->is_string() || !registration_valid(g->get<std::string>())) {
        r = datalink_record();
        return status::rejected_address;
    }
    r.registration = g->get<std::string>();
    r.reg_key = registration_key(r.registration);
    r.kept["registration"] = r.registration;
    r.via = via_acars;
    r.ns = ns_registration;
    r.address = registration_hash24(r.reg_key);
    r.ns_name = "registration";

    detail::reader f(j, r.kept, r.dropped);
    f.text("block_id", 1, 1, detail::printable, r.block_id);
    std::string said;
    bool has_said = f.one_of("direction", { "downlink", "uplink" }, said);
    if (!r.block_id.empty()) {
        r.direction = (r.block_id[0] >= '0' && r.block_id[0] <= '9') ? "downlink" : "uplink";
        if (has_said && said != r.direction) {
            r.dropped++;
            r.kept["direction"] = r.direction;
        }
    } else {
        r.direction = said;
    }
    bool down = r.direction == "downlink";
    f.text("flight", 1, 6, detail::upper_digit, r.flight, down);
    f.text("label", 2, 2, detail::printable, r.msg_label);
    f.text("mode", 1, 1, detail::printable, r.mode);
    if (!f.text("ack", 1, 1, detail::printable, r.ack) && r.ack.empty()) {
        auto k = j.find("ack");
        if (k != j.end() && k->is_string() && k->get_ref<const std::string&>() == "NAK") {
            r.dropped--;
            r.ack = "NAK";
            r.kept["ack"] = "NAK";
        }
    }
    int fq;
    if (f.integer("freq_khz", 118000, 137000, fq))
        r.freq_khz = (uint32_t) fq;
    if (f.integer("rx_time_ms", 0, (int64_t) 1 << 53, r.rx_time_ms))
        r.have |= 1ull << dl_have_rx_time;
    if (f.number("level_db", -150, 30, r.level_db))
        r.have |= 1ull << dl_have_level;
    if (f.number("noise_db", -150, 30, r.noise_db))
        r.have |= 1ull << dl_have_noise;
    if (f.integer("errors", 0, 255, r.errors))
        r.have |= 1ull << dl_have_errors;

    auto p = j.find("datalink_position");
    if (p != j.end()) {
        nlohmann::json kp;
        auto pos = down ? detail::dl_position(*p, { "adsc" },
                r.has(dl_have_rx_time) ? r.rx_time_ms : 0, kp) : std::nullopt;
        if (pos) {
            r.pos = pos;
            r.kept["datalink_position"] = kp;
        } else {
            r.dropped++;
        }
    }

    if (r.has(dl_have_rx_time) && r.has(dl_have_level))
        r.copy_key = "acars|" + r.reg_key + "|" + r.msg_label + "|" + r.block_id + "|" + r.mode +
            "|" + r.ack;
    return status::ok;
}

/* hfdl: an HFDL PDU an aircraft sent or was sent. Its required fields refuse the record
 * (rejected_json) when one is missing or bad; its identity (icao, link_id, an aircraft id of 0 or
 * 255 without icao) refuses it as rejected_address; any other field is dropped alone. A position
 * (pos_*), and the levels, go as a unit; an uplink's levels are the ground station's: never the
 * aircraft's, and not counted as dropped. */
inline status hfdl_parse(const nlohmann::json& j, datalink_record& r) {
    r = datalink_record();
    if (!j.is_object())
        return status::rejected_json;

    detail::reader f(j, r.kept, r.dropped);
    int64_t rx;
    bool req = f.one_of("direction", { "downlink", "uplink" }, r.direction) &&
        f.integer("ac_id", 0, 255, r.ac_id) &&
        f.integer("gs_id", 1, 127, r.gs_id) &&
        f.one_of("lpdu_type", { "logon_request", "logon_request_dls", "logon_confirm",
                    "logon_resume", "logon_resume_confirm", "logon_denied", "logoff_request",
                    "unnumbered_data", "unnumbered_acked_data", "other" }, r.lpdu_type) &&
        f.integer("rx_time_ms", 0, (int64_t) 1 << 53, rx);
    int fq;
    req = req && f.integer("freq_khz", 2000, 30000, fq);
    auto li = j.find("link_id");
    if (!req || r.dropped != 0 || li == j.end() || !li->is_string()) {
        r = datalink_record();
        return status::rejected_json;
    }
    r.freq_khz = (uint32_t) fq;
    r.rx_time_ms = rx;
    r.have |= (1ull << dl_have_rx_time) | (1ull << dl_have_ac_id) | (1ull << dl_have_gs_id);

    uint32_t link;
    if (!detail::hex6(*li, true, link, r.link_id)) {
        r = datalink_record();
        return status::rejected_address;
    }
    r.kept["link_id"] = r.link_id;
    auto ic = j.find("icao");
    if (ic != j.end()) {
        if (!detail::hex6(*ic, true, r.address, r.address_text) || r.address == 0 ||
                r.address == 0xFFFFFF) {
            r = datalink_record();
            return status::rejected_address;
        }
        r.icao = true;
        r.kept["icao"] = r.address_text;
    } else if (r.ac_id == 0 || r.ac_id == 255) {
        r = datalink_record();
        return status::rejected_address;
    } else {
        r.address = link;
        r.address_text = r.link_id;
        r.ns = ns_datalink;
        r.sub = ns_datalink_hfdl_sub;
        r.ns_name = "hfdl_link";
        r.name_word = "HFDL";
    }
    r.via = via_hfdl;

    bool down = r.direction == "downlink";
    f.one_of("icao_source", { "pdu", "cache" }, r.icao_source, r.icao);
    f.text("gs_name", 1, 64, detail::gs_name_char, r.gs_name);
    if (f.one_of_ints("bit_rate", { 300, 600, 1200, 1800 }, r.bit_rate))
        r.have |= 1ull << dl_have_bit_rate;
    f.one_of("slot", { "single", "double" }, r.slot);
    f.one_of("hfnpdu_type", { "performance_data", "frequency_data", "system_table",
                "system_table_request", "delayed_echo", "enveloped_data", "other" }, r.hfnpdu_type,
            r.lpdu_type == "unnumbered_data" || r.lpdu_type == "unnumbered_acked_data");
    if (f.integer("assigned_ac_id", 1, 255, r.assigned_ac_id))
        r.have |= 1ull << dl_have_assigned_ac_id;
    f.text("flight", 2, 8, detail::upper_digit, r.flight);
    if (f.text("reg", 1, 7, registration_char, r.registration, true,
                [](char c) { return c != '-'; }))
        r.reg_key = registration_key(r.registration);
    {
        auto l = j.find("acars_label");
        if (l != j.end()) {
            bool ok = l->is_string() && l->get_ref<const std::string&>().size() == 2;
            if (ok) {
                const auto& s = l->get_ref<const std::string&>();
                ok = (detail::upper_digit(s[0]) || s[0] == '_') &&
                    (detail::upper_digit(s[1]) || (s[1] >= 'a' && s[1] <= 'z'));
            }
            if (ok) {
                r.msg_label = l->get<std::string>();
                r.kept["acars_label"] = r.msg_label;
            } else {
                r.dropped++;
            }
        }
    }

    // The levels: all three or none; an uplink's are the station's, left out uncounted
    bool any_level = f.present("sig_level_db") || f.present("noise_level_db") ||
        f.present("snr_db");
    if (any_level && down) {
        nlohmann::json k = nlohmann::json::object();
        unsigned int bad = 0;
        detail::reader lv(j, k, bad);
        double s = 0, n = 0, snr = 0;
        bool all = lv.number("sig_level_db", -200, 50, s) & lv.number("noise_level_db", -200, 50, n) &
            lv.number("snr_db", -250, 250, snr);
        if (all && bad == 0) {
            r.level_db = s;
            r.noise_db = n;
            r.snr_db = snr;
            r.have |= (1ull << dl_have_level) | (1ull << dl_have_noise) | (1ull << dl_have_snr);
            for (auto& e : k.items())
                r.kept[e.key()] = e.value();
        } else {
            r.dropped++;
        }
    }
    if (f.present("freq_skew_hz") && down) {
        if (f.number("freq_skew_hz", -100, 100, r.freq_skew))
            r.have |= 1ull << dl_have_skew;
    }

    // The position, whole or not at all: from a downlink, in range and not 0,0, with its time
    if (f.present("pos_lat") || f.present("pos_lon") || f.present("pos_time") ||
            f.present("pos_age_s") || f.present("pos_source")) {
        nlohmann::json k = nlohmann::json::object();
        unsigned int bad = 0;
        detail::reader pr(j, k, bad);
        datalink_position p;
        std::string t;
        int64_t age;
        bool ok = down && pr.number("pos_lat", -90, 90, p.lat) & pr.number("pos_lon", -180, 180, p.lon) &
            pr.text("pos_time", 20, 20, detail::printable, t);
        pr.integer("pos_age_s", -300, 86400, age);
        pr.one_of("pos_source", { "performance_data", "frequency_data" }, p.source);
        auto when = ok ? detail::iso_utc(t) : std::nullopt;
        if (ok && bad == 0 && when && !(p.lat == 0 && p.lon == 0)) {
            p.time_ms = *when * 1000;
            p.own_time = true;
            if (p.source.empty())
                p.source = r.hfnpdu_type;
            r.pos = p;
            for (auto& e : k.items())
                r.kept[e.key()] = e.value();
        } else {
            r.dropped++;
        }
    }

    r.teaches = r.icao && r.icao_source == "pdu" && !r.reg_key.empty();
    return status::ok;
}

/* hfdl_gs: an HFDL ground station heard (a squitter, or an uplink frame). Not an aircraft. */
struct hfdl_gs_record {
    int gs_id = 0;
    std::string gs_name, heard_via, slot;
    uint32_t freq_khz = 0;
    int bit_rate = 0;
    bool has_levels = false, has_skew = false;
    double sig_level_db = 0, noise_level_db = 0, snr_db = 0, freq_skew_hz = 0;
    std::optional<bool> utc_sync;
    std::optional<int> systable_version;
    std::vector<uint32_t> active_freqs_khz;
    bool has_active_freqs = false;
    std::optional<std::pair<double, double>> location;   // the published one: lat, lon
    int64_t rx_time_ms = 0;

    nlohmann::json kept = nlohmann::json::object();
    unsigned int dropped = 0;
};

inline status hfdl_gs_parse(const nlohmann::json& j, hfdl_gs_record& r) {
    r = hfdl_gs_record();
    if (!j.is_object())
        return status::rejected_json;

    detail::reader f(j, r.kept, r.dropped);
    int fq;
    bool req = f.integer("gs_id", 1, 127, r.gs_id) && f.integer("freq_khz", 2000, 30000, fq) &&
        f.one_of("heard_via", { "squitter", "uplink" }, r.heard_via) &&
        f.integer("rx_time_ms", 0, (int64_t) 1 << 53, r.rx_time_ms);
    if (!req || r.dropped != 0) {
        r = hfdl_gs_record();
        return status::rejected_json;
    }
    r.freq_khz = (uint32_t) fq;
    bool squitter = r.heard_via == "squitter";

    f.text("gs_name", 1, 64, detail::gs_name_char, r.gs_name);
    f.one_of_ints("bit_rate", { 300, 600, 1200, 1800 }, r.bit_rate);
    f.one_of("slot", { "single", "double" }, r.slot);
    if (f.present("sig_level_db") || f.present("noise_level_db") || f.present("snr_db")) {
        nlohmann::json k = nlohmann::json::object();
        unsigned int bad = 0;
        detail::reader lv(j, k, bad);
        bool all = lv.number("sig_level_db", -200, 50, r.sig_level_db) &
            lv.number("noise_level_db", -200, 50, r.noise_level_db) &
            lv.number("snr_db", -250, 250, r.snr_db);
        if (all && bad == 0) {
            r.has_levels = true;
            for (auto& e : k.items())
                r.kept[e.key()] = e.value();
        } else {
            r.dropped++;
        }
    }
    r.has_skew = f.number("freq_skew_hz", -100, 100, r.freq_skew_hz);
    bool b;
    if (f.boolean("utc_sync", b, squitter))
        r.utc_sync = b;
    int v;
    if (f.integer("systable_version", 0, 4095, v, squitter))
        r.systable_version = v;
    auto af = j.find("active_freqs_khz");
    if (af != j.end()) {
        bool ok = squitter && af->is_array() && af->size() <= 64;
        std::vector<uint32_t> freqs;
        for (size_t i = 0; ok && i < af->size(); i++) {
            int x = 0;
            ok = detail::int_in((*af)[i], 2000, 30000, x);
            if (ok)
                freqs.push_back((uint32_t) x);
        }
        if (ok) {
            r.active_freqs_khz = freqs;
            r.has_active_freqs = true;
            r.kept["active_freqs_khz"] = *af;
        } else {
            r.dropped++;
        }
    }
    if (f.present("gs_lat") || f.present("gs_lon")) {
        nlohmann::json k = nlohmann::json::object();
        unsigned int bad = 0;
        detail::reader lr(j, k, bad);
        double la = 0, lo = 0;
        bool both = lr.number("gs_lat", -90, 90, la) & lr.number("gs_lon", -180, 180, lo);
        if (both && bad == 0 && !(la == 0 && lo == 0)) {
            r.location = std::make_pair(la, lo);
            for (auto& e : k.items())
                r.kept[e.key()] = e.value();
        } else {
            r.dropped++;
        }
    }
    return status::ok;
}

/* ---------------------------------------------------------------------------------------------
 * The strict contracts: a record is taken whole, or refused. A field they do not have, of the
 * wrong type or out of range, a required one missing, or two that disagree refuse it
 * (rejected_rule); an address that is not one, rejected_address. */

namespace detail {

/* The record's names all among allowed */
inline bool only(const nlohmann::json& j, std::initializer_list<const char *> allowed) {
    for (auto& e : j.items()) {
        bool known = false;
        for (const char *a : allowed)
            known = known || e.key() == a;
        if (!known)
            return false;
    }
    return true;
}

inline bool only(const nlohmann::json& j, const std::vector<const char *>& allowed) {
    for (auto& e : j.items()) {
        bool known = false;
        for (const char *a : allowed)
            known = known || e.key() == a;
        if (!known)
            return false;
    }
    return true;
}

}

/* adsl, ogn, flarm: the FLARM band. One record per packet, a position (ADS-L, OGN) of the
 * aircraft's own broadcast: direct, the device's location as ADS-B's. */
struct flarm_record {
    std::string protocol;           // adsl, ogn, flarm
    uint32_t via = 0;
    std::string address_text, address_type;
    uint32_t address = 0;
    bool icao = false;
    uint8_t ns = 0, sub = 0;
    const char *ns_name = "icao";
    const char *name_word = "";

    uint32_t freq_khz = 0;
    double level_dbfs = 0, snr_db = 0, freq_err_khz = 0;

    // adsl
    int amt = 0, protocol_version = 0, aircraft_category = 0, emergency = 0, sil = 0, sda = 0,
        nic = 0, nac_p = 0, gva = 0, nac_v = 0;
    bool relayed = false;
    std::string band, flight_state;
    std::optional<int> time_qs;
    std::optional<double> vert_rate_ms;
    // ogn
    int relay_count = 0, fec_corrected = 0, fix_quality = 0, aircraft_type = 0;
    bool ogn_emergency = false, fix_3d = false;
    std::string aircraft_type_name;
    std::optional<int> time_s, alt_std_m;
    std::optional<double> dop, climb_ms, turn_dps;
    // ogn, flarm
    bool stealth = false;
    // adsl and ogn: the position
    bool has_position = false;
    double lat = 0, lon = 0;
    std::optional<int> alt_m;       // adsl alt_wgs84_m, ogn alt_msl_m
    std::optional<double> gs_ms, track_deg;

    nlohmann::json kept = nlohmann::json::object();
};

inline const char *ogn_type_names[16] = { "unknown", "glider", "tow_plane", "helicopter",
    "parachute", "drop_plane", "hang_glider", "paraglider", "powered", "jet", "ufo", "balloon",
    "airship", "uav", "reserved", "static" };

/* The ADS-L address type of an AMT, and its sub-namespace of ns_adsl (0 for those keyed
 * elsewhere: 5 ICAO, 6 FLARM, 7 OGN) */
inline const char *adsl_address_type(int amt) {
    if (amt == 0) return "random";
    if (amt <= 4) return "reserved";
    if (amt == 5) return "icao";
    if (amt == 6) return "flarm";
    if (amt == 7) return "ogn";
    if (amt == 8) return "fanet";
    return "manufacturer";
}

inline uint8_t adsl_sub(int amt) {
    if (amt == 0) return 1;
    if (amt <= 4) return (uint8_t) (9 + amt);
    if (amt == 8) return 8;
    if (amt >= 9) return 9;
    return 0;
}

/* The Kismet device type of an OGN aircraft type, for a device that is no ICAO address's */
inline const char *ogn_device_type(int t) {
    switch (t) {
        case 1: case 6: case 7: return "Glider";
        case 2: case 5: case 8: case 9: return "Airplane";
        case 3: return "Helicopter";
        case 4: return "Parachute";
        case 11: return "Balloon";
        case 12: return "Blimp";
        case 13: return "UAV";
        case 15: return "Obstacle";
        default: return nullptr;
    }
}

inline status flarm_parse(const nlohmann::json& j, const std::string& type, flarm_record& r) {
    r = flarm_record();
    if (!j.is_object())
        return status::rejected_json;

    nlohmann::json kept = nlohmann::json::object();
    unsigned int bad = 0;
    detail::reader f(j, kept, bad);
    auto refuse = [&r](status s) {
        r = flarm_record();
        return s;
    };

    if (!f.one_of("protocol", { "adsl", "ogn", "flarm" }, r.protocol) || r.protocol != type)
        return refuse(status::rejected_rule);
    if (!f.hex("address", true, r.address, r.address_text))
        return refuse(status::rejected_address);

    static const std::vector<const char *> common = { "protocol", "address", "address_type",
        "icao", "freq_khz", "level_dbfs", "snr_db", "freq_err_khz" };
    std::vector<const char *> allowed = common;
    if (r.protocol == "adsl")
        for (const char *n : { "amt", "relayed", "protocol_version", "band", "time_qs",
                "flight_state", "aircraft_category", "emergency", "lat", "lon", "gs_ms",
                "alt_wgs84_m", "vert_rate_ms", "track_deg", "sil", "sda", "nic", "nac_p", "gva",
                "nac_v" })
            allowed.push_back(n);
    else if (r.protocol == "ogn")
        for (const char *n : { "relay_count", "emergency", "stealth", "fec_corrected", "lat", "lon",
                "fix_quality", "fix_3d", "dop", "gs_ms", "track_deg", "aircraft_type",
                "aircraft_type_name", "time_s", "alt_msl_m", "alt_std_m", "climb_ms", "turn_dps" })
            allowed.push_back(n);
    else
        allowed.push_back("stealth");
    if (!detail::only(j, allowed))
        return refuse(status::rejected_rule);

    // The common fields, every one required
    int fq;
    bool icao;
    bool ok = f.one_of("address_type", { "random", "reserved", "icao", "flarm", "ogn", "fanet",
                "manufacturer", "anonymous" }, r.address_type) &&
        f.boolean("icao", icao) && f.integer("freq_khz", 863000, 928000, fq) &&
        f.number("level_dbfs", -120, 0, r.level_dbfs) && f.number("snr_db", -20, 80, r.snr_db) &&
        f.number("freq_err_khz", -60, 60, r.freq_err_khz);
    if (!ok || bad != 0 || (fq > 870000 && fq < 902000) || icao != (r.address_type == "icao"))
        return refuse(status::rejected_rule);
    r.freq_khz = (uint32_t) fq;
    r.icao = icao;

    if (r.protocol == "adsl") {
        r.via = via_adsl;
        ok = f.integer("amt", 0, 63, r.amt) && f.boolean("relayed", r.relayed) &&
            f.integer("protocol_version", 0, 1, r.protocol_version) &&
            f.one_of("band", { "M", "O-LDR" }, r.band) &&
            f.one_of("flight_state", { "undefined", "ground", "airborne", "reserved" },
                    r.flight_state) &&
            f.integer("aircraft_category", 0, 31, r.aircraft_category) &&
            f.integer("emergency", 0, 7, r.emergency) && f.integer("sil", 0, 3, r.sil) &&
            f.integer("sda", 0, 3, r.sda) && f.integer("nic", 0, 15, r.nic) &&
            f.integer("nac_p", 0, 7, r.nac_p) && f.integer("gva", 0, 3, r.gva) &&
            f.integer("nac_v", 0, 3, r.nac_v);
        int v;
        if (f.integer("time_qs", 0, 59, v))
            r.time_qs = v;
        bool la = f.number("lat", -90, 90, r.lat), lo = f.number("lon", -180, 180, r.lon);
        double d;
        if (f.number("gs_ms", 0, 238, d))
            r.gs_ms = d;
        if (f.integer("alt_wgs84_m", -320, 61104, v))
            r.alt_m = v;
        if (f.number("vert_rate_ms", -118, 119, d))
            r.vert_rate_ms = d;
        if (f.number("track_deg", 0, 359.3, d))
            r.track_deg = d;
        bool o_ldr = fq >= 869400 && fq <= 869650;
        if (!ok || bad != 0 || la != lo || r.address_type != adsl_address_type(r.amt) ||
                r.band != (o_ldr ? "O-LDR" : "M") || (r.track_deg && !(r.gs_ms && *r.gs_ms > 0)))
            return refuse(status::rejected_rule);
        r.has_position = la;
        r.name_word = r.address_type == "fanet" ? "FANET" : "ADS-L";
    } else if (r.protocol == "ogn") {
        r.via = via_ogn;
        ok = f.integer("relay_count", 0, 3, r.relay_count) &&
            f.boolean("emergency", r.ogn_emergency) && f.boolean("stealth", r.stealth) &&
            f.integer("fec_corrected", 0, 6, r.fec_corrected);
        // The position group: all of it or none
        const char *group[] = { "lat", "lon", "fix_quality", "fix_3d", "dop", "gs_ms", "track_deg",
            "aircraft_type", "aircraft_type_name" };
        int in_group = 0;
        for (const char *g : group)
            in_group += f.present(g) ? 1 : 0;
        double d;
        int v;
        std::string tn;
        bool grp = in_group == 9 && f.number("lat", -90, 90, r.lat) &&
            f.number("lon", -180, 180, r.lon) && f.integer("fix_quality", 1, 3, r.fix_quality) &&
            f.boolean("fix_3d", r.fix_3d) && f.number("dop", 1.0, 24.6, d) &&
            f.integer("aircraft_type", 0, 15, r.aircraft_type) &&
            f.one_of("aircraft_type_name", { "unknown", "glider", "tow_plane", "helicopter",
                        "parachute", "drop_plane", "hang_glider", "paraglider", "powered", "jet",
                        "ufo", "balloon", "airship", "uav", "reserved", "static" }, tn);
        if (grp) {
            r.dop = d;
            r.aircraft_type_name = tn;
            double gs = 0, tr = 0;
            grp = f.number("gs_ms", 0, 383.6, gs) && f.number("track_deg", 0, 359.7, tr);
            r.gs_ms = gs;
            r.track_deg = tr;
        }
        bool has_t = f.integer("time_s", 0, 59, v);
        if (has_t)
            r.time_s = v;
        bool has_msl = f.integer("alt_msl_m", 0, 61436, v);
        if (has_msl)
            r.alt_m = v;
        bool has_std = f.integer("alt_std_m", -256, 61691, v);
        if (has_std)
            r.alt_std_m = v;
        bool has_climb = f.number("climb_ms", -95.6, 95.6, d);
        if (has_climb)
            r.climb_ms = d;
        bool has_turn = f.number("turn_dps", -47.6, 47.6, d);
        if (has_turn)
            r.turn_dps = d;
        bool extras = has_t || has_msl || has_std || has_climb || has_turn;
        if (!ok || bad != 0 || (in_group != 0 && !grp) || (in_group == 0 && extras) ||
                (grp && r.stealth) || (has_msl && !r.fix_3d) || (has_std && !has_msl) ||
                (grp && r.aircraft_type_name != ogn_type_names[r.aircraft_type]) ||
                (r.address_type != "random" && r.address_type != "icao" &&
                 r.address_type != "flarm" && r.address_type != "ogn"))
            return refuse(status::rejected_rule);
        r.has_position = grp;
        r.name_word = "OGN";
    } else {
        r.via = via_flarm;
        ok = f.boolean("stealth", r.stealth);
        if (!ok || bad != 0 ||
                (r.address_type != "random" && r.address_type != "icao" &&
                 r.address_type != "flarm" && r.address_type != "anonymous"))
            return refuse(status::rejected_rule);
        r.name_word = "FLARM";
    }

    // The key: an ICAO address is the aircraft's own; a FLARM ID or an OGN ID is one address space
    // whichever protocol names it; a random, anonymous, reserved, FANET or manufacturer address is
    // a device of its own, never linked to any other
    if (r.icao) {
        r.ns_name = "icao";
    } else if (r.address_type == "flarm") {
        r.ns = ns_flarm;
        r.sub = 0;
        r.ns_name = "flarm";
        r.name_word = "FLARM";
    } else if (r.address_type == "ogn") {
        r.ns = ns_ogn;
        r.sub = 0;
        r.ns_name = "ogn";
        r.name_word = "OGN";
    } else if (r.protocol == "flarm") {
        r.ns = ns_flarm;
        r.sub = r.address_type == "random" ? 1 : 3;
        r.ns_name = r.address_type == "random" ? "flarm_random" : "flarm_anonymous";
    } else if (r.protocol == "ogn") {
        r.ns = ns_ogn;
        r.sub = 1;
        r.ns_name = "ogn_random";
    } else {
        r.ns = ns_adsl;
        r.sub = adsl_sub(r.amt);
        r.ns_name = r.address_type == "random" ? "adsl_random" :
            r.address_type == "reserved" ? "adsl_reserved" :
            r.address_type == "fanet" ? "fanet" : "adsl_manufacturer";
    }
    r.kept = j;
    return status::ok;
}

/* satcom: an ACARS (or other user data) message over a satellite, by its link: "aero" (Inmarsat
 * Aero's P-channels, ground to air, keyed by the AES ID, an ICAO address) or "iridium" (Iridium
 * SBD ACARS, keyed by registration). The two contracts share the record type and the names of the
 * fields they share; each link's own rules apply, and a field the link does not have (Aero's
 * address on an Iridium record, the reserved report_* fields on an Aero one) refuses the record. */
inline status satcom_parse(const nlohmann::json& j, datalink_record& r) {
    r = datalink_record();
    if (!j.is_object())
        return status::rejected_json;

    nlohmann::json kept = nlohmann::json::object();
    unsigned int bad = 0;
    detail::reader f(j, kept, bad);
    auto refuse = [&r](status s) {
        r = datalink_record();
        return s;
    };

    if (!f.one_of("link", { "aero", "iridium" }, r.link))
        return refuse(status::rejected_rule);
    r.via = via_satcom;

    if (r.link == "aero") {
        if (!detail::only(j, { "link", "kind", "direction", "address", "icao", "ges",
                    "registration", "label", "block_id", "mode", "has_text", "freq_khz", "bps",
                    "snr_db", "ebno_db" }))
            return refuse(status::rejected_rule);
        if (!f.hex("address", true, r.address, r.address_text) || r.address == 0)
            return refuse(status::rejected_address);
        bool icao = false;
        int fq;
        bool ok = f.one_of("kind", { "acars", "data" }, r.kind) &&
            f.one_of("direction", { "ground_to_air" }, r.direction) &&
            f.boolean("icao", icao) && icao && f.integer("ges", 0, 255, r.ges) &&
            f.integer("freq_khz", 1525000, 1559000, fq) &&
            f.one_of_ints("bps", { 600, 1200, 10500 }, r.bps);
        if (f.number("snr_db", -50, 100, r.snr_db))
            r.have |= 1ull << dl_have_snr;
        if (f.number("ebno_db", -50, 100, r.ebno_db))
            r.have |= 1ull << dl_have_ebno;
        bool acars = r.kind == "acars";
        bool reg = f.text("registration", 1, 7, registration_char, r.registration, acars,
                [](char c) { return c != '-'; });
        f.text("label", 2, 2, detail::aero_char, r.msg_label, acars);
        f.text("block_id", 1, 1, detail::aero_char, r.block_id, acars);
        f.text("mode", 1, 1, detail::aero_char, r.mode, acars);
        bool ht = f.boolean("has_text", r.has_text, acars);
        if (!ok || bad != 0 || (acars && !ht))
            return refuse(status::rejected_rule);
        r.icao = true;
        r.freq_khz = (uint32_t) fq;
        r.have |= (1ull << dl_have_ges) | (1ull << dl_have_bps);
        if (ht)
            r.have |= 1ull << dl_have_has_text;
        if (reg)
            r.reg_key = registration_key(r.registration);
        r.teaches = !r.reg_key.empty();
    } else {
        if (!detail::only(j, { "link", "registration", "direction", "flight", "label", "mode",
                    "block_id", "more", "freq_khz", "level_db" }))
            return refuse(status::rejected_rule);
        auto g = j.find("registration");
        if (g == j.end() || !g->is_string() || !registration_valid(g->get<std::string>()))
            return refuse(status::rejected_address);
        r.registration = g->get<std::string>();
        kept["registration"] = r.registration;
        r.reg_key = registration_key(r.registration);
        int fq;
        bool ok = f.one_of("direction", { "air_to_ground", "ground_to_air" }, r.direction) &&
            f.text("label", 2, 2, detail::printable, r.msg_label) &&
            f.text("mode", 1, 1, detail::printable, r.mode) && f.boolean("more", r.more) &&
            f.integer("freq_khz", 1615964, 1626536, fq) &&
            f.number("level_db", -200, 200, r.level_db);
        f.text("flight", 2, 6, detail::upper_digit, r.flight, r.direction == "air_to_ground");
        f.text("block_id", 1, 1, [](char c) { return c > 0x20 && c <= 0x7e; }, r.block_id);
        if (!ok || bad != 0)
            return refuse(status::rejected_rule);
        r.freq_khz = (uint32_t) fq;
        r.have |= (1ull << dl_have_level) | (1ull << dl_have_more);
        r.ns = ns_registration;
        r.address = registration_hash24(r.reg_key);
        char hx[8];
        std::snprintf(hx, sizeof(hx), "%06x", (unsigned int) r.address);
        r.address_text = hx;
        r.ns_name = "registration";
    }
    r.kept = j;
    return status::ok;
}

/* ---------------------------------------------------------------------------------------------
 * The IRIDIUM phy's records (phy_iridium.h): not aircraft */

enum : uint8_t {
    // 0x51 is ns_hfdl_gs's: another phy, but a MAC of its own all the same, so that a tool that
    // keys devices by MAC alone (/devices/by-mac, say) never mixes the two up
    ns_iridium_sat = 0x53,          // a satellite, by its id (the IRIDIUM phy's own devices)
    ns_iridium_activity = 0x52,     // a receiving source's activity, by its UUID
};

struct iridium_sat_record {
    int sat_id = 0, beam_id = 0;
    std::string source;
    int64_t frames = 0;
    uint32_t freq_khz = 0;
    double level_db = 0;
    bool has_position = false;
    double lat = 0, lon = 0;
    int alt_km = 0;
};

inline status iridium_sat_parse(const nlohmann::json& j, iridium_sat_record& r) {
    r = iridium_sat_record();
    if (!j.is_object())
        return status::rejected_json;
    nlohmann::json kept = nlohmann::json::object();
    unsigned int bad = 0;
    detail::reader f(j, kept, bad);
    int fq;
    bool ok = detail::only(j, { "sat_id", "beam_id", "source", "frames", "freq_khz", "level_db",
                "lat", "lon", "alt_km" }) &&
        f.integer("sat_id", 0, 127, r.sat_id) && f.integer("beam_id", 1, 48, r.beam_id) &&
        f.one_of("source", { "ira", "ibc" }, r.source) &&
        f.integer("frames", 1, (int64_t) 1 << 40, r.frames) &&
        f.integer("freq_khz", 1615964, 1626536, fq) && f.number("level_db", -200, 200, r.level_db);
    bool la = f.number("lat", -90, 90, r.lat), lo = f.number("lon", -180, 180, r.lon),
         al = f.integer("alt_km", 500, 1500, r.alt_km);
    if (!ok || bad != 0 || la != lo || la != al || (la && r.source != "ira")) {
        r = iridium_sat_record();
        return status::rejected_rule;
    }
    r.freq_khz = (uint32_t) fq;
    r.has_position = la;
    return status::ok;
}

struct iridium_activity_record {
    int64_t interval_s = 0, bursts_dl = 0, bursts_ul = 0, bursts_other = 0, ira = 0, ibc = 0,
        acars = 0;
    int satellites = 0;
    bool has_band = false;
    int64_t center_khz = 0, span_khz = 0;
    bool has_ul = false, has_dl = false;
    double ul_level_db_max = 0, ul_level_db_mean = 0, dl_level_db_max = 0;
};

inline status iridium_activity_parse(const nlohmann::json& j, iridium_activity_record& r) {
    r = iridium_activity_record();
    if (!j.is_object())
        return status::rejected_json;
    nlohmann::json kept = nlohmann::json::object();
    unsigned int bad = 0;
    detail::reader f(j, kept, bad);
    const int64_t big = (int64_t) 1 << 40;
    bool ok = detail::only(j, { "interval_s", "center_khz", "span_khz", "bursts_dl", "bursts_ul",
                "bursts_other", "ul_level_db_max", "ul_level_db_mean", "dl_level_db_max", "ira",
                "ibc", "acars", "satellites" }) &&
        f.integer("interval_s", 1, 86400, r.interval_s) &&
        f.integer("bursts_dl", 0, big, r.bursts_dl) && f.integer("bursts_ul", 0, big, r.bursts_ul) &&
        f.integer("bursts_other", 0, big, r.bursts_other) && f.integer("ira", 0, big, r.ira) &&
        f.integer("ibc", 0, big, r.ibc) && f.integer("acars", 0, big, r.acars) &&
        f.integer("satellites", 0, 128, r.satellites);
    bool c = f.integer("center_khz", 1000000, 2000000, r.center_khz),
         s = f.integer("span_khz", 1000, 20000, r.span_khz);
    bool um = f.number("ul_level_db_max", -200, 200, r.ul_level_db_max),
         ua = f.number("ul_level_db_mean", -200, 200, r.ul_level_db_mean),
         dm = f.number("dl_level_db_max", -200, 200, r.dl_level_db_max);
    if (!ok || bad != 0 || c != s || um != ua || um != (r.bursts_ul > 0) ||
            dm != (r.bursts_dl > 0)) {
        r = iridium_activity_record();
        return status::rejected_rule;
    }
    r.has_band = c;
    r.has_ul = um;
    r.has_dl = dm;
    return status::ok;
}

/* An Iridium activity device's MAC: 02:52 and the low 24 bits, big-endian, of Kismet's own
 * Adler-32 (util.cc adler32_checksum: from 0, never reduced) of the source's UUID as
 * uuid::as_string() gives it (36 characters, upper case). Kismet's function is used in the phy;
 * this one is for the test. */
inline uint32_t kismet_adler32_reference(const std::string& s) {
    uint32_t s1 = 0, s2 = 0;
    for (unsigned char c : s) {
        s1 += c;
        s2 += s1;
    }
    return (s1 & 0xFFFF) + (s2 << 16);
}

/* ---------------------------------------------------------------------------------------------
 * Every type's text, for the test: the status and dropped-field count parse_text() and the type's
 * parser make of it ("dropped" is 0 for the strict types, which drop nothing) */
inline status parse_any(const std::string& type, const std::string& text, unsigned int& dropped) {
    dropped = 0;
    nlohmann::json j;
    if (type == "uat978") {
        uat978_record r;
        auto s = uat978_parse_text(text, r);
        dropped = r.dropped;
        return s;
    }
    auto s = parse_json_object(text, j);
    if (s != status::ok)
        return s;
    try {
        if (type == "vdl2" || type == "acars" || type == "hfdl" || type == "satcom") {
            datalink_record r;
            s = type == "vdl2" ? vdl2_parse(j, r) : type == "acars" ? acars_parse(j, r) :
                type == "hfdl" ? hfdl_parse(j, r) : satcom_parse(j, r);
            dropped = r.dropped;
            return s;
        }
        if (type == "hfdl_gs") {
            hfdl_gs_record r;
            s = hfdl_gs_parse(j, r);
            dropped = r.dropped;
            return s;
        }
        if (type == "adsl" || type == "ogn" || type == "flarm") {
            flarm_record r;
            return flarm_parse(j, type, r);
        }
        if (type == "iridium_sat") {
            iridium_sat_record r;
            return iridium_sat_parse(j, r);
        }
        if (type == "iridium_activity") {
            iridium_activity_record r;
            return iridium_activity_parse(j, r);
        }
    } catch (const std::exception&) {
        return status::rejected_json;
    }
    return status::rejected_json;
}

}

#endif
