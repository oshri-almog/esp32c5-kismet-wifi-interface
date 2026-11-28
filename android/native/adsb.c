/*
 * ADS-B (Mode S on 1090 MHz) from an RTL-SDR dongle, for the app's rtladsb sources.
 *
 * The demodulator is the one of Kismet's rtladsb capture helper (capture_sdr_rtladsb_v2.c, Kismet
 * commit cfe4270), which derives from librtlsdr's rtl_adsb, with its defaults: 2 MS/s, quality 10,
 * five bit errors allowed, and only frames whose CRC checks out. Each frame goes to the app as
 * "*<hex>;", which it hands to Kismet as Kismet's helper does: a JSON record {"adsb": "*<hex>;"}
 * of type "adsb", which Kismet's ADSB phy decodes.
 *
 * The dongle is opened from the file descriptor Android's USB host API gives (rtlsdr_open_fd, see
 * patches/rtl-sdr-open-fd.patch); the samples are demodulated on librtlsdr's callback thread, and
 * the frames queued until the app polls them. A debug build of the app can feed a recording
 * instead (nativeAdsbOpenPlayback, nativeAdsbFeed).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * rtl-sdr, turns your Realtek RTL2832 based DVB dongle into a SDR receiver
 * Copyright (C) 2012 by Steve Markgraf <steve@steve-m.de>
 * Copyright (C) 2012 by Hoernchen <la@tfc-server.de>
 * Copyright (C) 2012 by Kyle Keen <keenerd@gmail.com>
 * Copyright (C) 2012 by Youssef Touil <youssef@sdrsharp.com>
 * Copyright (C) 2012 by Ian Gilmour <ian@sdrsharp.com>
 * Kismet additions, Copyright (C) 2024 by Mike Kershaw <dragorn@kismetwireless.net>
 *
 * This program is free software; you can redistribute it and/or modify it under the terms of the
 * GNU General Public License as published by the Free Software Foundation; either version 2 of the
 * License, or (at your option) any later version.
 */
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef ADSB_TEST
#include <jni.h>
#include <android/log.h>
#include <rtl-sdr.h>
#define TAG "krnative"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, TAG, __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, TAG, __VA_ARGS__)
#else
/* test/adsb_test.c builds the demodulator alone, on a PC, against a recording */
typedef struct rtlsdr_dev rtlsdr_dev_t;
#endif

#define ADSB_RATE 2000000
#define ADSB_FREQ 1090000000
#define ASYNC_BUFFERS 12
#define BUF_LEN (16 * 16384)
#define AUTO_GAIN (-100)
#define PREAMBLE_LEN 16
#define LONG_FRAME 112
#define SHORT_FRAME 56
#define MESSAGEGO 253
#define OVERWRITE 254
#define BADSAMPLE 255
#define QUALITY 10
#define ALLOWED_ERRORS 5
#define QUEUE_LEN 2048
#define MSG_LEN 32  /* '*', 28 hex digits, ';', NUL */

static const uint32_t modes_checksum_table[] = {
    0x3935ea, 0x1c9af5, 0xf1b77e, 0x78dbbf, 0xc397db, 0x9e31e9,
    0xb0e2f0, 0x587178, 0x2c38bc, 0x161c5e, 0x0b0e2f, 0xfa7d13,
    0x82c48d, 0xbe9842, 0x5f4c21, 0xd05c14, 0x682e0a, 0x341705,
    0xe5f186, 0x72f8c3, 0xc68665, 0x9cb936, 0x4e5c9b, 0xd8d449,
    0x939020, 0x49c810, 0x24e408, 0x127204, 0x093902, 0x049c81,
    0xfdb444, 0x7eda22, 0x3f6d11, 0xe04c8c, 0x702646, 0x381323,
    0xe3f395, 0x8e03ce, 0x4701e7, 0xdc7af7, 0x91c77f, 0xb719bb,
    0xa476d9, 0xadc168, 0x56e0b4, 0x2b705a, 0x15b82d, 0xf52612,
    0x7a9309, 0xc2b380, 0x6159c0, 0x30ace0, 0x185670, 0x0c2b38,
    0x06159c, 0x030ace, 0x018567, 0xff38b7, 0x80665f, 0xbfc92b,
    0xa01e91, 0xaff54c, 0x57faa6, 0x2bfd53, 0xea04ad, 0x8af852,
    0x457c29, 0xdd4410, 0x6ea208, 0x375104, 0x1ba882, 0x0dd441,
    0xf91024, 0x7c8812, 0x3e4409, 0xe0d800, 0x706c00, 0x383600,
    0x1c1b00, 0x0e0d80, 0x0706c0, 0x038360, 0x01c1b0, 0x00e0d8,
    0x00706c, 0x003836, 0x001c1b, 0xfff409, 0x000000, 0x000000,
    0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000,
    0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000,
    0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000,
    0x000000, 0x000000, 0x000000, 0x000000
};

typedef struct {
    rtlsdr_dev_t *dev;
    pthread_t thread;
    int thread_started;
    atomic_int stopping;
    int tuner_type;
    uint16_t squares[256];
    uint8_t *work;          /* a copy of the samples, demodulated in place */
    uint8_t frame[14];
    pthread_mutex_t lock;   /* the queue */
    char queue[QUEUE_LEN][MSG_LEN];
    int q_head, q_count;
    char taken[QUEUE_LEN][MSG_LEN];  /* what a poll takes out of the queue, outside the lock */
    atomic_llong bytes;
    atomic_llong frames;
    atomic_llong dropped;   /* frames the app did not poll in time */
    atomic_int last_error;
    atomic_llong clipped;   /* sample bytes at 0 or 255: a gain set too high */
    atomic_llong sumsq;     /* the sum of (byte - 127)^2: the signal level */
} adsb_t;

static __thread char last_error[256];

static int abs8(int x) { return x >= 127 ? x - 127 : 127 - x; }

/* the magnitude of each I/Q pair, in place: len bytes become len/2 uint16 */
static int magnitude(adsb_t *a, uint8_t *buf, int len) {
    for (int i = 0; i < len; i += 2) {
        uint16_t *m = (uint16_t *)(&buf[i]);
        *m = (uint16_t)(a->squares[buf[i]] + a->squares[buf[i + 1]]);
    }
    return len / 2;
}

/* four consecutive real samples to 0 or 1, BADSAMPLE on error (rtl_adsb's quality 10) */
static uint16_t single_manchester(uint16_t a, uint16_t b, uint16_t c, uint16_t d) {
    int bit_p = a > b;
    int bit = c > d;
    if (bit && bit_p && c > b) return 1;
    if (bit && !bit_p && d < b) return 1;
    if (!bit && bit_p && d > b) return 0;
    if (!bit && !bit_p && c < b) return 0;
    return BADSAMPLE;
}

static uint32_t modes_checksum(const uint8_t *buf, size_t len) {
    uint32_t crc = 0;
    size_t offset = len != 14 ? 112 - 56 : 0;
    if (len < 7) return 0;
    for (unsigned int j = 0; j < len * 8; j++) {
        if (buf[j / 8] & (1 << (7 - j % 8))) crc ^= modes_checksum_table[j + offset];
    }
    return crc & 0x00FFFFFF;
}

static uint32_t msg_crc(const uint8_t *buf, size_t len) {
    if (len < 7) return 0;
    return ((uint32_t)buf[len - 3] << 16 | (uint32_t)buf[len - 2] << 8 | buf[len - 1]) & 0x00FFFFFF;
}

static int preamble(const uint16_t *buf, int i) {
    uint16_t low = 0, high = 65535;
    for (int i2 = 0; i2 < PREAMBLE_LEN; i2++) {
        switch (i2) {
        case 0: case 2: case 7: case 9:
            high = buf[i + i2];
            break;
        default:
            low = buf[i + i2];
            break;
        }
        if (high <= low) return 0;
    }
    return 1;
}

/* overwrites the magnitudes with the bits found (BADSAMPLE on errors) */
static void manchester(uint16_t *buf, int len) {
    uint16_t a = 0, b = 0, bit;
    int i = 0, i2, errors;
    int maximum_i = len - 1;
    while (i < maximum_i) {
        for (; i < len - PREAMBLE_LEN; i++) {
            if (!preamble(buf, i)) continue;
            a = buf[i];
            b = buf[i + 1];
            for (i2 = 0; i2 < PREAMBLE_LEN; i2++) buf[i + i2] = MESSAGEGO;
            i += PREAMBLE_LEN;
            break;
        }
        i2 = i;
        errors = 0;
        for (; i < maximum_i; i += 2, i2++) {
            bit = single_manchester(a, b, buf[i], buf[i + 1]);
            a = buf[i];
            b = buf[i + 1];
            if (bit == BADSAMPLE) {
                errors += 1;
                if (errors > ALLOWED_ERRORS) {
                    buf[i2] = BADSAMPLE;
                    break;
                } else {
                    bit = a > b;
                    a = 0;
                    b = 65535;
                }
            }
            buf[i] = buf[i + 1] = OVERWRITE;
            buf[i2] = bit;
        }
    }
}

static void enqueue(adsb_t *a, const char *msg) {
    pthread_mutex_lock(&a->lock);
    if (a->q_count == QUEUE_LEN) {
        a->q_head = (a->q_head + 1) % QUEUE_LEN;  /* the oldest goes */
        a->q_count--;
        atomic_fetch_add(&a->dropped, 1);
    }
    int at = (a->q_head + a->q_count) % QUEUE_LEN;
    strncpy(a->queue[at], msg, MSG_LEN - 1);
    a->queue[at][MSG_LEN - 1] = '\0';
    a->q_count++;
    pthread_mutex_unlock(&a->lock);
}

static void messages(adsb_t *a, const uint16_t *buf, int len) {
    char msg[MSG_LEN];
    for (int i = 0; i < len; i++) {
        if (buf[i] > 1) continue;
        int frame_len = LONG_FRAME, data_i = 0;
        memset(a->frame, 0, sizeof a->frame);
        for (; i < len && buf[i] <= 1 && data_i < frame_len; i++, data_i++) {
            if (buf[i]) a->frame[data_i / 8] |= (uint8_t)(1 << (7 - data_i % 8));
            if (data_i == 7) {
                if (a->frame[0] == 0) break;
                frame_len = (a->frame[0] & 0x80) ? LONG_FRAME : SHORT_FRAME;
            }
        }
        if (data_i < frame_len - 1) continue;
        if (msg_crc(a->frame, frame_len / 8) != modes_checksum(a->frame, frame_len / 8)) continue;
        msg[0] = '*';
        int n = (frame_len + 7) / 8;
        for (int r = 0; r < n; r++) snprintf(msg + 1 + r * 2, 3, "%02x", a->frame[r]);
        msg[1 + n * 2] = ';';
        msg[2 + n * 2] = '\0';
        atomic_fetch_add(&a->frames, 1);
        enqueue(a, msg);
    }
}

/* Demodulates one buffer of samples into the queue. */
static void demodulate(adsb_t *a, const unsigned char *buf, uint32_t len) {
    if (len > BUF_LEN) len = BUF_LEN;
    long long c = 0, s = 0;
    for (uint32_t i = 0; i < len; i++) {
        int v = (int)buf[i] - 127;
        c += (buf[i] == 0) | (buf[i] == 255);
        s += v * v;
    }
    atomic_fetch_add(&a->clipped, c);
    atomic_fetch_add(&a->sumsq, s);
    atomic_fetch_add(&a->bytes, (long long)len);
    memcpy(a->work, buf, len);
    int n = magnitude(a, a->work, (int)len);
    manchester((uint16_t *)a->work, n);
    messages(a, (uint16_t *)a->work, n);
}

static void init_squares(adsb_t *a) {
    for (int i = 0; i < 256; i++) {
        int j = abs8(i);
        a->squares[i] = (uint16_t)(j * j);
    }
}

#ifndef ADSB_TEST

static void on_samples(unsigned char *buf, uint32_t len, void *ctx) {
    adsb_t *a = ctx;
    if (atomic_load(&a->stopping)) {
        rtlsdr_cancel_async(a->dev);
        return;
    }
    demodulate(a, buf, len);
}

static void *reader(void *arg) {
    adsb_t *a = arg;
    rtlsdr_reset_buffer(a->dev);
    int r = rtlsdr_read_async(a->dev, on_samples, a, ASYNC_BUFFERS, BUF_LEN);
    if (r < 0 && !atomic_load(&a->stopping)) {
        atomic_store(&a->last_error, r);
        LOGW("ADS-B: rtlsdr_read_async ended with %d", r);
    }
    return NULL;
}

/* the supported gain nearest the one asked for, in tenths of a dB */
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

static void free_adsb(adsb_t *a) {
    if (a->dev) {
        rtlsdr_set_bias_tee(a->dev, 0);  /* librtlsdr's close leaves the bias-T as it was */
        rtlsdr_close(a->dev);
    }
    pthread_mutex_destroy(&a->lock);
    free(a->work);
    free(a);
}

/* gain in tenths of a dB, or AUTO_GAIN (-100); ppm 0 for none */
JNIEXPORT jlong JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeOpenAdsb(JNIEnv *env, jclass cls, jint fd, jint gain, jint ppm) {
    last_error[0] = '\0';
    adsb_t *a = calloc(1, sizeof *a);
    if (a == NULL) return 0;
    pthread_mutex_init(&a->lock, NULL);
    a->work = malloc(BUF_LEN);
    init_squares(a);
    int r = rtlsdr_open_fd(&a->dev, fd);
    if (r < 0 || a->work == NULL) {
        a->dev = r < 0 ? NULL : a->dev;
        snprintf(last_error, sizeof last_error, "librtlsdr could not open the dongle (rtlsdr_open_fd: %d)", r);
        free_adsb(a);
        return 0;
    }
    a->tuner_type = (int)rtlsdr_get_tuner_type(a->dev);
    if (gain == AUTO_GAIN) {
        rtlsdr_set_tuner_gain_mode(a->dev, 0);
    } else {
        rtlsdr_set_tuner_gain_mode(a->dev, 1);
        rtlsdr_set_tuner_gain(a->dev, nearest_gain(a->dev, gain));
    }
    if (ppm != 0) rtlsdr_set_freq_correction(a->dev, ppm);
    rtlsdr_set_agc_mode(a->dev, 1);
    /* Off, whatever an earlier session left on: the dongle keeps its bias-T until unplugged */
    rtlsdr_set_bias_tee(a->dev, 0);
    if (rtlsdr_set_center_freq(a->dev, ADSB_FREQ) < 0 || rtlsdr_set_sample_rate(a->dev, ADSB_RATE) < 0) {
        snprintf(last_error, sizeof last_error, "the dongle cannot tune to 1090 MHz at 2 MS/s");
        free_adsb(a);
        return 0;
    }
    if (pthread_create(&a->thread, NULL, reader, a) != 0) {
        snprintf(last_error, sizeof last_error, "cannot start the ADS-B thread");
        free_adsb(a);
        return 0;
    }
    a->thread_started = 1;
    LOGI("ADS-B on 1090 MHz, tuner type %d, gain %s", a->tuner_type, gain == AUTO_GAIN ? "auto" : "manual");
    return (jlong)(intptr_t)a;
}

/* No dongle: samples come from nativeAdsbFeed (a debug build's I/Q playback). */
JNIEXPORT jlong JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeAdsbOpenPlayback(JNIEnv *env, jclass cls) {
    last_error[0] = '\0';
    adsb_t *a = calloc(1, sizeof *a);
    if (a == NULL) return 0;
    pthread_mutex_init(&a->lock, NULL);
    a->work = malloc(BUF_LEN);
    if (a->work == NULL) {
        snprintf(last_error, sizeof last_error, "out of memory");
        free_adsb(a);
        return 0;
    }
    init_squares(a);
    return (jlong)(intptr_t)a;
}

/* Recorded samples, in buffers of at most BUF_LEN, as librtlsdr's would be */
JNIEXPORT void JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeAdsbFeed(JNIEnv *env, jclass cls, jlong h, jbyteArray buf, jint len) {
    adsb_t *a = (adsb_t *)(intptr_t)h;
    jbyte *p = (*env)->GetByteArrayElements(env, buf, NULL);
    if (p == NULL) return;
    for (jint off = 0; off < len; off += BUF_LEN) {
        jint n = len - off < BUF_LEN ? len - off : BUF_LEN;
        demodulate(a, (const unsigned char *)p + off, (uint32_t)n & ~1u);
    }
    (*env)->ReleaseByteArrayElements(env, buf, p, JNI_ABORT);
}

JNIEXPORT jstring JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeAdsbLastError(JNIEnv *env, jclass cls) {
    return (*env)->NewStringUTF(env, last_error);
}

JNIEXPORT jint JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeAdsbTunerType(JNIEnv *env, jclass cls, jlong h) {
    return ((adsb_t *)(intptr_t)h)->tuner_type;
}

/* The frames since the last poll, oldest first */
JNIEXPORT jobjectArray JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeAdsbPoll(JNIEnv *env, jclass cls, jlong h) {
    adsb_t *a = (adsb_t *)(intptr_t)h;
    char (*taken)[MSG_LEN] = a->taken;  /* one poller per dongle: its source's thread */
    pthread_mutex_lock(&a->lock);
    int n = a->q_count;
    for (int k = 0; k < n; k++) memcpy(taken[k], a->queue[(a->q_head + k) % QUEUE_LEN], MSG_LEN);
    a->q_head = (a->q_head + n) % QUEUE_LEN;
    a->q_count = 0;
    pthread_mutex_unlock(&a->lock);
    jclass string = (*env)->FindClass(env, "java/lang/String");
    jobjectArray out = (*env)->NewObjectArray(env, n, string, NULL);
    if (out == NULL) return NULL;
    for (int k = 0; k < n; k++) {
        jstring s = (*env)->NewStringUTF(env, taken[k]);
        (*env)->SetObjectArrayElement(env, out, k, s);
        (*env)->DeleteLocalRef(env, s);
    }
    return out;
}

/* [bytes of samples, frames decoded, frames dropped, last read_async error, bytes clipped, sum of squares] */
JNIEXPORT jlongArray JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeAdsbStats(JNIEnv *env, jclass cls, jlong h) {
    adsb_t *a = (adsb_t *)(intptr_t)h;
    jlong v[6] = {
        (jlong)atomic_load(&a->bytes), (jlong)atomic_load(&a->frames),
        (jlong)atomic_load(&a->dropped), (jlong)atomic_load(&a->last_error),
        (jlong)atomic_load(&a->clipped), (jlong)atomic_load(&a->sumsq),
    };
    jlongArray out = (*env)->NewLongArray(env, 6);
    if (out != NULL) (*env)->SetLongArrayRegion(env, out, 0, 6, v);
    return out;
}

JNIEXPORT void JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeAdsbClose(JNIEnv *env, jclass cls, jlong h) {
    adsb_t *a = (adsb_t *)(intptr_t)h;
    if (a == NULL) return;
    atomic_store(&a->stopping, 1);
    if (a->dev) rtlsdr_cancel_async(a->dev);
    if (a->thread_started) pthread_join(a->thread, NULL);
    free_adsb(a);
}

#endif /* ADSB_TEST */
