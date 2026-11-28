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

#include <cmath>
#include <memory>
#include <string>

#include "alertracker.h"
#include "configfile.h"
#include "devicetracker.h"
#include "fmt.h"
#include "globalregistry.h"
#include "kis_datasource.h"
#include "kis_httpd_registry.h"
#include "kis_net_beast_httpd.h"
#include "macaddr.h"
#include "messagebus.h"
#include "nlohmann/json.hpp"
#include "packetchain.h"

#include "phy_itsg5.h"

/* The ITSG5 phy; phy_itsg5.h says what it does and why. */

kis_itsg5_phy::kis_itsg5_phy(int in_phyid) :
    kis_phy_handler(in_phyid) {

    set_phy_name("ITSG5");

    packetchain =
        Globalreg::fetch_mandatory_global_as<packet_chain>();
    entrytracker =
        Globalreg::fetch_mandatory_global_as<entry_tracker>();
    devicetracker =
        Globalreg::fetch_mandatory_global_as<device_tracker>();

    itsg5_device_id =
        entrytracker->register_field("itsg5.device",
                tracker_element_factory<itsg5_tracked_device>(),
                "ITS-G5 (V2X) station");

    pack_comp_linkframe = packetchain->register_packet_component("LINKFRAME");
    pack_comp_decap = packetchain->register_packet_component("DECAP");
    pack_comp_80211 = packetchain->register_packet_component("PHY80211");
    pack_comp_itsg5 = packetchain->register_packet_component("ITSG5");
    pack_comp_metablob = packetchain->register_packet_component("METABLOB");
    pack_comp_device = packetchain->register_packet_component("DEVICE");

    hide_dot11 =
        Globalreg::globalreg->kismet_config->fetch_opt_bool("itsg5_hide_dot11", false);
    if (hide_dot11) {
        _MSG_INFO("ITS-G5 (V2X) frames are taken from the IEEE802.11 phy (itsg5_hide_dot11): "
                "their stations are V2X devices only, and their packets are logged as ITSG5");
    } else if (Globalreg::globalreg->kismet_config->fetch_opt_bool("dot11_ap_only_survey",
                false)) {
        // dot11's survey mode keeps access points only, and filters every other frame out of
        // the packet chain, these too: dot11 would keep none of the stations, and this phy would
        // see none of their frames, so they are taken from dot11 as with itsg5_hide_dot11
        hide_dot11 = true;
        _MSG_INFO("ITS-G5 (V2X) frames are taken from the IEEE802.11 phy, as with "
                "itsg5_hide_dot11=true: with dot11_ap_only_survey=true dot11 keeps no stations, "
                "and would filter their frames out");
    }

    log_data = Globalreg::globalreg->kismet_config->fetch_opt_bool("itsg5_log_data", true);
    if (!log_data)
        _MSG_INFO("ITS-G5 (V2X) packets get no ITSG5 data record in kismetdb (itsg5_log_data)");

    // 802.11bd (NGV): the frames with a bad FCS that are NGV PPDUs, by source and frequency
    alertracker = Globalreg::fetch_mandatory_global_as<alert_tracker>();
    pack_comp_datasrc = packetchain->register_packet_component("KISDATASRC");

    ngv_activity_id =
        entrytracker->register_field("itsg5.ngv_activity",
                tracker_element_factory<itsg5_ngv_activity>(),
                "802.11bd (NGV) PPDUs a source heard on a frequency");
    ngv_vec =
        entrytracker->register_and_get_field_as<tracker_element_vector>("itsg5.ngv_activity_list",
                tracker_element_factory<tracker_element_vector>(),
                "802.11bd (NGV) PPDUs heard, by source and frequency");

    ngv_detect = Globalreg::globalreg->kismet_config->fetch_opt_bool("itsg5_ngv_detect", true);
    ngv_alert = ngv_detect &&
        Globalreg::globalreg->kismet_config->fetch_opt_bool("itsg5_ngv_alert", true);
    ngv_alert_ref = -1;
    if (!ngv_detect)
        _MSG_INFO("Frames with a bad FCS are not looked at for 802.11bd (NGV) PPDUs "
                "(itsg5_ngv_detect)");
    if (ngv_alert) {
        // Raised once for each source and frequency, so without a rate of its own in the config
        // (alert=NGVACTIVITY,...) it gets one that lets a burst through: the 1 a second that
        // Kismet would give it would drop the alert of the other half of a 20 MHz PPDU, or of a
        // second source, heard in the same second
        bool configured = false;

        for (const auto& a : Globalreg::globalreg->kismet_config->fetch_opt_vec("alert")) {
            auto name = a.substr(0, a.find(','));

            configured = configured || str_upper(name) == "NGVACTIVITY";
        }
        if (!configured)
            alertracker->define_alert("NGVACTIVITY", sat_minute, 15, sat_second, 15);
        ngv_alert_ref =
            alertracker->activate_configured_alert("NGVACTIVITY", "OTHER",
                    kis_alert_severity::info,
                    "An 802.11bd (NGV, ITS-G5 Release 2) PPDU was heard: a source that passes on "
                    "frames with a bad FCS (an ESP32-C5 with ngv=on) heard the 802.11p-style start "
                    "of one on this frequency, for the first time.  Its sender is not known: an "
                    "802.11p receiver cannot decode the rest of the PPDU.",
                    phyid);
    }

    // After dot11's dissector (-100), whose work this one reads and may undo, and with the
    // other phys' classifiers
    packetchain->register_handler(&dissector, this, CHAINPOS_LLCDISSECT, -90);
    packetchain->register_handler(&classifier, this, CHAINPOS_CLASSIFIER, -100);

    auto httpregistry = Globalreg::fetch_mandatory_global_as<kis_httpd_registry>();
    httpregistry->register_js_module("kismet_ui_itsg5", "js/kismet.ui.itsg5.js");

    // [] until a source passes on a frame with a bad FCS on an ITS-G5 frequency
    auto httpd = Globalreg::fetch_mandatory_global_as<kis_net_beast_httpd>();
    httpd->register_route("/phy/ITSG5/ngv_activity", {"GET", "POST"}, httpd->RO_ROLE, {},
            std::make_shared<kis_net_web_tracked_endpoint>(ngv_vec, ngv_mutex));
}

kis_itsg5_phy::~kis_itsg5_phy() {
    packetchain->remove_handler(&dissector, CHAINPOS_LLCDISSECT);
    packetchain->remove_handler(&classifier, CHAINPOS_CLASSIFIER);
}

bool kis_itsg5_phy::device_is_a(const std::shared_ptr<kis_tracked_device_base>& dev) {
    return dev->get_sub_as<itsg5_tracked_device>(itsg5_device_id) != nullptr;
}

/* What kind of device a station of a type is: a vehicle (any that drives, rides or is towed), a
 * roadside unit, or a station of another kind or of none known */
static std::string its_device_type(uint8_t station_type) {
    if ((station_type >= ITS_ST_CYCLIST && station_type <= ITS_ST_LIGHT_VRU_VEHICLE) ||
            station_type == ITS_ST_AGRICULTURAL)
        return "V2X Vehicle";
    if (station_type == ITS_ST_RSU)
        return "V2X RSU";
    return "V2X Station";
}

/* The channel of an ITS-G5 frequency: the IEEE 10 MHz channels 172 to 184 are 5860 to 5920 MHz,
 * 5000 + 5 * the channel, as for 5 GHz Wi-Fi; "" for any other frequency */
static std::string its_channel(double freq_khz) {
    long mhz = std::lround(freq_khz / 1000);

    if (mhz < 5850 || mhz > 5925 || (mhz - 5000) % 5 != 0)
        return "";
    return fmt::format("{}", (mhz - 5000) / 5);
}

/* A GeoNetworking position vector's heading, in 0.1 degrees, is 0 to 3599 (EN 302 636-4-1); 3600,
 * which is north again, is let through. Its 16 bits hold more, which is no heading. */
static bool gn_heading_valid(uint16_t heading) {
    return heading <= 3600;
}

int kis_itsg5_phy::dissector(CHAINCALL_PARMS) {
    auto phy = static_cast<kis_itsg5_phy *>(auxdata);

    if (in_pack->error || in_pack->filtered)
        return 0;

    // A frame with a bad FCS is nobody's, as dot11 has it too; but it may be an 802.11bd (NGV)
    // PPDU, as an 802.11p receiver hears it
    if (in_pack->crc_ok && !in_pack->checksum_valid)
        return phy->ngv_detect ? phy->ngv_dissect(in_pack) : 0;

    auto chunk = in_pack->fetch<kis_datachunk>(phy->pack_comp_decap, phy->pack_comp_linkframe);

    if (chunk == nullptr || chunk->dlt != KDLT_IEEE802_11)
        return 0;

    // A duplicate -- the same frame from another source -- brings the original's decoded
    // frame along; anything else is decoded here
    auto info = in_pack->fetch<itsg5_packinfo>(phy->pack_comp_itsg5);

    if (info == nullptr) {
        info = phy->packetchain->new_packet_component<itsg5_packinfo>();

        if (!its_decode(reinterpret_cast<const uint8_t *>(chunk->data()), chunk->length(),
                    &info->frame))
            return 0;

        if (info->frame.have & ITS_HAVE_BTP) {
            uint8_t type = its_message_type(&info->frame);

            if (type == ITS_MSG_CAM)
                info->cam_ok = its_decode_cam(info->frame.pdu, info->frame.pdu_len, &info->cam);
            else if (type == ITS_MSG_DENM)
                info->denm_ok =
                    its_decode_denm(info->frame.pdu, info->frame.pdu_len, &info->denm);
        }

        // What pointed into the frame is decoded now, and not needed after this
        info->frame.pdu = nullptr;
        info->frame.pdu_len = 0;
        info->frame.certificate = nullptr;
        info->frame.certificate_len = 0;

        in_pack->insert(phy->pack_comp_itsg5, info);

        if (phy->log_data) {
            auto blob = in_pack->fetch_or_add<packet_metablob>(phy->pack_comp_metablob);
            blob->set_data("ITSG5", phy->metablob_json(*info));
        }
    }

    in_pack->tag_map["ITSG5"] = true;

    if (phy->hide_dot11) {
        // The frame is this phy's alone: without its dot11 record the dot11 classifier makes
        // no device of it, and the packet counts, and is logged, as this phy's. Not filtered,
        // which would keep it out of the logs too.
        in_pack->erase(phy->pack_comp_80211);

        in_pack->common_info.common_info_ok = true;
        in_pack->common_info.phyid = phy->fetch_phy_id();
        in_pack->common_info.type = packet_basic_data;
        in_pack->common_info.basic_crypt_set = 0;
        in_pack->common_info.source = mac_addr(info->frame.transmitter, 6);
        in_pack->common_info.transmitter = in_pack->common_info.source;
        in_pack->common_info.dest = mac_addr(info->frame.receiver, 6);
        in_pack->common_info.network = mac_addr(0);
        if (in_pack->signal_info.data_ok) {
            in_pack->common_info.freq_khz = in_pack->signal_info.freq_khz;
            in_pack->common_info.channel = its_channel(in_pack->signal_info.freq_khz);
        }
    }

    return 1;
}

/* 802.11bd (NGV). An 802.11p receiver that hears an NGV PPDU takes its legacy preamble for a
 * 3 Mb/s frame's, and delivers the PPDU as such a frame, whose FCS fails; an ESP32-C5 with ngv=on
 * passes such frames on (their FCS octets kept, radiotap Flags "FCS at the end" and "bad FCS"),
 * and its_ngv_signature() tells an NGV PPDU by the first 7 octets. Each frame with a bad FCS
 * heard on an ITS-G5 frequency is counted for its source and frequency, in exactly one of short,
 * other_rate, bad_length and candidates; a candidate that is an NGV PPDU counts as a match and
 * becomes this phy's packet, with no device: its sender is in the part the receiver could not
 * decode. Anything else is left as dot11 has it, which makes no device of a bad frame either.
 * The L-SIG LENGTH is the frame's length, its FCS included, taken from the octets the frame
 * holds, unless the source cut the frame short (a reception that ended early: the record holds
 * fewer octets than its original length, the ESP32-C5's Flags then without "FCS at the end"),
 * when it is the original length: the 7 octets the signature needs are there all the same.
 *
 * The records are this phy's own, under ngv_mutex alone: the dissector runs on every packet
 * thread at once, and the signature is checked before the lock is taken. */

/* The radiotap link type, which every ITS-G5 source delivers */
static const int ngv_dlt_radiotap = 127;

/* The rate the L-SIG of an NGV PPDU gives, 3 Mb/s, in the radiotap Rate field's 500 kb/s */
static const unsigned int ngv_rate_500kbps = 6;

int kis_itsg5_phy::ngv_dissect(const std::shared_ptr<kis_packet>& in_pack) {
    if (!in_pack->signal_info.data_ok)
        return 0;

    auto channel = its_channel(in_pack->signal_info.freq_khz);

    if (channel.empty())
        return 0;

    auto linkframe = in_pack->fetch<kis_datachunk>(pack_comp_linkframe);
    auto decap = in_pack->fetch<kis_datachunk>(pack_comp_decap);
    auto datasrc = in_pack->fetch<packetchain_comp_datasource>(pack_comp_datasrc);

    if (linkframe == nullptr || linkframe->dlt != ngv_dlt_radiotap || linkframe->length() < 8 ||
            datasrc == nullptr || datasrc->ref_source == nullptr)
        return 0;

    // The frame is what follows the radiotap header in the link frame, with its FCS octets when
    // the source kept them: Kismet's decapsulated frame is 4 octets shorter then
    const uint8_t *raw = reinterpret_cast<const uint8_t *>(linkframe->data());
    size_t it_len = (size_t) raw[2] | ((size_t) raw[3] << 8);

    if (it_len < 8 || it_len > linkframe->length())
        return 0;

    const uint8_t *psdu = raw + it_len;
    size_t avail = linkframe->length() - it_len;
    size_t decap_len = decap != nullptr ? decap->length() : avail;
    bool fcs_included = avail >= decap_len && avail - decap_len == 4;
    // Kismet's data rate is in 100 kb/s; 0 when the source gave none
    unsigned int rate = in_pack->signal_info.datarate > 0 ?
        (unsigned int) std::lround(in_pack->signal_info.datarate / 5) : 0;

    enum { ngv_short, ngv_other_rate, ngv_bad_length, ngv_candidate } kind;
    struct its_ngv_sig sig;
    bool alternate = false, match = false;
    size_t length = 0;
    // The frame's original length, when the source cut it short: as the ESP32-C5's firmware
    // gives it, the L-SIG LENGTH, its FCS included
    size_t orig = in_pack->original_len > it_len ? (size_t) (in_pack->original_len - it_len) : 0;
    bool cut = orig > avail;

    memset(&sig, 0, sizeof(sig));
    if (avail < 7) {
        kind = ngv_short;
    } else if (rate != 0 && rate != ngv_rate_500kbps) {
        kind = ngv_other_rate;
    } else if ((length = cut ? its_ngv_length(orig, true, &alternate) :
                its_ngv_length(avail, fcs_included, &alternate)) == 0) {
        kind = ngv_bad_length;
    } else {
        kind = ngv_candidate;
        match = its_ngv_signature(psdu, avail, length, rate, false, &sig);
    }

    // Taken before ngv_mutex: the source's own fields have a lock of their own
    auto source_uuid = datasrc->ref_source->get_source_uuid();
    auto source_name = datasrc->ref_source->get_source_name();
    uint32_t mhz = (uint32_t) std::lround(in_pack->signal_info.freq_khz / 1000);
    time_t now = in_pack->ts.tv_sec;
    uint64_t us = (uint64_t) in_pack->ts.tv_sec * 1000000 + (uint64_t) in_pack->ts.tv_usec;
    const char *ltf = its_ngv_ltf_name(sig.ltf);
    std::string sig_hex = fmt::format("{:06x}", sig.sig);
    bool try_alert = false;
    std::shared_ptr<itsg5_ngv_activity> alert_rec;

    {
        kis_lock_guard<kis_mutex> lk(ngv_mutex, "itsg5 ngv_dissect");
        auto key = std::make_pair(source_uuid, mhz);
        auto ri = ngv_map.find(key);
        std::shared_ptr<itsg5_ngv_activity> rec;

        if (ri != ngv_map.end()) {
            rec = ri->second;
        } else {
            rec = std::make_shared<itsg5_ngv_activity>(ngv_activity_id);
            rec->set_datasource(source_uuid);
            rec->set_datasource_name(source_name);
            rec->set_frequency((uint64_t) mhz * 1000);
            rec->set_channel(channel);
            ngv_map[key] = rec;
            ngv_vec->push_back(rec);
        }

        rec->inc_fcs_failed();
        if (now > rec->get_last_fcs_failed_time())
            rec->set_last_fcs_failed_time(now);
        switch (kind) {
            case ngv_short:         rec->inc_short_frames(); break;
            case ngv_other_rate:    rec->inc_other_rate(); break;
            case ngv_bad_length:    rec->inc_bad_length(); break;
            case ngv_candidate:     rec->inc_candidates(); break;
        }

        if (match) {
            // Until Kismet has sent the alert: its rate limit can hold back the first match's
            if (ngv_alert && ngv_alert_ref >= 0 && !rec->alerted && !rec->alert_trying) {
                rec->alert_trying = true;
                try_alert = true;
                alert_rec = rec;
            }
            rec->inc_matches();
            if (sig.octet6_ok)
                rec->inc_strict_matches();
            if (alternate)
                rec->inc_alt_length_matches();
            if (sig.ndp)
                rec->inc_ndp_matches();
            if (cut)
                rec->inc_cut_matches();
            if (rec->get_first_time() == 0 || now < rec->get_first_time())
                rec->set_first_time(now);
            if (now > rec->get_last_time())
                rec->set_last_time(now);

            // Packet threads can finish out of order: the last NGV-SIG is the newest packet's
            if (us >= rec->last_us) {
                rec->last_us = us;
                rec->set_last_signal(in_pack->signal_info.signal_dbm);
                rec->set_last_bw(sig.bw_mhz);
                rec->set_last_mcs(sig.mcs);
                rec->set_last_nss(sig.nss);
                rec->set_last_midamble(sig.midamble);
                rec->set_last_ldpc_extra(sig.ldpc_extra);
                rec->set_last_ltf_rep(sig.ltf_rep);
                rec->set_last_n_ltf(sig.n_ltf);
                rec->set_last_ndp(sig.ndp);
                rec->set_last_octet6_ok(sig.octet6_ok);
                rec->set_last_ltf(ltf != nullptr ? ltf : "");
                rec->set_last_l_length(sig.l_length);
                rec->set_last_n_sym(sig.n_sym);
                rec->set_last_n_ma(sig.n_ma);
                rec->set_last_txtime(sig.txtime_us);
                rec->set_last_sig(sig_hex);
            }
        }
    }

    if (!match)
        return 0;

    // The packet is this phy's, with no device: dot11's record goes (its classifier then does
    // nothing with it), and every address is 0
    in_pack->erase(pack_comp_80211);
    in_pack->common_info.common_info_ok = true;
    in_pack->common_info.phyid = fetch_phy_id();
    in_pack->common_info.type = packet_basic_phy;
    in_pack->common_info.basic_crypt_set = 0;
    in_pack->common_info.source = mac_addr(0);
    in_pack->common_info.transmitter = mac_addr(0);
    in_pack->common_info.dest = mac_addr(0);
    in_pack->common_info.network = mac_addr(0);
    in_pack->common_info.freq_khz = in_pack->signal_info.freq_khz;
    in_pack->common_info.channel = channel;
    in_pack->tag_map["ITSG5NGV"] = true;

    if (log_data) {
        nlohmann::json j;

        j["bw"] = sig.bw_mhz;
        j["mcs"] = sig.mcs;
        j["nss"] = sig.nss;
        j["midamble"] = sig.midamble;
        j["ldpc_extra"] = sig.ldpc_extra;
        j["ltf_rep"] = sig.ltf_rep;
        j["n_ltf"] = sig.n_ltf;
        j["ndp"] = sig.ndp;
        j["octet6_ok"] = sig.octet6_ok;
        j["strict"] = sig.octet6_ok;
        j["ltf"] = ltf != nullptr ? ltf : "";
        j["l_length"] = sig.l_length;
        j["n_sym"] = sig.n_sym;
        j["n_ma"] = sig.n_ma;
        j["txtime"] = sig.txtime_us;
        j["sig"] = sig_hex;
        j["signal"] = in_pack->signal_info.signal_dbm;
        j["alt_length"] = alternate;
        j["cut"] = cut;

        auto blob = in_pack->fetch_or_add<packet_metablob>(pack_comp_metablob);
        blob->set_data("ITSG5NGV", j.dump());
    }

    // Once for each source and frequency, with ngv_mutex released. raise_alert gives 0 when the
    // alert's rate limit held it back: the next match tries again
    if (try_alert) {
        int sent = alertracker->raise_alert(ngv_alert_ref, in_pack, mac_addr(0), mac_addr(0),
                mac_addr(0), mac_addr(0), channel,
                fmt::format("802.11bd (NGV) PPDU seen on channel {} ({} MHz) by {}: {} MHz, "
                    "NGV-MCS {}, NGV-LTF-{}, midamble {}{}", channel, mhz, source_name, sig.bw_mhz,
                    sig.mcs, ltf != nullptr ? ltf : "?", sig.midamble,
                    sig.ndp ? " (an NGV ranging NDP)" : ""));
        kis_lock_guard<kis_mutex> lk(ngv_mutex, "itsg5 ngv_dissect alert");

        alert_rec->alert_trying = false;
        alert_rec->alerted = sent != 0;
    }

    return 1;
}

int kis_itsg5_phy::classifier(CHAINCALL_PARMS) {
    auto phy = static_cast<kis_itsg5_phy *>(auxdata);

    if (in_pack->error || in_pack->filtered)
        return 0;

    auto info = in_pack->fetch<itsg5_packinfo>(phy->pack_comp_itsg5);

    if (info == nullptr)
        return 0;

    const auto& f = info->frame;
    mac_addr mac(f.transmitter, 6);
    // The type a new device starts with; the station's own (update_station) decides after
    std::string type_string = its_device_type(info->cam_ok ? info->cam.station_type :
            ((f.have & ITS_HAVE_POSITION) && !f.forwarded ? f.station_type : ITS_ST_UNKNOWN));

    // A duplicate, the same frame heard by another source: who heard it, at what signal and
    // where, on a station seen already; the rest was counted with the original
    if (in_pack->duplicate) {
        phy->update_device(mac, in_pack,
                (UCD_UPDATE_SIGNAL | UCD_UPDATE_FREQUENCIES | UCD_UPDATE_LOCATION |
                 UCD_UPDATE_SEENBY | UCD_UPDATE_EXISTING_ONLY), type_string);
        return 1;
    }

    // The location is the packet's: where the receiver was
    auto dev =
        phy->update_device(mac, in_pack,
                (UCD_UPDATE_SIGNAL | UCD_UPDATE_FREQUENCIES | UCD_UPDATE_PACKETS |
                 UCD_UPDATE_LOCATION | UCD_UPDATE_SEENBY), type_string);

    if (dev == nullptr)
        return 0;

    kis_lock_guard<kis_mutex> lk(phy->devicetracker->get_devicelist_mutex(), "itsg5 classifier");

    auto its = dev->get_sub_as<itsg5_tracked_device>(phy->itsg5_device_id);

    if (its == nullptr) {
        its = Globalreg::globalreg->entrytracker->get_shared_instance_as<itsg5_tracked_device>(
                phy->itsg5_device_id);
        dev->insert(its);

        _MSG_INFO("Detected new ITS-G5 (V2X) station {}{}", mac.mac_to_string(),
                (f.have & ITS_HAVE_PDU_HEADER) && !f.forwarded ?
                fmt::format(", station ID {}", f.station_id) : "");
    }

    // A source that sends no channel (a pcap file) leaves the device without one
    if (dev->get_channel().empty() || dev->get_channel() == "0") {
        auto channel = its_channel(dev->get_frequency());

        if (!channel.empty())
            dev->set_channel(channel);
    }

    phy->update_station(dev, its, *info, in_pack);

    dev->set_tracker_type_string(
            phy->devicetracker->get_cached_devicetype(its_device_type(its->get_station_type())));

    return 1;
}

/* update_common_device for this phy's device of mac. It lists the device in the packet's device
 * list (devrefs) by its address, where dot11's classifier, which runs first, listed dot11's own
 * device of the same station when itsg5_hide_dot11 is off: that one would drop out of the list,
 * and the packet out of its device's packet stream (/devices/pcap/by-key/...). So dot11's goes
 * back, and this phy's is listed by the address with "IT" (0x49 0x54) after it, 8 bytes, which
 * no 802.11 address is. What else reads the list reads its devices, not their addresses, but for
 * the WiGLE log, which looks up a management frame's sender, and these are data frames.
 *
 * A duplicate (the same frame from another source) shares the original's list, and the
 * duplicates of a frame run on any packet thread: while one is in update_common_device, which
 * has this phy's device in dot11's place until it returns, the logging stage of another reads the
 * list with no lock (the packet streams' filter), and would leave its packet out of dot11's
 * device's stream. So a duplicate gets a copy of the list first, set in its own packet alone
 * (insert() would set the original's too), and the list the others read is not written here.
 * The copy is made under the device list lock, which every writer of the shared list holds
 * (update_common_device, for dot11's classifier of another duplicate); it is recursive, and
 * update_common_device takes it again. */
std::shared_ptr<kis_tracked_device_base> kis_itsg5_phy::update_device(const mac_addr& mac,
        const std::shared_ptr<kis_packet>& in_pack, unsigned int flags,
        const std::string& type_string) {
    kis_lock_guard<kis_mutex> lk(devicetracker->get_devicelist_mutex(), "itsg5 update_device");
    std::shared_ptr<kis_tracked_device_base> other;
    auto devinfo = in_pack->fetch<kis_tracked_device_info>(pack_comp_device);

    if (devinfo != nullptr && in_pack->duplicate) {
        devinfo = std::make_shared<kis_tracked_device_info>(*devinfo);
        in_pack->content_vec[pack_comp_device] = devinfo;
    }

    if (devinfo != nullptr) {
        auto d = devinfo->devrefs.find(mac);

        if (d != devinfo->devrefs.end())
            other = d->second;
    }

    auto dev = devicetracker->update_common_device(mac, this, in_pack, flags, type_string);

    if (dev != nullptr && other != nullptr && other != dev) {
        uint8_t ref[8] = { 0, 0, 0, 0, 0, 0, 0x49, 0x54 };

        devinfo = in_pack->fetch<kis_tracked_device_info>(pack_comp_device);
        if (devinfo != nullptr) {
            for (int i = 0; i < 6; i++)
                ref[i] = (uint8_t) mac[i];
            devinfo->devrefs[mac] = other;
            devinfo->devrefs[mac_addr(ref, 8)] = dev;
        }
    }

    return dev;
}

void kis_itsg5_phy::update_station(const std::shared_ptr<kis_tracked_device_base>& dev,
        const std::shared_ptr<itsg5_tracked_device>& its, const itsg5_packinfo& info,
        const std::shared_ptr<kis_packet>& in_pack) {
    const auto& f = info.frame;
    uint8_t type = its_message_type(&f);
    const char *name = its_message_name(type);
    const char *header = its_header_type_name(f.header_type);
    time_t now = in_pack->ts.tv_sec;
    // The packet's time to the microsecond. Kismet hands a station's packets to any of its packet
    // threads, so in a fast replay (realtime=false) a newer one can be done before an older one:
    // what is the station's last -- its last message, position, altitude, speed, heading, signer
    // and DENM -- is taken only from a packet no older than the one it was taken from, and an
    // older packet is only counted. The device's own last_time is the newest one's in the same way.
    uint64_t us = (uint64_t) in_pack->ts.tv_sec * 1000000 + (uint64_t) in_pack->ts.tv_usec;

    switch (type) {
        case ITS_MSG_CAM:       its->inc_cam_packets(); break;
        case ITS_MSG_DENM:      its->inc_denm_packets(); break;
        case ITS_MSG_SPATEM:    its->inc_spatem_packets(); break;
        case ITS_MSG_MAPEM:     its->inc_mapem_packets(); break;
        case ITS_MSG_IVIM:      its->inc_ivim_packets(); break;
        case ITS_MSG_CPM:       its->inc_cpm_packets(); break;
        case ITS_MSG_VAM:       its->inc_vam_packets(); break;
        default:                its->inc_other_packets(); break;
    }
    if (f.secured)
        its->inc_secured_packets();
    if (f.forwarded)
        its->inc_forwarded_packets();

    // 802.11bd (NGV, ITS-G5 Release 2): an NGV station sets Duration/ID to 2 in the group-addressed
    // frames it sends in 802.11p-format PPDUs, and an 802.11p station to 0 (IEEE 802.11-2024 31.2.1;
    // 9.2.5 with the TXOP limit of 0 of 10.23.2.9), in either framing. EPD framing is counted, but
    // is no sign: ETSI EN 303 797 4.5 keeps it for NGV-format PPDUs, while IEEE 802.11-2024 (4.3.32,
    // Annex E.2.3 and E.2.4) asks for it on every 5.9 GHz MSDU, and every source here is an 802.11p
    // receiver, which hears 802.11p-format PPDUs only. The transmitter's own doing, forwarded packet
    // or not. The individually-addressed rule of 31.2.1 (4 + SIFS + the Ack's time) depends on the
    // Ack's rate, and is not used. The copies an NGV station repeats a frame in (NON_NGV_10
    // repetition, 31.2.4) may carry any Duration/ID:
    // a copy that is the same frame again is a duplicate to Kismet, and not counted; one with
    // another Duration/ID is counted by it (as "other", most likely). A station once seen to be an
    // NGV station stays one, and the counts show the mix.
    bool ngv_sign = false;

    if (f.framing == ITS_FRAMING_EPD)
        its->inc_ngv_epd_packets();
    if (f.group_addressed) {
        if (f.duration_id == 2) {
            its->inc_ngv_dur2_packets();
            ngv_sign = true;
        } else if (f.duration_id == 0) {
            its->inc_ngv_dur0_packets();
        } else {
            its->inc_ngv_dur_other_packets();
        }
        if (us >= its->duration_us) {
            its->duration_us = us;
            its->set_ngv_last_duration(f.duration_id);
        }
    }
    if (ngv_sign) {
        its->set_ngv_capable(true);
        if (its->get_ngv_first_time() == 0 || now < its->get_ngv_first_time())
            its->set_ngv_first_time(now);
        if (now > its->get_ngv_last_time())
            its->set_ngv_last_time(now);
    }

    if (us >= its->message_us) {
        its->message_us = us;
        its->set_last_message(name != nullptr ? name : (f.have & ITS_HAVE_BTP) ? "unknown" : "none");
        its->set_last_message_time(now);
        if (header != nullptr)
            its->set_last_header_type(header);
        its->set_secured(f.secured);
        its->set_forwarded(f.forwarded);
    }

    // Another station's packet, sent on: its position, station ID, station type and signature
    // are that station's, not this transmitter's. A station's GeoNetworking address holds its
    // own MAC address, so a forwarded packet with this transmitter's in it is its own, repeated.
    if (f.forwarded && (f.have & ITS_HAVE_POSITION) && memcmp(f.mid, f.transmitter, 6) != 0)
        return;

    if ((f.have & (ITS_HAVE_ITS_AID | ITS_HAVE_SIGNER)) && us >= its->signer_us) {
        its->signer_us = us;
        if (f.have & ITS_HAVE_ITS_AID)
            its->set_its_aid(f.its_aid);
        if (f.have & ITS_HAVE_SIGNER) {
            static const char *const signers[] = { "none", "digest", "certificate", "self" };

            its->set_signer(signers[f.signer & 3]);
            if (f.have & ITS_HAVE_SIGNER_ID)
                its->set_signer_id(fmt::format("{:02x}{:02x}{:02x}{:02x}{:02x}{:02x}{:02x}{:02x}",
                            f.signer_id[0], f.signer_id[1], f.signer_id[2], f.signer_id[3],
                            f.signer_id[4], f.signer_id[5], f.signer_id[6], f.signer_id[7]));
        }
    }

    if (f.have & ITS_HAVE_PDU_HEADER) {
        its->set_station_id(f.station_id);
        its->set_has_station_id(true);
    }

    if (f.have & ITS_HAVE_COMMON)
        its->set_mobile(f.mobile);

    if (f.have & ITS_HAVE_POSITION) {
        its->set_gn_address(fmt::format("{:02x}{:02x}{:02x}{:02x}{:02x}{:02x}{:02x}{:02x}",
                    f.gn_address[0], f.gn_address[1], f.gn_address[2], f.gn_address[3],
                    f.gn_address[4], f.gn_address[5], f.gn_address[6], f.gn_address[7]));

        // The address's station type stands until a CAM says better
        if (its->get_station_type() == ITS_ST_UNKNOWN)
            its->set_station_type(f.station_type);
    }

    // Where the station says it is: its CAM's reference position, heading and speed, or else
    // its GeoNetworking position vector's, which every packet has; the altitude and the size
    // from CAMs alone. The heading has a time of its own: reported_heading stays 0, which says
    // north, for a station that never gave one, and keeps the last one given when a position
    // comes with none; reported_heading_time and reported_heading_known say which. Each of the
    // position, altitude, speed and heading is taken from a packet no older than the one it was
    // last taken from: they do not come together (a CAM without a fix still gives its speed and
    // altitude, a GeoNetworking packet without a CAM its position and speed but no altitude).
    bool positioned = false, headed = false, sped = false;
    double lat = 0, lon = 0, heading = 0, speed = 0;

    if (info.cam_ok) {
        const auto& cam = info.cam;

        its->set_station_type(cam.station_type);

        if (its_position_valid(cam.latitude, cam.longitude)) {
            lat = cam.latitude / 1e7;
            lon = cam.longitude / 1e7;
            positioned = true;
        }
        if (cam.altitude != ITS_ALTITUDE_UNAVAILABLE && us >= its->altitude_us) {
            its->altitude_us = us;
            its->set_reported_alt(cam.altitude / 100.0);
        }

        if (cam.flags & ITS_CAM_HF) {
            if (cam.heading < ITS_HEADING_UNAVAILABLE) {
                heading = cam.heading / 10.0;
                headed = true;
            }
            if (cam.speed < ITS_SPEED_UNAVAILABLE) {
                speed = cam.speed / 100.0;
                sped = true;
            }
            if (cam.vehicle_length != ITS_LENGTH_UNAVAILABLE)
                its->set_vehicle_length(cam.vehicle_length / 10.0);
            if (cam.vehicle_width != ITS_WIDTH_UNAVAILABLE)
                its->set_vehicle_width(cam.vehicle_width / 10.0);
        }

        if (cam.flags & ITS_CAM_LF) {
            static const char *const roles[16] = {
                "default", "publicTransport", "specialTransport", "dangerousGoods", "roadWork",
                "rescue", "emergency", "safetyCar", "agriculture", "commercial", "military",
                "roadOperator", "taxi", "reserved13", "reserved14", "reserved15",
            };

            its->set_vehicle_role(roles[cam.vehicle_role & 15]);
        }
    }

    if ((f.have & ITS_HAVE_POSITION) && its_position_valid(f.latitude, f.longitude)) {
        if (!positioned) {
            lat = f.latitude / 1e7;
            lon = f.longitude / 1e7;
            positioned = true;
        }
        if (!headed && gn_heading_valid(f.heading)) {
            heading = f.heading / 10.0;
            headed = true;
        }
        if (!sped) {
            speed = f.speed / 100.0;
            sped = true;
        }
    }

    if (positioned && us >= its->position_us) {
        its->position_us = us;
        its->set_reported_lat(lat);
        its->set_reported_lon(lon);
        its->set_reported_time(now);
    }
    if (sped && us >= its->speed_us) {
        its->speed_us = us;
        its->set_reported_speed(speed);
    }
    if (headed && us >= its->heading_us) {
        its->heading_us = us;
        its->set_reported_heading(heading);
        its->set_reported_heading_time(now);
    }
    // Told to the microsecond: reported_heading_time and reported_time, in whole seconds, are the
    // same for a heading and a position without one given later in the same second
    if (positioned || headed)
        its->set_reported_heading_known(its->heading_us != 0 && its->heading_us >= its->position_us);

    if (info.denm_ok && (info.denm.flags & ITS_DENM_SITUATION) && us >= its->denm_us) {
        const char *cause = its_cause_name(info.denm.cause);

        its->denm_us = us;
        its->set_denm_time(now);
        its->set_denm_cause(info.denm.cause);
        its->set_denm_sub_cause(info.denm.sub_cause);
        its->set_denm_cause_name(cause != nullptr ? cause : fmt::format("cause {}", info.denm.cause));
    }

    const char *st_name = its_station_type_name(its->get_station_type());

    its->set_station_type_name(st_name != nullptr ? st_name :
            fmt::format("{}", its->get_station_type()));

    // The device's name: its kind of station and its station ID, as an ITS station is known
    if (its->get_has_station_id())
        dev->set_devicename(fmt::format("{} {:08X}", its->get_station_type_name(),
                    its->get_station_id()));
    else if (its->get_station_type() != ITS_ST_UNKNOWN)
        dev->set_devicename(its->get_station_type_name());
}

/* The decoded frame for kismetdb's data table, one record per packet (unless itsg5_log_data is
 * false), with the receiver's position and the signal that kismetdb adds: what the station said
 * in it. The positions in it are the station's own, and named so (reported_, gn_, event_), apart
 * from the row's lat and lon, which are the receiver's. */
std::string kis_itsg5_phy::metablob_json(const itsg5_packinfo& info) {
    const auto& f = info.frame;
    uint8_t type = its_message_type(&f);
    const char *name = its_message_name(type);
    nlohmann::json j;

    j["transmitter"] = mac_addr(f.transmitter, 6).mac_to_string();
    j["duration_id"] = f.duration_id;
    j["group"] = f.group_addressed;
    j["framing"] = f.framing == ITS_FRAMING_EPD ? "epd" : "llc_snap";
    j["secured"] = f.secured;
    if (f.have & ITS_HAVE_COMMON) {
        const char *header = its_header_type_name(f.header_type);

        j["header_type"] = header != nullptr ? header : fmt::format("{:#04x}", f.header_type);
        j["mobile"] = f.mobile;
        j["rhl"] = f.remaining_hops;
        j["mhl"] = f.max_hops;
        j["forwarded"] = f.forwarded;
    }
    if (f.have & ITS_HAVE_POSITION) {
        j["gn_station_type"] = f.station_type;
        j["gn_mid"] = mac_addr(f.mid, 6).mac_to_string();
        if (its_position_valid(f.latitude, f.longitude)) {
            j["gn_lat"] = f.latitude / 1e7;
            j["gn_lon"] = f.longitude / 1e7;
            j["gn_speed"] = f.speed / 100.0;
            if (gn_heading_valid(f.heading))
                j["gn_heading"] = f.heading / 10.0;
        }
    }
    if (f.have & ITS_HAVE_BTP)
        j["btp_port"] = f.btp_port;
    if (name != nullptr)
        j["message"] = name;
    if (f.have & ITS_HAVE_PDU_HEADER)
        j["station_id"] = f.station_id;
    if (f.have & ITS_HAVE_ITS_AID)
        j["its_aid"] = f.its_aid;
    if (f.have & ITS_HAVE_SIGNER_ID)
        j["signer_id"] = fmt::format("{:02x}{:02x}{:02x}{:02x}{:02x}{:02x}{:02x}{:02x}",
                f.signer_id[0], f.signer_id[1], f.signer_id[2], f.signer_id[3],
                f.signer_id[4], f.signer_id[5], f.signer_id[6], f.signer_id[7]);
    if (info.cam_ok) {
        const auto& cam = info.cam;

        j["station_type"] = cam.station_type;
        if (its_position_valid(cam.latitude, cam.longitude)) {
            j["reported_lat"] = cam.latitude / 1e7;
            j["reported_lon"] = cam.longitude / 1e7;
        }
        if (cam.altitude != ITS_ALTITUDE_UNAVAILABLE)
            j["reported_alt"] = cam.altitude / 100.0;
        if ((cam.flags & ITS_CAM_HF) && cam.heading < ITS_HEADING_UNAVAILABLE)
            j["reported_heading"] = cam.heading / 10.0;
        if ((cam.flags & ITS_CAM_HF) && cam.speed < ITS_SPEED_UNAVAILABLE)
            j["reported_speed"] = cam.speed / 100.0;
    }
    if (info.denm_ok && (info.denm.flags & ITS_DENM_SITUATION)) {
        j["cause"] = info.denm.cause;
        j["sub_cause"] = info.denm.sub_cause;
        if (its_position_valid(info.denm.latitude, info.denm.longitude)) {
            j["event_lat"] = info.denm.latitude / 1e7;
            j["event_lon"] = info.denm.longitude / 1e7;
        }
    }
    if (f.truncated)
        j["truncated"] = true;

    return j.dump();
}

void kis_itsg5_phy::load_phy_storage(shared_tracker_element in_storage,
        shared_tracker_element in_device) {
    if (in_storage == nullptr || in_device == nullptr)
        return;

    auto storage = std::static_pointer_cast<tracker_element_map>(in_storage);

    auto itsdevi = storage->find(itsg5_device_id);

    if (itsdevi != storage->end()) {
        auto itsdev =
            std::make_shared<itsg5_tracked_device>(itsg5_device_id,
                    std::static_pointer_cast<tracker_element_map>(itsdevi->second));
        std::static_pointer_cast<tracker_element_map>(in_device)->insert(itsdev);
    }
}
