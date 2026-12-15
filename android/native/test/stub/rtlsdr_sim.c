/*
 * A simulated dongle for the PC tests: librtlsdr's functions as the app's native code calls them
 * (stub/rtl-sdr.h), over a dongle that delivers a buffer every few milliseconds and remembers what
 * was set on it. Included by test/dongle_test.c, and by test/jni_host.c for the JVM tests' build of
 * the I/Q writer. g_pause stops the buffers for a while; nothing goes over USB.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <rtl-sdr.h>

struct rtlsdr_dev {
    int unused;
};
static struct rtlsdr_dev g_dev;
static atomic_int g_bias = -1;   /* the dongle's bias-T: -1 never set since it was plugged in */
static atomic_int g_cancel, g_pause, g_tunes, g_running;
static atomic_uint g_freq;  /* the frequency librtlsdr was last told */
static atomic_int g_tuner = 5;  /* the tuner the dongle reports: R820T; 6 is the Blog V4's R828D */
static atomic_int g_direct;     /* librtlsdr's direct sampling: 0 off (as at open), 1 I, 2 Q branch */
/* the dongle's USB strings (an RTL-SDR Blog V4 Lite: "RTLSDRBlog", "Blog V4L", with an R820T) */
static const char *volatile g_manufact = "Realtek", *volatile g_product = "RTL2838UHIDIR";
/* what the tuner holds: its gain mode (0 automatic, 1 manual, as at open: automatic), its gain
 * and whether its IF filter was set for the sample rate since its last init (-1 at open) */
static atomic_int g_gain_mode, g_gain = -1, g_bw_set = -1, g_inits;
static const int g_every_us = 4000;  /* a buffer every 4 ms: 128 KiB of them are 32 MiB/s */

int rtlsdr_open_fd(rtlsdr_dev_t **dev, int fd) {
    (void)fd;
    *dev = &g_dev;
    atomic_store(&g_cancel, 0);
    atomic_store(&g_direct, 0);
    atomic_store(&g_gain_mode, 0);
    atomic_store(&g_gain, -1);
    atomic_store(&g_bw_set, -1);
    atomic_store(&g_inits, 0);
    return 0;
}
/* As librtlsdr's: clears and fills 256 bytes of each it is given */
int rtlsdr_get_usb_strings(rtlsdr_dev_t *d, char *manufact, char *product, char *serial) {
    (void)d;
    if (manufact) { memset(manufact, 0, 256); strncpy(manufact, g_manufact, 255); }
    if (product) { memset(product, 0, 256); strncpy(product, g_product, 255); }
    if (serial) { memset(serial, 0, 256); strncpy(serial, "00000001", 255); }
    return 0;
}
int rtlsdr_set_tuner_bandwidth(rtlsdr_dev_t *d, uint32_t bw) { (void)d; (void)bw; atomic_store(&g_bw_set, 1); return 0; }
int rtlsdr_close(rtlsdr_dev_t *dev) { (void)dev; return 0; }  /* as librtlsdr's: the bias-T stays */
int rtlsdr_get_tuner_type(rtlsdr_dev_t *dev) { (void)dev; return atomic_load(&g_tuner); }
int rtlsdr_get_tuner_gains(rtlsdr_dev_t *dev, int *gains) {
    (void)dev;
    static const int g[] = {0, 90, 197, 297, 402, 496};
    if (gains) memcpy(gains, g, sizeof g);
    return 6;
}
int rtlsdr_set_tuner_gain_mode(rtlsdr_dev_t *d, int m) { (void)d; atomic_store(&g_gain_mode, m ? 1 : 0); return 0; }
int rtlsdr_set_tuner_gain(rtlsdr_dev_t *d, int g) { (void)d; atomic_store(&g_gain, g); return 0; }
int rtlsdr_set_tuner_if_gain(rtlsdr_dev_t *d, int s, int g) { (void)d; (void)s; (void)g; return 0; }
int rtlsdr_set_freq_correction(rtlsdr_dev_t *d, int p) { (void)d; (void)p; return 0; }
int rtlsdr_set_bias_tee(rtlsdr_dev_t *d, int on) { (void)d; atomic_store(&g_bias, on ? 1 : 0); return 0; }
/* As librtlsdr's: the tuner's IF filter follows the rate */
int rtlsdr_set_sample_rate(rtlsdr_dev_t *d, uint32_t r) { (void)d; (void)r; atomic_store(&g_bw_set, 1); return 0; }
int rtlsdr_set_center_freq(rtlsdr_dev_t *d, uint32_t f) {
    (void)d;
    atomic_store(&g_freq, f);
    atomic_fetch_add(&g_tunes, 1);
    return 0;
}
int rtlsdr_set_agc_mode(rtlsdr_dev_t *d, int on) { (void)d; (void)on; return 0; }
int rtlsdr_set_testmode(rtlsdr_dev_t *d, int on) { (void)d; (void)on; return 0; }
/* As librtlsdr 2.0.3's: off again re-initialises the tuner (tuner->init), every register back
 * to its default: automatic gain, the IF filter not the rate's */
int rtlsdr_set_direct_sampling(rtlsdr_dev_t *d, int on) {
    (void)d;
    if (!on && atomic_load(&g_direct)) {
        atomic_store(&g_gain_mode, 0);
        atomic_store(&g_gain, -1);
        atomic_store(&g_bw_set, 0);
        atomic_fetch_add(&g_inits, 1);
    }
    atomic_store(&g_direct, on);
    return 0;
}
int rtlsdr_get_direct_sampling(rtlsdr_dev_t *d) { (void)d; return atomic_load(&g_direct); }
int rtlsdr_set_offset_tuning(rtlsdr_dev_t *d, int on) { (void)d; (void)on; return 0; }
int rtlsdr_set_xtal_freq(rtlsdr_dev_t *d, uint32_t a, uint32_t b) { (void)d; (void)a; (void)b; return 0; }
int rtlsdr_reset_buffer(rtlsdr_dev_t *d) { (void)d; return 0; }
/* As librtlsdr's: it ends a read that runs; with none running it does nothing (-2) */
int rtlsdr_cancel_async(rtlsdr_dev_t *d) {
    (void)d;
    if (!atomic_load(&g_running)) return -2;
    atomic_store(&g_cancel, 1);
    return 0;
}

int rtlsdr_read_async(rtlsdr_dev_t *dev, rtlsdr_read_async_cb_t cb, void *ctx, uint32_t n, uint32_t len) {
    (void)n;
    unsigned char *buf = malloc(len);
    if (buf == NULL) return -1;
    for (uint32_t i = 0; i < len; i++) buf[i] = (unsigned char)(127 + (int)((i * 37u) % 41u) - 20);
    atomic_store(&g_cancel, 0);  /* a read of its own: an earlier read's cancel does not end it */
    atomic_store(&g_running, 1);
    while (!atomic_load(&g_cancel)) {
        if (!atomic_load(&g_pause)) cb(buf, len, ctx);
        usleep(g_every_us);
    }
    atomic_store(&g_running, 0);
    free(buf);
    (void)dev;
    return 0;
}

