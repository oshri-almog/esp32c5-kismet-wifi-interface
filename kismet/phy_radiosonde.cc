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

#include "config.h"

#include <climits>
#include <cmath>
#include <memory>
#include <string>

#include "configfile.h"
#include "devicetracker.h"
#include "fmt.h"
#include "globalregistry.h"
#include "kis_httpd_registry.h"
#include "kis_net_beast_httpd.h"
#include "macaddr.h"
#include "manuf.h"
#include "messagebus.h"
#include "packetchain.h"
#include "util.h"

#include "phy_radiosonde.h"

/* The RADIOSONDE phy; phy_radiosonde.h says what it does, radiosonde_records.h how a record is
 * read and a sonde keyed. */

/* The track's length: the last points a sonde reported, the oldest dropped */
static const size_t radiosonde_track_max = 60;

/* A config option that is a whole number in lo..hi: the default when it is not set, and the
 * default with a message when it is set to something else */
static unsigned int radiosonde_opt_uint(const std::string& name, unsigned int dflt,
        unsigned int lo, unsigned int hi) {
    auto text = Globalreg::globalreg->kismet_config->fetch_opt(name);

    if (text.empty())
        return dflt;

    bool ok = text.find_first_not_of("0123456789") == std::string::npos && text.size() <= 10;
    unsigned long long v = ok ? std::stoull(text) : 0;

    if (!ok || v < lo || v > hi) {
        _MSG_ERROR("RADIOSONDE: {}={} is not a whole number from {} to {}; {} is used", name,
                text.substr(0, 32), lo, hi, dflt);
        return dflt;
    }
    return (unsigned int) v;
}

kis_radiosonde_phy::kis_radiosonde_phy(int in_phyid) :
    kis_phy_handler(in_phyid) {

    set_phy_name("RADIOSONDE");

    packetchain =
        Globalreg::fetch_mandatory_global_as<packet_chain>();
    entrytracker =
        Globalreg::fetch_mandatory_global_as<entry_tracker>();
    devicetracker =
        Globalreg::fetch_mandatory_global_as<device_tracker>();

    radiosonde_device_id =
        entrytracker->register_field("radiosonde.device",
                tracker_element_factory<radiosonde_tracked_device>(),
                "radiosonde (weather balloon)");
    radiosonde_track_point_id =
        entrytracker->register_field("radiosonde.track.point",
                tracker_element_factory<radiosonde_track_point>(),
                "a point of a radiosonde's track");
    radiosonde_status_id =
        entrytracker->register_field("radiosonde.status",
                tracker_element_factory<radiosonde_status>(),
                "RADIOSONDE records received");

    pack_comp_json = packetchain->register_packet_component("JSON");

    auto location = str_lower(Globalreg::globalreg->kismet_config->fetch_opt("radiosonde_location"));

    at_receiver = location == "receiver";
    if (!location.empty() && location != "target" && location != "receiver")
        _MSG_ERROR("RADIOSONDE: radiosonde_location={} is not target or receiver; target is used",
                location.substr(0, 32));

    max_devices = radiosonde_opt_uint("radiosonde_max_devices", 1024, 0, UINT_MAX);
    track_interval = radiosonde_opt_uint("radiosonde_track_interval", 10, 0, 3600);

    auto manufdb = Globalreg::globalreg->manufdb;
    manuf_other = manufdb->make_manuf("Radiosonde");
    for (auto t : { "RS41", "DFM", "M10", "M20", "IMET4", "IMET54", "MTS01" })
        manuf_known[t] = manufdb->make_manuf(t);

    _MSG_INFO("RADIOSONDE: radiosondes from the Android app's \"RADIOSONDE\" records; a sonde's "
            "device is {} (radiosonde_location={}), {} (radiosonde_max_devices), a track point "
            "every {} s at most (radiosonde_track_interval)",
            at_receiver ? "where it was heard from" : "where it says it is",
            at_receiver ? "receiver" : "target",
            max_devices == 0 ? std::string("no cap on the sondes") :
                fmt::format("up to {} sondes", max_devices),
            track_interval);

    // With the other phys' classifiers; JSON records of any other type are left alone
    packetchain->register_handler(&packet_handler, this, CHAINPOS_CLASSIFIER, -100);

    auto httpregistry = Globalreg::fetch_mandatory_global_as<kis_httpd_registry>();
    httpregistry->register_js_module("kismet_ui_radiosonde", "js/kismet.ui.radiosonde.js");

    auto httpd = Globalreg::fetch_mandatory_global_as<kis_net_beast_httpd>();
    httpd->register_route("/phy/RADIOSONDE/status", {"GET", "POST"}, httpd->RO_ROLE, {},
            std::make_shared<kis_net_web_tracked_endpoint>(
                [this](std::shared_ptr<kis_net_beast_httpd_connection>) -> std::shared_ptr<tracker_element> {
                    return status_record();
                }, status_mutex));
}

kis_radiosonde_phy::~kis_radiosonde_phy() {
    packetchain->remove_handler(&packet_handler, CHAINPOS_CLASSIFIER);
}

bool kis_radiosonde_phy::device_is_a(const std::shared_ptr<kis_tracked_device_base>& dev) {
    return dev->get_sub_as<radiosonde_tracked_device>(radiosonde_device_id) != nullptr;
}

std::shared_ptr<tracker_element> kis_radiosonde_phy::status_record() {
    auto s = std::make_shared<radiosonde_status>(radiosonde_status_id);

    s->set_records(n_records.load());
    s->set_rejected_json(n_rejected_json.load());
    s->set_rejected_serial(n_rejected_serial.load());
    s->set_rejected_type(n_rejected_type.load());
    s->set_rejected_capped(n_rejected_capped.load());
    s->set_fields_dropped(n_fields_dropped.load());
    s->set_imet4_merged(n_imet4_merged.load());
    s->set_max_devices(max_devices);
    s->set_track_interval(track_interval);
    s->set_location(at_receiver ? "receiver" : "target");
    return s;
}

int kis_radiosonde_phy::packet_handler(CHAINCALL_PARMS) {
    auto phy = static_cast<kis_radiosonde_phy *>(auxdata);

    if (in_pack->error || in_pack->filtered || in_pack->duplicate)
        return 0;

    auto json = in_pack->fetch<kis_json_packinfo>(phy->pack_comp_json);

    // Every JSON record of every source passes here: the type is exact ("radiosonde" is another)
    if (json == nullptr || json->type != "RADIOSONDE")
        return 0;

    // Nothing may be thrown out of a chain handler
    try {
        return phy->handle_record(in_pack, json->json_string);
    } catch (const std::exception&) {
        phy->n_rejected_json++;
        return 0;
    }
}

/* Whether the device of mac may be made: it is there already, or radiosonde_max_devices is not
 * reached. The count is the phy view's, read without its lock and before the device list's is
 * taken: approximate, as records handled at the same moment may pass it by a few, which is
 * enough for a bound on memory. */
bool kis_radiosonde_phy::room_for_new(const mac_addr& mac) {
    if (max_devices == 0)
        return true;
    if (devicetracker->fetch_device(device_key(fetch_phyname_hash(), mac)) != nullptr)
        return true;

    auto view = devicetracker->get_phy_view(fetch_phy_id());

    if (view == nullptr) {
        if (!said_no_view.exchange(true))
            _MSG_INFO("RADIOSONDE: Kismet keeps no view of each phy's devices "
                    "(track_device_phy_views=false), so radiosonde_max_devices is not applied");
        return true;
    }
    return view->get_list_sz() < max_devices;
}

int kis_radiosonde_phy::handle_record(const std::shared_ptr<kis_packet>& in_pack,
        const std::string& json) {
    using namespace radiosonde;

    n_records++;

    record r;

    switch (parse_text(json, r)) {
        case status::ok:
            break;
        case status::rejected_json:
            n_rejected_json++;
            return 0;
        case status::rejected_serial:
            n_rejected_serial++;
            return 0;
        case status::rejected_type:
            n_rejected_type++;
            return 0;
    }

    // Where the receiver was: the packet's GPS, before anything here puts the sonde's in its place
    kis_gps_packinfo receiver;
    receiver.set(in_pack->gps_info);

    // The key: a timed iMet-4 name may be another's of the same sonde. Asked first, and learnt
    // only once the record is taken: a refused record keeps nothing.
    auto ki = classify(r);
    uint64_t key_freq = (r.have & have_freq) ? r.freq_hz : 0;
    std::string key = ki.key;

    if (ki.kind == key_kind::imet4_timed) {
        kis_lock_guard<kis_mutex> lk(imet4_mutex, "radiosonde imet4 lookup");
        key = imet4.resolve(r.serial, ki.t, ki.tenths, key_freq, false);
    }

    uint8_t m[6];
    mac_for_key(key, m);
    mac_addr mac(m, 6);

    if (!room_for_new(mac)) {
        n_rejected_capped++;

        time_t now = in_pack->ts.tv_sec;
        time_t warned = cap_warned.load();

        if (now - warned >= 60 && cap_warned.compare_exchange_strong(warned, now))
            _MSG_ERROR("RADIOSONDE: {} radiosondes are tracked (radiosonde_max_devices): the "
                    "records of new ones are refused", max_devices);
        return 0;
    }

    if (ki.kind == key_kind::imet4_timed) {
        bool merged = false;
        std::string learnt;

        {
            kis_lock_guard<kis_mutex> lk(imet4_mutex, "radiosonde imet4 commit");
            learnt = imet4.resolve(r.serial, ki.t, ki.tenths, key_freq, true, &merged);
        }
        if (merged)
            n_imet4_merged++;
        // Another packet thread taught the table this sonde in between: its key
        if (learnt != key) {
            key = learnt;
            mac_for_key(key, m);
            mac = mac_addr(m, 6);
        }
    }

    n_fields_dropped += r.dropped;

    uint32_t khz = (r.have & have_freq) ? rounded_khz(r.freq_hz) : 0;

    kis_lock_guard<kis_mutex> lk(devicetracker->get_devicelist_mutex(), "radiosonde handle_record");

    in_pack->common_info.common_info_ok = true;
    in_pack->common_info.type = packet_basic_data;
    in_pack->common_info.phyid = fetch_phy_id();
    in_pack->common_info.datasize = 0;
    in_pack->common_info.freq_khz = khz;
    in_pack->common_info.channel = khz != 0 ? fmt::format("{:.3f}MHz", khz / 1000.0) : "";
    in_pack->common_info.source = mac;
    in_pack->common_info.transmitter = mac;

    // Without the location: in target mode it is the sonde's, below, never the receiver's
    unsigned int flags = UCD_UPDATE_FREQUENCIES | UCD_UPDATE_PACKETS | UCD_UPDATE_SEENBY;
    if (at_receiver)
        flags |= UCD_UPDATE_LOCATION;

    auto dev = devicetracker->update_common_device(mac, this, in_pack, flags, "Radiosonde");

    if (dev == nullptr)
        return 0;

    auto rs = dev->get_sub_as<radiosonde_tracked_device>(radiosonde_device_id);

    if (rs == nullptr) {
        rs = entrytracker->get_shared_instance_as<radiosonde_tracked_device>(radiosonde_device_id);
        dev->insert(rs);
        rs->set_serial_key(key);

        // The key and type are printable ASCII without spaces, 48 and 16 characters at most
        _MSG_INFO("Detected new radiosonde {} ({})", key, r.type);
    }

    auto mi = manuf_known.find(r.type);
    dev->set_manuf(mi != manuf_known.end() ? mi->second : manuf_other);
    dev->set_tracker_type_string(devicetracker->get_cached_devicetype("Radiosonde"));
    dev->set_devicename(key);

    update_sonde(dev, rs, r, key, receiver, in_pack);

    return 1;
}

void kis_radiosonde_phy::update_sonde(const std::shared_ptr<kis_tracked_device_base>& dev,
        const std::shared_ptr<radiosonde_tracked_device>& rs, const radiosonde::record& r,
        const std::string& key, const kis_gps_packinfo& receiver,
        const std::shared_ptr<kis_packet>& in_pack) {
    using namespace radiosonde;

    time_t now = in_pack->ts.tv_sec;
    // The packet's time to the microsecond. Kismet hands packets to any of its packet threads, so
    // a newer record can be done before an older one: a value is taken only from a record no
    // older than the one it holds, and an older record is only counted.
    uint64_t us = (uint64_t) in_pack->ts.tv_sec * 1000000 + (uint64_t) in_pack->ts.tv_usec;
    auto take = [&](uint32_t bit) -> bool {
        if (!(r.have & bit))
            return false;
        int b = __builtin_ctz(bit);
        if (us < rs->field_us[b])
            return false;
        rs->field_us[b] = us;
        return true;
    };

    rs->inc_frames();
    rs->set_have(rs->get_have() | r.have);
    if (us >= rs->last_us) {
        rs->last_us = us;
        rs->set_have_last(r.have);
        rs->set_serial(r.serial);
        rs->set_sonde_type(r.type);
        rs->set_serial_key(key);
    }

    if (take(have_serial_derived))
        rs->set_serial_derived(r.serial_derived);
    if (take(have_subtype))
        rs->set_subtype(r.subtype);
    if (take(have_decoder))
        rs->set_decoder(r.decoder);
    if (take(have_freq))
        rs->set_freq_hz(r.freq_hz);
    if (take(have_snr))
        rs->set_snr_db(r.snr_db);
    if (take(have_frame))
        rs->set_frame(r.frame);
    if (take(have_datetime))
        rs->set_datetime(r.datetime);
    if (take(have_datetime_ref))
        rs->set_datetime_ref(r.datetime_ref);
    if (take(have_alt))
        rs->set_reported_alt(r.alt_m);
    if (take(have_position_ref))
        rs->set_position_ref(r.position_ref);
    if (take(have_vel_h))
        rs->set_vel_h(r.vel_h_ms);
    if (take(have_vel_v))
        rs->set_vel_v(r.vel_v_ms);
    if (take(have_heading))
        rs->set_heading(r.heading_deg);
    if (take(have_sats))
        rs->set_sats((uint8_t) r.sats);
    if (take(have_batt))
        rs->set_batt(r.batt_v);
    if (take(have_encrypted))
        rs->set_encrypted(r.encrypted);
    if (take(have_tx_freq))
        rs->set_tx_freq_khz(r.tx_freq_khz);
    if (take(have_burst_timer)) {
        rs->set_burst_timer(r.burst_timer_s);
        rs->set_burst_timer_time(now);
    }

    bool weather = false;
    if (take(have_temp)) {
        rs->set_temp(r.temp_c);
        weather = true;
    }
    if (take(have_humidity)) {
        rs->set_humidity(r.humidity_pct);
        weather = true;
    }
    if (take(have_pressure)) {
        rs->set_pressure(r.pressure_hpa);
        weather = true;
    }
    if (weather && now > rs->get_weather_time())
        rs->set_weather_time(now);

    // The receiver's position, from the packet's GPS block (the phone's fix)
    if (receiver.gps_info_ok && us >= rs->receiver_us) {
        rs->receiver_us = us;
        rs->set_receiver_lat(receiver.lat);
        rs->set_receiver_lon(receiver.lon);
        rs->set_receiver_alt(receiver.alt);
        rs->set_receiver_time(now);
    }

    if (!(r.have & have_position))
        return;

    bool has_alt = (r.have & have_alt) != 0;
    double alt = has_alt ? r.alt_m : 0;

    if (take(have_position)) {
        rs->set_reported_lat(r.lat);
        rs->set_reported_lon(r.lon);
        rs->set_reported_time(now);
    }

    // Every record with a position counts, whatever its order
    if (has_alt && (rs->get_max_alt_time() == 0 || r.alt_m > rs->get_max_alt())) {
        rs->set_max_alt(r.alt_m);
        rs->set_max_alt_time(now);
    }

    // The track: a point per radiosonde_track_interval at most, in time order, the last 60
    auto track = rs->get_track();
    if (track != nullptr && us > rs->track_us &&
            (track->empty() || us - rs->track_us >= (uint64_t) track_interval * 1000000)) {
        auto point = std::make_shared<radiosonde_track_point>(radiosonde_track_point_id);

        point->set_time(now);
        point->set_lat(r.lat);
        point->set_lon(r.lon);
        point->set_alt(alt);
        while (track->size() >= radiosonde_track_max)
            track->erase(track->begin());
        track->push_back(point);
        rs->track_us = us;
    }

    // The device's location: the sonde's own position (target), as the ADS-B phy places an
    // aircraft; the packet keeps it after, as phy_adsb leaves an aircraft's. In receiver mode the
    // first update_common_device put the receiver's there. Where Kismet keeps a reported location
    // (R1), the sonde's goes there in both modes.
    if (us < rs->location_us)
        return;
    rs->location_us = us;

    double speed_kmh = (r.have & have_vel_h) ? r.vel_h_ms * 3.6 : 0;
    double heading = (r.have & have_heading) ? r.heading_deg : 0;
    unsigned int flags = 0;

    if (!at_receiver) {
        in_pack->gps_info.reset();
        in_pack->gps_info.gps_info_ok = true;
        in_pack->gps_info.lat = r.lat;
        in_pack->gps_info.lon = r.lon;
        in_pack->gps_info.alt = alt;
        in_pack->gps_info.speed = speed_kmh;
        in_pack->gps_info.heading = heading;
        in_pack->gps_info.fix = has_alt ? 3 : 2;
        in_pack->gps_info.tv = in_pack->ts;
        flags |= UCD_UPDATE_LOCATION;
    }
#ifdef UCD_UPDATE_REPORTED_LOCATION
    in_pack->reported_gps.set_reported(r.lat, r.lon, alt, speed_kmh, heading, has_alt ? 3 : 2,
            in_pack->ts);
    flags |= UCD_UPDATE_REPORTED_LOCATION;
#endif

    if (flags != 0)
        devicetracker->update_common_device(dev->get_macaddr(), this, in_pack, flags, "Radiosonde");
}

void kis_radiosonde_phy::load_phy_storage(shared_tracker_element in_storage,
        shared_tracker_element in_device) {
    if (in_storage == nullptr || in_device == nullptr)
        return;

    auto storage = std::static_pointer_cast<tracker_element_map>(in_storage);

    auto rsdevi = storage->find(radiosonde_device_id);

    if (rsdevi != storage->end()) {
        auto rsdev =
            std::make_shared<radiosonde_tracked_device>(radiosonde_device_id,
                    std::static_pointer_cast<tracker_element_map>(rsdevi->second));
        std::static_pointer_cast<tracker_element_map>(in_device)->insert(rsdev);
    }
}
