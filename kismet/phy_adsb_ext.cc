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

#include <atomic>
#include <cmath>
#include <ctime>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "configfile.h"
#include "devicetracker.h"
#include "devicetracker_view.h"
#include "entrytracker.h"
#include "fmt.h"
#include "globalregistry.h"
#include "kis_httpd_registry.h"
#include "kis_mutex.h"
#include "kis_net_beast_httpd.h"
#include "macaddr.h"
#include "messagebus.h"
#include "nlohmann/json.hpp"
#include "packet.h"
#include "packetchain.h"
#include "trackedcomponent.h"

#include "phy_adsb.h"
#include "phy_adsb_ext.h"
#include "adsb_ext_records.h"

/* The ADS-B phy's extension; phy_adsb_ext.h says what it does and why, adsb_ext_records.h holds
 * its records and their parser. A few lines -- the device name and type of an aircraft with an
 * ICAO record -- are phy_adsb.cc's own (GPL-2.0-or-later, like this file), so that the two never
 * disagree about an aircraft. */

/* ---------------------------------------------------------------------------------------------
 * The tracked records */

/* adsb.ext.uat: what an aircraft's uat978 records said. Each value is the last one received; its
 * bit in have says whether there ever was one (0 is a real value for most of them), have_last
 * which the last record had. */
class adsb_tracked_uat : public tracker_component {
public:
    adsb_tracked_uat() :
        tracker_component() {
        register_fields();
        reserve_fields(NULL);
    }

    adsb_tracked_uat(int in_id) :
        tracker_component(in_id) {
        register_fields();
        reserve_fields(NULL);
    }

    adsb_tracked_uat(int in_id, std::shared_ptr<tracker_element_map> e) :
        tracker_component(in_id) {
        register_fields();
        reserve_fields(e);
    }

    virtual uint32_t get_signature() const override {
        return adler32_checksum("adsb_tracked_uat");
    }

    virtual std::shared_ptr<tracker_element> clone_type() noexcept override {
        using this_t = typename std::remove_pointer<decltype(this)>::type;
        auto r = std::make_shared<this_t>();
        r->set_id(this->get_id());
        return r;
    }

    __Proxy(address_qualifier, uint8_t, uint8_t, uint8_t, address_qualifier);
    __Proxy(address_type, std::string, std::string, std::string, address_type);
    __Proxy(relay, std::string, std::string, std::string, relay);
    __Proxy(payload_type, uint8_t, uint8_t, uint8_t, payload_type);
    __Proxy(rs_errors, uint8_t, uint8_t, uint8_t, rs_errors);
    __Proxy(lat, double, double, double, lat);
    __Proxy(lon, double, double, double, lon);
    __Proxy(nic, uint8_t, uint8_t, uint8_t, nic);
    __Proxy(alt_baro_ft, int32_t, int32_t, int32_t, alt_baro_ft);
    __Proxy(alt_geo_ft, int32_t, int32_t, int32_t, alt_geo_ft);
    __Proxy(airground, std::string, std::string, std::string, airground);
    __Proxy(ns_vel_kt, int32_t, int32_t, int32_t, ns_vel_kt);
    __Proxy(ew_vel_kt, int32_t, int32_t, int32_t, ew_vel_kt);
    __Proxy(gs_kt, uint16_t, uint16_t, uint16_t, gs_kt);
    __Proxy(track_deg, uint16_t, uint16_t, uint16_t, track_deg);
    __Proxy(heading_deg, uint16_t, uint16_t, uint16_t, heading_deg);
    __Proxy(heading_ref, std::string, std::string, std::string, heading_ref);
    __Proxy(vert_rate_fpm, int32_t, int32_t, int32_t, vert_rate_fpm);
    __Proxy(vert_rate_src, std::string, std::string, std::string, vert_rate_src);
    __Proxy(length_m, double, double, double, length_m);
    __Proxy(width_m, double, double, double, width_m);
    __Proxy(position_offset, uint8_t, bool, bool, position_offset);
    __Proxy(tisb_site_id, uint8_t, uint8_t, uint8_t, tisb_site_id);
    __Proxy(utc_coupled, uint8_t, bool, bool, utc_coupled);
    __Proxy(emitter_category, uint8_t, uint8_t, uint8_t, emitter_category);
    __Proxy(emitter_category_code, std::string, std::string, std::string, emitter_category_code);
    __Proxy(callsign, std::string, std::string, std::string, callsign);
    __Proxy(squawk, std::string, std::string, std::string, squawk);
    __Proxy(emergency, uint8_t, uint8_t, uint8_t, emergency);
    __Proxy(uat_version, uint8_t, uint8_t, uint8_t, uat_version);
    __Proxy(sil, uint8_t, uint8_t, uint8_t, sil);
    __Proxy(transmit_mso, uint8_t, uint8_t, uint8_t, transmit_mso);
    __Proxy(nac_p, uint8_t, uint8_t, uint8_t, nac_p);
    __Proxy(nac_v, uint8_t, uint8_t, uint8_t, nac_v);
    __Proxy(nic_baro, uint8_t, uint8_t, uint8_t, nic_baro);
    __Proxy(cdti, uint8_t, bool, bool, cdti);
    __Proxy(acas, uint8_t, bool, bool, acas);
    __Proxy(acas_ra_active, uint8_t, bool, bool, acas_ra_active);
    __Proxy(ident, uint8_t, bool, bool, ident);
    __Proxy(atc_services, uint8_t, bool, bool, atc_services);
    __Proxy(ms_heading_ref, std::string, std::string, std::string, ms_heading_ref);
    __Proxy(alt_secondary_baro_ft, int32_t, int32_t, int32_t, alt_secondary_baro_ft);
    __Proxy(alt_secondary_geo_ft, int32_t, int32_t, int32_t, alt_secondary_geo_ft);
    __Proxy(uat_in, uint8_t, bool, bool, uat_in);
    __Proxy(es_in, uint8_t, bool, bool, es_in);
    __Proxy(have, uint64_t, uint64_t, uint64_t, have);
    __Proxy(have_last, uint64_t, uint64_t, uint64_t, have_last);
    __Proxy(packets, uint64_t, uint64_t, uint64_t, packets);
    __ProxyIncDec(packets, uint64_t, uint64_t, packets);
    __Proxy(last_time, uint64_t, time_t, time_t, last_time);

    // The time, in microseconds, of the packet the last values were taken from. Kismet hands
    // packets to several threads, so a newer record can be done before an older one: an older
    // one only fills in what was never had. In memory only.
    uint64_t last_us = 0;

protected:
    virtual void register_fields() override {
        tracker_component::register_fields();

        register_field("adsb.uat.address_qualifier",
                "DO-282B address qualifier (0 ICAO, 1 self-assigned, 2 TIS-B ICAO, 3 TIS-B track "
                "file, 4 vehicle, 5 fixed beacon, 6 ADS-R other, 7 reserved)", &address_qualifier);
        register_field("adsb.uat.address_type", "the qualifier's name", &address_type);
        register_field("adsb.uat.relay",
                "relayed by a ground station: none, tisb, adsr or tisb_or_adsr (from the qualifier)",
                &relay);
        register_field("adsb.uat.payload_type", "MDB payload type code", &payload_type);
        register_field("adsb.uat.rs_errors", "symbol errors Reed-Solomon corrected", &rs_errors);
        register_field("adsb.uat.lat", "latitude the aircraft reports", &lat);
        register_field("adsb.uat.lon", "longitude the aircraft reports", &lon);
        register_field("adsb.uat.nic", "navigation integrity category", &nic);
        register_field("adsb.uat.alt_baro_ft", "pressure altitude, ft", &alt_baro_ft);
        register_field("adsb.uat.alt_geo_ft", "geometric (GNSS) altitude, ft", &alt_geo_ft);
        register_field("adsb.uat.airground",
                "air/ground state: airborne_subsonic, airborne_supersonic, ground, reserved",
                &airground);
        register_field("adsb.uat.ns_vel_kt", "north/south velocity, kt, + north", &ns_vel_kt);
        register_field("adsb.uat.ew_vel_kt", "east/west velocity, kt, + east", &ew_vel_kt);
        register_field("adsb.uat.gs_kt", "ground speed, kt", &gs_kt);
        register_field("adsb.uat.track_deg", "track over ground, degrees true", &track_deg);
        register_field("adsb.uat.heading_deg", "heading, degrees (on the ground)", &heading_deg);
        register_field("adsb.uat.heading_ref", "reference of heading_deg: magnetic or true",
                &heading_ref);
        register_field("adsb.uat.vert_rate_fpm", "vertical rate, ft/min, + up", &vert_rate_fpm);
        register_field("adsb.uat.vert_rate_src", "source of the vertical rate: baro or geo",
                &vert_rate_src);
        register_field("adsb.uat.length_m", "length, m (size category, on the ground)", &length_m);
        register_field("adsb.uat.width_m", "width, m (size category, on the ground)", &width_m);
        register_field("adsb.uat.position_offset", "GPS antenna offset applied",
                &position_offset);
        register_field("adsb.uat.tisb_site_id", "TIS-B/ADS-R site ID", &tisb_site_id);
        register_field("adsb.uat.utc_coupled", "UTC coupled", &utc_coupled);
        register_field("adsb.uat.emitter_category",
                "emitter category, set * 8 + code (0-31 A0-D7; 32-39 reserved)", &emitter_category);
        register_field("adsb.uat.emitter_category_code",
                "emitter category by its 1090 MHz ADS-B name (A0-D7; \"\" for 32-39)",
                &emitter_category_code);
        register_field("adsb.uat.callsign", "flight ID / call sign", &callsign);
        register_field("adsb.uat.squawk", "Mode 3/A code", &squawk);
        register_field("adsb.uat.emergency", "emergency/priority status", &emergency);
        register_field("adsb.uat.uat_version", "UAT MOPS version", &uat_version);
        register_field("adsb.uat.sil", "source integrity level", &sil);
        register_field("adsb.uat.transmit_mso", "transmit MSO", &transmit_mso);
        register_field("adsb.uat.nac_p", "navigation accuracy category, position", &nac_p);
        register_field("adsb.uat.nac_v", "navigation accuracy category, velocity", &nac_v);
        register_field("adsb.uat.nic_baro", "barometric altitude integrity", &nic_baro);
        register_field("adsb.uat.cdti", "CDTI capability (MOPS versions 0-1)", &cdti);
        register_field("adsb.uat.acas",
                "TCAS/ACAS installed and operational (versions 0-1: TCAS/ACAS; 2+: TCAS operational)",
                &acas);
        register_field("adsb.uat.acas_ra_active", "an ACAS resolution advisory is active",
                &acas_ra_active);
        register_field("adsb.uat.ident", "IDENT active", &ident);
        register_field("adsb.uat.atc_services", "receiving ATC services", &atc_services);
        register_field("adsb.uat.ms_heading_ref", "the mode status's heading reference: true or "
                "magnetic (MOPS versions 0-1)", &ms_heading_ref);
        register_field("adsb.uat.alt_secondary_baro_ft", "secondary pressure altitude, ft",
                &alt_secondary_baro_ft);
        register_field("adsb.uat.alt_secondary_geo_ft", "secondary geometric altitude, ft",
                &alt_secondary_geo_ft);
        register_field("adsb.uat.uat_in", "receives UAT ADS-B (UAT IN; MOPS version 2+)", &uat_in);
        register_field("adsb.uat.es_in", "receives 1090ES ADS-B (1090ES IN; MOPS version 2+)",
                &es_in);
        register_field("adsb.uat.have",
                "the fields any record had, a bit each (adsb_ext_records.h: 0 payload_type, 1 "
                "rs_errors, 2 lat/lon, ... 37 alt_secondary_geo_ft, 38 uat_in, 39 es_in)", &have);
        register_field("adsb.uat.have_last", "the fields the last record had, as have",
                &have_last);
        register_field("adsb.uat.packets", "uat978 records taken", &packets);
        register_field("adsb.uat.last_time", "time of the last uat978 record", &last_time);
    }

    std::shared_ptr<tracker_element_uint8> address_qualifier;
    std::shared_ptr<tracker_element_string> address_type;
    std::shared_ptr<tracker_element_string> relay;
    std::shared_ptr<tracker_element_uint8> payload_type;
    std::shared_ptr<tracker_element_uint8> rs_errors;
    std::shared_ptr<tracker_element_double> lat;
    std::shared_ptr<tracker_element_double> lon;
    std::shared_ptr<tracker_element_uint8> nic;
    std::shared_ptr<tracker_element_int32> alt_baro_ft;
    std::shared_ptr<tracker_element_int32> alt_geo_ft;
    std::shared_ptr<tracker_element_string> airground;
    std::shared_ptr<tracker_element_int32> ns_vel_kt;
    std::shared_ptr<tracker_element_int32> ew_vel_kt;
    std::shared_ptr<tracker_element_uint16> gs_kt;
    std::shared_ptr<tracker_element_uint16> track_deg;
    std::shared_ptr<tracker_element_uint16> heading_deg;
    std::shared_ptr<tracker_element_string> heading_ref;
    std::shared_ptr<tracker_element_int32> vert_rate_fpm;
    std::shared_ptr<tracker_element_string> vert_rate_src;
    std::shared_ptr<tracker_element_double> length_m;
    std::shared_ptr<tracker_element_double> width_m;
    std::shared_ptr<tracker_element_uint8> position_offset;
    std::shared_ptr<tracker_element_uint8> tisb_site_id;
    std::shared_ptr<tracker_element_uint8> utc_coupled;
    std::shared_ptr<tracker_element_uint8> emitter_category;
    std::shared_ptr<tracker_element_string> emitter_category_code;
    std::shared_ptr<tracker_element_string> callsign;
    std::shared_ptr<tracker_element_string> squawk;
    std::shared_ptr<tracker_element_uint8> emergency;
    std::shared_ptr<tracker_element_uint8> uat_version;
    std::shared_ptr<tracker_element_uint8> sil;
    std::shared_ptr<tracker_element_uint8> transmit_mso;
    std::shared_ptr<tracker_element_uint8> nac_p;
    std::shared_ptr<tracker_element_uint8> nac_v;
    std::shared_ptr<tracker_element_uint8> nic_baro;
    std::shared_ptr<tracker_element_uint8> cdti;
    std::shared_ptr<tracker_element_uint8> acas;
    std::shared_ptr<tracker_element_uint8> acas_ra_active;
    std::shared_ptr<tracker_element_uint8> ident;
    std::shared_ptr<tracker_element_uint8> atc_services;
    std::shared_ptr<tracker_element_string> ms_heading_ref;
    std::shared_ptr<tracker_element_int32> alt_secondary_baro_ft;
    std::shared_ptr<tracker_element_int32> alt_secondary_geo_ft;
    std::shared_ptr<tracker_element_uint8> uat_in;
    std::shared_ptr<tracker_element_uint8> es_in;
    std::shared_ptr<tracker_element_uint64> have;
    std::shared_ptr<tracker_element_uint64> have_last;
    std::shared_ptr<tracker_element_uint64> packets;
    std::shared_ptr<tracker_element_uint64> last_time;
};

/* adsb.ext: how an aircraft was heard, a sub-record of the device beside phy_adsb's adsb.device */
class adsb_tracked_ext : public tracker_component {
public:
    adsb_tracked_ext() :
        tracker_component() {
        register_fields();
        reserve_fields(NULL);
    }

    adsb_tracked_ext(int in_id) :
        tracker_component(in_id) {
        register_fields();
        reserve_fields(NULL);
    }

    adsb_tracked_ext(int in_id, std::shared_ptr<tracker_element_map> e) :
        tracker_component(in_id) {
        register_fields();
        reserve_fields(e);
    }

    virtual uint32_t get_signature() const override {
        return adler32_checksum("adsb_tracked_ext");
    }

    virtual std::shared_ptr<tracker_element> clone_type() noexcept override {
        using this_t = typename std::remove_pointer<decltype(this)>::type;
        auto r = std::make_shared<this_t>();
        r->set_id(this->get_id());
        return r;
    }

    __Proxy(heard_via, uint32_t, uint32_t, uint32_t, heard_via);
    __Proxy(heard_via_names, std::string, std::string, std::string, heard_via_names);
    __Proxy(last_via, std::string, std::string, std::string, last_via);
    __Proxy(address, std::string, std::string, std::string, address);
    __Proxy(address_namespace, std::string, std::string, std::string, address_namespace);
    __Proxy(icao, uint8_t, bool, bool, icao);
    __Proxy(last_direct_time, uint64_t, time_t, time_t, last_direct_time);
    __Proxy(last_relayed_time, uint64_t, time_t, time_t, last_relayed_time);
    __Proxy(position_via, std::string, std::string, std::string, position_via);
    __ProxyDynamicTrackable(uat, adsb_tracked_uat, uat, uat_id);

    // In microseconds, in memory only: the packets the last via, the last direct and relayed
    // hearing, the last position applied and the last direct position (1090 MHz or UAT) came in
    uint64_t via_us = 0, direct_us = 0, relayed_us = 0, position_us = 0, direct_position_us = 0;

    // phy_adsb's CPR halves of the aircraft after the last 1090 MHz packet the tag saw
    adsb_ext::cpr_halves cpr;

protected:
    virtual void register_fields() override {
        tracker_component::register_fields();

        register_field("adsb.ext.heard_via",
                "the links the aircraft was heard on, a bit each: 1 1090 MHz, 2 UAT, 4 TIS-B, "
                "8 ADS-R, 16 TIS-B/ADS-R (FLARM 32, OGN 64, ADS-L 128, VDL2 256, ACARS 512, HFDL "
                "1024, SATCOM 2048 to come)", &heard_via);
        register_field("adsb.ext.heard_via_names", "heard_via by name, \"1090, UAT\"",
                &heard_via_names);
        register_field("adsb.ext.last_via", "the link of the last record", &last_via);
        register_field("adsb.ext.address", "the 24-bit address, 6 hex digits", &address);
        register_field("adsb.ext.address_namespace",
                "what kind of address it is: icao, or a namespace of its own (uat_other, "
                "uat_tisb_trackfile, uat_vehicle, uat_fixed_beacon, uat_adsr_other, uat_reserved)",
                &address_namespace);
        register_field("adsb.ext.icao",
                "the address is an ICAO address (looked up in the ICAO database)", &icao);
        register_field("adsb.ext.last_direct_time",
                "time the aircraft was last heard directly: 1090 MHz, UAT (0: never)",
                &last_direct_time);
        register_field("adsb.ext.last_relayed_time",
                "time a ground station last relayed it: TIS-B, ADS-R (0: never)",
                &last_relayed_time);
        register_field("adsb.ext.position_via",
                "the link of the last position the extension gave the device (\"\": none, or a "
                "1090 MHz one of the ADS-B phy since)",
                &position_via);
        uat_id = register_dynamic_field("adsb.ext.uat",
                "what the aircraft's UAT 978 MHz records said", &uat);
    }

    std::shared_ptr<tracker_element_uint32> heard_via;
    std::shared_ptr<tracker_element_string> heard_via_names;
    std::shared_ptr<tracker_element_string> last_via;
    std::shared_ptr<tracker_element_string> address;
    std::shared_ptr<tracker_element_string> address_namespace;
    std::shared_ptr<tracker_element_uint8> icao;
    std::shared_ptr<tracker_element_uint64> last_direct_time;
    std::shared_ptr<tracker_element_uint64> last_relayed_time;
    std::shared_ptr<tracker_element_string> position_via;
    int uat_id;
    std::shared_ptr<adsb_tracked_uat> uat;
};

/* /phy/ADSB/ext/status: what the extension took and refused */
class adsb_ext_status : public tracker_component {
public:
    adsb_ext_status() :
        tracker_component() {
        register_fields();
        reserve_fields(NULL);
    }

    adsb_ext_status(int in_id) :
        tracker_component(in_id) {
        register_fields();
        reserve_fields(NULL);
    }

    adsb_ext_status(int in_id, std::shared_ptr<tracker_element_map> e) :
        tracker_component(in_id) {
        register_fields();
        reserve_fields(e);
    }

    virtual uint32_t get_signature() const override {
        return adler32_checksum("adsb_ext_status");
    }

    virtual std::shared_ptr<tracker_element> clone_type() noexcept override {
        using this_t = typename std::remove_pointer<decltype(this)>::type;
        auto r = std::make_shared<this_t>();
        r->set_id(this->get_id());
        return r;
    }

    __Proxy(records, uint64_t, uint64_t, uint64_t, records);
    __Proxy(records_uat978, uint64_t, uint64_t, uint64_t, records_uat978);
    __Proxy(rejected_json, uint64_t, uint64_t, uint64_t, rejected_json);
    __Proxy(rejected_address, uint64_t, uint64_t, uint64_t, rejected_address);
    __Proxy(rejected_capped, uint64_t, uint64_t, uint64_t, rejected_capped);
    __Proxy(fields_dropped, uint64_t, uint64_t, uint64_t, fields_dropped);
    __Proxy(relayed_held, uint64_t, uint64_t, uint64_t, relayed_held);
    __Proxy(tagged_1090, uint64_t, uint64_t, uint64_t, tagged_1090);
    __Proxy(positions_1090, uint64_t, uint64_t, uint64_t, positions_1090);
    __Proxy(max_devices, uint64_t, uint64_t, uint64_t, max_devices);

protected:
    virtual void register_fields() override {
        tracker_component::register_fields();

        register_field("adsb.ext.status.records",
                "records of the extension's JSON types (uat978), whatever became of them",
                &records);
        register_field("adsb.ext.status.records_uat978", "uat978 records", &records_uat978);
        register_field("adsb.ext.status.rejected_json",
                "records refused unparsed: over 4096 bytes, not JSON, or not a JSON object",
                &rejected_json);
        register_field("adsb.ext.status.rejected_address",
                "records refused for their address or address qualifier", &rejected_address);
        register_field("adsb.ext.status.rejected_capped",
                "records of new aircraft refused while the ADSB phy held adsb_ext_max_devices",
                &rejected_capped);
        register_field("adsb.ext.status.fields_dropped",
                "fields dropped from the records taken: of the wrong type, range or charset",
                &fields_dropped);
        register_field("adsb.ext.status.relayed_held",
                "relayed positions (TIS-B, ADS-R) not used: the aircraft gave a position "
                "directly (1090 MHz, UAT) in the 10 s before", &relayed_held);
        register_field("adsb.ext.status.tagged_1090",
                "1090 MHz packets the ADS-B phy made something of, tagged heard via 1090 (or "
                "TIS-B, ADS-R for a ground station's DF18)", &tagged_1090);
        register_field("adsb.ext.status.positions_1090",
                "1090 MHz packets the ADS-B phy decoded an aircraft's position from (which hold "
                "its relayed positions for 10 s)", &positions_1090);
        register_field("adsb.ext.status.max_devices",
                "adsb_ext_max_devices: no new aircraft from the extension once the ADSB phy has "
                "this many (0: no cap)", &max_devices);
    }

    std::shared_ptr<tracker_element_uint64> records;
    std::shared_ptr<tracker_element_uint64> records_uat978;
    std::shared_ptr<tracker_element_uint64> rejected_json;
    std::shared_ptr<tracker_element_uint64> rejected_address;
    std::shared_ptr<tracker_element_uint64> rejected_capped;
    std::shared_ptr<tracker_element_uint64> fields_dropped;
    std::shared_ptr<tracker_element_uint64> relayed_held;
    std::shared_ptr<tracker_element_uint64> tagged_1090;
    std::shared_ptr<tracker_element_uint64> positions_1090;
    std::shared_ptr<tracker_element_uint64> max_devices;
};

/* ---------------------------------------------------------------------------------------------
 * The type table */

/* What every type's parser makes of a record, and apply() takes */
struct adsb_ext_target {
    bool icao = false;              // an ICAO address: keyed through icao_to_mac()
    uint32_t address = 0;           // 24 bits
    uint8_t ns = 0;                 // the namespace byte of a non-ICAO address
    uint8_t sub = 0;                // its sub-namespace, 0-15
    const char *ns_name = "icao";   // adsb.ext.address_namespace
    const char *label = "";         // the first word of a non-ICAO device's name
    uint32_t via = 0;               // one adsb_ext::via_* bit
    uint32_t freq_khz = 0;
    std::optional<adsb_ext::position> pos;
    std::optional<std::string> callsign;
    // The non-ICAO device type by qualifier, when its emitter category says nothing
    const char *fallback_type = "Aircraft";
    // Writes the type's own sub-record (adsb.ext.uat for uat978), given the packet's time in
    // microseconds and seconds; returns the aircraft's emitter category code ("" none), for the
    // device type of a non-ICAO aircraft
    std::function<std::string (const std::shared_ptr<adsb_tracked_ext>&, uint64_t, time_t)> write;
};

class kis_adsb_ext_state;

struct adsb_ext_type {
    const char *json_type;              // the JSON block's type, exact
    const uint32_t *freq_khz;           // the frequencies a record may name, 0-terminated
    uint32_t default_freq_khz;          // used when the record's is not one of them
    // record -> target; dropped is the number of the record's fields that were dropped
    adsb_ext::status (*parse)(const nlohmann::json& rec, adsb_ext_target& out,
            unsigned int& dropped);
    std::atomic<uint64_t> kis_adsb_ext_state::*counter;    // its records, for the status
};

/* uat978: UAT 978 MHz downlink */
static std::string write_uat(const std::shared_ptr<adsb_tracked_ext>& ext,
        const adsb_ext::uat978_record& r, uint64_t us, time_t now) {
    using namespace adsb_ext;
    auto u = ext->get_uat();

    u->inc_packets();

    // The newest record's values; an older one (done after a newer one by another packet
    // thread) only fills in what was never had
    uint64_t take = r.have;
    if (us >= u->last_us) {
        u->last_us = us;
        u->set_have_last(r.have);
        u->set_last_time(now);
        u->set_address_qualifier(r.qualifier);
        u->set_address_type(uat_address_type(r.qualifier));
        u->set_relay(uat_relay(r.qualifier));
    } else {
        take &= ~u->get_have();
    }
    u->set_have(u->get_have() | r.have);

    auto has = [take](unsigned int bit) { return ((take >> bit) & 1) != 0; };

    if (has(have_payload_type)) u->set_payload_type(*r.payload_type);
    if (has(have_rs_errors)) u->set_rs_errors(*r.rs_errors);
    if (has(have_position)) {
        u->set_lat(*r.lat);
        u->set_lon(*r.lon);
    }
    if (has(have_nic)) u->set_nic(*r.nic);
    if (has(have_alt_baro_ft)) u->set_alt_baro_ft(*r.alt_baro_ft);
    if (has(have_alt_geo_ft)) u->set_alt_geo_ft(*r.alt_geo_ft);
    if (has(have_airground)) u->set_airground(*r.airground);
    if (has(have_ns_vel_kt)) u->set_ns_vel_kt(*r.ns_vel_kt);
    if (has(have_ew_vel_kt)) u->set_ew_vel_kt(*r.ew_vel_kt);
    if (has(have_gs_kt)) u->set_gs_kt(*r.gs_kt);
    if (has(have_track_deg)) u->set_track_deg(*r.track_deg);
    if (has(have_heading_deg)) u->set_heading_deg(*r.heading_deg);
    if (has(have_heading_ref)) u->set_heading_ref(*r.heading_ref);
    if (has(have_vert_rate_fpm)) u->set_vert_rate_fpm(*r.vert_rate_fpm);
    if (has(have_vert_rate_src)) u->set_vert_rate_src(*r.vert_rate_src);
    if (has(have_length_m)) u->set_length_m(*r.length_m);
    if (has(have_width_m)) u->set_width_m(*r.width_m);
    if (has(have_position_offset)) u->set_position_offset(*r.position_offset);
    if (has(have_tisb_site_id)) u->set_tisb_site_id(*r.tisb_site_id);
    if (has(have_utc_coupled)) u->set_utc_coupled(*r.utc_coupled);
    if (has(have_emitter_category)) {
        u->set_emitter_category(*r.emitter_category);
        u->set_emitter_category_code(emitter_code(*r.emitter_category));
    }
    if (has(have_callsign)) u->set_callsign(*r.callsign);
    if (has(have_squawk)) u->set_squawk(*r.squawk);
    if (has(have_emergency)) u->set_emergency(*r.emergency);
    if (has(have_uat_version)) u->set_uat_version(*r.uat_version);
    if (has(have_sil)) u->set_sil(*r.sil);
    if (has(have_transmit_mso)) u->set_transmit_mso(*r.transmit_mso);
    if (has(have_nac_p)) u->set_nac_p(*r.nac_p);
    if (has(have_nac_v)) u->set_nac_v(*r.nac_v);
    if (has(have_nic_baro)) u->set_nic_baro(*r.nic_baro);
    if (has(have_cdti)) u->set_cdti(*r.cdti);
    if (has(have_acas)) u->set_acas(*r.acas);
    if (has(have_acas_ra_active)) u->set_acas_ra_active(*r.acas_ra_active);
    if (has(have_ident)) u->set_ident(*r.ident);
    if (has(have_atc_services)) u->set_atc_services(*r.atc_services);
    if (has(have_ms_heading_ref)) u->set_ms_heading_ref(*r.ms_heading_ref);
    if (has(have_alt_secondary_baro_ft)) u->set_alt_secondary_baro_ft(*r.alt_secondary_baro_ft);
    if (has(have_alt_secondary_geo_ft)) u->set_alt_secondary_geo_ft(*r.alt_secondary_geo_ft);
    if (has(have_uat_in)) u->set_uat_in(*r.uat_in);
    if (has(have_es_in)) u->set_es_in(*r.es_in);

    return ((u->get_have() >> have_emitter_category) & 1) ? u->get_emitter_category_code() : "";
}

static adsb_ext::status parse_uat978(const nlohmann::json& rec, adsb_ext_target& t,
        unsigned int& dropped) {
    using namespace adsb_ext;
    auto r = std::make_shared<uat978_record>();
    auto s = uat978_parse(rec, *r);

    dropped = r->dropped;
    if (s != status::ok)
        return s;

    t.icao = uat_is_icao(r->qualifier);
    t.address = r->address_n;
    t.ns = uat_namespace(r->qualifier);
    t.sub = r->qualifier == 3 && r->tisb_site_id ? (uint8_t) *r->tisb_site_id : 0;
    t.ns_name = uat_namespace_name(r->qualifier);
    t.label = uat_label(r->qualifier);
    t.via = uat_via(r->qualifier);
    t.freq_khz = r->freq_khz;
    t.pos = uat978_position(*r);
    t.callsign = r->callsign;
    t.fallback_type = r->qualifier == 4 ? "Ground vehicle" :
        r->qualifier == 5 ? "Beacon" : "Aircraft";
    t.write = [r](const std::shared_ptr<adsb_tracked_ext>& ext, uint64_t us, time_t now) {
        return write_uat(ext, *r, us, now);
    };
    return s;
}

/* ---------------------------------------------------------------------------------------------
 * The extension */

class kis_adsb_ext_state {
public:
    // From the phy (kis_adsb_ext's constructor, its friend, hands them over)
    kis_phy_handler *phy = nullptr;
    std::function<mac_addr (uint32_t)> icao_to_mac;
    std::shared_ptr<kis_adsb_icao> icaodb;
    int adsb_adsb_id = -1;
    std::shared_ptr<tracker_element_string> manuf;

    std::shared_ptr<packet_chain> packetchain;
    std::shared_ptr<entry_tracker> entrytracker;
    std::shared_ptr<device_tracker> devicetracker;

    int pack_comp_json = -1, pack_comp_meta = -1, pack_comp_device = -1;
    int ext_id = -1;

    unsigned int max_devices = 4096;
    std::atomic<time_t> last_cap_warning{0};

    std::atomic<uint64_t> records{0}, records_uat978{0}, rejected_json{0}, rejected_address{0},
        rejected_capped{0}, fields_dropped{0}, relayed_held{0}, tagged_1090{0},
        positions_1090{0};

    kis_mutex status_mutex;
    std::shared_ptr<adsb_ext_status> status;

    static const adsb_ext_type types[];

    static int chain_handler(CHAINCALL_PARMS);
    void handle(const std::shared_ptr<kis_packet>& in_pack);
    void tag_1090(const std::shared_ptr<kis_packet>& in_pack);
    void take(const adsb_ext_type& type, const std::string& text,
            const std::shared_ptr<kis_packet>& in_pack);
    void apply(const adsb_ext_target& t, const std::shared_ptr<kis_packet>& in_pack);
    std::shared_ptr<adsb_tracked_ext> ext_of(const std::shared_ptr<kis_tracked_device_base>& dev);
};

static const uint32_t uat978_freqs[] = { 978000, 0 };

/* One row per JSON type. Later: flarm, ogn, adsl, vdl2, acars, hfdl, satcom, each a row and a
 * parser, with the via bits and namespaces adsb_ext_records.h reserves for them; a datalink type
 * sets no position in its target (its positions go to a sub-record of its own, adsb.ext.datalink,
 * never to the device's location). */
const adsb_ext_type kis_adsb_ext_state::types[] = {
    { "uat978", uat978_freqs, 978000, &parse_uat978, &kis_adsb_ext_state::records_uat978 },
};

kis_adsb_ext::kis_adsb_ext(kis_adsb_phy *in_phy) :
    st(std::make_unique<kis_adsb_ext_state>()) {

    st->phy = in_phy;
    st->icao_to_mac = [in_phy](uint32_t a) { return in_phy->icao_to_mac(a); };
    st->icaodb = in_phy->icaodb;
    st->adsb_adsb_id = in_phy->adsb_adsb_id;
    st->manuf = in_phy->rtl_manuf;

    st->packetchain = Globalreg::fetch_mandatory_global_as<packet_chain>();
    st->entrytracker = Globalreg::fetch_mandatory_global_as<entry_tracker>();
    st->devicetracker = Globalreg::fetch_mandatory_global_as<device_tracker>();

    st->pack_comp_json = st->packetchain->register_packet_component("JSON");
    st->pack_comp_meta = st->packetchain->register_packet_component("METABLOB");
    st->pack_comp_device = st->packetchain->register_packet_component("DEVICE");

    st->ext_id =
        st->entrytracker->register_field("adsb.ext",
                tracker_element_factory<adsb_tracked_ext>(),
                "ADS-B aircraft: the links it was heard on");
    auto status_id =
        st->entrytracker->register_field("adsb.ext.status",
                tracker_element_factory<adsb_ext_status>(),
                "ADS-B phy extension status");
    st->status = std::make_shared<adsb_ext_status>(status_id);

    try {
        st->max_devices =
            Globalreg::globalreg->kismet_config->fetch_opt_uint("adsb_ext_max_devices", 4096);
    } catch (const std::exception&) {
        _MSG_ERROR("adsb_ext_max_devices is not a number, using 4096");
        st->max_devices = 4096;
    }
    st->status->set_max_devices(st->max_devices);

    std::string types;
    for (const auto& t : kis_adsb_ext_state::types)
        types += std::string(types.empty() ? "" : ", ") + "\"" + t.json_type + "\"";
    std::string cap = st->max_devices == 0 ? "no cap on new aircraft" :
        fmt::format("at most {} ADSB devices before new aircraft are refused", st->max_devices);
    // The cap counts the ADSB phy's device view, which the device tracker makes only after this
    // (after the phy itself), and only with the per-phy views on
    if (st->max_devices != 0 &&
            !Globalreg::globalreg->kismet_config->fetch_opt_bool("track_device_phy_views", true))
        cap = "no cap on new aircraft (adsb_ext_max_devices needs the per-phy device views, "
            "track_device_phy_views=true)";
    _MSG_INFO("ADS-B: aircraft heard other ways than 1090 MHz are taken from JSON records of type "
            "{} (UAT 978 MHz) into the same ADS-B devices, by ICAO address; other addresses get "
            "devices of their own, never looked up in the ICAO database; {} (adsb_ext_max_devices)",
            types, cap);

    auto httpregistry = Globalreg::fetch_mandatory_global_as<kis_httpd_registry>();
    httpregistry->register_js_module("kismet_ui_adsb_ext", "js/kismet.ui.adsb_ext.js");

    auto httpd = Globalreg::fetch_mandatory_global_as<kis_net_beast_httpd>();
    auto state = st.get();
    httpd->register_route("/phy/ADSB/ext/status", {"GET", "POST"}, httpd->RO_ROLE, {},
            std::make_shared<kis_net_web_tracked_endpoint>(
                [state](std::shared_ptr<kis_net_beast_httpd_connection>) -> std::shared_ptr<tracker_element> {
                    auto s = state->status;
                    s->set_records(state->records);
                    s->set_records_uat978(state->records_uat978);
                    s->set_rejected_json(state->rejected_json);
                    s->set_rejected_address(state->rejected_address);
                    s->set_rejected_capped(state->rejected_capped);
                    s->set_fields_dropped(state->fields_dropped);
                    s->set_relayed_held(state->relayed_held);
                    s->set_tagged_1090(state->tagged_1090);
                    s->set_positions_1090(state->positions_1090);
                    return s;
                }, st->status_mutex));

    // After phy_adsb's own handler (-100), whose work on 1090 MHz packets the tag reads
    st->packetchain->register_handler(&kis_adsb_ext_state::chain_handler, st.get(),
            CHAINPOS_CLASSIFIER, -99);
}

kis_adsb_ext::~kis_adsb_ext() {
    // The phy's own packetchain may be gone by now (it is destroyed before its ext member); the
    // state holds the global's
    if (st != nullptr && st->packetchain != nullptr)
        st->packetchain->remove_handler(&kis_adsb_ext_state::chain_handler, CHAINPOS_CLASSIFIER);
}

int kis_adsb_ext_state::chain_handler(CHAINCALL_PARMS) {
    auto s = static_cast<kis_adsb_ext_state *>(auxdata);

    // Nothing may be thrown out of a chain handler
    try {
        s->handle(in_pack);
    } catch (const std::exception&) {
        s->rejected_json++;
    }
    return 0;
}

void kis_adsb_ext_state::handle(const std::shared_ptr<kis_packet>& in_pack) {
    if (in_pack->error || in_pack->filtered || in_pack->duplicate)
        return;

    auto json = in_pack->fetch<kis_json_packinfo>(pack_comp_json);
    if (json == nullptr)
        return;

    // Every JSON packet of every source passes here
    const auto& type = json->type;

    if (type == "adsb" || type == "RTLadsb") {
        tag_1090(in_pack);
        return;
    }

    for (const auto& t : types) {
        if (type == t.json_type) {
            take(t, json->json_string, in_pack);
            return;
        }
    }
}

std::shared_ptr<adsb_tracked_ext> kis_adsb_ext_state::ext_of(
        const std::shared_ptr<kis_tracked_device_base>& dev) {
    auto ext = dev->get_sub_as<adsb_tracked_ext>(ext_id);

    if (ext == nullptr) {
        ext = entrytracker->get_shared_instance_as<adsb_tracked_ext>(ext_id);
        dev->insert(ext);
    }
    return ext;
}

/* phy_adsb made a device of a 1090 MHz packet (its "ADSB" data record says so): heard via 1090,
 * or via TIS-B or ADS-R for a ground station's DF18 rebroadcast. Nothing else of the device
 * changes; a 1090 MHz position phy_adsb decoded from the packet is noted for the relayed-position
 * hold. */
void kis_adsb_ext_state::tag_1090(const std::shared_ptr<kis_packet>& in_pack) {
    auto meta = in_pack->fetch<packet_metablob>(pack_comp_meta);
    if (meta == nullptr || meta->meta_type != "ADSB")
        return;
    if (!in_pack->common_info.common_info_ok ||
            in_pack->common_info.phyid != phy->fetch_phy_id())
        return;
    auto devinfo = in_pack->fetch<kis_tracked_device_info>(pack_comp_device);
    if (devinfo == nullptr)
        return;

    uint64_t us = (uint64_t) in_pack->ts.tv_sec * 1000000 + (uint64_t) in_pack->ts.tv_usec;
    time_t now = in_pack->ts.tv_sec;

    kis_lock_guard<kis_mutex> lk(devicetracker->get_devicelist_mutex(), "adsb_ext tag_1090");

    auto d = devinfo->devrefs.find(in_pack->common_info.source);
    if (d == devinfo->devrefs.end() || d->second == nullptr)
        return;
    auto dev = d->second;
    auto adsbdev = dev->get_sub_as<adsb_tracked_adsb>(adsb_adsb_id);
    if (adsbdev == nullptr)
        return;

    // The frame's link: DF18 of a ground station is a relay, not the aircraft (phy_adsb takes
    // the frame as "adsb", else "adsb_raw_msg")
    uint32_t via_bit = adsb_ext::via_1090;
    auto meta_json = nlohmann::json::parse(meta->meta_data, nullptr, false);
    if (meta_json.is_object()) {
        for (const char *k : { "adsb", "adsb_raw_msg" }) {
            auto f = meta_json.find(k);
            if (f != meta_json.end() && f->is_string()) {
                via_bit = adsb_ext::mode_s_via(f->get_ref<const std::string&>());
                break;
            }
        }
    }
    const auto *via = adsb_ext::via_by_bit(via_bit);

    auto ext = ext_of(dev);
    ext->set_heard_via(ext->get_heard_via() | via_bit);
    ext->set_heard_via_names(adsb_ext::via_names(ext->get_heard_via()));
    if (us >= ext->via_us) {
        ext->via_us = us;
        ext->set_last_via(via->name);
    }
    if (via->pclass == adsb_ext::position_class::direct) {
        if (us >= ext->direct_us) {
            ext->direct_us = us;
            ext->set_last_direct_time(now);
        }
    } else if (us >= ext->relayed_us) {
        ext->relayed_us = us;
        ext->set_last_relayed_time(now);
    }

    // A position phy_adsb decoded from this packet: its CPR halves changed with it and are now
    // within 10 s of each other. The device's location is then the 1090 MHz one (phy_adsb's)
    adsb_ext::cpr_halves cpr;
    cpr.even_ts = (int64_t) adsbdev->get_even_ts();
    cpr.odd_ts = (int64_t) adsbdev->get_odd_ts();
    cpr.even_lat = adsbdev->get_even_raw_lat();
    cpr.even_lon = adsbdev->get_even_raw_lon();
    cpr.odd_lat = adsbdev->get_odd_raw_lat();
    cpr.odd_lon = adsbdev->get_odd_raw_lon();
    if (adsb_ext::cpr_position_decoded(ext->cpr, cpr) &&
            via->pclass == adsb_ext::position_class::direct) {
        if (us >= ext->direct_position_us)
            ext->direct_position_us = us;
        if (us >= ext->position_us) {
            ext->position_us = us;
            ext->set_position_via("");
        }
        positions_1090++;
    }
    ext->cpr = cpr;

    // phy_adsb's address text is "{:x}": no leading zeros
    const auto icao_s = adsbdev->get_icao();
    if (!icao_s.empty() && icao_s.size() <= 6 &&
            icao_s.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos)
        ext->set_address(fmt::format("{:06x}", std::stoul(icao_s, nullptr, 16)));
    ext->set_address_namespace("icao");
    ext->set_icao(true);

    tagged_1090++;
}

void kis_adsb_ext_state::take(const adsb_ext_type& type, const std::string& text,
        const std::shared_ptr<kis_packet>& in_pack) {
    records++;
    (this->*type.counter)++;

    // Size first, then the parse; nlohmann::json refuses NaN, Infinity and numbers beyond a
    // double (1e999), and every number field is checked to be finite anyway
    if (text.size() > adsb_ext::max_json) {
        rejected_json++;
        return;
    }

    nlohmann::json rec;
    try {
        rec = nlohmann::json::parse(text);
    } catch (const std::exception&) {
        rejected_json++;
        return;
    }
    if (!rec.is_object()) {
        rejected_json++;
        return;
    }

    adsb_ext_target t;
    unsigned int dropped = 0;
    auto s = type.parse(rec, t, dropped);

    if (s == adsb_ext::status::rejected_json) {
        rejected_json++;
        return;
    }
    if (s != adsb_ext::status::ok) {
        rejected_address++;
        return;
    }

    bool known = false;
    for (const uint32_t *f = type.freq_khz; *f != 0; f++)
        known = known || *f == t.freq_khz;
    if (!known)
        t.freq_khz = type.default_freq_khz;

    fields_dropped += dropped;
    apply(t, in_pack);
}

/* A record's aircraft: its device, adsb.device and adsb.ext, and its position */
void kis_adsb_ext_state::apply(const adsb_ext_target& t, const std::shared_ptr<kis_packet>& in_pack) {
    mac_addr mac;
    if (t.icao) {
        mac = icao_to_mac(t.address);
    } else {
        auto m = adsb_ext::ns_mac(t.ns, t.address, t.sub);
        mac = mac_addr(m.data(), 6);
    }

    // The cap, before any lookup in the ICAO database (which keeps every address it was asked
    // for): only a new device counts. The phy view's size is read without its lock, before the
    // device list's is taken; records handled at the same moment may pass it by a few.
    if (max_devices != 0 &&
            devicetracker->fetch_device(device_key(phy->fetch_phyname_hash(), mac)) == nullptr) {
        auto view = devicetracker->get_phy_view(phy->fetch_phy_id());
        if (view != nullptr && view->get_list_sz() >= max_devices) {
            rejected_capped++;
            time_t now = time(0);
            time_t last = last_cap_warning;
            if (now - last >= 60 && last_cap_warning.compare_exchange_strong(last, now))
                _MSG_ERROR("ADS-B: the ADSB phy has {} devices (adsb_ext_max_devices): records "
                        "of new aircraft are refused", max_devices);
            return;
        }
    }

    const auto *via = adsb_ext::via_by_bit(t.via);
    if (via == nullptr)
        return;
    const auto pclass = via->pclass;

    uint64_t us = (uint64_t) in_pack->ts.tv_sec * 1000000 + (uint64_t) in_pack->ts.tv_usec;
    time_t now = in_pack->ts.tv_sec;

    in_pack->common_info.common_info_ok = true;
    in_pack->common_info.type = packet_basic_data;
    in_pack->common_info.phyid = phy->fetch_phy_id();
    in_pack->common_info.datasize = 0;
    in_pack->common_info.freq_khz = t.freq_khz;
    in_pack->common_info.source = mac;
    in_pack->common_info.transmitter = mac;

    // The ICAO record (the unknown one for a non-ICAO address, which is never looked up), before
    // the device list's lock is taken: a new address's lookup reads the database file, which on
    // cfe427074 takes tens of milliseconds, and the database has a lock of its own
    auto icao_record = t.icao ? icaodb->lookup_icao(t.address) : icaodb->get_unknown_icao();

    kis_lock_guard<kis_mutex> lk(devicetracker->get_devicelist_mutex(), "adsb_ext apply");

    // The flags the base's own process_adsb_hex() uses. Without UCD_UPDATE_LOCATION on a base
    // that keeps aircraft positions in the location, so that the packet's GPS (the receiver's)
    // never goes on the aircraft; with it where the base keeps them in the reported location.
#ifdef UCD_UPDATE_REPORTED_LOCATION
    const unsigned int flags = UCD_UPDATE_FREQUENCIES | UCD_UPDATE_PACKETS | UCD_UPDATE_SIGNAL |
        UCD_UPDATE_SEENBY | UCD_UPDATE_LOCATION;
#else
    const unsigned int flags = UCD_UPDATE_FREQUENCIES | UCD_UPDATE_PACKETS | UCD_UPDATE_SEENBY;
#endif
    auto basedev = devicetracker->update_common_device(mac, phy, in_pack, flags, "ADSB");
    if (basedev == nullptr)
        return;

    basedev->set_manuf(manuf);

    // adsb.device, as phy_adsb has it: the address as its text, the ICAO record and the call sign
    bool new_adsb = false;
    auto adsbdev = basedev->get_sub_as<adsb_tracked_adsb>(adsb_adsb_id);
    if (adsbdev == nullptr) {
        adsbdev = entrytracker->get_shared_instance_as<adsb_tracked_adsb>(adsb_adsb_id);
        basedev->insert(adsbdev);
        new_adsb = true;
    }

    auto ext = ext_of(basedev);
    bool newest = us >= ext->via_us;

    const auto icao_s = t.icao ? fmt::format("{:x}", t.address) : fmt::format("~{:06x}", t.address);
    adsbdev->set_icao(icao_s);
    adsbdev->set_icao_record(icao_record);
    if (t.callsign && (newest || adsbdev->get_callsign().empty()))
        adsbdev->set_callsign(*t.callsign);

    ext->set_heard_via(ext->get_heard_via() | t.via);
    ext->set_heard_via_names(adsb_ext::via_names(ext->get_heard_via()));
    if (newest) {
        ext->via_us = us;
        ext->set_last_via(via->name);
    }
    ext->set_address(fmt::format("{:06x}", t.address));
    ext->set_address_namespace(t.ns_name);
    ext->set_icao(t.icao);
    if (pclass == adsb_ext::position_class::direct && us >= ext->direct_us) {
        ext->direct_us = us;
        ext->set_last_direct_time(now);
    } else if (pclass == adsb_ext::position_class::relayed && us >= ext->relayed_us) {
        ext->relayed_us = us;
        ext->set_last_relayed_time(now);
    }

    std::string emitter = t.write ? t.write(ext, us, now) : "";

    if (t.icao) {
        // As phy_adsb.cc's process_adsb_hex() names and types an aircraft (its lines), so that
        // 1090 MHz and UAT never disagree
        basedev->set_tracker_type_string(devicetracker->get_cached_devicetype("Airplane"));
        basedev->set_devicename(fmt::format("ADSB {}", icao_s));

        if (icao_record != icaodb->get_unknown_icao()) {
            switch (icao_record->get_atype_short()) {
                case '1':
                case '7':
                    basedev->set_tracker_type_string(devicetracker->get_cached_devicetype("Glider"));
                    break;
                case '2':
                    basedev->set_tracker_type_string(devicetracker->get_cached_devicetype("Balloon"));
                    break;
                case '3':
                    basedev->set_tracker_type_string(devicetracker->get_cached_devicetype("Blimp"));
                    break;
                case '4':
                case '5':
                    basedev->set_tracker_type_string(devicetracker->get_cached_devicetype("Airplane"));
                    break;
                case '6':
                    basedev->set_tracker_type_string(devicetracker->get_cached_devicetype("Helicopter"));
                    break;
                case '8':
                    basedev->set_tracker_type_string(devicetracker->get_cached_devicetype("Parachute"));
                    break;
                case '9':
                    basedev->set_tracker_type_string(devicetracker->get_cached_devicetype("Gyroplane"));
                    break;
                default:
                    basedev->set_tracker_type_string(devicetracker->get_cached_devicetype("Aircraft"));
                    break;
            }

            auto cs = adsbdev->get_callsign();
            if (cs.length() != 0)
                cs += " ";

            basedev->set_devicename(fmt::format("{} {} {}",
                        cs, icao_record->get_model_type(), icao_record->get_owner()));
        }
    } else {
        // An address that names no aircraft for good: what the record says it is, never the
        // database
        const char *type = adsb_ext::emitter_device_type(emitter);
        basedev->set_tracker_type_string(
                devicetracker->get_cached_devicetype(type != nullptr ? type : t.fallback_type));
        auto cs = adsbdev->get_callsign();
        basedev->set_devicename(fmt::format("{} ~{:06x}{}", t.label, t.address,
                    cs.empty() ? "" : " " + cs));
    }

    // The position: a direct one always, a relayed one only when the aircraft gave no position
    // directly (1090 MHz or UAT) in the 10 s before, whatever else was heard of it directly (an
    // aircraft without ADS-B Out answers Mode S interrogations, and TIS-B is what gives its
    // position), a datalink one never (its type keeps it in a record of its own)
    if (t.pos && pclass != adsb_ext::position_class::datalink) {
        if (pclass == adsb_ext::position_class::relayed &&
                adsb_ext::relayed_position_held(ext->direct_position_us, us)) {
            relayed_held++;
        } else if (us >= ext->position_us) {
            const auto& p = *t.pos;
            ext->position_us = us;
            if (pclass == adsb_ext::position_class::direct && us >= ext->direct_position_us)
                ext->direct_position_us = us;
#ifdef UCD_UPDATE_REPORTED_LOCATION
            // As this base's process_adsb_hex(): the aircraft's position is its reported location
            in_pack->reported_gps.set_reported(p.lat, p.lon, p.alt_m, p.speed_kmh, p.heading, 0,
                    in_pack->ts);
            devicetracker->update_common_device(mac, phy, in_pack, UCD_UPDATE_REPORTED_LOCATION,
                    "ADSB Transmitter");
#else
            // As this base's process_adsb_hex(): the aircraft's position is the packet's, and its
            // location; the packet keeps it, as phy_adsb leaves it
            in_pack->gps_info.gps_info_ok = true;
            in_pack->gps_info.lat = p.lat;
            in_pack->gps_info.lon = p.lon;
            in_pack->gps_info.alt = p.alt_m;
            in_pack->gps_info.speed = p.speed_kmh;
            in_pack->gps_info.heading = p.heading;
            in_pack->gps_info.fix = p.has_alt ? 3 : 2;
            in_pack->gps_info.tv = in_pack->ts;
            devicetracker->update_common_device(mac, phy, in_pack, UCD_UPDATE_LOCATION,
                    "ADSB Transmitter");
#endif
            ext->set_position_via(via->name);
        }
    }

    if (new_adsb) {
        if (t.icao)
            _MSG_INFO("Detected new ADSB device ICAO {}, heard via {}{}", icao_s, via->name,
                    t.callsign ? " " + *t.callsign : "");
        else
            _MSG_INFO("Detected new ADSB device {} ~{:06x} ({} address), heard via {}{}", t.label,
                    t.address, t.ns_name, via->name, t.callsign ? " " + *t.callsign : "");
    }
}
