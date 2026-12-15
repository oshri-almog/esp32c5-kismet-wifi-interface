/*
 * Gliders and light aircraft on the FLARM band from an RTL-SDR dongle, for the app's "FLARM/OGN/
 * ADS-L" presets: ADS-L (EASA's ADS-L 4 SRD-860, Issue 2), OGN trackers (OGNTP) and the clear
 * header of FLARM's own packets (FAMP). Each packet that may be shown becomes one JSON record, of
 * the type "adsl", "ogn" or "flarm" (its "protocol"), on the dongle's rtladsb source (the contract:
 * see the app's docs), which this project's ADS-B extension (kismet/phy_adsb_ext.cc) turns into
 * aircraft.
 *
 * All of it is the app's own code, written from public descriptions (none of it copied):
 *
 * - The radio: 2-GFSK at 100 kchip/s, +-50 kHz, BT 0.5, Manchester-coded ('1' is sent as chips
 *   01, a chip 1 is +50 kHz), the same for all three (ADS-L C.2; the OGN wiki; FLARM's FTD-106).
 *   ADS-L's O-band low data rate channel (869.525 MHz) is 38.4 kchip/s, +-12.5 kHz, BT 1.0, and
 *   not Manchester-coded (ADS-L C.3). The O-band high data rate (GMSK, 200 kchip/s) is not read.
 * - The dongle runs at 2 MS/s around a centre the app picks (RtlPresets.flarmCentre) so that no
 *   channel is within 250 kHz of the dongle's own DC. Each channel (at most FL_MAX_CH) is mixed
 *   down, filtered (64 taps) and decimated by 5 to 400 kS/s, 4 samples a chip; an FM
 *   discriminator gives each sample's frequency.
 * - Manchester bits are decided by the difference of a bit's two chips (each the sum of its 4
 *   samples), which a carrier offset cannot move; every sample starts a bit for one of 8 timing
 *   phases, each with its own shift register searched for the sync words: ADS-L's 0x724B behind
 *   its preamble's 0xF5, FLARM's 0xF531FAB6 (31 FA B6, the bytes its CRC starts with), OGN's
 *   0x0AF3656C. The O-band LDR channel slices its chips against the carrier offset measured over
 *   its preamble, at 10.4167 samples a chip, and searches 0xAAAAB42B (preamble and sync word).
 * - Checks: ADS-L's CRC-24 (Mode S's polynomial) over the network packet, and on the LDR channel
 *   also its CRC-8 and fixed header; FLARM's CRC-16 (CCITT, from 0xFFFF, over 31 FA B6 and the
 *   24 bytes); OGN's LDPC (208,160) code, whose parity checks this file does not hold (below).
 *
 * What is decoded, and what never leaves this file (the contract's privacy rules):
 *
 * - ADS-L: the Traffic payload (type 2), protocol versions 0 and 1, scrambled with the zero key
 *   (key index 0: XXTEA, 6 rounds) or not scrambled (3); reserved keys (1, 2: encryption) and
 *   every other payload (status, uplinks, remote ID) are counted and dropped. A random (privacy)
 *   address is sent as such, never linked to anything.
 * - FAMP: the clear header only: address, address type and the Stealth flag of an Air V7
 *   position packet (type 2). Its position is encrypted and is never decrypted here (no key is
 *   held). A NoTrack packet is dropped; so is every other type (V6 and older carry NoTrack inside
 *   the encrypted part, which cannot be honoured, so none of them is sent).
 * - OGNTP: the position of a packet that is not Encrypted and is a position report; a Stealth
 *   one is sent without its position, motion and aircraft type. OGN's own data base (DDB) is not
 *   consulted. The OGN code's parity-check matrix comes only from SoftRF (GPL-3.0-or-later, from
 *   the unlicensed ogn-tracker), which this library (GPL-2.0-or-later) cannot hold: built without
 *   KR_OGN_LDPC, OGN packets are counted ("unverified") and never sent; the host tests build it
 *   with the table fetched for them (test/ogn-ldpc-table.sh), as a separate program would.
 *
 * The dongle is opened from the file descriptor Android's USB host API gives (rtlsdr_open_fd);
 * the samples are demodulated on librtlsdr's callback thread, the records queued until the app
 * polls them. A debug build of the app can feed recorded samples instead (nativeFlarmFeed).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifdef KR_OGN_LDPC
#include "ogn_ldpc_table.h"  /* OGN_LDPC_CHECK[48][7], generated from SoftRF's ldpc.cpp */
#endif

#ifndef FLARM_TEST
#include <jni.h>
#include <android/log.h>
#include <rtl-sdr.h>
#define TAG "krnative"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, TAG, __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, TAG, __VA_ARGS__)
#else
typedef struct rtlsdr_dev rtlsdr_dev_t;
#endif

#define FL_RATE 2000000          /* the dongle's sample rate */
#define FL_DECIM 5
#define FL_CH_RATE (FL_RATE / FL_DECIM)  /* 400 kS/s a channel: 4 samples a 100 kchip/s chip */
#define FL_TAPS 64
#define FL_MAX_CH 4
/* How close two channels may be: a packet is taken up to FL_MAX_OFFSET_KHZ off its channel, so
 * channels nearer than twice that would each send the same packet */
#define FL_MIN_SPACING 200000
#define FL_RING 16384            /* a channel's history, samples: longer than the longest packet */
#define FL_PENDING 16
#define LDR_SPC (400000.0 / 38400.0)  /* samples a chip on the O-band LDR channel */
#define ASYNC_BUFFERS 12
#define BUF_LEN (16 * 16384)
#define AUTO_GAIN (-100)
#define QUEUE_LEN 256
#define JSON_LEN 768

/* The sync words, as decoded bits (most recent last) */
#define SYNC_FLARM 0xF531FAB6u
#define SYNC_OGN 0x0AF3656Cu
#define SYNC_ADSL 0xF5724Bu      /* the preamble's last 8 bits (1111 0101) and 0x72 0x4B */
#define SYNC_LDR 0xAAAAB42Bu     /* 16 chips of preamble (10...) and 0xB4 0x2B */

enum proto { P_ADSL, P_FLARM, P_OGN, P_LDR };

/* Why a packet that passed its checks is not sent: the stats count each */
enum withheld {
    W_NOTRACK, W_FAMP_NOT_V7, W_OGN_ENCRYPTED, W_OGN_NOT_POSITION, W_ADSL_PAYLOAD, W_ADSL_KEY, W_ADSL_VERSION, W_COUNT
};
static const char *WITHHELD_NAME[] = {
    "notrack", "not_v7", "encrypted", "not_position", "payload", "key", "version",
};

typedef struct {
    int proto;
    uint64_t at;      /* the channel sample where the sync word ends (the last bit's last sample) */
    uint64_t due;     /* when its last bit is in the ring */
    int bits;         /* the bits wanted after the sync word (ADS-L: 8 at first, for its length) */
    float metric;     /* how well the sync word fits, to keep the best of neighbouring timings */
} pending_t;

typedef struct {
    long long freq_hz;
    int ldr;
    /* the mixer: e^(-j 2 pi f n / FL_RATE), one period */
    float *nco_re, *nco_im;
    int nco_len, nco_pos;
    /* mixed samples at FL_RATE, written twice so that the filter reads FL_TAPS in a row */
    float hist_re[2 * FL_TAPS], hist_im[2 * FL_TAPS];
    int hist_pos, decim;
    float prev_re, prev_im;
    /* at FL_CH_RATE: frequency (radians a sample), power, and the bit or chip values */
    uint64_t n;
    float d[FL_RING], pw[FL_RING];
    float cs[FL_RING];        /* a chip: the last 4 (M) or 10 (LDR) d's summed */
    float v[FL_RING];         /* M: a Manchester bit, this chip less the one before */
    float csum;
    uint32_t reg[8];          /* M: decoded bits, a register per timing phase */
    float dc;                 /* LDR: the sum of the last 333 d's (32 chips): the carrier offset */
    pending_t pend[FL_PENDING];
    int npend;
    /* noise: the lowest mean power of the last 16 blocks of 4096 samples */
    double block_sum;
    int block_n;
    float block_min[16];
    int block_i;
    float noise;
    /* the last packets sent, not to send one twice (two timings of one packet; channels are at
     * least FL_MIN_SPACING apart, so no packet is heard on two) */
    uint32_t recent_hash[8];
    uint64_t recent_at[8];
    int recent_i;
} chan_t;

typedef struct flarm {
    rtlsdr_dev_t *dev;
    pthread_t thread;
    int thread_started;
    atomic_int stopping;
    int tuner_type;
    long long centre_hz;
    int nch;
    chan_t *ch[FL_MAX_CH];
    pthread_mutex_t lock;   /* the queue */
    char (*queue)[JSON_LEN];
    int q_head, q_count;
    char (*taken)[JSON_LEN];
    atomic_llong bytes, records, dropped, clipped, sumsq, unverified, crc_failed;
    atomic_llong withheld[W_COUNT];
    atomic_int last_error;
    void (*sink)(struct flarm *, const char *);  /* test only: each record, in place of the queue */
} flarm_t;

static float TAPS[FL_TAPS];
static float U8F[256];
static pthread_once_t tables_once = PTHREAD_ONCE_INIT;

static void init_tables(void) {
    /* low-pass, cutoff 120 kHz at 2 MS/s, Hamming window: flat to about 70 kHz, -50 dB past
     * about 170 kHz, so that 868.4 MHz does not reach 868.2 MHz's channel 200 kHz away */
    double sum = 0;
    for (int k = 0; k < FL_TAPS; k++) {
        double t = k - (FL_TAPS - 1) / 2.0;
        double fc = 120000.0 / FL_RATE;
        double s = t == 0 ? 2 * fc : sin(2 * M_PI * fc * t) / (M_PI * t);
        double w = 0.54 - 0.46 * cos(2 * M_PI * k / (FL_TAPS - 1));
        TAPS[k] = (float)(s * w);
        sum += s * w;
    }
    for (int k = 0; k < FL_TAPS; k++) TAPS[k] = (float)(TAPS[k] / sum);
    for (int i = 0; i < 256; i++) U8F[i] = (float)((i - 127.5) / 127.5);
}

/* ---- checks and ciphers, from the specifications ---------------------------------------- */

/* ADS-L E.3.1: Mode S's CRC-24, generator 0x1FFF409 */
static uint32_t crc24(const uint8_t *p, int n) {
    uint32_t crc = 0;
    for (int i = 0; i < n; i++) {
        crc ^= (uint32_t)p[i] << 16;
        for (int b = 0; b < 8; b++) crc = (crc & 0x800000) ? ((crc << 1) ^ 0x1FFF409) : (crc << 1);
        crc &= 0xFFFFFF;
    }
    return crc;
}

/* CRC-16 CCITT (0x1021), most significant bit first */
static uint16_t crc16(uint16_t crc, const uint8_t *p, int n) {
    for (int i = 0; i < n; i++) {
        crc ^= (uint16_t)(p[i] << 8);
        for (int b = 0; b < 8; b++) crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
    }
    return crc;
}

/* ADS-L D.1.2: CRC-8, polynomial 0x07, from 0x71 */
static uint8_t crc8_ldr(const uint8_t *p, int n) {
    uint8_t crc = 0x71;
    for (int i = 0; i < n; i++) {
        crc ^= p[i];
        for (int b = 0; b < 8; b++) crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x07) : (uint8_t)(crc << 1);
    }
    return crc;
}

static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void put_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

/* ADS-L E.2's XXTEA, the zero key, 6 rounds: the inverse of the scrambling, on n words */
static void xxtea_decrypt_key0(uint32_t *v, int n) {
    const uint32_t delta = 0x9E3779B9u;
    uint32_t sum = delta * 6, y = v[0], z;
    for (int r = 0; r < 6; r++) {
        uint32_t e = (sum >> 2) & 3;
        for (int p = n - 1; p >= 0; p--) {
            z = v[p > 0 ? p - 1 : n - 1];
            uint32_t mx = (((z >> 5) ^ (y << 2)) + ((y >> 3) ^ (z << 4))) ^ ((sum ^ y) + (0 ^ z));
            (void)e;  /* the zero key: key[(p & 3) ^ e] is 0 */
            y = v[p] -= mx;
        }
        sum -= delta;
    }
}

/* TEA with the zero key, 8 cycles: undoes OGN's whitening of one 8-byte half */
static void tea_decrypt_key0(uint32_t *v) {
    const uint32_t delta = 0x9E3779B9u;
    uint32_t v0 = v[0], v1 = v[1], sum = delta * 8;
    for (int i = 0; i < 8; i++) {
        v1 -= (v0 << 4) ^ (v0 + sum) ^ (v0 >> 5);
        v0 -= (v1 << 4) ^ (v1 + sum) ^ (v1 >> 5);
        sum -= delta;
    }
    v[0] = v0;
    v[1] = v1;
}

static int popcount32(uint32_t x) { return __builtin_popcount(x); }

static uint32_t get_bits(const uint8_t *p, int offset, int width) {
    uint32_t v = 0;
    for (int i = 0; i < width; i++) {
        int bit = offset + i;
        v |= (uint32_t)((p[bit >> 3] >> (bit & 7)) & 1) << i;
    }
    return v;
}

static int32_t sext(uint32_t v, int bits) {
    uint32_t m = 1u << (bits - 1);
    return (int32_t)((v ^ m) - m);
}

/* ADS-L G.1.6: 2^e (2^N + base) - 2^N */
static uint32_t adsl_exp(uint32_t raw, int n) {
    uint32_t e = raw >> n, base = raw & ((1u << n) - 1);
    return ((1u << n) + base) * (1u << e) - (1u << n);
}

/* OGN's variable resolution: a 2-bit range and an N-bit mantissa, steps of 1, 2, 4, 8 */
static uint32_t ogn_vr(uint32_t raw, int n) {
    uint32_t r = raw >> n, m = raw & ((1u << n) - 1);
    if (r == 0) return m;
    return (1u << n) * ((1u << r) - 1) + (m << r) + (1u << (r - 1));
}

/* ---- records ----------------------------------------------------------------------------- */

typedef struct {
    char *p;
    size_t left;
    int n;
} jbuf_t;

static void jput(jbuf_t *b, const char *fmt, ...) {
    if (b->left <= 1) return;
    va_list ap;
    va_start(ap, fmt);
    int w = vsnprintf(b->p, b->left, fmt, ap);
    va_end(ap);
    if (w < 0) return;
    if ((size_t)w >= b->left) w = (int)b->left - 1;
    b->p += w;
    b->left -= (size_t)w;
}

#define JINT(b, k, v) jput(b, "%s\"%s\":%d", (b)->n++ ? "," : "", k, (int)(v))
#define JNUM(b, k, fmt, v) jput(b, "%s\"%s\":" fmt, (b)->n++ ? "," : "", k, v)
#define JSTR(b, k, v) jput(b, "%s\"%s\":\"%s\"", (b)->n++ ? "," : "", k, v)
#define JBOOL(b, k, v) jput(b, "%s\"%s\":%s", (b)->n++ ? "," : "", k, (v) ? "true" : "false")

/* What the receiver measured of one packet: its channel, level, SNR and carrier offset */
typedef struct {
    long long freq_hz;
    float level_dbfs, snr_db, freq_err_khz;
} link_t;

static void enqueue(flarm_t *f, const char *s) {
    atomic_fetch_add(&f->records, 1);
    if (f->sink) {
        f->sink(f, s);
        return;
    }
    pthread_mutex_lock(&f->lock);
    if (f->q_count == QUEUE_LEN) {
        f->q_head = (f->q_head + 1) % QUEUE_LEN;  /* the oldest goes */
        f->q_count--;
        atomic_fetch_add(&f->dropped, 1);
    }
    int at = (f->q_head + f->q_count) % QUEUE_LEN;
    strncpy(f->queue[at], s, JSON_LEN - 1);
    f->queue[at][JSON_LEN - 1] = '\0';
    f->q_count++;
    pthread_mutex_unlock(&f->lock);
}

static void withhold(flarm_t *f, int why) { atomic_fetch_add(&f->withheld[why], 1); }

static void jhead(jbuf_t *b, const char *proto, uint32_t address, const char *type, int icao) {
    char addr[8];
    snprintf(addr, sizeof addr, "%06x", address & 0xFFFFFF);
    jput(b, "{");
    JSTR(b, "protocol", proto);
    JSTR(b, "address", addr);
    JSTR(b, "address_type", type);
    JBOOL(b, "icao", icao);
}

static void jlink(jbuf_t *b, const link_t *l) {
    JINT(b, "freq_khz", (int)(l->freq_hz / 1000));
    JNUM(b, "level_dbfs", "%.1f", l->level_dbfs);
    JNUM(b, "snr_db", "%.1f", l->snr_db);
    JNUM(b, "freq_err_khz", "%.1f", l->freq_err_khz);
}

static const char *ADSL_FLIGHT_STATE[4] = {"undefined", "ground", "airborne", "reserved"};

/*
 * An ADS-L network packet (ADS-L E.1): the network header, the ADS-L data, the CRC-24 (already
 * checked). Only the Traffic payload is sent, as an "adsl" record. Returns 1 for a packet that
 * was a whole one (sent or withheld), 0 for one that is not ADS-L at all.
 */
static int adsl_packet(flarm_t *f, const uint8_t *net, int len, const char *band, const link_t *l) {
    if (len < 1 + 8 + 3) return 0;
    int version = net[0] & 15, key = (net[0] >> 5) & 3, ecm = net[0] >> 7;
    if (ecm) return 0;  /* FEC (Reed-Solomon) packets: the CRC said otherwise */
    int dlen = len - 1 - 3;
    if (version > 1) {
        withhold(f, W_ADSL_VERSION);
        return 1;
    }
    if (key == 1 || key == 2 || (dlen & 3)) {
        withhold(f, W_ADSL_KEY);  /* encryption, or a block XXTEA cannot have made */
        return 1;
    }
    uint8_t data[64];
    if (dlen > (int)sizeof data) return 0;
    memcpy(data, net + 1, (size_t)dlen);
    if (key == 0) {
        uint32_t w[16];
        for (int i = 0; i < dlen / 4; i++) w[i] = le32(data + 4 * i);
        xxtea_decrypt_key0(w, dlen / 4);
        for (int i = 0; i < dlen / 4; i++) put_le32(data + 4 * i, w[i]);
    }
    int ptype = data[0];
    if (ptype != 2 || dlen != 20) {
        withhold(f, W_ADSL_PAYLOAD);
        return 1;
    }
    int amt = (int)get_bits(data, 8, 6);
    uint32_t address = get_bits(data, 14, 24);
    int relay = (int)get_bits(data, 39, 1);
    const uint8_t *p = data + 5;  /* the payload, its bits numbered from 0 (G.1) */
    const char *type = amt == 0 ? "random" : amt <= 4 ? "reserved" : amt == 5 ? "icao" : amt == 6 ? "flarm"
        : amt == 7 ? "ogn" : amt == 8 ? "fanet" : "manufacturer";
    char json[JSON_LEN];
    jbuf_t b = {json, sizeof json, 0};
    jhead(&b, "adsl", address, type, amt == 5);
    JINT(&b, "amt", amt);
    JBOOL(&b, "relayed", relay);
    JINT(&b, "protocol_version", version);
    JSTR(&b, "band", band);
    int tqs = (int)get_bits(p, 0, 6);
    if (tqs < 60) JINT(&b, "time_qs", tqs);
    JSTR(&b, "flight_state", ADSL_FLIGHT_STATE[get_bits(p, 6, 2)]);
    JINT(&b, "aircraft_category", get_bits(p, 8, 5));
    JINT(&b, "emergency", get_bits(p, 13, 3));
    uint32_t rlat = get_bits(p, 16, 24), rlon = get_bits(p, 40, 24);
    if (rlat != 0x800000 && rlon != 0x800000) {
        double lat = sext(rlat, 24) / 93206.0, lon = sext(rlon, 24) / 46603.0;
        if (lat >= -90 && lat <= 90 && lon >= -180 && lon <= 180) {
            JNUM(&b, "lat", "%.6f", lat);
            JNUM(&b, "lon", "%.6f", lon);
        }
    }
    uint32_t rgs = get_bits(p, 64, 8);
    if (rgs != 0xFF) JNUM(&b, "gs_ms", "%.2f", adsl_exp(rgs, 6) * 0.25);
    uint32_t ralt = get_bits(p, 72, 14);
    if (ralt != 0x3FFF) JINT(&b, "alt_wgs84_m", (int)adsl_exp(ralt, 12) - 320);
    uint32_t rvr = get_bits(p, 86, 9);
    if (rvr != 0x1FF) {
        double vr = adsl_exp(rvr & 0xFF, 6) * 0.125;
        JNUM(&b, "vert_rate_ms", "%.3f", (rvr & 0x100) ? -vr : vr);
    }
    if (rgs != 0xFF && rgs != 0) JNUM(&b, "track_deg", "%.1f", get_bits(p, 95, 9) * 360.0 / 512.0);
    JINT(&b, "sil", get_bits(p, 104, 2));
    JINT(&b, "sda", get_bits(p, 106, 2));
    JINT(&b, "nic", get_bits(p, 108, 4));
    JINT(&b, "nac_p", get_bits(p, 112, 3));
    JINT(&b, "gva", get_bits(p, 115, 2));
    JINT(&b, "nac_v", get_bits(p, 117, 2));
    jlink(&b, l);
    jput(&b, "}");
    if (b.left > 1) enqueue(f, json);
    return 1;
}

/* A FLARM packet (24 bytes, CRC checked): the clear header of an Air V7 position, nothing else */
static void famp_packet(flarm_t *f, const uint8_t *pkt, const link_t *l) {
    uint32_t w0 = le32(pkt), w1 = le32(pkt + 4);
    uint32_t address = w0 & 0xFFFFFF;
    int type = (int)(w0 >> 24) & 15, at = (int)(w0 >> 28) & 3;
    int stealth = (int)(w1 >> 22) & 1, no_track = (int)(w1 >> 23) & 1;
    if (type != 2) {
        withhold(f, W_FAMP_NOT_V7);  /* its NoTrack, if any, is encrypted: never sent */
        return;
    }
    if (no_track) {
        withhold(f, W_NOTRACK);
        return;
    }
    static const char *TYPES[4] = {"random", "icao", "flarm", "anonymous"};
    char json[JSON_LEN];
    jbuf_t b = {json, sizeof json, 0};
    jhead(&b, "flarm", address, TYPES[at], at == 1);
    JBOOL(&b, "stealth", stealth);
    jlink(&b, l);
    jput(&b, "}");
    if (b.left > 1) enqueue(f, json);
}

static const char *OGN_AIRCRAFT[16] = {
    "unknown", "glider", "tow_plane", "helicopter", "parachute", "drop_plane", "hang_glider", "paraglider",
    "powered", "jet", "ufo", "balloon", "airship", "uav", "reserved", "static",
};

/* An OGN packet (20 bytes, its LDPC checked): a position report that is not encrypted. Unused in
 * the app's build (no LDPC), kept for a separate program's. */
__attribute__((unused)) static void ogn_packet(flarm_t *f, const uint8_t *pkt, int corrected, const link_t *l) {
    uint32_t h = le32(pkt);
    uint32_t address = h & 0xFFFFFF;
    int at = (int)(h >> 24) & 3, other = (int)(h >> 26) & 1, relay = (int)(h >> 28) & 3;
    int encrypted = (int)(h >> 30) & 1, emergency = (int)(h >> 31);
    if (encrypted) {
        withhold(f, W_OGN_ENCRYPTED);
        return;
    }
    if (other) {
        withhold(f, W_OGN_NOT_POSITION);  /* status, info text, weather: none is sent */
        return;
    }
    uint32_t d[4];
    for (int i = 0; i < 4; i++) d[i] = le32(pkt + 4 + 4 * i);
    tea_decrypt_key0(d);
    tea_decrypt_key0(d + 2);
    int stealth = (int)(d[3] >> 19) & 1;
    static const char *TYPES[4] = {"random", "icao", "flarm", "ogn"};
    char json[JSON_LEN];
    jbuf_t b = {json, sizeof json, 0};
    jhead(&b, "ogn", address, TYPES[at], at == 1);
    JINT(&b, "relay_count", relay);
    JBOOL(&b, "emergency", emergency);
    JBOOL(&b, "stealth", stealth);
    int fixq = (int)(d[0] >> 30);
    if (!stealth && fixq != 0) {
        double lat = ((double)sext(d[0] & 0xFFFFFF, 24) * 8 + 4) / 600000.0;
        double lon = ((double)sext(d[1] & 0xFFFFFF, 24) * 16 + 8) / 600000.0;
        int fix3d = (int)(d[1] >> 31);
        if (lat >= -90 && lat <= 90 && lon >= -180 && lon <= 180) {
            JNUM(&b, "lat", "%.6f", lat);
            JNUM(&b, "lon", "%.6f", lon);
            JINT(&b, "fix_quality", fixq);
            JBOOL(&b, "fix_3d", fix3d);
            int t = (int)(d[0] >> 24) & 63;
            if (t < 60) JINT(&b, "time_s", t);
            JNUM(&b, "dop", "%.1f", (10 + ogn_vr((d[1] >> 24) & 63, 4)) / 10.0);
            int alt = (int)ogn_vr(d[2] & 0x3FFF, 12);
            if (fix3d) {
                JINT(&b, "alt_msl_m", alt);
                int baro_msb = (int)(d[1] >> 30) & 1, baro_lo = (int)(d[3] >> 24);
                if (baro_msb || baro_lo) JINT(&b, "alt_std_m", alt + sext((uint32_t)((baro_msb ^ 1) << 8 | baro_lo), 9));
            }
            JNUM(&b, "gs_ms", "%.1f", ogn_vr((d[2] >> 14) & 0x3FF, 8) / 10.0);
            JNUM(&b, "track_deg", "%.1f", (d[3] & 0x3FF) * 360.0 / 1024.0);
            uint32_t climb = (d[3] >> 10) & 0x1FF;
            if (climb != 0x100) {
                double c = ogn_vr(climb & 0xFF, 6) / 10.0;
                JNUM(&b, "climb_ms", "%.1f", (climb & 0x100) ? -c : c);
            }
            uint32_t turn = (d[2] >> 24) & 0xFF;
            if (turn != 0x80) {
                double t2 = ogn_vr(turn & 0x7F, 5) / 10.0;
                JNUM(&b, "turn_dps", "%.1f", (turn & 0x80) ? -t2 : t2);
            }
            int acft = (int)(d[3] >> 20) & 15;
            JINT(&b, "aircraft_type", acft);
            JSTR(&b, "aircraft_type_name", OGN_AIRCRAFT[acft]);
        }
    }
    JINT(&b, "fec_corrected", corrected);
    jlink(&b, l);
    jput(&b, "}");
    if (b.left > 1) enqueue(f, json);
}

#ifdef KR_OGN_LDPC
/* Failed parity checks of a 26-byte OGN packet */
static int ogn_syndrome(const uint8_t *pkt, uint64_t *failed) {
    uint32_t w[7];
    uint8_t buf[28] = {0};
    memcpy(buf, pkt, 26);
    for (int i = 0; i < 7; i++) w[i] = le32(buf + 4 * i);
    int n = 0;
    *failed = 0;
    for (int r = 0; r < 48; r++) {
        int c = 0;
        for (int i = 0; i < 7; i++) c += popcount32(w[i] & OGN_LDPC_CHECK[r][i]);
        if (c & 1) {
            n++;
            *failed |= 1ull << r;
        }
    }
    return n;
}

/*
 * Corrects a few bit errors by bit flipping: each round flips the bit that is in the most failed
 * checks, the least certain of them first (soft: the bits' decision values). At most 6 flips;
 * -1 when the checks still fail.
 */
static int ogn_correct(uint8_t *pkt, const float *soft) {
    uint64_t failed;
    if (ogn_syndrome(pkt, &failed) == 0) return 0;
    for (int flips = 1; flips <= 6; flips++) {
        int best = -1, best_n = 0;
        float best_soft = 0;
        for (int bit = 0; bit < 208; bit++) {
            int n = 0;
            /* bit 'bit' of the packet (byte bit >> 3, its bit bit & 7) in the checks' LE words */
            int byte = bit >> 3, inbyte = bit & 7;
            int word = byte >> 2, mask_bit = (byte & 3) * 8 + inbyte;
            for (int r = 0; r < 48; r++)
                if ((failed >> r & 1) && (OGN_LDPC_CHECK[r][word] >> mask_bit & 1)) n++;
            /* soft[] is in air order: byte, most significant bit first */
            float s = fabsf(soft[byte * 8 + (7 - inbyte)]);
            if (n > best_n || (n == best_n && n > 0 && s < best_soft)) {
                best = bit;
                best_n = n;
                best_soft = s;
            }
        }
        if (best < 0 || best_n < 2) return -1;
        pkt[best >> 3] ^= (uint8_t)(1 << (best & 7));
        if (ogn_syndrome(pkt, &failed) == 0) return flips;
    }
    return -1;
}
#endif

/* ---- the demodulator --------------------------------------------------------------------- */

static float ring(const float *r, uint64_t i) { return r[i & (FL_RING - 1)]; }

static uint32_t fnv(const uint8_t *p, int n) {
    uint32_t h = 2166136261u;
    for (int i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}

/* Whether this packet was just handled (the same bytes within 10 ms): then not again */
static int seen(chan_t *c, const uint8_t *p, int n, uint64_t at) {
    uint32_t h = fnv(p, n);
    for (int i = 0; i < 8; i++)
        if (c->recent_hash[i] == h && at - c->recent_at[i] < FL_CH_RATE / 100) return 1;
    c->recent_hash[c->recent_i] = h;
    c->recent_at[c->recent_i] = at;
    c->recent_i = (c->recent_i + 1) & 7;
    return 0;
}

/* Level, SNR and carrier offset over samples [from, to] of the channel */
static link_t measure(chan_t *c, uint64_t from, uint64_t to) {
    double p = 0, d = 0;
    int n = 0;
    for (uint64_t i = from; i <= to; i++, n++) {
        p += ring(c->pw, i);
        d += ring(c->d, i);
    }
    link_t l;
    l.freq_hz = c->freq_hz;
    p = n ? p / n : 0;
    /* dB of the full scale of one of I and Q: a complex sample can reach +3 dB, and is clipped
     * there anyway; the contract's 0 means "at full scale or above" */
    double dbfs = p > 1e-12 ? 10 * log10(p) : -120;
    l.level_dbfs = (float)(dbfs > 0 ? 0 : dbfs);
    double snr = c->noise > 0 ? 10 * log10(p / c->noise) : 0;
    l.snr_db = (float)(snr < -20 ? -20 : snr > 80 ? 80 : snr);
    double fe = n ? d / n * FL_CH_RATE / (2 * M_PI) / 1000.0 : 0;
    l.freq_err_khz = (float)(fe < -199 ? -199 : fe > 199 ? 199 : fe);
    return l;
}

/*
 * A packet whose carrier is more than 60 kHz off its channel is another channel's leaking through
 * the filter (868.4 MHz heard on 868.2's, 200 kHz away), which that channel decodes itself: not
 * this one's. A dongle 30 ppm off is 27 kHz off at 916 MHz.
 */
#define FL_MAX_OFFSET_KHZ 60

/* Soft Manchester bits after a sync word that ended at 'at' (M-band) */
static void m_bits(chan_t *c, uint64_t at, int first, int nbits, float *soft, uint8_t *bytes) {
    memset(bytes, 0, (size_t)(nbits + 7) / 8);
    for (int k = 0; k < nbits; k++) {
        float s = ring(c->v, at + 8 * (uint64_t)(first + k + 1));
        soft[k] = s;
        if (s > 0) bytes[k >> 3] |= (uint8_t)(0x80 >> (k & 7));
    }
}

static void decode_m(flarm_t *f, chan_t *c, pending_t *p) {
    float soft[8 * 70];
    uint8_t b[70];
    uint64_t start = p->at - 8 * 32;
    switch (p->proto) {
    case P_FLARM: {
        m_bits(c, p->at, 0, 26 * 8, soft, b);
        uint16_t crc = crc16(crc16(0xFFFF, (const uint8_t[]){0x31, 0xFA, 0xB6}, 3), b, 24);
        if (crc != (uint16_t)(b[24] << 8 | b[25])) {
            atomic_fetch_add(&f->crc_failed, 1);
            return;
        }
        link_t l = measure(c, start, p->at + 8 * 26 * 8);
        if (fabsf(l.freq_err_khz) > FL_MAX_OFFSET_KHZ || seen(c, b, 26, p->at)) return;
        famp_packet(f, b, &l);
        return;
    }
    case P_OGN: {
        m_bits(c, p->at, 0, 26 * 8, soft, b);
        uint32_t h = le32(b);
        if (popcount32(h & 0x0FFFFFFF) & 1) return;  /* the header's parity: not a packet */
#ifdef KR_OGN_LDPC
        int corrected = ogn_correct(b, soft);
        if (corrected < 0) {
            atomic_fetch_add(&f->crc_failed, 1);
            return;
        }
        if (popcount32(le32(b) & 0x0FFFFFFF) & 1) return;
        link_t l = measure(c, start, p->at + 8 * 26 * 8);
        if (fabsf(l.freq_err_khz) > FL_MAX_OFFSET_KHZ || seen(c, b, 26, p->at)) return;
        ogn_packet(f, b, corrected, &l);
#else
        link_t l = measure(c, start, p->at + 8 * 26 * 8);
        if (fabsf(l.freq_err_khz) > FL_MAX_OFFSET_KHZ || seen(c, b, 26, p->at)) return;
        atomic_fetch_add(&f->unverified, 1);  /* no LDPC: never sent */
#endif
        return;
    }
    case P_ADSL: {
        if (p->bits == 8) {
            /* the length byte is in: now the rest */
            m_bits(c, p->at, 0, 8, soft, b);
            int len = b[0];
            if (len < 12 || len > 64) return;
            p->bits = 8 + 8 * len;
            p->due = p->at + 8 * (uint64_t)p->bits + 4;
            if (c->npend < FL_PENDING) c->pend[c->npend++] = *p;
            return;
        }
        int len = (p->bits - 8) / 8;
        m_bits(c, p->at, 0, p->bits, soft, b);
        uint32_t crc = crc24(b + 1, len - 3);
        if (crc != ((uint32_t)b[len - 2] << 16 | (uint32_t)b[len - 1] << 8 | b[len])) {
            atomic_fetch_add(&f->crc_failed, 1);
            return;
        }
        link_t l = measure(c, p->at - 8 * 24, p->at + 8 * (uint64_t)p->bits);
        if (fabsf(l.freq_err_khz) > FL_MAX_OFFSET_KHZ || seen(c, b, len + 1, p->at)) return;
        adsl_packet(f, b + 1, len, "M", &l);
        return;
    }
    }
}

/* The O-band LDR channel's chip k after a sync word that ended at 'at', against the offset 'dc' */
static float ldr_chip(chan_t *c, uint64_t at, int k, float dc) {
    uint64_t i = at + (uint64_t)lrint(k * LDR_SPC);
    return ring(c->cs, i) - dc * 10;
}

static void decode_ldr(flarm_t *f, chan_t *c, pending_t *p) {
    /* the carrier offset over the preamble's last 16 chips and the sync word (balanced) */
    uint64_t from = p->at - (uint64_t)lrint(32 * LDR_SPC);
    double dsum = 0;
    for (uint64_t i = from + 1; i <= p->at; i++) dsum += ring(c->d, i);
    float dc = (float)(dsum / (double)(p->at - from));
    uint8_t b[31] = {0};
    for (int k = 0; k < 31 * 8; k++)
        if (ldr_chip(c, p->at, k + 1, dc) > 0) b[k >> 3] |= (uint8_t)(0x80 >> (k & 7));
    static const uint8_t HEAD[6] = {0, 0, 0, 0, 0x18, 0x71};
    int diff = 0;
    for (int i = 0; i < 6; i++) diff += popcount32(b[i] ^ HEAD[i]);
    if (diff > 3) return;
    if (crc8_ldr(b + 6, 24) != b[30]) {
        atomic_fetch_add(&f->crc_failed, 1);
        return;
    }
    if (crc24(b + 6, 21) != ((uint32_t)b[27] << 16 | (uint32_t)b[28] << 8 | b[29])) {
        atomic_fetch_add(&f->crc_failed, 1);
        return;
    }
    link_t l = measure(c, from, p->at + (uint64_t)lrint(31 * 8 * LDR_SPC));
    if (fabsf(l.freq_err_khz) > FL_MAX_OFFSET_KHZ || seen(c, b + 6, 24, p->at)) return;
    adsl_packet(f, b + 6, 24, "O-LDR", &l);
}

/* Adds a sync word found: neighbouring timings of the same packet keep the best fitting one */
static void add_pending(chan_t *c, int proto, uint64_t at, int bits, float metric, double spb) {
    for (int i = 0; i < c->npend; i++) {
        pending_t *q = &c->pend[i];
        if (q->proto == proto && at - q->at <= (spb > 9 ? 6u : 4u)) {
            if (metric > q->metric) {
                q->at = at;
                q->metric = metric;
                q->due = at + (uint64_t)ceil(bits * spb) + 4;
                q->bits = bits;
            }
            return;
        }
    }
    if (c->npend == FL_PENDING) return;
    pending_t *q = &c->pend[c->npend++];
    q->proto = proto;
    q->at = at;
    q->bits = bits;
    q->metric = metric;
    q->due = at + (uint64_t)ceil(bits * spb) + 4;
}

/* How well the last nbits bits before 'at' fit the sync word (sum of the soft bits, signed) */
static float m_metric(chan_t *c, uint64_t at, uint32_t sync, int nbits) {
    float m = 0;
    for (int k = 0; k < nbits; k++) {
        float s = ring(c->v, at - 8 * (uint64_t)k);
        m += (sync >> k & 1) ? s : -s;
    }
    return m;
}

static void noise_track(chan_t *c, float pw) {
    c->block_sum += pw;
    if (++c->block_n < 4096) return;
    c->block_min[c->block_i] = (float)(c->block_sum / c->block_n);
    c->block_i = (c->block_i + 1) & 15;
    c->block_sum = 0;
    c->block_n = 0;
    float m = c->block_min[0];
    for (int i = 1; i < 16; i++)
        if (c->block_min[i] > 0 && (m <= 0 || c->block_min[i] < m)) m = c->block_min[i];
    c->noise = m;
}


/* Due packets: decoded once their last bit is in. A decode may add one (ADS-L's length first). */
static void run_pending(flarm_t *f, chan_t *c, uint64_t n) {
    for (int i = 0; i < c->npend;) {
        if (c->pend[i].due > n) {
            i++;
            continue;
        }
        pending_t p = c->pend[i];
        c->pend[i] = c->pend[--c->npend];
        if (c->ldr) decode_ldr(f, c, &p);
        else decode_m(f, c, &p);
    }
}

/* One channel sample (at FL_CH_RATE): frequency, chips, bits, and the search for sync words */
static void chan_sample(flarm_t *f, chan_t *c, float re, float im) {
    uint64_t n = ++c->n;
    float dre = re * c->prev_re + im * c->prev_im, dim = im * c->prev_re - re * c->prev_im;
    c->prev_re = re;
    c->prev_im = im;
    float d = atan2f(dim, dre);
    float pw = re * re + im * im;
    uint64_t at = n & (FL_RING - 1);
    c->d[at] = d;
    c->pw[at] = pw;
    noise_track(c, pw);
    if (!c->ldr) {
        c->csum += d - ring(c->d, n - 4);
        c->cs[at] = c->csum;
        float v = c->csum - ring(c->cs, n - 4);
        c->v[at] = v;
        uint32_t *r = &c->reg[n & 7];
        *r = (*r << 1) | (v > 0);
        if (n > 512) {
            if (popcount32(*r ^ SYNC_FLARM) <= 2)
                add_pending(c, P_FLARM, n, 26 * 8, m_metric(c, n, SYNC_FLARM, 32), 8);
            if (popcount32(*r ^ SYNC_OGN) <= 2)
                add_pending(c, P_OGN, n, 26 * 8, m_metric(c, n, SYNC_OGN, 32), 8);
            if (popcount32((*r & 0xFFFFFF) ^ SYNC_ADSL) <= 1)
                add_pending(c, P_ADSL, n, 8, m_metric(c, n, SYNC_ADSL, 24), 8);
        }
    } else {
        c->csum += d - ring(c->d, n - 10);
        c->cs[at] = c->csum;
        /* the carrier offset: the mean frequency over the last 32 chips (the preamble's and the
         * sync word's are balanced, as many 1s as 0s) */
        c->dc += d - ring(c->d, n - 333);
        float dc = c->dc / 333;
        if (n > 1024) {
            /* chip k back from now (k = 0 the last), sliced against the offset: the 8 last first,
             * then all 32 only when those fit */
            uint32_t got = 0;
            int k = 0;
            for (; k < 8; k++) got |= (uint32_t)(ring(c->cs, n - (uint64_t)lrint(k * LDR_SPC)) - 10 * dc > 0) << k;
            if (popcount32(got ^ (SYNC_LDR & 0xFF)) <= 1) {
                for (; k < 32; k++) got |= (uint32_t)(ring(c->cs, n - (uint64_t)lrint(k * LDR_SPC)) - 10 * dc > 0) << k;
                if (popcount32(got ^ SYNC_LDR) <= 2) {
                    float m = 0;
                    for (k = 0; k < 32; k++) {
                        float s = ring(c->cs, n - (uint64_t)lrint(k * LDR_SPC)) - 10 * dc;
                        m += (SYNC_LDR >> k & 1) ? s : -s;
                    }
                    add_pending(c, P_LDR, n, 31 * 8, m, LDR_SPC);
                }
            }
        }
    }
    if (c->npend) run_pending(f, c, n);
}

/* One input sample of the dongle's (at FL_RATE), for one channel: mixed down, filtered, and
 * every FL_DECIM-th a channel sample */
static inline void chan_input(flarm_t *f, chan_t *c, float xr, float xi) {
    float nr = c->nco_re[c->nco_pos], ni = c->nco_im[c->nco_pos];
    if (++c->nco_pos == c->nco_len) c->nco_pos = 0;
    float mr = xr * nr - xi * ni, mi = xr * ni + xi * nr;
    c->hist_re[c->hist_pos] = c->hist_re[c->hist_pos + FL_TAPS] = mr;
    c->hist_im[c->hist_pos] = c->hist_im[c->hist_pos + FL_TAPS] = mi;
    if (++c->hist_pos == FL_TAPS) c->hist_pos = 0;
    if (++c->decim < FL_DECIM) return;
    c->decim = 0;
    const float *hr = c->hist_re + c->hist_pos, *hi = c->hist_im + c->hist_pos;
    float yr = 0, yi = 0;
    for (int k = 0; k < FL_TAPS; k++) {
        yr += TAPS[k] * hr[k];
        yi += TAPS[k] * hi[k];
    }
    chan_sample(f, c, yr, yi);
}

#define FEED_CHUNK 16384

/* Demodulates 8-bit I/Q (len bytes, whole pairs) into the queue; records do not depend on how
 * the samples are split into calls. */
static void flarm_feed(flarm_t *f, const uint8_t *data, size_t len) {
    long long clipped = 0, s = 0;
    for (size_t i = 0; i < len; i++) {
        int v = (int)data[i] - 127;
        clipped += (data[i] == 0) | (data[i] == 255);
        s += v * v;
    }
    atomic_fetch_add(&f->clipped, clipped);
    atomic_fetch_add(&f->sumsq, s);
    atomic_fetch_add(&f->bytes, (long long)len);
    static __thread float x[2 * FEED_CHUNK];
    while (len >= 2) {
        size_t n = len / 2 < FEED_CHUNK ? len / 2 : FEED_CHUNK;
        for (size_t i = 0; i < 2 * n; i++) x[i] = U8F[data[i]];
        for (int k = 0; k < f->nch; k++) {
            chan_t *c = f->ch[k];
            for (size_t i = 0; i < n; i++) chan_input(f, c, x[2 * i], x[2 * i + 1]);
        }
        data += 2 * n;
        len -= 2 * n;
    }
}

static long long gcdll(long long a, long long b) {
    while (b) {
        long long t = a % b;
        a = b;
        b = t;
    }
    return a;
}

static void flarm_free(flarm_t *f);

/*
 * A decoder for the dongle at centre_hz and the channels given (Hz, at most FL_MAX_CH): those in
 * 869.4-869.65 MHz are ADS-L's O-band LDR, the others FLARM/OGN/ADS-L M-band style. Each must be
 * within 800 kHz of the centre, not within 200 kHz of it, and a whole 500 Hz from it, and at least
 * FL_MIN_SPACING from every other channel. NULL, with why in err, otherwise.
 */
static flarm_t *flarm_new(long long centre_hz, const long long *channels, int nch, char *err, size_t errlen) {
    pthread_once(&tables_once, init_tables);
    if (nch < 1 || nch > FL_MAX_CH) {
        snprintf(err, errlen, "1 to %d channels, not %d", FL_MAX_CH, nch);
        return NULL;
    }
    for (int k = 0; k < nch; k++) {
        long long off = channels[k] - centre_hz;
        if (llabs(off) > 800000 || llabs(off) < 200000 || off % 500 != 0) {
            snprintf(err, errlen, "the channel %.3f MHz cannot be received with the dongle at %.4f MHz", channels[k] / 1e6, centre_hz / 1e6);
            return NULL;
        }
        for (int j = 0; j < k; j++)
            if (llabs(channels[k] - channels[j]) < FL_MIN_SPACING) {
                snprintf(err, errlen, "the channels %.3f and %.3f MHz are closer than %d kHz", channels[j] / 1e6, channels[k] / 1e6,
                         FL_MIN_SPACING / 1000);
                return NULL;
            }
    }
    flarm_t *f = calloc(1, sizeof *f);
    if (f == NULL) goto oom;
    pthread_mutex_init(&f->lock, NULL);
    f->centre_hz = centre_hz;
    f->queue = calloc(QUEUE_LEN, JSON_LEN);
    f->taken = calloc(QUEUE_LEN, JSON_LEN);
    if (f->queue == NULL || f->taken == NULL) goto oom;
    for (int k = 0; k < nch; k++) {
        chan_t *c = calloc(1, sizeof *c);
        if (c == NULL) goto oom;
        f->ch[f->nch++] = c;
        c->freq_hz = channels[k];
        c->ldr = channels[k] >= 869400000 && channels[k] <= 869650000;
        long long off = channels[k] - centre_hz;
        c->nco_len = (int)(FL_RATE / gcdll(llabs(off), FL_RATE));
        c->nco_re = malloc(sizeof(float) * (size_t)c->nco_len);
        c->nco_im = malloc(sizeof(float) * (size_t)c->nco_len);
        if (c->nco_re == NULL || c->nco_im == NULL) goto oom;
        for (int i = 0; i < c->nco_len; i++) {
            double ph = -2 * M_PI * (double)off * i / FL_RATE;
            c->nco_re[i] = (float)cos(ph);
            c->nco_im[i] = (float)sin(ph);
        }
        c->prev_re = 1;
    }
    return f;
oom:
    snprintf(err, errlen, "out of memory");
    if (f) flarm_free(f);
    return NULL;
}

static void flarm_free(flarm_t *f) {
#ifndef FLARM_TEST
    if (f->dev) {
        rtlsdr_set_bias_tee(f->dev, 0);  /* librtlsdr's close leaves the bias-T as it was */
        rtlsdr_close(f->dev);
    }
#endif
    for (int k = 0; k < f->nch; k++) {
        free(f->ch[k]->nco_re);
        free(f->ch[k]->nco_im);
        free(f->ch[k]);
    }
    pthread_mutex_destroy(&f->lock);
    free(f->queue);
    free(f->taken);
    free(f);
}

static long long withheld_total(flarm_t *f) {
    long long n = 0;
    for (int i = 0; i < W_COUNT; i++) n += atomic_load(&f->withheld[i]);
    return n;
}

#ifndef FLARM_TEST

static __thread char last_error[256];

static void on_samples(unsigned char *buf, uint32_t len, void *ctx) {
    flarm_t *f = ctx;
    if (atomic_load(&f->stopping)) {
        rtlsdr_cancel_async(f->dev);
        return;
    }
    flarm_feed(f, buf, len & ~1u);
}

static void *reader(void *arg) {
    flarm_t *f = arg;
    rtlsdr_reset_buffer(f->dev);
    int r = rtlsdr_read_async(f->dev, on_samples, f, ASYNC_BUFFERS, BUF_LEN);
    if (r < 0 && !atomic_load(&f->stopping)) {
        atomic_store(&f->last_error, r);
        LOGW("FLARM: rtlsdr_read_async ended with %d", r);
    }
    return NULL;
}

static int nearest_gain(rtlsdr_dev_t *dev, int target) {
    int count = rtlsdr_get_tuner_gains(dev, NULL);
    if (count <= 0) return target;
    int *gains = calloc((size_t)count, sizeof(int));
    if (gains == NULL) return target;
    rtlsdr_get_tuner_gains(dev, gains);
    int nearest = gains[0];
    for (int i = 0; i < count; i++) {
        if (abs(target - gains[i]) < abs(target - nearest)) nearest = gains[i];
    }
    free(gains);
    return nearest;
}

static flarm_t *open_common(JNIEnv *env, jlong centre, jlongArray channels) {
    last_error[0] = '\0';
    jsize n = channels ? (*env)->GetArrayLength(env, channels) : 0;
    long long ch[FL_MAX_CH] = {0};
    if (n > FL_MAX_CH) n = FL_MAX_CH + 1;  /* refused below, with why */
    jlong tmp[FL_MAX_CH + 1];
    if (n > 0) (*env)->GetLongArrayRegion(env, channels, 0, n > FL_MAX_CH ? FL_MAX_CH : n, tmp);
    for (int i = 0; i < n && i < FL_MAX_CH; i++) ch[i] = tmp[i];
    return flarm_new(centre, ch, n, last_error, sizeof last_error);
}

/* gain in tenths of a dB, or AUTO_GAIN (-100); ppm 0 for none */
JNIEXPORT jlong JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeOpenFlarm(JNIEnv *env, jclass cls, jint fd, jint gain, jint ppm,
                                                                    jlong centre, jlongArray channels) {
    flarm_t *f = open_common(env, centre, channels);
    if (f == NULL) return 0;
    int r = rtlsdr_open_fd(&f->dev, fd);
    if (r < 0) {
        f->dev = NULL;
        snprintf(last_error, sizeof last_error, "librtlsdr could not open the dongle (rtlsdr_open_fd: %d)", r);
        flarm_free(f);
        return 0;
    }
    f->tuner_type = (int)rtlsdr_get_tuner_type(f->dev);
    if (gain == AUTO_GAIN) {
        rtlsdr_set_tuner_gain_mode(f->dev, 0);
    } else {
        rtlsdr_set_tuner_gain_mode(f->dev, 1);
        rtlsdr_set_tuner_gain(f->dev, nearest_gain(f->dev, gain));
    }
    if (ppm != 0) rtlsdr_set_freq_correction(f->dev, ppm);
    /* Off, whatever an earlier session left on: the dongle keeps its bias-T until unplugged */
    rtlsdr_set_bias_tee(f->dev, 0);
    if (centre <= 0 || centre > 0xFFFFFFFFLL || rtlsdr_set_center_freq(f->dev, (uint32_t)centre) < 0 ||
        rtlsdr_set_sample_rate(f->dev, FL_RATE) < 0) {
        snprintf(last_error, sizeof last_error, "the dongle cannot tune to %.4f MHz at 2 MS/s", centre / 1e6);
        flarm_free(f);
        return 0;
    }
    if (pthread_create(&f->thread, NULL, reader, f) != 0) {
        snprintf(last_error, sizeof last_error, "cannot start the FLARM thread");
        flarm_free(f);
        return 0;
    }
    f->thread_started = 1;
    LOGI("FLARM band at %.4f MHz, %d channels, tuner type %d, gain %s", centre / 1e6, f->nch, f->tuner_type,
         gain == AUTO_GAIN ? "auto" : "manual");
    return (jlong)(intptr_t)f;
}

/* No dongle: samples come from nativeFlarmFeed (a debug build's I/Q playback), recorded at centre. */
JNIEXPORT jlong JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeFlarmOpenPlayback(JNIEnv *env, jclass cls, jlong centre,
                                                                            jlongArray channels) {
    return (jlong)(intptr_t)open_common(env, centre, channels);
}

JNIEXPORT void JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeFlarmFeed(JNIEnv *env, jclass cls, jlong h, jbyteArray buf, jint len) {
    flarm_t *f = (flarm_t *)(intptr_t)h;
    jbyte *p = (*env)->GetByteArrayElements(env, buf, NULL);
    if (p == NULL) return;
    flarm_feed(f, (const uint8_t *)p, (size_t)len & ~(size_t)1);
    (*env)->ReleaseByteArrayElements(env, buf, p, JNI_ABORT);
}

JNIEXPORT jstring JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeFlarmLastError(JNIEnv *env, jclass cls) {
    return (*env)->NewStringUTF(env, last_error);
}

JNIEXPORT jint JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeFlarmTunerType(JNIEnv *env, jclass cls, jlong h) {
    return ((flarm_t *)(intptr_t)h)->tuner_type;
}

/* The records since the last poll, oldest first */
JNIEXPORT jobjectArray JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeFlarmPoll(JNIEnv *env, jclass cls, jlong h) {
    flarm_t *f = (flarm_t *)(intptr_t)h;
    pthread_mutex_lock(&f->lock);
    int n = f->q_count;
    for (int k = 0; k < n; k++) memcpy(f->taken[k], f->queue[(f->q_head + k) % QUEUE_LEN], JSON_LEN);
    f->q_head = (f->q_head + n) % QUEUE_LEN;
    f->q_count = 0;
    pthread_mutex_unlock(&f->lock);
    jclass string = (*env)->FindClass(env, "java/lang/String");
    jobjectArray out = (*env)->NewObjectArray(env, n, string, NULL);
    if (out == NULL) return NULL;
    for (int k = 0; k < n; k++) {
        jstring s = (*env)->NewStringUTF(env, f->taken[k]);
        (*env)->SetObjectArrayElement(env, out, k, s);
        (*env)->DeleteLocalRef(env, s);
    }
    return out;
}

/* [bytes of samples, records, records dropped, last read_async error, bytes clipped, sum of
 *  squares, packets withheld (NoTrack, encrypted, not a position...), OGN packets not verified
 *  (no LDPC in this build), packets whose CRC or FEC failed after their sync word] */
JNIEXPORT jlongArray JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeFlarmStats(JNIEnv *env, jclass cls, jlong h) {
    flarm_t *f = (flarm_t *)(intptr_t)h;
    jlong v[9] = {
        (jlong)atomic_load(&f->bytes), (jlong)atomic_load(&f->records), (jlong)atomic_load(&f->dropped),
        (jlong)atomic_load(&f->last_error), (jlong)atomic_load(&f->clipped), (jlong)atomic_load(&f->sumsq),
        (jlong)withheld_total(f), (jlong)atomic_load(&f->unverified), (jlong)atomic_load(&f->crc_failed),
    };
    jlongArray out = (*env)->NewLongArray(env, 9);
    if (out != NULL) (*env)->SetLongArrayRegion(env, out, 0, 9, v);
    return out;
}

JNIEXPORT void JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeFlarmClose(JNIEnv *env, jclass cls, jlong h) {
    flarm_t *f = (flarm_t *)(intptr_t)h;
    if (f == NULL) return;
    atomic_store(&f->stopping, 1);
    if (f->dev) rtlsdr_cancel_async(f->dev);
    if (f->thread_started) pthread_join(f->thread, NULL);
    flarm_free(f);
}

#endif /* FLARM_TEST */
