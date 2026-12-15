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

#ifndef __PHY_ADSB_EXT_H__
#define __PHY_ADSB_EXT_H__

/* An extension of Kismet's ADS-B phy (phy_adsb.h) for aircraft heard other ways than as 1090 MHz
 * Mode S: the JSON records the Android app's decoders send over rtladsb sources, each type one
 * row of the type table in phy_adsb_ext.cc and a parser in adsb_ext_records.h, with no new hook in
 * phy_adsb: UAT 978 MHz ("uat978"), VDL2 ("vdl2"), VHF ACARS ("acars"), HFDL ("hfdl", and its
 * ground stations, "hfdl_gs", which are devices of the phy but not aircraft), the FLARM band
 * ("adsl", "ogn", "flarm") and satellite ACARS ("satcom": Inmarsat Aero, Iridium). Their contracts
 * are the app's docs. Records that name an aircraft by its registration only (ACARS, Iridium) go
 * on its ICAO device through a bounded run-time registration -> ICAO map learned from records that
 * carry both (VDL2, Aero, HFDL), after a pairing check (the N-number rule, and Kismet's ICAO
 * database both ways: by address, and by registration through an index read at start-up); else on
 * a registration device. An HFDL aircraft known by link id alone starts afresh when heard again
 * after adsb_ext_hfdl_link_expiry: the link id may be another logon's.
 *
 * It is not a phy of its own: Kismet keys a device by its phy's name and its MAC address, so a
 * phy of its own would make a second device of an aircraft that is heard on 1090 MHz too. An
 * ICAO address is keyed through phy_adsb's own icao_to_mac(), the same device whichever way it is
 * heard; any other kind of address (a UAT self-assigned or TIS-B track file address, say) gets a
 * MAC namespace of its own (adsb_ext_records.h), and is never looked up in the ICAO database.
 * Each aircraft gets an "adsb.ext" record: the links it was heard on (heard via: 1090, UAT,
 * TIS-B, ADS-R, ...), its address and namespace, and per link what it said (adsb.ext.uat). The
 * phy's own 1090 MHz devices are tagged "heard via 1090".
 *
 * A position the aircraft broadcasts itself (UAT, ADS-L, OGN) is the device's, as phy_adsb does with a 1090
 * MHz one: on Kismets whose phy_adsb puts an aircraft's position in the device's reported
 * location (UCD_UPDATE_REPORTED_LOCATION), there, and the device's location stays empty; else in
 * its location. The receiver's GPS never goes on an aircraft this extension updates (on R1,
 * phy_adsb itself puts it in the location of the 1090 MHz aircraft it makes; that is the base's). A position a ground station relays (TIS-B, ADS-R) is taken only
 * when the aircraft has given no position directly (1090 MHz, UAT) for 10 s; an aircraft heard
 * directly without one (Mode S replies, identification only) takes it. A DF18 frame of a ground
 * station on 1090 MHz is tagged TIS-B or ADS-R, not 1090. A position from a datalink message
 * (VDL2 XID, ADS-C, HFDL performance data) never moves the device: it goes to a timestamped
 * sub-record, adsb.ext.datalink_position. The other links never put the receiver's GPS on an
 * aircraft. Of their records only the fields their contracts keep are kept, and logged: the
 * packet's JSON is cut down to them (a refused record to {"refused": why}) before Kismet's
 * kismetdb logger sees it, without a registration whose pair with the ICAO address did not pass
 * the pairing check.
 *
 * phy_adsb owns the extension (a member it makes in its constructor); the extension has a packet
 * chain handler of its own, after phy_adsb's, and leaves phy_adsb's handling of its own JSON
 * types as it is. This header is included by phy_adsb.h, so it declares nothing but the class:
 * everything else is in phy_adsb_ext.cc.
 *
 * Receive only, like all of Kismet. */

#include <memory>

class kis_adsb_phy;
class kis_adsb_ext_state;

class kis_adsb_ext {
public:
    kis_adsb_ext(kis_adsb_phy *phy);
    ~kis_adsb_ext();

    kis_adsb_ext(const kis_adsb_ext&) = delete;
    kis_adsb_ext& operator=(const kis_adsb_ext&) = delete;

private:
    // Everything the extension does and keeps (phy_adsb_ext.cc). The constructor, which as
    // kis_adsb_phy's friend can, hands it what of the phy's own it needs: icao_to_mac(), the ICAO
    // database, the adsb.device field and the manufacturer.
    std::unique_ptr<kis_adsb_ext_state> st;
};

#endif
