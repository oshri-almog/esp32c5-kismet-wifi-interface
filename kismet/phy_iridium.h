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

#ifndef __PHY_IRIDIUM_H__
#define __PHY_IRIDIUM_H__

#include "config.h"

#include <atomic>
#include <ctime>
#include <memory>
#include <string>

#include "devicetracker.h"
#include "devicetracker_component.h"
#include "globalregistry.h"
#include "kis_mutex.h"
#include "packet.h"
#include "packetchain.h"
#include "phyhandler.h"
#include "trackedcomponent.h"

#include "adsb_ext_records.h"

/* IRIDIUM: the Iridium satellites a receiver hears and what it heard of the band, from the
 * Android app's Iridium preset ("iridium_sat" and "iridium_activity" JSON records over a remote
 * rtladsb source; the Iridium contract). Aircraft heard over Iridium (its "satcom" records) are
 * the ADS-B phy's (phy_adsb_ext.h), not this one's.
 *
 * A satellite is a device: MAC 02:53:00:00:SS:A0 (SS its id), named "Iridium <id>", of type
 * "Satellite", located where its ring alerts say it is (never at the receiver); its last beam,
 * source, frequency and level, the beams it was heard on and its frames are in its
 * "iridium.satellite" record. A receiving source's activity is a device too: MAC 02:52 and the
 * low 24 bits of Kismet's Adler-32 of the source's UUID, named "Iridium activity <source name>",
 * of type "Iridium receiver", located at the receiver (its GPS block: what it describes is what
 * the receiver heard); its last interval's counts and the sums since Kismet started are in its
 * "iridium.activity" record. Nothing of any one handset is ever taken: a record with a field
 * the contract does not have is refused whole, and the kismetdb keeps only the records taken.
 * iridium_max_devices (256; 0 none) bounds the devices; /phy/IRIDIUM/status counts the records.
 *
 * Receive only, like all of Kismet: nothing here transmits. */

/* A satellite, from its iridium_sat records */
class iridium_tracked_satellite : public tracker_component {
public:
    iridium_tracked_satellite() : tracker_component() { register_fields(); reserve_fields(NULL); }
    iridium_tracked_satellite(int in_id) : tracker_component(in_id) {
        register_fields(); reserve_fields(NULL); }
    iridium_tracked_satellite(int in_id, std::shared_ptr<tracker_element_map> e) :
        tracker_component(in_id) { register_fields(); reserve_fields(e); }

    virtual uint32_t get_signature() const override {
        return adler32_checksum("iridium_tracked_satellite");
    }

    virtual std::shared_ptr<tracker_element> clone_type() noexcept override {
        using this_t = typename std::remove_pointer<decltype(this)>::type;
        auto r = std::make_shared<this_t>();
        r->set_id(this->get_id());
        return r;
    }

    __Proxy(sat_id, uint8_t, uint8_t, uint8_t, sat_id);
    __Proxy(beam_id, uint8_t, uint8_t, uint8_t, beam_id);
    __Proxy(source, std::string, std::string, std::string, source);
    __Proxy(freq_khz, uint32_t, uint32_t, uint32_t, freq_khz);
    __Proxy(level_db, double, double, double, level_db);
    __ProxyTrackable(beams, tracker_element_double_map_double, beams);
    __Proxy(frames, uint64_t, uint64_t, uint64_t, frames);
    __Proxy(ira_frames, uint64_t, uint64_t, uint64_t, ira_frames);
    __Proxy(ibc_frames, uint64_t, uint64_t, uint64_t, ibc_frames);
    __Proxy(lat, double, double, double, lat);
    __Proxy(lon, double, double, double, lon);
    __Proxy(alt_km, uint32_t, uint32_t, uint32_t, alt_km);
    __Proxy(position_time, uint64_t, time_t, time_t, position_time);
    __Proxy(last_time, uint64_t, time_t, time_t, last_time);

    uint64_t last_us = 0, position_us = 0;

protected:
    virtual void register_fields() override {
        tracker_component::register_fields();
        register_field("iridium.satellite.sat_id", "the satellite id frames name (Iridium's own "
                "numbering, not a NORAD id)", &sat_id);
        register_field("iridium.satellite.beam_id", "the spot beam of the last record", &beam_id);
        register_field("iridium.satellite.source", "the last record's frames: ira (ring alerts) "
                "or ibc (broadcasts)", &source);
        register_field("iridium.satellite.freq_khz", "the last frame's frequency", &freq_khz);
        register_field("iridium.satellite.level_db", "the last frame's magnitude (relative)",
                &level_db);
        register_field("iridium.satellite.beams", "beams heard: beam id -> when last heard",
                &beams);
        register_field("iridium.satellite.frames", "frames heard", &frames);
        register_field("iridium.satellite.ira_frames", "ring alert frames heard", &ira_frames);
        register_field("iridium.satellite.ibc_frames", "broadcast frames heard", &ibc_frames);
        register_field("iridium.satellite.lat", "sub-satellite point, from a ring alert", &lat);
        register_field("iridium.satellite.lon", "sub-satellite point, from a ring alert", &lon);
        register_field("iridium.satellite.alt_km", "altitude, km, from a ring alert (0: none yet)",
                &alt_km);
        register_field("iridium.satellite.position_time", "when the position was heard (a "
                "satellite moves about 7 km/s: one older than 60 s is not where it is)",
                &position_time);
        register_field("iridium.satellite.last_time", "time of the last record", &last_time);
    }

    std::shared_ptr<tracker_element_uint8> sat_id, beam_id;
    std::shared_ptr<tracker_element_string> source;
    std::shared_ptr<tracker_element_uint32> freq_khz, alt_km;
    std::shared_ptr<tracker_element_double> level_db, lat, lon;
    std::shared_ptr<tracker_element_double_map_double> beams;
    std::shared_ptr<tracker_element_uint64> frames, ira_frames, ibc_frames, position_time,
        last_time;
};

/* A receiving source's Iridium activity, from its iridium_activity records */
class iridium_tracked_activity : public tracker_component {
public:
    iridium_tracked_activity() : tracker_component() { register_fields(); reserve_fields(NULL); }
    iridium_tracked_activity(int in_id) : tracker_component(in_id) {
        register_fields(); reserve_fields(NULL); }
    iridium_tracked_activity(int in_id, std::shared_ptr<tracker_element_map> e) :
        tracker_component(in_id) { register_fields(); reserve_fields(e); }

    virtual uint32_t get_signature() const override {
        return adler32_checksum("iridium_tracked_activity");
    }

    virtual std::shared_ptr<tracker_element> clone_type() noexcept override {
        using this_t = typename std::remove_pointer<decltype(this)>::type;
        auto r = std::make_shared<this_t>();
        r->set_id(this->get_id());
        return r;
    }

    __Proxy(source_uuid, std::string, std::string, std::string, source_uuid);
    __Proxy(source_name, std::string, std::string, std::string, source_name);
    __Proxy(interval_s, uint64_t, uint64_t, uint64_t, interval_s);
    __Proxy(center_khz, uint64_t, uint64_t, uint64_t, center_khz);
    __Proxy(span_khz, uint64_t, uint64_t, uint64_t, span_khz);
    __Proxy(bursts_dl, uint64_t, uint64_t, uint64_t, bursts_dl);
    __Proxy(bursts_ul, uint64_t, uint64_t, uint64_t, bursts_ul);
    __Proxy(bursts_other, uint64_t, uint64_t, uint64_t, bursts_other);
    __Proxy(ul_level_db_max, double, double, double, ul_level_db_max);
    __Proxy(ul_level_db_mean, double, double, double, ul_level_db_mean);
    __Proxy(dl_level_db_max, double, double, double, dl_level_db_max);
    __Proxy(ira, uint64_t, uint64_t, uint64_t, ira);
    __Proxy(ibc, uint64_t, uint64_t, uint64_t, ibc);
    __Proxy(acars, uint64_t, uint64_t, uint64_t, acars);
    __Proxy(satellites, uint32_t, uint32_t, uint32_t, satellites);
    __Proxy(total_interval_s, uint64_t, uint64_t, uint64_t, total_interval_s);
    __Proxy(total_bursts_dl, uint64_t, uint64_t, uint64_t, total_bursts_dl);
    __Proxy(total_bursts_ul, uint64_t, uint64_t, uint64_t, total_bursts_ul);
    __Proxy(total_bursts_other, uint64_t, uint64_t, uint64_t, total_bursts_other);
    __Proxy(total_ira, uint64_t, uint64_t, uint64_t, total_ira);
    __Proxy(total_ibc, uint64_t, uint64_t, uint64_t, total_ibc);
    __Proxy(total_acars, uint64_t, uint64_t, uint64_t, total_acars);
    __Proxy(records, uint64_t, uint64_t, uint64_t, records);
    __Proxy(last_time, uint64_t, time_t, time_t, last_time);

    uint64_t last_us = 0;

protected:
    virtual void register_fields() override {
        tracker_component::register_fields();
        register_field("iridium.activity.source_uuid", "the receiving source's UUID",
                &source_uuid);
        register_field("iridium.activity.source_name", "the receiving source's name",
                &source_name);
        register_field("iridium.activity.interval_s", "the last record's interval, s",
                &interval_s);
        register_field("iridium.activity.center_khz", "the band's centre (0: not given)",
                &center_khz);
        register_field("iridium.activity.span_khz", "the band's width (0: not given)", &span_khz);
        register_field("iridium.activity.bursts_dl", "downlink bursts in the last interval",
                &bursts_dl);
        register_field("iridium.activity.bursts_ul", "uplink bursts in the last interval",
                &bursts_ul);
        register_field("iridium.activity.bursts_other",
                "bursts of no direction in the last interval", &bursts_other);
        register_field("iridium.activity.ul_level_db_max", "uplink bursts' highest magnitude",
                &ul_level_db_max);
        register_field("iridium.activity.ul_level_db_mean", "uplink bursts' mean magnitude",
                &ul_level_db_mean);
        register_field("iridium.activity.dl_level_db_max", "downlink bursts' highest magnitude",
                &dl_level_db_max);
        register_field("iridium.activity.ira", "ring alerts decoded in the last interval", &ira);
        register_field("iridium.activity.ibc", "broadcasts decoded in the last interval", &ibc);
        register_field("iridium.activity.acars", "ACARS blocks decoded in the last interval",
                &acars);
        register_field("iridium.activity.satellites", "satellites heard in the last interval",
                &satellites);
        register_field("iridium.activity.total_interval_s", "seconds the sums cover",
                &total_interval_s);
        register_field("iridium.activity.total_bursts_dl", "downlink bursts since Kismet started",
                &total_bursts_dl);
        register_field("iridium.activity.total_bursts_ul", "uplink bursts since Kismet started",
                &total_bursts_ul);
        register_field("iridium.activity.total_bursts_other", "other bursts since Kismet started",
                &total_bursts_other);
        register_field("iridium.activity.total_ira", "ring alerts since Kismet started",
                &total_ira);
        register_field("iridium.activity.total_ibc", "broadcasts since Kismet started",
                &total_ibc);
        register_field("iridium.activity.total_acars", "ACARS blocks since Kismet started",
                &total_acars);
        register_field("iridium.activity.records", "activity records taken", &records);
        register_field("iridium.activity.last_time", "time of the last record", &last_time);
    }

    std::shared_ptr<tracker_element_string> source_uuid, source_name;
    std::shared_ptr<tracker_element_uint64> interval_s, center_khz, span_khz, bursts_dl,
        bursts_ul, bursts_other, ira, ibc, acars, total_interval_s, total_bursts_dl,
        total_bursts_ul, total_bursts_other, total_ira, total_ibc, total_acars, records,
        last_time;
    std::shared_ptr<tracker_element_double> ul_level_db_max, ul_level_db_mean, dl_level_db_max;
    std::shared_ptr<tracker_element_uint32> satellites;
};

/* /phy/IRIDIUM/status */
class iridium_status : public tracker_component {
public:
    iridium_status() : tracker_component() { register_fields(); reserve_fields(NULL); }
    iridium_status(int in_id) : tracker_component(in_id) { register_fields(); reserve_fields(NULL); }
    iridium_status(int in_id, std::shared_ptr<tracker_element_map> e) :
        tracker_component(in_id) { register_fields(); reserve_fields(e); }

    virtual uint32_t get_signature() const override {
        return adler32_checksum("iridium_status");
    }

    virtual std::shared_ptr<tracker_element> clone_type() noexcept override {
        using this_t = typename std::remove_pointer<decltype(this)>::type;
        auto r = std::make_shared<this_t>();
        r->set_id(this->get_id());
        return r;
    }

    __Proxy(records_sat, uint64_t, uint64_t, uint64_t, records_sat);
    __Proxy(records_activity, uint64_t, uint64_t, uint64_t, records_activity);
    __Proxy(rejected_json, uint64_t, uint64_t, uint64_t, rejected_json);
    __Proxy(rejected_rule, uint64_t, uint64_t, uint64_t, rejected_rule);
    __Proxy(rejected_capped, uint64_t, uint64_t, uint64_t, rejected_capped);
    __Proxy(max_devices, uint64_t, uint64_t, uint64_t, max_devices);

protected:
    virtual void register_fields() override {
        tracker_component::register_fields();
        register_field("iridium.status.records_sat", "iridium_sat records received",
                &records_sat);
        register_field("iridium.status.records_activity", "iridium_activity records received",
                &records_activity);
        register_field("iridium.status.rejected_json", "refused: over 4096 bytes, not JSON, not "
                "an object, or a name twice", &rejected_json);
        register_field("iridium.status.rejected_rule", "refused whole: a field the contract does "
                "not have, a value of the wrong type or out of range, or a rule broken",
                &rejected_rule);
        register_field("iridium.status.rejected_capped", "refused: a new device while "
                "iridium_max_devices were tracked", &rejected_capped);
        register_field("iridium.status.max_devices", "iridium_max_devices (0: no cap)",
                &max_devices);
    }

    std::shared_ptr<tracker_element_uint64> records_sat, records_activity, rejected_json,
        rejected_rule, rejected_capped, max_devices;
};

class kis_iridium_phy : public kis_phy_handler {
public:
    kis_iridium_phy() :
        kis_phy_handler() { }

    kis_iridium_phy(int in_phyid);

    virtual ~kis_iridium_phy();

    virtual kis_phy_handler *create_phy_handler(int in_phyid) override {
        return new kis_iridium_phy(in_phyid);
    }

    static int packet_handler(CHAINCALL_PARMS);

    virtual void load_phy_storage(shared_tracker_element in_storage,
            shared_tracker_element in_device) override;

    virtual bool device_is_a(const std::shared_ptr<kis_tracked_device_base>& dev) override;

protected:
    void handle_sat(const std::shared_ptr<kis_packet>& in_pack,
            const adsb_ext::iridium_sat_record& r);
    void handle_activity(const std::shared_ptr<kis_packet>& in_pack,
            const adsb_ext::iridium_activity_record& r);

    bool room_for_new(const mac_addr& mac);

    std::shared_ptr<tracker_element> status_record();

    std::shared_ptr<packet_chain> packetchain;
    std::shared_ptr<entry_tracker> entrytracker;
    std::shared_ptr<device_tracker> devicetracker;

    int satellite_id, activity_id, status_id;
    int pack_comp_json, pack_comp_datasource;

    unsigned int max_devices;

    std::atomic<uint64_t> n_sat{0}, n_activity{0}, n_rejected_json{0}, n_rejected_rule{0},
        n_rejected_capped{0};
    std::atomic<time_t> cap_warned{0};

    kis_mutex status_mutex;

    std::shared_ptr<tracker_element_string> manuf;
};

#endif
