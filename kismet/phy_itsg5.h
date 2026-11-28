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

#ifndef __PHY_ITSG5_H__
#define __PHY_ITSG5_H__

#include "config.h"

#include <cstring>
#include <map>
#include <string>
#include <utility>

#include "alertracker.h"
#include "devicetracker.h"
#include "devicetracker_component.h"
#include "globalregistry.h"
#include "packet.h"
#include "packetchain.h"
#include "phyhandler.h"
#include "trackedcomponent.h"

#include "its_decode.h"

/* ITS-G5: V2X, as cars, trucks and roadside units in Europe send it over IEEE 802.11p at
 * 5.9 GHz -- CAMs (where a station is and how it moves), DENMs (warnings: an accident, a
 * stationary vehicle, roadworks), SPATEM and MAPEM (traffic lights and the junctions they are
 * at) and the rest.
 *
 * The frames come in as 802.11 radiotap (from an ESP32-C5 board in its "its" mode, or a pcap),
 * and the dot11 phy takes them as it takes any 802.11 data frame outside a BSS: it makes a
 * bare "Wi-Fi Client" of each station, with packet counts and nothing more. This phy decodes
 * the GeoNetworking in them (its_decode.c) and makes a device of its own for each transmitter,
 * by its 802.11 address 2, with the frames' signal and frequency and the receiver's own GPS
 * position as its location, the same as every other device has; what the station says about
 * itself -- its station ID and type, the position, speed and heading it reports, its size, the
 * messages it sends, who signed them -- is in the device's "itsg5.device" record. The reported
 * position is not made the device's location, as the ADS-B phy does with an aircraft's: the
 * packet's position, which kismetdb logs, stays the receiver's, which is what tools that map
 * where a transmitter was heard from expect it to be.
 *
 * Its dissector runs after dot11's (a higher priority in the same stage) and leaves dot11's
 * work as it is, the packet's phy included, unless itsg5_hide_dot11=true: then it takes the
 * frame from dot11, which makes no "Wi-Fi Client" of it, and the packet is logged as this
 * phy's. dot11_ap_only_survey=true does the same, since dot11 then keeps no stations and filters
 * their frames out. Either way the packet is tagged ITSG5, and kismetdb has the decoded fields of
 * each one as an ITSG5 data record, unless itsg5_log_data=false.
 *
 * IEEE 802.11bd (NGV, ITS-G5 Release 2) is seen two ways. A station is "NGV capable"
 * (itsg5.device.ngv_capable) once it sends Duration/ID 2 in a group-addressed 802.11p-format
 * frame, which an NGV station does and an 802.11p station does not (IEEE 802.11-2024 31.2.1; an
 * 802.11p station sends 0, 9.2.5 with 10.23.2.9). EPD framing is no sign of it: ETSI EN 303 797
 * keeps EPD for NGV-format PPDUs, but IEEE 802.11-2024 (4.3.32, Annex E.2.3 and E.2.4) asks for it
 * on every MSDU in the 5.9 GHz band, and the 802.11p receiver an EPD frame came from heard it in
 * an 802.11p-format PPDU; such frames are counted (itsg5.device.ngv_epd_packets). And an
 * 802.11p receiver (an ESP32-C5 with ngv=on) that hears an NGV PPDU passes on a frame with a bad
 * FCS whose first octets give the PPDU away (its_ngv_signature()): such frames are counted for
 * each source and frequency, at /phy/ITSG5/ngv_activity.json, with the NGV-SIG of the last NGV
 * PPDU, an NGVACTIVITY alert on the first, and an ITSG5NGV data record in kismetdb for each. A
 * frame with a bad FCS makes no device: its sender is in the part such a receiver cannot decode.
 * itsg5_ngv_detect=false leaves bad-FCS frames to dot11, as before; itsg5_ngv_alert=false keeps
 * the alert off.
 *
 * Receive only, like all of Kismet: nothing here sends at 5.9 GHz. */

/* What a station is and says, from the frames its 802.11 address sent */
class itsg5_tracked_device : public tracker_component {
public:
    itsg5_tracked_device() :
        tracker_component() {
        register_fields();
        reserve_fields(NULL);
    }

    itsg5_tracked_device(int in_id) :
        tracker_component(in_id) {
        register_fields();
        reserve_fields(NULL);
    }

    itsg5_tracked_device(int in_id, std::shared_ptr<tracker_element_map> e) :
        tracker_component(in_id) {
        register_fields();
        reserve_fields(e);
    }

    virtual uint32_t get_signature() const override {
        return adler32_checksum("itsg5_tracked_device");
    }

    virtual std::shared_ptr<tracker_element> clone_type() noexcept override {
        using this_t = typename std::remove_pointer<decltype(this)>::type;
        auto r = std::make_shared<this_t>();
        r->set_id(this->get_id());
        return r;
    }

    __Proxy(station_id, uint32_t, uint32_t, uint32_t, station_id);
    __Proxy(has_station_id, uint8_t, bool, bool, has_station_id);
    __Proxy(station_type, uint8_t, uint8_t, uint8_t, station_type);
    __Proxy(station_type_name, std::string, std::string, std::string, station_type_name);
    __Proxy(gn_address, std::string, std::string, std::string, gn_address);
    __Proxy(mobile, uint8_t, bool, bool, mobile);

    __Proxy(secured, uint8_t, bool, bool, secured);
    __Proxy(secured_packets, uint64_t, uint64_t, uint64_t, secured_packets);
    __ProxyIncDec(secured_packets, uint64_t, uint64_t, secured_packets);
    __Proxy(its_aid, uint32_t, uint32_t, uint32_t, its_aid);
    __Proxy(signer, std::string, std::string, std::string, signer);
    __Proxy(signer_id, std::string, std::string, std::string, signer_id);

    __ProxyIncDec(cam_packets, uint64_t, uint64_t, cam_packets);
    __ProxyIncDec(denm_packets, uint64_t, uint64_t, denm_packets);
    __ProxyIncDec(spatem_packets, uint64_t, uint64_t, spatem_packets);
    __ProxyIncDec(mapem_packets, uint64_t, uint64_t, mapem_packets);
    __ProxyIncDec(ivim_packets, uint64_t, uint64_t, ivim_packets);
    __ProxyIncDec(cpm_packets, uint64_t, uint64_t, cpm_packets);
    __ProxyIncDec(vam_packets, uint64_t, uint64_t, vam_packets);
    __ProxyIncDec(other_packets, uint64_t, uint64_t, other_packets);
    __Proxy(last_message, std::string, std::string, std::string, last_message);
    __Proxy(last_message_time, uint64_t, time_t, time_t, last_message_time);
    __Proxy(last_header_type, std::string, std::string, std::string, last_header_type);

    __Proxy(forwarded, uint8_t, bool, bool, forwarded);
    __ProxyIncDec(forwarded_packets, uint64_t, uint64_t, forwarded_packets);

    __Proxy(reported_time, uint64_t, time_t, time_t, reported_time);
    __Proxy(reported_lat, double, double, double, reported_lat);
    __Proxy(reported_lon, double, double, double, reported_lon);
    __Proxy(reported_alt, double, double, double, reported_alt);
    __Proxy(reported_speed, double, double, double, reported_speed);
    __Proxy(reported_heading, double, double, double, reported_heading);
    __Proxy(reported_heading_time, uint64_t, time_t, time_t, reported_heading_time);
    __Proxy(reported_heading_known, uint8_t, bool, bool, reported_heading_known);
    __Proxy(vehicle_length, double, double, double, vehicle_length);
    __Proxy(vehicle_width, double, double, double, vehicle_width);
    __Proxy(vehicle_role, std::string, std::string, std::string, vehicle_role);

    __Proxy(denm_time, uint64_t, time_t, time_t, denm_time);
    __Proxy(denm_cause, uint8_t, uint8_t, uint8_t, denm_cause);
    __Proxy(denm_sub_cause, uint8_t, uint8_t, uint8_t, denm_sub_cause);
    __Proxy(denm_cause_name, std::string, std::string, std::string, denm_cause_name);

    __Proxy(ngv_capable, uint8_t, bool, bool, ngv_capable);
    __Proxy(ngv_dur2_packets, uint64_t, uint64_t, uint64_t, ngv_dur2_packets);
    __ProxyIncDec(ngv_dur2_packets, uint64_t, uint64_t, ngv_dur2_packets);
    __Proxy(ngv_dur0_packets, uint64_t, uint64_t, uint64_t, ngv_dur0_packets);
    __ProxyIncDec(ngv_dur0_packets, uint64_t, uint64_t, ngv_dur0_packets);
    __Proxy(ngv_dur_other_packets, uint64_t, uint64_t, uint64_t, ngv_dur_other_packets);
    __ProxyIncDec(ngv_dur_other_packets, uint64_t, uint64_t, ngv_dur_other_packets);
    __Proxy(ngv_epd_packets, uint64_t, uint64_t, uint64_t, ngv_epd_packets);
    __ProxyIncDec(ngv_epd_packets, uint64_t, uint64_t, ngv_epd_packets);
    __Proxy(ngv_last_duration, uint16_t, uint16_t, uint16_t, ngv_last_duration);
    __Proxy(ngv_first_time, uint64_t, time_t, time_t, ngv_first_time);
    __Proxy(ngv_last_time, uint64_t, time_t, time_t, ngv_last_time);

    // The times, in microseconds, of the packets the station's last message, position, altitude,
    // speed, heading, signer, DENM and Duration/ID were taken from, which update_station compares
    // a packet's with. In memory only: a device loaded from storage starts again at 0.
    uint64_t message_us = 0, position_us = 0, altitude_us = 0, speed_us = 0, heading_us = 0,
             signer_us = 0, denm_us = 0, duration_us = 0;

protected:
    virtual void register_fields() override {
        tracker_component::register_fields();

        register_field("itsg5.device.station_id",
                "ITS station ID, from the ITS PDU header (see has_station_id)", &station_id);
        register_field("itsg5.device.has_station_id", "a station ID was seen", &has_station_id);
        register_field("itsg5.device.station_type",
                "ITS station type (ETSI TS 102 894-2), from its CAMs or GeoNetworking address",
                &station_type);
        register_field("itsg5.device.station_type_name", "ITS station type name",
                &station_type_name);
        register_field("itsg5.device.gn_address",
                "GeoNetworking address (M, station type, MID), hex", &gn_address);
        register_field("itsg5.device.mobile", "GeoNetworking mobility flag: the station moves",
                &mobile);

        register_field("itsg5.device.secured", "the last packet was signed (IEEE 1609.2)",
                &secured);
        register_field("itsg5.device.secured_packets", "signed packets", &secured_packets);
        register_field("itsg5.device.its_aid", "ITS-AID (PSID) of the last signed packet",
                &its_aid);
        register_field("itsg5.device.signer",
                "who signed the last signed packet: digest, certificate or self", &signer);
        register_field("itsg5.device.signer_id",
                "HashedId8 of the signing certificate, hex", &signer_id);

        register_field("itsg5.device.cam_packets", "CAMs", &cam_packets);
        register_field("itsg5.device.denm_packets", "DENMs", &denm_packets);
        register_field("itsg5.device.spatem_packets", "SPATEMs", &spatem_packets);
        register_field("itsg5.device.mapem_packets", "MAPEMs", &mapem_packets);
        register_field("itsg5.device.ivim_packets", "IVIMs", &ivim_packets);
        register_field("itsg5.device.cpm_packets", "CPMs", &cpm_packets);
        register_field("itsg5.device.vam_packets", "VAMs", &vam_packets);
        register_field("itsg5.device.other_packets",
                "packets with another message, or none (beacons)", &other_packets);
        register_field("itsg5.device.last_message", "kind of the last message (CAM, DENM...)",
                &last_message);
        register_field("itsg5.device.last_message_time", "time of the last packet",
                &last_message_time);
        register_field("itsg5.device.last_header_type",
                "GeoNetworking header type of the last packet (SHB, GBC...)", &last_header_type);

        register_field("itsg5.device.forwarded",
                "the last packet was forwarded for another station (RHL < MHL)", &forwarded);
        register_field("itsg5.device.forwarded_packets",
                "packets forwarded for other stations", &forwarded_packets);

        register_field("itsg5.device.reported_time",
                "time of the last position the station reported (0: none yet)", &reported_time);
        register_field("itsg5.device.reported_lat", "latitude the station reports",
                &reported_lat);
        register_field("itsg5.device.reported_lon", "longitude the station reports",
                &reported_lon);
        register_field("itsg5.device.reported_alt", "altitude the station reports, m",
                &reported_alt);
        register_field("itsg5.device.reported_speed", "speed the station reports, m/s",
                &reported_speed);
        register_field("itsg5.device.reported_heading",
                "heading the station reports, degrees from north (see reported_heading_known)",
                &reported_heading);
        register_field("itsg5.device.reported_heading_time",
                "time of the last heading the station reported (0: none yet; before "
                "reported_time: its last position came with none)", &reported_heading_time);
        register_field("itsg5.device.reported_heading_known",
                "reported_heading is the station's heading now: it came with its last position, "
                "or after it (0: that position came with none, or none was ever given)",
                &reported_heading_known);
        register_field("itsg5.device.vehicle_length", "vehicle length, m (0: unknown)",
                &vehicle_length);
        register_field("itsg5.device.vehicle_width", "vehicle width, m (0: unknown)",
                &vehicle_width);
        register_field("itsg5.device.vehicle_role", "vehicle role (default, rescue...)",
                &vehicle_role);

        register_field("itsg5.device.denm_time", "time of the last DENM's cause (0: none)",
                &denm_time);
        register_field("itsg5.device.denm_cause", "cause code of the last DENM", &denm_cause);
        register_field("itsg5.device.denm_sub_cause", "sub cause code of the last DENM",
                &denm_sub_cause);
        register_field("itsg5.device.denm_cause_name", "cause of the last DENM",
                &denm_cause_name);

        register_field("itsg5.device.ngv_capable",
                "an IEEE 802.11bd (NGV, ITS-G5 Release 2) station: Duration/ID 2 in its "
                "group-addressed 802.11p-format frames; once set, it stays",
                &ngv_capable);
        register_field("itsg5.device.ngv_dur2_packets",
                "group-addressed packets with Duration/ID 2 (an NGV station's)",
                &ngv_dur2_packets);
        register_field("itsg5.device.ngv_dur0_packets",
                "group-addressed packets with Duration/ID 0 (an 802.11p station's)",
                &ngv_dur0_packets);
        register_field("itsg5.device.ngv_dur_other_packets",
                "group-addressed packets with another Duration/ID", &ngv_dur_other_packets);
        register_field("itsg5.device.ngv_epd_packets",
                "packets in EPD framing (the EtherType right after the 802.11 header); no sign of "
                "an NGV station, since IEEE 802.11-2024 asks for EPD on every 5.9 GHz MSDU", &ngv_epd_packets);
        register_field("itsg5.device.ngv_last_duration",
                "Duration/ID of the last group-addressed packet", &ngv_last_duration);
        register_field("itsg5.device.ngv_first_time",
                "time of the first sign that it is an NGV station (0: none)", &ngv_first_time);
        register_field("itsg5.device.ngv_last_time",
                "time of the last sign that it is an NGV station (0: none)", &ngv_last_time);
    }

    std::shared_ptr<tracker_element_uint32> station_id;
    std::shared_ptr<tracker_element_uint8> has_station_id;
    std::shared_ptr<tracker_element_uint8> station_type;
    std::shared_ptr<tracker_element_string> station_type_name;
    std::shared_ptr<tracker_element_string> gn_address;
    std::shared_ptr<tracker_element_uint8> mobile;

    std::shared_ptr<tracker_element_uint8> secured;
    std::shared_ptr<tracker_element_uint64> secured_packets;
    std::shared_ptr<tracker_element_uint32> its_aid;
    std::shared_ptr<tracker_element_string> signer;
    std::shared_ptr<tracker_element_string> signer_id;

    std::shared_ptr<tracker_element_uint64> cam_packets;
    std::shared_ptr<tracker_element_uint64> denm_packets;
    std::shared_ptr<tracker_element_uint64> spatem_packets;
    std::shared_ptr<tracker_element_uint64> mapem_packets;
    std::shared_ptr<tracker_element_uint64> ivim_packets;
    std::shared_ptr<tracker_element_uint64> cpm_packets;
    std::shared_ptr<tracker_element_uint64> vam_packets;
    std::shared_ptr<tracker_element_uint64> other_packets;
    std::shared_ptr<tracker_element_string> last_message;
    std::shared_ptr<tracker_element_uint64> last_message_time;
    std::shared_ptr<tracker_element_string> last_header_type;

    std::shared_ptr<tracker_element_uint8> forwarded;
    std::shared_ptr<tracker_element_uint64> forwarded_packets;

    std::shared_ptr<tracker_element_uint64> reported_time;
    std::shared_ptr<tracker_element_double> reported_lat;
    std::shared_ptr<tracker_element_double> reported_lon;
    std::shared_ptr<tracker_element_double> reported_alt;
    std::shared_ptr<tracker_element_double> reported_speed;
    std::shared_ptr<tracker_element_double> reported_heading;
    std::shared_ptr<tracker_element_uint64> reported_heading_time;
    std::shared_ptr<tracker_element_uint8> reported_heading_known;
    std::shared_ptr<tracker_element_double> vehicle_length;
    std::shared_ptr<tracker_element_double> vehicle_width;
    std::shared_ptr<tracker_element_string> vehicle_role;

    std::shared_ptr<tracker_element_uint64> denm_time;
    std::shared_ptr<tracker_element_uint8> denm_cause;
    std::shared_ptr<tracker_element_uint8> denm_sub_cause;
    std::shared_ptr<tracker_element_string> denm_cause_name;

    std::shared_ptr<tracker_element_uint8> ngv_capable;
    std::shared_ptr<tracker_element_uint64> ngv_dur2_packets;
    std::shared_ptr<tracker_element_uint64> ngv_dur0_packets;
    std::shared_ptr<tracker_element_uint64> ngv_dur_other_packets;
    std::shared_ptr<tracker_element_uint64> ngv_epd_packets;
    std::shared_ptr<tracker_element_uint16> ngv_last_duration;
    std::shared_ptr<tracker_element_uint64> ngv_first_time;
    std::shared_ptr<tracker_element_uint64> ngv_last_time;
};

/* What a source heard of 802.11bd (NGV) PPDUs on a frequency: the frames it passed on with a bad
 * FCS, how the dissector classed them, and the NGV-SIG of the last one that was an NGV PPDU. One
 * for each source and ITS-G5 frequency, at /phy/ITSG5/ngv_activity.json; see kis_itsg5_phy. */
class itsg5_ngv_activity : public tracker_component {
public:
    itsg5_ngv_activity() :
        tracker_component() {
        register_fields();
        reserve_fields(NULL);
    }

    itsg5_ngv_activity(int in_id) :
        tracker_component(in_id) {
        register_fields();
        reserve_fields(NULL);
    }

    itsg5_ngv_activity(int in_id, std::shared_ptr<tracker_element_map> e) :
        tracker_component(in_id) {
        register_fields();
        reserve_fields(e);
    }

    virtual uint32_t get_signature() const override {
        return adler32_checksum("itsg5_ngv_activity");
    }

    virtual std::shared_ptr<tracker_element> clone_type() noexcept override {
        using this_t = typename std::remove_pointer<decltype(this)>::type;
        auto r = std::make_shared<this_t>();
        r->set_id(this->get_id());
        return r;
    }

    __Proxy(datasource, uuid, uuid, uuid, datasource);
    __Proxy(datasource_name, std::string, std::string, std::string, datasource_name);
    __Proxy(frequency, uint64_t, uint64_t, uint64_t, frequency);
    __Proxy(channel, std::string, std::string, std::string, channel);

    __ProxyIncDec(fcs_failed, uint64_t, uint64_t, fcs_failed);
    __ProxyIncDec(short_frames, uint64_t, uint64_t, short_frames);
    __ProxyIncDec(other_rate, uint64_t, uint64_t, other_rate);
    __ProxyIncDec(bad_length, uint64_t, uint64_t, bad_length);
    __ProxyIncDec(candidates, uint64_t, uint64_t, candidates);
    __Proxy(matches, uint64_t, uint64_t, uint64_t, matches);
    __ProxyIncDec(matches, uint64_t, uint64_t, matches);
    __ProxyIncDec(strict_matches, uint64_t, uint64_t, strict_matches);
    __ProxyIncDec(alt_length_matches, uint64_t, uint64_t, alt_length_matches);
    __ProxyIncDec(ndp_matches, uint64_t, uint64_t, ndp_matches);
    __ProxyIncDec(cut_matches, uint64_t, uint64_t, cut_matches);

    __Proxy(first_time, uint64_t, time_t, time_t, first_time);
    __Proxy(last_time, uint64_t, time_t, time_t, last_time);
    __Proxy(last_fcs_failed_time, uint64_t, time_t, time_t, last_fcs_failed_time);
    __Proxy(last_signal, int32_t, int32_t, int32_t, last_signal);

    __Proxy(last_bw, uint8_t, uint8_t, uint8_t, last_bw);
    __Proxy(last_mcs, uint8_t, uint8_t, uint8_t, last_mcs);
    __Proxy(last_nss, uint8_t, uint8_t, uint8_t, last_nss);
    __Proxy(last_midamble, uint8_t, uint8_t, uint8_t, last_midamble);
    __Proxy(last_ldpc_extra, uint8_t, uint8_t, uint8_t, last_ldpc_extra);
    __Proxy(last_ltf_rep, uint8_t, uint8_t, uint8_t, last_ltf_rep);
    __Proxy(last_n_ltf, uint8_t, uint8_t, uint8_t, last_n_ltf);
    __Proxy(last_ndp, uint8_t, bool, bool, last_ndp);
    __Proxy(last_octet6_ok, uint8_t, bool, bool, last_octet6_ok);
    __Proxy(last_ltf, std::string, std::string, std::string, last_ltf);
    __Proxy(last_l_length, uint16_t, uint16_t, uint16_t, last_l_length);
    __Proxy(last_n_sym, uint16_t, uint16_t, uint16_t, last_n_sym);
    __Proxy(last_n_ma, uint16_t, uint16_t, uint16_t, last_n_ma);
    __Proxy(last_txtime, uint32_t, uint32_t, uint32_t, last_txtime);
    __Proxy(last_sig, std::string, std::string, std::string, last_sig);

    // The time of the packet the last_ fields were taken from, in microseconds, which an older one
    // does not replace (packet threads can finish out of order). In memory only.
    uint64_t last_us = 0;

    // The NGVACTIVITY alert: raised (Kismet sent it), and being raised by a packet thread now. A
    // match tries it while it is neither, so an alert Kismet's rate limit held back is tried
    // again at the next match. In memory only, guarded by ngv_mutex.
    bool alerted = false, alert_trying = false;

protected:
    virtual void register_fields() override {
        tracker_component::register_fields();

        register_field("itsg5.ngv.datasource", "UUID of the source", &datasource);
        register_field("itsg5.ngv.datasource_name", "name of the source", &datasource_name);
        register_field("itsg5.ngv.frequency", "frequency, kHz", &frequency);
        register_field("itsg5.ngv.channel", "ITS-G5 channel", &channel);

        register_field("itsg5.ngv.fcs_failed",
                "frames the source passed on with a bad FCS: short + other_rate + bad_length + "
                "candidates", &fcs_failed);
        register_field("itsg5.ngv.short", "of them, fewer than 7 octets (metadata only, or cut)",
                &short_frames);
        register_field("itsg5.ngv.other_rate", "of them, at a known rate other than 3 Mb/s",
                &other_rate);
        register_field("itsg5.ngv.bad_length",
                "of them, of a length no L-SIG LENGTH of an NGV PPDU can be (with the FCS or "
                "without; the original length of a frame the source cut short)", &bad_length);
        register_field("itsg5.ngv.candidates",
                "of them, the rest: frames the NGV signature was tried on", &candidates);
        register_field("itsg5.ngv.matches", "candidates that are NGV PPDUs", &matches);
        register_field("itsg5.ngv.strict_matches",
                "matches whose RNGV-SIG repeats all of the NGV-SIG (its last octet too)",
                &strict_matches);
        register_field("itsg5.ngv.alt_length_matches",
                "matches with a LENGTH that takes the source to have left the FCS out when it said "
                "it kept it, or the other way", &alt_length_matches);
        register_field("itsg5.ngv.ndp_matches", "matches that are NGV ranging NDPs", &ndp_matches);
        register_field("itsg5.ngv.cut_matches",
                "matches in frames the source cut short (fewer octets than the frame's original "
                "length, which gave the LENGTH)", &cut_matches);

        register_field("itsg5.ngv.first_time", "time of the first match (0: none)", &first_time);
        register_field("itsg5.ngv.last_time", "time of the last match (0: none)", &last_time);
        register_field("itsg5.ngv.last_fcs_failed_time", "time of the last frame with a bad FCS",
                &last_fcs_failed_time);
        register_field("itsg5.ngv.last_signal", "signal of the last match, dBm", &last_signal);

        register_field("itsg5.ngv.last_bw", "the last match's bandwidth, MHz (NGV-SIG B2)",
                &last_bw);
        register_field("itsg5.ngv.last_mcs", "the last match's NGV-MCS (B3-B6)", &last_mcs);
        register_field("itsg5.ngv.last_nss", "the last match's spatial streams (B7)", &last_nss);
        register_field("itsg5.ngv.last_midamble",
                "the last match's midamble periodicity, data symbols (B8-B9)", &last_midamble);
        register_field("itsg5.ngv.last_ldpc_extra", "the last match's LDPC extra symbol (B11)",
                &last_ldpc_extra);
        register_field("itsg5.ngv.last_ltf_rep", "the last match's NGV-LTF repetition (B12)",
                &last_ltf_rep);
        register_field("itsg5.ngv.last_n_ltf", "the last match's NGV-LTF symbols", &last_n_ltf);
        register_field("itsg5.ngv.last_ndp", "the last match was an NGV ranging NDP", &last_ndp);
        register_field("itsg5.ngv.last_octet6_ok",
                "the last match's RNGV-SIG repeated all of its NGV-SIG", &last_octet6_ok);
        register_field("itsg5.ngv.last_ltf", "the last match's NGV-LTF format: 2x, 1x or 2x-rep",
                &last_ltf);
        register_field("itsg5.ngv.last_l_length", "the last match's L-SIG LENGTH, octets",
                &last_l_length);
        register_field("itsg5.ngv.last_n_sym", "the last match's data symbols", &last_n_sym);
        register_field("itsg5.ngv.last_n_ma", "the last match's midambles", &last_n_ma);
        register_field("itsg5.ngv.last_txtime", "the last match's PPDU length, us", &last_txtime);
        register_field("itsg5.ngv.last_sig", "the last match's NGV-SIG, 24 bits, hex (B0 lowest)",
                &last_sig);
    }

    std::shared_ptr<tracker_element_uuid> datasource;
    std::shared_ptr<tracker_element_string> datasource_name;
    std::shared_ptr<tracker_element_uint64> frequency;
    std::shared_ptr<tracker_element_string> channel;

    std::shared_ptr<tracker_element_uint64> fcs_failed;
    std::shared_ptr<tracker_element_uint64> short_frames;
    std::shared_ptr<tracker_element_uint64> other_rate;
    std::shared_ptr<tracker_element_uint64> bad_length;
    std::shared_ptr<tracker_element_uint64> candidates;
    std::shared_ptr<tracker_element_uint64> matches;
    std::shared_ptr<tracker_element_uint64> strict_matches;
    std::shared_ptr<tracker_element_uint64> alt_length_matches;
    std::shared_ptr<tracker_element_uint64> ndp_matches;
    std::shared_ptr<tracker_element_uint64> cut_matches;

    std::shared_ptr<tracker_element_uint64> first_time;
    std::shared_ptr<tracker_element_uint64> last_time;
    std::shared_ptr<tracker_element_uint64> last_fcs_failed_time;
    std::shared_ptr<tracker_element_int32> last_signal;

    std::shared_ptr<tracker_element_uint8> last_bw;
    std::shared_ptr<tracker_element_uint8> last_mcs;
    std::shared_ptr<tracker_element_uint8> last_nss;
    std::shared_ptr<tracker_element_uint8> last_midamble;
    std::shared_ptr<tracker_element_uint8> last_ldpc_extra;
    std::shared_ptr<tracker_element_uint8> last_ltf_rep;
    std::shared_ptr<tracker_element_uint8> last_n_ltf;
    std::shared_ptr<tracker_element_uint8> last_ndp;
    std::shared_ptr<tracker_element_uint8> last_octet6_ok;
    std::shared_ptr<tracker_element_string> last_ltf;
    std::shared_ptr<tracker_element_uint16> last_l_length;
    std::shared_ptr<tracker_element_uint16> last_n_sym;
    std::shared_ptr<tracker_element_uint16> last_n_ma;
    std::shared_ptr<tracker_element_uint32> last_txtime;
    std::shared_ptr<tracker_element_string> last_sig;
};

/* One decoded frame, as the dissector leaves it for the classifier. Only the fields are kept:
 * the decoder's pointers into the frame are cleared. */
class itsg5_packinfo : public packet_component {
public:
    itsg5_packinfo() {
        reset();
    }

    void reset() {
        memset(&frame, 0, sizeof(frame));
        memset(&cam, 0, sizeof(cam));
        memset(&denm, 0, sizeof(denm));
        cam_ok = false;
        denm_ok = false;
    }

    struct its_frame frame;
    bool cam_ok;
    struct its_cam cam;
    bool denm_ok;
    struct its_denm denm;
};

class kis_itsg5_phy : public kis_phy_handler {
public:
    kis_itsg5_phy() :
        kis_phy_handler() { }

    kis_itsg5_phy(int in_phyid);

    virtual ~kis_itsg5_phy();

    virtual kis_phy_handler *create_phy_handler(int in_phyid) override {
        return new kis_itsg5_phy(in_phyid);
    }

    static int dissector(CHAINCALL_PARMS);
    static int classifier(CHAINCALL_PARMS);

    virtual void load_phy_storage(shared_tracker_element in_storage,
            shared_tracker_element in_device) override;

    virtual bool device_is_a(const std::shared_ptr<kis_tracked_device_base>& dev) override;

protected:
    std::shared_ptr<kis_tracked_device_base> update_device(const mac_addr& mac,
            const std::shared_ptr<kis_packet>& in_pack, unsigned int flags,
            const std::string& type_string);

    void update_station(const std::shared_ptr<kis_tracked_device_base>& dev,
            const std::shared_ptr<itsg5_tracked_device>& its, const itsg5_packinfo& info,
            const std::shared_ptr<kis_packet>& in_pack);

    std::string metablob_json(const itsg5_packinfo& info);

    // A frame with a bad FCS: an 802.11bd (NGV) PPDU, as an 802.11p receiver hears it?
    int ngv_dissect(const std::shared_ptr<kis_packet>& in_pack);

    std::shared_ptr<packet_chain> packetchain;
    std::shared_ptr<entry_tracker> entrytracker;
    std::shared_ptr<device_tracker> devicetracker;
    std::shared_ptr<alert_tracker> alertracker;

    int itsg5_device_id;

    int pack_comp_linkframe, pack_comp_decap, pack_comp_80211, pack_comp_itsg5;
    int pack_comp_metablob, pack_comp_device, pack_comp_datasrc;

    // itsg5_hide_dot11 (or dot11_ap_only_survey): the frames this phy decodes are taken from
    // dot11
    bool hide_dot11;

    // itsg5_log_data: an ITSG5 data record in kismetdb for each packet
    bool log_data;

    // itsg5_ngv_detect: frames with a bad FCS are looked at for NGV PPDUs; itsg5_ngv_alert: an
    // NGVACTIVITY alert on each source's first NGV PPDU on a frequency
    bool ngv_detect, ngv_alert;
    int ngv_alert_ref;

    // The NGV activity records, by source and frequency (MHz), and the list the REST endpoint
    // serves. ngv_mutex guards both, and every record's fields; it is never held with the device
    // list's mutex, or any other.
    kis_mutex ngv_mutex;
    int ngv_activity_id;
    std::shared_ptr<tracker_element_vector> ngv_vec;
    std::map<std::pair<uuid, uint32_t>, std::shared_ptr<itsg5_ngv_activity>> ngv_map;
};

#endif
