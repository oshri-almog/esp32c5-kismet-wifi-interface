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
#include <memory>
#include <string>

#include "configfile.h"
#include "devicetracker.h"
#include "fmt.h"
#include "globalregistry.h"
#include "kis_datasource.h"
#include "kis_httpd_registry.h"
#include "kis_net_beast_httpd.h"
#include "macaddr.h"
#include "manuf.h"
#include "messagebus.h"
#include "packetchain.h"
#include "util.h"

#include "phy_iridium.h"

/* The IRIDIUM phy; phy_iridium.h says what it does, adsb_ext_records.h how its records are read
 * (iridium_sat_parse, iridium_activity_parse: the Iridium contract, whole or not at all). */

kis_iridium_phy::kis_iridium_phy(int in_phyid) :
    kis_phy_handler(in_phyid) {

    set_phy_name("IRIDIUM");

    packetchain = Globalreg::fetch_mandatory_global_as<packet_chain>();
    entrytracker = Globalreg::fetch_mandatory_global_as<entry_tracker>();
    devicetracker = Globalreg::fetch_mandatory_global_as<device_tracker>();

    satellite_id =
        entrytracker->register_field("iridium.satellite",
                tracker_element_factory<iridium_tracked_satellite>(), "an Iridium satellite");
    activity_id =
        entrytracker->register_field("iridium.activity",
                tracker_element_factory<iridium_tracked_activity>(),
                "a receiving source's Iridium activity");
    status_id =
        entrytracker->register_field("iridium.status",
                tracker_element_factory<iridium_status>(), "IRIDIUM records received");

    pack_comp_json = packetchain->register_packet_component("JSON");
    pack_comp_datasource = packetchain->register_packet_component("KISDATASRC");

    max_devices = 256;
    try {
        max_devices = Globalreg::globalreg->kismet_config->fetch_opt_uint("iridium_max_devices",
                256);
    } catch (const std::exception&) {
        _MSG_ERROR("IRIDIUM: iridium_max_devices is not a number; 256 is used");
    }

    manuf = Globalreg::globalreg->manufdb->make_manuf("Iridium");

    _MSG_INFO("IRIDIUM: Iridium satellites and receivers' Iridium activity from the Android app's "
            "\"iridium_sat\" and \"iridium_activity\" records; {} (iridium_max_devices)",
            max_devices == 0 ? std::string("no cap on the devices") :
                fmt::format("up to {} devices", max_devices));

    packetchain->register_handler(&packet_handler, this, CHAINPOS_CLASSIFIER, -100);

    auto httpregistry = Globalreg::fetch_mandatory_global_as<kis_httpd_registry>();
    httpregistry->register_js_module("kismet_ui_iridium", "js/kismet.ui.iridium.js");

    auto httpd = Globalreg::fetch_mandatory_global_as<kis_net_beast_httpd>();
    httpd->register_route("/phy/IRIDIUM/status", {"GET", "POST"}, httpd->RO_ROLE, {},
            std::make_shared<kis_net_web_tracked_endpoint>(
                [this](std::shared_ptr<kis_net_beast_httpd_connection>) -> std::shared_ptr<tracker_element> {
                    return status_record();
                }, status_mutex));
}

kis_iridium_phy::~kis_iridium_phy() {
    packetchain->remove_handler(&packet_handler, CHAINPOS_CLASSIFIER);
}

bool kis_iridium_phy::device_is_a(const std::shared_ptr<kis_tracked_device_base>& dev) {
    return dev->get_sub_as<iridium_tracked_satellite>(satellite_id) != nullptr ||
        dev->get_sub_as<iridium_tracked_activity>(activity_id) != nullptr;
}

std::shared_ptr<tracker_element> kis_iridium_phy::status_record() {
    auto s = std::make_shared<iridium_status>(status_id);
    s->set_records_sat(n_sat.load());
    s->set_records_activity(n_activity.load());
    s->set_rejected_json(n_rejected_json.load());
    s->set_rejected_rule(n_rejected_rule.load());
    s->set_rejected_capped(n_rejected_capped.load());
    s->set_max_devices(max_devices);
    return s;
}

int kis_iridium_phy::packet_handler(CHAINCALL_PARMS) {
    auto phy = static_cast<kis_iridium_phy *>(auxdata);

    auto json = in_pack->fetch<kis_json_packinfo>(phy->pack_comp_json);
    if (json == nullptr)
        return 0;
    bool sat = json->type == "iridium_sat";
    if (!sat && json->type != "iridium_activity")
        return 0;

    // Not taken, but the kismetdb may still log it (a duplicate, say): only why it was not
    if (in_pack->error || in_pack->filtered || in_pack->duplicate) {
        json->json_string = adsb_ext::untaken_block(in_pack->error, in_pack->filtered);
        return 0;
    }
    (sat ? phy->n_sat : phy->n_activity)++;

    // Nothing may be thrown out of a chain handler
    try {
        nlohmann::json j;
        auto s = adsb_ext::parse_json_object(json->json_string, j);
        adsb_ext::iridium_sat_record rs;
        adsb_ext::iridium_activity_record ra;
        if (s == adsb_ext::status::ok)
            s = sat ? adsb_ext::iridium_sat_parse(j, rs) : adsb_ext::iridium_activity_parse(j, ra);
        if (s != adsb_ext::status::ok) {
            (s == adsb_ext::status::rejected_json ? phy->n_rejected_json : phy->n_rejected_rule)++;
            // The kismetdb keeps every JSON packet's block: of a refused one, only that it was
            json->json_string = fmt::format("{{\"refused\":\"{}\"}}", adsb_ext::status_name(s));
            return 0;
        }
        json->json_string = j.dump();
        if (sat)
            phy->handle_sat(in_pack, rs);
        else
            phy->handle_activity(in_pack, ra);
    } catch (const std::exception&) {
        phy->n_rejected_json++;
        json->json_string = "{\"refused\":\"rejected_json\"}";
    }
    return 0;
}

bool kis_iridium_phy::room_for_new(const mac_addr& mac) {
    if (max_devices == 0 ||
            devicetracker->fetch_device(device_key(fetch_phyname_hash(), mac)) != nullptr)
        return true;
    auto view = devicetracker->get_phy_view(fetch_phy_id());
    if (view == nullptr || view->get_list_sz() < max_devices)
        return true;
    n_rejected_capped++;
    time_t now = time(0);
    time_t last = cap_warned;
    if (now - last >= 60 && cap_warned.compare_exchange_strong(last, now))
        _MSG_ERROR("IRIDIUM: {} devices are tracked (iridium_max_devices): new ones are refused",
                max_devices);
    return false;
}

void kis_iridium_phy::handle_sat(const std::shared_ptr<kis_packet>& in_pack,
        const adsb_ext::iridium_sat_record& r) {
    auto m = adsb_ext::ns_mac(adsb_ext::ns_iridium_sat, (uint32_t) r.sat_id, 0);
    mac_addr mac(m.data(), 6);
    if (!room_for_new(mac))
        return;

    uint64_t us = (uint64_t) in_pack->ts.tv_sec * 1000000 + (uint64_t) in_pack->ts.tv_usec;
    time_t now = in_pack->ts.tv_sec;

    kis_lock_guard<kis_mutex> lk(devicetracker->get_devicelist_mutex(), "iridium sat");

    in_pack->common_info.common_info_ok = true;
    in_pack->common_info.type = packet_basic_data;
    in_pack->common_info.phyid = fetch_phy_id();
    in_pack->common_info.datasize = 0;
    in_pack->common_info.freq_khz = r.freq_khz;
    in_pack->common_info.source = mac;
    in_pack->common_info.transmitter = mac;

    // Never the receiver's location: the satellite's own, below
    auto dev = devicetracker->update_common_device(mac, this, in_pack,
            UCD_UPDATE_FREQUENCIES | UCD_UPDATE_PACKETS | UCD_UPDATE_SEENBY, "Satellite");
    if (dev == nullptr)
        return;

    auto s = dev->get_sub_as<iridium_tracked_satellite>(satellite_id);
    if (s == nullptr) {
        s = entrytracker->get_shared_instance_as<iridium_tracked_satellite>(satellite_id);
        s->set_sat_id((uint8_t) r.sat_id);
        dev->insert(s);
        _MSG_INFO("Detected new Iridium satellite {}", r.sat_id);
    }
    dev->set_manuf(manuf);
    dev->set_tracker_type_string(devicetracker->get_cached_devicetype("Satellite"));
    dev->set_devicename(fmt::format("Iridium {}", r.sat_id));

    s->set_frames(s->get_frames() + (uint64_t) r.frames);
    if (r.source == "ira")
        s->set_ira_frames(s->get_ira_frames() + (uint64_t) r.frames);
    else
        s->set_ibc_frames(s->get_ibc_frames() + (uint64_t) r.frames);
    s->get_beams()->replace((double) r.beam_id, (double) now);
    if (us >= s->last_us) {
        s->last_us = us;
        s->set_last_time(now);
        s->set_beam_id((uint8_t) r.beam_id);
        s->set_source(r.source);
        s->set_freq_khz(r.freq_khz);
        s->set_level_db(r.level_db);
    }

    if (r.has_position && us >= s->position_us) {
        s->position_us = us;
        s->set_lat(r.lat);
        s->set_lon(r.lon);
        s->set_alt_km((uint32_t) r.alt_km);
        s->set_position_time(now);
        // The satellite's own position (direct: it says where it is), as the RADIOSONDE phy
        // places a sonde; the packet keeps it after
        in_pack->gps_info.reset();
        in_pack->gps_info.gps_info_ok = true;
        in_pack->gps_info.lat = r.lat;
        in_pack->gps_info.lon = r.lon;
        in_pack->gps_info.alt = r.alt_km * 1000.0;
        in_pack->gps_info.fix = 3;
        in_pack->gps_info.tv = in_pack->ts;
        unsigned int flags = UCD_UPDATE_LOCATION;
#ifdef UCD_UPDATE_REPORTED_LOCATION
        in_pack->reported_gps.set_reported(r.lat, r.lon, r.alt_km * 1000.0, 0, 0, 3, in_pack->ts);
        flags |= UCD_UPDATE_REPORTED_LOCATION;
#endif
        devicetracker->update_common_device(mac, this, in_pack, flags, "Satellite");
    }
}

void kis_iridium_phy::handle_activity(const std::shared_ptr<kis_packet>& in_pack,
        const adsb_ext::iridium_activity_record& r) {
    auto ds = in_pack->fetch<packetchain_comp_datasource>(pack_comp_datasource);
    if (ds == nullptr || ds->ref_source == nullptr)
        return;
    auto src_uuid = ds->ref_source->get_source_uuid().as_string();
    auto src_name = ds->ref_source->get_source_name();
    uint32_t a = adler32_checksum(src_uuid);
    auto m = adsb_ext::ns_mac(adsb_ext::ns_iridium_activity, a & 0xFFFFFF, 0);
    mac_addr mac(m.data(), 6);
    if (!room_for_new(mac))
        return;

    uint64_t us = (uint64_t) in_pack->ts.tv_sec * 1000000 + (uint64_t) in_pack->ts.tv_usec;
    time_t now = in_pack->ts.tv_sec;

    kis_lock_guard<kis_mutex> lk(devicetracker->get_devicelist_mutex(), "iridium activity");

    in_pack->common_info.common_info_ok = true;
    in_pack->common_info.type = packet_basic_data;
    in_pack->common_info.phyid = fetch_phy_id();
    in_pack->common_info.datasize = 0;
    in_pack->common_info.freq_khz = r.has_band ? (double) r.center_khz : 0;
    in_pack->common_info.source = mac;
    in_pack->common_info.transmitter = mac;

    // The receiver's location: what the device describes is what the receiver heard
    unsigned int flags = UCD_UPDATE_PACKETS | UCD_UPDATE_SEENBY | UCD_UPDATE_LOCATION;
    if (r.has_band)
        flags |= UCD_UPDATE_FREQUENCIES;
    auto dev = devicetracker->update_common_device(mac, this, in_pack, flags, "Iridium receiver");
    if (dev == nullptr)
        return;

    auto ac = dev->get_sub_as<iridium_tracked_activity>(activity_id);
    if (ac == nullptr) {
        ac = entrytracker->get_shared_instance_as<iridium_tracked_activity>(activity_id);
        dev->insert(ac);
        _MSG_INFO("Detected new Iridium activity of source {}", src_name);
    }
    dev->set_manuf(manuf);
    dev->set_tracker_type_string(devicetracker->get_cached_devicetype("Iridium receiver"));
    dev->set_devicename(fmt::format("Iridium activity {}", src_name));

    ac->set_records(ac->get_records() + 1);
    ac->set_total_interval_s(ac->get_total_interval_s() + (uint64_t) r.interval_s);
    ac->set_total_bursts_dl(ac->get_total_bursts_dl() + (uint64_t) r.bursts_dl);
    ac->set_total_bursts_ul(ac->get_total_bursts_ul() + (uint64_t) r.bursts_ul);
    ac->set_total_bursts_other(ac->get_total_bursts_other() + (uint64_t) r.bursts_other);
    ac->set_total_ira(ac->get_total_ira() + (uint64_t) r.ira);
    ac->set_total_ibc(ac->get_total_ibc() + (uint64_t) r.ibc);
    ac->set_total_acars(ac->get_total_acars() + (uint64_t) r.acars);
    if (us < ac->last_us)
        return;
    ac->last_us = us;
    ac->set_last_time(now);
    ac->set_source_uuid(src_uuid);
    ac->set_source_name(src_name);
    ac->set_interval_s((uint64_t) r.interval_s);
    ac->set_center_khz(r.has_band ? (uint64_t) r.center_khz : 0);
    ac->set_span_khz(r.has_band ? (uint64_t) r.span_khz : 0);
    ac->set_bursts_dl((uint64_t) r.bursts_dl);
    ac->set_bursts_ul((uint64_t) r.bursts_ul);
    ac->set_bursts_other((uint64_t) r.bursts_other);
    ac->set_ul_level_db_max(r.has_ul ? r.ul_level_db_max : 0);
    ac->set_ul_level_db_mean(r.has_ul ? r.ul_level_db_mean : 0);
    ac->set_dl_level_db_max(r.has_dl ? r.dl_level_db_max : 0);
    ac->set_ira((uint64_t) r.ira);
    ac->set_ibc((uint64_t) r.ibc);
    ac->set_acars((uint64_t) r.acars);
    ac->set_satellites((uint32_t) r.satellites);
}

void kis_iridium_phy::load_phy_storage(shared_tracker_element in_storage,
        shared_tracker_element in_device) {
    if (in_storage == nullptr || in_device == nullptr)
        return;

    auto storage = std::static_pointer_cast<tracker_element_map>(in_storage);

    auto si = storage->find(satellite_id);
    if (si != storage->end()) {
        auto s = std::make_shared<iridium_tracked_satellite>(satellite_id,
                std::static_pointer_cast<tracker_element_map>(si->second));
        std::static_pointer_cast<tracker_element_map>(in_device)->insert(s);
    }
    auto ai = storage->find(activity_id);
    if (ai != storage->end()) {
        auto a = std::make_shared<iridium_tracked_activity>(activity_id,
                std::static_pointer_cast<tracker_element_map>(ai->second));
        std::static_pointer_cast<tracker_element_map>(in_device)->insert(a);
    }
}
