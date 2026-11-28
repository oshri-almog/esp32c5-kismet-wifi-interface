// SPDX-License-Identifier: GPL-2.0-or-later
/* Offline tests for kismet/its_decode.c, the ITS-G5 decoder of the ITSG5 Kismet phy: the
 * 802.11 frames it takes and the ones it leaves, every GeoNetworking header type and what is in
 * it, forwarded and cut-short packets, which ITS PDU headers it believes, signed packets (the
 * IEEE 1609.2 envelope, digest, certificate and self signers, a certificate's HashedId8 in every
 * form of its signature), CAMs and DENMs field by field, the names, and that no frame, cut at any
 * byte or with bytes changed at random, makes it read outside the frame. For 802.11bd (NGV): the
 * EPD framing of NGV frames, the Duration/ID and group address fields, and the NGV signature of
 * frames an 802.11p receiver delivers for NGV PPDUs -- the 16 frames the NGV test tools' receiver
 * model delivered (tools/rf-testgen/vectors/ngv/ngv_as_11p.pcap, MIT), every class of NGV-SIG that
 * is no NGV PPDU's, every bit flip of the 16, and how many NGV-SIGs fit each L-SIG LENGTH, against
 * the counts of the tools' own ngv_signature() (tools/rf-testgen/ngv/ngv/ngv_as_11p.py).
 *
 *     tests/c/run_its.sh [--dump] [CAPTURE.pcap ...]
 *
 * The frames are three that the author's esp32-c5-its receiver tests with (its Kotlin
 * ItsParserTest: an unsigned CAM and DENM, and a CAM signed by vanetza), with the values tshark
 * decodes in them, and frames built here, field by field. Given pcap files (radiotap, link type
 * 127 or the board's 147, or bare 802.11, 105), it also runs every frame in them through the cut
 * and changed-byte checks, prints how many of each kind it found (a frame whose radiotap Flags
 * say its FCS is bad is tried as an NGV PPDU instead), and with --dump a line for each frame,
 * tab-separated, to compare with what tshark makes of the same file.
 *
 * Each check prints PASS or FAIL; the run ends with ALL OK and exit status 0, or "<n> FAILED"
 * and 1. */

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../kismet/its_decode.h"

static int failures;

static void check(bool ok, const char *fmt, ...) {
    va_list ap;

    printf(ok ? "PASS " : "FAIL ");
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
    if (!ok)
        failures++;
}

static size_t unhex(const char *hex, uint8_t *out, size_t max) {
    size_t n = 0;
    unsigned int v;

    while (hex[0] != '\0' && hex[1] != '\0' && n < max && sscanf(hex, "%2x", &v) == 1) {
        out[n++] = (uint8_t) v;
        hex += 2;
    }
    return n;
}

static bool same_hex(const uint8_t *p, size_t n, const char *hex) {
    uint8_t want[64];

    return unhex(hex, want, sizeof(want)) == n && memcmp(p, want, n) == 0;
}

/* --------------------------------------------------------------------------------------------
 * The author's three test frames (esp32-c5-its-android its-net ItsParserTest.kt), which tshark
 * decodes as: an unsigned CAM, SHB, BTP-B 2001; an unsigned DENM, GBC, BTP-B 2002; a CAM signed
 * with a certificate, QoS data. */

static const char *cam_unsecured_hex =
    "08000000ffffffffffff021a2b3c4d5effffffffffffc0abaaaa0300000089471100050120500280002f0100"
    "1400021a2b3c4d5e425b1988131fd40814bb4810856d0384333fa00007d1000002020012d687198840591897a"
    "11000a3420258190708318f9e00384122b68402c08a8333ffe1fffa010000";

static const char *denm_unsecured_hex =
    "08000000ffffffffffff021a2b3c4d5effffffffffffd0abaaaa0300000089471100050a2040818000340a0000"
    "0000001400021a2b3c4d5e425b19ec131fd40814bb481080000384131fd40814bb481003e800000000000007d2"
    "000002010012d687c700096b43800094e84b633d853a12d8cf648c4bd0880051a1012c0c838418c7cf8000781412f0000000";

static const char *cam_secured_hex =
    "88000000fffffffffffffe384ce0b890ffffffffffff30122300aaaa030000008947120005010381004003805620"
    "500280003201001400fe384ce0b890bf6b33441f45284006640c7081ae03bd0000a00007d1000002024ce0b890357"
    "1005a9d4225ee35bbfc824a2446d835a354583be121008302968aaf33f081fe9a103fa01419804001240001c80bbac"
    "916ae8101018003008056dfd6d627a362dc108300000000001ddff7b58400a8010280012481040301000080012581"
    "050401901a258080820427bb27c998c1eca2b10e7107980244518b3c50a3a327b5b190d090f1451f3d808083c2f3ca"
    "ebc7fa35945c030a5ae01a417adf6dffd541ccd2d92bfeb63dc15689cbd6b8e32bd5e866d9faa2fe5595e2dbb9be3e9"
    "65a7094258b4a249dfb758a078082f44cc3c3b10cf77cd90c40fee73040ad0bb4f834558137a6968178e0530906f74f"
    "14434688296e22febb6f8e21ad517eb0819a39f2aad33751f3abdedd69feaf";

static uint8_t cam_unsecured[512], denm_unsecured[512], cam_secured[1024];
static size_t cam_unsecured_len, denm_unsecured_len, cam_secured_len;

static void test_cam_unsecured(void) {
    struct its_frame f;
    struct its_cam cam;
    bool ok = its_decode(cam_unsecured, cam_unsecured_len, &f);

    check(ok, "unsigned CAM: an ITS-G5 frame");
    check(same_hex(f.transmitter, 6, "021a2b3c4d5e") && same_hex(f.receiver, 6, "ffffffffffff") &&
            same_hex(f.bssid, 6, "ffffffffffff") && !f.qos,
            "unsigned CAM: 802.11 addresses, not QoS");
    check(f.version == 1 && f.basic_next_header == 1 && f.lifetime_ms == 1000 &&
            f.remaining_hops == 1 && !f.secured,
            "unsigned CAM: basic header (version 1, lifetime 1 s, RHL 1), not secured");
    check((f.have & ITS_HAVE_COMMON) && f.next_header == ITS_NH_BTP_B &&
            f.header_type == ITS_HT_SHB && f.traffic_class == 2 && f.mobile &&
            f.payload_length == 47 && f.max_hops == 1 && !f.forwarded && !f.truncated,
            "unsigned CAM: common header (BTP-B, SHB, TC 2, mobile, PL 47, MHL 1)");
    check((f.have & ITS_HAVE_POSITION) && !(f.have & ITS_HAVE_SEQUENCE) &&
            same_hex(f.gn_address, 8, "1400021a2b3c4d5e") && !f.manual &&
            f.station_type == ITS_ST_PASSENGER_CAR && same_hex(f.mid, 6, "021a2b3c4d5e") &&
            f.timestamp == 1113266568u && f.latitude == 320853000 && f.longitude == 347818000 &&
            f.position_accurate && f.speed == 1389 && f.heading == 900,
            "unsigned CAM: source position vector (as tshark: 32.0853, 34.7818, 13.89 m/s, 90.0)");
    check((f.have & ITS_HAVE_DCC) && f.cbr_l0 == 51 && f.cbr_l1 == 63 && f.tx_power == 20,
            "unsigned CAM: SHB congestion control (CBR 51 and 63, 20 dBm)");
    check((f.have & ITS_HAVE_BTP) && f.btp_port == ITS_PORT_CAM && f.btp_info == 0 &&
            f.pdu == cam_unsecured + 76 && f.pdu_len == 43,
            "unsigned CAM: BTP-B to 2001, a 43-byte PDU");
    check((f.have & ITS_HAVE_PDU_HEADER) && f.protocol_version == 2 &&
            f.message_id == ITS_MSG_CAM && f.station_id == 1234567 &&
            its_message_type(&f) == ITS_MSG_CAM,
            "unsigned CAM: ITS PDU header (version 2, CAM, station 1234567)");
    check(!(f.have & (ITS_HAVE_ITS_AID | ITS_HAVE_SIGNER | ITS_HAVE_SIGNER_ID)) &&
            f.signer == ITS_SIGNER_NONE, "unsigned CAM: no signer");

    ok = its_decode_cam(f.pdu, f.pdu_len, &cam);
    check(ok && cam.flags == (ITS_CAM_BASIC | ITS_CAM_HF | ITS_CAM_LF),
            "unsigned CAM: basic, high and low frequency containers (flags 0x%02x)", cam.flags);
    check(cam.station_id == 1234567 && cam.generation_delta_time == 6536 &&
            cam.station_type == ITS_ST_PASSENGER_CAR && cam.latitude == 320853000 &&
            cam.longitude == 347818000 && cam.altitude == 1500,
            "unsigned CAM: basic container (passengerCar, 32.0853, 34.7818, 15.00 m)");
    check(cam.heading == 900 && cam.speed == 1389 && cam.drive_direction == 0 &&
            cam.vehicle_length == 45 && cam.vehicle_width == 18 &&
            cam.longitudinal_acceleration == 0 && cam.curvature == 0 && cam.yaw_rate == 0,
            "unsigned CAM: high frequency (90.0, 13.89 m/s, forward, 4.5 x 1.8 m)");
    check(cam.vehicle_role == 0 && cam.exterior_lights == 0x01,
            "unsigned CAM: low frequency (default role, low beam on)");
}

static void test_denm_unsecured(void) {
    struct its_frame f;
    struct its_denm denm;
    bool ok = its_decode(denm_unsecured, denm_unsecured_len, &f);

    check(ok && same_hex(f.transmitter, 6, "021a2b3c4d5e") && !f.secured,
            "unsigned DENM: an ITS-G5 frame, not secured");
    check(f.remaining_hops == 10 && f.header_type == ITS_HT_GBC_CIRCLE &&
            f.traffic_class == 129 && f.mobile && f.payload_length == 52 && f.max_hops == 10 &&
            !f.forwarded && !f.truncated,
            "unsigned DENM: GBC circle, TC 129, RHL = MHL 10, PL 52");
    check((f.have & ITS_HAVE_SEQUENCE) && f.sequence_number == 0 &&
            (f.have & ITS_HAVE_POSITION) && f.station_type == ITS_ST_PASSENGER_CAR &&
            f.timestamp == 1113266668u && f.latitude == 320853000 &&
            f.longitude == 347818000 && f.speed == 0 && f.heading == 900,
            "unsigned DENM: sequence number and source position vector");
    check((f.have & ITS_HAVE_AREA) && f.area_latitude == 320853000 &&
            f.area_longitude == 347818000 && f.area_a == 1000 && f.area_b == 0 &&
            f.area_angle == 0 && !(f.have & ITS_HAVE_DCC),
            "unsigned DENM: the circle (32.0853, 34.7818, 1000 m)");
    check(f.btp_port == ITS_PORT_DENM && (f.have & ITS_HAVE_PDU_HEADER) &&
            f.message_id == ITS_MSG_DENM && f.station_id == 1234567 &&
            its_message_type(&f) == ITS_MSG_DENM,
            "unsigned DENM: BTP-B 2002, DENM from station 1234567");

    ok = its_decode_denm(f.pdu, f.pdu_len, &denm);
    check(ok && denm.flags == (ITS_DENM_MANAGEMENT | ITS_DENM_SITUATION),
            "unsigned DENM: management and situation (flags 0x%02x)", denm.flags);
    check(denm.station_id == 1234567 && denm.originating_station_id == 1234567 &&
            denm.sequence_number == 1 && denm.detection_time == 718372805100ULL &&
            denm.reference_time == 718372805100ULL && denm.termination == 0,
            "unsigned DENM: action ID 1234567/1, detected 718372805100");
    check(denm.latitude == 320853000 && denm.longitude == 347818000 && denm.altitude == 1500 &&
            denm.validity_duration == 30 && denm.station_type == ITS_ST_PASSENGER_CAR,
            "unsigned DENM: event position, valid 30 s, from a passengerCar");
    check(denm.information_quality == 1 && denm.cause == 94 && denm.sub_cause == 0 &&
            strcmp(its_cause_name(denm.cause), "stationaryVehicle") == 0,
            "unsigned DENM: stationaryVehicle (94/0), quality 1");
}

static void test_cam_secured(void) {
    struct its_frame f;
    struct its_cam cam;
    bool ok = its_decode(cam_secured, cam_secured_len, &f);

    check(ok && f.qos && same_hex(f.transmitter, 6, "fe384ce0b890"),
            "signed CAM: an ITS-G5 QoS data frame from fe:38:4c:e0:b8:90");
    check(f.basic_next_header == 2 && f.secured && f.remaining_hops == 1,
            "signed CAM: a secured packet");
    check((f.have & ITS_HAVE_ITS_AID) && f.its_aid == 36 && (f.have & ITS_HAVE_GEN_TIME) &&
            f.generation_time == 501427680646830ULL,
            "signed CAM: ITS-AID 36, generated 501427680646830");
    check((f.have & ITS_HAVE_SIGNER) && f.signer == ITS_SIGNER_CERTIFICATE &&
            f.certificate != NULL && f.certificate[0] == 0x80 && f.certificate[1] == 0x03 &&
            f.certificate > cam_secured && f.certificate + f.certificate_len + 66 ==
                cam_secured + cam_secured_len,
            "signed CAM: signed with a certificate, which ends at the packet's signature");
    /* its_cert.py's HashedId8 of it: vanetza makes the MAC and the station ID of the same hash,
     * so its last 5 and 4 bytes are those */
    check((f.have & ITS_HAVE_SIGNER_ID) && same_hex(f.signer_id, 8, "127cff384ce0b890"),
            "signed CAM: the certificate's HashedId8 is 127cff384ce0b890");
    check((f.have & ITS_HAVE_COMMON) && f.header_type == ITS_HT_SHB && f.mobile &&
            f.payload_length == 50 && f.max_hops == 1 && !f.truncated,
            "signed CAM: common header inside the envelope (SHB, PL 50)");
    check((f.have & ITS_HAVE_POSITION) && f.station_type == ITS_ST_PASSENGER_CAR &&
            same_hex(f.mid, 6, "fe384ce0b890") && f.latitude == 524625984 &&
            f.longitude == 107220080 && f.speed == 430 && f.heading == 957,
            "signed CAM: source position vector (52.4625984, 10.7220080, 4.30 m/s, 95.7)");
    check((f.have & ITS_HAVE_PDU_HEADER) && f.btp_port == ITS_PORT_CAM &&
            f.message_id == ITS_MSG_CAM && f.station_id == 1289795728u,
            "signed CAM: station 1289795728 (0x4ce0b890)");

    ok = its_decode_cam(f.pdu, f.pdu_len, &cam);
    check(ok && (cam.flags & ITS_CAM_BASIC) && (cam.flags & ITS_CAM_HF) &&
            cam.station_type == ITS_ST_PASSENGER_CAR && cam.latitude == 524625967 &&
            cam.longitude == 107220452 && cam.altitude == 9850,
            "signed CAM: basic container (52.4625967, 10.7220452, 98.50 m)");
    check(cam.heading == 958 && cam.speed == 513 && cam.vehicle_length == 42 &&
            cam.vehicle_width == 18 && (cam.flags & ITS_CAM_ACC_CTRL),
            "signed CAM: high frequency (95.8, 5.13 m/s, 4.2 x 1.8 m, acceleration control)");
}

/* --------------------------------------------------------------------------------------------
 * Frames built here */

static const uint8_t mac_a[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 };
static const uint8_t mac_b[6] = { 0x06, 0xaa, 0xbb, 0xcc, 0xdd, 0xee };

struct buf {
    uint8_t b[4096];
    size_t len;
};

static void put(struct buf *w, const void *p, size_t n) {
    memcpy(w->b + w->len, p, n);
    w->len += n;
}

static void put8(struct buf *w, unsigned int v) {
    w->b[w->len++] = (uint8_t) v;
}

static void put16(struct buf *w, unsigned int v) {
    put8(w, v >> 8);
    put8(w, v);
}

static void put32(struct buf *w, uint32_t v) {
    put16(w, v >> 16);
    put16(w, v & 0xffff);
}

static void fill(struct buf *w, unsigned int v, size_t n) {
    memset(w->b + w->len, (int) v, n);
    w->len += n;
}

/* An 802.11 header from ta with frame control fc0 fc1 (QoS control, HT control and address 4
 * as they say), and LLC/SNAP for GeoNetworking */
static void wlan(struct buf *w, uint8_t fc0, uint8_t fc1, const uint8_t ta[6]) {
    static const uint8_t snap[8] = { 0xaa, 0xaa, 0x03, 0x00, 0x00, 0x00, 0x89, 0x47 };

    w->len = 0;
    put8(w, fc0);
    put8(w, fc1);
    put16(w, 0);
    fill(w, 0xff, 6);
    put(w, ta, 6);
    fill(w, 0xff, 6);
    put16(w, 0x1230);
    if ((fc1 & 0x03) == 0x03)
        put(w, mac_b, 6);
    if (fc0 & 0x80) {
        put16(w, 0x0300);
        if (fc1 & 0x80)
            put32(w, 0);
    }
    put(w, snap, 8);
}

/* A long position vector: station type st, MID mid, at 48.1, 11.5, 12.34 m/s, 123.4 degrees */
static void position(struct buf *w, uint8_t st, const uint8_t mid[6]) {
    put8(w, (unsigned int) (st & 0x1f) << 2);
    put8(w, 0);
    put(w, mid, 6);
    put32(w, 123456789);
    put32(w, 481000000);
    put32(w, 115000000);
    put16(w, 0x8000 | 1234);
    put16(w, 1234);
}

/* A GeoNetworking packet from its common header on: header type ht, from a station of type st
 * with MID mid, then BTP-B to port with a PDU of pdu_len bytes (for next header nh) */
static void gn(struct buf *w, uint8_t nh, uint8_t ht, uint8_t mhl, uint8_t st,
        const uint8_t mid[6], uint16_t port, const uint8_t *pdu, size_t pdu_len) {
    size_t pl_at;

    put8(w, (unsigned int) nh << 4);
    put8(w, ht);
    put8(w, 2);
    put8(w, st == ITS_ST_RSU ? 0x00 : 0x80);
    pl_at = w->len;
    put16(w, 0);
    put8(w, mhl);
    put8(w, 0);

    if (ht != ITS_HT_BEACON && ht != ITS_HT_SHB) {
        put16(w, 4321);         /* sequence number */
        put16(w, 0);
    }
    position(w, st, mid);
    switch (ht) {
        case ITS_HT_GUC:
        case ITS_HT_LS_REPLY:   /* the destination's short position vector */
            put(w, mac_b, 6);
            fill(w, 0x00, 2);
            put32(w, 1);
            put32(w, 2);
            put32(w, 3);
            break;
        case ITS_HT_GAC_RECT:
        case ITS_HT_GBC_ELLIPSE:
            put32(w, (uint32_t) -339000000);
            put32(w, (uint32_t) -700000000);
            put16(w, 500);
            put16(w, 250);
            put16(w, 45);
            put16(w, 0);
            break;
        case ITS_HT_SHB:
            put8(w, 10);
            put8(w, 20);
            put8(w, 23 << 3);
            put8(w, 0);
            break;
        case ITS_HT_LS_REQUEST:
            put(w, mac_b, 6);
            fill(w, 0x00, 2);
            break;
    }

    if (nh == ITS_NH_BTP_A || nh == ITS_NH_BTP_B) {
        size_t pl = 4 + pdu_len;

        w->b[pl_at] = (uint8_t) (pl >> 8);
        w->b[pl_at + 1] = (uint8_t) pl;
        put16(w, port);
        put16(w, nh == ITS_NH_BTP_A ? 2001 : 0);
        put(w, pdu, pdu_len);
    }
}

/* A frame from mac_a: 802.11 data, the basic header (version 1, next header 1, lifetime 10 s,
 * RHL rhl), and gn() */
static void frame(struct buf *w, uint8_t nh, uint8_t ht, uint8_t rhl, uint8_t mhl,
        uint16_t port, const uint8_t *pdu, size_t pdu_len) {
    wlan(w, 0x08, 0x00, mac_a);
    put8(w, 0x11);
    put8(w, 0);
    put8(w, (1 << 2) | 2);
    put8(w, rhl);
    gn(w, nh, ht, mhl, ITS_ST_BUS, mac_a, port, pdu, pdu_len);
}

/* An ITS PDU header: protocol version 2, message message, station 0x0a0b0c0d, and filler */
static const uint8_t pdu_cam[10] = { 2, ITS_MSG_CAM, 0x0a, 0x0b, 0x0c, 0x0d, 0x11, 0x22, 0x33, 0x44 };

static void test_header_types(void) {
    static const struct {
        uint8_t ht, nh;
        size_t ext_len;
        bool sequence, area, dcc;
    } types[] = {
        { ITS_HT_BEACON, ITS_NH_ANY, 24, false, false, false },
        { ITS_HT_GUC, ITS_NH_BTP_B, 48, true, false, false },
        { ITS_HT_GAC_RECT, ITS_NH_BTP_B, 44, true, true, false },
        { ITS_HT_GBC_ELLIPSE, ITS_NH_BTP_A, 44, true, true, false },
        { ITS_HT_SHB, ITS_NH_BTP_B, 28, false, false, true },
        { ITS_HT_TSB, ITS_NH_BTP_B, 28, true, false, false },
        { ITS_HT_LS_REQUEST, ITS_NH_ANY, 36, true, false, false },
        { ITS_HT_LS_REPLY, ITS_NH_ANY, 48, true, false, false },
    };
    struct buf w;
    struct its_frame f;
    size_t i;

    for (i = 0; i < sizeof(types) / sizeof(types[0]); i++) {
        const char *name = its_header_type_name(types[i].ht);
        bool btp = types[i].nh != ITS_NH_ANY;
        bool ok;

        frame(&w, types[i].nh, types[i].ht, 1, 1, ITS_PORT_CAM, pdu_cam, sizeof(pdu_cam));
        ok = its_decode(w.b, w.len, &f);
        check(ok && (f.have & ITS_HAVE_COMMON) && f.header_type == types[i].ht &&
                f.next_header == types[i].nh && !f.truncated,
                "%s: decoded, next header %u", name, types[i].nh);
        check((f.have & ITS_HAVE_POSITION) && f.station_type == ITS_ST_BUS &&
                memcmp(f.mid, mac_a, 6) == 0 && f.timestamp == 123456789 &&
                f.latitude == 481000000 && f.longitude == 115000000 && f.position_accurate &&
                f.speed == 1234 && f.heading == 1234,
                "%s: the source position vector, at its offset", name);
        check(!!(f.have & ITS_HAVE_SEQUENCE) == types[i].sequence &&
                (!types[i].sequence || f.sequence_number == 4321),
                "%s: %s sequence number", name, types[i].sequence ? "a" : "no");
        check(!!(f.have & ITS_HAVE_AREA) == types[i].area &&
                (!types[i].area || (f.area_latitude == -339000000 &&
                                    f.area_longitude == -700000000 && f.area_a == 500 &&
                                    f.area_b == 250 && f.area_angle == 45)),
                "%s: %s area", name, types[i].area ? "an" : "no");
        check(!!(f.have & ITS_HAVE_DCC) == types[i].dcc &&
                (!types[i].dcc || (f.cbr_l0 == 10 && f.cbr_l1 == 20 && f.tx_power == 23)),
                "%s: %s congestion control fields", name, types[i].dcc ? "its" : "no");
        check(!!(f.have & ITS_HAVE_BTP) == btp &&
                (!btp || (f.btp_port == ITS_PORT_CAM &&
                          f.btp_info == (types[i].nh == ITS_NH_BTP_A ? 2001 : 0) &&
                          f.pdu_len == sizeof(pdu_cam) &&
                          f.pdu + f.pdu_len == w.b + w.len &&
                          (f.have & ITS_HAVE_PDU_HEADER) && f.station_id == 0x0a0b0c0d)),
                "%s: %s", name, btp ? "BTP and the PDU header after the extended header" :
                "nothing after the extended header");
        check(f.pdu == NULL || (size_t) (f.pdu - w.b) == 24 + 8 + 4 + 8 + types[i].ext_len + 4,
                "%s: a %u-byte extended header", name, (unsigned int) types[i].ext_len);
    }

    /* A header type or subtype that does not exist, and "any", have no extended header to go
     * by: the common header is all */
    frame(&w, ITS_NH_BTP_B, 0x70, 1, 1, ITS_PORT_CAM, pdu_cam, sizeof(pdu_cam));
    check(its_decode(w.b, w.len, &f) && f.have == ITS_HAVE_COMMON && f.header_type == 0x70,
            "header type 7: an ITS-G5 frame, the common header and nothing more");
    frame(&w, ITS_NH_BTP_B, 0x43, 1, 1, ITS_PORT_CAM, pdu_cam, sizeof(pdu_cam));
    check(its_decode(w.b, w.len, &f) && f.have == ITS_HAVE_COMMON,
            "GBC subtype 3: the common header and nothing more");
    frame(&w, ITS_NH_BTP_B, 0x00, 1, 1, ITS_PORT_CAM, pdu_cam, sizeof(pdu_cam));
    check(its_decode(w.b, w.len, &f) && f.have == ITS_HAVE_COMMON,
            "header type any: the common header and nothing more");
    check(its_header_type_name(0x70) == NULL && its_header_type_name(0x43) == NULL,
            "header types that do not exist have no name");

    /* Forwarded: a TSB that went one hop already */
    frame(&w, ITS_NH_BTP_B, ITS_HT_TSB, 4, 5, ITS_PORT_CAM, pdu_cam, sizeof(pdu_cam));
    check(its_decode(w.b, w.len, &f) && f.remaining_hops == 4 && f.max_hops == 5 && f.forwarded,
            "TSB with RHL 4 of MHL 5: forwarded");
    frame(&w, ITS_NH_BTP_B, ITS_HT_TSB, 5, 5, ITS_PORT_CAM, pdu_cam, sizeof(pdu_cam));
    check(its_decode(w.b, w.len, &f) && !f.forwarded, "TSB with RHL 5 of MHL 5: not forwarded");
    frame(&w, ITS_NH_BTP_B, ITS_HT_SHB, 1, 10, ITS_PORT_CAM, pdu_cam, sizeof(pdu_cam));
    check(its_decode(w.b, w.len, &f) && !f.forwarded,
            "SHB with RHL 1 of MHL 10: single hop, never forwarded");

    /* An RSU: not mobile */
    wlan(&w, 0x08, 0x00, mac_a);
    put8(&w, 0x11); put8(&w, 0); put8(&w, 5); put8(&w, 1);
    gn(&w, ITS_NH_BTP_B, ITS_HT_SHB, 1, ITS_ST_RSU, mac_a, ITS_PORT_SPATEM, pdu_cam, 6);
    check(its_decode(w.b, w.len, &f) && !f.mobile && f.station_type == ITS_ST_RSU &&
            f.btp_port == ITS_PORT_SPATEM && its_message_type(&f) == ITS_MSG_CAM,
            "an RSU's SHB: not mobile, station type 15; the PDU header's message ID wins over "
            "the port");
}

/* The source position vector's speed, 15 bits signed (two's complement, in 0.01 m/s) under the
 * position accuracy bit: a vehicle reversing reports a negative one */
static void test_gn_speed(void) {
    static const struct { uint16_t raw; int16_t speed; bool accurate; } speeds[] = {
        { 0x7fce, -50, false }, { 0xffce, -50, true }, { 0x4000, -16384, false },
        { 0x7fff, -1, false }, { 0x3fff, 16383, false }, { 0x8000, 0, true },
    };
    /* 802.11 header and LLC/SNAP (32), basic header (4), common header (8), then the vector,
     * whose speed is at its octet 20 */
    const size_t at = 32 + 4 + 8 + 20;
    struct buf w;
    struct its_frame f;
    size_t i;
    unsigned int ok = 0;

    frame(&w, ITS_NH_BTP_B, ITS_HT_SHB, 1, 1, ITS_PORT_CAM, pdu_cam, sizeof(pdu_cam));
    check(w.b[at] == (0x80 | (1234 >> 8)) && w.b[at + 1] == (1234 & 0xff),
            "gn_speed: the SHB's source position vector holds its speed at octet %u", (unsigned int) at);
    for (i = 0; i < sizeof(speeds) / sizeof(speeds[0]); i++) {
        w.b[at] = (uint8_t) (speeds[i].raw >> 8);
        w.b[at + 1] = (uint8_t) speeds[i].raw;
        if (its_decode(w.b, w.len, &f) && (f.have & ITS_HAVE_POSITION) && f.speed == speeds[i].speed &&
                f.position_accurate == speeds[i].accurate)
            ok++;
        else
            printf("   0x%04x: speed %d, accurate %d\n", speeds[i].raw, f.speed, f.position_accurate);
    }
    check(ok == sizeof(speeds) / sizeof(speeds[0]),
            "gn_speed: -0.50 m/s (0x7fce, and with the accuracy bit), -163.84 (0x4000), -0.01, "
            "+163.83 and 0, signed as sent (%u of %u)", ok, (unsigned int) (sizeof(speeds) / sizeof(speeds[0])));
}

static void test_80211(void) {
    struct buf w;
    struct its_frame f;
    size_t hdr;

    /* QoS data with HT control (the order bit), and with address 4 */
    wlan(&w, 0x88, 0x80, mac_a);
    hdr = w.len;
    put8(&w, 0x11); put8(&w, 0); put8(&w, 5); put8(&w, 1);
    gn(&w, ITS_NH_BTP_B, ITS_HT_SHB, 1, ITS_ST_BUS, mac_a, ITS_PORT_CAM, pdu_cam, 6);
    check(hdr == 30 + 8 && its_decode(w.b, w.len, &f) && f.qos &&
            memcmp(f.transmitter, mac_a, 6) == 0 && (f.have & ITS_HAVE_PDU_HEADER),
            "QoS data with HT control: a 30-byte 802.11 header");
    wlan(&w, 0x88, 0x03, mac_a);
    hdr = w.len;
    put8(&w, 0x11); put8(&w, 0); put8(&w, 5); put8(&w, 1);
    gn(&w, ITS_NH_BTP_B, ITS_HT_SHB, 1, ITS_ST_BUS, mac_a, ITS_PORT_CAM, pdu_cam, 6);
    check(hdr == 32 + 8 && its_decode(w.b, w.len, &f) && (f.have & ITS_HAVE_PDU_HEADER),
            "QoS data with ToDS and FromDS: a 32-byte 802.11 header, address 4 stepped over");

    /* What is not ITS-G5 */
    frame(&w, ITS_NH_BTP_B, ITS_HT_SHB, 1, 1, ITS_PORT_CAM, pdu_cam, 6);
    w.b[1] = 0x40;
    check(!its_decode(w.b, w.len, &f) && f.have == 0 && f.transmitter[0] == 0,
            "a protected frame: not ITS-G5, and nothing kept");
    w.b[1] = 0x00;
    w.b[0] = 0x80;
    check(!its_decode(w.b, w.len, &f), "a beacon: not ITS-G5");
    w.b[0] = 0x48;
    check(!its_decode(w.b, w.len, &f), "a null data frame: not ITS-G5");
    w.b[0] = 0x09;
    check(!its_decode(w.b, w.len, &f), "802.11 version 1: not ITS-G5");
    w.b[0] = 0x08;
    check(its_decode(w.b, w.len, &f), "the same frame as data: ITS-G5");
    w.b[24 + 7] = 0x00;
    check(!its_decode(w.b, w.len, &f), "LLC/SNAP for IPv4: not ITS-G5");
    w.b[24 + 7] = 0x47;
    w.b[32] = 0x21;
    check(!its_decode(w.b, w.len, &f), "GeoNetworking version 2: not ITS-G5");
    w.b[32] = 0x01;
    check(its_decode(w.b, w.len, &f) && f.version == 0, "GeoNetworking version 0: ITS-G5");
    w.b[32] = 0x13;
    check(!its_decode(w.b, w.len, &f), "basic header next header 3: not ITS-G5");
    w.b[32] = 0x11;
    check(!its_decode(w.b, 35, &f) && its_decode(w.b, 36, &f) && f.have == 0 && f.truncated,
            "cut inside the basic header: not ITS-G5; right after it: ITS-G5, cut short");
    check(!its_decode(w.b, 23, &f) && !its_decode(NULL, 0, &f), "shorter than 802.11: not ITS-G5");
}

static void test_truncation(void) {
    struct buf w;
    struct its_frame f;
    size_t full;

    frame(&w, ITS_NH_BTP_B, ITS_HT_GBC_ELLIPSE, 1, 1, ITS_PORT_CAM, pdu_cam, sizeof(pdu_cam));
    full = w.len;
    check(its_decode(w.b, full - 3, &f) && f.truncated && (f.have & ITS_HAVE_PDU_HEADER) &&
            f.pdu_len == sizeof(pdu_cam) - 3,
            "PL longer than the frame: cut short, the PDU what there is of it");
    check(its_decode(w.b, full - sizeof(pdu_cam), &f) && f.truncated &&
            (f.have & ITS_HAVE_BTP) && f.pdu_len == 0 && !(f.have & ITS_HAVE_PDU_HEADER),
            "only BTP left: cut short, no PDU header");
    check(its_decode(w.b, 24 + 8 + 4 + 8 + 43, &f) && f.truncated &&
            f.have == ITS_HAVE_COMMON,
            "cut inside the extended header: cut short, the common header only");
    check(its_decode(w.b, 24 + 8 + 4 + 7, &f) && f.truncated && f.have == 0,
            "cut inside the common header: cut short, nothing decoded");

    /* A PL shorter than what follows: the rest is padding */
    w.b[24 + 8 + 4 + 4] = 0;
    w.b[24 + 8 + 4 + 5] = 4 + 6;
    check(its_decode(w.b, full, &f) && !f.truncated && f.pdu_len == 6 &&
            (f.have & ITS_HAVE_PDU_HEADER),
            "PL shorter than the frame: the PDU ends where PL says");
}

static void test_pdu_header(void) {
    static const uint8_t version_4[8] = { 4, ITS_MSG_CAM, 1, 2, 3, 4, 5, 6 };
    static const uint8_t evcsn[8] = { 0, ITS_MSG_EVCSN, 1, 2, 3, 4, 5, 6 };
    static const uint8_t message_22[8] = { 2, 22, 1, 2, 3, 4, 5, 6 };
    static const uint8_t short_pdu[5] = { 2, ITS_MSG_CAM, 1, 2, 3 };
    static const uint8_t vam_3[8] = { 3, ITS_MSG_VAM, 0x0e, 0x5c, 0x50, 0xf3, 5, 6 };
    static const uint8_t vam_4[8] = { 4, ITS_MSG_VAM, 0x0e, 0x5c, 0x50, 0xf3, 5, 6 };
    static const uint8_t message_0[8] = { 2, 0, 1, 2, 3, 4, 5, 6 };
    static const struct { uint16_t port; uint8_t type; } ports[] = {
        { ITS_PORT_CAM, ITS_MSG_CAM }, { ITS_PORT_DENM, ITS_MSG_DENM }, { ITS_PORT_MAPEM, ITS_MSG_MAPEM },
        { ITS_PORT_SPATEM, ITS_MSG_SPATEM }, { ITS_PORT_SAEM, ITS_MSG_SAEM }, { ITS_PORT_IVIM, ITS_MSG_IVIM },
        { ITS_PORT_SREM, ITS_MSG_SREM }, { ITS_PORT_SSEM, ITS_MSG_SSEM }, { ITS_PORT_CPM, ITS_MSG_CPM },
        { ITS_PORT_EVCSN, ITS_MSG_EVCSN }, { ITS_PORT_TPG, ITS_MSG_TISTPG }, { ITS_PORT_EVRSR, ITS_MSG_EVRSR },
        { ITS_PORT_RTCMEM, ITS_MSG_RTCMEM }, { ITS_PORT_VAM, ITS_MSG_VAM },
    };
    struct buf w;
    struct its_frame f;

    frame(&w, ITS_NH_BTP_B, ITS_HT_SHB, 1, 1, ITS_PORT_CAM, version_4, sizeof(version_4));
    check(its_decode(w.b, w.len, &f) && (f.have & ITS_HAVE_BTP) &&
            !(f.have & ITS_HAVE_PDU_HEADER) && its_message_type(&f) == ITS_MSG_CAM,
            "protocol version 4 on 2001: no PDU header, a CAM by its port");
    frame(&w, ITS_NH_BTP_B, ITS_HT_SHB, 1, 1, ITS_PORT_EVCSN, evcsn, sizeof(evcsn));
    check(its_decode(w.b, w.len, &f) && (f.have & ITS_HAVE_PDU_HEADER) &&
            f.protocol_version == 0 && its_message_type(&f) == ITS_MSG_EVCSN,
            "an EVCSN's protocol version 0 on 2010: a PDU header");
    frame(&w, ITS_NH_BTP_B, ITS_HT_SHB, 1, 1, ITS_PORT_DENM, message_22, sizeof(message_22));
    check(its_decode(w.b, w.len, &f) && !(f.have & ITS_HAVE_PDU_HEADER) &&
            its_message_type(&f) == ITS_MSG_DENM,
            "message ID 22 on 2002: no PDU header, a DENM by its port");
    frame(&w, ITS_NH_BTP_B, ITS_HT_SHB, 1, 1, ITS_PORT_CAM, short_pdu, sizeof(short_pdu));
    check(its_decode(w.b, w.len, &f) && !(f.have & ITS_HAVE_PDU_HEADER),
            "a 5-byte PDU: no PDU header");
    frame(&w, ITS_NH_BTP_B, ITS_HT_SHB, 1, 1, 5000, pdu_cam, sizeof(pdu_cam));
    check(its_decode(w.b, w.len, &f) && !(f.have & ITS_HAVE_PDU_HEADER) &&
            its_message_type(&f) == ITS_MSG_NONE,
            "a CAM's header on port 5000: no PDU header, no message type");
    frame(&w, ITS_NH_BTP_B, ITS_HT_SHB, 1, 1, ITS_PORT_VAM, pdu_cam, sizeof(pdu_cam));
    check(its_decode(w.b, w.len, &f) && (f.have & ITS_HAVE_PDU_HEADER),
            "a PDU header on 2018, VAM's port: believed");
    frame(&w, ITS_NH_IPV6, ITS_HT_SHB, 1, 1, ITS_PORT_CAM, pdu_cam, sizeof(pdu_cam));
    check(its_decode(w.b, w.len, &f) && !(f.have & ITS_HAVE_BTP) &&
            its_message_type(&f) == ITS_MSG_NONE,
            "next header IPv6: no BTP, no message type");

    /* The highest protocol version taken, a VAM's 3, and the first one not */
    frame(&w, ITS_NH_BTP_B, ITS_HT_SHB, 1, 1, ITS_PORT_VAM, vam_3, sizeof(vam_3));
    check(its_decode(w.b, w.len, &f) && (f.have & ITS_HAVE_PDU_HEADER) &&
            f.protocol_version == 3 && f.message_id == ITS_MSG_VAM && f.station_id == 0x0e5c50f3 &&
            its_message_type(&f) == ITS_MSG_VAM,
            "a VAM's protocol version 3 on 2018: a PDU header, station 0x0e5c50f3");
    frame(&w, ITS_NH_BTP_B, ITS_HT_SHB, 1, 1, ITS_PORT_VAM, vam_4, sizeof(vam_4));
    check(its_decode(w.b, w.len, &f) && !(f.have & ITS_HAVE_PDU_HEADER) && f.station_id == 0 &&
            its_message_type(&f) == ITS_MSG_VAM,
            "protocol version 4 on 2018: no PDU header, a VAM by its port");

    /* Each port's message type, for a PDU that is no header (message ID 0) */
    for (size_t i = 0; i < sizeof(ports) / sizeof(ports[0]); i++) {
        frame(&w, ITS_NH_BTP_B, ITS_HT_SHB, 1, 1, ports[i].port, message_0, sizeof(message_0));
        check(its_decode(w.b, w.len, &f) && !(f.have & ITS_HAVE_PDU_HEADER) &&
                its_message_type(&f) == ports[i].type,
                "message ID 0 on %u: no PDU header, %s by its port", (unsigned int) ports[i].port,
                its_message_name(ports[i].type));
    }
}

/* --------------------------------------------------------------------------------------------
 * Signed packets */

/* A P-256 signature with r in the form rform (0x80 x-only, 0x82 and 0x83 compressed, 0x84
 * uncompressed) */
static void signature(struct buf *w, uint8_t rform) {
    put8(w, 0x80);
    put8(w, rform);
    fill(w, 0x5a, 32);
    if (rform == 0x84)
        fill(w, 0x3c, 32);
    fill(w, 0x55, 32);
}

/* A certificate issued (issuer, 0x80 sha256AndDigest, 0x81 self, 0x82 sha384AndDigest) with a
 * P-256 signature whose r is in the form rform, or a P-384 one for p384 */
static void certificate(struct buf *w, uint8_t issuer, uint8_t rform, bool p384) {
    put8(w, 0x80);
    put8(w, 0x03);
    put8(w, 0x00);
    put8(w, issuer);
    if (issuer == 0x81)
        put8(w, 0x00);
    else
        fill(w, 0x77, 8);
    /* toBeSigned, here only its length and the verification key it ends with: a compressed
     * NIST P-256 key */
    fill(w, 0x11, 25);
    put8(w, 0x80);
    put8(w, 0x80);
    put8(w, 0x82);
    fill(w, 0x33, 32);
    if (p384) {
        put8(w, 0x82);
        put8(w, 97);
        put8(w, rform);
        fill(w, 0x5a, 48);
        fill(w, 0x55, 48);
    } else {
        signature(w, rform);
    }
}

/* A certificate signer: a SEQUENCE OF one certificate() */
static void cert_signer(struct buf *w, uint8_t issuer, uint8_t rform, bool p384) {
    w->len = 0;
    put8(w, 0x81);
    put8(w, 0x01);
    put8(w, 0x01);
    certificate(w, issuer, rform, p384);
}

/* A frame from mac_a with a signed packet: a common header and the rest (gn()) as unsecured
 * data, payload_preamble (0x40 data, 0x60 data and its extDataHash), header_info and signer
 * after it, and a signature. The inner length is sent in long form when the packet is. */
static void signed_frame(struct buf *w, uint8_t payload_preamble, const uint8_t *pdu,
        size_t pdu_len, const struct buf *header_info, const struct buf *signer) {
    struct buf inner;

    inner.len = 0;
    gn(&inner, ITS_NH_BTP_B, ITS_HT_SHB, 1, ITS_ST_PASSENGER_CAR, mac_a, ITS_PORT_CAM, pdu,
            pdu_len);

    wlan(w, 0x88, 0x00, mac_a);
    put8(w, 0x12); put8(w, 0); put8(w, 5); put8(w, 1);
    put8(w, 0x03);
    put8(w, 0x81);
    put8(w, 0x00);
    put8(w, payload_preamble);
    put8(w, 0x03);
    put8(w, 0x80);
    if (inner.len < 128) {
        put8(w, (unsigned int) inner.len);
    } else if (inner.len < 256) {
        put8(w, 0x81);
        put8(w, (unsigned int) inner.len);
    } else {
        put8(w, 0x82);
        put16(w, (unsigned int) inner.len);
    }
    put(w, inner.b, inner.len);
    if (payload_preamble & 0x20) {
        put8(w, 0x80);
        fill(w, 0x99, 32);
    }
    put(w, header_info->b, header_info->len);
    put(w, signer->b, signer->len);
    signature(w, 0x82);
}

/* HeaderInfo: preamble, PSID psid (in psid_len bytes), and the optional fields the preamble
 * says, in order */
static void header_info(struct buf *w, uint8_t preamble, uint32_t psid, size_t psid_len) {
    size_t i;

    w->len = 0;
    put8(w, preamble);
    put8(w, (unsigned int) psid_len);
    for (i = psid_len; i > 0; i--)
        put8(w, (psid >> (8 * (i - 1))) & 0xff);
    if (preamble & 0x40) {              /* generationTime */
        put32(w, 0x00010203);
        put32(w, 0x04050607);
    }
    if (preamble & 0x20)                /* expiryTime */
        fill(w, 0x21, 8);
    if (preamble & 0x10)                /* generationLocation */
        fill(w, 0x22, 10);
    if (preamble & 0x08)                /* p2pcdLearningRequest */
        fill(w, 0x23, 3);
    if (preamble & 0x04) {              /* missingCrlIdentifier, without extensions */
        put8(w, 0x00);
        fill(w, 0x24, 5);
    }
    if (preamble & 0x02)                /* encryptionKey */
        fill(w, 0x25, 34);
}

static void test_secured(void) {
    static const uint8_t digest[8] = { 0xde, 0xad, 0xbe, 0xef, 0x01, 0x02, 0x03, 0x04 };
    static const uint8_t rforms[4] = { 0x80, 0x82, 0x83, 0x84 };
    /* where the Ieee1609Dot2Data starts in signed_frame()'s frames: after QoS data, LLC/SNAP
     * and the basic header */
    const size_t s_at = 26 + 8 + 4;
    uint8_t big_pdu[300], first_id[8];
    struct buf w, hi, signer;
    struct its_frame f;
    size_t i;

    memcpy(big_pdu, pdu_cam, sizeof(pdu_cam));
    memset(big_pdu + sizeof(pdu_cam), 0x42, sizeof(big_pdu) - sizeof(pdu_cam));

    /* A digest signer, a two-byte PSID, a generation time */
    header_info(&hi, 0x40, 637, 2);
    signer.len = 0;
    put8(&signer, 0x80);
    put(&signer, digest, 8);
    signed_frame(&w, 0x40, pdu_cam, sizeof(pdu_cam), &hi, &signer);
    check(its_decode(w.b, w.len, &f) && f.secured && f.its_aid == 637 &&
            (f.have & ITS_HAVE_GEN_TIME) && f.generation_time == 0x0001020304050607ULL &&
            f.signer == ITS_SIGNER_DIGEST && (f.have & ITS_HAVE_SIGNER_ID) &&
            memcmp(f.signer_id, digest, 8) == 0 && f.certificate == NULL,
            "digest signer: its HashedId8, ITS-AID 637, the generation time");
    check((f.have & ITS_HAVE_PDU_HEADER) && f.station_id == 0x0a0b0c0d &&
            f.pdu + f.pdu_len <= w.b + w.len - 66 - 9 - hi.len,
            "digest signer: the PDU ends where the unsecured data does");

    /* A long PDU: the inner length in long form, and an extDataHash */
    signed_frame(&w, 0x60, big_pdu, 200, &hi, &signer);
    check(its_decode(w.b, w.len, &f) && f.pdu_len == 200 && f.signer == ITS_SIGNER_DIGEST &&
            f.its_aid == 637, "an inner length of 0x81 nn, and an extDataHash");
    signed_frame(&w, 0x40, big_pdu, sizeof(big_pdu), &hi, &signer);
    check(its_decode(w.b, w.len, &f) && f.pdu_len == sizeof(big_pdu) &&
            f.signer == ITS_SIGNER_DIGEST, "an inner length of 0x82 nnnn");

    /* HeaderInfo's optional fields are stepped over; an encryption key ends it */
    header_info(&hi, 0x7c, 36, 1);
    signed_frame(&w, 0x40, pdu_cam, sizeof(pdu_cam), &hi, &signer);
    check(its_decode(w.b, w.len, &f) && f.its_aid == 36 && f.signer == ITS_SIGNER_DIGEST,
            "HeaderInfo with expiry, location, P2PCD request and missing CRL: stepped over");
    header_info(&hi, 0x42, 36, 1);
    signed_frame(&w, 0x40, pdu_cam, sizeof(pdu_cam), &hi, &signer);
    check(its_decode(w.b, w.len, &f) && (f.have & ITS_HAVE_ITS_AID) &&
            !(f.have & ITS_HAVE_SIGNER) && (f.have & ITS_HAVE_PDU_HEADER),
            "HeaderInfo with an encryption key: the ITS-AID, no signer, the packet still");

    /* A self signer */
    header_info(&hi, 0x40, 36, 1);
    signer.len = 0;
    put8(&signer, 0x82);
    put8(&signer, 0x00);
    signed_frame(&w, 0x40, pdu_cam, sizeof(pdu_cam), &hi, &signer);
    check(its_decode(w.b, w.len, &f) && f.signer == ITS_SIGNER_SELF &&
            !(f.have & ITS_HAVE_SIGNER_ID), "self signer: no HashedId8");

    /* A certificate: the same HashedId8 whatever the form of its signature's r, P-256 or
     * P-384, since it is taken over the x-only form */
    for (i = 0; i < sizeof(rforms); i++) {
        signer.len = 0;
        put8(&signer, 0x81);
        put8(&signer, 0x01);
        put8(&signer, 0x01);
        certificate(&signer, 0x80, rforms[i], false);
        signed_frame(&w, 0x40, pdu_cam, sizeof(pdu_cam), &hi, &signer);
        check(its_decode(w.b, w.len, &f) && f.signer == ITS_SIGNER_CERTIFICATE &&
                f.certificate_len == signer.len - 3 && (f.have & ITS_HAVE_SIGNER_ID) &&
                (i == 0 || memcmp(f.signer_id, first_id, 8) == 0),
                "certificate signer, P-256 r form 0x%02x: the x-only form's HashedId8",
                rforms[i]);
        if (i == 0)
            memcpy(first_id, f.signer_id, 8);
    }
    for (i = 0; i < 3; i++) {
        signer.len = 0;
        put8(&signer, 0x81);
        put8(&signer, 0x01);
        put8(&signer, 0x01);
        certificate(&signer, 0x80, rforms[i], true);
        signed_frame(&w, 0x40, pdu_cam, sizeof(pdu_cam), &hi, &signer);
        check(its_decode(w.b, w.len, &f) && f.signer == ITS_SIGNER_CERTIFICATE &&
                (f.have & ITS_HAVE_SIGNER_ID) &&
                (i == 0 || memcmp(f.signer_id, first_id, 8) == 0),
                "certificate signer, P-384 r form 0x%02x: the x-only form's HashedId8",
                rforms[i]);
        if (i == 0)
            memcpy(first_id, f.signer_id, 8);
    }
    /* A zero byte or three after the signature, as some senders add: the certificate is
     * still found, not four */
    for (i = 1; i <= 4; i++) {
        size_t k;

        signed_frame(&w, 0x40, pdu_cam, sizeof(pdu_cam), &hi, &signer);
        for (k = 0; k < i; k++)
            put8(&w, 0x00);
        check(its_decode(w.b, w.len, &f) &&
                (i < 4 ? f.signer == ITS_SIGNER_CERTIFICATE && (f.have & ITS_HAVE_SIGNER_ID) &&
                         memcmp(f.signer_id, first_id, 8) == 0 :
                         f.signer == ITS_SIGNER_NONE),
                "%u zero bytes after the signature: %s", (unsigned int) i,
                i < 4 ? "the certificate and its HashedId8" : "no signer");
    }

    signer.len = 0;
    put8(&signer, 0x81);
    put8(&signer, 0x01);
    put8(&signer, 0x01);
    certificate(&signer, 0x81, 0x80, false);
    signed_frame(&w, 0x40, pdu_cam, sizeof(pdu_cam), &hi, &signer);
    check(its_decode(w.b, w.len, &f) && (f.have & ITS_HAVE_SIGNER_ID),
            "a self-issued certificate hashed with SHA-256: a HashedId8");
    signer.len = 0;
    put8(&signer, 0x81);
    put8(&signer, 0x01);
    put8(&signer, 0x01);
    certificate(&signer, 0x82, 0x80, false);
    signed_frame(&w, 0x40, pdu_cam, sizeof(pdu_cam), &hi, &signer);
    check(its_decode(w.b, w.len, &f) && f.signer == ITS_SIGNER_CERTIFICATE &&
            !(f.have & ITS_HAVE_SIGNER_ID),
            "a certificate issued with SHA-384: the certificate, but no HashedId8");

    /* Not signed data, or not carried in the packet: secured, and nothing more */
    signed_frame(&w, 0x40, pdu_cam, sizeof(pdu_cam), &hi, &signer);
    w.b[s_at + 1] = 0x82;
    check(its_decode(w.b, w.len, &f) && f.secured && f.have == 0,
            "encrypted data: secured, nothing decoded");
    w.b[s_at + 1] = 0x81;
    w.b[s_at + 3] = 0x20;
    check(its_decode(w.b, w.len, &f) && f.secured && f.have == 0,
            "signed data whose payload is only a hash: secured, nothing decoded");
    w.b[s_at + 3] = 0x40;
    w.b[s_at + 2] = 0x02;
    check(its_decode(w.b, w.len, &f) && f.secured && f.have == 0,
            "signed data with hash algorithm 2: secured, nothing decoded");
    w.b[s_at + 2] = 0x00;

    /* Cut inside the unsecured data: what there is of it, and no signer */
    check(its_decode(w.b, s_at + 7 + 8 + 28 + 4 + 6, &f) && f.truncated &&
            (f.have & ITS_HAVE_PDU_HEADER) && !(f.have & (ITS_HAVE_SIGNER | ITS_HAVE_ITS_AID)),
            "a signed packet cut inside its payload: the packet, no signer");
}

/* The certificate is found by the signatures at its end and the packet's, and the first bytes of
 * a signature can also be bytes inside another, or inside the certificate's key: the certificate
 * and its HashedId8 are those of the reading that fits every part */
static void test_secured_readings(void) {
    static const char *const pad_cases[3] = {
        "",
        ", the certificate's own x starting 0x82 too",
        ", the certificate's own x starting 0x82 too, and no key before its signature",
    };
    uint8_t want[8], ids[2][8];
    struct buf w, hi, signer;
    struct its_frame f;
    size_t i, j;
    bool ok;

    header_info(&hi, 0x40, 36, 1);

    /* An x-only packet signature whose x starts 0x82 reads as a signature one byte further on,
     * ending on a zero byte sent after it: the certificate and its HashedId8 are those of the
     * same packet without the zero byte */
    for (i = 0; i < 3; i++) {
        cert_signer(&signer, 0x80, 0x80, false);
        if (i >= 1)
            signer.b[signer.len - 64] = 0x82;
        if (i == 2)
            signer.b[signer.len - 66 - 35] = 0x11;
        signed_frame(&w, 0x40, pdu_cam, sizeof(pdu_cam), &hi, &signer);
        w.b[w.len - 65] = 0x80;
        w.b[w.len - 64] = 0x82;
        ok = its_decode(w.b, w.len, &f) && (f.have & ITS_HAVE_SIGNER_ID) &&
            f.certificate_len == signer.len - 3;
        memcpy(want, f.signer_id, 8);
        put8(&w, 0x00);
        check(ok && its_decode(w.b, w.len, &f) && f.signer == ITS_SIGNER_CERTIFICATE &&
                (f.have & ITS_HAVE_SIGNER_ID) && f.certificate_len == signer.len - 3 &&
                memcmp(f.signer_id, want, 8) == 0,
                "an x-only signature whose x starts 0x82, a zero byte after it%s: the "
                "certificate and its HashedId8", pad_cases[i]);
    }

    /* 80 84 is how an uncompressed P-256 signature starts. In the certificate's signature's s,
     * it must not make the packet's 66-byte signature a 98-byte one that ends the certificate
     * 32 bytes early; in the certificate's key's x, it must not make the certificate's own
     * signature one. Either way the HashedId8 is the same with the certificate's r sent x-only
     * or uncompressed, since it is taken over the x-only form. */
    for (i = 0; i < 2; i++) {
        ok = true;
        for (j = 0; j < 2; j++) {
            uint8_t rform = j == 0 ? 0x80 : 0x84;
            size_t at;

            cert_signer(&signer, 0x80, rform, false);
            at = i == 0 ? signer.len - 32 : signer.len - (rform == 0x84 ? 98 : 66) - 32;
            signer.b[at] = 0x80;
            signer.b[at + 1] = 0x84;
            signed_frame(&w, 0x40, pdu_cam, sizeof(pdu_cam), &hi, &signer);
            ok = ok && its_decode(w.b, w.len, &f) && f.signer == ITS_SIGNER_CERTIFICATE &&
                (f.have & ITS_HAVE_SIGNER_ID) && f.certificate_len == signer.len - 3;
            memcpy(ids[j], f.signer_id, 8);
        }
        check(ok && memcmp(ids[0], ids[1], 8) == 0,
                i == 0 ? "a certificate whose signature's s starts 80 84: the whole certificate, "
                         "and its HashedId8" :
                         "a certificate whose key's x starts 80 84: its own signature as sent, "
                         "and its HashedId8");
    }
}

/* --------------------------------------------------------------------------------------------
 * CAM and DENM, written bit by bit */

struct bitw {
    uint8_t b[256];
    size_t pos;
};

static void bput(struct bitw *w, uint64_t v, unsigned int n) {
    while (n-- > 0) {
        if ((v >> n) & 1)
            w->b[w->pos >> 3] |= (uint8_t) (0x80 >> (w->pos & 7));
        w->pos++;
    }
}

static size_t bbytes(const struct bitw *w) {
    return (w->pos + 7) / 8;
}

/* Extension additions: n of them, the ones in present (bit n-1 first) each an open type of
 * octets bytes */
static void bext(struct bitw *w, unsigned int n, uint32_t present, unsigned int octets) {
    unsigned int i;

    bput(w, 0, 1);
    bput(w, n - 1, 6);
    bput(w, present, n);
    for (i = 0; i < n; i++)
        if (present & (1u << (n - 1 - i))) {
            bput(w, octets, 8);
            bput(w, 0xa5a5a5a5u, 8 * octets);
        }
}

static void cam_header(struct bitw *w, unsigned int version, bool lf, bool basic_ext,
        uint8_t station_type) {
    memset(w, 0, sizeof(*w));
    bput(w, version, 8);
    bput(w, ITS_MSG_CAM, 8);
    bput(w, 0xc0ffee01u, 32);
    bput(w, 40000, 16);                 /* generationDeltaTime */
    bput(w, 0, 1);
    bput(w, lf, 1);
    bput(w, 0, 1);
    bput(w, basic_ext, 1);
    bput(w, station_type, 8);
    bput(w, (uint64_t) (-339000000 + 900000000), 31);
    bput(w, (uint64_t) (-700000000 + 1800000000), 32);
    bput(w, 4095, 12);
    bput(w, 4095, 12);
    bput(w, 3601, 12);
    bput(w, (uint64_t) (-1250 + 100000), 20);
    bput(w, 15, 4);
    if (basic_ext)
        bext(w, 2, 0x1, 3);
}

/* A CAM's high frequency container from its heading to its yaw rate confidence, with no optional
 * field: the curvature at the width of the protocol version's CurvatureValue, 16 bits in version 1
 * (TS 102 894-2 V1.2.1, -30000..30001) and 11 in version 2 (V1.3.1, -1023..1023) */
static void cam_hf(struct bitw *w, unsigned int version, int curvature, int yaw_rate,
        unsigned int yaw_confidence) {
    bput(w, 0, 1);
    bput(w, 0, 1);
    bput(w, 0, 7);
    bput(w, 900, 12);                   /* heading 90.0 */
    bput(w, 10, 7);
    bput(w, 1389, 14);                  /* 13.89 m/s */
    bput(w, 5, 7);
    bput(w, 0, 2);                      /* forward */
    bput(w, 45 - 1, 10);                /* 4.5 m */
    bput(w, 0, 3);
    bput(w, 18 - 1, 6);                 /* 1.8 m */
    bput(w, 160, 9);                    /* no acceleration */
    bput(w, 102, 7);
    if (version == 1)
        bput(w, (uint64_t) (curvature + 30000), 16);
    else
        bput(w, (uint64_t) (curvature + 1023), 11);
    bput(w, 7, 3);
    bput(w, 0, 1);                      /* curvatureCalculationMode yawRateUsed */
    bput(w, 0, 2);
    bput(w, (uint64_t) (yaw_rate + 32766), 16);
    bput(w, yaw_confidence, 4);
}

static void test_cam(void) {
    struct bitw w;
    struct its_cam cam;
    size_t n = 0;
    bool ok;
    unsigned int version, i;

    /* An RSU */
    cam_header(&w, 2, false, false, ITS_ST_RSU);
    bput(&w, 0, 1);
    bput(&w, 1, 1);
    bput(&w, 0, 2);
    check(its_decode_cam(w.b, bbytes(&w), &cam) && cam.flags == (ITS_CAM_BASIC | ITS_CAM_RSU) &&
            cam.station_type == ITS_ST_RSU && cam.latitude == -339000000 &&
            cam.longitude == -700000000 && cam.altitude == -1250 &&
            cam.station_id == 0xc0ffee01u && cam.generation_delta_time == 40000,
            "CAM from an RSU: the basic container (south and west, below sea level), RSU");

    /* An ordinary car, going straight on, in a CAM of protocol version 1: no optional high
     * frequency field, the curvature unavailable, and its low frequency container; and one with
     * the yaw rate unavailable too, as the version 1 CAMs of sample captures have them. Read 5
     * bits early, as a curvature read at version 2's width leaves them, the role is the yaw rate
     * confidence, a role the vehicle never sent, or the low frequency container is taken for an
     * extension and missed. And the same car in version 2. */
    for (i = 0; i < 5; i++) {
        static const struct {
            unsigned int version;
            int yaw_rate;
            unsigned int yaw_confidence, role, lights;
            const char *what;
        } cars[5] = {
            { 1, 0, 8, 0, 0x08, "version 1, yaw rate confidence unavailable: the default role" },
            { 1, 0, 3, 0, 0x08, "version 1, yaw rate confidence degSec-001-00: the default role" },
            { 1, 0, 7, 6, 0x00, "version 1, an emergency vehicle: emergency" },
            { 1, 32767, 8, 0, 0x08, "version 1, yaw rate unavailable: the default role" },
            { 2, 0, 8, 0, 0x08, "version 2, yaw rate confidence unavailable: the default role" },
        };
        const unsigned int v = cars[i].version;
        const int curvature = v == 1 ? 30001 : 1023;

        cam_header(&w, v, true, false, ITS_ST_PASSENGER_CAR);
        cam_hf(&w, v, curvature, cars[i].yaw_rate, cars[i].yaw_confidence);
        bput(&w, 0, 1);                 /* LowFrequencyContainer */
        bput(&w, cars[i].role, 4);
        bput(&w, cars[i].lights, 8);
        bput(&w, 0, 6);                 /* an empty pathHistory */
        ok = its_decode_cam(w.b, bbytes(&w), &cam);
        check(ok && cam.flags == (ITS_CAM_BASIC | ITS_CAM_HF | ITS_CAM_LF) &&
                cam.protocol_version == v && cam.heading == 900 && cam.speed == 1389 &&
                cam.vehicle_length == 45 && cam.vehicle_width == 18 &&
                cam.curvature == curvature && cam.yaw_rate == cars[i].yaw_rate &&
                cam.vehicle_role == cars[i].role &&
                cam.exterior_lights == (cars[i].lights ? 0x10 : 0),
                "CAM of a car, %s (flags 0x%02x, curvature %d, yaw rate %d, role %u, "
                "lights 0x%02x)", cars[i].what, cam.flags, cam.curvature, cam.yaw_rate,
                cam.vehicle_role, cam.exterior_lights);
    }

    /* A vehicle with every optional high frequency field, a tolling zone with extension
     * additions, and the low frequency container after them all; the basic container with
     * extension additions of its own; in either protocol version, whose curvature differs */
    for (version = 1; version <= 2; version++) {
        cam_header(&w, version, true, true, ITS_ST_HEAVY_TRUCK);
        bput(&w, 0, 1);
        bput(&w, 0, 1);
        bput(&w, 0x7f, 7);
        bput(&w, 2700, 12);                 /* heading 270.0 */
        bput(&w, 127, 7);
        bput(&w, 2500, 14);                 /* 25.00 m/s */
        bput(&w, 127, 7);
        bput(&w, 1, 2);                     /* backward */
        bput(&w, 185 - 1, 10);              /* 18.5 m */
        bput(&w, 0, 3);
        bput(&w, 25 - 1, 6);                /* 2.5 m */
        bput(&w, (uint64_t) (-35 + 160), 9);
        bput(&w, 102, 7);
        if (version == 1)
            bput(&w, (uint64_t) (-200 + 30000), 16);
        else
            bput(&w, (uint64_t) (-200 + 1023), 11);
        bput(&w, 7, 3);
        bput(&w, 1, 1);                     /* curvatureCalculationMode, an extension value */
        bput(&w, 5, 7);
        bput(&w, (uint64_t) (-1500 + 32766), 16);
        bput(&w, 8, 4);
        bput(&w, 0x41, 7);                  /* brakePedalEngaged, speedLimiterEngaged */
        bput(&w, (uint64_t) (3 + 1), 4);    /* lanePosition 3 */
        bput(&w, (uint64_t) (-20 + 511), 10);
        bput(&w, 127, 7);
        bput(&w, (uint64_t) (12 + 160), 9);
        bput(&w, 102, 7);
        bput(&w, 160, 9);                   /* verticalAcceleration */
        bput(&w, 102, 7);
        bput(&w, 3, 3);                     /* performanceClass */
        bput(&w, 1, 1);                     /* cenDsrcTollingZone, with extension additions */
        bput(&w, 1, 1);
        bput(&w, 900000000, 31);
        bput(&w, 1800000000, 32);
        bput(&w, 12345, 27);
        bext(&w, 3, 0x5, 2);
        bput(&w, 0, 1);                     /* LowFrequencyContainer */
        bput(&w, 5, 4);                     /* rescue */
        bput(&w, 0x28, 8);                  /* leftTurnSignalOn, daytimeRunningLightsOn */
        bput(&w, 0, 6);                     /* an empty pathHistory */
        n = bbytes(&w);
        ok = its_decode_cam(w.b, n, &cam);
        check(ok && cam.flags == (ITS_CAM_BASIC | ITS_CAM_HF | ITS_CAM_ACC_CTRL | ITS_CAM_LANE |
                              ITS_CAM_STEERING | ITS_CAM_LAT_ACC | ITS_CAM_LF),
                "CAM with everything, version %u: all of it decoded (flags 0x%02x)", version,
                cam.flags);
        check(cam.protocol_version == version && cam.station_type == ITS_ST_HEAVY_TRUCK &&
                cam.heading == 2700 && cam.speed == 2500 && cam.drive_direction == 1 &&
                cam.vehicle_length == 185 && cam.vehicle_width == 25 &&
                cam.longitudinal_acceleration == -35 && cam.curvature == -200 &&
                cam.yaw_rate == -1500,
                "CAM with everything, version %u: the high frequency container's values",
                version);
        check(cam.acceleration_control == 0x41 && cam.lane_position == 3 &&
                cam.steering_wheel_angle == -20 && cam.lateral_acceleration == 12,
                "CAM with everything, version %u: the optional fields' values", version);
        check(cam.vehicle_role == 5 && cam.exterior_lights == 0x14,
                "CAM with everything, version %u: the low frequency container after the tolling "
                "zone's extensions (rescue, lights 0x14)", version);
    }

    check(its_decode_cam(w.b, 34, &cam) && cam.flags == ITS_CAM_BASIC,
            "CAM cut in its high frequency container: the basic container");
    check(!its_decode_cam(w.b, 10, &cam) && cam.flags == 0,
            "CAM cut in its basic container: none");
    w.b[0] = 3;
    check(!its_decode_cam(w.b, n, &cam), "CAM of protocol version 3: not decoded");
    w.b[0] = 2;
    w.b[1] = ITS_MSG_DENM;
    check(!its_decode_cam(w.b, n, &cam), "a DENM: no CAM");
}

static void test_denm(void) {
    struct bitw w;
    struct its_denm denm;
    size_t n;
    bool ok;

    memset(&w, 0, sizeof(w));
    bput(&w, 2, 8);
    bput(&w, ITS_MSG_DENM, 8);
    bput(&w, 77, 32);
    bput(&w, 1, 1);                     /* situation */
    bput(&w, 0, 2);
    bput(&w, 1, 1);                     /* management: extension additions */
    bput(&w, 0x1f, 5);                  /* every optional field */
    bput(&w, 88, 32);
    bput(&w, 9, 16);
    bput(&w, 0x3ffffffffffULL, 42);
    bput(&w, 1000, 42);
    bput(&w, 1, 1);                     /* isNegation */
    bput(&w, (uint64_t) (515000000 + 900000000), 31);
    bput(&w, (uint64_t) (-1250000 + 1800000000), 32);
    bput(&w, 0, 36);
    bput(&w, (uint64_t) (800001 + 100000), 20);
    bput(&w, 15, 4);
    bput(&w, 3, 3);
    bput(&w, 2, 2);
    bput(&w, 86400, 17);
    bput(&w, 9999, 14);
    bput(&w, ITS_ST_SPECIAL_VEHICLE, 8);
    bext(&w, 1, 0x1, 2);
    bput(&w, 0, 1);                     /* situation */
    bput(&w, 1, 1);
    bput(&w, 0, 1);
    bput(&w, 7, 3);
    bput(&w, 1, 1);                     /* the cause, with extension additions */
    bput(&w, 3, 8);
    bput(&w, 4, 8);
    bext(&w, 2, 0x1, 1);
    bput(&w, 0, 1);                     /* the linked cause */
    bput(&w, 100, 8);
    bput(&w, 1, 8);
    n = bbytes(&w);

    ok = its_decode_denm(w.b, n, &denm);
    check(ok && denm.flags == (ITS_DENM_MANAGEMENT | ITS_DENM_SITUATION | ITS_DENM_LINKED),
            "DENM with everything: management, cause and linked cause (flags 0x%02x)",
            denm.flags);
    check(denm.station_id == 77 && denm.originating_station_id == 88 &&
            denm.sequence_number == 9 && denm.detection_time == 0x3ffffffffffULL &&
            denm.reference_time == 1000 && denm.termination == 2,
            "DENM with everything: action ID, times, a negation");
    check(denm.latitude == 515000000 && denm.longitude == -1250000 &&
            denm.altitude == ITS_ALTITUDE_UNAVAILABLE && denm.validity_duration == 86400 &&
            denm.station_type == ITS_ST_SPECIAL_VEHICLE,
            "DENM with everything: event position, a day's validity, a special vehicle");
    check(denm.information_quality == 7 && denm.cause == 3 && denm.sub_cause == 4 &&
            denm.linked_cause == 100 && denm.linked_sub_cause == 1,
            "DENM with everything: roadworks 3/4 after the management's extensions, linked "
            "railwayLevelCrossing 100/1");

    check(its_decode_denm(w.b, n - 2, &denm) &&
            denm.flags == (ITS_DENM_MANAGEMENT | ITS_DENM_SITUATION),
            "DENM cut in its linked cause: the cause");
    check(!its_decode_denm(w.b, 20, &denm) && denm.flags == 0,
            "DENM cut in its management container: none");

    /* Without a situation container, and without the optional fields: the default validity */
    memset(&w, 0, sizeof(w));
    bput(&w, 1, 8);
    bput(&w, ITS_MSG_DENM, 8);
    bput(&w, 77, 32);
    bput(&w, 0, 3);
    bput(&w, 0, 6);
    bput(&w, 88, 32);
    bput(&w, 9, 16);
    bput(&w, 5, 42);
    bput(&w, 5, 42);
    bput(&w, 900000000, 31);
    bput(&w, 1800000000, 32);
    bput(&w, 0, 36 + 20 + 4);
    bput(&w, ITS_ST_RSU, 8);
    check(its_decode_denm(w.b, bbytes(&w), &denm) && denm.flags == ITS_DENM_MANAGEMENT &&
            denm.validity_duration == 600 && denm.termination == 0 &&
            denm.station_type == ITS_ST_RSU,
            "DENM of version 1 with no situation: management, valid 600 s by default");
}

static void test_names(void) {
    check(strcmp(its_message_name(ITS_MSG_CAM), "CAM") == 0 &&
            strcmp(its_message_name(ITS_MSG_SPATEM), "SPATEM") == 0 &&
            strcmp(its_message_name(ITS_MSG_PAM), "PAM") == 0 &&
            its_message_name(ITS_MSG_NONE) == NULL && its_message_name(22) == NULL,
            "message names: CAM, SPATEM, PAM; none for 0 or 22");
    check(strcmp(its_station_type_name(ITS_ST_UNKNOWN), "unknown") == 0 &&
            strcmp(its_station_type_name(ITS_ST_PASSENGER_CAR), "passengerCar") == 0 &&
            strcmp(its_station_type_name(ITS_ST_RSU), "roadSideUnit") == 0 &&
            its_station_type_name(16) == NULL,
            "station type names: passengerCar, roadSideUnit; none for 16");
    check(strcmp(its_header_type_name(ITS_HT_GBC_RECT), "GBC") == 0 &&
            strcmp(its_header_type_name(ITS_HT_LS_REPLY), "LS reply") == 0,
            "header type names: GBC, LS reply");
    check(strcmp(its_cause_name(28), "publicTransportVehicleApproaching") == 0 &&
            its_cause_name(4) == NULL && its_cause_name(255) == NULL,
            "cause names: 28 has one, 4 and 255 have none");
    check(its_position_valid(481000000, 115000000) && its_position_valid(-900000000, 1800000000) &&
            !its_position_valid(0, 0) && !its_position_valid(ITS_LATITUDE_UNAVAILABLE, 1) &&
            !its_position_valid(1, ITS_LONGITUDE_UNAVAILABLE) &&
            !its_position_valid(-900000001, 1),
            "positions: in range, not unavailable, not 0,0");
}

/* --------------------------------------------------------------------------------------------
 * 802.11bd (NGV): EPD framing, the Duration/ID and group address fields, the NGV signature */

/* The EPD twin of an LLC/SNAP frame whose 802.11 header is hdr octets: the LLC/SNAP header's first 6
 * octets taken out, the ethertype kept */
static bool decode_within(const uint8_t *data, size_t len);

static size_t to_epd(const uint8_t *frame, size_t len, size_t hdr, uint8_t *out) {
    memcpy(out, frame, hdr);
    memcpy(out + hdr, frame + hdr + 6, len - hdr - 6);
    return len - 6;
}

/* Whether an LLC/SNAP frame and its EPD twin decode the same, CAM and DENM too, but for their
 * framing and where in each frame the PDU and the certificate are */
static bool same_decode(const uint8_t *llc, size_t llc_len, const uint8_t *epd, size_t epd_len) {
    struct its_frame a, b;
    struct its_cam ca, cb;
    struct its_denm da, db;

    if (!its_decode(llc, llc_len, &a) || !its_decode(epd, epd_len, &b))
        return false;
    if (a.framing != ITS_FRAMING_LLC_SNAP || b.framing != ITS_FRAMING_EPD)
        return false;
    if (a.pdu_len != b.pdu_len || (a.pdu_len > 0 && memcmp(a.pdu, b.pdu, a.pdu_len) != 0))
        return false;
    if (a.certificate_len != b.certificate_len ||
            (a.certificate_len > 0 && memcmp(a.certificate, b.certificate, a.certificate_len) != 0))
        return false;
    if (a.have & ITS_HAVE_BTP) {
        bool cam_a = its_decode_cam(a.pdu, a.pdu_len, &ca), cam_b = its_decode_cam(b.pdu, b.pdu_len, &cb);
        bool denm_a = its_decode_denm(a.pdu, a.pdu_len, &da);
        bool denm_b = its_decode_denm(b.pdu, b.pdu_len, &db);

        if (cam_a != cam_b || denm_a != denm_b || memcmp(&ca, &cb, sizeof(ca)) != 0 ||
                memcmp(&da, &db, sizeof(da)) != 0)
            return false;
    }
    a.framing = b.framing = 0;
    a.pdu = b.pdu = NULL;
    a.certificate = b.certificate = NULL;
    return memcmp(&a, &b, sizeof(a)) == 0;
}

/* cam_unsecured as a QoS data frame with HT control (the order bit): a 30-octet 802.11 header */
static size_t cam_qos_htc(uint8_t *out) {
    memcpy(out, cam_unsecured, 24);
    out[0] = 0x88;
    out[1] = 0x80;
    memset(out + 24, 0, 6);
    memcpy(out + 30, cam_unsecured + 24, cam_unsecured_len - 24);
    return cam_unsecured_len + 6;
}

static uint8_t epd_cam[512], epd_denm[512], epd_signed[1024], epd_htc[512];
static size_t epd_cam_len, epd_denm_len, epd_signed_len, epd_htc_len;

static void test_epd(void) {
    uint8_t llc_htc[512], w[1024], llc[1024];
    size_t llc_htc_len = cam_qos_htc(llc_htc), i, n, cuts = 0, cuts_ok = 0;
    struct its_frame f;
    bool ok4;
    static const struct {
        const uint8_t *frame;
        size_t *len, hdr;
    } twins[3] = {
        { epd_cam, &epd_cam_len, 24 }, { epd_signed, &epd_signed_len, 26 }, { epd_htc, &epd_htc_len, 30 },
    };

    epd_cam_len = to_epd(cam_unsecured, cam_unsecured_len, 24, epd_cam);
    epd_denm_len = to_epd(denm_unsecured, denm_unsecured_len, 24, epd_denm);
    epd_signed_len = to_epd(cam_secured, cam_secured_len, 26, epd_signed);
    epd_htc_len = to_epd(llc_htc, llc_htc_len, 30, epd_htc);

    /* epd_data, epd_qos, epd_qos_htc */
    check(same_decode(cam_unsecured, cam_unsecured_len, epd_cam, epd_cam_len) &&
            same_decode(denm_unsecured, denm_unsecured_len, epd_denm, epd_denm_len),
            "epd_data: the unsigned CAM and DENM in EPD (24-octet header) decode as their LLC/SNAP "
            "twins, framing 2 against 1");
    check(its_decode(epd_cam, epd_cam_len, &f) && f.framing == ITS_FRAMING_EPD && !f.qos &&
            f.station_id == 1234567 && its_message_type(&f) == ITS_MSG_CAM &&
            f.pdu == epd_cam + 70 && f.pdu_len == 43,
            "epd_data: the EPD CAM's PDU is 6 octets nearer the start");
    check(same_decode(cam_secured, cam_secured_len, epd_signed, epd_signed_len) &&
            its_decode(epd_signed, epd_signed_len, &f) && f.qos && f.secured &&
            (f.have & ITS_HAVE_SIGNER_ID) && same_hex(f.signer_id, 8, "127cff384ce0b890"),
            "epd_qos: the signed CAM in EPD (QoS, 26-octet header) decodes as its twin, signer and "
            "HashedId8 included");
    check(same_decode(llc_htc, llc_htc_len, epd_htc, epd_htc_len) &&
            its_decode(epd_htc, epd_htc_len, &f) && f.qos && f.station_id == 1234567,
            "epd_qos_htc: QoS data with HT control (30-octet header) in EPD decodes as its twin");

    /* epd_reject */
    memcpy(w, epd_cam, epd_cam_len);
    memcpy(llc, cam_unsecured, cam_unsecured_len);
    w[1] |= 0x01;
    llc[1] |= 0x01;
    check(!its_decode(w, epd_cam_len, &f) && f.have == 0 && its_decode(llc, cam_unsecured_len, &f),
            "epd_reject: ToDS: not EPD (in LLC/SNAP still ITS-G5, as before)");
    w[1] = 0x02;
    check(!its_decode(w, epd_cam_len, &f), "epd_reject: FromDS");
    w[1] = 0x00;
    w[16] = 0x02;
    llc[1] = 0x00;
    llc[16] = 0x02;
    check(!its_decode(w, epd_cam_len, &f) && its_decode(llc, cam_unsecured_len, &f),
            "epd_reject: address 3 not the wildcard BSSID (in LLC/SNAP still ITS-G5, as before)");
    w[16] = 0xff;
    w[21] = 0xfe;
    llc[16] = 0xff;
    llc[21] = 0xfe;
    check(!its_decode(w, epd_cam_len, &f) && its_decode(llc, cam_unsecured_len, &f),
            "epd_reject: address 3's last octet not the wildcard's (in LLC/SNAP still ITS-G5, as before)");
    w[21] = 0xff;
    w[1] = 0x80;
    llc[21] = 0xff;
    llc[1] = 0x80;
    check(!its_decode(w, epd_cam_len, &f) && its_decode(llc, cam_unsecured_len, &f),
            "epd_reject: a non-QoS frame with the order bit (in LLC/SNAP still ITS-G5, as before)");
    w[1] = 0x40;
    check(!its_decode(w, epd_cam_len, &f), "epd_reject: protected");
    w[1] = 0x00;
    w[25] = 0x46;
    check(!its_decode(w, epd_cam_len, &f), "epd_reject: ethertype 0x8946");
    w[25] = 0x47;
    w[24] = 0x88;
    check(!its_decode(w, epd_cam_len, &f), "epd_reject: ethertype 0x8847");
    w[24] = 0x89;
    w[26] = 0xf1;
    check(!its_decode(w, epd_cam_len, &f), "epd_reject: GeoNetworking version 15");
    w[26] = 0x11;
    check(its_decode(w, epd_cam_len, &f), "epd_reject: put back, the frame is ITS-G5 again");
    memcpy(w, epd_signed, epd_signed_len);
    memcpy(llc, cam_secured, cam_secured_len);
    w[24] |= 0x80;
    llc[24] |= 0x80;
    check(!its_decode(w, epd_signed_len, &f) && !its_decode(llc, cam_secured_len, &f),
            "epd_reject: A-MSDU Present, in EPD and in LLC/SNAP");
    memcpy(w, epd_htc, epd_htc_len);
    w[24] |= 0x80;
    check(!its_decode(w, epd_htc_len, &f), "epd_reject: A-MSDU Present with HT control");
    /* A 4-address QoS frame (ToDS and FromDS) in LLC/SNAP: its QoS control follows address 4, at
     * octet 30; address 4 starts with 0x82 here, whose bit 7 is no A-MSDU Present */
    memcpy(llc, cam_secured, 24);
    memcpy(llc + 24, "\x82\x11\x22\x33\x44\x55", 6);
    memcpy(llc + 30, cam_secured + 24, cam_secured_len - 24);
    llc[1] |= 0x03;
    n = cam_secured_len + 6;
    ok4 = its_decode(llc, n, &f) && f.qos && f.secured;
    llc[30] |= 0x80;
    check(ok4 && !its_decode(llc, n, &f), "epd_reject: a 4-address QoS frame in LLC/SNAP is ITS-G5 "
            "with A-MSDU Present (octet 30) clear, and not with it set");

    /* epd_cuts: false below the header, ethertype and basic header, true from there on, and
     * nothing read outside (decode_within, with the sanitizers) */
    for (i = 0; i < 3; i++) {
        for (n = 0; n <= *twins[i].len; n++, cuts++) {
            bool ok = its_decode(twins[i].frame, n, &f);

            cuts_ok += ok == (n >= twins[i].hdr + 6) && decode_within(twins[i].frame, n);
        }
    }
    check(cuts_ok == cuts, "epd_cuts: %zu cuts of the 24, 26 and 30-octet EPD frames: none below "
            "header + 6 is ITS-G5, every one from there on is, none read outside", cuts);
}

static void test_duration(void) {
    static const uint16_t values[6] = { 0, 1, 2, 17, 0x8001, 0xffff };
    static const uint8_t multicast[6] = { 0x01, 0x00, 0x5e, 0x00, 0x00, 0x01 };
    struct buf w;
    struct its_frame f;
    size_t i;
    bool ok = true;

    for (i = 0; i < 6; i++) {
        frame(&w, ITS_NH_BTP_B, ITS_HT_SHB, 1, 1, ITS_PORT_CAM, pdu_cam, sizeof(pdu_cam));
        w.b[2] = (uint8_t) values[i];
        w.b[3] = (uint8_t) (values[i] >> 8);
        ok = ok && its_decode(w.b, w.len, &f) && f.duration_id == values[i];
        ok = ok && its_decode(epd_cam, epd_cam_len, &f) && f.duration_id == 0;
    }
    check(ok, "duration_fields: Duration/ID 0, 1, 2, 17, 0x8001 and 0xffff read as sent, little-endian");
    frame(&w, ITS_NH_BTP_B, ITS_HT_SHB, 1, 1, ITS_PORT_CAM, pdu_cam, sizeof(pdu_cam));
    ok = its_decode(w.b, w.len, &f) && f.group_addressed;
    memcpy(w.b + 4, multicast, 6);
    ok = ok && its_decode(w.b, w.len, &f) && f.group_addressed;
    memcpy(w.b + 4, mac_a, 6);
    check(ok && its_decode(w.b, w.len, &f) && !f.group_addressed && f.framing == ITS_FRAMING_LLC_SNAP,
            "duration_fields: group-addressed to ff:ff:ff:ff:ff:ff and 01:00:5e:00:00:01, not to "
            "02:11:22:33:44:55");
    check(its_decode(cam_secured, cam_secured_len, &f) && f.duration_id == 0 && f.group_addressed &&
            its_decode(epd_signed, epd_signed_len, &f) && f.duration_id == 0 && f.group_addressed,
            "duration_fields: the signed CAM, in LLC/SNAP and in EPD: Duration/ID 0, broadcast");
    check(!its_decode(cam_unsecured, 20, &f) && f.duration_id == 0 && !f.group_addressed &&
            f.framing == 0, "duration_fields: cleared with the rest when the frame is not ITS-G5");
}

/* The 16 FCS-failed frames that the NGV test tools' 802.11p receiver model (a whole clause 17
 * receive chain) delivered for 16 NGV PPDUs (tools/rf-testgen/vectors/ngv/ngv_as_11p.pcap, MIT):
 * the L-SIG LENGTH, the first 7 octets, and what the NGV-SIG said. Records 11 and 14 are records
 * 10 and 13 heard on 5910 MHz, the upper half of the 20 MHz PPDU. No sample capture's bytes here. */
static const struct ngv_vector {
    unsigned int mhz, length;
    const char *prefix;
    uint32_t sig;
    uint8_t bw, mcs, ltf, midamble, ldpc_extra;
    uint16_t n_sym, n_sym_init, n_ma;
    uint32_t txtime;
} ngv_vectors[16] = {
    { 5900, 144, "95626e1ceec011", 0x03a900, 10, 0, ITS_NGV_LTF_2X, 8, 1, 40, 39, 4, 432 },
    { 5900, 324, "9762ab1eee0513", 0x016c00, 10, 0, ITS_NGV_LTF_1X, 4, 1, 91, 90, 22, 912 },
    { 5900, 189, "2f5c3d8b151db9", 0x016208, 10, 1, ITS_NGV_LTF_2X, 16, 0, 56, 56, 3, 552 },
    { 5900, 48, "957aee1ff64012", 0x002918, 10, 3, ITS_NGV_LTF_2X, 8, 1, 11, 10, 1, 176 },
    { 5900, 57, "2f74f2883dd2ba", 0x02ad20, 10, 4, ITS_NGV_LTF_1X, 8, 1, 14, 13, 1, 200 },
    { 5900, 30, "e127d236216144", 0x022528, 10, 5, ITS_NGV_LTF_1X, 8, 0, 6, 6, 0, 128 },
    { 5900, 57, "2f6c31892511bb", 0x036e38, 10, 7, ITS_NGV_LTF_1X, 16, 1, 15, 14, 0, 200 },
    { 5900, 27, "5b7982a1babfec", 0x00ed40, 10, 8, ITS_NGV_LTF_1X, 8, 1, 5, 4, 0, 120 },
    { 5900, 297, "2f2c328b6512b9", 0x016d78, 10, 15, ITS_NGV_LTF_2X_REP, 8, 1, 78, 77, 9, 840 },
    { 5900, 405, "2d2cfb8865dbba", 0x02a478, 10, 15, ITS_NGV_LTF_2X_REP, 4, 0, 90, 90, 22, 1128 },
    { 5900, 78, "e10b1e360dad44", 0x02e904, 20, 0, ITS_NGV_LTF_2X, 8, 1, 20, 19, 2, 256 },
    { 5910, 78, "e10b1e360dad44", 0x02e904, 20, 0, ITS_NGV_LTF_2X, 8, 1, 20, 19, 2, 256 },
    { 5900, 42, "e32b1a372da945", 0x03ed24, 20, 4, ITS_NGV_LTF_1X, 8, 1, 9, 8, 1, 160 },
    { 5900, 30, "e1439935452a47", 0x016e4c, 20, 9, ITS_NGV_LTF_1X, 16, 1, 6, 5, 0, 128 },
    { 5910, 30, "e1439935452a47", 0x016e4c, 20, 9, ITS_NGV_LTF_1X, 16, 1, 6, 5, 0, 128 },
    { 5900, 291, "5b4587a386baee", 0x02e87c, 20, 15, ITS_NGV_LTF_2X, 4, 1, 75, 74, 18, 824 },
};

/* A frame of length octets with v's 7 octets first, and filler after them, in a buffer of its own
 * size (the sanitizers catch a read past it) */
static uint8_t *ngv_frame(const struct ngv_vector *v, size_t length) {
    uint8_t *p = (uint8_t *) malloc(length > 0 ? length : 1);
    size_t i;

    for (i = 0; i < length; i++)
        p[i] = (uint8_t) (0x5a + 31 * i);
    unhex(v->prefix, p, length < 7 ? length : 7);
    return p;
}

static bool vector_fields(const struct ngv_vector *v, const struct its_ngv_sig *s) {
    return s->sig == v->sig && s->phy_version == 0 && s->bw_mhz == v->bw && s->mcs == v->mcs &&
        s->nss == 1 && s->ltf == v->ltf && s->midamble == v->midamble &&
        s->ldpc_extra == v->ldpc_extra && s->ltf_rep == 0 && s->n_ltf == 1 && s->b13 == 1 &&
        s->crc_ok && s->tail_ok && !s->reserved && !s->filtered && s->valid && !s->ndp &&
        s->l_length == v->length && s->n_sym == v->n_sym && s->n_sym_init == v->n_sym_init &&
        s->n_ma == v->n_ma && s->txtime_us == v->txtime && s->octet6_ok;
}

/* What an 802.11p receiver delivers first for an NGV PPDU of LENGTH length and NGV-SIG sig, built
 * forward, from the transmitter's side: the L-SIG, the NGV-SIG and the NGV-SIG again, as the
 * receiver decodes them, descrambled from the state their first 7 bits give, from the 17th bit on */
static void ngv_prefix(size_t length, uint32_t sig, uint8_t out[7]) {
    uint8_t stream[72];
    unsigned int i, state = 0, parity = 0;

    memset(stream, 0, sizeof(stream));
    stream[0] = 1;
    stream[1] = 1;
    stream[3] = 1;
    for (i = 0; i < 12; i++)
        stream[5 + i] = (uint8_t) ((length >> i) & 1);
    for (i = 0; i < 17; i++)
        parity ^= stream[i];
    stream[17] = (uint8_t) parity;
    for (i = 0; i < 24; i++)
        stream[24 + i] = stream[48 + i] = (uint8_t) ((sig >> i) & 1);
    for (i = 0; i < 7; i++)
        state |= (unsigned int) stream[i] << (6 - i);
    memset(out, 0, 7);
    for (i = 7; i < 72; i++) {
        unsigned int fb = ((state >> 6) ^ (state >> 3)) & 1;

        state = ((state << 1) & 0x7e) | fb;
        if (i >= 16)
            out[(i - 16) / 8] |= (uint8_t) ((stream[i] ^ fb) << ((i - 16) % 8));
    }
}

static void test_ngv_vectors(void) {
    size_t i;
    unsigned int strict_ok = 0, relaxed_ok = 0, stripped_ok = 0, forward_ok = 0, unknown_ok = 0;

    for (i = 0; i < 16; i++) {
        const struct ngv_vector *v = &ngv_vectors[i];
        uint8_t *p = ngv_frame(v, v->length), built[7];
        struct its_ngv_sig s;

        strict_ok += its_ngv_signature(p, v->length, v->length, 6, true, &s) && vector_fields(v, &s);
        relaxed_ok += its_ngv_signature(p, v->length, v->length, 6, false, &s) && vector_fields(v, &s);
        unknown_ok += its_ngv_signature(p, v->length, v->length, 0, true, &s) && vector_fields(v, &s);
        free(p);
        /* with the FCS left out (and with only the 7 octets) the frame is the same NGV PPDU */
        p = ngv_frame(v, v->length - 4);
        stripped_ok += its_ngv_signature(p, v->length - 4, v->length, 6, true, &s) && vector_fields(v, &s);
        free(p);
        p = ngv_frame(v, 7);
        stripped_ok += its_ngv_signature(p, 7, v->length, 6, false, &s) && vector_fields(v, &s);
        free(p);
        ngv_prefix(v->length, v->sig, built);
        forward_ok += same_hex(built, 7, v->prefix);
    }
    check(strict_ok == 16 && relaxed_ok == 16 && unknown_ok == 16,
            "ngv_sig_vectors: all 16 match, strict, relaxed and at an unknown rate, every field as the "
            "NGV-SIG and LENGTH say (%u, %u, %u)", strict_ok, relaxed_ok, unknown_ok);
    check(stripped_ok == 32, "ngv_sig_stripped: the 16 with the FCS left out, and with 7 octets alone, "
            "of the same LENGTH: the same (%u of 32)", stripped_ok);
    check(forward_ok == 16, "ngv_sig_vectors: the 7 octets built forward from LENGTH and NGV-SIG are the "
            "receiver model's (%u of 16)", forward_ok);

    /* The NGV ranging NDP that tests/kismet_e2e.sh replays (its ngvpcap case): NGV-SIG 01b100 (10 MHz,
     * NGV-MCS 0, 2x, midamble 8, LTF repetition: 2 NGV-LTFs) at LENGTH 15, as built forward */
    {
        uint8_t built[7];
        struct its_ngv_sig s;
        bool ok;

        ngv_prefix(15, 0x01b100, built);
        ok = same_hex(built, 7, "5b39dea0fae3ed") && its_ngv_signature(built, 7, 15, 6, true, &s) &&
            s.ndp && s.octet6_ok && s.n_sym == 0 && s.n_ltf == 2 && s.bw_mhz == 10 && s.mcs == 0;
        check(ok, "ngv_sig_ndp: the e2e test's NDP, 5b39dea0fae3ed at LENGTH 15, is an NGV ranging NDP, strict");
    }
}

/* its_ngv_signature() refuses, and clears out: s is filled with 0xff before the call */
static bool ngv_refused(const uint8_t *p, size_t avail, size_t length, unsigned int rate, bool strict) {
    struct its_ngv_sig s;
    const uint8_t *b = (const uint8_t *) &s;
    size_t i;
    bool ok;

    memset(&s, 0xff, sizeof(s));
    ok = !its_ngv_signature(p, avail, length, rate, strict, &s);
    for (i = 0; i < sizeof(s); i++)
        ok = ok && b[i] == 0;
    return ok;
}

static void test_ngv_rejects(void) {
    const struct ngv_vector *v = &ngv_vectors[0];
    uint8_t *p = ngv_frame(v, v->length), *q;
    struct its_ngv_sig s;
    unsigned int flips = 0, still = 0, o6_relaxed = 0, o6_strict = 0;
    size_t i, b;
    bool ok;

    check(ngv_refused(p, v->length, v->length, 9, false) && ngv_refused(p, v->length, v->length, 12, false) &&
            its_ngv_signature(p, v->length, v->length, 0, false, &s),
            "ngv_sig_rejects: at 4.5 or 6 Mb/s no NGV PPDU (out cleared); at an unknown rate, as at 3");
    ok = ngv_refused(p, 7, v->length + 1, 6, false) && ngv_refused(p, 7, v->length + 3, 6, false) &&
        ngv_refused(p, 7, v->length - 3, 6, false) && ngv_refused(p, 6, v->length, 6, false) &&
        ngv_refused(p, v->length, v->length - 3, 6, false) &&
        ngv_refused(NULL, v->length, v->length, 6, false) &&
        its_ngv_signature(p, v->length, v->length, 6, false, NULL);
    check(ok, "ngv_sig_rejects: the same octets at another LENGTH (+1, +3, -3), fewer than 7 octets, "
            "more octets than the LENGTH, NULL: none, out cleared; a NULL out still gives the answer");
    free(p);
    /* More octets than the LENGTH, and nothing else wrong: vector 0's 144 octets and one more */
    p = ngv_frame(v, v->length + 1);
    check(its_ngv_signature(p, v->length, v->length, 6, true, &s) &&
            ngv_refused(p, v->length + 1, v->length, 6, false),
            "ngv_sig_rejects: vector 0 with the %u octets of its LENGTH is one, with one octet more none",
            (unsigned) v->length);
    free(p);
    q = (uint8_t *) malloc(6);
    memset(q, 0, 6);
    check(ngv_refused(q, 6, 6, 6, false) && ngv_refused(q, 6, 9, 6, false) &&
            ngv_refused(q, 0, 0, 0, false), "ngv_sig_rejects: LENGTH 6, and 0, are none");
    free(q);
    q = (uint8_t *) malloc(4098);
    memset(q, 0, 4098);
    unhex(v->prefix, q, 7);
    check(ngv_refused(q, 4098, 4098, 6, false) && ngv_refused(q, 7, 4098, 6, false),
            "ngv_sig_rejects: LENGTH 4098, over the L-SIG's 4095, is none");
    free(q);

    for (i = 0; i < 16; i++) {
        v = &ngv_vectors[i];
        for (b = 0; b < 56; b++) {
            p = ngv_frame(v, v->length);
            p[b / 8] ^= (uint8_t) (1u << (b % 8));
            if (b < 48) {
                flips++;
                still += its_ngv_signature(p, v->length, v->length, 6, false, &s);
            } else {
                o6_relaxed += its_ngv_signature(p, v->length, v->length, 6, false, &s) && !s.octet6_ok &&
                    s.sig == v->sig;
                o6_strict += !ngv_refused(p, v->length, v->length, 6, true);
            }
            free(p);
        }
    }
    check(flips == 768 && still == 0, "ngv_sig_rejects: none of the %u single-bit flips in octets 0-5 "
            "of the 16 is an NGV PPDU (%u)", flips, still);
    check(o6_relaxed == 128 && o6_strict == 0, "ngv_sig_rejects: each of the 128 flips in octet 6 is one "
            "when relaxed, with octet6_ok 0 (%u), and none when strict (%u)", o6_relaxed, o6_strict);
    p = ngv_frame(&ngv_vectors[0], 144);
    p[1] ^= 0x01;
    check(!its_ngv_signature(p, 144, 144, 6, false, &s), "ngv_sig_rejects: vector 0 with octet 1 "
            "bit 0 flipped (the fake board's decoy, G1) is none");
    free(p);
}

/* An NGV-SIG word of B0-B13 bits with its right CRC and a zero tail */
static uint32_t ngv_word(uint32_t b0_13) {
    struct its_ngv_sig s;
    uint32_t crc;

    for (crc = 0; crc < 16; crc++) {
        its_ngv_parse_sig(b0_13 | crc << 14, &s);
        if (s.crc_ok)
            return b0_13 | crc << 14;
    }
    return b0_13;
}

/* B0-B13 from the fields (Table 32-10) */
#define NGV_BITS(version, bw20, mcs, nss2, mid, b10, b11, b12, b13)     ((uint32_t) (version) | (uint32_t) (bw20) << 2 | (uint32_t) (mcs) << 3 | (uint32_t) (nss2) << 7 |      (uint32_t) (mid) << 8 | (uint32_t) (b10) << 10 | (uint32_t) (b11) << 11 | (uint32_t) (b12) << 12 |      (uint32_t) (b13) << 13)

static void test_ngv_words(void) {
    /* every way an NGV-SIG with a good CRC and tail is still no NGV-SIG of an NGV PPDU */
    static const struct {
        uint32_t bits;
        const char *what;
        bool reserved, filtered;
    } classes[] = {
        { NGV_BITS(0, 0, 0, 0, 1, 0, 0, 0, 0), "B13 (reserved) 0", true, false },
        { NGV_BITS(0, 0, 0, 0, 3, 0, 0, 0, 1), "midamble code 3", true, false },
        { NGV_BITS(0, 0, 9, 0, 1, 0, 0, 0, 1), "NGV-MCS 9 at 10 MHz", true, false },
        { NGV_BITS(0, 1, 10, 0, 1, 0, 0, 0, 1), "NGV-MCS 10 at 20 MHz", true, false },
        { NGV_BITS(0, 0, 14, 0, 1, 0, 0, 0, 1), "NGV-MCS 14 at 10 MHz", true, false },
        { NGV_BITS(0, 1, 15, 1, 1, 0, 0, 0, 1), "NGV-MCS 15 with 2 streams", true, false },
        { NGV_BITS(0, 0, 15, 0, 1, 0, 0, 0, 1), "2x-rep with B10 0", true, false },
        { NGV_BITS(0, 0, 3, 1, 1, 1, 0, 0, 1), "2 streams with NGV-LTF-1x", true, false },
        { NGV_BITS(0, 0, 1, 0, 1, 0, 0, 1, 1), "LTF repetition with NGV-MCS 1", true, false },
        { NGV_BITS(0, 0, 0, 0, 1, 1, 0, 1, 1), "LTF repetition with NGV-LTF-1x", true, false },
        { NGV_BITS(0, 0, 0, 0, 1, 0, 1, 1, 1), "LTF repetition with the LDPC extra symbol", true, false },
        { NGV_BITS(1, 0, 0, 0, 1, 0, 0, 0, 1), "PHY version 1", false, true },
        { NGV_BITS(3, 0, 0, 0, 1, 0, 0, 0, 1), "PHY version 3", false, true },
    };
    uint32_t w, count = 0;
    struct its_ngv_sig s;
    size_t i;
    unsigned int ok_classes = 0, tried = 0;

    for (i = 0; i < sizeof(classes) / sizeof(classes[0]); i++) {
        size_t l;
        bool any = false, shape;

        w = ngv_word(classes[i].bits);
        shape = !its_ngv_parse_sig(w, &s) && s.crc_ok && s.tail_ok && s.reserved == classes[i].reserved &&
            s.filtered == classes[i].filtered;
        /* and no LENGTH makes a frame of it an NGV PPDU */
        for (l = 9; l <= 300; l += 3) {
            uint8_t pre[7];
            struct its_ngv_sig m;

            ngv_prefix(l, w, pre);
            any = any || its_ngv_signature(pre, 7, l, 6, false, &m);
        }
        tried++;
        ok_classes += shape && !any;
        if (!shape || any)
            printf("     class %s: word %06x reserved %d filtered %d crc %d, a LENGTH took it: %d\n",
                    classes[i].what, (unsigned) w, s.reserved, s.filtered, s.crc_ok, any);
    }
    check(ok_classes == tried, "ngv_words: %u invalid word classes (B13 0, midamble code 3, NGV-MCS 9 at "
            "10 MHz, 10 and 14, 15 with 2 streams, 2x-rep with B10 0, 2 streams with 1x, three LTF "
            "repetition misuses, PHY version 1 and 3) are reserved or filtered, with a good CRC, and no "
            "frame of them matches", tried);
    w = ngv_word(NGV_BITS(0, 0, 0, 0, 1, 0, 1, 0, 1));
    its_ngv_parse_sig(w ^ (1u << 14), &s);
    check(!s.crc_ok && !s.valid && !s.reserved, "ngv_words: a CRC bit flipped: not valid, crc_ok 0");
    its_ngv_parse_sig(w | (1u << 20), &s);
    check(!s.tail_ok && !s.valid && s.crc_ok, "ngv_words: a tail bit set: not valid, tail_ok 0");
    check(its_ngv_parse_sig(w | 0xff000000u, &s) && s.sig == w,
            "ngv_words: bits above the 24th are ignored");
    check(its_ngv_parse_sig(ngv_vectors[8].sig, &s) && s.ltf == ITS_NGV_LTF_2X_REP && s.b10 == 1 &&
            its_ngv_parse_sig(ngv_vectors[15].sig, &s) && s.ltf == ITS_NGV_LTF_2X && s.mcs == 15 &&
            s.bw_mhz == 20, "ngv_words: NGV-MCS 15 is 2x-rep at 10 MHz, its B10 1, and 2x at 20 MHz");

    /* ngv_parse_count: every 24-bit word */
    for (w = 0; w < (1u << 24); w++)
        count += its_ngv_parse_sig(w, NULL);
    check(count == 372, "ngv_parse_count: %u of the 2^24 NGV-SIG words are valid (372: 360 with a data "
            "field, 12 NDP words with LTF repetition)", (unsigned) count);
}

/* ngv_len_counts: the valid words a conformant transmitter can send at each LENGTH, which the
 * signature therefore takes, of frames built from every valid word: the reference's counts */
/* The FNV-1a sum over the 211048 (word, LENGTH, n_sym, n_ma, NDP) of test_ngv_lengths, each a
 * little-endian 32-bit value: the C port's, whose every pair equals the Python reference's
 * ngv_signature() (tools/rf-testgen/ngv, require_conformant=True) */
#define NGV_PLAN_SUM 0x47733643u

static void test_ngv_lengths(void) {
    static const struct {
        size_t length;
        unsigned int words;
    } want[] = {
        { 9, 0 }, { 12, 6 }, { 15, 30 }, { 18, 156 }, { 21, 219 }, { 24, 174 }, { 27, 77 },
        { 30, 206 }, { 300, 161 }, { 4095, 161 },
    };
    static uint32_t valid[372];
    /* An NGV-LTF's length in 0.1 us at 10 MHz, by ITS_NGV_LTF_*: 2x 6.4 + 1.6, 1x 3.2 + 1.6, and
     * 2x with repetition 14.4 */
    static const unsigned long ltf_100ns[3] = { 80, 48, 144 };
    unsigned int n = 0, i, j, all_ok = 1, ndp = 0;
    unsigned long total = 0, plan_bad = 0;
    uint32_t w, sum = 2166136261u;
    size_t l;

    for (w = 0; w < (1u << 14); w++) {
        uint32_t word = ngv_word(w);

        if (its_ngv_parse_sig(word, NULL) && n < 372)
            valid[n++] = word;
    }
    for (l = 9; l <= 4095; l += 3) {
        unsigned int at = 0;

        for (i = 0; i < n; i++) {
            uint8_t pre[7];
            struct its_ngv_sig s;

            ngv_prefix(l, valid[i], pre);
            if (its_ngv_signature(pre, 7, l, 6, true, &s)) {
                unsigned long tl = (unsigned long) s.n_ltf * ltf_100ns[s.ltf % 3];
                /* After the L-SIG: RL-SIG, NGV-SIG, RNGV-SIG and NGV-STF (32 us), the NGV-LTFs,
                 * the data symbols (8 us each) and a midamble as long as the NGV-LTFs after every
                 * midamble data symbols but the last; the LENGTH is 3 for every 8 us of it, less
                 * 3, and TXTIME follows from it */
                unsigned long t = 320 + tl + 80ul * s.n_sym + tl * s.n_ma;
                uint32_t v[5];
                unsigned int k;

                v[0] = valid[i];
                v[1] = (uint32_t) l;
                v[2] = s.n_sym;
                v[3] = s.n_ma;
                v[4] = s.ndp;
                at++;
                ndp += s.ndp;
                if (!s.ndp && (s.midamble == 0 || s.n_sym < 1 || s.n_ma != (s.n_sym - 1) / s.midamble ||
                        (t + 79) / 80 * 3 - 3 != l || s.txtime_us != (l + 3) / 3 * 8 + 40)) {
                    if (plan_bad++ < 3)
                        printf("     LENGTH %u, NGV-SIG %06x: n_sym %u, n_ma %u, midamble %u\n",
                                (unsigned) l, (unsigned) valid[i], s.n_sym, s.n_ma, s.midamble);
                }
                for (k = 0; k < 20; k++)
                    sum = (sum ^ (uint8_t) (v[k / 4] >> (8 * (k % 4)))) * 16777619u;
            }
        }
        total += at;
        for (j = 0; j < sizeof(want) / sizeof(want[0]); j++) {
            if (want[j].length == l && want[j].words != at) {
                all_ok = 0;
                printf("     LENGTH %u: %u words, the reference %u\n", (unsigned) l, at, want[j].words);
            }
        }
    }
    check(n == 372 && all_ok, "ngv_len_counts: of the %u valid words, 0 at LENGTH 9, 6 at 12, 30 at "
            "15, 156 at 18, 219 at 21, 174 at 24, 77 at 27, 206 at 30, 161 at 300 and at 4095", n);
    check(total == 211048 && ndp == 24, "ngv_len_counts: %lu (word, LENGTH) pairs over every LENGTH "
            "from 9 to 4095 (the reference: 211048), %u of them NDPs (12 with LTF repetition, 12 "
            "without)", total, ndp);
    check(plan_bad == 0, "ngv_len_plan: in every data pair, n_ma = (n_sym - 1) / midamble, the LENGTH "
            "rebuilt from n_sym, n_ma and the NGV-LTFs is the one tried, and TXTIME follows it (%lu not)",
            plan_bad);
    check(sum == NGV_PLAN_SUM, "ngv_len_plan: the FNV-1a sum of every (word, LENGTH, n_sym, n_ma, NDP) "
            "is %08x (the reference's: %08x)", (unsigned) sum, (unsigned) NGV_PLAN_SUM);
}

static void test_ngv_length(void) {
    /* avail 3..20, the FCS kept and not: the LENGTH (0 none), and whether it is the other way's */
    static const unsigned int kept[18][2] = {
        { 0, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 }, { 12, 1 }, { 9, 0 }, { 0, 0 }, { 15, 1 },
        { 12, 0 }, { 0, 0 }, { 18, 1 }, { 15, 0 }, { 0, 0 }, { 21, 1 }, { 18, 0 }, { 0, 0 }, { 24, 1 },
    };
    static const unsigned int stripped[18][2] = {
        { 0, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 }, { 12, 0 }, { 9, 1 }, { 0, 0 }, { 15, 0 },
        { 12, 1 }, { 0, 0 }, { 18, 0 }, { 15, 1 }, { 0, 0 }, { 21, 0 }, { 18, 1 }, { 0, 0 }, { 24, 0 },
    };
    unsigned int ok = 0;
    size_t a;
    bool alt;

    for (a = 3; a <= 20; a++) {
        size_t l = its_ngv_length(a, true, &alt);

        ok += l == kept[a - 3][0] && alt == (kept[a - 3][1] != 0);
        l = its_ngv_length(a, false, &alt);
        ok += l == stripped[a - 3][0] && alt == (stripped[a - 3][1] != 0);
    }
    check(ok == 36, "ngv_length: avail 3 to 20, FCS kept and not, the LENGTH and the alternate flag "
            "(%u of 36)", ok);
    check(its_ngv_length(4095, true, &alt) == 4095 && !alt && its_ngv_length(4092, false, &alt) == 4092 &&
            alt && its_ngv_length(4093, true, &alt) == 0 && !alt && its_ngv_length(9, true, NULL) == 9 &&
            its_ngv_length(0, false, &alt) == 0,
            "ngv_length: 4095 at most (4096 and 4097 are no LENGTH); alternate may be NULL");
    check(strcmp(its_ngv_ltf_name(ITS_NGV_LTF_2X), "2x") == 0 &&
            strcmp(its_ngv_ltf_name(ITS_NGV_LTF_1X), "1x") == 0 &&
            strcmp(its_ngv_ltf_name(ITS_NGV_LTF_2X_REP), "2x-rep") == 0 && its_ngv_ltf_name(3) == NULL,
            "ngv_length: the NGV-LTF names");
}

/* --------------------------------------------------------------------------------------------
 * Nothing read outside the frame: every frame cut at every byte, and changed at random */

/* The frame is copied to a buffer of its own size, so that a read past its end is one past an
 * allocation, which the address sanitizer (run_its.sh builds with it) reports */
static bool decode_within(const uint8_t *data, size_t len) {
    uint8_t *copy = (uint8_t *) malloc(len > 0 ? len : 1);
    struct its_frame f;
    struct its_cam cam;
    struct its_denm denm;
    bool ok = true;

    memcpy(copy, data, len);
    if (its_decode(copy, len, &f)) {
        if (f.pdu != NULL)
            ok = f.pdu >= copy && f.pdu + f.pdu_len <= copy + len;
        if (f.certificate != NULL)
            ok = ok && f.certificate >= copy && f.certificate + f.certificate_len <= copy + len;
        if (f.have & ITS_HAVE_BTP) {
            its_decode_cam(f.pdu, f.pdu_len, &cam);
            its_decode_denm(f.pdu, f.pdu_len, &denm);
        }
        its_message_type(&f);
    }
    /* any bytes as a CAM or a DENM, and as a frame that failed its FCS (an NGV PPDU?) */
    its_decode_cam(copy, len, &cam);
    its_decode_denm(copy, len, &denm);
    {
        struct its_ngv_sig s;
        bool alt;
        size_t l = its_ngv_length(len, true, &alt);

        its_ngv_signature(copy, len, l > 0 ? l : len, 6, false, &s);
    }
    free(copy);
    return ok;
}

static uint32_t rng = 0x2545f491;

static uint32_t next_random(void) {
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

/* Returns how many of the decodes kept within the frame, of how many (*runs). The bytes changed
 * are after the 802.11 header, so a frame of no more than that (an ACK, a null data frame) is
 * only cut. */
static size_t robustness(const uint8_t *data, size_t len, unsigned int mutations, size_t *runs) {
    uint8_t buf[4096];
    size_t cut, ok = 0;
    unsigned int i;

    for (cut = 0; cut <= len; cut++, (*runs)++)
        ok += decode_within(data, cut);
    if (len > sizeof(buf) || len <= 24)
        return ok;
    for (i = 0; i < mutations; i++, (*runs)++) {
        unsigned int k, changes = 1 + next_random() % 4;

        memcpy(buf, data, len);
        for (k = 0; k < changes; k++)
            buf[24 + next_random() % (len - 24)] = (uint8_t) next_random();
        ok += decode_within(buf, len);
    }
    return ok;
}

static void test_robustness(void) {
    /* Frames a capture has between the ITS-G5 ones, as short as 802.11 frames get: an ACK, and a
     * null data frame that is nothing but its header */
    static const uint8_t ack[10] = { 0xd4, 0x00, 0x00, 0x00, 0x02, 0x1a, 0x2b, 0x3c, 0x4d, 0x5e };
    static const uint8_t null_data[24] = { 0x48, 0x01 };
    struct buf w, hi, signer;
    size_t runs = 0, ok = 0;

    ok += robustness(ack, sizeof(ack), 100, &runs);
    ok += robustness(null_data, sizeof(null_data), 100, &runs);
    ok += robustness(cam_unsecured, cam_unsecured_len, 3000, &runs);
    ok += robustness(denm_unsecured, denm_unsecured_len, 3000, &runs);
    ok += robustness(cam_secured, cam_secured_len, 3000, &runs);
    frame(&w, ITS_NH_BTP_B, ITS_HT_GUC, 1, 1, ITS_PORT_CAM, pdu_cam, sizeof(pdu_cam));
    ok += robustness(w.b, w.len, 1000, &runs);
    header_info(&hi, 0x7c, 36, 1);
    signer.len = 0;
    put8(&signer, 0x81);
    put8(&signer, 0x01);
    put8(&signer, 0x01);
    certificate(&signer, 0x80, 0x84, false);
    signed_frame(&w, 0x60, pdu_cam, sizeof(pdu_cam), &hi, &signer);
    ok += robustness(w.b, w.len, 3000, &runs);
    /* the EPD frames of 802.11bd, with each of the three 802.11 header lengths */
    ok += robustness(epd_cam, epd_cam_len, 3000, &runs);
    ok += robustness(epd_signed, epd_signed_len, 3000, &runs);
    ok += robustness(epd_htc, epd_htc_len, 3000, &runs);
    check(ok == runs, "%zu cut or changed frames decoded, none outside the frame", runs);
}

/* --------------------------------------------------------------------------------------------
 * pcap files */

static uint32_t rd32(const uint8_t *p, bool swap) {
    return swap ? ((uint32_t) p[0] << 24 | (uint32_t) p[1] << 16 | (uint32_t) p[2] << 8 | p[3]) :
        ((uint32_t) p[3] << 24 | (uint32_t) p[2] << 16 | (uint32_t) p[1] << 8 | p[0]);
}

/* The 802.11 frame in a radiotap record: after the header, without the FCS when its Flags say
 * it is there (the board's never are); *flags gets the Flags (0 when there are none), *rate the
 * Rate in 500 kb/s (0 when there is none) */
static bool from_radiotap(const uint8_t **data, size_t *len, unsigned int *flags, unsigned int *rate) {
    const uint8_t *rt = *data;
    size_t hdr_len, pos = 8;
    uint32_t present, word;

    *flags = 0;
    *rate = 0;
    if (*len < 8 || rt[0] != 0)
        return false;
    hdr_len = (size_t) rt[2] | (size_t) rt[3] << 8;
    present = rd32(rt + 4, false);
    if (hdr_len < 8 || hdr_len > *len)
        return false;
    for (word = present; word & (1u << 31); pos += 4) {
        if (pos + 4 > hdr_len)
            return false;
        word = rd32(rt + pos, false);
    }
    if (present & 1)                    /* TSFT, aligned to 8 */
        pos = (pos + 7) / 8 * 8 + 8;
    if ((present & 2) && pos < hdr_len)
        *flags = rt[pos++];
    if ((present & 4) && pos < hdr_len)
        *rate = rt[pos] & 0x7f;
    if ((*flags & 0x10) && !(*flags & 0x40) && *len - hdr_len >= 4)
        *len -= 4;
    *data = rt + hdr_len;
    *len -= hdr_len;
    return true;
}

static void hexs(char *out, const uint8_t *p, size_t n, const char *sep) {
    size_t i;

    out[0] = '\0';
    for (i = 0; i < n; i++)
        sprintf(out + strlen(out), "%s%02x", i > 0 ? sep : "", p[i]);
}

static void dump(unsigned long n, const struct its_frame *f) {
    struct its_cam cam;
    struct its_denm denm;
    char ta[32], id[32];
    uint8_t type = its_message_type(f);
    const char *name = its_message_name(type);
    bool have_cam = (f->have & ITS_HAVE_BTP) && its_decode_cam(f->pdu, f->pdu_len, &cam);
    bool have_denm = (f->have & ITS_HAVE_BTP) && its_decode_denm(f->pdu, f->pdu_len, &denm);

    hexs(ta, f->transmitter, 6, ":");
    hexs(id, f->signer_id, 8, "");
    printf("%lu\t%s\t%u\t%s\t", n, ta, (unsigned int) f->secured, its_header_type_name(f->header_type) ?
            its_header_type_name(f->header_type) : "-");
    if (f->have & ITS_HAVE_POSITION)
        printf("%u\t%d\t%d\t%d\t%u\t", f->station_type, f->latitude, f->longitude, f->speed,
                f->heading);
    else
        printf("-\t-\t-\t-\t-\t");
    printf("%u\t%u\t%u\t", f->remaining_hops, f->max_hops, (unsigned int) f->forwarded);
    if (f->have & ITS_HAVE_BTP)
        printf("%u\t", f->btp_port);
    else
        printf("-\t");
    printf("%s\t", name != NULL ? name : "-");
    if (f->have & ITS_HAVE_PDU_HEADER)
        printf("%u\t", f->station_id);
    else
        printf("-\t");
    if (f->have & ITS_HAVE_ITS_AID)
        printf("%u\t", f->its_aid);
    else
        printf("-\t");
    printf("%u\t%s\t", f->signer, (f->have & ITS_HAVE_SIGNER_ID) ? id : "-");
    if (have_cam && (cam.flags & ITS_CAM_BASIC))
        printf("%u\t%d\t%d\t%d\t", cam.station_type, cam.latitude, cam.longitude, cam.altitude);
    else
        printf("-\t-\t-\t-\t");
    if (have_cam && (cam.flags & ITS_CAM_HF))
        printf("%u\t%u\t%u\t%u\t", cam.heading, cam.speed, cam.vehicle_length, cam.vehicle_width);
    else
        printf("-\t-\t-\t-\t");
    if (have_denm && (denm.flags & ITS_DENM_SITUATION))
        printf("%u\t%u\t%u", denm.cause, denm.sub_cause, denm.validity_duration);
    else
        printf("-\t-\t-");
    printf("\t%u\n", (unsigned int) f->truncated);
}

static void run_pcap(const char *path, bool dumping) {
    FILE *fp = fopen(path, "rb");
    uint8_t ghdr[24], rhdr[16], *rec = NULL;
    unsigned long frames = 0, its = 0, cams = 0, denms = 0, secured = 0, signer_ids = 0;
    unsigned long bad_fcs = 0, ngv = 0, ngv_strict = 0, dur2 = 0, dur0 = 0, epd = 0;
    size_t runs = 0, ok = 0;
    uint32_t linktype;
    bool swap;

    if (fp == NULL || fread(ghdr, 1, 24, fp) != 24) {
        check(false, "%s: a pcap file", path);
        if (fp != NULL)
            fclose(fp);
        return;
    }
    swap = ghdr[0] == 0xa1 && ghdr[1] == 0xb2;
    linktype = rd32(ghdr + 20, swap);
    if (rd32(ghdr, swap) != 0xa1b2c3d4 && rd32(ghdr, swap) != 0xa1b23c4d) {
        check(false, "%s: a pcap file (not pcapng)", path);
        fclose(fp);
        return;
    }
    if (dumping)
        printf("# %s\n# n\ttransmitter\tsecured\theader\tst\tlat\tlon\tspeed\theading\trhl\tmhl\t"
                "forwarded\tport\tmessage\tstation\tits_aid\tsigner\tsigner_id\tcam_st\tcam_lat\t"
                "cam_lon\tcam_alt\tcam_heading\tcam_speed\tcam_length\tcam_width\tcause\t"
                "sub_cause\tvalidity\ttruncated\n", path);

    while (fread(rhdr, 1, 16, fp) == 16) {
        uint32_t incl = rd32(rhdr + 8, swap);
        const uint8_t *data;
        size_t len = incl;
        struct its_frame f;
        unsigned int flags = 0, rate = 0;

        if (incl > 65535)
            break;
        rec = (uint8_t *) realloc(rec, incl > 0 ? incl : 1);
        if (fread(rec, 1, incl, fp) != incl)
            break;
        frames++;
        data = rec;
        if ((linktype == 127 || linktype == 147) && !from_radiotap(&data, &len, &flags, &rate))
            continue;
        if (linktype != 127 && linktype != 147 && linktype != 105)
            continue;

        ok += robustness(data, len, 50, &runs);
        if (flags & 0x40) {
            /* A bad FCS: an 802.11bd (NGV) PPDU, as an 802.11p receiver hears it? The FCS octets
             * are kept, when the Flags say they are there. */
            struct its_ngv_sig s;
            bool alt;
            size_t l = its_ngv_length(len, (flags & 0x10) != 0, &alt);

            bad_fcs++;
            if (l > 0 && its_ngv_signature(data, len, l, rate, false, &s)) {
                ngv++;
                ngv_strict += s.octet6_ok;
                if (dumping)
                    printf("%lu\tNGV\t%u MHz\tNGV-MCS %u\t%s\tmidamble %u\tLENGTH %u\t%06x\n", frames,
                            s.bw_mhz, s.mcs, its_ngv_ltf_name(s.ltf), s.midamble, s.l_length,
                            (unsigned int) s.sig);
            }
            continue;
        }
        if (!its_decode(data, len, &f))
            continue;
        its++;
        epd += f.framing == ITS_FRAMING_EPD;
        if (f.group_addressed && f.framing == ITS_FRAMING_LLC_SNAP) {
            dur2 += f.duration_id == 2;
            dur0 += f.duration_id == 0;
        }
        secured += f.secured;
        signer_ids += (f.have & ITS_HAVE_SIGNER_ID) != 0;
        cams += its_message_type(&f) == ITS_MSG_CAM;
        denms += its_message_type(&f) == ITS_MSG_DENM;
        if (dumping)
            dump(frames, &f);
    }
    free(rec);
    fclose(fp);

    check((its > 0 || ngv > 0) && ok == runs,
            "%s: %lu frames, %lu ITS-G5 (%lu CAM, %lu DENM, %lu secured, %lu with the signer's "
            "HashedId8; %lu in EPD; group-addressed with Duration/ID 2: %lu, 0: %lu), %lu with a bad "
            "FCS (%lu NGV PPDUs, %lu strict); %zu cut or changed, none read outside", path, frames, its,
            cams, denms, secured, signer_ids, epd, dur2, dur0, bad_fcs, ngv, ngv_strict, runs);
}

int main(int argc, char **argv) {
    bool dumping = false;
    int i;

    cam_unsecured_len = unhex(cam_unsecured_hex, cam_unsecured, sizeof(cam_unsecured));
    denm_unsecured_len = unhex(denm_unsecured_hex, denm_unsecured, sizeof(denm_unsecured));
    cam_secured_len = unhex(cam_secured_hex, cam_secured, sizeof(cam_secured));

    test_cam_unsecured();
    test_denm_unsecured();
    test_cam_secured();
    test_header_types();
    test_gn_speed();
    test_80211();
    test_truncation();
    test_pdu_header();
    test_secured();
    test_secured_readings();
    test_cam();
    test_denm();
    test_names();
    test_epd();
    test_duration();
    test_ngv_vectors();
    test_ngv_rejects();
    test_ngv_words();
    test_ngv_lengths();
    test_ngv_length();
    test_robustness();

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--dump") == 0)
            dumping = true;
        else
            run_pcap(argv[i], dumping);
    }

    if (failures == 0) {
        printf("ALL OK\n");
        return 0;
    }
    printf("%d FAILED\n", failures);
    return 1;
}
