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
 * Mode S: so far UAT 978 MHz, "uat978" JSON records that the Android app's UAT decoder sends over
 * an rtladsb source (its contract is the app's docs, "the uat978 JSON contract"); later FLARM,
 * OGN, ADS-L, VDL2, ACARS, HFDL and SATCOM, each one more row of the type table in
 * phy_adsb_ext.cc and a parser, with no new hook in phy_adsb.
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
 * A position the aircraft broadcasts itself (UAT) is the device's, as phy_adsb does with a 1090
 * MHz one: on Kismets whose phy_adsb puts an aircraft's position in the device's reported
 * location (UCD_UPDATE_REPORTED_LOCATION), there; else in its location, and the receiver's GPS
 * never goes on the aircraft. A position a ground station relays (TIS-B, ADS-R) is taken only
 * when the aircraft has given no position directly (1090 MHz, UAT) for 10 s; an aircraft heard
 * directly without one (Mode S replies, identification only) takes it. A DF18 frame of a ground
 * station on 1090 MHz is tagged TIS-B or ADS-R, not 1090.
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
