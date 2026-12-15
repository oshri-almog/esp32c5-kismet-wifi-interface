/*
 * The app's FLARM-band decoder (../flarm.c: ADS-L, OGNTP, the FAMP clear header) on a PC, with
 * no phone, no dongle and no radio. Two modes:
 *
 *   ./flarm_test [-C CENTRE] [-c CH,CH...] [-k BYTES] [-s SEED] FILE.cu8|-
 *       8-bit I/Q at 2 MS/s recorded with the dongle at CENTRE (Hz; 868862500 by default, the
 *       Europe preset's), the channels CH (Hz; 868.2, 868.4 and 869.525 MHz by default). Prints
 *       each record as the app hands it to Kismet, one JSON line, and at the end a line
 *       "stats {...}" on stderr. -k: the samples go to the decoder BYTES at a time (262144, as
 *       librtlsdr hands them over; 0 for random sizes, -s seeds them): the records must not
 *       depend on it.
 *
 *   ./flarm_test -p FILE|-
 *       Packets, one a line, "<kind> <hex> [name]" ('#' starts a comment), after the demodulator: "flarm" (26 bytes with the
 *       CRC), "ogn" (26 bytes with the LDPC parity), "adsl" (the length byte and the network
 *       packet, M-band), "adsl-ldr" (31 bytes after the LDR sync word). Prints each one's record,
 *       or "withheld <why>", or "rejected <why>" (a check failed), after the name: the parsers
 *       and the privacy rules on fixtures, with no I/Q at all.
 *
 * Built with -DKR_OGN_LDPC and test/ogn_ldpc_table.h (test/ogn-ldpc-table.sh) it checks OGN's
 * LDPC parity and decodes OGN; without, it counts OGN packets as unverified, as the app does.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define FLARM_TEST
#include "../flarm.c"

static const char *label = "";  /* packet mode: the fixture's name, before each output line */

static void print_record(flarm_t *f, const char *s) {
    (void)f;
    printf("%s%s\n", label, s);
}

static void say(const char *s) { printf("%s%s\n", label, s); }

static int hexbytes(const char *s, uint8_t *out, int cap) {
    int n = 0;
    while (s[0] && s[1] && n < cap) {
        unsigned v;
        if (sscanf(s, "%2x", &v) != 1) break;
        out[n++] = (uint8_t)v;
        s += 2;
    }
    return n;
}

/* The same checks and parsers the demodulator's packets go through, on packet bytes */
static void packet_line(flarm_t *f, const char *kind, const char *hex) {
    uint8_t b[80];
    int n = hexbytes(hex, b, sizeof b);
    link_t l = {868200000, -40.0f, 30.0f, 0.0f};
    long long w0 = withheld_total(f), r0 = atomic_load(&f->records);
    if (strcmp(kind, "flarm") == 0) {
        if (n != 26) { say("rejected length"); return; }
        uint16_t crc = crc16(crc16(0xFFFF, (const uint8_t[]){0x31, 0xFA, 0xB6}, 3), b, 24);
        if (crc != (uint16_t)(b[24] << 8 | b[25])) { say("rejected crc"); return; }
        famp_packet(f, b, &l);
    } else if (strcmp(kind, "ogn") == 0) {
        if (n != 26) { say("rejected length"); return; }
        if (popcount32(le32(b) & 0x0FFFFFFF) & 1) { say("rejected parity"); return; }
#ifdef KR_OGN_LDPC
        float soft[208];
        for (int i = 0; i < 208; i++) soft[i] = 1;
        int corrected = ogn_correct(b, soft);
        if (corrected < 0) { say("rejected ldpc"); return; }
        ogn_packet(f, b, corrected, &l);
#else
        say("rejected unverified");
        return;
#endif
    } else if (strcmp(kind, "adsl") == 0) {
        if (n < 13 || b[0] + 1 != n) { say("rejected length"); return; }
        int len = b[0];
        if (crc24(b + 1, len - 3) != ((uint32_t)b[len - 2] << 16 | (uint32_t)b[len - 1] << 8 | b[len])) {
            say("rejected crc");
            return;
        }
        if (!adsl_packet(f, b + 1, len, "M", &l)) { say("rejected not_adsl"); return; }
    } else if (strcmp(kind, "adsl-ldr") == 0) {
        if (n != 31) { say("rejected length"); return; }
        if (crc8_ldr(b + 6, 24) != b[30]) { say("rejected crc8"); return; }
        if (crc24(b + 6, 21) != ((uint32_t)b[27] << 16 | (uint32_t)b[28] << 8 | b[29])) { say("rejected crc"); return; }
        l.freq_hz = 869525000;
        if (!adsl_packet(f, b + 6, 24, "O-LDR", &l)) { say("rejected not_adsl"); return; }
    } else {
        say("rejected kind");
        return;
    }
    if (withheld_total(f) > w0) {
        for (int i = 0; i < W_COUNT; i++) {
            static long long last[W_COUNT];
            long long v = atomic_load(&f->withheld[i]);
            if (v > last[i]) printf("%swithheld %s\n", label, WITHHELD_NAME[i]);
            last[i] = v;
        }
    } else if (atomic_load(&f->records) == r0) {
        say("rejected none");
    }
}

static void stats(flarm_t *f) {
    fprintf(stderr, "stats {\"bytes\":%lld,\"records\":%lld,\"crc_failed\":%lld,\"ogn_unverified\":%lld",
            (long long)atomic_load(&f->bytes), (long long)atomic_load(&f->records), (long long)atomic_load(&f->crc_failed),
            (long long)atomic_load(&f->unverified));
    for (int i = 0; i < W_COUNT; i++) fprintf(stderr, ",\"withheld_%s\":%lld", WITHHELD_NAME[i], (long long)atomic_load(&f->withheld[i]));
    fprintf(stderr, "}\n");
}

int main(int argc, char **argv) {
    long long centre = 868862500;
    long long ch[FL_MAX_CH] = {868200000, 868400000, 869525000};
    int nch = 3, packets = 0;
    long chunk = BUF_LEN;
    unsigned seed = 1;
    const char *path = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-C") == 0 && i + 1 < argc) centre = atoll(argv[++i]);
        else if (strcmp(argv[i], "-c") == 0 && i + 1 < argc) {
            nch = 0;
            for (char *t = strtok(argv[++i], ","); t && nch < FL_MAX_CH; t = strtok(NULL, ",")) ch[nch++] = atoll(t);
        } else if (strcmp(argv[i], "-k") == 0 && i + 1 < argc) chunk = atol(argv[++i]);
        else if (strcmp(argv[i], "-s") == 0 && i + 1 < argc) seed = (unsigned)atol(argv[++i]);
        else if (strcmp(argv[i], "-p") == 0) packets = 1;
        else path = argv[i];
    }
    if (path == NULL || chunk < 0 || chunk > (1L << 24)) {
        fprintf(stderr, "usage: %s [-C HZ] [-c HZ,HZ] [-k BYTES] [-s SEED] FILE.cu8|-  or  %s -p FILE|-\n", argv[0], argv[0]);
        return 2;
    }
    FILE *in = strcmp(path, "-") == 0 ? stdin : fopen(path, "rb");
    if (in == NULL) {
        perror(path);
        return 1;
    }
    char err[256];
    flarm_t *f = packets ? flarm_new(868862500, (const long long[]){868200000}, 1, err, sizeof err)
                         : flarm_new(centre, ch, nch, err, sizeof err);
    if (f == NULL) {
        fprintf(stderr, "%s\n", err);
        return 1;
    }
    f->sink = print_record;
    if (packets) {
        char line[512];
        while (fgets(line, sizeof line, in)) {
            char kind[16], hex[400], name[64] = "", prefix[72] = "";
            if (line[0] == '#') continue;
            if (sscanf(line, "%15s %399s %63s", kind, hex, name) < 2) continue;
            if (name[0]) snprintf(prefix, sizeof prefix, "%s ", name);
            label = prefix;
            packet_line(f, kind, hex);
            fflush(stdout);
        }
    } else {
        srand(seed);
        size_t cap = chunk > 0 ? (size_t)chunk : 20000;
        unsigned char *buf = malloc(cap);
        if (buf == NULL) return 1;
        size_t n;
        for (;;) {
            size_t want = chunk > 0 ? (size_t)chunk & ~(size_t)1 : 2 * (size_t)(1 + rand() % 10000);
            if ((n = fread(buf, 1, want, in)) == 0) break;
            flarm_feed(f, buf, n & ~(size_t)1);
            fflush(stdout);
        }
        free(buf);
    }
    if (in != stdin) fclose(in);
    stats(f);
    flarm_free(f);
    return 0;
}
