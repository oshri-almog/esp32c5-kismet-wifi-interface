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

/* Offline tests for kismet/adsb_ext_records.h, the records of the ADS-B phy's extension
 * (phy_adsb_ext.h): the heard-via names, the MAC namespaces of addresses that are no ICAO address
 * (each qualifier, each TIS-B site, and, over all 2^24 addresses, that none is any ICAO address's
 * MAC), the uat978 parser on the contract's three examples field by field, on a record with every
 * field, on every record of tests/sdr/uat978.jsonl and tests/sdr/uat978_hostile.jsonl (each with the
 * status and dropped-field count its "# expect" line gives), and on 10 000 records changed at
 * random (bytes flipped, cut short, bytes put in) and 5 000 made at random field by field, which
 * must never make it read outside a record or let a value out of its range.
 *
 *     tests/c/run_adsb_ext.sh KISMET_TREE
 *
 * Each check prints PASS or FAIL; the run ends with ALL OK and exit status 0, or "<n> FAILED" and
 * 1. The record files are found from this file's directory (../sdr), or from the directory given
 * as the first argument. */

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "adsb_ext_records.h"

using namespace adsb_ext;

static int failures, passes;

static void check(bool ok, const char *fmt, ...) {
    va_list ap;

    if (ok) {
        passes++;
        return;
    }
    printf("FAIL ");
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
    failures++;
}

/* A summary line for a group of checks: PASS when none of them failed */
static int group_failures;
static void group(const char *name) {
    printf("%s %s\n", failures == group_failures ? "PASS" : "FAIL", name);
    group_failures = failures;
}

static const char *ex1 =
    R"({"address":"a66ef1","address_qualifier":0,"address_type":"adsb_icao","icao":true,"relay":"none","payload_type":0,"freq_khz":978000,"rs_errors":0,"lat":37.453380,"lon":-122.096429,"nic":9,"alt_baro_ft":1000,"airground":"airborne_subsonic","ns_vel_kt":-99,"ew_vel_kt":65,"gs_kt":118,"track_deg":146,"vert_rate_fpm":-192,"vert_rate_src":"geo","utc_coupled":true})";

static const char *ex2 =
    R"({"address":"a8c2b1","address_qualifier":2,"address_type":"tisb_icao","icao":true,"relay":"tisb_or_adsr","payload_type":1,"freq_khz":978000,"rs_errors":1,"lat":37.5,"lon":-122.1,"nic":7,"alt_baro_ft":5000,"airground":"airborne_subsonic","tisb_site_id":3,"emitter_category":1,"emitter_category_code":"A1","callsign":"N123AB","emergency":0,"uat_version":2,"sil":3,"transmit_mso":12,"nac_p":9,"nac_v":1,"nic_baro":1,"uat_in":true,"es_in":false,"acas":true,"acas_ra_active":false,"ident":false,"atc_services":false,"alt_secondary_geo_ft":5100})";

/* Example 2 as the contract had it before its 2026-11-24 revision (MOPS version 1's mode-status
 * flags): still taken whole */
static const char *ex2_v1 =
    R"({"address":"a8c2b1","address_qualifier":2,"address_type":"tisb_icao","icao":true,"relay":"tisb_or_adsr","payload_type":1,"freq_khz":978000,"rs_errors":1,"lat":37.5,"lon":-122.1,"nic":7,"alt_baro_ft":5000,"airground":"airborne_subsonic","tisb_site_id":3,"emitter_category":1,"emitter_category_code":"A1","callsign":"N123AB","emergency":0,"uat_version":1,"sil":3,"transmit_mso":12,"nac_p":9,"nac_v":1,"nic_baro":1,"cdti":false,"acas":true,"acas_ra_active":false,"ident":false,"atc_services":false,"ms_heading_ref":"true","alt_secondary_geo_ft":5100})";

/* The contract's third example (2026-11-24): a ground vehicle, A/V size code 1, its GPS antenna
 * offset code 0 (no data), so no position_offset (the contract's round 6 revision) */
static const char *ex3 =
    R"({"address":"d7e574","address_qualifier":1,"address_type":"adsb_other","icao":false,"relay":"none","payload_type":0,"freq_khz":978000,"rs_errors":0,"lat":0.001802,"lon":-0.004334,"nic":8,"alt_baro_ft":0,"airground":"ground","gs_kt":12,"heading_deg":50,"heading_ref":"true","length_m":15.0,"width_m":23.0,"utc_coupled":true})";

static const char *every =
    R"({"address":"0ABCDE","address_qualifier":0,"address_type":"adsb_icao","icao":true,"relay":"none","payload_type":1,"freq_khz":978000,"rs_errors":2,"lat":36.5,"lon":-121.5,"nic":8,"alt_baro_ft":3500,"alt_geo_ft":3600,"airground":"airborne_subsonic","ns_vel_kt":100,"ew_vel_kt":-50,"gs_kt":112,"track_deg":333,"heading_deg":270,"heading_ref":"true","vert_rate_fpm":640,"vert_rate_src":"baro","length_m":25.0,"width_m":34.0,"position_offset":true,"tisb_site_id":5,"utc_coupled":true,"emitter_category":9,"emitter_category_code":"B1","callsign":"GLD42   ","squawk":"1200","emergency":1,"uat_version":2,"sil":3,"transmit_mso":44,"nac_p":10,"nac_v":2,"nic_baro":1,"cdti":true,"uat_in":true,"es_in":true,"acas":false,"acas_ra_active":false,"ident":true,"atc_services":true,"ms_heading_ref":"magnetic","alt_secondary_baro_ft":3510,"alt_secondary_geo_ft":3650})";

static uint64_t bits(std::initializer_list<unsigned int> b) {
    uint64_t m = 0;
    for (auto i : b)
        m |= 1ull << i;
    return m;
}

/* ------------------------------------------------------------------------------------------- */

static void test_vias() {
    check(via_names(0) == "", "no vias: \"\"");
    check(via_names(via_1090 | via_uat) == "1090, UAT", "1090 + UAT: %s", via_names(3).c_str());
    check(via_names(via_1090 | via_tisb_adsr) == "1090, TIS-B/ADS-R", "1090 + TIS-B/ADS-R");
    check(via_names(0xFFF) ==
            "1090, UAT, TIS-B, ADS-R, TIS-B/ADS-R, FLARM, OGN, ADS-L, VDL2, ACARS, HFDL, SATCOM",
            "every via: %s", via_names(0xFFF).c_str());
    check(via_names(1u << 20) == "", "an unknown bit has no name");
    for (unsigned int i = 0; i < 12; i++) {
        auto v = via_by_bit(1u << i);
        check(v != nullptr && v->bit == (1u << i), "via bit %u is known", i);
    }
    check(via_by_bit(3) == nullptr && via_by_bit(0) == nullptr && via_by_bit(1u << 12) == nullptr,
            "via_by_bit takes single known bits only");
    check(via_by_bit(via_uat)->pclass == position_class::direct &&
            via_by_bit(via_1090)->pclass == position_class::direct &&
            via_by_bit(via_tisb)->pclass == position_class::relayed &&
            via_by_bit(via_adsr)->pclass == position_class::relayed &&
            via_by_bit(via_tisb_adsr)->pclass == position_class::relayed &&
            via_by_bit(via_flarm)->pclass == position_class::direct &&
            via_by_bit(via_vdl2)->pclass == position_class::datalink &&
            via_by_bit(via_satcom)->pclass == position_class::datalink,
            "position classes");

    // The via of each qualifier, from the qualifier alone
    const uint32_t want[8] = { via_uat, via_uat, via_tisb_adsr, via_tisb, via_uat, via_uat,
        via_adsr, via_uat };
    for (int q = 0; q < 8; q++)
        check(uat_via(q) == want[q], "qualifier %d: via %u", q, uat_via(q));
    group("heard via: names, bits, position classes, the via of each qualifier");
}

static void test_derived() {
    const char *types[8] = { "adsb_icao", "adsb_other", "tisb_icao", "tisb_trackfile", "vehicle",
        "fixed_beacon", "adsr_other", "reserved" };
    const char *relays[8] = { "none", "none", "tisb_or_adsr", "tisb", "none", "none", "adsr",
        "none" };
    const char *nsnames[8] = { "icao", "uat_other", "icao", "uat_tisb_trackfile", "uat_vehicle",
        "uat_fixed_beacon", "uat_adsr_other", "uat_reserved" };
    const uint8_t nsbytes[8] = { 0, 0x11, 0, 0x13, 0x14, 0x15, 0x16, 0x17 };
    const char *labels[8] = { "UAT", "UAT", "UAT", "TIS-B", "UAT vehicle", "UAT beacon", "ADS-R",
        "UAT" };

    for (int q = 0; q < 8; q++) {
        check(strcmp(uat_address_type(q), types[q]) == 0, "qualifier %d address type", q);
        check(strcmp(uat_relay(q), relays[q]) == 0, "qualifier %d relay", q);
        check(strcmp(uat_namespace_name(q), nsnames[q]) == 0, "qualifier %d namespace name", q);
        check(uat_namespace(q) == nsbytes[q], "qualifier %d namespace byte", q);
        check(uat_is_icao(q) == (q == 0 || q == 2), "qualifier %d ICAO", q);
        if (!uat_is_icao(q))
            check(strcmp(uat_label(q), labels[q]) == 0, "qualifier %d label", q);
    }

    // Emitter categories: set v / 8, code v % 8, none for 32-39 (dump978's own sets)
    check(emitter_code(0) == "A0" && emitter_code(1) == "A1" && emitter_code(7) == "A7" &&
            emitter_code(8) == "B0" && emitter_code(9) == "B1" && emitter_code(15) == "B7" &&
            emitter_code(16) == "C0" && emitter_code(23) == "C7" && emitter_code(24) == "D0" &&
            emitter_code(31) == "D7", "emitter codes 0-31");
    for (int v = 32; v < 40; v++)
        check(emitter_code(v).empty(), "emitter category %d has no code", v);
    check(emitter_code(-1).empty() && emitter_code(40).empty(), "emitter codes outside 0-39");

    struct { const char *code, *type; } types2[] = {
        { "A0", nullptr }, { "A1", "Airplane" }, { "A6", "Airplane" }, { "A7", "Helicopter" },
        { "B0", nullptr }, { "B1", "Glider" }, { "B2", "Balloon" }, { "B3", "Parachute" },
        { "B4", "Glider" }, { "B5", nullptr }, { "B6", "UAV" }, { "B7", "Spacecraft" },
        { "C0", nullptr }, { "C1", "Ground vehicle" }, { "C2", "Ground vehicle" },
        { "C3", "Obstacle" }, { "C5", "Obstacle" }, { "C6", nullptr }, { "D1", nullptr },
        { "", nullptr }, { "A", nullptr }, { "A12", nullptr },
    };
    for (const auto& t : types2) {
        const char *got = emitter_device_type(t.code);
        check((got == nullptr && t.type == nullptr) ||
                (got != nullptr && t.type != nullptr && strcmp(got, t.type) == 0),
                "emitter code %s: type %s", t.code, got ? got : "(none)");
    }
    group("derived values: address types, relays, namespaces, labels, emitter codes and types");
}

static void test_macs() {
    // The contract's examples
    struct { uint32_t icao; const char *mac; } ex[] = {
        { 0xa66ef1, "F3:6E:05:02:5A:06" }, { 0xa8c2b1, "B3:C2:1B:02:5A:06" },
        { 0x4840d6, "D6:40:5E:01:A8:04" }, { 0x40621d, "1F:62:BF:00:1A:02" },
        { 0xa00002, "02:00:A2:00:48:01" }, { 0x4b1814, "16:18:77:00:2E:01" },
    };
    for (const auto& e : ex)
        check(mac_text(icao_mac_reference(e.icao)) == e.mac, "icao_to_mac(%06x) = %s, want %s",
                e.icao, mac_text(icao_mac_reference(e.icao)).c_str(), e.mac);
    check(mac_text(ns_mac(ns_uat_other, 0xa66ef1, 0)) == "02:11:A6:6E:F1:A0",
            "qualifier 1 a66ef1 = 02:11:A6:6E:F1:A0");

    // Every namespace of a non-ICAO qualifier, every TIS-B site
    std::set<std::string> seen;
    for (int q = 0; q < 8; q++) {
        if (uat_is_icao(q))
            continue;
        int subs = q == 3 ? 16 : 1;
        for (int s = 0; s < subs; s++) {
            auto m = ns_mac(uat_namespace(q), 0x123456, s);
            check(m[0] == 0x02 && m[1] == uat_namespace(q) && m[2] == 0x12 && m[3] == 0x34 &&
                    m[4] == 0x56 && m[5] == (0xA0 | s), "qualifier %d site %d: %s", q, s,
                    mac_text(m).c_str());
            check(seen.insert(mac_text(m)).second, "qualifier %d site %d: a MAC of its own", q, s);
        }
    }
    check(seen.size() == 6 + 15, "21 namespace MACs for one address: %zu", seen.size());
    check(mac_text(ns_mac(ns_uat_tisb_trackfile, 0xbad00f, 16)) == "02:13:BA:D0:0F:A0",
            "a sub-namespace of 16 wraps to 0 (only 4 bits)");
    check(mac_text(ns_mac(ns_uat_other, 0x1000000 | 0xabcdef, 0)) == "02:11:AB:CD:EF:A0",
            "only the address's 24 bits");

    // All 2^24 ICAO addresses: byte 5 at most 8, byte 3 at most 2, so never a namespace MAC
    // (byte 5 0xA0-0xAF)
    unsigned int max5 = 0, max3 = 0;
    bool in_ns = false, local = true;
    for (uint32_t a = 0; a < (1u << 24); a++) {
        auto m = icao_mac_reference(a);
        if (m[5] > max5)
            max5 = m[5];
        if (m[3] > max3)
            max3 = m[3];
        if (m[5] >= 0xA0 && m[5] <= 0xAF)
            in_ns = true;
        if ((m[0] & 0x02) == 0)
            local = false;
    }
    check(max5 == 8, "icao_to_mac byte 5 over all 2^24 addresses: at most %u (8)", max5);
    check(max3 == 2, "icao_to_mac byte 3 over all 2^24 addresses: at most %u (2)", max3);
    check(!in_ns, "no ICAO address's MAC has a namespace byte 5 (0xA0-0xAF)");
    check(local, "every ICAO address's MAC is locally administered");
    group("MACs: the contract's examples, every namespace and site, 2^24 ICAO addresses disjoint");
}

/* ------------------------------------------------------------------------------------------- */

static void test_ex1() {
    uat978_record r;
    auto s = uat978_parse_text(ex1, r);

    check(s == status::ok, "ex1 ok: %s", status_name(s));
    check(r.address == "a66ef1" && r.address_n == 0xa66ef1 && r.qualifier == 0, "ex1 address");
    check(r.freq_khz == 978000 && r.dropped == 0, "ex1 freq and no drops (%u)", r.dropped);
    check(r.payload_type == 0 && r.rs_errors == 0, "ex1 payload type, rs errors");
    check(r.lat && *r.lat == 37.453380 && r.lon && *r.lon == -122.096429, "ex1 position");
    check(r.nic == 9 && r.alt_baro_ft == 1000 && !r.alt_geo_ft, "ex1 nic, altitude");
    check(r.airground == std::string("airborne_subsonic"), "ex1 airground");
    check(r.ns_vel_kt == -99 && r.ew_vel_kt == 65 && r.gs_kt == 118, "ex1 velocities");
    check(r.track_deg == 146 && !r.heading_deg && r.vert_rate_fpm == -192 &&
            r.vert_rate_src == std::string("geo"), "ex1 track and vertical rate");
    check(r.utc_coupled == true, "ex1 utc_coupled");
    check(!r.callsign && !r.squawk && !r.emitter_category && !r.tisb_site_id, "ex1 no MS fields");
    uint64_t want = bits({ have_payload_type, have_rs_errors, have_position, have_nic,
            have_alt_baro_ft, have_airground, have_ns_vel_kt, have_ew_vel_kt, have_gs_kt,
            have_track_deg, have_vert_rate_fpm, have_vert_rate_src, have_utc_coupled });
    check(r.have == want, "ex1 have %llx, want %llx", (unsigned long long) r.have,
            (unsigned long long) want);

    auto p = uat978_position(r);
    check(p && p->lat == 37.453380 && p->lon == -122.096429 && std::fabs(p->alt_m - 304.8) < 1e-9 &&
            p->has_alt && std::fabs(p->speed_kmh - 118 * 1.852) < 1e-9 && p->heading == 146,
            "ex1 position for Kismet: 304.8 m, 218.5 km/h, heading 146");
    group("contract example 1, field by field");
}

static void test_ex2() {
    uat978_record r;
    auto s = uat978_parse_text(ex2, r);

    check(s == status::ok && r.dropped == 0, "ex2 ok, %u dropped", r.dropped);
    check(r.address == "a8c2b1" && r.qualifier == 2 && uat_is_icao(r.qualifier), "ex2 address");
    check(r.payload_type == 1 && r.rs_errors == 1 && r.nic == 7 && r.alt_baro_ft == 5000,
            "ex2 SV");
    check(*r.lat == 37.5 && *r.lon == -122.1, "ex2 position");
    check(r.tisb_site_id == 3 && r.emitter_category == 1 &&
            emitter_code(*r.emitter_category) == "A1", "ex2 site, emitter A1");
    check(r.callsign == std::string("N123AB") && !r.squawk, "ex2 callsign");
    check(r.emergency == 0 && r.uat_version == 2 && r.sil == 3 && r.transmit_mso == 12 &&
            r.nac_p == 9 && r.nac_v == 1 && r.nic_baro == 1, "ex2 MS integers");
    check(r.uat_in == true && r.es_in == false && r.acas == true && r.acas_ra_active == false &&
            r.ident == false && r.atc_services == false && !r.cdti && !r.ms_heading_ref,
            "ex2 MS flags (version 2: uat_in and es_in, no cdti or ms_heading_ref)");
    check(r.alt_secondary_geo_ft == 5100 && !r.alt_secondary_baro_ft, "ex2 secondary altitude");
    check(strcmp(uat_relay(r.qualifier), "tisb_or_adsr") == 0 && uat_via(r.qualifier) == via_tisb_adsr,
            "ex2 relay and via from the qualifier");
    uint64_t want = bits({ have_payload_type, have_rs_errors, have_position, have_nic,
            have_alt_baro_ft, have_airground, have_tisb_site_id, have_emitter_category,
            have_callsign, have_emergency, have_uat_version, have_sil, have_transmit_mso,
            have_nac_p, have_nac_v, have_nic_baro, have_uat_in, have_es_in, have_acas,
            have_acas_ra_active, have_ident, have_atc_services, have_alt_secondary_geo_ft });
    check(r.have == want, "ex2 have %llx, want %llx", (unsigned long long) r.have,
            (unsigned long long) want);
    auto p = uat978_position(r);
    check(p && std::fabs(p->alt_m - 1524.0) < 1e-9 && p->speed_kmh == 0 && p->heading == 0,
            "ex2 position: 1524 m, no speed, no heading");

    // The example as it was before the contract's revision, with version 1's flags
    s = uat978_parse_text(ex2_v1, r);
    check(s == status::ok && r.dropped == 0 && r.cdti == false &&
            r.ms_heading_ref == std::string("true") && !r.uat_in && !r.es_in &&
            r.has(have_cdti) && r.has(have_ms_heading_ref) && !r.has(have_uat_in),
            "ex2 in its version 1 form: cdti and ms_heading_ref");
    group("contract example 2, field by field (and its version 1 form)");
}

static void test_ex3() {
    uat978_record r;
    auto s = uat978_parse_text(ex3, r);

    check(s == status::ok && r.dropped == 0, "ex3 ok, %u dropped", r.dropped);
    check(r.address == "d7e574" && r.qualifier == 1 && !uat_is_icao(r.qualifier), "ex3 address");
    check(mac_text(ns_mac(uat_namespace(r.qualifier), r.address_n, 0)) == "02:11:D7:E5:74:A0",
            "ex3 MAC 02:11:D7:E5:74:A0");
    check(*r.lat == 0.001802 && *r.lon == -0.004334 && r.has(have_position),
            "ex3 position near 0, 0 (not both 0: taken)");
    check(r.alt_baro_ft == 0 && r.airground == std::string("ground") && r.gs_kt == 12 &&
            r.heading_deg == 50 && r.heading_ref == std::string("true") && !r.track_deg,
            "ex3 surface state");
    check(r.length_m == 15.0 && r.width_m == 23.0 && !r.position_offset &&
            r.utc_coupled == true && r.nic == 8, "ex3 size, no offset, UTC, NIC");
    uint64_t want = bits({ have_payload_type, have_rs_errors, have_position, have_nic,
            have_alt_baro_ft, have_airground, have_gs_kt, have_heading_deg, have_heading_ref,
            have_length_m, have_width_m, have_utc_coupled });
    check(r.have == want, "ex3 have %llx, want %llx", (unsigned long long) r.have,
            (unsigned long long) want);
    auto p = uat978_position(r);
    check(p && p->has_alt && p->alt_m == 0 && p->heading == 50 &&
            std::fabs(p->speed_kmh - 12 * 1.852) < 1e-9,
            "ex3 position for Kismet: altitude 0 (given), heading 50, 22.2 km/h");
    // The largest A/V size code, 85 x 90 m, is in range
    nlohmann::json j = nlohmann::json::parse(ex3);
    j["length_m"] = 85.0;
    j["width_m"] = 90.0;
    uat978_parse(j, r);
    check(r.length_m == 85.0 && r.width_m == 90.0 && r.dropped == 0, "the largest size code");
    group("contract example 3, field by field");
}

static void test_every() {
    uat978_record r;
    auto s = uat978_parse_text(every, r);

    check(s == status::ok && r.dropped == 0, "every field ok, %u dropped", r.dropped);
    check(r.have == (1ull << have_count) - 1, "every have bit: %llx",
            (unsigned long long) r.have);
    check(r.address == "0abcde" && r.address_n == 0x0abcde, "upper case address normalized");
    check(r.callsign == std::string("GLD42"), "callsign right-trimmed: '%s'",
            r.callsign ? r.callsign->c_str() : "");
    check(r.heading_deg == 270 && r.heading_ref == std::string("true") && r.length_m == 25.0 &&
            r.width_m == 34.0 && r.position_offset == true, "surface fields");
    check(r.alt_geo_ft == 3600 && r.alt_secondary_baro_ft == 3510 &&
            r.alt_secondary_geo_ft == 3650 && r.squawk == std::string("1200"), "altitudes, squawk");
    auto p = uat978_position(r);
    check(p && std::fabs(p->alt_m - 3500 * 0.3048) < 1e-9 && p->heading == 333,
            "the barometric altitude first, the track before the heading");

    // A ground record: heading without a track, geometric altitude alone
    auto s2 = uat978_parse_text(
            R"({"address":"0abcde","address_qualifier":0,"lat":1.5,"lon":2.5,"alt_geo_ft":100,"heading_deg":90})", r);
    p = uat978_position(r);
    check(s2 == status::ok && p && p->heading == 90 && std::fabs(p->alt_m - 30.48) < 1e-9,
            "the heading without a track, the geometric altitude alone");
    uat978_parse_text(R"({"address":"0abcde","address_qualifier":0,"lat":1.5,"lon":2.5})", r);
    p = uat978_position(r);
    check(p && !p->has_alt && p->alt_m == 0, "no altitude");
    group("a record with every field, and the position's altitude and heading");
}

/* Each field at its edges: in range taken, one past dropped */
/* The 1090 tag's helpers: the link of a Mode S frame, phy_adsb's CPR decode, the hold */
static void test_1090() {
    // DF of the first byte; DF18's control field in its low 3 bits
    check(mode_s_via("*8DA66EF1203B1CB30428207C3A8A;") == via_1090, "DF17: 1090");
    check(mode_s_via("*5DA1B2C306B148;") == via_1090, "DF11: 1090");
    check(mode_s_via("8da66ef1203b1cb30428207c3a8a") == via_1090, "DF17 without * and ;: 1090");
    check(mode_s_via("*90A54321583B1CB3042820000000;") == via_1090 &&
            mode_s_via("*91A54321583B1CB3042820000000;") == via_1090,
            "DF18 CF 0 and 1 (ADS-B of a device without a transponder): 1090");
    check(mode_s_via("*92A54321583B1CB3042820DA7E6E;") == via_tisb &&
            mode_s_via("*93a54321583b1cb3042820000000;") == via_tisb &&
            mode_s_via("*95A54321583B1CB3042820000000;") == via_tisb, "DF18 CF 2, 3, 5: TIS-B");
    check(mode_s_via("*96A5432A583B1CB3042820CE18E3;") == via_adsr, "DF18 CF 6: ADS-R");
    check(mode_s_via("*94A54321583B1CB3042820000000;") == via_tisb_adsr &&
            mode_s_via("*97A54321583B1CB3042820000000;") == via_tisb_adsr,
            "DF18 CF 4 and 7: TIS-B/ADS-R");
    check(mode_s_via("") == via_1090 && mode_s_via("*") == via_1090 && mode_s_via("*9") == via_1090 &&
            mode_s_via("*9G") == via_1090 && mode_s_via("zz") == via_1090,
            "no frame: 1090, and nothing read past the text");
    for (int b = 0; b < 256; b++) {
        char t[4];
        snprintf(t, sizeof(t), "%02x", b);
        uint32_t v = mode_s_via(t);
        uint32_t want = (b >> 3) != 18 ? via_1090 :
            ((b & 7) == 2 || (b & 7) == 3 || (b & 7) == 5) ? via_tisb :
            (b & 7) == 6 ? via_adsr : ((b & 7) == 4 || (b & 7) == 7) ? via_tisb_adsr : via_1090;
        if (v != want) {
            check(false, "first byte %02x: via %u, want %u", b, v, want);
            break;
        }
    }

    // CPR: a decode when the halves changed and both are set within 10 s of each other
    cpr_halves none, even, both, both2, late;
    even.even_ts = 1000; even.even_lat = 93000; even.even_lon = 51372;
    both = even; both.odd_ts = 1001; both.odd_lat = 74158; both.odd_lon = 50194;
    check(!cpr_position_decoded(none, none), "nothing: no position");
    check(!cpr_position_decoded(none, even), "an even half alone: no position");
    check(cpr_position_decoded(even, both), "then the odd half 1 s later: a position");
    check(!cpr_position_decoded(both, both), "a packet that changed no half (DF11, DF17 identification): no position");
    both2 = both; both2.even_ts = 1001; both2.even_lat = 93001;
    check(cpr_position_decoded(both, both2), "a new even half in the same second: a position");
    late = both; late.even_ts = 1011; late.even_lat = 93002;
    check(!cpr_position_decoded(both, late), "an even half 10 s after the odd one: none (phy_adsb's < 10)");
    late.even_ts = 1010;
    check(cpr_position_decoded(both, late), "9 s after: a position");
    cpr_halves odd_only; odd_only.odd_ts = 1000; odd_only.odd_lat = 1;
    check(!cpr_position_decoded(none, odd_only), "an odd half alone: no position");

    // The hold: within 10 s after a direct position, and only then
    check(!relayed_position_held(0, 5000000), "no direct position ever: not held");
    check(relayed_position_held(1000000, 1000000) && relayed_position_held(1000000, 11000000),
            "0 and 10 s after a direct position: held");
    check(!relayed_position_held(1000000, 11000001), "just over 10 s after: not held");
    check(relayed_position_held(5000000, 1000000), "a relayed record older than the direct position: held");
    group("1090 MHz: DF18's relays, phy_adsb's CPR decode, the relayed-position hold");
}

static void test_ranges() {
    struct { const char *field; int64_t lo, hi; unsigned int bit; } ints[] = {
        { "payload_type", 0, 31, have_payload_type }, { "rs_errors", 0, 7, have_rs_errors },
        { "nic", 0, 15, have_nic }, { "alt_baro_ft", -1000, 101350, have_alt_baro_ft },
        { "alt_geo_ft", -1000, 101350, have_alt_geo_ft },
        { "ns_vel_kt", -4096, 4096, have_ns_vel_kt }, { "ew_vel_kt", -4096, 4096, have_ew_vel_kt },
        { "gs_kt", 0, 6000, have_gs_kt }, { "track_deg", 0, 359, have_track_deg },
        { "heading_deg", 0, 359, have_heading_deg },
        { "vert_rate_fpm", -32768, 32768, have_vert_rate_fpm },
        { "tisb_site_id", 0, 15, have_tisb_site_id },
        { "emitter_category", 0, 39, have_emitter_category },
        { "emergency", 0, 7, have_emergency }, { "uat_version", 0, 7, have_uat_version },
        { "sil", 0, 3, have_sil }, { "transmit_mso", 0, 63, have_transmit_mso },
        { "nac_p", 0, 15, have_nac_p }, { "nac_v", 0, 7, have_nac_v },
        { "nic_baro", 0, 1, have_nic_baro },
        { "alt_secondary_baro_ft", -1000, 101350, have_alt_secondary_baro_ft },
        { "alt_secondary_geo_ft", -1000, 101350, have_alt_secondary_geo_ft },
    };
    for (const auto& f : ints) {
        for (int64_t v : { f.lo, f.hi, f.lo - 1, f.hi + 1 }) {
            nlohmann::json j = { { "address", "abcdef" }, { "address_qualifier", 0 } };
            j[f.field] = v;
            uat978_record r;
            auto s = uat978_parse(j, r);
            bool in = v >= f.lo && v <= f.hi;
            check(s == status::ok && r.has(f.bit) == in && r.dropped == (in ? 0u : 1u),
                    "%s = %lld: %s", f.field, (long long) v, in ? "taken" : "dropped");
        }
        // Not an integer: 1.0, "1", true, null, [] all dropped
        for (const auto& bad : { nlohmann::json(1.0), nlohmann::json("1"), nlohmann::json(true),
                nlohmann::json(nullptr), nlohmann::json::array() }) {
            nlohmann::json j = { { "address", "abcdef" }, { "address_qualifier", 0 } };
            j[f.field] = bad;
            uat978_record r;
            uat978_parse(j, r);
            check(!r.has(f.bit) && r.dropped == 1, "%s = %s dropped", f.field, bad.dump().c_str());
        }
    }

    struct { const char *field; double lo, hi; unsigned int bit; } nums[] = {
        { "length_m", 0, 100, have_length_m }, { "width_m", 0, 100, have_width_m },
    };
    for (const auto& f : nums) {
        for (double v : { f.lo, f.hi, f.lo - 0.001, f.hi + 0.001 }) {
            nlohmann::json j = { { "address", "abcdef" }, { "address_qualifier", 0 } };
            j[f.field] = v;
            uat978_record r;
            uat978_parse(j, r);
            bool in = v >= f.lo && v <= f.hi;
            check(r.has(f.bit) == in, "%s = %g", f.field, v);
        }
        nlohmann::json j = { { "address", "abcdef" }, { "address_qualifier", 0 }, { f.field, 50 } };
        uat978_record r;
        uat978_parse(j, r);
        check(r.has(f.bit), "%s takes an integer too", f.field);
    }

    // The position's edges
    struct { double lat, lon; bool in; } pos[] = {
        { 90, 180, true }, { -90, -180, true }, { 90.0001, 0, false }, { 0, -180.0001, false },
        { 0, 0, false }, { 0, 1e-9, true }, { 1e-9, 0, true },
    };
    for (const auto& p : pos) {
        nlohmann::json j = { { "address", "abcdef" }, { "address_qualifier", 0 }, { "lat", p.lat },
            { "lon", p.lon } };
        uat978_record r;
        uat978_parse(j, r);
        check(r.has(have_position) == p.in && r.dropped == (p.in ? 0u : 1u), "position %g, %g",
                p.lat, p.lon);
    }
    {
        // A non-finite double never comes from parsed text (nlohmann::json refuses it), but the
        // parser checks for one anyway
        nlohmann::json j = { { "address", "abcdef" }, { "address_qualifier", 0 },
            { "lat", std::nan("") }, { "lon", 1.0 }, { "length_m", INFINITY } };
        uat978_record r;
        uat978_parse(j, r);
        check(!r.has(have_position) && !r.has(have_length_m) && r.dropped == 2,
                "NaN and infinity dropped");
    }

    // Enums
    struct { const char *field; std::vector<const char *> good; unsigned int bit; } enums[] = {
        { "airground", { "airborne_subsonic", "airborne_supersonic", "ground", "reserved" },
            have_airground },
        { "heading_ref", { "magnetic", "true" }, have_heading_ref },
        { "vert_rate_src", { "baro", "geo" }, have_vert_rate_src },
        { "ms_heading_ref", { "true", "magnetic" }, have_ms_heading_ref },
    };
    for (const auto& e : enums) {
        for (const char *g : e.good) {
            nlohmann::json j = { { "address", "abcdef" }, { "address_qualifier", 0 }, { e.field, g } };
            uat978_record r;
            uat978_parse(j, r);
            check(r.has(e.bit) && r.dropped == 0, "%s = %s", e.field, g);
        }
        for (const auto& bad : { nlohmann::json("TRUE"), nlohmann::json(""), nlohmann::json(true),
                nlohmann::json(1) }) {
            nlohmann::json j = { { "address", "abcdef" }, { "address_qualifier", 0 }, { e.field, bad } };
            uat978_record r;
            uat978_parse(j, r);
            check(!r.has(e.bit) && r.dropped == 1, "%s = %s dropped", e.field, bad.dump().c_str());
        }
    }

    // Bools
    for (const char *b : { "position_offset", "utc_coupled", "cdti", "acas", "acas_ra_active",
            "ident", "atc_services", "uat_in", "es_in" }) {
        for (const auto& bad : { nlohmann::json(1), nlohmann::json("true"), nlohmann::json(nullptr) }) {
            nlohmann::json j = { { "address", "abcdef" }, { "address_qualifier", 0 }, { b, bad } };
            uat978_record r;
            uat978_parse(j, r);
            check(r.dropped == 1 && r.have == 0, "%s = %s dropped", b, bad.dump().c_str());
        }
    }

    // Callsign and squawk charsets
    struct { const char *v; bool ok; const char *want; } cs[] = {
        { "N123AB", true, "N123AB" }, { "A", true, "A" }, { "12345678", true, "12345678" },
        { "AB C D  ", true, "AB C D" }, { " AB", true, " AB" }, { "        ", true, nullptr },
        { "AB.C D  ", false, nullptr }, { "N1.AB", false, nullptr }, { ".", false, nullptr },
        { "", false, nullptr }, { "123456789", false, nullptr }, { "abc", false, nullptr },
        { "AB_C", false, nullptr }, { "<b>", false, nullptr }, { "\xc3\xa9", false, nullptr },
    };
    for (const auto& c : cs) {
        nlohmann::json j = { { "address", "abcdef" }, { "address_qualifier", 0 }, { "callsign", c.v } };
        uat978_record r;
        try {
            uat978_parse(j, r);
        } catch (...) {
            check(false, "callsign '%s' threw", c.v);
            continue;
        }
        bool has = r.has(have_callsign);
        check(has == (c.want != nullptr) && r.dropped == (c.ok ? 0u : 1u) &&
                (!has || *r.callsign == c.want), "callsign '%s'", c.v);
    }
    for (const auto& sq : std::vector<std::pair<const char *, bool>>{ { "1200", true },
            { "7777", true }, { "0000", true }, { "7778", false }, { "120", false },
            { "12000", false }, { "12a0", false } }) {
        nlohmann::json j = { { "address", "abcdef" }, { "address_qualifier", 0 }, { "squawk", sq.first } };
        uat978_record r;
        uat978_parse(j, r);
        check(r.has(have_squawk) == sq.second, "squawk %s", sq.first);
    }

    // freq_khz: exactly 978000, else dropped and 978000 used
    for (const auto& fq : std::vector<std::pair<nlohmann::json, unsigned int>>{
            { 978000, 0 }, { 1090000, 1 }, { 978000.0, 1 }, { "978000", 1 }, { 977999, 1 } }) {
        nlohmann::json j = { { "address", "abcdef" }, { "address_qualifier", 0 }, { "freq_khz", fq.first } };
        uat978_record r;
        uat978_parse(j, r);
        check(r.freq_khz == 978000 && r.dropped == fq.second, "freq_khz %s",
                fq.first.dump().c_str());
    }

    // The derived fields: a record's own that disagree are counted, relay and the emitter code
    // never looked at
    struct { const char *json; unsigned int dropped; } derived[] = {
        { R"({"address":"abcdef","address_qualifier":1,"address_type":"adsb_other","icao":false,"relay":"none"})", 0 },
        { R"({"address":"abcdef","address_qualifier":1,"icao":true})", 1 },
        { R"({"address":"abcdef","address_qualifier":1,"address_type":"adsb_icao"})", 1 },
        { R"({"address":"abcdef","address_qualifier":0,"icao":"true"})", 1 },
        { R"({"address":"abcdef","address_qualifier":0,"address_type":0})", 1 },
        { R"({"address":"abcdef","address_qualifier":0,"relay":"tisb","emitter_category_code":"Q7"})", 0 },
        { R"({"address":"abcdef","address_qualifier":0,"relay":5,"emitter_category_code":null})", 0 },
    };
    for (const auto& d : derived) {
        uat978_record r;
        auto s = uat978_parse_text(d.json, r);
        check(s == status::ok && r.dropped == d.dropped, "%s: %u dropped", d.json, r.dropped);
    }
    group("every field at its edges, of the wrong type, and the derived fields");
}

static void test_identity() {
    struct { const char *json; status want; } ids[] = {
        { R"({"address":"abcdef","address_qualifier":7})", status::ok },
        { R"({"address":"ABCDEF","address_qualifier":0})", status::ok },
        { R"({"address":"000000","address_qualifier":0})", status::ok },
        { R"({"address":"ffffff","address_qualifier":3})", status::ok },
        { R"({"address":"abcde","address_qualifier":0})", status::rejected_address },
        { R"({"address":"abcdef0","address_qualifier":0})", status::rejected_address },
        { R"({"address":" abcde","address_qualifier":0})", status::rejected_address },
        { R"({"address":"0xabcd","address_qualifier":0})", status::rejected_address },
        { R"({"address":"abcdeg","address_qualifier":0})", status::rejected_address },
        { R"({"address":11259375,"address_qualifier":0})", status::rejected_address },
        { R"({"address":"abcdef","address_qualifier":8})", status::rejected_address },
        { R"({"address":"abcdef","address_qualifier":-1})", status::rejected_address },
        { R"({"address":"abcdef","address_qualifier":1.0})", status::rejected_address },
        { R"({"address":"abcdef","address_qualifier":true})", status::rejected_address },
        { R"({"address":"abcdef","address_qualifier":18446744073709551615})", status::rejected_address },
        { R"({"address":"abcdef"})", status::rejected_address },
        { R"({"address_qualifier":0})", status::rejected_address },
        { R"({})", status::rejected_address },
        { R"([])", status::rejected_json },
        { R"("x")", status::rejected_json },
        { R"(true)", status::rejected_json },
        { R"()", status::rejected_json },
        { R"({"address":"abcdef","address_qualifier":0,})", status::rejected_json },
        { R"({"address":"abcdef","address_qualifier":0,"lat":Infinity,"lon":1})", status::rejected_json },
        { R"({"address":"abcdef","address_qualifier":0,"lat":-1e400,"lon":1})", status::rejected_json },
    };
    for (const auto& i : ids) {
        uat978_record r;
        auto s = uat978_parse_text(i.json, r);
        check(s == i.want, "%s: %s, want %s", i.json, status_name(s), status_name(i.want));
        if (s != status::ok)
            check(r.address.empty() && r.have == 0, "%s: a rejected record keeps nothing", i.json);
    }

    // uat978_parse() on its own takes a parsed value
    uat978_record r;
    check(uat978_parse(nlohmann::json::array(), r) == status::rejected_address,
            "uat978_parse of an array");
    // The size limit, at the byte
    std::string pad = R"({"address":"abcdef","address_qualifier":0,"x":")";
    std::string at = pad + std::string(max_json - pad.size() - 2, 'a') + "\"}";
    std::string over = pad + std::string(max_json - pad.size() - 1, 'a') + "\"}";
    check(at.size() == max_json && uat978_parse_text(at, r) == status::ok, "4096 bytes taken");
    check(over.size() == max_json + 1 && uat978_parse_text(over, r) == status::rejected_json,
            "4097 bytes refused");
    group("identity: the address and qualifier, JSON that is none, the size limit");
}

/* ------------------------------------------------------------------------------------------- */

/* A record file's records, as tools/sdr_replay.py sends them: a "json" string as it is, anything
 * else compact; with the "# expect" line before each, if any */
struct file_record {
    int line;
    std::string type, tag, text, expect;
};

static std::vector<file_record> read_jsonl(const std::string& path) {
    std::vector<file_record> out;
    std::ifstream f(path);
    std::string line, expect;
    int n = 0;

    check(f.good(), "%s can be read", path.c_str());
    while (std::getline(f, line)) {
        n++;
        if (line.rfind("# expect ", 0) == 0) {
            expect = line.substr(9);
            continue;
        }
        if (line.empty() || line[0] == '#')
            continue;
        nlohmann::json j;
        try {
            j = nlohmann::json::parse(line);
        } catch (const std::exception& e) {
            check(false, "%s:%d is JSON (%s)", path.c_str(), n, e.what());
            continue;
        }
        if (!j.is_object() || !j.contains("type")) {
            expect.clear();
            continue;  // a pause or a flood
        }
        file_record r;
        r.line = n;
        r.type = j["type"].get<std::string>();
        r.tag = j.value("tag", "");
        r.text = j["json"].is_string() ? j["json"].get<std::string>() : j["json"].dump();
        r.expect = expect;
        expect.clear();
        out.push_back(r);
    }
    return out;
}

static void test_hostile(const std::string& dir) {
    auto recs = read_jsonl(dir + "/uat978_hostile.jsonl");
    std::map<std::string, int> counts;
    unsigned int dropped_total = 0;
    std::set<std::string> macs;

    check(recs.size() >= 40, "uat978_hostile.jsonl has %zu records", recs.size());
    for (const auto& fr : recs) {
        check(!fr.expect.empty(), "line %d has an expect line", fr.line);
        std::istringstream ss(fr.expect);
        std::string want_status;
        ss >> want_status;
        if (!want_status.empty() && want_status.back() == ':')
            want_status.pop_back();
        unsigned int want_dropped = 0;
        std::string want_mac;
        std::set<std::string> flags;
        std::string tok;
        while (ss >> tok) {
            bool last = tok.back() == ':';
            if (last)
                tok.pop_back();
            if (tok.rfind("dropped=", 0) == 0)
                want_dropped = (unsigned int) atoi(tok.c_str() + 8);
            else if (tok.rfind("mac=", 0) == 0)
                want_mac = tok.substr(4);
            else
                flags.insert(tok);
            if (last)
                break;
        }

        uat978_record r;
        auto s = uat978_parse_text(fr.text, r);
        counts[status_name(s)]++;
        check(status_name(s) == want_status, "line %d: %s, want %s", fr.line, status_name(s),
                want_status.c_str());
        if (s != status::ok)
            continue;
        dropped_total += r.dropped;
        check(r.dropped == want_dropped, "line %d: %u dropped, want %u", fr.line, r.dropped,
                want_dropped);
        std::string mac = uat_is_icao(r.qualifier) ?
            mac_text(icao_mac_reference(r.address_n)) :
            mac_text(ns_mac(uat_namespace(r.qualifier), r.address_n,
                        r.qualifier == 3 && r.tisb_site_id ? *r.tisb_site_id : 0));
        check(mac == want_mac, "line %d: MAC %s, want %s", fr.line, mac.c_str(), want_mac.c_str());
        check(macs.insert(mac).second, "line %d: a device of its own", fr.line);
        if (flags.count("nopos"))
            check(!r.has(have_position), "line %d: no position", fr.line);
        if (flags.count("nocallsign"))
            check(!r.has(have_callsign), "line %d: no callsign", fr.line);
        if (flags.count("nosquawk"))
            check(!r.has(have_squawk), "line %d: no squawk", fr.line);
        if (flags.count("noemitter"))
            check(!r.has(have_emitter_category), "line %d: no emitter category", fr.line);
        if (flags.count("nonic"))
            check(!r.has(have_nic), "line %d: no NIC", fr.line);
        if (flags.count("noicaodb"))
            check(!uat_is_icao(r.qualifier), "line %d: not an ICAO address", fr.line);
        if (flags.count("freqs=978000"))
            check(r.freq_khz == 978000, "line %d: 978000", fr.line);
    }
    printf("     hostile: %d rejected_json, %d rejected_address, %d ok, %u fields dropped\n",
            counts["rejected_json"], counts["rejected_address"], counts["ok"], dropped_total);
    check(counts["rejected_json"] >= 8 && counts["rejected_address"] >= 10 && counts["ok"] >= 20,
            "every kind of hostile record");
    group("every line of tests/sdr/uat978_hostile.jsonl, as its expect line says");

    auto good = read_jsonl(dir + "/uat978.jsonl");
    int ok = 0;
    for (const auto& fr : good) {
        uat978_record r;
        auto s = uat978_parse_text(fr.text, r);
        if (fr.type == "uat978") {
            check(s == status::ok && r.dropped == 0, "uat978.jsonl line %d (%s): %s, %u dropped",
                    fr.line, fr.tag.c_str(), status_name(s), r.dropped);
            ok++;
        }
        if (fr.tag == "nonicao")
            check(r.qualifier == 1 && mac_text(ns_mac(uat_namespace(1), r.address_n, 0)) ==
                    "02:11:A6:6E:F1:A0", "nonicao: 02:11:A6:6E:F1:A0");
        if (fr.tag == "every")
            check(r.have == (((1ull << have_count) - 1) & ~bits({ have_heading_deg,
                            have_heading_ref, have_length_m, have_width_m, have_position_offset })),
                    "every: all but the surface fields (have %llx)", (unsigned long long) r.have);
        if (fr.tag == "ground")
            check(r.has(have_heading_deg) && r.has(have_length_m) && r.has(have_position_offset),
                    "ground: the surface fields");
    }
    check(ok >= 8, "uat978.jsonl: %d uat978 records", ok);
    group("every record of tests/sdr/uat978.jsonl taken whole");
}

/* ------------------------------------------------------------------------------------------- */

static uint64_t rng_state = 0x9e3779b97f4a7c15ull;
static uint64_t rnd() {
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

/* What a record that was taken must hold, whatever was sent */
static bool sane(const uat978_record& r) {
    if (r.address.size() != 6 || r.qualifier > 7 || r.freq_khz != 978000)
        return false;
    for (char c : r.address)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
            return false;
    if (r.address_n > 0xFFFFFF || r.have >> have_count)
        return false;
    if (r.has(have_position) != (r.lat.has_value() && r.lon.has_value()))
        return false;
    if (r.lat && (!std::isfinite(*r.lat) || std::fabs(*r.lat) > 90 || std::fabs(*r.lon) > 180 ||
                (*r.lat == 0 && *r.lon == 0)))
        return false;
    if (r.callsign) {
        if (r.callsign->empty() || r.callsign->size() > 8 || r.callsign->back() == ' ')
            return false;
        for (char c : *r.callsign)
            if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || c == ' '))
                return false;
    }
    if (r.squawk && r.squawk->size() != 4)
        return false;
    if (r.length_m && (!std::isfinite(*r.length_m) || *r.length_m < 0 || *r.length_m > 100))
        return false;
    if (r.emitter_category && (*r.emitter_category < 0 || *r.emitter_category > 39))
        return false;
    if (r.gs_kt && (*r.gs_kt < 0 || *r.gs_kt > 6000))
        return false;
    if (r.track_deg && (*r.track_deg < 0 || *r.track_deg > 359))
        return false;
    return true;
}

static void test_mutations() {
    const std::string seeds[] = { ex1, ex2, every,
        R"({"address":"a66ef1","address_qualifier":1,"address_type":"adsb_other","icao":false,"relay":"none","payload_type":0,"freq_khz":978000,"rs_errors":0,"lat":37.46,"lon":-122.09,"nic":9,"alt_geo_ft":1200,"airground":"airborne_subsonic","utc_coupled":true})" };
    const char *junk[] = { "\"", "{", "}", "[", "]", ",", ":", "\\", "\\u0000", "\\ud800", "NaN",
        "1e999", "-", "0", "null", "true", "\xff", "\xc3", "\x00", " ", "9999999999999999999999" };
    int ok = 0, bad = 0, insane = 0, threw = 0;

    for (int i = 0; i < 10000; i++) {
        std::string t = seeds[rnd() % 4];
        int kind = rnd() % 4;
        if (kind == 0) {
            // flip 1-4 bytes to anything
            int n = 1 + rnd() % 4;
            for (int k = 0; k < n; k++)
                t[rnd() % t.size()] = (char) (rnd() & 0xFF);
        } else if (kind == 1) {
            t.resize(rnd() % t.size());
        } else if (kind == 2) {
            size_t at = rnd() % (t.size() + 1);
            t.insert(at, junk[rnd() % (sizeof(junk) / sizeof(junk[0]))]);
        } else {
            // a digit changed: values out of range, in a well-formed record
            for (int k = 0; k < 3; k++) {
                size_t at = rnd() % t.size();
                if (t[at] >= '0' && t[at] <= '9')
                    t[at] = (char) ('0' + rnd() % 10);
            }
            size_t colon = t.find(':', rnd() % t.size());
            if (colon != std::string::npos && rnd() % 2)
                t.insert(colon + 1, "-");
        }
        uat978_record r;
        status s;
        try {
            s = uat978_parse_text(t, r);
        } catch (...) {
            threw++;
            continue;
        }
        if (s == status::ok) {
            ok++;
            if (!sane(r))
                insane++;
        } else {
            bad++;
        }
    }
    printf("     mutations: %d taken, %d refused\n", ok, bad);
    check(threw == 0, "no mutation threw out of the parser (%d did)", threw);
    check(insane == 0, "every mutation taken holds to the ranges (%d did not)", insane);
    check(ok > 1000 && bad > 1000, "both kinds of outcome among the mutations");
    group("10000 random mutations of valid records (bytes flipped, cut, put in)");

    // Records made at random field by field: every field of the contract, and some it has not,
    // each of a random JSON type and value; every field present is taken or dropped, never both
    const char *names[] = { "payload_type", "rs_errors", "lat", "lon", "nic", "alt_baro_ft",
        "alt_geo_ft", "airground", "ns_vel_kt", "ew_vel_kt", "gs_kt", "track_deg", "heading_deg",
        "heading_ref", "vert_rate_fpm", "vert_rate_src", "length_m", "width_m", "position_offset",
        "tisb_site_id", "utc_coupled", "emitter_category", "callsign", "squawk", "emergency",
        "uat_version", "sil", "transmit_mso", "nac_p", "nac_v", "nic_baro", "cdti", "acas",
        "acas_ra_active", "ident", "atc_services", "ms_heading_ref", "alt_secondary_baro_ft",
        "alt_secondary_geo_ft", "uat_in", "es_in", "freq_khz", "address_type", "icao", "relay",
        "emitter_category_code", "unknown_field", "text" };
    int structured_bad = 0, structured_threw = 0;
    for (int i = 0; i < 5000; i++) {
        nlohmann::json j = nlohmann::json::object();
        char addr[16];
        snprintf(addr, sizeof(addr), (rnd() & 1) ? "%06x" : "%06X", (unsigned int) (rnd() & 0xFFFFFF));
        j["address"] = addr;
        j["address_qualifier"] = (int) (rnd() % 8);
        for (const char *n : names) {
            if (rnd() % 3 == 0)
                continue;
            switch (rnd() % 9) {
                case 0: j[n] = (int64_t) (rnd() % 200000) - 100000; break;
                case 1: j[n] = (int64_t) (rnd() % 64); break;
                case 2: j[n] = ((double) (rnd() % 400000) - 200000) / 1000.0; break;
                case 3: j[n] = (rnd() & 1) == 1; break;
                case 4: j[n] = nullptr; break;
                case 5: j[n] = std::string((size_t) (rnd() % 12), "AZ09 .a<"[rnd() % 8]); break;
                case 6: j[n] = nlohmann::json::array({ 1, "x" }); break;
                case 7: j[n] = (uint64_t) rnd(); break;
                default: j[n] = (rnd() & 1) ? "true" : "ground"; break;
            }
        }
        uat978_record r;
        try {
            if (uat978_parse(j, r) != status::ok || !sane(r))
                structured_bad++;
        } catch (...) {
            structured_threw++;
        }
    }
    check(structured_threw == 0, "no random record threw (%d did)", structured_threw);
    check(structured_bad == 0, "every random record taken, in range (%d not)", structured_bad);
    group("5000 records made at random, field by field");
}

int main(int argc, char **argv) {
    std::string dir;

    if (argc > 1) {
        dir = argv[1];
    } else {
        std::string self = __FILE__;
        auto slash = self.find_last_of('/');
        dir = (slash == std::string::npos ? std::string(".") : self.substr(0, slash)) + "/../sdr";
    }

    test_vias();
    test_derived();
    test_macs();
    test_ex1();
    test_ex2();
    test_ex3();
    test_every();
    test_ranges();
    test_identity();
    test_hostile(dir);
    test_mutations();
    test_1090();

    printf("%d checks\n", passes + failures);
    if (failures) {
        printf("%d FAILED\n", failures);
        return 1;
    }
    printf("ALL OK\n");
    return 0;
}
