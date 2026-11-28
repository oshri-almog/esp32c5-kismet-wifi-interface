/*
 * uat_synth: UAT baseband (8-bit unsigned I/Q at 2.083334 MS/s, as rtl_sdr writes it) from UAT
 * messages in dump978's text form ("-<hex>;" downlink, "+<hex>;" uplink), for testing the app's
 * UAT decoder without a radio. It writes a file or a pipe; nothing is transmitted.
 *
 * Reed-Solomon over GF(256), polynomial 0x187, first root 120, primitive element 1: the code
 * dump978's fec.c decodes. Basic downlink 18+12 bytes, long downlink 34+14, uplink 6 blocks of
 * 72+20, interleaved byte by byte. Binary CPFSK, modulation index h (0.6), two samples a bit, a 1
 * the higher frequency; a 36-bit sync word ahead of each frame.
 *
 * It assumes ideal symbol timing, so it tests the decoder's path, not its robustness on air.
 *
 *   uat_synth [repeat] [noise_sigma] [amplitude] [freq_offset_hz] < messages.txt > out.cu8
 *
 * After the feasibility study's tool of the same name; its own Reed-Solomon encoder, so that it
 * needs nothing but dump978's sample data.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FS 2083334.0
#define ADSB_SYNC 0xEACDDA4E2ULL
#define UPLINK_SYNC 0x153225B1DULL

static uint8_t gf_exp[512], gf_log[256];

static void gf_init(void) {
    int x = 1;
    for (int i = 0; i < 255; i++) {
        gf_exp[i] = (uint8_t)x;
        gf_log[x] = (uint8_t)i;
        x <<= 1;
        if (x & 0x100) x ^= 0x187;
    }
    for (int i = 255; i < 512; i++) gf_exp[i] = gf_exp[i - 255];
}

static uint8_t gf_mul(uint8_t a, uint8_t b) {
    return (a == 0 || b == 0) ? 0 : gf_exp[gf_log[a] + gf_log[b]];
}

/* g(x) = prod (x - a^(120+i)), i < nroots: g[k] the coefficient of x^k, g[nroots] = 1 */
static void genpoly(int nroots, uint8_t *g) {
    memset(g, 0, (size_t)nroots + 1);
    g[0] = 1;
    for (int i = 0; i < nroots; i++) {
        uint8_t root = gf_exp[(120 + i) % 255];
        for (int k = i + 1; k > 0; k--) g[k] = g[k - 1] ^ gf_mul(g[k], root);
        g[0] = gf_mul(g[0], root);
    }
}

/* Systematic: the parity after the data, data[0] the highest power (as Phil Karn's library) */
static void rs_encode(const uint8_t *data, int len, int nroots, uint8_t *parity) {
    uint8_t g[32];
    genpoly(nroots, g);
    memset(parity, 0, (size_t)nroots);
    for (int i = 0; i < len; i++) {
        uint8_t fb = data[i] ^ parity[0];
        for (int j = 0; j < nroots - 1; j++) parity[j] = parity[j + 1] ^ gf_mul(fb, g[nroots - 1 - j]);
        parity[nroots - 1] = gf_mul(fb, g[0]);
    }
}

static double phase = 0.0, noise = 4.0, amp = 60.0, foff = 0.0, h = 0.6;
static uint32_t rng = 978;

static double uniform(void) {
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return (rng + 1.0) / 4294967297.0;
}

static double gauss(void) {
    double u1 = uniform(), u2 = uniform();
    return sqrt(-2.0 * log(u1)) * cos(2 * M_PI * u2);
}

static void emit(double a, double dphi) {
    phase += dphi + 2 * M_PI * foff / FS;
    double i = 127.5 + a * cos(phase) + noise * gauss();
    double q = 127.5 + a * sin(phase) + noise * gauss();
    unsigned char b[2] = {(unsigned char)(i < 0 ? 0 : i > 255 ? 255 : i), (unsigned char)(q < 0 ? 0 : q > 255 ? 255 : q)};
    fwrite(b, 1, 2, stdout);
}

static void gap(int n) {
    for (int k = 0; k < n; k++) emit(0.0, 0.0);
}

static void send_bits(uint64_t sync, const uint8_t *buf, int nbytes) {
    double step = M_PI * h / 2.0; /* each sample: half of pi*h a bit */
    for (int b = 35; b >= 0; b--) {
        int bit = (int)((sync >> b) & 1);
        emit(amp, bit ? step : -step);
        emit(amp, bit ? step : -step);
    }
    for (int i = 0; i < nbytes; i++) {
        for (int b = 7; b >= 0; b--) {
            int bit = (buf[i] >> b) & 1;
            emit(amp, bit ? step : -step);
            emit(amp, bit ? step : -step);
        }
    }
}

static int hexval(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int main(int argc, char **argv) {
    int repeat = argc > 1 ? atoi(argv[1]) : 1;
    if (argc > 2) noise = atof(argv[2]);
    if (argc > 3) amp = atof(argv[3]);
    if (argc > 4) foff = atof(argv[4]);
    gf_init();

    static char lines[4000][1000];
    int n = 0;
    while (n < 4000 && fgets(lines[n], sizeof lines[n], stdin)) n++;

    for (int r = 0; r < repeat; r++) {
        for (int m = 0; m < n; m++) {
            const char *s = lines[m];
            if (s[0] != '-' && s[0] != '+') continue;
            uint8_t data[600];
            int len = 0;
            for (const char *p = s + 1; hexval(p[0]) >= 0 && hexval(p[1]) >= 0 && len < 600; p += 2)
                data[len++] = (uint8_t)(hexval(p[0]) << 4 | hexval(p[1]));
            gap(1500);
            if (s[0] == '-' && len == 18) {
                uint8_t f[30];
                memcpy(f, data, 18);
                rs_encode(f, 18, 12, f + 18);
                send_bits(ADSB_SYNC, f, 30);
            } else if (s[0] == '-' && len == 34) {
                uint8_t f[48];
                memcpy(f, data, 34);
                rs_encode(f, 34, 14, f + 34);
                send_bits(ADSB_SYNC, f, 48);
            } else if (s[0] == '+' && len == 432) {
                uint8_t blk[6][92], f[552];
                for (int b = 0; b < 6; b++) {
                    memcpy(blk[b], data + 72 * b, 72);
                    rs_encode(blk[b], 72, 20, blk[b] + 72);
                }
                for (int i = 0; i < 92; i++)
                    for (int b = 0; b < 6; b++) f[i * 6 + b] = blk[b][i];
                send_bits(UPLINK_SYNC, f, 552);
            }
        }
    }
    gap(40000);
    return 0;
}
