/*
 * UAT (978 MHz) downlink from an RTL-SDR dongle, for the app's "UAT 978 MHz" preset: aircraft
 * positions and identities, as Kismet's rtladsb source would carry them in a JSON record of type
 * "uat978" (the contract: see the app's docs). Uplink (FIS-B weather and NOTAMs, TIS-B
 * heartbeats) is demodulated, as dump978 always does, then counted and dropped: downlink only.
 *
 * The demodulator is dump978's (mutability/dump978, sources.env), its dump978.c included below
 * unchanged at 2.083334 MS/s: two samples a bit, the phase of each sample from an atan2 table,
 * the sync word found with up to four bit errors, and Reed-Solomon correction (its fec.c, with
 * Phil Karn's fec library). Its output, the frames it prints as "-<hex>;rs=N;", comes here
 * instead of to stdout; each downlink frame is decoded with dump978's uat_decode.c, as its
 * uat2text and uat2json do, and handed to the app as one JSON line. A few fields uat_decode.c
 * reads wrongly, or by the older DO-282A alone, are read from the frame itself here, as DO-282B
 * and FlightAware's dump978-fa (uat_message.cc) read them: the mode-status flags of MOPS version
 * 2 and later, a ground target's size and speed, the site ID of an ADS-R target, and a squawk
 * that is not one (uat_json).
 *
 * The dongle is opened from the file descriptor Android's USB host API gives (rtlsdr_open_fd);
 * the samples are demodulated on librtlsdr's callback thread, the records queued until the app
 * polls them. A debug build of the app can feed recorded samples instead (nativeUatFeed).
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

#include "uat.h"
#include "uat_decode.h"
#include "fec.h"

#ifndef UAT_TEST
#include <jni.h>
#include <android/log.h>
#include <rtl-sdr.h>
#define TAG "krnative"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, TAG, __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, TAG, __VA_ARGS__)
#else
typedef struct rtlsdr_dev rtlsdr_dev_t;
#endif

#define UAT_RATE 2083334
#define UAT_FREQ 978000000
#define UAT_FREQ_KHZ 978000
#define ASYNC_BUFFERS 12
#define BUF_LEN (16 * 16384)
#define AUTO_GAIN (-100)
#define QUEUE_LEN 512
#define JSON_LEN 1024
#define LINE_LEN 2048  /* one frame as dump978 prints it: an uplink frame is 864 hex digits */

typedef struct uat {
    rtlsdr_dev_t *dev;
    pthread_t thread;
    int thread_started;
    atomic_int stopping;
    int tuner_type;
    /* dump978's read_from_stdin() state: samples, phases once converted, kept across buffers */
    uint16_t buffer[65536];
    int used;
    uint64_t offset;
    /* one frame as dump978 prints it */
    char line[LINE_LEN];
    size_t line_len;
    int raw;                /* test only: queue the frames as dump978 prints them, uplink too */
    pthread_mutex_t lock;   /* the queue */
    char (*queue)[JSON_LEN];
    int q_head, q_count;
    char (*taken)[JSON_LEN];  /* what a poll takes out of the queue, outside the lock */
    atomic_llong bytes, frames, uplinks, dropped, clipped, sumsq;
    atomic_int last_error;
} uat_t;

/* The instance whose samples this thread demodulates: dump978's functions have no context */
static __thread uat_t *current;

static int uat_fprintf(FILE *f, const char *fmt, ...);
static int uat_fflush(FILE *f);

/* ---- dump978.c, as it is ---------------------------------------------------------------- */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#define fprintf uat_fprintf
#define fflush uat_fflush
#define main dump978_main
#include "dump978.c"
#undef main
#undef fflush
#undef fprintf
#pragma GCC diagnostic pop
/* dump978.c defines phi_difference() inline only (C99): this declaration makes it a definition
 * here too, for a build that does not inline it */
int16_t phi_difference(uint16_t from, uint16_t to);
/* ------------------------------------------------------------------------------------------ */

static pthread_once_t tables_once = PTHREAD_ONCE_INIT;

static void init_tables(void) {
    make_atan2_table();
    init_fec();
}

static void enqueue(uat_t *u, const char *s) {
    pthread_mutex_lock(&u->lock);
    if (u->q_count == QUEUE_LEN) {
        u->q_head = (u->q_head + 1) % QUEUE_LEN;  /* the oldest goes */
        u->q_count--;
        atomic_fetch_add(&u->dropped, 1);
    }
    int at = (u->q_head + u->q_count) % QUEUE_LEN;
    strncpy(u->queue[at], s, JSON_LEN - 1);
    u->queue[at][JSON_LEN - 1] = '\0';
    u->q_count++;
    pthread_mutex_unlock(&u->lock);
}

static const char *QUALIFIERS[8] = {
    "adsb_icao", "adsb_other", "tisb_icao", "tisb_trackfile", "vehicle", "fixed_beacon", "adsr_other", "reserved",
};
/* How the target reached us: from itself, or relayed by a ground station (DO-282B 2.2.4.5.1.2) */
static const char *RELAYS[8] = {"none", "none", "tisb_or_adsr", "tisb", "none", "none", "adsr", "none"};
static const char *AIRGROUND[4] = {"airborne_subsonic", "airborne_supersonic", "ground", "reserved"};

typedef struct {
    char *p;
    size_t left;
    int n;  /* fields so far */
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

/*
 * A ground target's size, by its 4-bit A/V length and width code (frame byte 16, bits 2-5):
 * DO-282B Table 2-35, as dump978-fa's uat_message.cc has it. Code 0 is "no data"; the others give
 * the size category's upper bounds, length 15 + 10 * (code >> 1) m and the width below. dump978's
 * uat_decode.c takes the length from the code's low 3 bits instead of its high 3 (its
 * (frame[15] & 0x38) >> 3), so it is wrong for most codes, and it sends code 0 as 15 x 11.5 m.
 */
static const double AV_WIDTHS[16] = {0, 23, 28.5, 34, 33, 38, 39.5, 45, 45, 52, 59.5, 67, 72.5, 80, 80, 90};

/* A flight plan ID that is a Mode 3/A code: 4 octal digits, as dump978-fa keeps one ("Enforce 4
 * digit octal squawk"); uat_decode.c names any text sent with CSID 0 a squawk */
static int is_squawk(const char *s) {
    for (int i = 0; i < 4; i++)
        if (s[i] < '0' || s[i] > '7') return 0;
    return s[4] == '\0';
}

/*
 * Whether the call sign or flight plan ID (bytes 18-23: 8 base-40 codes after the emitter
 * category) is one: 0-9, A-Z and 36, a space, then padding to the end (36, or 37). Code 37 before
 * the padding, and 38 and 39 anywhere, are no character of an aircraft identification (dump978-fa
 * decodes them as '*' and '?'); uat_decode.c names 37 a space and 38-39 '.', and would send, for
 * example, "N1.AB". A text of padding only is none either.
 */
static int callsign_ok(const uint8_t *frame) {
    int c[8];
    unsigned v = ((unsigned)frame[17] << 8) | frame[18];
    c[0] = (int)(v / 40 % 40);
    c[1] = (int)(v % 40);
    v = ((unsigned)frame[19] << 8) | frame[20];
    c[2] = (int)(v / 1600 % 40);
    c[3] = (int)(v / 40 % 40);
    c[4] = (int)(v % 40);
    v = ((unsigned)frame[21] << 8) | frame[22];
    c[5] = (int)(v / 1600 % 40);
    c[6] = (int)(v / 40 % 40);
    c[7] = (int)(v % 40);
    int end = 8;
    while (end > 0 && (c[end - 1] == 36 || c[end - 1] == 37)) end--;
    if (end == 0) return 0;
    for (int i = 0; i < end; i++)
        if (c[i] > 36) return 0;
    return 1;
}

/*
 * One downlink frame as the "uat978" record: dump978's decoded fields, under the names and in the
 * units the contract gives. Only identifiers, positions and the aircraft's state: no free text
 * (UAT downlink has none) and nothing of the uplink. Where uat_decode.c reads a field wrongly,
 * the frame is read here instead (see each).
 */
static int uat_json(uint8_t *frame, int rs_errors, char *out, size_t cap) {
    struct uat_adsb_mdb m;
    uat_decode_adsb_mdb(frame, &m);
    jbuf_t b = {out, cap, 0};
    char addr[8];
    snprintf(addr, sizeof addr, "%06x", m.address & 0xffffff);
    int q = m.address_qualifier & 7;
    jput(&b, "{");
    JSTR(&b, "address", addr);
    JINT(&b, "address_qualifier", q);
    JSTR(&b, "address_type", QUALIFIERS[q]);
    JBOOL(&b, "icao", q == 0 || q == 2);
    JSTR(&b, "relay", RELAYS[q]);
    JINT(&b, "payload_type", m.mdb_type);
    JINT(&b, "freq_khz", UAT_FREQ_KHZ);
    JINT(&b, "rs_errors", rs_errors);
    if (m.has_sv) {
        if (m.position_valid) {
            JNUM(&b, "lat", "%.6f", m.lat);
            JNUM(&b, "lon", "%.6f", m.lon);
        }
        JINT(&b, "nic", m.nic);
        if (m.altitude_type == ALT_BARO) JINT(&b, "alt_baro_ft", m.altitude);
        else if (m.altitude_type == ALT_GEO) JINT(&b, "alt_geo_ft", m.altitude);
        JSTR(&b, "airground", AIRGROUND[m.airground_state & 3]);
        int ground = m.airground_state == AG_GROUND;
        if (m.ns_vel_valid) JINT(&b, "ns_vel_kt", m.ns_vel);
        if (m.ew_vel_valid) JINT(&b, "ew_vel_kt", m.ew_vel);
        if (ground) {
            /* 10 bits on the ground (DO-282B; dump978-fa's Bits(13,5,14,6)), 0 for none. dump978
             * reads 11, the reserved bit ahead of them too: a frame that sets it and sends no
             * speed would give (0 - 1) in a uint16_t, 65535 kt */
            int raw_gs = ((frame[12] & 0x0f) << 6) | (frame[13] >> 2);
            if (raw_gs != 0) JINT(&b, "gs_kt", raw_gs - 1);
        } else if (m.speed_valid) {
            JINT(&b, "gs_kt", m.speed);
        }
        switch (m.track_type) {
        case TT_TRACK: JINT(&b, "track_deg", m.track); break;
        case TT_MAG_HEADING: JINT(&b, "heading_deg", m.track); JSTR(&b, "heading_ref", "magnetic"); break;
        case TT_TRUE_HEADING: JINT(&b, "heading_deg", m.track); JSTR(&b, "heading_ref", "true"); break;
        default: break;
        }
        if (m.vert_rate_source != ALT_INVALID) {
            JINT(&b, "vert_rate_fpm", m.vert_rate);
            JSTR(&b, "vert_rate_src", m.vert_rate_source == ALT_BARO ? "baro" : "geo");
        }
        if (ground) {
            int code = (frame[15] & 0x78) >> 3;  /* not dump978's length (AV_WIDTHS) */
            if (code != 0) {
                JNUM(&b, "length_m", "%.1f", 15.0 + 10.0 * (code >> 1));
                JNUM(&b, "width_m", "%.1f", AV_WIDTHS[code]);
            }
            /* The GPS antenna offset (DO-282B, as dump978-fa reads it): with bit 16,7 set, a
             * longitudinal offset code in bits 16,8-17,4, of which 1 is "position offset applied
             * by the sensor" and 2-31 an offset not applied; 0 is no data, and bit 16,7 clear a
             * lateral offset, which says nothing of it. uat_decode.c reads DO-282A's bit 16,6. */
            if (frame[15] & 0x02) {
                int lon_code = ((frame[15] & 0x01) << 4) | (frame[16] >> 4);
                if (lon_code != 0) JBOOL(&b, "position_offset", lon_code == 1);
            }
        }
        /* Byte 17's last 4 bits: the site ID of a target a ground station relays (TIS-B, and ADS-R:
         * qualifiers 2, 3 and 6), else the UTC-coupled flag and 3 bits of uplink feedback (0, 1, 4,
         * 5); 7 is reserved. As dump978-fa reads it; uat_decode.c knows only 2 and 3. */
        switch (q) {
        case 2: case 3: case 6: JINT(&b, "tisb_site_id", frame[16] & 0x0f); break;
        case 7: break;
        default: JBOOL(&b, "utc_coupled", frame[16] & 0x08); break;
        }
    }
    if (m.has_ms) {
        JINT(&b, "emitter_category", m.emitter_category);
        /* set * 8 + code: A0-A7 0-7, B0-B7 8-15, C0-C7 16-23, D0-D7 24-31 (dump978's
         * uat2esnt.c:532-548, as 1090 MHz ADS-B names them); 32-39 are reserved, without a name */
        if (m.emitter_category < 32) {
            char code[3] = {"ABCD"[m.emitter_category / 8], (char)('0' + m.emitter_category % 8), '\0'};
            JSTR(&b, "emitter_category_code", code);
        }
        if (!callsign_ok(frame)) {
            /* neither: not a text of the identification alphabet */
        } else if (m.callsign_type == CS_CALLSIGN) {
            JSTR(&b, "callsign", m.callsign);
        } else if (m.callsign_type == CS_SQUAWK && is_squawk(m.callsign)) {
            JSTR(&b, "squawk", m.callsign);
        }
        JINT(&b, "emergency", m.emergency_status);
        JINT(&b, "uat_version", m.uat_version);
        JINT(&b, "sil", m.sil);
        JINT(&b, "transmit_mso", m.transmit_mso);
        JINT(&b, "nac_p", m.nac_p);
        JINT(&b, "nac_v", m.nac_v);
        JINT(&b, "nic_baro", m.nic_baro);
        /* Byte 27: the capability codes and operational modes, by the MOPS version. uat_decode.c
         * reads every frame by DO-282A (versions 0 and 1); DO-282B (version 2, most aircraft now)
         * has a third capability code ahead, so from the second flag on each is a bit later, and
         * no heading flag. As dump978-fa (uat_message.cc DecodeMS) and Stratux ("UAT version 2")
         * read version 2. */
        uint8_t flags = frame[26];
        if (m.uat_version >= 2) {
            JBOOL(&b, "uat_in", flags & 0x80);
            JBOOL(&b, "es_in", flags & 0x40);
            JBOOL(&b, "acas", flags & 0x20);  /* TCAS operational */
            JBOOL(&b, "acas_ra_active", flags & 0x10);
            JBOOL(&b, "ident", flags & 0x08);
            JBOOL(&b, "atc_services", flags & 0x04);
        } else {
            JBOOL(&b, "cdti", flags & 0x80);
            JBOOL(&b, "acas", flags & 0x40);
            JBOOL(&b, "acas_ra_active", flags & 0x20);
            JBOOL(&b, "ident", flags & 0x10);
            JBOOL(&b, "atc_services", flags & 0x08);
            JSTR(&b, "ms_heading_ref", flags & 0x04 ? "magnetic" : "true");
        }
    }
    if (m.has_auxsv && m.sec_altitude_type != ALT_INVALID) {
        JINT(&b, m.sec_altitude_type == ALT_BARO ? "alt_secondary_baro_ft" : "alt_secondary_geo_ft", m.sec_altitude);
    }
    jput(&b, "}");
    return b.left > 1;
}

static int hexval(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* dump978 prints a frame with a few fprintf calls: they build the line here */
static int uat_fprintf(FILE *f, const char *fmt, ...) {
    uat_t *u = current;
    if (u == NULL || u->line_len >= LINE_LEN - 1) return 0;
    va_list ap;
    va_start(ap, fmt);
    int w = vsnprintf(u->line + u->line_len, LINE_LEN - u->line_len, fmt, ap);
    va_end(ap);
    if (w > 0) u->line_len += (size_t)w < LINE_LEN - u->line_len ? (size_t)w : LINE_LEN - 1 - u->line_len;
    return w;
}

/* ... and its fflush(stdout) ends the frame: "-<hex>;" downlink, "+<hex>;" uplink, ";rs=N" */
static int uat_fflush(FILE *f) {
    uat_t *u = current;
    if (u == NULL || u->line_len == 0) return 0;
    u->line[u->line_len] = '\0';
    char *line = u->line;
    u->line_len = 0;
    char *nl = strchr(line, '\n');
    if (nl) *nl = '\0';
    if (u->raw) {
        enqueue(u, line);
        if (line[0] == '+') atomic_fetch_add(&u->uplinks, 1);
        else atomic_fetch_add(&u->frames, 1);
        return 0;
    }
    if (line[0] == '+') {
        atomic_fetch_add(&u->uplinks, 1);  /* downlink only */
        return 0;
    }
    if (line[0] != '-') return 0;
    uint8_t frame[LONG_FRAME_DATA_BYTES];
    int len = 0;
    const char *p = line + 1;
    while (len < LONG_FRAME_DATA_BYTES && hexval(p[0]) >= 0 && hexval(p[1]) >= 0) {
        frame[len++] = (uint8_t)(hexval(p[0]) << 4 | hexval(p[1]));
        p += 2;
    }
    if (len != SHORT_FRAME_DATA_BYTES && len != LONG_FRAME_DATA_BYTES) return 0;
    while (len < LONG_FRAME_DATA_BYTES) frame[len++] = 0;  /* a basic frame: no MS, no AUXSV */
    int rs = 0;
    const char *r = strstr(line, ";rs=");
    if (r) rs = atoi(r + 4);
    char json[JSON_LEN];
    if (uat_json(frame, rs, json, sizeof json)) {
        atomic_fetch_add(&u->frames, 1);
        enqueue(u, json);
    }
    return 0;
}

/*
 * The fewest samples process_buffer() can take: it scans for a sync word only where a whole
 * uplink frame could follow, and with fewer than this it scans nothing and returns a negative
 * count, (0 - SYNC_BITS) * 2. dump978's read_from_stdin() never hands it so few, as it reads into
 * a buffer left with room for 64 Ki samples; here a buffer of librtlsdr's, split by the room the
 * last one left, can end in a few hundred samples. Those wait for the next buffer instead.
 */
#define UAT_MIN_SAMPLES (2 * (2 * SYNC_BITS + UPLINK_FRAME_BITS))

/*
 * Demodulates samples into the queue: dump978's read_from_stdin(), reading from memory. The
 * frames it finds do not depend on how the samples are split into calls.
 */
static void uat_feed(uat_t *u, const uint8_t *data, size_t len) {
    long long c = 0, s = 0;
    for (size_t i = 0; i < len; i++) {
        int v = (int)data[i] - 127;
        c += (data[i] == 0) | (data[i] == 255);
        s += v * v;
    }
    atomic_fetch_add(&u->clipped, c);
    atomic_fetch_add(&u->sumsq, s);
    atomic_fetch_add(&u->bytes, (long long)len);
    char *buffer = (char *)u->buffer;
    current = u;
    while (len > 0) {
        size_t room = sizeof u->buffer - (size_t)u->used;
        size_t n = len < room ? len : room;
        memcpy(buffer + u->used, data, n);
        convert_to_phi((uint16_t *)(buffer + (u->used & ~1)), (int)(((u->used & 1) + n) / 2));
        u->used += (int)n;
        data += n;
        len -= n;
        if (u->used / 2 < UAT_MIN_SAMPLES) continue;  /* too few to scan: more first */
        int processed = process_buffer((uint16_t *)buffer, u->used / 2, u->offset);
        if (processed < 0) processed = 0;  /* cannot happen with UAT_MIN_SAMPLES; never read before the buffer */
        u->used -= processed * 2;
        u->offset += (uint64_t)processed;
        if (u->used > 0 && processed > 0) memmove(buffer, buffer + processed * 2, (size_t)u->used);
    }
    current = NULL;
}

static uat_t *uat_new(void) {
    pthread_once(&tables_once, init_tables);
    uat_t *u = calloc(1, sizeof *u);
    if (u == NULL) return NULL;
    pthread_mutex_init(&u->lock, NULL);
    u->queue = calloc(QUEUE_LEN, JSON_LEN);
    u->taken = calloc(QUEUE_LEN, JSON_LEN);
    if (u->queue == NULL || u->taken == NULL) {
        free(u->queue);
        free(u->taken);
        pthread_mutex_destroy(&u->lock);
        free(u);
        return NULL;
    }
    return u;
}

static void uat_free(uat_t *u) {
#ifndef UAT_TEST
    if (u->dev) {
        rtlsdr_set_bias_tee(u->dev, 0);  /* librtlsdr's close leaves the bias-T as it was */
        rtlsdr_close(u->dev);
    }
#endif
    pthread_mutex_destroy(&u->lock);
    free(u->queue);
    free(u->taken);
    free(u);
}

#ifndef UAT_TEST

static __thread char last_error[256];

static void on_samples(unsigned char *buf, uint32_t len, void *ctx) {
    uat_t *u = ctx;
    if (atomic_load(&u->stopping)) {
        rtlsdr_cancel_async(u->dev);
        return;
    }
    uat_feed(u, buf, len & ~1u);
}

static void *reader(void *arg) {
    uat_t *u = arg;
    rtlsdr_reset_buffer(u->dev);
    int r = rtlsdr_read_async(u->dev, on_samples, u, ASYNC_BUFFERS, BUF_LEN);
    if (r < 0 && !atomic_load(&u->stopping)) {
        atomic_store(&u->last_error, r);
        LOGW("UAT: rtlsdr_read_async ended with %d", r);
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

/* gain in tenths of a dB, or AUTO_GAIN (-100); ppm 0 for none */
JNIEXPORT jlong JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeOpenUat(JNIEnv *env, jclass cls, jint fd, jint gain, jint ppm) {
    last_error[0] = '\0';
    uat_t *u = uat_new();
    if (u == NULL) {
        snprintf(last_error, sizeof last_error, "out of memory");
        return 0;
    }
    int r = rtlsdr_open_fd(&u->dev, fd);
    if (r < 0) {
        u->dev = NULL;
        snprintf(last_error, sizeof last_error, "librtlsdr could not open the dongle (rtlsdr_open_fd: %d)", r);
        uat_free(u);
        return 0;
    }
    u->tuner_type = (int)rtlsdr_get_tuner_type(u->dev);
    if (gain == AUTO_GAIN) {
        rtlsdr_set_tuner_gain_mode(u->dev, 0);
    } else {
        rtlsdr_set_tuner_gain_mode(u->dev, 1);
        rtlsdr_set_tuner_gain(u->dev, nearest_gain(u->dev, gain));
    }
    if (ppm != 0) rtlsdr_set_freq_correction(u->dev, ppm);
    /* Off, whatever an earlier session left on: the dongle keeps its bias-T until unplugged */
    rtlsdr_set_bias_tee(u->dev, 0);
    if (rtlsdr_set_center_freq(u->dev, UAT_FREQ) < 0 || rtlsdr_set_sample_rate(u->dev, UAT_RATE) < 0) {
        snprintf(last_error, sizeof last_error, "the dongle cannot tune to 978 MHz at 2.083334 MS/s");
        uat_free(u);
        return 0;
    }
    if (pthread_create(&u->thread, NULL, reader, u) != 0) {
        snprintf(last_error, sizeof last_error, "cannot start the UAT thread");
        uat_free(u);
        return 0;
    }
    u->thread_started = 1;
    LOGI("UAT on 978 MHz, tuner type %d, gain %s", u->tuner_type, gain == AUTO_GAIN ? "auto" : "manual");
    return (jlong)(intptr_t)u;
}

/* No dongle: samples come from nativeUatFeed (a debug build's I/Q playback). */
JNIEXPORT jlong JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeUatOpenPlayback(JNIEnv *env, jclass cls) {
    last_error[0] = '\0';
    uat_t *u = uat_new();
    if (u == NULL) snprintf(last_error, sizeof last_error, "out of memory");
    return (jlong)(intptr_t)u;
}

JNIEXPORT void JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeUatFeed(JNIEnv *env, jclass cls, jlong h, jbyteArray buf, jint len) {
    uat_t *u = (uat_t *)(intptr_t)h;
    jbyte *p = (*env)->GetByteArrayElements(env, buf, NULL);
    if (p == NULL) return;
    uat_feed(u, (const uint8_t *)p, (size_t)len & ~(size_t)1);
    (*env)->ReleaseByteArrayElements(env, buf, p, JNI_ABORT);
}

JNIEXPORT jstring JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeUatLastError(JNIEnv *env, jclass cls) {
    return (*env)->NewStringUTF(env, last_error);
}

JNIEXPORT jint JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeUatTunerType(JNIEnv *env, jclass cls, jlong h) {
    return ((uat_t *)(intptr_t)h)->tuner_type;
}

/* The records since the last poll, oldest first */
JNIEXPORT jobjectArray JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeUatPoll(JNIEnv *env, jclass cls, jlong h) {
    uat_t *u = (uat_t *)(intptr_t)h;
    pthread_mutex_lock(&u->lock);
    int n = u->q_count;
    for (int k = 0; k < n; k++) memcpy(u->taken[k], u->queue[(u->q_head + k) % QUEUE_LEN], JSON_LEN);
    u->q_head = (u->q_head + n) % QUEUE_LEN;
    u->q_count = 0;
    pthread_mutex_unlock(&u->lock);
    jclass string = (*env)->FindClass(env, "java/lang/String");
    jobjectArray out = (*env)->NewObjectArray(env, n, string, NULL);
    if (out == NULL) return NULL;
    for (int k = 0; k < n; k++) {
        jstring s = (*env)->NewStringUTF(env, u->taken[k]);
        (*env)->SetObjectArrayElement(env, out, k, s);
        (*env)->DeleteLocalRef(env, s);
    }
    return out;
}

/* [bytes of samples, downlink records, records dropped, last read_async error, bytes clipped,
 *  sum of squares, uplink frames dropped] */
JNIEXPORT jlongArray JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeUatStats(JNIEnv *env, jclass cls, jlong h) {
    uat_t *u = (uat_t *)(intptr_t)h;
    jlong v[7] = {
        (jlong)atomic_load(&u->bytes), (jlong)atomic_load(&u->frames), (jlong)atomic_load(&u->dropped),
        (jlong)atomic_load(&u->last_error), (jlong)atomic_load(&u->clipped), (jlong)atomic_load(&u->sumsq),
        (jlong)atomic_load(&u->uplinks),
    };
    jlongArray out = (*env)->NewLongArray(env, 7);
    if (out != NULL) (*env)->SetLongArrayRegion(env, out, 0, 7, v);
    return out;
}

JNIEXPORT void JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeUatClose(JNIEnv *env, jclass cls, jlong h) {
    uat_t *u = (uat_t *)(intptr_t)h;
    if (u == NULL) return;
    atomic_store(&u->stopping, 1);
    if (u->dev) rtlsdr_cancel_async(u->dev);
    if (u->thread_started) pthread_join(u->thread, NULL);
    uat_free(u);
}

#endif /* UAT_TEST */
