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

/* Offline tests for kismet/radiosonde_records.h, the record parser, keys and MAC addresses of the
 * RADIOSONDE Kismet phy, on their own: no Kismet, only its nlohmann/json.hpp.
 *
 *     tests/c/run_radiosonde.sh KISMET_TREE [RECORD_FILE]
 *
 * The serial and type rules; FNV-1a-64's vectors and every example MAC of the k23 contract; the
 * iMet-4 names of the app's SondeAdapterTest (one name across re-measured frequencies, names 1 s
 * apart within 100 kHz merged, 20 s apart and 2 MHz apart not, the frequency-only key, names that
 * are no date, the table's eviction at 65 sondes); every field's range at both edges and just
 * outside them; the contract's three examples field by field; every record of
 * tests/sdr/radiosonde_hostile.jsonl against the "# expect" line before it; and 10 000 random
 * mutations of valid records (bytes changed, cut, spliced), which must neither crash nor make the
 * sanitizers speak. Each check prints PASS or FAIL; the run ends with ALL OK and exit status 0, or
 * "<n> FAILED" and 1. */

#include <cstdarg>
#include <cstdio>
#include <fstream>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include "radiosonde_records.h"

using namespace radiosonde;

static int failures, checks;

static void check(bool ok, const char *fmt, ...) {
    va_list ap;

    checks++;
    printf(ok ? "PASS " : "FAIL ");
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
    if (!ok)
        failures++;
}

/* Only failures are printed: for the checks done by the thousand */
static void quiet(bool ok, const char *fmt, ...) {
    va_list ap;

    checks++;
    if (ok)
        return;
    printf("FAIL ");
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
    failures++;
}

static std::string mac_text(const std::string& key) {
    uint8_t m[6];
    char out[18];

    mac_for_key(key, m);
    snprintf(out, sizeof(out), "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
    return out;
}

static status parse_s(const std::string& text, record& r) {
    return parse_text(text, r);
}

static const std::string example_rs41 =
    R"({"serial":"S1234567","type":"RS41","subtype":"RS41-SGP","decoder":"rs41mod","freq_hz":405300054,"snr_db":23.4,"frame":5052,"datetime":"2026-11-23T11:32:18.999Z","datetime_ref":"GPS","lat":37.66937,"lon":-121.12117,"alt_m":28560.22311,"position_ref":"GPS","vel_h_ms":17.55852,"vel_v_ms":6.83796,"heading_deg":267.70507,"temp_c":-54.3,"humidity_pct":12.1,"pressure_hpa":15.02,"sats":8,"batt_v":2.7,"tx_freq_khz":405300})";
static const std::string example_sgm =
    R"({"serial":"T2310123","type":"RS41","subtype":"RS41-SGM","decoder":"rs41mod","freq_hz":403000100,"snr_db":23.4,"frame":4321,"batt_v":2.9,"encrypted":true,"tx_freq_khz":403000})";
static const std::string example_imet4 =
    R"({"serial":"IMET4-402.0-20261123T111820Z","serial_derived":true,"type":"IMET4","decoder":"imet4iq","freq_hz":401994200,"snr_db":23.4,"frame":812,"datetime":"11:32:10Z","datetime_ref":"GPS","lat":36.92,"lon":-122.29,"alt_m":5432,"position_ref":"MSL","sats":10,"temp_c":-12.34,"humidity_pct":33.21,"pressure_hpa":512.3,"batt_v":5.1})";

static void test_identity() {
    record r;

    check(parse_s(R"({"serial":"S1","type":"RS41"})", r) == status::ok && r.have == 0 && r.dropped == 0,
            "identity alone: taken, nothing else");
    check(parse_s(std::string(R"({"serial":")") + std::string(48, '!') + R"(","type":"X"})", r) == status::ok,
            "serial of 48 characters taken");
    check(parse_s(std::string(R"({"serial":")") + std::string(49, '!') + R"(","type":"X"})", r) == status::rejected_serial,
            "serial of 49 characters refused");
    check(parse_s(R"({"serial":"~!#","type":"X"})", r) == status::ok, "serial of 0x21-0x7E taken");
    check(parse_s(R"({"serial":"a b","type":"X"})", r) == status::rejected_serial, "serial with a space refused");
    check(parse_s(R"({"serial":"a\u0000b","type":"X"})", r) == status::rejected_serial, "serial with NUL refused");
    check(parse_s(R"({"serial":"a\u007fb","type":"X"})", r) == status::rejected_serial, "serial with DEL refused");
    check(parse_s(R"({"serial":"S\u00e9","type":"X"})", r) == status::rejected_serial, "serial not ASCII refused");
    check(parse_s(R"({"serial":"","type":"X"})", r) == status::rejected_serial, "empty serial refused");
    check(parse_s(R"({"serial":12,"type":"X"})", r) == status::rejected_serial, "number serial refused");
    check(parse_s(R"({"type":"X"})", r) == status::rejected_serial, "no serial refused");
    check(parse_s(R"({"serial":"S1"})", r) == status::rejected_type, "no type refused");
    check(parse_s(R"({"serial":"S1","type":""})", r) == status::rejected_type, "empty type refused");
    check(parse_s(R"({"serial":"S1","type":"RS 41"})", r) == status::rejected_type, "type with a space refused");
    check(parse_s(R"({"serial":"S1","type":"ABCDEFGHIJKLMNOP"})", r) == status::ok, "type of 16 taken");
    check(parse_s(R"({"serial":"S1","type":"ABCDEFGHIJKLMNOPQ"})", r) == status::rejected_type, "type of 17 refused");
    check(parse_s(R"({"serial":"S1","type":"a_Z-9"})", r) == status::ok && r.type == "a_Z-9",
            "type of A-Z a-z 0-9 _ - taken as given");
    check(parse_s(R"({"serial":"S1","type":"RS41.1"})", r) == status::rejected_type, "type with a dot refused");
    check(parse_s(R"({"serial":"","type":""})", r) == status::rejected_serial, "serial looked at before type");
    for (auto t : { "RS41", "DFM", "M10", "M20", "IMET4", "IMET54", "MTS01" })
        check(known_type(t), "%s is one of the seven known types", t);
    check(!known_type("RS92") && !known_type("rs41"), "RS92 and rs41 are not known types");
    check(parse_s(R"([1])", r) == status::rejected_json && parse_s("5", r) == status::rejected_json &&
            parse_s("null", r) == status::rejected_json && parse_s("\"x\"", r) == status::rejected_json,
            "non-object JSON refused as rejected_json");
    check(parse_s(std::string(4096 - 30, ' ') + R"({"serial":"S1","type":"RS41"})", r) == status::ok,
            "a record of 4095 bytes taken");
    std::string big = R"({"serial":"S1","type":"RS41","pad":")" + std::string(4097, 'x') + "\"}";
    check(parse_s(big, r) == status::rejected_json, "a record over 4096 bytes refused unparsed");
    check(parse_s(R"({"serial":"S1","type":"RS41","lat":NaN,"lon":1})", r) == status::rejected_json,
            "NaN does not parse");
    {
        auto st = parse_s(R"({"serial":"S1","type":"RS41","lat":1e999,"lon":1})", r);
        check(st == status::rejected_json || (st == status::ok && !(r.have & have_position) && r.dropped == 1),
                "1e999: refused by the parser (%s), or dropped as not finite", status_name(st));
        printf("     (this nlohmann/json: 1e999 is %s)\n",
                st == status::rejected_json ? "a parse error, number overflow" : "infinity, dropped");
    }
}

static void test_mac() {
    check(fnv1a64("", 0) == 0xcbf29ce484222325ULL, "FNV-1a-64 of \"\" is cbf29ce484222325");
    check(fnv1a64("a", 1) == 0xaf63dc4c8601ec8cULL, "FNV-1a-64 of \"a\" is af63dc4c8601ec8c");
    const char *const examples[][2] = {
        { "S1234567", "52:7C:8F:48:4E:2C" },
        { "T2310123", "52:6E:BA:5E:EA:33" },
        { "IMET4-402.0-20261123T111820Z", "52:68:92:C3:17:E6" },
        { "IMET4-402.0", "52:75:A3:57:D1:9E" },
        { "DFM-123456", "52:80:F5:91:2C:FA" },
        { "M10-805-2-12345", "52:9E:CD:75:E2:6F" },
        { "M20-105-1-12345", "52:9B:75:0C:72:39" },
        { "IMET5-55667788", "52:F6:DD:AA:B6:91" },
        { "MTS01-10010365", "52:FE:E6:F2:43:63" },
    };
    for (const auto& e : examples)
        check(mac_text(e[0]) == e[1], "MAC of %s is %s (%s)", e[0], e[1], mac_text(e[0]).c_str());
    check(rounded_khz(405300054) == 405300 && rounded_khz(405304999) == 405300 &&
            rounded_khz(405305000) == 405310 && rounded_khz(393000000) == 393000 &&
            rounded_khz(413000000) == 413000, "freq_hz rounded to the nearest 10 kHz");
    std::vector<uint32_t> steps;
    for (uint64_t f = 393000000; f <= 413000000; f += 997)
        if (steps.empty() || steps.back() != rounded_khz(f))
            steps.push_back(rounded_khz(f));
    check(steps.size() == 2001, "393-413 MHz makes %zu frequencies of 10 kHz (2001)", steps.size());
}

static void test_imet4() {
    int64_t t;
    unsigned tenths, khz;

    check(imet4_timed_name("IMET4-402.0-20261123T111820Z", t, tenths) && t == 1795432700 && tenths == 4020,
            "IMET4-402.0-20261123T111820Z: switched on at 1795432700, 402.0 MHz");
    check(imet4_timed_name("IMET4-405.1-20190210T053613Z", t, tenths) && tenths == 4051,
            "IMET4-405.1-20190210T053613Z parses");
    check(imet4_timed_name("IMET4-402.0-20240229T000000Z", t, tenths), "29 February of a leap year parses");
    check(!imet4_timed_name("IMET4-402.0-20270229T000000Z", t, tenths), "29 February 2027 is no date");
    check(!imet4_timed_name("IMET4-402.0-20261323T111820Z", t, tenths), "month 13 is no date");
    check(!imet4_timed_name("IMET4-402.0-20261100T111820Z", t, tenths), "day 0 is no date");
    check(!imet4_timed_name("IMET4-402.0-20261131T111820Z", t, tenths), "31 November is no date");
    check(!imet4_timed_name("IMET4-402.0-20261123T241820Z", t, tenths), "hour 24 is no time");
    check(!imet4_timed_name("IMET4-402.0-20261123T116020Z", t, tenths), "minute 60 is no time");
    check(!imet4_timed_name("IMET4-402.0-20261123T111860Z", t, tenths), "second 60 is no time");
    check(!imet4_timed_name("IMET4-402.0-20261123T111820", t, tenths), "no Z, no name");
    check(!imet4_timed_name("IMET4-4020-20261123T111820Z", t, tenths), "no decimal point, no name");
    check(!imet4_timed_name("imet4-402.0-20261123T111820Z", t, tenths), "lower case, no name");
    check(imet4_freq_name("IMET4-401994", khz) && khz == 401994, "IMET4-401994 is 401994 kHz");
    check(!imet4_freq_name("IMET4-40199", khz) && !imet4_freq_name("IMET4-4019940", khz),
            "five or seven digits are no frequency name");
    check(imet4_freq_key(401994) == "IMET4-402.0" && imet4_freq_key(402049) == "IMET4-402.0" &&
            imet4_freq_key(402050) == "IMET4-402.1" && imet4_freq_key(401950) == "IMET4-402.0" &&
            imet4_freq_key(401949) == "IMET4-401.9", "frequency names keyed by their 100 kHz step, half up");

    auto rec = [](const char *serial, uint64_t freq, bool derived = true, const char *type = "IMET4") {
        record r;
        r.serial = serial;
        r.type = type;
        r.serial_derived = derived;
        r.freq_hz = freq;
        r.have = freq != 0 ? (uint32_t) have_freq : 0u;
        return r;
    };
    auto key = [](imet4_table& tab, const record& r, bool *merged = nullptr) {
        auto k = classify(r);
        if (k.kind != key_kind::imet4_timed)
            return k.key;
        return tab.resolve(r.serial, k.t, k.tenths, (r.have & have_freq) ? r.freq_hz : 0, true, merged);
    };

    imet4_table tab;
    bool merged;
    const char *first = "IMET4-402.0-20261123T111820Z";

    // SondeAdapterTest.anImet4KeepsItsNameAsItsFrequencyIsMeasuredAgain: the app keeps one name
    // as kr-sonde measures the frequency anew; Kismet keeps it on one key
    check(key(tab, rec(first, 401994200), &merged) == first && !merged, "a new iMet-4 is keyed by its name");
    check(key(tab, rec(first, 401999700), &merged) == first && !merged, "the same name at 401999700 Hz");
    check(key(tab, rec(first, 402000300), &merged) == first && !merged, "the same name at 402000300 Hz");
    check(key(tab, rec(first, 402008500), &merged) == first && !merged, "the same name at 402008500 Hz");
    check(key(tab, rec("IMET4-402.0-20261123T111821Z", 402050000), &merged) == first && merged,
            "a name 1 s later within 100 kHz is the same sonde (merged)");
    check(key(tab, rec("IMET4-402.1-20261123T111823Z", 402100000), &merged) == first && merged,
            "a name 3 s later, the frequency drifted on to 402.1 MHz: the same sonde");
    check(key(tab, rec("IMET4-402.0-20261123T111824Z", 402100000), &merged) == "IMET4-402.0-20261123T111824Z" && !merged,
            "a name 4 s after the switch-on: another sonde");
    check(key(tab, rec("IMET4-402.0-20261123T111840Z", 402000000), &merged) == "IMET4-402.0-20261123T111840Z" && !merged,
            "a name 20 s later: another sonde");
    check(key(tab, rec("IMET4-402.0-20261123T113012Z", 401994200)) == "IMET4-402.0-20261123T113012Z",
            "another iMet-4 on the same frequency, switched on later: another sonde");
    check(key(tab, rec("IMET4-404.0-20261123T111820Z", 404000400)) == "IMET4-404.0-20261123T111820Z",
            "the same switch-on time 2 MHz away: another sonde");
    // the first sonde's last frequency is 402.1 MHz now (it drifted there, above)
    check(key(tab, rec("IMET4-402.2-20261123T111820Z", 402200100)) == "IMET4-402.2-20261123T111820Z",
            "the same switch-on time 100.1 kHz from its last frequency: another sonde");
    // without freq_hz the names' tenths of MHz decide
    imet4_table tab2;
    check(key(tab2, rec("IMET4-402.0-20261123T111820Z", 0)) == "IMET4-402.0-20261123T111820Z" &&
            key(tab2, rec("IMET4-402.1-20261123T111822Z", 0)) == "IMET4-402.0-20261123T111820Z" &&
            key(tab2, rec("IMET4-402.3-20261123T111822Z", 0)) == "IMET4-402.3-20261123T111822Z",
            "without freq_hz: names within one 0.1 MHz step of the last merged, two steps apart not");
    check(key(tab, rec("IMET4-401994", 401994200)) == "IMET4-402.0", "a frequency-only name: its 100 kHz step");
    check(key(tab, rec("IMET4-402.0-20261123T111820Z", 401994200, false)) == "IMET4-402.0-20261123T111820Z" &&
            classify(rec("IMET4-402.0-20261123T111821Z", 402050000, false)).kind == key_kind::serial,
            "without serial_derived a name is the serial");
    check(classify(rec("IMET4-402.0-20261123T111821Z", 402050000, true, "RS41")).kind == key_kind::serial,
            "another type with an iMet-4 name: the serial");
    check(classify(rec("IMET4-402.0-20261323T111821Z", 402050000)).kind == key_kind::serial &&
            classify(rec("IMET4-402.0-20261323T111821Z", 402050000)).key == "IMET4-402.0-20261323T111821Z",
            "a derived name with a bad date is not parsed: keyed by itself");

    // resolve without commit learns nothing
    imet4_table tab3;
    check(tab3.resolve("IMET4-402.0-20261123T111820Z", 1795432700, 4020, 402000000, false) ==
            "IMET4-402.0-20261123T111820Z" && tab3.size() == 0, "a lookup without commit changes nothing");

    // eviction: 65 sondes, a minute apart; the first, least recently seen, is forgotten
    imet4_table tab4;
    for (int s = 0; s < 65; s++) {
        char name[40];
        snprintf(name, sizeof(name), "IMET4-402.0-20261123T%02d%02d00Z", s / 60, s % 60);
        key(tab4, rec(name, 402000000));
    }
    check(tab4.size() == 64, "the table holds 64 (%zu)", tab4.size());
    check(key(tab4, rec("IMET4-402.0-20261123T000001Z", 402000000)) == "IMET4-402.0-20261123T000001Z",
            "after the 65th the table forgot the first: a name 1 s after it is a sonde of its own");
    check(key(tab4, rec("IMET4-402.0-20261123T000201Z", 402000000)) == "IMET4-402.0-20261123T000200Z",
            "the third is still known: a name 1 s after it is it");
}

/* One field at its edges and just outside them */
struct edge {
    const char *field;
    const char *in_lo, *in_hi, *out_lo, *out_hi, *wrong;
    uint32_t bit;
};

static void test_ranges() {
    static const edge edges[] = {
        { "freq_hz", "393000000", "413000000", "392999999", "413000001", "405300000.0", have_freq },
        // snr_db has no upper bound (radiosonde.md, 2026-11-24): its second "out" is a lower one
        { "snr_db", "-50", "1e300", "-50.0001", "-1e300", "\"20\"", have_snr },
        { "frame", "0", "9007199254740992", "-1", "9007199254740993", "1.0", have_frame },
        { "vel_h_ms", "0", "200", "-0.001", "200.001", "true", have_vel_h },
        { "vel_v_ms", "-200", "200", "-200.001", "200.001", "null", have_vel_v },
        { "heading_deg", "0", "360", "-0.001", "360.001", "[1]", have_heading },
        { "temp_c", "-272.999", "99.999", "-273", "100", "{}", have_temp },
        { "humidity_pct", "0", "110", "-0.001", "110.001", "\"12\"", have_humidity },
        { "pressure_hpa", "0.001", "1199.999", "0", "1200", "\"15\"", have_pressure },
        { "sats", "0", "255", "-1", "256", "8.0", have_sats },
        { "batt_v", "0.001", "50", "0", "50.001", "\"3\"", have_batt },
        { "burst_timer_s", "0", "65534", "-1", "65535", "1.5", have_burst_timer },
        { "tx_freq_khz", "100000", "2000000", "99999", "2000001", "405300.0", have_tx_freq },
    };
    record r;

    for (const auto& e : edges) {
        auto one = [&](const char *v) {
            return parse_s(std::string(R"({"serial":"S1","type":"RS41",")") + e.field + "\":" + v + "}", r);
        };
        bool lo = one(e.in_lo) == status::ok && (r.have & e.bit) && r.dropped == 0;
        bool hi = one(e.in_hi) == status::ok && (r.have & e.bit) && r.dropped == 0;
        bool olo = one(e.out_lo) == status::ok && !(r.have & e.bit) && r.dropped == 1;
        bool ohi = one(e.out_hi) == status::ok && !(r.have & e.bit) && r.dropped == 1;
        bool w = one(e.wrong) == status::ok && !(r.have & e.bit) && r.dropped == 1;
        check(lo && hi && olo && ohi && w, "%s: %s and %s taken, %s, %s and %s dropped", e.field, e.in_lo,
                e.in_hi, e.out_lo, e.out_hi, e.wrong);
    }

    // alt_m: any finite number (radiosonde.md, 2026-11-24: no range kept); not a number dropped
    {
        auto alt = [&](const char *v) {
            return parse_s(std::string(R"({"serial":"S1","type":"RS41","alt_m":)") + v + "}", r) == status::ok;
        };
        bool in = true;
        for (const char *v : { "-1000.001", "60000.001", "-1e6", "1e6", "0" })
            in = in && alt(v) && (r.have & have_alt) && r.dropped == 0;
        bool out = alt("\"1\"") && !(r.have & have_alt) && r.dropped == 1 &&
            alt("true") && !(r.have & have_alt) && r.dropped == 1;
        for (const char *v : { "1e7", "-1e7" })
            in = in && alt(v) && (r.have & have_alt) && r.dropped == 0;
        for (const char *v : { "1.0000001e7", "-1.0000001e7", "1e300", "-1e300" })
            out = out && alt(v) && !(r.have & have_alt) && r.dropped == 1;
        check(in && out, "alt_m: -1e7..1e7 taken (-1000.001, 60000.001, -1e6, 1e6, 0, +/-1e7), past it, a string or bool dropped");
    }

    // the position: lat and lon together, in range, not 0, 0
    auto pos = [&](const char *json) { return parse_s(json, r) == status::ok; };
    check(pos(R"({"serial":"S","type":"T","lat":-90,"lon":-180})") && (r.have & have_position) &&
            pos(R"({"serial":"S","type":"T","lat":90,"lon":180})") && (r.have & have_position) &&
            pos(R"({"serial":"S","type":"T","lat":0,"lon":0.0001})") && (r.have & have_position),
            "positions at the edges taken");
    check(pos(R"({"serial":"S","type":"T","lat":90.0001,"lon":1})") && !(r.have & have_position) && r.dropped == 1 &&
            pos(R"({"serial":"S","type":"T","lat":1,"lon":-180.0001})") && !(r.have & have_position) && r.dropped == 1 &&
            pos(R"({"serial":"S","type":"T","lat":1})") && !(r.have & have_position) && r.dropped == 1 &&
            pos(R"({"serial":"S","type":"T","lon":1})") && !(r.have & have_position) && r.dropped == 1 &&
            pos(R"({"serial":"S","type":"T","lat":0,"lon":0})") && !(r.have & have_position) && r.dropped == 1 &&
            pos(R"({"serial":"S","type":"T","lat":"1","lon":1})") && !(r.have & have_position) && r.dropped == 1,
            "positions out of range, alone, 0/0 or a string dropped as one field");

    // the strings
    auto str = [&](const char *field, const std::string& v) {
        return parse_s(std::string(R"({"serial":"S","type":"T",")") + field + "\":" + v + "}", r) == status::ok &&
            r.dropped == 0;
    };
    check(str("subtype", "\"" + std::string(32, 'x') + "\"") && !str("subtype", "\"" + std::string(33, 'x') + "\"") &&
            str("subtype", "\" ~\"") && !str("subtype", "\"\"") && !str("subtype", "\"a\\tb\"") &&
            !str("subtype", "\"\\u00e9\""), "subtype: 1-32 characters 0x20-0x7E");
    check(str("decoder", "\"rs41mod\"") && str("decoder", "\"" + std::string(16, 'a') + "\"") &&
            !str("decoder", "\"" + std::string(17, 'a') + "\"") && !str("decoder", "\"Rs41\"") &&
            !str("decoder", "\"rs-41\"") && !str("decoder", "\"\""), "decoder: 1-16 of a-z 0-9 _");
    check(str("datetime", "\"2026-11-23T11:32:18.999Z\"") && str("datetime", "\"11:32:10Z\"") &&
            str("datetime", "\"" + std::string(32, '1') + "\"") && !str("datetime", "\"" + std::string(33, '1') + "\"") &&
            !str("datetime", "\"11:32 Z\"") && !str("datetime", "\"\""), "datetime: 1-32 of 0-9 T Z : . -");
    check(str("datetime_ref", "\"GPS\"") && str("datetime_ref", "\"UTC\"") && !str("datetime_ref", "\"gps\"") &&
            str("position_ref", "\"GPS\"") && str("position_ref", "\"MSL\"") && !str("position_ref", "\"AGL\""),
            "datetime_ref GPS or UTC, position_ref GPS or MSL");
    check(str("encrypted", "true") && str("encrypted", "false") && !str("encrypted", "1") &&
            str("serial_derived", "true") && !str("serial_derived", "\"true\""), "encrypted and serial_derived: booleans");
    check(parse_s(R"({"serial":"S","type":"T","unknown":1,"aux":"x","nested":{"a":[1]}})", r) == status::ok &&
            r.dropped == 0 && r.have == 0, "unknown fields ignored, not counted");
}

static void test_examples() {
    record r;
    bool ok;

    ok = parse_s(example_rs41, r) == status::ok && r.dropped == 0;
    check(ok && r.serial == "S1234567" && r.type == "RS41" && r.subtype == "RS41-SGP" && r.decoder == "rs41mod" &&
            r.freq_hz == 405300054 && r.snr_db == 23.4 && r.frame == 5052 &&
            r.datetime == "2026-11-23T11:32:18.999Z" && r.datetime_ref == "GPS" && r.lat == 37.66937 &&
            r.lon == -121.12117 && r.alt_m == 28560.22311 && r.position_ref == "GPS" && r.vel_h_ms == 17.55852 &&
            r.vel_v_ms == 6.83796 && r.heading_deg == 267.70507 && r.temp_c == -54.3 && r.humidity_pct == 12.1 &&
            r.pressure_hpa == 15.02 && r.sats == 8 && r.batt_v == 2.7 && r.tx_freq_khz == 405300,
            "the RS41-SGP example, field by field");
    check(r.have == (have_subtype | have_decoder | have_freq | have_snr | have_frame | have_datetime |
                have_datetime_ref | have_position | have_alt | have_position_ref | have_vel_h | have_vel_v |
                have_heading | have_temp | have_humidity | have_pressure | have_sats | have_batt | have_tx_freq),
            "the RS41-SGP example's have bits (%#x)", r.have);
    check(classify(r).kind == key_kind::serial && classify(r).key == "S1234567", "the RS41 is keyed by its serial");

    ok = parse_s(example_sgm, r) == status::ok && r.dropped == 0;
    check(ok && r.serial == "T2310123" && r.subtype == "RS41-SGM" && r.freq_hz == 403000100 && r.frame == 4321 &&
            r.batt_v == 2.9 && r.encrypted && r.tx_freq_khz == 403000 && !(r.have & have_position) &&
            r.have == (have_subtype | have_decoder | have_freq | have_snr | have_frame | have_batt |
                have_encrypted | have_tx_freq), "the encrypted RS41-SGM example: no position");

    ok = parse_s(example_imet4, r) == status::ok && r.dropped == 0;
    check(ok && r.serial == "IMET4-402.0-20261123T111820Z" && r.serial_derived && r.type == "IMET4" &&
            r.decoder == "imet4iq" && r.freq_hz == 401994200 && r.frame == 812 && r.datetime == "11:32:10Z" &&
            r.datetime_ref == "GPS" && r.lat == 36.92 && r.lon == -122.29 && r.alt_m == 5432 &&
            r.position_ref == "MSL" && r.sats == 10 && r.temp_c == -12.34 && r.humidity_pct == 33.21 &&
            r.pressure_hpa == 512.3 && r.batt_v == 5.1 && (r.have & have_serial_derived),
            "the iMet-4 example, field by field");
    auto k = classify(r);
    check(k.kind == key_kind::imet4_timed && k.t == 1795432700 && k.tenths == 4020,
            "the iMet-4 example: a timed name, switched on at 11:18:20 UTC, 402.0 MHz");
}

/* tests/sdr/radiosonde_hostile.jsonl: each record against the "# expect" line before it */
struct expectation {
    std::string status;
    unsigned dropped = 0;
    std::vector<std::string> missing;
};

static uint32_t bit_of(const std::string& field) {
    static const std::pair<const char *, uint32_t> bits[] = {
        { "subtype", have_subtype }, { "decoder", have_decoder }, { "freq_hz", have_freq },
        { "snr_db", have_snr }, { "frame", have_frame }, { "datetime", have_datetime },
        { "datetime_ref", have_datetime_ref }, { "lat", have_position }, { "lon", have_position },
        { "alt_m", have_alt }, { "position_ref", have_position_ref }, { "vel_h_ms", have_vel_h },
        { "vel_v_ms", have_vel_v }, { "heading_deg", have_heading }, { "temp_c", have_temp },
        { "humidity_pct", have_humidity }, { "pressure_hpa", have_pressure }, { "sats", have_sats },
        { "batt_v", have_batt }, { "burst_timer_s", have_burst_timer }, { "encrypted", have_encrypted },
        { "tx_freq_khz", have_tx_freq }, { "serial_derived", have_serial_derived },
    };
    for (const auto& b : bits)
        if (field == b.first)
            return b.second;
    return 0;
}

static void test_hostile(const char *path) {
    std::ifstream in(path);

    if (!in) {
        check(false, "%s can be read", path);
        return;
    }

    std::string line;
    expectation want;
    bool pending = false;
    int records = 0, line_no = 0;
    unsigned dropped_total = 0;
    int counts[4] = { 0, 0, 0, 0 };

    while (std::getline(in, line)) {
        line_no++;
        if (line.rfind("# expect ", 0) == 0) {
            std::istringstream ss(line.substr(9));
            std::string word;

            want = expectation();
            ss >> want.status;
            while (ss >> word && word != "--") {
                if (word.rfind("dropped=", 0) == 0) {
                    want.dropped = (unsigned) std::stoul(word.substr(8));
                } else if (word.rfind("missing=", 0) == 0) {
                    std::string list = word.substr(8), f;
                    std::istringstream ls(list);
                    while (std::getline(ls, f, ','))
                        want.missing.push_back(f);
                }
            }
            pending = true;
            continue;
        }
        if (line.empty() || line[0] == '#')
            continue;

        nlohmann::json rec = nlohmann::json::parse(line);
        std::string text;
        if (rec["json"].is_string())
            text = rec["json"].get<std::string>();
        else
            text = rec["json"].dump();

        record r;
        auto st = parse_text(text, r);
        bool ok = pending && want.status == status_name(st) && (st != status::ok || r.dropped == want.dropped);
        for (const auto& f : want.missing) {
            uint32_t b = bit_of(f);
            ok = ok && b != 0 && !(r.have & b);
        }
        check(ok, "hostile line %d: %s%s (expected %s, dropped %u; got dropped %u)", line_no, status_name(st),
                st == status::ok ? (" " + r.serial).c_str() : "", want.status.c_str(), want.dropped, r.dropped);
        if (st == status::ok)
            dropped_total += r.dropped;
        counts[(int) st]++;
        records++;
        pending = false;
    }
    printf("     %s: %d records: %d taken (%u fields dropped), %d rejected_json, %d rejected_serial, "
            "%d rejected_type\n", path, records, counts[0], dropped_total, counts[1], counts[2], counts[3]);
    check(records > 0, "the hostile file has records");
}

/* 10 000 changes of valid records: bytes flipped, cut, spliced, characters JSON cares about put
 * in. Nothing may crash or throw; the sanitizers watch for the rest. A taken record still keeps
 * the rules. */
static void test_mutations() {
    std::mt19937 rng(20261124);
    const std::string seeds[] = {
        example_rs41, example_sgm, example_imet4,
        R"({"serial":"DFM-123456","type":"DFM","subtype":"0xA:DFM09P","decoder":"dfm09mod","freq_hz":403000000,"snr_db":23.4,"frame":41530,"lat":37.1,"lon":-121.8,"alt_m":1234.5})",
        R"({"serial":"IMET4-401994","serial_derived":true,"type":"IMET4","freq_hz":401994200})",
    };
    const char specials[] = "{}[]\",:\\0123456789.eE+-tfnul \x01\x7f\xff";
    int taken = 0, bad = 0;
    imet4_table tab;

    for (int i = 0; i < 10000; i++) {
        std::string s = seeds[rng() % 5];

        switch (rng() % 5) {
            case 0:  // flip bytes
                for (int n = 1 + rng() % 4; n > 0; n--)
                    s[rng() % s.size()] ^= (char) (1 << (rng() % 8));
                break;
            case 1:  // cut
                s.resize(rng() % s.size());
                break;
            case 2:  // put special characters in
                for (int n = 1 + rng() % 4; n > 0; n--)
                    s.insert(s.begin() + (long) (rng() % (s.size() + 1)), specials[rng() % (sizeof(specials) - 1)]);
                break;
            case 3: {  // splice two records
                const std::string& o = seeds[rng() % 5];
                s = s.substr(0, rng() % s.size()) + o.substr(rng() % o.size());
                break;
            }
            case 4:  // repeat a piece
                {
                    size_t at = rng() % s.size(), len = rng() % (s.size() - at) + 1;
                    s.insert(at, s.substr(at, len));
                }
                break;
        }

        record r;
        status st;
        try {
            st = parse_text(s, r);
        } catch (...) {
            bad++;
            continue;
        }
        if (st != status::ok)
            continue;
        taken++;
        // what was taken keeps the rules
        bool rules = !r.serial.empty() && r.serial.size() <= 48 && !r.type.empty() && r.type.size() <= 16 &&
            (!(r.have & have_position) || (std::isfinite(r.lat) && std::isfinite(r.lon) && r.lat >= -90 &&
                r.lat <= 90 && r.lon >= -180 && r.lon <= 180)) &&
            (!(r.have & have_freq) || (r.freq_hz >= 393000000 && r.freq_hz <= 413000000)) &&
            (!(r.have & have_alt) || std::isfinite(r.alt_m));
        for (unsigned char c : r.serial)
            rules = rules && c >= 0x21 && c <= 0x7e;
        quiet(rules, "mutation %d broke a rule: %s", i, s.c_str());
        auto k = classify(r);
        if (k.kind == key_kind::imet4_timed)
            tab.resolve(r.serial, k.t, k.tenths, r.freq_hz, true);
        uint8_t m[6];
        mac_for_key(k.key, m);
        quiet(m[0] == 0x52, "mutation %d: MAC byte 0", i);
    }
    check(bad == 0, "10000 mutations: nothing thrown (%d taken, %d threw)", taken, bad);
    check(tab.size() <= imet4_table::capacity, "the iMet-4 table stays within 64 (%zu)", tab.size());
}

int main(int argc, char **argv) {
    const char *hostile = argc > 1 ? argv[1] : "tests/sdr/radiosonde_hostile.jsonl";

    test_identity();
    test_mac();
    test_imet4();
    test_ranges();
    test_examples();
    test_hostile(hostile);
    test_mutations();

    if (failures == 0) {
        printf("%d checks\nALL OK\n", checks);
        return 0;
    }
    printf("%d FAILED of %d checks\n", failures, checks);
    return 1;
}
