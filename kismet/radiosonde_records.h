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

#ifndef __RADIOSONDE_RECORDS_H__
#define __RADIOSONDE_RECORDS_H__

/* The RADIOSONDE phy's record parser, keys and MAC addresses (phy_radiosonde.h says what the phy
 * does). Only the C++ standard library and nlohmann/json.hpp, no Kismet type: the unit test
 * (tests/c/test_radiosonde.cc) builds it on its own.
 *
 * A record is one JSON object of the Android app's "RADIOSONDE" contract: a sonde's serial and
 * type, which identify it, and what it measured and where it was, each field optional. A field
 * that fails its type, range or character set is dropped, and counted; the rest of the record is
 * used. Only the identity -- serial and type -- refuses a whole record. Fields the parser does
 * not know are ignored: the contract adds fields, never renames them. */

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

#include "nlohmann/json.hpp"

namespace radiosonde {

/* A record longer than this is dropped unparsed */
constexpr size_t max_json_bytes = 4096;

/* Bits of radiosonde.device.have and have_last: which fields a record had (have_last) or any
 * record ever had (have). Identity fields (serial, type) are always there. */
enum have_bit : uint32_t {
    have_subtype        = 1u << 0,
    have_decoder        = 1u << 1,
    have_freq           = 1u << 2,
    have_snr            = 1u << 3,
    have_frame          = 1u << 4,
    have_datetime       = 1u << 5,
    have_datetime_ref   = 1u << 6,
    have_position       = 1u << 7,     // lat and lon, together
    have_alt            = 1u << 8,
    have_position_ref   = 1u << 9,
    have_vel_h          = 1u << 10,
    have_vel_v          = 1u << 11,
    have_heading        = 1u << 12,
    have_temp           = 1u << 13,
    have_humidity       = 1u << 14,
    have_pressure       = 1u << 15,
    have_sats           = 1u << 16,
    have_batt           = 1u << 17,
    have_burst_timer    = 1u << 18,
    have_encrypted      = 1u << 19,
    have_tx_freq        = 1u << 20,
    have_serial_derived = 1u << 21,
};

enum class status { ok, rejected_json, rejected_serial, rejected_type };

inline const char *status_name(status s) {
    switch (s) {
        case status::ok:                return "ok";
        case status::rejected_json:     return "rejected_json";
        case status::rejected_serial:   return "rejected_serial";
        case status::rejected_type:     return "rejected_type";
    }
    return "?";
}

/* One record, as the parser took it. A value is valid only when its bit is in have. */
struct record {
    std::string serial;
    std::string type;
    bool serial_derived = false;

    std::string subtype;
    std::string decoder;
    uint64_t freq_hz = 0;
    double snr_db = 0;
    int64_t frame = 0;
    std::string datetime;
    std::string datetime_ref;
    double lat = 0, lon = 0;
    double alt_m = 0;
    std::string position_ref;
    double vel_h_ms = 0, vel_v_ms = 0, heading_deg = 0;
    double temp_c = 0, humidity_pct = 0, pressure_hpa = 0;
    uint32_t sats = 0;
    double batt_v = 0;
    uint32_t burst_timer_s = 0;
    bool encrypted = false;
    uint32_t tx_freq_khz = 0;

    uint32_t have = 0;
    // Fields that were there but failed their type, range or character set
    unsigned int dropped = 0;
};

/* The seven sonde types the app's decoders name */
inline bool known_type(const std::string& t) {
    static const char *const known[] = { "RS41", "DFM", "M10", "M20", "IMET4", "IMET54", "MTS01" };

    for (auto k : known)
        if (t == k)
            return true;
    return false;
}

namespace detail {

inline bool chars_in(const std::string& s, size_t lo, size_t hi, int c_lo, int c_hi) {
    if (s.size() < lo || s.size() > hi)
        return false;
    for (unsigned char c : s)
        if (c < c_lo || c > c_hi)
            return false;
    return true;
}

inline bool type_ok(const std::string& s) {
    if (s.empty() || s.size() > 16)
        return false;
    for (unsigned char c : s)
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                    c == '_' || c == '-'))
            return false;
    return true;
}

inline bool decoder_ok(const std::string& s) {
    if (s.empty() || s.size() > 16)
        return false;
    for (unsigned char c : s)
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'))
            return false;
    return true;
}

inline bool datetime_ok(const std::string& s) {
    if (s.empty() || s.size() > 32)
        return false;
    for (unsigned char c : s)
        if (!((c >= '0' && c <= '9') || c == 'T' || c == 'Z' || c == ':' || c == '.' || c == '-'))
            return false;
    return true;
}

/* An integer field: a JSON integer (8.0 is not one) in lo..hi */
inline bool int_in(const nlohmann::json& v, int64_t lo, int64_t hi, int64_t& out) {
    if (!v.is_number_integer())
        return false;
    if (v.is_number_unsigned()) {
        uint64_t u = v.get<uint64_t>();

        if (hi < 0 || u > (uint64_t) hi)
            return false;
        out = (int64_t) u;
        return out >= lo;
    }
    int64_t s = v.get<int64_t>();

    if (s < lo || s > hi)
        return false;
    out = s;
    return true;
}

/* A number field: any JSON number, finite */
inline bool num(const nlohmann::json& v, double& out) {
    if (!v.is_number())
        return false;
    out = v.get<double>();
    return std::isfinite(out);
}

}  // namespace detail

/* Parses a record; out is reset first. The identity decides the status; the other fields go in
 * or are dropped (out.dropped). Never throws for any JSON value. */
inline status parse(const nlohmann::json& j, record& out) {
    using namespace detail;

    out = record();
    if (!j.is_object())
        return status::rejected_json;

    auto s = j.find("serial");
    if (s == j.end() || !s->is_string())
        return status::rejected_serial;
    out.serial = s->get<std::string>();
    if (!chars_in(out.serial, 1, 48, 0x21, 0x7E))
        return status::rejected_serial;

    auto t = j.find("type");
    if (t == j.end() || !t->is_string())
        return status::rejected_type;
    out.type = t->get<std::string>();
    if (!type_ok(out.type))
        return status::rejected_type;

    auto field = [&](const char *name) -> const nlohmann::json * {
        auto f = j.find(name);
        return f == j.end() ? nullptr : &*f;
    };
    auto drop = [&]() { out.dropped++; };
    const nlohmann::json *v;
    int64_t i = 0;
    double d = 0;

    if ((v = field("serial_derived")) != nullptr) {
        if (v->is_boolean()) {
            out.serial_derived = v->get<bool>();
            out.have |= have_serial_derived;
        } else {
            drop();
        }
    }

    if ((v = field("subtype")) != nullptr) {
        if (v->is_string() && chars_in(v->get_ref<const std::string&>(), 1, 32, 0x20, 0x7E)) {
            out.subtype = v->get<std::string>();
            out.have |= have_subtype;
        } else {
            drop();
        }
    }

    if ((v = field("decoder")) != nullptr) {
        if (v->is_string() && decoder_ok(v->get_ref<const std::string&>())) {
            out.decoder = v->get<std::string>();
            out.have |= have_decoder;
        } else {
            drop();
        }
    }

    if ((v = field("freq_hz")) != nullptr) {
        // 393-413 MHz: the app's own range (radiosonde.md, 2026-11-24), its windows and their
        // widest usable half width
        if (int_in(*v, 393000000, 413000000, i)) {
            out.freq_hz = (uint64_t) i;
            out.have |= have_freq;
        } else {
            drop();
        }
    }

    if ((v = field("snr_db")) != nullptr) {
        // finite, 0 or more, no upper bound (radiosonde.md, 2026-11-24); a little below 0 is
        // tolerated
        if (num(*v, d) && d >= -50) {
            out.snr_db = d;
            out.have |= have_snr;
        } else {
            drop();
        }
    }

    if ((v = field("frame")) != nullptr) {
        if (int_in(*v, 0, (int64_t) 1 << 53, i)) {
            out.frame = i;
            out.have |= have_frame;
        } else {
            drop();
        }
    }

    if ((v = field("datetime")) != nullptr) {
        if (v->is_string() && datetime_ok(v->get_ref<const std::string&>())) {
            out.datetime = v->get<std::string>();
            out.have |= have_datetime;
        } else {
            drop();
        }
    }

    if ((v = field("datetime_ref")) != nullptr) {
        if (v->is_string() && (*v == "GPS" || *v == "UTC")) {
            out.datetime_ref = v->get<std::string>();
            out.have |= have_datetime_ref;
        } else {
            drop();
        }
    }

    // The position is lat and lon together: one alone, or either out of range, drops it (one
    // field); so does 0, 0, which is no fix
    {
        auto la = field("lat"), lo = field("lon");

        if (la != nullptr || lo != nullptr) {
            double a = 0, b = 0;

            if (la != nullptr && lo != nullptr && num(*la, a) && num(*lo, b) &&
                    a >= -90 && a <= 90 && b >= -180 && b <= 180 && !(a == 0 && b == 0)) {
                out.lat = a;
                out.lon = b;
                out.have |= have_position;
            } else {
                drop();
            }
        }
    }

    if ((v = field("alt_m")) != nullptr) {
        // -1000 m to 60 000 m: below the Dead Sea shore to above any balloon's burst. One outside
        // it is a corrupt frame, would keep max_alt for good and, past 2^63, comes out of Kismet's
        // JSON serializer as INT64_MIN; it is dropped and the altitude is unknown
        if (num(*v, d) && d >= -1000.0 && d <= 60000.0) {
            out.alt_m = d;
            out.have |= have_alt;
        } else {
            drop();
        }
    }

    if ((v = field("position_ref")) != nullptr) {
        if (v->is_string() && (*v == "GPS" || *v == "MSL")) {
            out.position_ref = v->get<std::string>();
            out.have |= have_position_ref;
        } else {
            drop();
        }
    }

    if ((v = field("vel_h_ms")) != nullptr) {
        if (num(*v, d) && d >= 0 && d <= 200) {
            out.vel_h_ms = d;
            out.have |= have_vel_h;
        } else {
            drop();
        }
    }

    if ((v = field("vel_v_ms")) != nullptr) {
        if (num(*v, d) && d >= -200 && d <= 200) {
            out.vel_v_ms = d;
            out.have |= have_vel_v;
        } else {
            drop();
        }
    }

    if ((v = field("heading_deg")) != nullptr) {
        if (num(*v, d) && d >= 0 && d <= 360) {
            out.heading_deg = d;
            out.have |= have_heading;
        } else {
            drop();
        }
    }

    if ((v = field("temp_c")) != nullptr) {
        if (num(*v, d) && d > -273 && d < 100) {
            out.temp_c = d;
            out.have |= have_temp;
        } else {
            drop();
        }
    }

    if ((v = field("humidity_pct")) != nullptr) {
        if (num(*v, d) && d >= 0 && d <= 110) {
            out.humidity_pct = d;
            out.have |= have_humidity;
        } else {
            drop();
        }
    }

    if ((v = field("pressure_hpa")) != nullptr) {
        if (num(*v, d) && d > 0 && d < 1200) {
            out.pressure_hpa = d;
            out.have |= have_pressure;
        } else {
            drop();
        }
    }

    if ((v = field("sats")) != nullptr) {
        // 0 or more, no upper bound in the contract (radiosonde.md, 2026-11-24): up to what
        // radiosonde.device.sats (uint8) holds
        if (int_in(*v, 0, 255, i)) {
            out.sats = (uint32_t) i;
            out.have |= have_sats;
        } else {
            drop();
        }
    }

    if ((v = field("batt_v")) != nullptr) {
        if (num(*v, d) && d > 0 && d <= 50) {
            out.batt_v = d;
            out.have |= have_batt;
        } else {
            drop();
        }
    }

    if ((v = field("burst_timer_s")) != nullptr) {
        if (int_in(*v, 0, 65534, i)) {
            out.burst_timer_s = (uint32_t) i;
            out.have |= have_burst_timer;
        } else {
            drop();
        }
    }

    if ((v = field("encrypted")) != nullptr) {
        if (v->is_boolean()) {
            out.encrypted = v->get<bool>();
            out.have |= have_encrypted;
        } else {
            drop();
        }
    }

    if ((v = field("tx_freq_khz")) != nullptr) {
        if (int_in(*v, 100000, 2000000, i)) {
            out.tx_freq_khz = (uint32_t) i;
            out.have |= have_tx_freq;
        } else {
            drop();
        }
    }

    return status::ok;
}

/* A record's JSON text: longer than max_json_bytes, not JSON, or not an object is rejected_json.
 * JSON has no NaN: a NaN or Infinity token does not parse, and a number too large for a double
 * (1e999) parses as infinity, which parse() drops as not finite. */
inline status parse_text(const std::string& text, record& out) {
    out = record();
    if (text.size() > max_json_bytes)
        return status::rejected_json;

    nlohmann::json j;

    try {
        j = nlohmann::json::parse(text);
    } catch (const std::exception&) {
        return status::rejected_json;
    }
    return parse(j, out);
}

/* The frequency a device is heard on: freq_hz to the nearest 10 kHz, in kHz. 393-413 MHz holds
 * 2001 such steps, the most a device's frequency map can get. */
inline uint32_t rounded_khz(uint64_t freq_hz) {
    return (uint32_t) (((freq_hz + 5000) / 10000) * 10);
}

/* FNV-1a, 64 bits */
inline uint64_t fnv1a64(const void *data, size_t len, uint64_t h = 0xcbf29ce484222325ULL) {
    const unsigned char *p = static_cast<const unsigned char *>(data);

    for (size_t n = 0; n < len; n++) {
        h ^= p[n];
        h *= 0x100000001b3ULL;
    }
    return h;
}

/* A sonde's MAC address, from its serial key alone: 0x52, then the top 40 bits of FNV-1a-64 over
 * "RADIOSONDE", a 0 byte and the key. The same for a sonde whatever decoder, source or Kismet run
 * heard it; locally administered (0x52 has bit 1 set) and unicast. */
inline void mac_for_key(const std::string& key, uint8_t mac[6]) {
    static const char prefix[] = "RADIOSONDE";   // and its terminating 0, the separator
    uint64_t h = fnv1a64(prefix, sizeof(prefix));

    h = fnv1a64(key.data(), key.size(), h);
    mac[0] = 0x52;
    for (int b = 0; b < 5; b++)
        mac[1 + b] = (uint8_t) (h >> (56 - 8 * b));
}

/* iMet-4 names. The iMet-4 sends no serial; the app names one by its frequency, to 0.1 MHz, and
 * the time it was switched on, IMET4-402.0-20261123T111820Z, or by its frequency in kHz alone,
 * IMET4-401994, when a frame has no time. */

/* Days from 1970-01-01 to a date of the proleptic Gregorian calendar (H. Hinnant's
 * days_from_civil), so that no time zone or C library is involved */
inline int64_t days_from_civil(int64_t y, unsigned m, unsigned d) {
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned) (y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int64_t) doe - 719468;
}

inline bool digits(const std::string& s, size_t at, size_t n, unsigned& value) {
    value = 0;
    if (at + n > s.size())
        return false;
    for (size_t k = at; k < at + n; k++) {
        if (s[k] < '0' || s[k] > '9')
            return false;
        value = value * 10 + (unsigned) (s[k] - '0');
    }
    return true;
}

/* IMET4-<ddd.d>-<YYYYMMDD>T<HHMMSS>Z with a real date and time: the switch-on time (UTC, seconds
 * since 1970) and the frequency in tenths of a MHz */
inline bool imet4_timed_name(const std::string& s, int64_t& t, unsigned& tenths) {
    unsigned mhz = 0, dec = 0, y = 0, mo = 0, d = 0, h = 0, mi = 0, se = 0;

    if (s.size() != 28 || s.compare(0, 6, "IMET4-") != 0 || s[9] != '.' || s[11] != '-' ||
            s[20] != 'T' || s[27] != 'Z')
        return false;
    if (!digits(s, 6, 3, mhz) || !digits(s, 10, 1, dec) || !digits(s, 12, 4, y) ||
            !digits(s, 16, 2, mo) || !digits(s, 18, 2, d) || !digits(s, 21, 2, h) ||
            !digits(s, 23, 2, mi) || !digits(s, 25, 2, se))
        return false;

    static const unsigned mdays[12] = { 31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;

    if (y < 1970 || mo < 1 || mo > 12 || d < 1 || d > mdays[mo - 1] ||
            (mo == 2 && d == 29 && !leap) || h > 23 || mi > 59 || se > 59)
        return false;

    t = days_from_civil(y, mo, d) * 86400 + h * 3600 + mi * 60 + se;
    tenths = mhz * 10 + dec;
    return true;
}

/* IMET4-<dddddd>, the frequency in kHz alone */
inline bool imet4_freq_name(const std::string& s, unsigned& khz) {
    return s.size() == 12 && s.compare(0, 6, "IMET4-") == 0 && digits(s, 6, 6, khz);
}

/* The key of a frequency-only name: "an iMet-4 near that frequency", its 100 kHz step
 * (rounded half up) as MHz with one decimal: IMET4-401994 is IMET4-402.0 */
inline std::string imet4_freq_key(unsigned khz) {
    unsigned step = (khz + 50) / 100;

    return "IMET4-" + std::to_string(step / 10) + "." + std::to_string(step % 10);
}

/* The iMet-4s heard, so that the names the app gives one sonde are one device: one name across
 * the app's runs can come out a second or a 100 kHz step apart (radiosonde.md). A timed name
 * within 3 s of an entry's switch-on time and 100 kHz of its last frequency (both from freq_hz
 * when both have one, else the names' 0.1 MHz within one step) is that entry's sonde. The table
 * keeps the 64 seen last. Not thread-safe: the phy holds its own mutex around it. */
class imet4_table {
public:
    static constexpr size_t capacity = 64;
    static constexpr int64_t max_dt = 3;
    static constexpr uint64_t max_dfreq_hz = 100000;

    /* The serial key of a timed name (t, tenths, the record's freq_hz or 0). With commit the
     * table learns it: the entry found is seen now, with this frequency, or a new entry is made
     * (the least recently seen goes when it is full), and merged says whether the name was
     * another's. Without commit nothing changes: the key the record would get. */
    std::string resolve(const std::string& name, int64_t t, unsigned tenths, uint64_t freq_hz,
            bool commit, bool *merged = nullptr) {
        entry *best = nullptr;
        int64_t best_dt = 0;

        if (merged != nullptr)
            *merged = false;

        for (auto& e : entries) {
            int64_t dt = t > e.t0 ? t - e.t0 : e.t0 - t;

            if (dt > max_dt)
                continue;
            bool near;
            if (freq_hz != 0 && e.last_freq_hz != 0)
                near = (freq_hz > e.last_freq_hz ? freq_hz - e.last_freq_hz :
                        e.last_freq_hz - freq_hz) <= max_dfreq_hz;
            else
                near = (tenths > e.last_tenths ? tenths - e.last_tenths :
                        e.last_tenths - tenths) <= 1;
            if (!near)
                continue;
            if (best == nullptr || dt < best_dt || (dt == best_dt && e.last_seen > best->last_seen)) {
                best = &e;
                best_dt = dt;
            }
        }

        if (best != nullptr) {
            if (commit) {
                if (freq_hz != 0)
                    best->last_freq_hz = freq_hz;
                best->last_tenths = tenths;
                best->last_seen = ++clock;
                if (merged != nullptr)
                    *merged = name != best->key;
            }
            return best->key;
        }

        if (commit) {
            if (entries.size() >= capacity) {
                size_t oldest = 0;

                for (size_t k = 1; k < entries.size(); k++)
                    if (entries[k].last_seen < entries[oldest].last_seen)
                        oldest = k;
                entries.erase(entries.begin() + (long) oldest);
            }
            entries.push_back(entry{name, t, freq_hz, tenths, ++clock});
        }
        return name;
    }

    size_t size() const {
        return entries.size();
    }

private:
    struct entry {
        std::string key;
        int64_t t0;
        uint64_t last_freq_hz;
        unsigned last_tenths;
        uint64_t last_seen;
    };

    std::vector<entry> entries;
    uint64_t clock = 0;
};

/* What a record's serial key is, and how: the serial itself; a timed iMet-4 name, which the
 * table decides; or a frequency-only iMet-4 name's 100 kHz step */
enum class key_kind { serial, imet4_timed, imet4_freq };

struct key_info {
    key_kind kind = key_kind::serial;
    int64_t t = 0;              // imet4_timed: the switch-on time
    unsigned tenths = 0;        // imet4_timed: the name's frequency, 0.1 MHz
    std::string key;            // serial and imet4_freq: the key
};

/* How a record is keyed; a timed iMet-4 name goes to imet4_table::resolve for its key. A derived
 * name that does not parse is keyed by itself. */
inline key_info classify(const record& r) {
    key_info k;

    k.key = r.serial;
    if (!r.serial_derived || r.type != "IMET4")
        return k;

    unsigned khz = 0;

    if (imet4_timed_name(r.serial, k.t, k.tenths)) {
        k.kind = key_kind::imet4_timed;
    } else if (imet4_freq_name(r.serial, khz)) {
        k.kind = key_kind::imet4_freq;
        k.key = imet4_freq_key(khz);
    }
    return k;
}

}  // namespace radiosonde

#endif
