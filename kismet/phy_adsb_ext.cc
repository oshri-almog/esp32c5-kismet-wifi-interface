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

#include <zlib.h>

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

/* A tracked class's boilerplate: its constructors, signature and clone */
#define ADSB_EXT_COMPONENT(cls) \
    cls() : tracker_component() { register_fields(); reserve_fields(NULL); } \
    cls(int in_id) : tracker_component(in_id) { register_fields(); reserve_fields(NULL); } \
    cls(int in_id, std::shared_ptr<tracker_element_map> e) : tracker_component(in_id) { \
        register_fields(); reserve_fields(e); } \
    virtual uint32_t get_signature() const override { return adler32_checksum(#cls); } \
    virtual std::shared_ptr<tracker_element> clone_type() noexcept override { \
        using this_t = typename std::remove_pointer<decltype(this)>::type; \
        auto r = std::make_shared<this_t>(); \
        r->set_id(this->get_id()); \
        return r; \
    }

/* adsb.ext.flarm: what an aircraft's FLARM-band records (adsl, ogn, flarm) said, the last one's
 * values. A flarm record gives the identity alone (FLARM's payload is never decrypted). */
class adsb_tracked_flarm : public tracker_component {
public:
    ADSB_EXT_COMPONENT(adsb_tracked_flarm)

    __Proxy(protocol, std::string, std::string, std::string, protocol);
    __Proxy(address_type, std::string, std::string, std::string, address_type);
    __Proxy(stealth, uint8_t, bool, bool, stealth);
    __Proxy(relayed, uint8_t, bool, bool, relayed);
    __Proxy(relay_count, uint8_t, uint8_t, uint8_t, relay_count);
    __Proxy(amt, uint8_t, uint8_t, uint8_t, amt);
    __Proxy(aircraft_category, uint8_t, uint8_t, uint8_t, aircraft_category);
    __Proxy(emergency, uint8_t, uint8_t, uint8_t, emergency);
    __Proxy(flight_state, std::string, std::string, std::string, flight_state);
    __Proxy(band, std::string, std::string, std::string, band);
    __Proxy(aircraft_type, uint8_t, uint8_t, uint8_t, aircraft_type);
    __Proxy(aircraft_type_name, std::string, std::string, std::string, aircraft_type_name);
    __Proxy(fix_quality, uint8_t, uint8_t, uint8_t, fix_quality);
    __Proxy(has_position, uint8_t, bool, bool, has_position);
    __Proxy(alt_m, int32_t, int32_t, int32_t, alt_m);
    __Proxy(alt_std_m, int32_t, int32_t, int32_t, alt_std_m);
    __Proxy(gs_ms, double, double, double, gs_ms);
    __Proxy(track_deg, double, double, double, track_deg);
    __Proxy(vert_rate_ms, double, double, double, vert_rate_ms);
    __Proxy(freq_khz, uint32_t, uint32_t, uint32_t, freq_khz);
    __Proxy(level_dbfs, double, double, double, level_dbfs);
    __Proxy(snr_db, double, double, double, snr_db);
    __Proxy(freq_err_khz, double, double, double, freq_err_khz);
    __Proxy(packets, uint64_t, uint64_t, uint64_t, packets);
    __ProxyIncDec(packets, uint64_t, uint64_t, packets);
    __Proxy(last_time, uint64_t, time_t, time_t, last_time);

    uint64_t last_us = 0;

protected:
    virtual void register_fields() override {
        tracker_component::register_fields();
        register_field("adsb.flarm.protocol", "the last record's protocol: adsl, ogn, flarm",
                &protocol);
        register_field("adsb.flarm.address_type",
                "random, reserved, icao, flarm, ogn, fanet, manufacturer, anonymous", &address_type);
        register_field("adsb.flarm.stealth", "the sender's stealth bit (OGN, FLARM)", &stealth);
        register_field("adsb.flarm.relayed", "ADS-L: the relay bit", &relayed);
        register_field("adsb.flarm.relay_count", "OGN: times relayed", &relay_count);
        register_field("adsb.flarm.amt", "ADS-L: address mapping table entry", &amt);
        register_field("adsb.flarm.aircraft_category", "ADS-L: aircraft category code",
                &aircraft_category);
        register_field("adsb.flarm.emergency", "ADS-L emergency status code; OGN 1 emergency",
                &emergency);
        register_field("adsb.flarm.flight_state", "ADS-L: undefined, ground, airborne, reserved",
                &flight_state);
        register_field("adsb.flarm.band", "ADS-L: M or O-LDR", &band);
        register_field("adsb.flarm.aircraft_type", "OGN: aircraft type 0-15", &aircraft_type);
        register_field("adsb.flarm.aircraft_type_name", "OGN: the aircraft type's name",
                &aircraft_type_name);
        register_field("adsb.flarm.fix_quality", "OGN: fix quality 1-3", &fix_quality);
        register_field("adsb.flarm.has_position", "the last record had a position (direct)",
                &has_position);
        register_field("adsb.flarm.alt_m", "altitude, m (ADS-L WGS84, OGN MSL)", &alt_m);
        register_field("adsb.flarm.alt_std_m", "OGN: pressure altitude, m", &alt_std_m);
        register_field("adsb.flarm.gs_ms", "ground speed, m/s", &gs_ms);
        register_field("adsb.flarm.track_deg", "track, degrees", &track_deg);
        register_field("adsb.flarm.vert_rate_ms", "vertical rate (ADS-L) or climb (OGN), m/s",
                &vert_rate_ms);
        register_field("adsb.flarm.freq_khz", "the channel of the last record", &freq_khz);
        register_field("adsb.flarm.level_dbfs", "level, dB of the dongle's full scale",
                &level_dbfs);
        register_field("adsb.flarm.snr_db", "level over the channel's noise floor", &snr_db);
        register_field("adsb.flarm.freq_err_khz", "carrier offset from the channel, kHz",
                &freq_err_khz);
        register_field("adsb.flarm.packets", "FLARM-band records taken", &packets);
        register_field("adsb.flarm.last_time", "time of the last FLARM-band record", &last_time);
    }

    std::shared_ptr<tracker_element_string> protocol, address_type, flight_state, band,
        aircraft_type_name;
    std::shared_ptr<tracker_element_uint8> stealth, relayed, relay_count, amt, aircraft_category,
        emergency, aircraft_type, fix_quality, has_position;
    std::shared_ptr<tracker_element_int32> alt_m, alt_std_m;
    std::shared_ptr<tracker_element_double> gs_ms, track_deg, vert_rate_ms, level_dbfs, snr_db,
        freq_err_khz;
    std::shared_ptr<tracker_element_uint32> freq_khz;
    std::shared_ptr<tracker_element_uint64> packets, last_time;
};

/* adsb.ext.vdl2, adsb.ext.acars, adsb.ext.hfdl, adsb.ext.satcom: what an aircraft's datalink
 * records said of the link (never of the message: no text, no CPDLC, no ADS-C beyond the
 * position), the last one's values. A string is "" and a number 0 when the last record had none;
 * "have" says which numbers it had (adsb_ext_records.h, dl_have_*). */
class adsb_tracked_datalink : public tracker_component {
public:
    ADSB_EXT_COMPONENT(adsb_tracked_datalink)

    __Proxy(link, std::string, std::string, std::string, link);
    __Proxy(direction, std::string, std::string, std::string, direction);
    __Proxy(registration, std::string, std::string, std::string, registration);
    __Proxy(flight, std::string, std::string, std::string, flight);
    __Proxy(label, std::string, std::string, std::string, label);
    __Proxy(block_id, std::string, std::string, std::string, block_id);
    __Proxy(mode, std::string, std::string, std::string, mode);
    __Proxy(ack, std::string, std::string, std::string, ack);
    __Proxy(frame_type, std::string, std::string, std::string, frame_type);
    __Proxy(command, std::string, std::string, std::string, command);
    __Proxy(xid_type, std::string, std::string, std::string, xid_type);
    __Proxy(gs_address, std::string, std::string, std::string, gs_address);
    __Proxy(gs_id, uint16_t, uint16_t, uint16_t, gs_id);
    __Proxy(gs_name, std::string, std::string, std::string, gs_name);
    __Proxy(ac_id, uint16_t, uint16_t, uint16_t, ac_id);
    __Proxy(link_id, std::string, std::string, std::string, link_id);
    __Proxy(lpdu_type, std::string, std::string, std::string, lpdu_type);
    __Proxy(hfnpdu_type, std::string, std::string, std::string, hfnpdu_type);
    __Proxy(icao_source, std::string, std::string, std::string, icao_source);
    __Proxy(kind, std::string, std::string, std::string, kind);
    __Proxy(ges, uint16_t, uint16_t, uint16_t, ges);
    __Proxy(bps, uint32_t, uint32_t, uint32_t, bps);
    __Proxy(bit_rate, uint32_t, uint32_t, uint32_t, bit_rate);
    __Proxy(slot, std::string, std::string, std::string, slot);
    __Proxy(has_text, uint8_t, bool, bool, has_text);
    __Proxy(more, uint8_t, bool, bool, more);
    __Proxy(airborne, uint8_t, bool, bool, airborne);
    __Proxy(freq_khz, uint32_t, uint32_t, uint32_t, freq_khz);
    __Proxy(level_db, double, double, double, level_db);
    __Proxy(noise_db, double, double, double, noise_db);
    __Proxy(snr_db, double, double, double, snr_db);
    __Proxy(ebno_db, double, double, double, ebno_db);
    __Proxy(freq_skew, double, double, double, freq_skew);
    __Proxy(fec_octets, uint16_t, uint16_t, uint16_t, fec_octets);
    __Proxy(errors, uint16_t, uint16_t, uint16_t, errors);
    __Proxy(have, uint64_t, uint64_t, uint64_t, have);
    __Proxy(packets, uint64_t, uint64_t, uint64_t, packets);
    __ProxyIncDec(packets, uint64_t, uint64_t, packets);
    __Proxy(last_time, uint64_t, time_t, time_t, last_time);

    uint64_t last_us = 0;

protected:
    virtual void register_fields() override {
        tracker_component::register_fields();
        register_field("adsb.datalink.link", "vdl2, acars, hfdl, satcom aero or satcom iridium",
                &link);
        register_field("adsb.datalink.direction", "the last record's direction, as its link "
                "names it", &direction);
        register_field("adsb.datalink.registration", "the registration the last record gave (\"\" "
                "none, or withheld: see adsb.ext.registration)", &registration);
        register_field("adsb.datalink.flight", "flight id, from the aircraft", &flight);
        register_field("adsb.datalink.label", "ACARS label: the kind of message, not its content",
                &label);
        register_field("adsb.datalink.block_id", "ACARS block id", &block_id);
        register_field("adsb.datalink.mode", "ACARS mode character", &mode);
        register_field("adsb.datalink.ack", "ACARS technical acknowledgement (NAK: none)", &ack);
        register_field("adsb.datalink.frame_type", "VDL2 AVLC frame type: I, S, U", &frame_type);
        register_field("adsb.datalink.command", "VDL2 S/U command", &command);
        register_field("adsb.datalink.xid_type", "VDL2 XID kind", &xid_type);
        register_field("adsb.datalink.gs_address", "VDL2 ground station address", &gs_address);
        register_field("adsb.datalink.gs_id", "HFDL ground station id", &gs_id);
        register_field("adsb.datalink.gs_name", "HFDL ground station name", &gs_name);
        register_field("adsb.datalink.ac_id", "HFDL aircraft id", &ac_id);
        register_field("adsb.datalink.link_id", "HFDL link id", &link_id);
        register_field("adsb.datalink.lpdu_type", "HFDL LPDU type", &lpdu_type);
        register_field("adsb.datalink.hfnpdu_type", "HFDL HFNPDU type", &hfnpdu_type);
        register_field("adsb.datalink.icao_source", "HFDL: pdu or cache", &icao_source);
        register_field("adsb.datalink.kind", "Inmarsat Aero: acars or data", &kind);
        register_field("adsb.datalink.ges", "Inmarsat Aero ground earth station id", &ges);
        register_field("adsb.datalink.bps", "Inmarsat Aero P-channel bit rate", &bps);
        register_field("adsb.datalink.bit_rate", "HFDL bit rate", &bit_rate);
        register_field("adsb.datalink.slot", "HFDL: single or double", &slot);
        register_field("adsb.datalink.has_text", "Inmarsat Aero: the message had text (never "
                "kept)", &has_text);
        register_field("adsb.datalink.more", "Iridium: more blocks follow", &more);
        register_field("adsb.datalink.airborne", "VDL2: the aircraft's air/ground bit", &airborne);
        register_field("adsb.datalink.freq_khz", "the last record's frequency (0: none in range)",
                &freq_khz);
        register_field("adsb.datalink.level_db", "signal level, the decoder's own scale",
                &level_db);
        register_field("adsb.datalink.noise_db", "noise level, the decoder's own scale",
                &noise_db);
        register_field("adsb.datalink.snr_db", "SNR, dB", &snr_db);
        register_field("adsb.datalink.ebno_db", "Eb/N0, dB", &ebno_db);
        register_field("adsb.datalink.freq_skew", "frequency skew (VDL2 ppm, HFDL Hz)",
                &freq_skew);
        register_field("adsb.datalink.fec_octets", "VDL2: octets FEC corrected", &fec_octets);
        register_field("adsb.datalink.errors", "ACARS: bit errors corrected", &errors);
        register_field("adsb.datalink.have", "the numbers the last record had, a bit each "
                "(adsb_ext_records.h dl_have_*)", &have);
        register_field("adsb.datalink.packets", "records of this link taken", &packets);
        register_field("adsb.datalink.last_time", "time of the last record of this link",
                &last_time);
    }

    std::shared_ptr<tracker_element_string> link, direction, registration, flight, label, block_id,
        mode, ack, frame_type, command, xid_type, gs_address, gs_name, link_id, lpdu_type,
        hfnpdu_type, icao_source, kind, slot;
    std::shared_ptr<tracker_element_uint16> gs_id, ac_id, ges, fec_octets, errors;
    std::shared_ptr<tracker_element_uint32> bps, bit_rate, freq_khz;
    std::shared_ptr<tracker_element_uint8> has_text, more, airborne;
    std::shared_ptr<tracker_element_double> level_db, noise_db, snr_db, ebno_db, freq_skew;
    std::shared_ptr<tracker_element_uint64> have, packets, last_time;
};

/* adsb.ext.datalink_position: the newest position an aircraft reported over a datalink (VDL2 XID or
 * ADS-C, ACARS ADS-C, HFDL performance or frequency data), newest by the report's own time. Never
 * the device's location: a datalink position is minutes old at worst. */
class adsb_tracked_dlpos : public tracker_component {
public:
    ADSB_EXT_COMPONENT(adsb_tracked_dlpos)

    __Proxy(lat, double, double, double, lat);
    __Proxy(lon, double, double, double, lon);
    __Proxy(alt_ft, int32_t, int32_t, int32_t, alt_ft);
    __Proxy(has_alt, uint8_t, bool, bool, has_alt);
    __Proxy(accuracy_nm, double, double, double, accuracy_nm);
    __Proxy(source, std::string, std::string, std::string, source);
    __Proxy(via, std::string, std::string, std::string, via);
    __Proxy(time, double, double, double, time);
    __Proxy(own_time, uint8_t, bool, bool, own_time);
    __Proxy(received_time, uint64_t, time_t, time_t, received_time);
    __Proxy(freq_khz, uint32_t, uint32_t, uint32_t, freq_khz);
    __Proxy(positions, uint64_t, uint64_t, uint64_t, positions);
    __ProxyIncDec(positions, uint64_t, uint64_t, positions);

    // The position's time, ms (0 none), in memory
    int64_t time_ms = 0;

protected:
    virtual void register_fields() override {
        tracker_component::register_fields();
        register_field("adsb.datalink_position.lat", "latitude the aircraft reported", &lat);
        register_field("adsb.datalink_position.lon", "longitude the aircraft reported", &lon);
        register_field("adsb.datalink_position.alt_ft", "altitude it reported, ft", &alt_ft);
        register_field("adsb.datalink_position.has_alt", "alt_ft is given", &has_alt);
        register_field("adsb.datalink_position.accuracy_nm", "ADS-C accuracy, nm (-1: none)",
                &accuracy_nm);
        register_field("adsb.datalink_position.source",
                "xid, adsc, performance_data or frequency_data", &source);
        register_field("adsb.datalink_position.via", "the link it came over: VDL2, ACARS, HFDL",
                &via);
        register_field("adsb.datalink_position.time", "when the aircraft was there, Unix seconds "
                "(the report's own time, else when the decoder received it)", &time);
        register_field("adsb.datalink_position.own_time", "time is the report's own", &own_time);
        register_field("adsb.datalink_position.received_time", "when Kismet received it",
                &received_time);
        register_field("adsb.datalink_position.freq_khz", "the frequency it came on",
                &freq_khz);
        register_field("adsb.datalink_position.positions", "datalink positions taken",
                &positions);
    }

    std::shared_ptr<tracker_element_double> lat, lon, accuracy_nm, time;
    std::shared_ptr<tracker_element_int32> alt_ft;
    std::shared_ptr<tracker_element_uint8> has_alt, own_time;
    std::shared_ptr<tracker_element_string> source, via;
    std::shared_ptr<tracker_element_uint64> received_time, positions;
    std::shared_ptr<tracker_element_uint32> freq_khz;
};

/* adsb.hfdl_gs: an HFDL ground station (not an aircraft), from hfdl_gs records */
class adsb_tracked_hfdl_gs : public tracker_component {
public:
    ADSB_EXT_COMPONENT(adsb_tracked_hfdl_gs)

    __Proxy(gs_id, uint8_t, uint8_t, uint8_t, gs_id);
    __Proxy(gs_name, std::string, std::string, std::string, gs_name);
    __Proxy(heard_via, std::string, std::string, std::string, heard_via);
    __Proxy(freq_khz, uint32_t, uint32_t, uint32_t, freq_khz);
    __ProxyTrackable(freq_last_time, tracker_element_double_map_double, freq_last_time);
    __ProxyTrackable(freq_snr_db, tracker_element_double_map_double, freq_snr_db);
    __ProxyTrackable(active_freqs_khz, tracker_element_vector_double, active_freqs_khz);
    __Proxy(utc_sync, uint8_t, uint8_t, uint8_t, utc_sync);
    __Proxy(systable_version, int32_t, int32_t, int32_t, systable_version);
    __Proxy(bit_rate, uint32_t, uint32_t, uint32_t, bit_rate);
    __Proxy(slot, std::string, std::string, std::string, slot);
    __Proxy(snr_db, double, double, double, snr_db);
    __Proxy(located, uint8_t, bool, bool, located);
    __Proxy(squitters, uint64_t, uint64_t, uint64_t, squitters);
    __ProxyIncDec(squitters, uint64_t, uint64_t, squitters);
    __Proxy(uplinks, uint64_t, uint64_t, uint64_t, uplinks);
    __ProxyIncDec(uplinks, uint64_t, uint64_t, uplinks);
    __Proxy(last_time, uint64_t, time_t, time_t, last_time);

    uint64_t last_us = 0, squitter_us = 0;

protected:
    virtual void register_fields() override {
        tracker_component::register_fields();
        register_field("adsb.hfdl_gs.gs_id", "HFDL ground station id", &gs_id);
        register_field("adsb.hfdl_gs.gs_name", "its name in the system table", &gs_name);
        register_field("adsb.hfdl_gs.heard_via", "the last record: squitter or uplink", &heard_via);
        register_field("adsb.hfdl_gs.freq_khz", "the frequency it was last heard on", &freq_khz);
        register_field("adsb.hfdl_gs.freq_last_time", "per frequency (kHz): when last heard",
                &freq_last_time);
        register_field("adsb.hfdl_gs.freq_snr_db", "per frequency (kHz): the last SNR, dB",
                &freq_snr_db);
        register_field("adsb.hfdl_gs.active_freqs_khz", "the frequencies its last squitter said "
                "it uses", &active_freqs_khz);
        register_field("adsb.hfdl_gs.utc_sync", "its last squitter: synchronised to UTC (1), not "
                "(0), unknown (2)", &utc_sync);
        register_field("adsb.hfdl_gs.systable_version", "the system table version it sends (-1 "
                "unknown)", &systable_version);
        register_field("adsb.hfdl_gs.bit_rate", "the last record's bit rate", &bit_rate);
        register_field("adsb.hfdl_gs.slot", "the last record's slot", &slot);
        register_field("adsb.hfdl_gs.snr_db", "the last SNR, dB", &snr_db);
        register_field("adsb.hfdl_gs.located", "placed at its published location (the system "
                "table's), never the receiver's", &located);
        register_field("adsb.hfdl_gs.squitters", "squitters heard", &squitters);
        register_field("adsb.hfdl_gs.uplinks", "uplink frames heard", &uplinks);
        register_field("adsb.hfdl_gs.last_time", "time of the last record", &last_time);
    }

    std::shared_ptr<tracker_element_uint8> gs_id, utc_sync, located;
    std::shared_ptr<tracker_element_string> gs_name, heard_via, slot;
    std::shared_ptr<tracker_element_uint32> freq_khz, bit_rate;
    std::shared_ptr<tracker_element_double_map_double> freq_last_time, freq_snr_db;
    std::shared_ptr<tracker_element_vector_double> active_freqs_khz;
    std::shared_ptr<tracker_element_int32> systable_version;
    std::shared_ptr<tracker_element_double> snr_db;
    std::shared_ptr<tracker_element_uint64> squitters, uplinks, last_time;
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
    __Proxy(registration, std::string, std::string, std::string, registration);
    __Proxy(now_icao, std::string, std::string, std::string, now_icao);
    __ProxyDynamicTrackable(uat, adsb_tracked_uat, uat, uat_id);
    __ProxyDynamicTrackable(flarm, adsb_tracked_flarm, flarm, flarm_id);
    __ProxyDynamicTrackable(vdl2, adsb_tracked_datalink, vdl2, vdl2_id);
    __ProxyDynamicTrackable(acars, adsb_tracked_datalink, acars, acars_id);
    __ProxyDynamicTrackable(hfdl, adsb_tracked_datalink, hfdl, hfdl_id);
    __ProxyDynamicTrackable(satcom, adsb_tracked_datalink, satcom, satcom_id);
    __ProxyDynamicTrackable(datalink_position, adsb_tracked_dlpos, datalink_position,
            datalink_position_id);

    // A second registration on a registration device's MAC (two whose 24-bit hashes meet) was
    // logged; in memory
    bool reg_collision_logged = false;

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
                "8 ADS-R, 16 TIS-B/ADS-R, 32 FLARM, 64 OGN, 128 ADS-L, 256 VDL2, 512 ACARS, "
                "1024 HFDL, 2048 SATCOM", &heard_via);
        register_field("adsb.ext.heard_via_names", "heard_via by name, \"1090, UAT\"",
                &heard_via_names);
        register_field("adsb.ext.last_via", "the link of the last record", &last_via);
        register_field("adsb.ext.address", "the 24-bit address, 6 hex digits", &address);
        register_field("adsb.ext.address_namespace",
                "what kind of address it is: icao, or a namespace of its own (uat_other, "
                "uat_tisb_trackfile, uat_vehicle, uat_fixed_beacon, uat_adsr_other, uat_reserved, "
                "flarm, flarm_random, flarm_anonymous, ogn, ogn_random, adsl_random, "
                "adsl_reserved, fanet, adsl_manufacturer, datalink, hfdl_link, registration, "
                "hfdl_gs)", &address_namespace);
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
        register_field("adsb.ext.registration",
                "the aircraft's registration from its datalink records (VDL2, ACARS, HFDL, "
                "SATCOM), when it and the ICAO address passed the pairing check (\"\": none or "
                "withheld)", &registration);
        register_field("adsb.ext.now_icao",
                "a registration device: the ICAO address its registration was later learned to "
                "fly (its new records go to that aircraft's device; this one stays as history)",
                &now_icao);
        flarm_id = register_dynamic_field("adsb.ext.flarm",
                "what the aircraft's FLARM-band records (ADS-L, OGN, FLARM) said", &flarm);
        vdl2_id = register_dynamic_field("adsb.ext.vdl2", "the aircraft's last VDL2 frame's link "
                "fields", &vdl2);
        acars_id = register_dynamic_field("adsb.ext.acars", "the aircraft's last VHF ACARS "
                "block's link fields", &acars);
        hfdl_id = register_dynamic_field("adsb.ext.hfdl", "the aircraft's last HFDL PDU's link "
                "fields", &hfdl);
        satcom_id = register_dynamic_field("adsb.ext.satcom", "the aircraft's last satellite "
                "(Inmarsat Aero, Iridium) message's link fields", &satcom);
        datalink_position_id = register_dynamic_field("adsb.ext.datalink_position",
                "the newest position the aircraft reported over a datalink (never the device's "
                "location)", &datalink_position);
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
    std::shared_ptr<tracker_element_string> registration;
    std::shared_ptr<tracker_element_string> now_icao;
    int uat_id, flarm_id, vdl2_id, acars_id, hfdl_id, satcom_id, datalink_position_id;
    std::shared_ptr<adsb_tracked_uat> uat;
    std::shared_ptr<adsb_tracked_flarm> flarm;
    std::shared_ptr<adsb_tracked_datalink> vdl2, acars, hfdl, satcom;
    std::shared_ptr<adsb_tracked_dlpos> datalink_position;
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
    __Proxy(records_vdl2, uint64_t, uint64_t, uint64_t, records_vdl2);
    __Proxy(records_acars, uint64_t, uint64_t, uint64_t, records_acars);
    __Proxy(records_hfdl, uint64_t, uint64_t, uint64_t, records_hfdl);
    __Proxy(records_hfdl_gs, uint64_t, uint64_t, uint64_t, records_hfdl_gs);
    __Proxy(records_adsl, uint64_t, uint64_t, uint64_t, records_adsl);
    __Proxy(records_ogn, uint64_t, uint64_t, uint64_t, records_ogn);
    __Proxy(records_flarm, uint64_t, uint64_t, uint64_t, records_flarm);
    __Proxy(records_satcom, uint64_t, uint64_t, uint64_t, records_satcom);
    __Proxy(rejected_rule, uint64_t, uint64_t, uint64_t, rejected_rule);
    __Proxy(copies, uint64_t, uint64_t, uint64_t, copies);
    __Proxy(datalink_positions, uint64_t, uint64_t, uint64_t, datalink_positions);
    __Proxy(datalink_positions_older, uint64_t, uint64_t, uint64_t, datalink_positions_older);
    __Proxy(reg_map_size, uint64_t, uint64_t, uint64_t, reg_map_size);
    __Proxy(reg_map_max, uint64_t, uint64_t, uint64_t, reg_map_max);
    __Proxy(reg_map_expiry, uint64_t, uint64_t, uint64_t, reg_map_expiry);
    __Proxy(reg_learned, uint64_t, uint64_t, uint64_t, reg_learned);
    __Proxy(reg_changed, uint64_t, uint64_t, uint64_t, reg_changed);
    __Proxy(reg_withheld, uint64_t, uint64_t, uint64_t, reg_withheld);
    __Proxy(reg_attached, uint64_t, uint64_t, uint64_t, reg_attached);
    __Proxy(reg_index_size, uint64_t, uint64_t, uint64_t, reg_index_size);
    __Proxy(hfdl_link_expiry, uint64_t, uint64_t, uint64_t, hfdl_link_expiry);
    __Proxy(hfdl_link_restarts, uint64_t, uint64_t, uint64_t, hfdl_link_restarts);

protected:
    virtual void register_fields() override {
        tracker_component::register_fields();

        register_field("adsb.ext.status.records",
                "records of the extension's JSON types (uat978, vdl2, acars, hfdl, hfdl_gs, adsl, ogn, "
                "flarm, satcom), whatever became of them",
                &records);
        register_field("adsb.ext.status.records_uat978", "uat978 records", &records_uat978);
        register_field("adsb.ext.status.rejected_json",
                "records refused unparsed: over 4096 bytes, not JSON, not a JSON object, a name "
                "repeated in one object, or (hfdl, hfdl_gs) a required field missing or bad",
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
        register_field("adsb.ext.status.records_vdl2", "vdl2 records", &records_vdl2);
        register_field("adsb.ext.status.records_acars", "acars records", &records_acars);
        register_field("adsb.ext.status.records_hfdl", "hfdl records", &records_hfdl);
        register_field("adsb.ext.status.records_hfdl_gs", "hfdl_gs records", &records_hfdl_gs);
        register_field("adsb.ext.status.records_adsl", "adsl records", &records_adsl);
        register_field("adsb.ext.status.records_ogn", "ogn records", &records_ogn);
        register_field("adsb.ext.status.records_flarm", "flarm records", &records_flarm);
        register_field("adsb.ext.status.records_satcom", "satcom records", &records_satcom);
        register_field("adsb.ext.status.rejected_rule",
                "records refused whole by a strict contract (FLARM band, SATCOM): a field it does "
                "not have, a value out of range or of the wrong type, a rule broken",
                &rejected_rule);
        register_field("adsb.ext.status.copies",
                "copies found of a VDL2 or ACARS record on a neighbouring channel (within 1 s, the "
                "same frame; the weaker of the two is the copy): a copy after the stronger record "
                "is not applied; one before it keeps its counts, and its frequency is taken back",
                &copies);
        register_field("adsb.ext.status.datalink_positions",
                "datalink positions kept (adsb.ext.datalink_position; never the device's location)",
                &datalink_positions);
        register_field("adsb.ext.status.datalink_positions_older",
                "datalink positions not kept: older, by their own time, than the one kept",
                &datalink_positions_older);
        register_field("adsb.ext.status.reg_map_size",
                "registration -> ICAO address pairs held (in memory only, never published)",
                &reg_map_size);
        register_field("adsb.ext.status.reg_map_max", "adsb_ext_reg_map_max (0: no map)",
                &reg_map_max);
        register_field("adsb.ext.status.reg_map_expiry", "adsb_ext_reg_map_expiry, seconds",
                &reg_map_expiry);
        register_field("adsb.ext.status.reg_learned", "registration -> ICAO pairs learned",
                &reg_learned);
        register_field("adsb.ext.status.reg_changed",
                "registrations learned again with another ICAO address (the newer kept)",
                &reg_changed);
        register_field("adsb.ext.status.reg_withheld",
                "registration and ICAO address pairs that failed the pairing check (an N-number "
                "and another address, a US address and another registration, the ICAO database's "
                "registration another, or the database lists the registration under another "
                "address): neither learned, nor shown, nor in the kismetdb", &reg_withheld);
        register_field("adsb.ext.status.reg_attached",
                "records keyed by registration alone (ACARS, Iridium) put on an ICAO device "
                "through the map", &reg_attached);
        register_field("adsb.ext.status.reg_index_size",
                "registrations outside the US block the ICAO database lists, indexed for the "
                "pairing check (0: no database)", &reg_index_size);
        register_field("adsb.ext.status.hfdl_link_expiry",
                "adsb_ext_hfdl_link_expiry, seconds (0: never)", &hfdl_link_expiry);
        register_field("adsb.ext.status.hfdl_link_restarts",
                "HFDL link-id devices heard again after adsb_ext_hfdl_link_expiry: their HFDL "
                "fields, datalink position and registration were cleared first (another logon)",
                &hfdl_link_restarts);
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
    std::shared_ptr<tracker_element_uint64> records_vdl2, records_acars, records_hfdl,
        records_hfdl_gs, records_adsl, records_ogn, records_flarm, records_satcom, rejected_rule,
        copies, datalink_positions, datalink_positions_older, reg_map_size, reg_map_max,
        reg_map_expiry, reg_learned, reg_changed, reg_withheld, reg_attached, reg_index_size,
        hfdl_link_expiry, hfdl_link_restarts;
};

/* ---------------------------------------------------------------------------------------------
 * The type table */

/* What every type's parser makes of a record, and apply() takes */
struct adsb_ext_target;
using adsb_ext_writer = std::function<std::string (const std::shared_ptr<adsb_tracked_ext>&,
        uint64_t, time_t, const adsb_ext_target&)>;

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
    adsb_ext_writer write;

    // The other links (vdl2, acars, hfdl, hfdl_gs, adsl, ogn, flarm, satcom). Their records never
    // put the receiver's GPS on the device, and their frequency is the record's or none (0).
    bool link = false;
    std::string registration;       // as the record gave it ("" none)
    std::string reg_key;            // adsb_ext::registration_key() of it
    bool by_registration = false;   // keyed by registration: the map may put it on an ICAO device
    bool teaches = false;           // its ICAO address and registration may be learned as a pair
    bool reg_shown = true;          // its registration passed the pairing check (apply() says)
    bool pair_ok = false;           // the pairing check ran and passed (apply() says)
    std::optional<adsb_ext::datalink_position> dpos;
    std::string copy_key;           // the copy filter's key ("" none)
    int64_t rx_ms = 0;
    double level = 0;
    uint32_t take_back_khz = 0;     // an earlier copy's frequency, to take back off the device
    std::shared_ptr<adsb_ext::hfdl_gs_record> gs;   // an HFDL ground station: not an aircraft
    nlohmann::json kept;            // the record as taken: what the kismetdb keeps of it
};

class kis_adsb_ext_state;

struct adsb_ext_type {
    const char *json_type;              // the JSON block's type, exact
    const uint32_t *freq_khz;           // the frequencies a record may name, 0-terminated;
                                        // nullptr: the record's own (0: none)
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
    t.kept = uat978_kept(rec, *r);
    t.pos = uat978_position(*r);
    t.callsign = r->callsign;
    t.fallback_type = r->qualifier == 4 ? "Ground vehicle" :
        r->qualifier == 5 ? "Beacon" : "Aircraft";
    t.write = [r](const std::shared_ptr<adsb_tracked_ext>& ext, uint64_t us, time_t now,
            const adsb_ext_target&) {
        return write_uat(ext, *r, us, now);
    };
    return s;
}

/* The other links: the FLARM band (adsl, ogn, flarm), the datalinks (vdl2, acars, hfdl,
 * satcom) and HFDL ground stations (hfdl_gs) */

static std::string write_flarm(const std::shared_ptr<adsb_tracked_ext>& ext,
        const adsb_ext::flarm_record& r, uint64_t us, time_t now) {
    auto f = ext->get_flarm();
    f->inc_packets();
    if (us < f->last_us)
        return "";
    f->last_us = us;
    f->set_last_time(now);
    f->set_protocol(r.protocol);
    f->set_address_type(r.address_type);
    f->set_stealth(r.stealth);
    f->set_relayed(r.relayed);
    f->set_relay_count((uint8_t) r.relay_count);
    f->set_amt((uint8_t) r.amt);
    f->set_aircraft_category((uint8_t) r.aircraft_category);
    f->set_emergency((uint8_t) (r.protocol == "ogn" ? (r.ogn_emergency ? 1 : 0) : r.emergency));
    f->set_flight_state(r.flight_state);
    f->set_band(r.band);
    f->set_aircraft_type((uint8_t) r.aircraft_type);
    f->set_aircraft_type_name(r.aircraft_type_name);
    f->set_fix_quality((uint8_t) r.fix_quality);
    f->set_has_position(r.has_position);
    f->set_alt_m(r.alt_m ? *r.alt_m : 0);
    f->set_alt_std_m(r.alt_std_m ? *r.alt_std_m : 0);
    f->set_gs_ms(r.gs_ms ? *r.gs_ms : 0);
    f->set_track_deg(r.track_deg ? *r.track_deg : 0);
    f->set_vert_rate_ms(r.vert_rate_ms ? *r.vert_rate_ms : r.climb_ms ? *r.climb_ms : 0);
    f->set_freq_khz(r.freq_khz);
    f->set_level_dbfs(r.level_dbfs);
    f->set_snr_db(r.snr_db);
    f->set_freq_err_khz(r.freq_err_khz);
    return "";
}

static adsb_ext::status parse_flarm_band(const nlohmann::json& rec, const char *type,
        adsb_ext_target& t) {
    using namespace adsb_ext;
    auto r = std::make_shared<flarm_record>();
    auto s = flarm_parse(rec, type, *r);
    if (s != status::ok)
        return s;

    t.link = true;
    t.icao = r->icao;
    t.address = r->address;
    t.ns = r->ns;
    t.sub = r->sub;
    t.ns_name = r->ns_name;
    t.label = r->name_word;
    t.via = r->via;
    t.freq_khz = r->freq_khz;
    if (r->has_position) {
        position p;
        p.lat = r->lat;
        p.lon = r->lon;
        if (r->alt_m) {
            p.alt_m = *r->alt_m;
            p.has_alt = true;
        }
        if (r->gs_ms)
            p.speed_kmh = *r->gs_ms * 3.6;
        if (r->track_deg)
            p.heading = *r->track_deg;
        t.pos = p;
    }
    const char *ogn_type = r->protocol == "ogn" && r->has_position ?
        ogn_device_type(r->aircraft_type) : nullptr;
    t.fallback_type = ogn_type != nullptr ? ogn_type : "Aircraft";
    t.kept = r->kept;
    t.write = [r](const std::shared_ptr<adsb_tracked_ext>& ext, uint64_t us, time_t now,
            const adsb_ext_target&) {
        return write_flarm(ext, *r, us, now);
    };
    return s;
}

static adsb_ext::status parse_adsl(const nlohmann::json& rec, adsb_ext_target& t,
        unsigned int& dropped) {
    dropped = 0;
    return parse_flarm_band(rec, "adsl", t);
}

static adsb_ext::status parse_ogn(const nlohmann::json& rec, adsb_ext_target& t,
        unsigned int& dropped) {
    dropped = 0;
    return parse_flarm_band(rec, "ogn", t);
}

static adsb_ext::status parse_flarm(const nlohmann::json& rec, adsb_ext_target& t,
        unsigned int& dropped) {
    dropped = 0;
    return parse_flarm_band(rec, "flarm", t);
}

static void write_datalink(const std::shared_ptr<adsb_tracked_ext>& ext,
        const adsb_ext::datalink_record& r, uint64_t us, time_t now, bool reg_shown) {
    using namespace adsb_ext;
    std::shared_ptr<adsb_tracked_datalink> d;
    if (r.via == via_vdl2)
        d = ext->get_vdl2();
    else if (r.via == via_acars)
        d = ext->get_acars();
    else if (r.via == via_hfdl)
        d = ext->get_hfdl();
    else
        d = ext->get_satcom();

    d->inc_packets();
    if (us < d->last_us)
        return;
    d->last_us = us;
    d->set_last_time(now);
    d->set_link(r.via == via_vdl2 ? "vdl2" : r.via == via_acars ? "acars" :
            r.via == via_hfdl ? "hfdl" : "satcom " + r.link);
    d->set_direction(r.direction);
    d->set_registration(reg_shown ? r.registration : "");
    d->set_flight(r.flight);
    d->set_label(r.msg_label);
    d->set_block_id(r.block_id);
    d->set_mode(r.mode);
    d->set_ack(r.ack);
    d->set_frame_type(r.frame_type);
    d->set_command(r.command);
    d->set_xid_type(r.xid_type);
    d->set_gs_address(r.gs_address);
    d->set_gs_id((uint16_t) r.gs_id);
    d->set_gs_name(r.gs_name);
    d->set_ac_id((uint16_t) r.ac_id);
    d->set_link_id(r.link_id);
    d->set_lpdu_type(r.lpdu_type);
    d->set_hfnpdu_type(r.hfnpdu_type);
    d->set_icao_source(r.icao_source);
    d->set_kind(r.kind);
    d->set_ges((uint16_t) r.ges);
    d->set_bps((uint32_t) r.bps);
    d->set_bit_rate((uint32_t) r.bit_rate);
    d->set_slot(r.slot);
    d->set_has_text(r.has_text);
    d->set_more(r.more);
    d->set_airborne(r.airborne);
    d->set_freq_khz(r.freq_khz);
    d->set_level_db(r.level_db);
    d->set_noise_db(r.noise_db);
    d->set_snr_db(r.snr_db);
    d->set_ebno_db(r.ebno_db);
    d->set_freq_skew(r.freq_skew);
    d->set_fec_octets((uint16_t) r.fec_octets);
    d->set_errors((uint16_t) r.errors);
    d->set_have(r.have);
}

static void target_of_datalink(const std::shared_ptr<adsb_ext::datalink_record>& r,
        adsb_ext_target& t) {
    using namespace adsb_ext;
    t.link = true;
    t.icao = r->icao;
    t.address = r->address;
    t.ns = r->ns;
    t.sub = r->sub;
    t.ns_name = r->ns_name;
    t.label = r->name_word;
    t.via = r->via;
    t.freq_khz = r->freq_khz;
    t.registration = r->registration;
    t.reg_key = r->reg_key;
    t.by_registration = !r->icao && r->ns == ns_registration;
    t.teaches = r->teaches;
    t.dpos = r->pos;
    t.copy_key = r->copy_key;
    t.rx_ms = r->rx_time_ms;
    t.level = r->level_db;
    t.kept = r->kept;
    t.write = [r](const std::shared_ptr<adsb_tracked_ext>& ext, uint64_t us, time_t now,
            const adsb_ext_target& tt) {
        write_datalink(ext, *r, us, now, tt.reg_shown);
        return std::string();
    };
}

static adsb_ext::status parse_datalink(const nlohmann::json& rec, adsb_ext_target& t,
        unsigned int& dropped,
        adsb_ext::status (*parser)(const nlohmann::json&, adsb_ext::datalink_record&)) {
    auto r = std::make_shared<adsb_ext::datalink_record>();
    auto s = parser(rec, *r);
    dropped = r->dropped;
    if (s == adsb_ext::status::ok)
        target_of_datalink(r, t);
    return s;
}

static adsb_ext::status parse_vdl2(const nlohmann::json& rec, adsb_ext_target& t,
        unsigned int& dropped) {
    return parse_datalink(rec, t, dropped, &adsb_ext::vdl2_parse);
}

static adsb_ext::status parse_acars(const nlohmann::json& rec, adsb_ext_target& t,
        unsigned int& dropped) {
    return parse_datalink(rec, t, dropped, &adsb_ext::acars_parse);
}

static adsb_ext::status parse_hfdl(const nlohmann::json& rec, adsb_ext_target& t,
        unsigned int& dropped) {
    return parse_datalink(rec, t, dropped, &adsb_ext::hfdl_parse);
}

static adsb_ext::status parse_satcom(const nlohmann::json& rec, adsb_ext_target& t,
        unsigned int& dropped) {
    return parse_datalink(rec, t, dropped, &adsb_ext::satcom_parse);
}

static adsb_ext::status parse_hfdl_gs(const nlohmann::json& rec, adsb_ext_target& t,
        unsigned int& dropped) {
    auto r = std::make_shared<adsb_ext::hfdl_gs_record>();
    auto s = adsb_ext::hfdl_gs_parse(rec, *r);
    dropped = r->dropped;
    if (s != adsb_ext::status::ok)
        return s;
    t.link = true;
    t.gs = r;
    t.address = (uint32_t) r->gs_id;
    t.ns = adsb_ext::ns_hfdl_gs;
    t.ns_name = "hfdl_gs";
    t.freq_khz = r->freq_khz;
    t.kept = r->kept;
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
    int ext_id = -1, hfdl_gs_id = -1;

    unsigned int max_devices = 4096;
    std::atomic<time_t> last_cap_warning{0};

    std::atomic<uint64_t> records{0}, records_uat978{0}, rejected_json{0}, rejected_address{0},
        rejected_capped{0}, fields_dropped{0}, relayed_held{0}, tagged_1090{0},
        positions_1090{0};
    std::atomic<uint64_t> records_vdl2{0}, records_acars{0}, records_hfdl{0}, records_hfdl_gs{0},
        records_adsl{0}, records_ogn{0}, records_flarm{0}, records_satcom{0}, rejected_rule{0},
        copies{0}, datalink_positions{0}, datalink_positions_older{0}, reg_learned{0},
        reg_changed{0}, reg_withheld{0}, reg_attached{0}, hfdl_link_restarts{0};

    // The registration -> ICAO address map and the copy filter, under links_mutex
    unsigned int reg_map_max = 4096;
    unsigned int reg_map_expiry = 21600;
    kis_mutex links_mutex;
    adsb_ext::registration_map reg_map;
    adsb_ext::copy_filter copies_seen;

    // Kismet's ICAO database by registration, outside the US block: filled at start-up, then
    // only read
    adsb_ext::registration_index reg_index;

    // HFDL link-id devices heard again after this long (seconds; 0 never) start afresh
    unsigned int hfdl_link_expiry = 1800;

    kis_mutex status_mutex;
    std::shared_ptr<adsb_ext_status> status;

    static const adsb_ext_type types[];

    static int chain_handler(CHAINCALL_PARMS);
    void handle(const std::shared_ptr<kis_packet>& in_pack);
    void tag_1090(const std::shared_ptr<kis_packet>& in_pack);
    void take(const adsb_ext_type& type, const std::shared_ptr<kis_json_packinfo>& json,
            const std::shared_ptr<kis_packet>& in_pack);
    bool capped(const mac_addr& mac);
    void apply(adsb_ext_target& t, const std::shared_ptr<kis_packet>& in_pack);
    void apply_hfdl_gs(const adsb_ext_target& t, const std::shared_ptr<kis_packet>& in_pack);
    std::shared_ptr<adsb_tracked_ext> ext_of(const std::shared_ptr<kis_tracked_device_base>& dev);
};

static const uint32_t uat978_freqs[] = { 978000, 0 };

/* One row per JSON type. A datalink type (vdl2, acars, hfdl, satcom) sets no position in its
 * target: its positions go to a sub-record of their own, adsb.ext.datalink_position, never to the
 * device's location. iridium_sat and iridium_activity are no aircraft: the IRIDIUM phy's
 * (phy_iridium.h). */
const adsb_ext_type kis_adsb_ext_state::types[] = {
    { "uat978", uat978_freqs, 978000, &parse_uat978, &kis_adsb_ext_state::records_uat978 },
    { "vdl2", nullptr, 0, &parse_vdl2, &kis_adsb_ext_state::records_vdl2 },
    { "acars", nullptr, 0, &parse_acars, &kis_adsb_ext_state::records_acars },
    { "hfdl", nullptr, 0, &parse_hfdl, &kis_adsb_ext_state::records_hfdl },
    { "hfdl_gs", nullptr, 0, &parse_hfdl_gs, &kis_adsb_ext_state::records_hfdl_gs },
    { "adsl", nullptr, 0, &parse_adsl, &kis_adsb_ext_state::records_adsl },
    { "ogn", nullptr, 0, &parse_ogn, &kis_adsb_ext_state::records_ogn },
    { "flarm", nullptr, 0, &parse_flarm, &kis_adsb_ext_state::records_flarm },
    { "satcom", nullptr, 0, &parse_satcom, &kis_adsb_ext_state::records_satcom },
};

static unsigned int adsb_ext_opt_uint(const char *name, unsigned int def) {
    try {
        return Globalreg::globalreg->kismet_config->fetch_opt_uint(name, def);
    } catch (const std::exception&) {
        _MSG_ERROR("{} is not a number, using {}", name, def);
        return def;
    }
}

/* The pairing check's registration index (adsb_ext_records.h) from the ICAO database Kismet's
 * own lookups read (icao_lookup, icaofile, as kis_adsb_icao has them): once, at start-up; the
 * database is sorted by address, so it is read through rather than kept */
static void load_registration_index(adsb_ext::registration_index& index) {
    auto config = Globalreg::globalreg->kismet_config;
    if (!config->fetch_opt_bool("icao_lookup", true)) {
        _MSG_INFO("ADS-B: no ICAO database (icao_lookup=false): the pairing check of a "
                "registration and an ICAO address goes without it");
        return;
    }
    auto path = config->expand_log_path(
            config->fetch_opt_dfl("icaofile", "%S/kismet/kismet_adsb_icao.txt.gz"), "", "", 0, 1);
    gzFile f = gzopen(path.c_str(), "r");
    if (f == nullptr) {
        _MSG_INFO("ADS-B: could not open the ICAO database {}: the pairing check of a "
                "registration and an ICAO address goes without it", path);
        return;
    }
    char buf[2048];
    while (gzgets(f, buf, sizeof(buf)) != nullptr)
        if (buf[0] != '#')
            index.add_line(buf);
    gzclose(f);
    index.finish();
    _MSG_INFO("ADS-B: {} registrations outside the US block indexed from the ICAO database: a "
            "registration it lists under other addresses only is never paired with another",
            index.size());
}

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
    st->hfdl_gs_id =
        st->entrytracker->register_field("adsb.hfdl_gs",
                tracker_element_factory<adsb_tracked_hfdl_gs>(),
                "HFDL ground station");
    auto status_id =
        st->entrytracker->register_field("adsb.ext.status",
                tracker_element_factory<adsb_ext_status>(),
                "ADS-B phy extension status");
    st->status = std::make_shared<adsb_ext_status>(status_id);

    st->max_devices = adsb_ext_opt_uint("adsb_ext_max_devices", 4096);
    st->status->set_max_devices(st->max_devices);
    st->reg_map_max = adsb_ext_opt_uint("adsb_ext_reg_map_max", 4096);
    st->reg_map_expiry = adsb_ext_opt_uint("adsb_ext_reg_map_expiry", 21600);
    st->reg_map.configure(st->reg_map_max, st->reg_map_expiry);
    st->status->set_reg_map_max(st->reg_map_max);
    st->status->set_reg_map_expiry(st->reg_map_expiry);
    st->hfdl_link_expiry = adsb_ext_opt_uint("adsb_ext_hfdl_link_expiry", 1800);
    st->status->set_hfdl_link_expiry(st->hfdl_link_expiry);
    load_registration_index(st->reg_index);
    st->status->set_reg_index_size(st->reg_index.size());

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
            "{} (UAT 978 MHz, VDL2, VHF ACARS, HFDL, ADS-L, OGN, FLARM, Inmarsat Aero and Iridium "
            "ACARS) into the same ADS-B devices, by ICAO address; other addresses get devices of "
            "their own, never looked up in the ICAO database; {} (adsb_ext_max_devices)",
            types, cap);
    if (st->reg_map_max == 0)
        _MSG_INFO("ADS-B: no registration -> ICAO address map (adsb_ext_reg_map_max=0): ACARS "
                "and Iridium records stay on registration devices");
    else
        _MSG_INFO("ADS-B: registration -> ICAO address pairs from VDL2, Inmarsat Aero and HFDL "
                "records (at most {}, each forgotten {} s after it was last heard; in memory only) "
                "put ACARS and Iridium records on the aircraft's ICAO device",
                st->reg_map_max, st->reg_map_expiry);
    if (st->hfdl_link_expiry == 0)
        _MSG_INFO("ADS-B: HFDL aircraft known by link id alone keep their HFDL fields however "
                "long they go unheard (adsb_ext_hfdl_link_expiry=0)");
    else
        _MSG_INFO("ADS-B: an HFDL aircraft known by link id alone, unheard for {} s, is taken "
                "as another logon: its HFDL fields, datalink position and registration start afresh "
                "(adsb_ext_hfdl_link_expiry)", st->hfdl_link_expiry);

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
                    s->set_records_vdl2(state->records_vdl2);
                    s->set_records_acars(state->records_acars);
                    s->set_records_hfdl(state->records_hfdl);
                    s->set_records_hfdl_gs(state->records_hfdl_gs);
                    s->set_records_adsl(state->records_adsl);
                    s->set_records_ogn(state->records_ogn);
                    s->set_records_flarm(state->records_flarm);
                    s->set_records_satcom(state->records_satcom);
                    s->set_rejected_rule(state->rejected_rule);
                    s->set_copies(state->copies);
                    s->set_datalink_positions(state->datalink_positions);
                    s->set_datalink_positions_older(state->datalink_positions_older);
                    s->set_reg_learned(state->reg_learned);
                    s->set_reg_changed(state->reg_changed);
                    s->set_reg_withheld(state->reg_withheld);
                    s->set_reg_attached(state->reg_attached);
                    s->set_hfdl_link_restarts(state->hfdl_link_restarts);
                    {
                        kis_lock_guard<kis_mutex> lk(state->links_mutex, "adsb_ext status");
                        s->set_reg_map_size(state->reg_map.size());
                    }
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

    // Nothing may be thrown out of a chain handler. A record of these types that failed is
    // logged as refused, as one the parsers refuse: its block may hold what must never be stored
    try {
        s->handle(in_pack);
    } catch (const std::exception&) {
        s->rejected_json++;
        try {
            auto json = in_pack->fetch<kis_json_packinfo>(s->pack_comp_json);
            if (json != nullptr)
                for (const auto& t : types)
                    if (json->type == t.json_type) {
                        json->json_string = "{\"refused\":\"error\"}";
                        break;
                    }
        } catch (const std::exception&) {
        }
    }
    return 0;
}

void kis_adsb_ext_state::handle(const std::shared_ptr<kis_packet>& in_pack) {
    auto json = in_pack->fetch<kis_json_packinfo>(pack_comp_json);
    if (json == nullptr)
        return;

    // Every JSON packet of every source passes here
    const auto& type = json->type;

    // A packet in error, filtered or a duplicate is not taken. The kismetdb may still log it
    // (Kismet logs duplicates by default, and a v2/v3 report can carry a frame and a JSON block
    // together), and a block of these types may hold what must never be stored: only why it was
    // not taken is kept (uat978's too).
    if (in_pack->error || in_pack->filtered || in_pack->duplicate) {
        for (const auto& t : types) {
            if (type == t.json_type) {
                json->json_string = adsb_ext::untaken_block(in_pack->error, in_pack->filtered);
                return;
            }
        }
        return;
    }

    if (type == "adsb" || type == "RTLadsb") {
        tag_1090(in_pack);
        return;
    }

    for (const auto& t : types) {
        if (type == t.json_type) {
            take(t, json, in_pack);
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

void kis_adsb_ext_state::take(const adsb_ext_type& type,
        const std::shared_ptr<kis_json_packinfo>& json,
        const std::shared_ptr<kis_packet>& in_pack) {
    records++;
    (this->*type.counter)++;

    const std::string& text = json->json_string;
    nlohmann::json rec;
    adsb_ext_target t;
    unsigned int dropped = 0;
    adsb_ext::status s;

    if (type.freq_khz != nullptr) {
        // uat978, as it always was: size first, then the parse; nlohmann::json refuses NaN,
        // Infinity and numbers beyond a double (1e999), and every number field is checked to be
        // finite anyway
        if (text.size() > adsb_ext::max_json) {
            s = adsb_ext::status::rejected_json;
        } else {
            try {
                rec = nlohmann::json::parse(text);
                s = rec.is_object() ? adsb_ext::status::ok : adsb_ext::status::rejected_json;
            } catch (const std::exception&) {
                s = adsb_ext::status::rejected_json;
            }
        }
        if (s == adsb_ext::status::ok)
            s = type.parse(rec, t, dropped);
    } else {
        // The other links: a name twice in an object refuses the record too
        s = adsb_ext::parse_json_object(text, rec);
        if (s == adsb_ext::status::ok)
            s = type.parse(rec, t, dropped);
    }

    if (s != adsb_ext::status::ok) {
        if (s == adsb_ext::status::rejected_json)
            rejected_json++;
        else if (s == adsb_ext::status::rejected_rule)
            rejected_rule++;
        else
            rejected_address++;
        // The kismetdb keeps every JSON packet's block: of a refused record of these types, only
        // that it was refused (it may hold what must never be stored)
        json->json_string = fmt::format("{{\"refused\":\"{}\"}}", adsb_ext::status_name(s));
        return;
    }

    if (type.freq_khz != nullptr) {
        bool known = false;
        for (const uint32_t *f = type.freq_khz; *f != 0; f++)
            known = known || *f == t.freq_khz;
        if (!known)
            t.freq_khz = type.default_freq_khz;
    }

    fields_dropped += dropped;

    // A registration with an ICAO address (before apply(), which may attach a registration to an
    // address the record itself never named)
    const bool pair = t.icao && !t.reg_key.empty();

    [&]() {
        // A copy of a stronger record on a neighbouring channel adds nothing; a stronger one
        // after its copy takes the copy's frequency back
        if (!t.copy_key.empty()) {
            adsb_ext::copy_filter::result c;
            {
                kis_lock_guard<kis_mutex> lk(links_mutex, "adsb_ext copies");
                c = copies_seen.check(t.copy_key, t.rx_ms, t.level, t.freq_khz);
            }
            if (c.v == adsb_ext::copy_filter::verdict::copy) {
                copies++;
                return;
            }
            if (c.v == adsb_ext::copy_filter::verdict::stronger) {
                copies++;
                if (c.earlier_freq_khz != t.freq_khz)
                    t.take_back_khz = c.earlier_freq_khz;
            }
        }

        if (t.gs != nullptr)
            apply_hfdl_gs(t, in_pack);
        else
            apply(t, in_pack);
    }();

    // The kismetdb keeps every JSON packet's block: of these types only the fields taken, as they
    // were taken, never a field of no contract; and a registration beside an ICAO address only
    // when the pair passed the pairing check, never one apply() withheld, nor one of a record
    // that did not reach the check (a copy, a record over the cap). uat978's: its address,
    // qualifier and the fields its parser kept (adsb_ext::uat978_kept)
    if (pair && !t.pair_ok) {
        t.kept.erase("registration");
        t.kept.erase("reg");
    }
    json->json_string = t.kept.dump();
}

/* The cap, before any lookup in the ICAO database (which keeps every address it was asked for):
 * only a new device counts. The phy view's size is read without its lock, before the device
 * list's is taken; records handled at the same moment may pass it by a few. */
bool kis_adsb_ext_state::capped(const mac_addr& mac) {
    if (max_devices == 0 ||
            devicetracker->fetch_device(device_key(phy->fetch_phyname_hash(), mac)) != nullptr)
        return false;
    auto view = devicetracker->get_phy_view(phy->fetch_phy_id());
    if (view == nullptr || view->get_list_sz() < max_devices)
        return false;
    rejected_capped++;
    time_t now = time(0);
    time_t last = last_cap_warning;
    if (now - last >= 60 && last_cap_warning.compare_exchange_strong(last, now))
        _MSG_ERROR("ADS-B: the ADSB phy has {} devices (adsb_ext_max_devices): records "
                "of new aircraft are refused", max_devices);
    return true;
}

/* A record's aircraft: its device, adsb.device and adsb.ext, and its position */
void kis_adsb_ext_state::apply(adsb_ext_target& t, const std::shared_ptr<kis_packet>& in_pack) {
    time_t now = in_pack->ts.tv_sec;

    // A record keyed by registration alone goes on the ICAO device its registration was learned
    // to fly, when the map holds it
    bool attached = false;
    if (t.by_registration && !t.reg_key.empty()) {
        std::optional<uint32_t> a;
        {
            kis_lock_guard<kis_mutex> lk(links_mutex, "adsb_ext reg find");
            a = reg_map.find(t.reg_key, now);
        }
        if (a) {
            t.icao = true;
            t.address = *a;
            t.ns_name = "icao";
            attached = true;
        }
    }

    mac_addr mac;
    if (t.icao) {
        mac = icao_to_mac(t.address);
    } else {
        auto m = adsb_ext::ns_mac(t.ns, t.address, t.sub);
        mac = mac_addr(m.data(), 6);
    }

    if (capped(mac))
        return;
    if (attached)
        reg_attached++;

    const auto *via = adsb_ext::via_by_bit(t.via);
    if (via == nullptr)
        return;
    const auto pclass = via->pclass;

    uint64_t us = (uint64_t) in_pack->ts.tv_sec * 1000000 + (uint64_t) in_pack->ts.tv_usec;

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

    // A registration with an ICAO address: shown, and learned, only when the pair is plausible
    // (the FAA's privacy ICAO address programme: never link an address to a registration that is
    // not its own). One attached through the map passed the check when it was learned. A pair
    // withheld here is not in the kismetdb either (take() leaves its registration out).
    std::shared_ptr<kis_tracked_device_base> reg_device;
    if (t.icao && !t.reg_key.empty() && !attached) {
        std::string db_regid = icao_record != icaodb->get_unknown_icao() ?
            icao_record->get_regid() : "";
        t.pair_ok = adsb_ext::registration_pair_plausible(t.reg_key, t.address, db_regid,
                &reg_index);
        if (!t.pair_ok) {
            t.reg_shown = false;
            reg_withheld++;
        } else if (t.teaches) {
            adsb_ext::registration_map::learned l;
            {
                kis_lock_guard<kis_mutex> lk(links_mutex, "adsb_ext reg learn");
                l = reg_map.learn(t.reg_key, t.address, now);
            }
            if (l == adsb_ext::registration_map::learned::added ||
                    l == adsb_ext::registration_map::learned::changed) {
                if (l == adsb_ext::registration_map::learned::added)
                    reg_learned++;
                else
                    reg_changed++;
                // The registration's own device, if records of it came before the pair: it stays
                // as history, and says where its aircraft went
                auto m = adsb_ext::ns_mac(adsb_ext::ns_registration,
                        adsb_ext::registration_hash24(t.reg_key), 0);
                reg_device = devicetracker->fetch_device(device_key(phy->fetch_phyname_hash(),
                            mac_addr(m.data(), 6)));
            }
        }
    }

    kis_lock_guard<kis_mutex> lk(devicetracker->get_devicelist_mutex(), "adsb_ext apply");

    // An HFDL link-id device lasts from one logon to the next (the HFDL contract): heard again
    // after hfdl_link_expiry, its link id may be another aircraft's, or its own at a later logon,
    // so its HFDL fields, datalink position and registration start afresh. The device itself stays, with its
    // counts and first time: an extension cannot remove a device from Kismet's tracker.
    bool link_restart = false;
    if (hfdl_link_expiry != 0 && !t.icao && t.ns == adsb_ext::ns_datalink &&
            t.sub == adsb_ext::ns_datalink_hfdl_sub) {
        auto prior = devicetracker->fetch_device_nr(device_key(phy->fetch_phyname_hash(), mac));
        link_restart = prior != nullptr &&
            now - prior->get_last_time() > (time_t) hfdl_link_expiry;
    }

    // The flags the base's own process_adsb_hex() uses, but never UCD_UPDATE_LOCATION: the
    // packet's GPS is the receiver's, and the receiver's position never goes on an aircraft, on
    // any link. On a base that keeps aircraft positions in the location (cfe427074), the
    // aircraft's own position is put there below; on one that keeps them in the reported
    // location (R1), there, and the location stays empty. (R1's process_adsb_hex() does put the
    // receiver's GPS in the location of the 1090 MHz aircraft it makes itself: that is the base's
    // phy, which this extension does not change.) The other links' records add a frequency only
    // when they name one.
#ifdef UCD_UPDATE_REPORTED_LOCATION
    unsigned int flags = UCD_UPDATE_FREQUENCIES | UCD_UPDATE_PACKETS | UCD_UPDATE_SIGNAL |
        UCD_UPDATE_SEENBY;
#else
    unsigned int flags = UCD_UPDATE_FREQUENCIES | UCD_UPDATE_PACKETS | UCD_UPDATE_SEENBY;
#endif
    if (t.link && t.freq_khz == 0)
        flags &= ~(unsigned int) UCD_UPDATE_FREQUENCIES;
    auto basedev = devicetracker->update_common_device(mac, phy, in_pack, flags, "ADSB");
    if (basedev == nullptr)
        return;

    basedev->set_manuf(manuf);

    // A copy's frequency taken back: the stronger record says the frame's channel
    if (t.take_back_khz != 0) {
        auto fm = basedev->get_freq_khz_map();
        auto fi = fm->find((double) t.take_back_khz);
        if (fi != fm->end()) {
            if (fi->second <= 1)
                fm->erase(fi);
            else
                fi->second -= 1;
        }
    }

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
    if (link_restart) {
        // The registration too, before the registration below: a link-id device's registration
        // is the logon's, and the new logon's aircraft may be another
        ext->clear_hfdl();
        ext->clear_datalink_position();
        ext->set_registration("");
        ext->reg_collision_logged = false;
        hfdl_link_restarts++;
    }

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

    // The registration: one per device. A registration device whose MAC another registration's
    // hash also gives (1 in 16.7 million a pair) keeps its first and says so once.
    if (!t.registration.empty() && t.reg_shown) {
        auto had = ext->get_registration();
        if (had.empty() || t.icao) {
            ext->set_registration(t.registration);
        } else if (adsb_ext::registration_key(had) != t.reg_key && !ext->reg_collision_logged) {
            ext->reg_collision_logged = true;
            _MSG_INFO("ADS-B: registrations {} and {} have one registration device ({}); the "
                    "device keeps {}", had, t.registration, mac.mac_to_string(), had);
        }
    }

    std::string emitter = t.write ? t.write(ext, us, now, t) : "";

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
    } else if (t.by_registration) {
        // An aircraft known by its registration alone: named by it, never looked up
        basedev->set_tracker_type_string(devicetracker->get_cached_devicetype("Aircraft"));
        basedev->set_devicename(ext->get_registration().empty() ? t.registration :
                ext->get_registration());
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

    // A datalink position: the aircraft's own report, kept in its sub-record, newest by its own
    // time; never the device's location
    if (t.dpos) {
        const auto& p = *t.dpos;
        auto dp = ext->get_datalink_position();
        int64_t when = p.time_ms != 0 ? p.time_ms : (int64_t) now * 1000;
        if (dp->get_positions() > 0 && when < dp->time_ms) {
            datalink_positions_older++;
        } else {
            dp->time_ms = when;
            dp->set_lat(p.lat);
            dp->set_lon(p.lon);
            dp->set_has_alt(p.alt_ft.has_value());
            dp->set_alt_ft(p.alt_ft ? *p.alt_ft : 0);
            dp->set_accuracy_nm(p.accuracy_nm ? *p.accuracy_nm : -1);
            dp->set_source(p.source);
            dp->set_via(via->name);
            dp->set_time((double) when / 1000.0);
            dp->set_own_time(p.own_time);
            dp->set_received_time(now);
            dp->set_freq_khz(t.freq_khz);
            dp->inc_positions();
            datalink_positions++;
        }
    }

    // The registration device of a pair just learned
    if (reg_device != nullptr && reg_device != basedev)
        ext_of(reg_device)->set_now_icao(fmt::format("{:06x}", t.address));

    if (new_adsb) {
        if (t.icao)
            _MSG_INFO("Detected new ADSB device ICAO {}, heard via {}{}", icao_s, via->name,
                    t.callsign ? " " + *t.callsign : "");
        else if (t.by_registration)
            _MSG_INFO("Detected new ADSB device {} (registration), heard via {}", t.registration,
                    via->name);
        else
            _MSG_INFO("Detected new ADSB device {} ~{:06x} ({} address), heard via {}{}", t.label,
                    t.address, t.ns_name, via->name, t.callsign ? " " + *t.callsign : "");
    }
}

/* An HFDL ground station: a device of the ADSB phy (no adsb.device: it is no aircraft), at its
 * published location, never the receiver's */
void kis_adsb_ext_state::apply_hfdl_gs(const adsb_ext_target& t,
        const std::shared_ptr<kis_packet>& in_pack) {
    const auto& r = *t.gs;
    auto m = adsb_ext::ns_mac(adsb_ext::ns_hfdl_gs, (uint32_t) r.gs_id, 0);
    mac_addr mac(m.data(), 6);

    if (capped(mac))
        return;

    uint64_t us = (uint64_t) in_pack->ts.tv_sec * 1000000 + (uint64_t) in_pack->ts.tv_usec;
    time_t now = in_pack->ts.tv_sec;

    in_pack->common_info.common_info_ok = true;
    in_pack->common_info.type = packet_basic_data;
    in_pack->common_info.phyid = phy->fetch_phy_id();
    in_pack->common_info.datasize = 0;
    in_pack->common_info.freq_khz = r.freq_khz;
    in_pack->common_info.source = mac;
    in_pack->common_info.transmitter = mac;

    kis_lock_guard<kis_mutex> lk(devicetracker->get_devicelist_mutex(), "adsb_ext hfdl_gs");

    auto basedev = devicetracker->update_common_device(mac, phy, in_pack,
            UCD_UPDATE_FREQUENCIES | UCD_UPDATE_PACKETS | UCD_UPDATE_SEENBY, "ADSB");
    if (basedev == nullptr)
        return;
    basedev->set_manuf(manuf);

    auto g = basedev->get_sub_as<adsb_tracked_hfdl_gs>(hfdl_gs_id);
    bool fresh = g == nullptr;
    if (fresh) {
        g = entrytracker->get_shared_instance_as<adsb_tracked_hfdl_gs>(hfdl_gs_id);
        g->set_utc_sync(2);
        g->set_systable_version(-1);
        basedev->insert(g);
    }

    if (r.heard_via == "squitter")
        g->inc_squitters();
    else
        g->inc_uplinks();
    g->set_gs_id((uint8_t) r.gs_id);
    if (!r.gs_name.empty())
        g->set_gs_name(r.gs_name);
    g->get_freq_last_time()->replace((double) r.freq_khz, (double) now);
    if (r.has_levels)
        g->get_freq_snr_db()->replace((double) r.freq_khz, r.snr_db);
    if (us >= g->last_us) {
        g->last_us = us;
        g->set_last_time(now);
        g->set_heard_via(r.heard_via);
        g->set_freq_khz(r.freq_khz);
        g->set_bit_rate((uint32_t) r.bit_rate);
        g->set_slot(r.slot);
        if (r.has_levels)
            g->set_snr_db(r.snr_db);
    }
    if (r.heard_via == "squitter" && us >= g->squitter_us) {
        g->squitter_us = us;
        if (r.utc_sync)
            g->set_utc_sync(*r.utc_sync ? 1 : 0);
        if (r.systable_version)
            g->set_systable_version(*r.systable_version);
        if (r.has_active_freqs) {
            auto v = g->get_active_freqs_khz();
            v->clear();
            for (auto f : r.active_freqs_khz)
                v->push_back((double) f);
        }
    }

    basedev->set_tracker_type_string(devicetracker->get_cached_devicetype("HFDL ground station"));
    auto name = g->get_gs_name();
    basedev->set_devicename(fmt::format("HFDL GS {}{}", r.gs_id, name.empty() ? "" : " " + name));

    if (r.location) {
        g->set_located(true);
#ifdef UCD_UPDATE_REPORTED_LOCATION
        in_pack->reported_gps.set_reported(r.location->first, r.location->second, 0, 0, 0, 0,
                in_pack->ts);
        devicetracker->update_common_device(mac, phy, in_pack, UCD_UPDATE_REPORTED_LOCATION,
                "HFDL ground station");
#else
        in_pack->gps_info.gps_info_ok = true;
        in_pack->gps_info.lat = r.location->first;
        in_pack->gps_info.lon = r.location->second;
        in_pack->gps_info.alt = 0;
        in_pack->gps_info.speed = 0;
        in_pack->gps_info.heading = 0;
        in_pack->gps_info.fix = 2;
        in_pack->gps_info.tv = in_pack->ts;
        devicetracker->update_common_device(mac, phy, in_pack, UCD_UPDATE_LOCATION,
                "HFDL ground station");
#endif
    }

    if (fresh)
        _MSG_INFO("Detected new HFDL ground station {}{}", r.gs_id,
                r.gs_name.empty() ? "" : " " + r.gs_name);
}
