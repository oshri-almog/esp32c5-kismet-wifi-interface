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

#ifndef __ITS_DECODE_H__
#define __ITS_DECODE_H__

/* ITS-G5 frame decoder: V2X, as IEEE 802.11p sends it at 5.9 GHz, for the ITSG5 phy
 * (phy_itsg5.cc).
 *
 * An ITS-G5 frame is an 802.11 data frame outside any BSS (OCB: no ToDS or FromDS, the
 * wildcard BSSID) holding LLC/SNAP with the GeoNetworking ethertype 0x8947 -- or the ethertype
 * alone right after the MAC header (EtherType Protocol Discrimination, EPD: ETSI EN 303 797
 * clause 4.5 keeps LLC/SNAP for 802.11p-format PPDUs and gives EPD to the NGV-format ones, while
 * IEEE 802.11-2024 Annex E.2.3 and E.2.4 ask for EPD on every 5.9 GHz MSDU) -- then
 * GeoNetworking (ETSI EN 302 636-4-1) -- a basic header, then, for a signed packet, the
 * IEEE 1609.2 / ETSI TS 103 097 envelope around the rest -- a common header, an extended
 * header with the sender's position vector, BTP (EN 302 636-5-1), and the ITS message, in
 * ASN.1 UPER: a CAM (EN 302 637-2), DENM (EN 302 637-3), SPATEM, MAPEM...
 *
 * its_decode() decodes the byte-aligned part, as far as the frame allows: who sent it (the
 * 802.11 transmitter, the GeoNetworking address and the ITS station ID), from where, of what
 * kind, signed or not and by which certificate, and which message it carries.
 * its_decode_cam() and its_decode_denm() decode the parts of a CAM and a DENM that say what
 * the station is and does, and why a DENM was sent. its_ngv_signature() tells an 802.11bd (NGV)
 * PPDU in a frame an 802.11p receiver delivered with a bad FCS (see the end of this file).
 *
 * Plain C99, with no Kismet include, no allocation and no state, so that it compiles as C or
 * C++ and is tested on its own (tests/c/test_its_decode.c). The frames come off the air:
 * every read is checked against the end of the frame, and a frame that is cut short or
 * malformed only stops the decoding where it goes wrong, with what came before it kept.
 *
 * The byte-aligned decoder and the CAM's bit reader are derived from its_parse.c in
 * esp32-c5-its-rx, the ITS-G5 receiver firmware by the author of this repository; the DENM
 * decoder from decode_denm() in its web service, its_web.py.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The common header's next header */
#define ITS_NH_ANY      0
#define ITS_NH_BTP_A    1
#define ITS_NH_BTP_B    2
#define ITS_NH_IPV6     3

/* The common header's header type and subtype, HT << 4 | HST */
#define ITS_HT_BEACON           0x10
#define ITS_HT_GUC              0x20
#define ITS_HT_GAC_CIRCLE       0x30
#define ITS_HT_GAC_RECT         0x31
#define ITS_HT_GAC_ELLIPSE      0x32
#define ITS_HT_GBC_CIRCLE       0x40
#define ITS_HT_GBC_RECT         0x41
#define ITS_HT_GBC_ELLIPSE      0x42
#define ITS_HT_SHB              0x50
#define ITS_HT_TSB              0x51
#define ITS_HT_LS_REQUEST       0x60
#define ITS_HT_LS_REPLY         0x61

/* BTP destination ports (ETSI TS 103 248) */
#define ITS_PORT_CAM        2001
#define ITS_PORT_DENM       2002
#define ITS_PORT_MAPEM      2003
#define ITS_PORT_SPATEM     2004
#define ITS_PORT_SAEM       2005
#define ITS_PORT_IVIM       2006
#define ITS_PORT_SREM       2007
#define ITS_PORT_SSEM       2008
#define ITS_PORT_CPM        2009
#define ITS_PORT_EVCSN      2010
#define ITS_PORT_TPG        2011
#define ITS_PORT_EVRSR      2012
#define ITS_PORT_RTCMEM     2013
#define ITS_PORT_VAM        2018

/* The ITS PDU header's messageId (ETSI TS 102 894-2); ITS_MSG_NONE when there is no message,
 * or none that could be told */
#define ITS_MSG_NONE        0
#define ITS_MSG_DENM        1
#define ITS_MSG_CAM         2
#define ITS_MSG_POIM        3
#define ITS_MSG_SPATEM      4
#define ITS_MSG_MAPEM       5
#define ITS_MSG_IVIM        6
#define ITS_MSG_EVRSR       7
#define ITS_MSG_TISTPG      8
#define ITS_MSG_SREM        9
#define ITS_MSG_SSEM        10
#define ITS_MSG_EVCSN       11
#define ITS_MSG_SAEM        12
#define ITS_MSG_RTCMEM      13
#define ITS_MSG_CPM         14
#define ITS_MSG_IMZM        15
#define ITS_MSG_VAM         16
#define ITS_MSG_DSM         17
#define ITS_MSG_PCIM        18
#define ITS_MSG_PCVM        19
#define ITS_MSG_MCM         20
#define ITS_MSG_PAM         21
#define ITS_MSG_LAST        21

/* Station types (ETSI TS 102 894-2 StationType; the GeoNetworking address has the same,
 * in 5 bits) */
#define ITS_ST_UNKNOWN          0
#define ITS_ST_PEDESTRIAN       1
#define ITS_ST_CYCLIST          2
#define ITS_ST_MOPED            3
#define ITS_ST_MOTORCYCLE       4
#define ITS_ST_PASSENGER_CAR    5
#define ITS_ST_BUS              6
#define ITS_ST_LIGHT_TRUCK      7
#define ITS_ST_HEAVY_TRUCK      8
#define ITS_ST_TRAILER          9
#define ITS_ST_SPECIAL_VEHICLE  10
#define ITS_ST_TRAM             11
#define ITS_ST_LIGHT_VRU_VEHICLE 12
#define ITS_ST_ANIMAL           13
#define ITS_ST_AGRICULTURAL     14
#define ITS_ST_RSU              15

/* Who signed a secured packet (its IEEE 1609.2 SignerIdentifier) */
#define ITS_SIGNER_NONE         0       /* not signed, or not decoded */
#define ITS_SIGNER_DIGEST       1       /* the HashedId8 of the signing certificate */
#define ITS_SIGNER_CERTIFICATE  2       /* the certificate itself */
#define ITS_SIGNER_SELF         3

/* What its_decode() found, one bit for each part it decoded */
#define ITS_HAVE_COMMON         0x0001  /* the common header */
#define ITS_HAVE_POSITION       0x0002  /* the source position vector */
#define ITS_HAVE_SEQUENCE       0x0004  /* a sequence number (all but beacons and SHB) */
#define ITS_HAVE_AREA           0x0008  /* a GAC or GBC destination area */
#define ITS_HAVE_DCC            0x0010  /* an SHB's congestion control fields */
#define ITS_HAVE_BTP            0x0020  /* a BTP header */
#define ITS_HAVE_PDU_HEADER     0x0040  /* a plausible ITS PDU header: message and station ID */
#define ITS_HAVE_ITS_AID        0x0080  /* a signed packet's ITS-AID (PSID) */
#define ITS_HAVE_GEN_TIME       0x0100  /* a signed packet's generation time */
#define ITS_HAVE_SIGNER         0x0200  /* who signed it (signer); signer_id too, when known */
#define ITS_HAVE_SIGNER_ID      0x0400  /* signer_id: the HashedId8 of the signer's certificate */

/* How the GeoNetworking packet follows the 802.11 header (its_frame.framing) */
#define ITS_FRAMING_LLC_SNAP    1       /* LLC/SNAP for the ethertype: 802.11p, and NGV stations'
                                         * 802.11p-format (NON_NGV_10) PPDUs */
#define ITS_FRAMING_EPD         2       /* the ethertype alone (EPD), in any PPDU format */

/* "Unavailable" in the position vector's and the ITS messages' fields */
#define ITS_LATITUDE_UNAVAILABLE        900000001
#define ITS_LONGITUDE_UNAVAILABLE       1800000001
#define ITS_ALTITUDE_UNAVAILABLE        800001
#define ITS_HEADING_UNAVAILABLE         3601
#define ITS_SPEED_UNAVAILABLE           16383
#define ITS_LENGTH_UNAVAILABLE          1023
#define ITS_WIDTH_UNAVAILABLE           62
#define ITS_ACCELERATION_UNAVAILABLE    161
#define ITS_YAW_RATE_UNAVAILABLE        32767

/* One ITS-G5 frame, as its_decode() found it. The pointers point into the frame given to
 * it, and are good for as long as that is. */
struct its_frame {
    unsigned int have;              /* ITS_HAVE_*: which of the fields below hold something */

    /* 802.11 */
    uint8_t receiver[6];            /* address 1, the broadcast address for most */
    uint8_t transmitter[6];         /* address 2, the station heard (see forwarded) */
    uint8_t bssid[6];               /* address 3, the wildcard ff:ff:ff:ff:ff:ff outside a BSS */
    bool qos;                       /* a QoS data frame */
    uint16_t duration_id;           /* the Duration/ID field (octets 2-3, little-endian) as sent,
                                     * bit 15 included. An 802.11bd (NGV) station sends 2 in the
                                     * group-addressed frames of its 802.11p-format PPDUs
                                     * (IEEE 802.11-2024 31.2.1), an 802.11p station 0 (9.2.5,
                                     * with the TXOP limit of 0 that 10.23.2.9 gives it) */
    bool group_addressed;           /* address 1 is a group address (its I/G bit): broadcast or
                                     * multicast */
    uint8_t framing;                /* ITS_FRAMING_* */

    /* GeoNetworking basic header */
    uint8_t version;                /* 1 (0 before EN 302 636-4-1 V1.2.1) */
    uint8_t basic_next_header;      /* 1 the common header, 2 a secured packet */
    uint32_t lifetime_ms;           /* how long the packet may be kept and forwarded */
    uint8_t remaining_hops;         /* RHL */

    /* common header (ITS_HAVE_COMMON) */
    uint8_t next_header;            /* ITS_NH_* */
    uint8_t header_type;            /* ITS_HT_* */
    uint8_t traffic_class;
    bool mobile;                    /* the station says it moves; an RSU does not */
    uint16_t payload_length;        /* PL, what follows the extended header */
    uint8_t max_hops;               /* MHL */
    bool forwarded;                 /* RHL < MHL in a multi-hop packet (beacons and SHB
                                     * never are): forwarded at least once, so that unless
                                     * mid is the transmitter's own, its position vector,
                                     * station ID and signature are another station's */
    bool truncated;                 /* the frame ends before its headers say it should */

    /* extended header */
    uint16_t sequence_number;       /* ITS_HAVE_SEQUENCE */
    int32_t area_latitude;          /* ITS_HAVE_AREA: its centre, in 0.1 microdegrees */
    int32_t area_longitude;
    uint16_t area_a;                /* metres */
    uint16_t area_b;
    uint16_t area_angle;            /* degrees from north */
    uint8_t cbr_l0;                 /* ITS_HAVE_DCC: local channel busy ratio, in 1/255 */
    uint8_t cbr_l1;                 /* the highest a neighbour reported */
    uint8_t tx_power;               /* dBm */

    /* source position vector (ITS_HAVE_POSITION), the originator's */
    uint8_t gn_address[8];          /* M, station type, reserved, MID */
    bool manual;                    /* M: an address set by hand rather than made */
    uint8_t station_type;           /* ITS_ST_* */
    uint8_t mid[6];                 /* the address's MAC, normally the transmitter's own */
    uint32_t timestamp;             /* milliseconds of TAI since 2004, modulo 2^32 */
    int32_t latitude;               /* 0.1 microdegrees */
    int32_t longitude;
    bool position_accurate;         /* PAI */
    int16_t speed;                  /* 0.01 m/s, negative when backing up */
    uint16_t heading;               /* 0.1 degrees from north */

    /* IEEE 1609.2 envelope of a secured packet */
    bool secured;
    uint32_t its_aid;               /* ITS_HAVE_ITS_AID: the PSID, 36 CA, 37 DEN, ... */
    uint64_t generation_time;       /* ITS_HAVE_GEN_TIME: microseconds of TAI since 2004 */
    uint8_t signer;                 /* ITS_HAVE_SIGNER: ITS_SIGNER_* */
    uint8_t signer_id[8];           /* ITS_HAVE_SIGNER_ID: the certificate's HashedId8 */
    const uint8_t *certificate;     /* ITS_SIGNER_CERTIFICATE: the certificate (C-OER) */
    size_t certificate_len;

    /* BTP (ITS_HAVE_BTP) */
    uint16_t btp_port;              /* destination port */
    uint16_t btp_info;              /* BTP-A: the source port; BTP-B: destination port info */
    const uint8_t *pdu;             /* what follows BTP, the ITS message (UPER) */
    size_t pdu_len;

    /* ITS PDU header (ITS_HAVE_PDU_HEADER) */
    uint8_t protocol_version;
    uint8_t message_id;             /* ITS_MSG_* */
    uint32_t station_id;
};

/* Decodes frame, an 802.11 frame without FCS, into f. True when it is an ITS-G5 frame: an
 * unprotected 802.11 data or QoS data frame, not an A-MSDU, with GeoNetworking in it and a valid
 * GeoNetworking basic header (version 0 or 1, followed by a common header or a secured packet);
 * f->have then says how much more was decoded. False, with f cleared, otherwise.
 *
 * GeoNetworking follows the 802.11 header in LLC/SNAP, or with EPD (ITS_FRAMING_EPD) in the OCB
 * form alone: no ToDS or FromDS, address 3 the wildcard BSSID (IEEE 802.11-2024 11.18), and
 * not a non-QoS frame with the Order bit set (which says nothing certain of what follows). */
bool its_decode(const uint8_t *frame, size_t len, struct its_frame *f);

/* The kind of message f holds, ITS_MSG_*: the ITS PDU header's message ID when it has a
 * plausible one, otherwise what its BTP port is for, ITS_MSG_NONE when neither tells */
uint8_t its_message_type(const struct its_frame *f);

/* True for a latitude and longitude, in 0.1 microdegrees, that can be a station's: in range,
 * not "unavailable", and not 0, 0, which is what a station without a fix sends */
bool its_position_valid(int32_t latitude, int32_t longitude);

/* Names, for what a person reads: "CAM", "passengerCar", "GBC", "stationaryVehicle".
 * NULL for a value that has none. */
const char *its_message_name(uint8_t message_type);
const char *its_station_type_name(uint8_t station_type);
const char *its_header_type_name(uint8_t header_type);
const char *its_cause_name(uint8_t cause);

/* What its_decode_cam() decoded, one bit for each part */
#define ITS_CAM_BASIC       0x01    /* station type, reference position, altitude */
#define ITS_CAM_HF          0x02    /* heading, speed, drive direction, length, width,
                                     * longitudinal acceleration, curvature, yaw rate */
#define ITS_CAM_RSU         0x04    /* an RSU's high frequency container (nothing in it is
                                     * decoded, nor is anything after it) */
#define ITS_CAM_ACC_CTRL    0x08
#define ITS_CAM_LANE        0x10
#define ITS_CAM_STEERING    0x20
#define ITS_CAM_LAT_ACC     0x40
#define ITS_CAM_LF          0x80    /* vehicle role, exterior lights */

/* A CAM's fields, in ETSI's units, with their "unavailable" values (ITS_*_UNAVAILABLE) */
struct its_cam {
    uint8_t flags;                      /* ITS_CAM_*: which fields hold something */
    uint8_t protocol_version;           /* 1 or 2, the ITS PDU header's: see curvature */
    uint32_t station_id;
    uint16_t generation_delta_time;     /* milliseconds, modulo 65536 */
    uint8_t station_type;
    int32_t latitude;                   /* 0.1 microdegrees */
    int32_t longitude;
    int32_t altitude;                   /* centimetres */
    uint16_t heading;                   /* 0.1 degrees from north */
    uint16_t speed;                     /* 0.01 m/s */
    uint8_t drive_direction;            /* 0 forward, 1 backward, 2 unavailable */
    uint16_t vehicle_length;            /* decimetres */
    uint8_t vehicle_width;              /* decimetres */
    int16_t longitudinal_acceleration;  /* 0.1 m/s^2 */
    int16_t curvature;                  /* version 2: 1/m, times 10000 (unavailable 1023);
                                         * version 1: 1/m, times 30000 (unavailable 30001) */
    int16_t yaw_rate;                   /* degrees/s, times 100 */
    uint8_t acceleration_control;       /* bit n = AccelerationControl bit n */
    int8_t lane_position;
    int16_t steering_wheel_angle;       /* 1.5 degrees */
    int16_t lateral_acceleration;       /* 0.1 m/s^2 */
    uint8_t vehicle_role;
    uint8_t exterior_lights;            /* bit n = ExteriorLights bit n */
};

/* Decodes the CAM in pdu (f->pdu of a CAM of protocol version 1 or 2, EN 302 637-2 V1.3 or
 * V1.4) into cam. Of what is decoded here, the two differ in the curvature alone, which takes 16
 * bits in version 1 (TS 102 894-2 V1.2.1, -30000..30001) and 11 in version 2 (V1.3.1,
 * -1023..1023): what follows it, the low frequency container among it, is read at its own place
 * in either. False when it is no such CAM, or ends before the end of its basic container. */
bool its_decode_cam(const uint8_t *pdu, size_t len, struct its_cam *cam);

/* What its_decode_denm() decoded */
#define ITS_DENM_MANAGEMENT 0x01        /* the management container */
#define ITS_DENM_SITUATION  0x02        /* the situation container's cause */
#define ITS_DENM_LINKED     0x04        /* a linked cause */

/* A DENM's management container and cause, in ETSI's units */
struct its_denm {
    uint8_t flags;                      /* ITS_DENM_* */
    uint32_t station_id;                /* who sent this DENM */
    uint32_t originating_station_id;    /* the action ID: who raised the event */
    uint16_t sequence_number;
    uint64_t detection_time;            /* milliseconds of TAI since 2004 */
    uint64_t reference_time;
    uint8_t termination;                /* 0 none, 1 a cancellation, 2 a negation */
    int32_t latitude;                   /* the event's position, 0.1 microdegrees */
    int32_t longitude;
    int32_t altitude;                   /* centimetres */
    uint32_t validity_duration;         /* seconds */
    uint8_t station_type;               /* the originator's */
    uint8_t information_quality;        /* 0 unavailable, 1 lowest .. 7 highest */
    uint8_t cause;                      /* ITS_DENM_SITUATION: the cause code */
    uint8_t sub_cause;
    uint8_t linked_cause;               /* ITS_DENM_LINKED */
    uint8_t linked_sub_cause;
};

/* Decodes the DENM in pdu (f->pdu of a DENM, protocol version 1 or 2) into denm. False when
 * it is no DENM, or ends before the end of its management container. */
bool its_decode_denm(const uint8_t *pdu, size_t len, struct its_denm *denm);

/* ------------------------------------------------------------------------------------------
 * 802.11bd (NGV) PPDUs, as an 802.11p receiver hears them
 *
 * An NGV PPDU (IEEE 802.11-2024 clause 32) starts with the legacy preamble of an 802.11p one: its
 * L-SIG gives 3 Mb/s and a LENGTH that is a multiple of 3 (32.3.8.5), so that an 802.11p receiver
 * takes the rest of the PPDU for that frame. The three symbols after the L-SIG -- the RL-SIG, the
 * NGV-SIG and the RNGV-SIG (32.3.8.6 to 32.3.8.8) -- are coded and modulated as 3 Mb/s data
 * symbols are, and each ends its convolutional code where it started, so the receiver decodes them
 * as its frame's SERVICE field and first 7 octets, through a descrambler that the L-SIG's own
 * first bits set. Those 7 octets therefore follow from the LENGTH and the NGV-SIG alone; the rest
 * of the frame is the NGV part, which it cannot decode, and its FCS fails. The ESP32-C5 is such a
 * receiver: it has no NGV receive path at all.
 *
 * its_ngv_signature() checks those 7 octets: the L-SIG's last octet (LENGTH bit 11, parity and
 * tail), the RNGV-SIG equal to the NGV-SIG (all 24 bits when strict; the first 16 otherwise,
 * since the last octet is the first that noise breaks), and a valid NGV-SIG: its CRC and tail,
 * PHY version 0, a combination of fields that is a mode of clause 32 (not a reserved NGV-SIG,
 * 32.3.14), and a LENGTH that fits it: the exact length of an NGV ranging NDP (32.3.16), or room
 * for at least one data symbol after the NGV-LTFs and the midambles (32.3.9.9, and the receiver's
 * symbol counts in 32.3.14) -- in a PPDU that a transmitter following clause 32 can send: the
 * LENGTH its TXTIME gives (32-42, 32-8), and B11 what the LDPC encoding of that many symbols gives
 * (21.3.10.5.4). At most about 1 random frame in 2^40 passes (2^48 strict). The sender's
 * address is in the part an 802.11p receiver cannot decode: a match says that an NGV PPDU was
 * there, and what its NGV-SIG said, never who sent it.
 *
 * Plain C, no allocation, constant tables only; bit-exact with ngv_signature() and rx_plan() of the
 * NGV test tools this repository's tests were made with (MIT). */

#define ITS_NGV_LTF_2X          0       /* NGV-LTF-2x */
#define ITS_NGV_LTF_1X          1       /* NGV-LTF-1x */
#define ITS_NGV_LTF_2X_REP      2       /* NGV-LTF-2x with repetition: 10 MHz, NGV-MCS 15, 1 SS */

/* An NGV-SIG (IEEE 802.11-2024 Table 32-10), and what the LENGTH says of the PPDU */
struct its_ngv_sig {
    uint32_t sig;                       /* the NGV-SIG's 24 bits, B0 in bit 0 */
    uint8_t phy_version;                /* B0-B1: 0 in any match */
    uint8_t bw_mhz;                     /* B2: 10 or 20 */
    uint8_t mcs;                        /* B3-B6: NGV-MCS 0-8 or 15 at 10 MHz, 0-9 or 15 at 20 */
    uint8_t nss;                        /* B7 + 1: spatial streams */
    uint8_t midamble_code;              /* B8-B9 */
    uint8_t midamble;                   /* data symbols between midambles: 4, 8, 16 (0 for code 3) */
    uint8_t ltf;                        /* ITS_NGV_LTF_* */
    uint8_t b10;                        /* B10: the LTF format bit (1x), reserved (1) with 2x-rep */
    uint8_t ldpc_extra;                 /* B11: the LDPC extra OFDM symbol */
    uint8_t ltf_rep;                    /* B12: NGV-LTF repetition (an NGV ranging NDP's) */
    uint8_t b13;                        /* B13: reserved, 1 */
    uint8_t n_ltf;                      /* NGV-LTF symbols, nss x (ltf_rep + 1) (Table 32-11) */
    bool crc_ok;                        /* B14-B17 is the CRC of B0-B13 */
    bool tail_ok;                       /* B18-B23 are 0 */
    bool reserved;                      /* not a mode of clause 32 (32.3.14) */
    bool filtered;                      /* a PHY version other than 0 */
    bool valid;                         /* crc_ok and tail_ok, neither reserved nor filtered */

    /* Set by its_ngv_signature() alone */
    bool ndp;                           /* an NGV ranging NDP: no data field */
    uint16_t l_length;                  /* the L-SIG LENGTH, octets */
    uint16_t n_sym;                     /* data symbols (0 for an NDP) */
    uint16_t n_sym_init;                /* n_sym less the LDPC extra symbol */
    uint16_t n_ma;                      /* midambles */
    uint32_t txtime_us;                 /* the PPDU's length: (l_length + 3) / 3 x 8 + 40 us */
    bool octet6_ok;                     /* the RNGV-SIG's last octet equals the NGV-SIG's too */
};

/* Whether a frame an 802.11p receiver delivered with a bad FCS is an NGV PPDU (see above).
 * psdu holds the avail octets delivered, of the length (the L-SIG LENGTH, FCS octets included)
 * the frame had: avail is less when the FCS octets, or more, were not kept. rate_500kbps is the
 * rate the receiver reported in 500 kb/s, 6 for 3 Mb/s at 10 MHz; 0 when unknown. strict: the
 * RNGV-SIG's last octet must match too. True, with out filled, for a match; false, with out
 * cleared, for none, a NULL psdu, a known rate other than 3 Mb/s, avail < 7 or above length, or a
 * length below 7, above 4095 or not a multiple of 3. */
bool its_ngv_signature(const uint8_t *psdu, size_t avail, size_t length, unsigned int rate_500kbps,
        bool strict, struct its_ngv_sig *out);

/* Decodes an NGV-SIG's 24 bits (B0 in bit 0) into out's fields from sig to valid, whatever they
 * hold; the rest are left 0. Returns out->valid. */
bool its_ngv_parse_sig(uint32_t sig, struct its_ngv_sig *out);

/* The L-SIG LENGTH to try for a frame of avail octets that failed its FCS: avail itself when
 * fcs_included (the receiver kept the 4 FCS octets), avail + 4 when not -- or the other one,
 * with *alternate set, for a receiver that delivers its frames the other way. They differ by
 * 4, so at most one of them can be a multiple of 3: no frame is tried twice. 0 when avail < 7 or
 * neither is a LENGTH from 7 to 4095 that is a multiple of 3. alternate may be NULL. */
size_t its_ngv_length(size_t avail, bool fcs_included, bool *alternate);

/* "2x", "1x" or "2x-rep" for an ITS_NGV_LTF_* value; NULL for another */
const char *its_ngv_ltf_name(uint8_t ltf);

#ifdef __cplusplus
}
#endif

#endif
