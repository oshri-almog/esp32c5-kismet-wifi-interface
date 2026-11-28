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

#ifndef __PHY_RADIOSONDE_H__
#define __PHY_RADIOSONDE_H__

#include "config.h"

#include <atomic>
#include <ctime>
#include <map>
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

#include "radiosonde_records.h"

/* RADIOSONDE: weather balloons' radiosondes (400-406 MHz), as the Android app's RTL-SDR decoders
 * hear them (its "Radiosondes 400-406 MHz" preset: RS41, DFM, M10, M20, iMet-4, iMet-54 and
 * MTS-01). The app sends each frame a decoder decoded as a JSON record of type "RADIOSONDE" over
 * a remote rtl433 source; phy_sensor takes only "RTL433" records and phy_meter "RTLamr" and
 * "RTL433" ones, so neither sees these, and an unknown type is left alone here.
 *
 * One device per sonde: its MAC address is made of its serial (radiosonde_records.h), the same
 * whatever decoder, source or Kismet run heard it, so the app's iMet-4 names, which it makes of
 * a sonde's frequency and switch-on time, are merged where they name one sonde. What the sonde
 * says -- its type and model, frame, its position, speeds and heading, temperature, humidity,
 * pressure, satellites, battery, burst timer, whether it is encrypted, the highest altitude it
 * reached and a short track -- is in the device's "radiosonde.device" record, with where the
 * receiver (the phone) was.
 *
 * Where the device is, radiosonde_location: "target" (the default) puts it where the sonde says
 * it is, as the ADS-B phy places an aircraft, and never at the receiver: a sonde without a fix
 * (an encrypted RS41-SGM) has no location. "receiver" puts it where the receiver was, as the
 * ITS-G5 phy does with a V2X station; the sonde's position stays in radiosonde.device either way,
 * and on Kismets that have one (UCD_UPDATE_REPORTED_LOCATION) in the device's reported location
 * too. radiosonde_max_devices (1024; 0 none) bounds the devices, radiosonde_track_interval (10 s)
 * the track's spacing; /phy/RADIOSONDE/status.json counts what came in.
 *
 * Receive only, like all of Kismet: nothing here transmits. */

/* A point of a sonde's track: where it said it was, and when */
class radiosonde_track_point : public tracker_component {
public:
    radiosonde_track_point() :
        tracker_component() {
        register_fields();
        reserve_fields(NULL);
    }

    radiosonde_track_point(int in_id) :
        tracker_component(in_id) {
        register_fields();
        reserve_fields(NULL);
    }

    radiosonde_track_point(int in_id, std::shared_ptr<tracker_element_map> e) :
        tracker_component(in_id) {
        register_fields();
        reserve_fields(e);
    }

    virtual uint32_t get_signature() const override {
        return adler32_checksum("radiosonde_track_point");
    }

    virtual std::shared_ptr<tracker_element> clone_type() noexcept override {
        using this_t = typename std::remove_pointer<decltype(this)>::type;
        auto r = std::make_shared<this_t>();
        r->set_id(this->get_id());
        return r;
    }

    __Proxy(time, uint64_t, time_t, time_t, point_time);
    __Proxy(lat, double, double, double, lat);
    __Proxy(lon, double, double, double, lon);
    __Proxy(alt, double, double, double, alt);

protected:
    virtual void register_fields() override {
        tracker_component::register_fields();

        register_field("radiosonde.track.time", "time of the record", &point_time);
        register_field("radiosonde.track.lat", "latitude the sonde reported", &lat);
        register_field("radiosonde.track.lon", "longitude the sonde reported", &lon);
        register_field("radiosonde.track.alt", "altitude the sonde reported, m (0: none)", &alt);
    }

    std::shared_ptr<tracker_element_uint64> point_time;
    std::shared_ptr<tracker_element_double> lat;
    std::shared_ptr<tracker_element_double> lon;
    std::shared_ptr<tracker_element_double> alt;
};

/* What a sonde is and says, from its records */
class radiosonde_tracked_device : public tracker_component {
public:
    radiosonde_tracked_device() :
        tracker_component() {
        register_fields();
        reserve_fields(NULL);
    }

    radiosonde_tracked_device(int in_id) :
        tracker_component(in_id) {
        register_fields();
        reserve_fields(NULL);
    }

    radiosonde_tracked_device(int in_id, std::shared_ptr<tracker_element_map> e) :
        tracker_component(in_id) {
        register_fields();
        reserve_fields(e);
    }

    virtual uint32_t get_signature() const override {
        return adler32_checksum("radiosonde_tracked_device");
    }

    virtual std::shared_ptr<tracker_element> clone_type() noexcept override {
        using this_t = typename std::remove_pointer<decltype(this)>::type;
        auto r = std::make_shared<this_t>();
        r->set_id(this->get_id());
        return r;
    }

    __Proxy(serial, std::string, std::string, std::string, serial);
    __Proxy(serial_key, std::string, std::string, std::string, serial_key);
    __Proxy(serial_derived, uint8_t, bool, bool, serial_derived);
    // sonde_type: get_type() and set_type() are tracker_element's own
    __Proxy(sonde_type, std::string, std::string, std::string, type);
    __Proxy(subtype, std::string, std::string, std::string, subtype);
    __Proxy(decoder, std::string, std::string, std::string, decoder);

    __Proxy(freq_hz, uint64_t, uint64_t, uint64_t, freq_hz);
    __Proxy(snr_db, double, double, double, snr_db);
    __Proxy(frame, int64_t, int64_t, int64_t, frame);
    __Proxy(frames, uint64_t, uint64_t, uint64_t, frames);
    __ProxyIncDec(frames, uint64_t, uint64_t, frames);
    __Proxy(datetime, std::string, std::string, std::string, datetime);
    __Proxy(datetime_ref, std::string, std::string, std::string, datetime_ref);

    __Proxy(reported_time, uint64_t, time_t, time_t, reported_time);
    __Proxy(reported_lat, double, double, double, reported_lat);
    __Proxy(reported_lon, double, double, double, reported_lon);
    __Proxy(reported_alt, double, double, double, reported_alt);
    __Proxy(position_ref, std::string, std::string, std::string, position_ref);
    __Proxy(vel_h, double, double, double, vel_h);
    __Proxy(vel_v, double, double, double, vel_v);
    __Proxy(heading, double, double, double, heading);

    __Proxy(temp, double, double, double, temp);
    __Proxy(humidity, double, double, double, humidity);
    __Proxy(pressure, double, double, double, pressure);
    __Proxy(weather_time, uint64_t, time_t, time_t, weather_time);

    __Proxy(sats, uint8_t, uint8_t, uint8_t, sats);
    __Proxy(batt, double, double, double, batt);
    __Proxy(burst_timer, uint32_t, uint32_t, uint32_t, burst_timer);
    __Proxy(burst_timer_time, uint64_t, time_t, time_t, burst_timer_time);
    __Proxy(encrypted, uint8_t, bool, bool, encrypted);
    __Proxy(tx_freq_khz, uint32_t, uint32_t, uint32_t, tx_freq_khz);

    __Proxy(max_alt, double, double, double, max_alt);
    __Proxy(max_alt_time, uint64_t, time_t, time_t, max_alt_time);

    __Proxy(receiver_lat, double, double, double, receiver_lat);
    __Proxy(receiver_lon, double, double, double, receiver_lon);
    __Proxy(receiver_alt, double, double, double, receiver_alt);
    __Proxy(receiver_time, uint64_t, time_t, time_t, receiver_time);

    __Proxy(have, uint32_t, uint32_t, uint32_t, have);
    __Proxy(have_last, uint32_t, uint32_t, uint32_t, have_last);

    __ProxyTrackable(track, tracker_element_vector, track);

    // The packet times, in microseconds, that each field (by its have bit), the reported position,
    // the receiver's position, the device location and the track's last point came from: Kismet
    // hands packets to several packet threads, so a value is taken only from a record no older
    // than the one it holds. In memory only: a device loaded from storage starts again at 0.
    uint64_t field_us[32] = { 0 };
    uint64_t last_us = 0, position_us = 0, receiver_us = 0, location_us = 0, track_us = 0;

protected:
    virtual void register_fields() override {
        tracker_component::register_fields();

        register_field("radiosonde.device.serial",
                "the serial in the sonde's last record, as the app sent it", &serial);
        register_field("radiosonde.device.serial_key",
                "the serial the device is keyed by (its MAC address is made of it): the serial, "
                "or for an iMet-4, the app's first name for it, or its 100 kHz step", &serial_key);
        register_field("radiosonde.device.serial_derived",
                "the serial is the app's name for a sonde that sends none (iMet-4)", &serial_derived);
        register_field("radiosonde.device.type",
                "sonde type: RS41, DFM, M10, M20, IMET4, IMET54, MTS01...", &type);
        register_field("radiosonde.device.subtype", "model or variant, as the decoder gave it",
                &subtype);
        register_field("radiosonde.device.decoder", "the decoder of the last record", &decoder);

        register_field("radiosonde.device.freq_hz", "frequency the app heard it on, Hz", &freq_hz);
        register_field("radiosonde.device.snr_db", "SNR when the app found its channel, dB",
                &snr_db);
        register_field("radiosonde.device.frame",
                "the decoder's frame number of the last record: a counter for most, the time of day "
                "in seconds for an iMet-54 (back to 0 at 00:00 UTC); records are ordered by when they "
                "arrived, never by it", &frame);
        register_field("radiosonde.device.frames", "records taken", &frames);
        register_field("radiosonde.device.datetime",
                "the sonde's own time, as sent, in the time scale of datetime_ref", &datetime);
        register_field("radiosonde.device.datetime_ref", "GPS or UTC", &datetime_ref);

        register_field("radiosonde.device.reported_time",
                "time of the last position the sonde reported (0: none yet)", &reported_time);
        register_field("radiosonde.device.reported_lat", "latitude the sonde reports",
                &reported_lat);
        register_field("radiosonde.device.reported_lon", "longitude the sonde reports",
                &reported_lon);
        register_field("radiosonde.device.reported_alt",
                "altitude the sonde reports, m, by position_ref", &reported_alt);
        register_field("radiosonde.device.position_ref",
                "GPS: altitude above the WGS-84 ellipsoid; MSL: above mean sea level", &position_ref);
        register_field("radiosonde.device.vel_h", "horizontal speed, m/s", &vel_h);
        register_field("radiosonde.device.vel_v", "vertical speed, m/s, + up", &vel_v);
        register_field("radiosonde.device.heading", "direction of travel, degrees true",
                &heading);

        register_field("radiosonde.device.temp", "air temperature, C", &temp);
        register_field("radiosonde.device.humidity", "relative humidity, %", &humidity);
        register_field("radiosonde.device.pressure", "air pressure, hPa", &pressure);
        register_field("radiosonde.device.weather_time",
                "time of the last temperature, humidity or pressure (0: none)", &weather_time);

        register_field("radiosonde.device.sats", "GPS satellites used", &sats);
        register_field("radiosonde.device.batt", "battery, V", &batt);
        register_field("radiosonde.device.burst_timer",
                "time left on the burst/kill timer at burst_timer_time, s (RS41)", &burst_timer);
        register_field("radiosonde.device.burst_timer_time",
                "time the burst timer was received (0: never)", &burst_timer_time);
        register_field("radiosonde.device.encrypted",
                "an encrypted RS41-SGM, which sends no position", &encrypted);
        register_field("radiosonde.device.tx_freq_khz",
                "the frequency the sonde is set to send on, kHz (RS41)", &tx_freq_khz);

        register_field("radiosonde.device.max_alt",
                "the highest altitude reported with a position, m", &max_alt);
        register_field("radiosonde.device.max_alt_time", "time of max_alt (0: none)",
                &max_alt_time);

        register_field("radiosonde.device.receiver_lat",
                "latitude of the receiver (the packet's GPS) at its last record", &receiver_lat);
        register_field("radiosonde.device.receiver_lon", "longitude of the receiver",
                &receiver_lon);
        register_field("radiosonde.device.receiver_alt", "altitude of the receiver, m",
                &receiver_alt);
        register_field("radiosonde.device.receiver_time",
                "time of the receiver's last position (0: no receiver GPS yet)", &receiver_time);

        register_field("radiosonde.device.have",
                "fields any record had (bits: 0 subtype, 1 decoder, 2 freq_hz, 3 snr_db, 4 frame, "
                "5 datetime, 6 datetime_ref, 7 lat/lon, 8 alt_m, 9 position_ref, 10 vel_h_ms, "
                "11 vel_v_ms, 12 heading_deg, 13 temp_c, 14 humidity_pct, 15 pressure_hpa, "
                "16 sats, 17 batt_v, 18 burst_timer_s, 19 encrypted, 20 tx_freq_khz, "
                "21 serial_derived)", &have);
        register_field("radiosonde.device.have_last", "fields the last record had (bits as have)",
                &have_last);

        register_field("radiosonde.device.track",
                "the sonde's last reported positions (radiosonde.track.point), oldest first",
                &track);
    }

    std::shared_ptr<tracker_element_string> serial;
    std::shared_ptr<tracker_element_string> serial_key;
    std::shared_ptr<tracker_element_uint8> serial_derived;
    std::shared_ptr<tracker_element_string> type;
    std::shared_ptr<tracker_element_string> subtype;
    std::shared_ptr<tracker_element_string> decoder;

    std::shared_ptr<tracker_element_uint64> freq_hz;
    std::shared_ptr<tracker_element_double> snr_db;
    std::shared_ptr<tracker_element_int64> frame;
    std::shared_ptr<tracker_element_uint64> frames;
    std::shared_ptr<tracker_element_string> datetime;
    std::shared_ptr<tracker_element_string> datetime_ref;

    std::shared_ptr<tracker_element_uint64> reported_time;
    std::shared_ptr<tracker_element_double> reported_lat;
    std::shared_ptr<tracker_element_double> reported_lon;
    std::shared_ptr<tracker_element_double> reported_alt;
    std::shared_ptr<tracker_element_string> position_ref;
    std::shared_ptr<tracker_element_double> vel_h;
    std::shared_ptr<tracker_element_double> vel_v;
    std::shared_ptr<tracker_element_double> heading;

    std::shared_ptr<tracker_element_double> temp;
    std::shared_ptr<tracker_element_double> humidity;
    std::shared_ptr<tracker_element_double> pressure;
    std::shared_ptr<tracker_element_uint64> weather_time;

    std::shared_ptr<tracker_element_uint8> sats;
    std::shared_ptr<tracker_element_double> batt;
    std::shared_ptr<tracker_element_uint32> burst_timer;
    std::shared_ptr<tracker_element_uint64> burst_timer_time;
    std::shared_ptr<tracker_element_uint8> encrypted;
    std::shared_ptr<tracker_element_uint32> tx_freq_khz;

    std::shared_ptr<tracker_element_double> max_alt;
    std::shared_ptr<tracker_element_uint64> max_alt_time;

    std::shared_ptr<tracker_element_double> receiver_lat;
    std::shared_ptr<tracker_element_double> receiver_lon;
    std::shared_ptr<tracker_element_double> receiver_alt;
    std::shared_ptr<tracker_element_uint64> receiver_time;

    std::shared_ptr<tracker_element_uint32> have;
    std::shared_ptr<tracker_element_uint32> have_last;

    std::shared_ptr<tracker_element_vector> track;
};

/* What came in, for /phy/RADIOSONDE/status.json: a copy of the phy's counters, made when served */
class radiosonde_status : public tracker_component {
public:
    radiosonde_status() :
        tracker_component() {
        register_fields();
        reserve_fields(NULL);
    }

    radiosonde_status(int in_id) :
        tracker_component(in_id) {
        register_fields();
        reserve_fields(NULL);
    }

    radiosonde_status(int in_id, std::shared_ptr<tracker_element_map> e) :
        tracker_component(in_id) {
        register_fields();
        reserve_fields(e);
    }

    virtual uint32_t get_signature() const override {
        return adler32_checksum("radiosonde_status");
    }

    virtual std::shared_ptr<tracker_element> clone_type() noexcept override {
        using this_t = typename std::remove_pointer<decltype(this)>::type;
        auto r = std::make_shared<this_t>();
        r->set_id(this->get_id());
        return r;
    }

    __Proxy(records, uint64_t, uint64_t, uint64_t, records);
    __Proxy(rejected_json, uint64_t, uint64_t, uint64_t, rejected_json);
    __Proxy(rejected_serial, uint64_t, uint64_t, uint64_t, rejected_serial);
    __Proxy(rejected_type, uint64_t, uint64_t, uint64_t, rejected_type);
    __Proxy(rejected_capped, uint64_t, uint64_t, uint64_t, rejected_capped);
    __Proxy(fields_dropped, uint64_t, uint64_t, uint64_t, fields_dropped);
    __Proxy(imet4_merged, uint64_t, uint64_t, uint64_t, imet4_merged);
    __Proxy(max_devices, uint64_t, uint64_t, uint64_t, max_devices);
    __Proxy(track_interval, uint64_t, uint64_t, uint64_t, track_interval);
    __Proxy(location, std::string, std::string, std::string, location);

protected:
    virtual void register_fields() override {
        tracker_component::register_fields();

        register_field("radiosonde.status.records",
                "RADIOSONDE records received: taken, and refused for one of the reasons below",
                &records);
        register_field("radiosonde.status.rejected_json",
                "refused: longer than 4096 bytes, not JSON, or not an object", &rejected_json);
        register_field("radiosonde.status.rejected_serial",
                "refused: no serial, or not 1-48 printable characters without a space",
                &rejected_serial);
        register_field("radiosonde.status.rejected_type",
                "refused: no type, or not 1-16 of A-Z a-z 0-9 _ -", &rejected_type);
        register_field("radiosonde.status.rejected_capped",
                "refused: a new sonde while radiosonde_max_devices were tracked", &rejected_capped);
        register_field("radiosonde.status.fields_dropped",
                "fields of records taken that were dropped: of a wrong type, out of range or with "
                "characters not allowed", &fields_dropped);
        register_field("radiosonde.status.imet4_merged",
                "iMet-4 records whose name was taken for another of the same sonde", &imet4_merged);
        register_field("radiosonde.status.max_devices", "radiosonde_max_devices (0: no cap)",
                &max_devices);
        register_field("radiosonde.status.track_interval",
                "radiosonde_track_interval: seconds between track points", &track_interval);
        register_field("radiosonde.status.location",
                "radiosonde_location: target (a sonde's device is where it says it is) or "
                "receiver (where it was heard from)", &location);
    }

    std::shared_ptr<tracker_element_uint64> records;
    std::shared_ptr<tracker_element_uint64> rejected_json;
    std::shared_ptr<tracker_element_uint64> rejected_serial;
    std::shared_ptr<tracker_element_uint64> rejected_type;
    std::shared_ptr<tracker_element_uint64> rejected_capped;
    std::shared_ptr<tracker_element_uint64> fields_dropped;
    std::shared_ptr<tracker_element_uint64> imet4_merged;
    std::shared_ptr<tracker_element_uint64> max_devices;
    std::shared_ptr<tracker_element_uint64> track_interval;
    std::shared_ptr<tracker_element_string> location;
};

class kis_radiosonde_phy : public kis_phy_handler {
public:
    kis_radiosonde_phy() :
        kis_phy_handler() { }

    kis_radiosonde_phy(int in_phyid);

    virtual ~kis_radiosonde_phy();

    virtual kis_phy_handler *create_phy_handler(int in_phyid) override {
        return new kis_radiosonde_phy(in_phyid);
    }

    static int packet_handler(CHAINCALL_PARMS);

    virtual void load_phy_storage(shared_tracker_element in_storage,
            shared_tracker_element in_device) override;

    virtual bool device_is_a(const std::shared_ptr<kis_tracked_device_base>& dev) override;

protected:
    int handle_record(const std::shared_ptr<kis_packet>& in_pack, const std::string& json);

    void update_sonde(const std::shared_ptr<kis_tracked_device_base>& dev,
            const std::shared_ptr<radiosonde_tracked_device>& rs, const radiosonde::record& r,
            const std::string& key, const kis_gps_packinfo& receiver,
            const std::shared_ptr<kis_packet>& in_pack);

    // Whether a new sonde may have a device: radiosonde_max_devices is not reached
    bool room_for_new(const mac_addr& mac);

    std::shared_ptr<tracker_element> status_record();

    std::shared_ptr<packet_chain> packetchain;
    std::shared_ptr<entry_tracker> entrytracker;
    std::shared_ptr<device_tracker> devicetracker;

    int radiosonde_device_id, radiosonde_track_point_id, radiosonde_status_id;
    int pack_comp_json;

    // radiosonde_location=receiver: the device is where it was heard from (else where it says it is)
    bool at_receiver;
    unsigned int max_devices;
    unsigned int track_interval;

    // The iMet-4s heard (radiosonde_records.h), under imet4_mutex alone: taken before the device
    // list's mutex, never while holding it
    kis_mutex imet4_mutex;
    radiosonde::imet4_table imet4;

    std::atomic<uint64_t> n_records{0}, n_rejected_json{0}, n_rejected_serial{0},
        n_rejected_type{0}, n_rejected_capped{0}, n_fields_dropped{0}, n_imet4_merged{0};
    std::atomic<time_t> cap_warned{0};
    std::atomic<bool> said_no_view{false};

    kis_mutex status_mutex;

    // The manufacturer names: one for each of the seven types, and the one for any other
    std::shared_ptr<tracker_element_string> manuf_other;
    std::map<std::string, std::shared_ptr<tracker_element_string>> manuf_known;
};

#endif
