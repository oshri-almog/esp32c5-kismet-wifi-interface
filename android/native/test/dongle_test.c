/*
 * The app's native dongle code on a PC, over a simulated dongle (no USB, no radio): a stand-in
 * librtlsdr whose dongle delivers a buffer every few milliseconds, and remembers what was set on
 * it. Built once for each of the app's files, which it includes:
 *
 *   -DT_IQ    ../iqsrc.c (with -DIQSRC_TEST), the I/Q writer for decoders of their own: its
 *             bias-T at open and close; samples a slow decoder loses counted as dropped, and those
 *             thrown away on purpose (a retune, no decoder running) as discarded; a writer with no
 *             pipe that sleeps instead of polling; a detach and a new pipe that do not wait for a
 *             decoder that stopped reading; a read whose 200 ms a change of the wall clock does not
 *             stretch; and the playback of a recording through the same ring and pipe, at the
 *             sample rate, its losses counted as a dongle's; a recording shorter than a dongle
 *             buffer refused, and one cut short as it plays ending the playback, with an error;
 *             a frequency librtlsdr's uint32_t cannot hold refused, not tuned less 2^32 Hz; an
 *             error message cut at its buffer's end in whole UTF-8 characters
 *   -DT_UAT   ../uat.c, -DT_ADSB ../adsb.c, -DT_TCP ../krnative.c: the bias-T is off once the
 *             dongle is opened, whatever an earlier session left on, and off again at close. And
 *             the rtl_tcp server (T_TCP), which every app on a phone can reach on 127.0.0.1: one
 *             connection a port, the port closed once it is taken; a new port for each start of
 *             rtl_433, which lets go of a connection still there; a client's bias-T refused unless
 *             the dongle's options allow it
 *
 *   cc -Itest/stub -DT_IQ -DIQSRC_TEST -o dongle_test_iq test/dongle_test.c -lpthread
 *
 * test/stub/ holds the stand-ins for jni.h, android/log.h and rtl-sdr.h.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE

#if defined(T_IQ)
/* A wall clock that is set back (network time): CLOCK_REALTIME as iqsrc.c reads it is put ahead
 * of the real one, as if it had been read just before the clock went back by that much. */
#include <time.h>
static long long g_wall_ahead_ns;
static int test_clock_gettime(clockid_t c, struct timespec *ts) {
    int r = clock_gettime(c, ts);
    if (r == 0 && c == CLOCK_REALTIME && g_wall_ahead_ns > 0) {
        long long ns = ts->tv_nsec + g_wall_ahead_ns % 1000000000LL;
        ts->tv_sec += (time_t)(g_wall_ahead_ns / 1000000000LL + ns / 1000000000LL);
        ts->tv_nsec = (long)(ns % 1000000000LL);
    }
    return r;
}
#define clock_gettime test_clock_gettime
#include "../iqsrc.c"
#undef clock_gettime
#elif defined(T_UAT)
#include "../uat.c"
#elif defined(T_ADSB)
#include "../adsb.c"
#elif defined(T_TCP)
#include "../krnative.c"
#else
#error "build with -DT_IQ, -DT_UAT, -DT_ADSB or -DT_TCP"
#endif

#include <errno.h>
#include <poll.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>

#include "stub/rtlsdr_sim.c"

/* ---- a JNIEnv for the calls the code makes ------------------------------------------------ */

static jlong g_longs[16];
static unsigned char g_bytes[1 << 20];
static jstring new_string(JNIEnv *e, const char *s) { (void)e; return (jstring)s; }
static jsize array_length(JNIEnv *e, jarray a) { (void)e; (void)a; return (jsize)sizeof g_bytes; }
static void set_byte_region(JNIEnv *e, jbyteArray a, jsize at, jsize n, const jbyte *v) {
    (void)e; (void)a;
    memcpy(g_bytes + at, v, (size_t)n);
}
static jbyte *get_bytes(JNIEnv *e, jbyteArray a, jboolean *copy) { (void)e; (void)a; (void)copy; return (jbyte *)g_bytes; }
static void release_bytes(JNIEnv *e, jbyteArray a, jbyte *p, jint mode) { (void)e; (void)a; (void)p; (void)mode; }
static jlongArray new_long_array(JNIEnv *e, jsize n) { (void)e; (void)n; return (jlongArray)g_longs; }
static void set_long_region(JNIEnv *e, jlongArray a, jsize at, jsize n, const jlong *v) {
    (void)e;
    memcpy((jlong *)a + at, v, sizeof(jlong) * (size_t)n);
}
static jclass find_class(JNIEnv *e, const char *n) { (void)e; (void)n; return (jclass)1; }
static jobjectArray new_object_array(JNIEnv *e, jsize n, jclass c, jobject o) { (void)e; (void)n; (void)c; (void)o; return (jobjectArray)1; }
static void set_object_element(JNIEnv *e, jobjectArray a, jsize i, jobject o) { (void)e; (void)a; (void)i; (void)o; }
static void delete_ref(JNIEnv *e, jobject o) { (void)e; (void)o; }
/* a jstring here is the C string itself */
static const char *get_string_utf(JNIEnv *e, jstring s, jboolean *copy) { (void)e; (void)copy; return (const char *)s; }
static void release_string_utf(JNIEnv *e, jstring s, const char *c) { (void)e; (void)s; (void)c; }
static const struct JNINativeInterface_ g_iface = {
    new_string, array_length, set_byte_region, get_bytes, release_bytes, new_long_array, set_long_region,
    find_class, new_object_array, set_object_element, delete_ref, get_string_utf, release_string_utf,
};
static JNIEnv g_envp = &g_iface;
static JNIEnv *const env = &g_envp;

/* ---- the checks --------------------------------------------------------------------------- */

static int failed = 0;
static void check(int ok, const char *what) {
    printf("%s: %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failed++;
}
static void ms(int n) { usleep((useconds_t)n * 1000); }

#if defined(T_IQ)
#define IQ(f) Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeIq##f

static jlong *stats(jlong h) {
    IQ(Stats)(env, NULL, h);
    return g_longs;
}

static double now_s(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + t.tv_nsec / 1e9;
}

/* this process's CPU time, s */
static double cpu_s(void) {
    struct rusage r;
    getrusage(RUSAGE_SELF, &r);
    return (double)(r.ru_utime.tv_sec + r.ru_stime.tv_sec) + (r.ru_utime.tv_usec + r.ru_stime.tv_usec) / 1e6;
}

static void write_recording(const char *path, const unsigned char *rec, size_t n) {
    int f = open(path, O_WRONLY | O_TRUNC | O_CREAT, 0600);
    check(f >= 0 && (n == 0 || write(f, rec, n) == (ssize_t)n), "I/Q: a test recording written");
    close(f);
}

/* A call the app makes from a thread of its own, and whether it returned in time */
static jlong g_h;
static atomic_int g_done;
static int g_newfd = -1;
static void *detach_thread(void *a) {
    (void)a;
    IQ(Detach)(env, NULL, g_h);
    atomic_store(&g_done, 1);
    return NULL;
}
static void *pipe_thread(void *a) {
    (void)a;
    g_newfd = IQ(Pipe)(env, NULL, g_h);
    atomic_store(&g_done, 1);
    return NULL;
}
static int returns_within(void *(*f)(void *), int wait_ms, pthread_t *t) {
    atomic_store(&g_done, 0);
    pthread_create(t, NULL, f, NULL);
    for (int i = 0; i < wait_ms / 10 && !atomic_load(&g_done); i++) ms(10);
    return atomic_load(&g_done);
}

/* The playback: a recording in place of the dongle, through the same ring and pipe */
static void playback(void) {
    const long rate = 2400000;  /* radiosondes: 4.8 MB/s */
    char path[] = "/tmp/kr-iq-test-XXXXXX";
    int f = mkstemp(path);
    static unsigned char rec[1200000];  /* 0.25 s, looped */
    for (size_t i = 0; i < sizeof rec; i++) rec[i] = (unsigned char)(127 + (int)((i * 29u) % 51u) - 25);
    check(f >= 0 && write(f, rec, sizeof rec) == (ssize_t)sizeof rec, "I/Q: a test recording written");
    close(f);
    jlong p = IQ(OpenFile)(env, NULL, (jstring)path, (jint)rate);
    check(p != 0, "I/Q: a recording opens in place of a dongle");
    if (p == 0) return;
    int r = IQ(Pipe)(env, NULL, p);
    /* a decoder that keeps up: it gets the samples at the sample rate, and loses none */
    static char buf[256 * 1024];
    long long got = 0;
    double t0 = now_s();
    while (now_s() - t0 < 1.0) {
        ssize_t n = read(r, buf, sizeof buf);
        if (n <= 0) break;
        got += n;
    }
    double t = now_s() - t0;
    printf("  the playback gave %.2f MB in %.2f s (%.2f MB/s; the rate is %.2f)\n", got / 1e6, t, got / 1e6 / t, 2.0 * rate / 1e6);
    check(got > 0.85 * 2.0 * rate * t && got < 1.15 * 2.0 * rate * t + 2 * ASYNC_BUFFER_LEN,
          "I/Q: the playback delivers at the sample rate, as a dongle does");
    jlong *st = stats(p);
    check(st[2] == 0 && st[0] > (jlong)(3 * sizeof rec), "I/Q: the recording loops, and a decoder that keeps up loses nothing");
    /* one that falls behind: past the pipe and the ring (5 MiB, about 1.1 s), the rest is dropped */
    ms(2000);
    st = stats(p);
    check(st[2] > 0, "I/Q: a decoder that falls behind the playback loses samples, counted as dropped, as with a dongle");
    check(!IQ(Tune)(env, NULL, p, 402150000), "I/Q: a recording cannot be retuned");
    /* a new pipe (a decoder started again) gets the playback again */
    close(r);
    r = IQ(Pipe)(env, NULL, p);
    ms(200);
    fcntl(r, F_SETFL, O_NONBLOCK);
    check(read(r, buf, sizeof buf) > 0, "I/Q: a decoder started again gets the playback");
    close(r);
    IQ(Close)(env, NULL, p);
    /* a recording cut short as it plays (replaced by a few bytes): the playback ends, with an
     * error, rather than opening and reading those few bytes again and again on a core of its own */
    write_recording(path, rec, sizeof rec);
    p = IQ(OpenFile)(env, NULL, (jstring)path, (jint)rate);
    r = IQ(Pipe)(env, NULL, p);
    fcntl(r, F_SETFL, O_NONBLOCK);
    ms(300);
    write_recording(path, rec, 3);
    ms(400);  /* the pass under way ends: at most 0.25 s */
    double c0 = cpu_s();
    ms(1000);
    double cpu = cpu_s() - c0;
    st = stats(p);
    printf("  cut short: %.2f s of CPU in 1 s, last error %lld\n", cpu, (long long)st[3]);
    check(st[3] != 0 && cpu < 0.3, "I/Q: a recording cut short as it plays ends the playback, with an error, not on a core of its own");
    close(r);
    IQ(Close)(env, NULL, p);
    /* one shorter than a dongle buffer, down to no whole I/Q pair: refused, and says why */
    size_t shorts[] = {0, 1, 3, MIN_RECORDING - 2};
    for (size_t i = 0; i < sizeof shorts / sizeof shorts[0]; i++) {
        write_recording(path, rec, shorts[i]);
        p = IQ(OpenFile)(env, NULL, (jstring)path, (jint)rate);
        const char *e = (const char *)IQ(LastError)(env, NULL);
        char what[160];
        snprintf(what, sizeof what, "I/Q: a recording of %zu bytes, shorter than a dongle buffer, is refused, and says why", shorts[i]);
        check(p == 0 && strstr(e, "too few samples") != NULL, what);
        if (p != 0) IQ(Close)(env, NULL, p);
    }
    write_recording(path, rec, MIN_RECORDING);
    p = IQ(OpenFile)(env, NULL, (jstring)path, (jint)rate);
    check(p != 0, "I/Q: a recording of one dongle buffer plays");
    if (p != 0) IQ(Close)(env, NULL, p);
    unlink(path);
    check(IQ(OpenFile)(env, NULL, (jstring)path, (jint)rate) == 0, "I/Q: a recording that is not there is refused");
}

/* Whole UTF-8 sequences only, as NewStringUTF (CheckJNI) takes them */
static int utf8_valid(const char *t) {
    const unsigned char *u = (const unsigned char *)t;
    while (*u) {
        int n = *u < 0x80 ? 0 : (*u & 0xE0) == 0xC0 ? 1 : (*u & 0xF0) == 0xE0 ? 2 : (*u & 0xF8) == 0xF0 ? 3 : -1;
        if (n < 0) return 0;
        u++;
        for (int i = 0; i < n; i++, u++)
            if ((*u & 0xC0) != 0x80) return 0;
    }
    return 1;
}

static void limits(void) {
    /* librtlsdr takes the frequency as a uint32_t: 4404.85 MHz (a typo for 404.85) would be
     * 109.88 MHz to it. Refused instead, at open and at a retune. */
    atomic_store(&g_freq, 0);
    jlong h = IQ(Open)(env, NULL, 3, 4404850000LL, 2400000, -100, 0, 0);
    const char *e = (const char *)IQ(LastError)(env, NULL);
    printf("  open on 4404.850 MHz: %s; librtlsdr told %u Hz\n", h ? "opened" : e, (unsigned)atomic_load(&g_freq));
    check(h == 0 && atomic_load(&g_freq) == 0 && strstr(e, "cannot tune to 4404.850 MHz") != NULL,
          "I/Q: a frequency above 4294.967295 MHz is refused at open, not tuned less 2^32 Hz");
    if (h) IQ(Close)(env, NULL, h);
    check(IQ(Open)(env, NULL, 3, 0, 2400000, -100, 0, 0) == 0, "I/Q: and 0 Hz");
    h = IQ(Open)(env, NULL, 3, 404850000, 2400000, -100, 0, 0);
    check(h != 0 && atomic_load(&g_freq) == 404850000u, "I/Q: 404.850 MHz opens");
    int tunes = atomic_load(&g_tunes);
    jboolean ok = IQ(Tune)(env, NULL, h, 4699000000LL);
    printf("  retune to 4699.000 MHz: %s; librtlsdr told %u Hz\n", ok ? "taken" : "refused", (unsigned)atomic_load(&g_freq));
    check(!ok && atomic_load(&g_freq) == 404850000u && atomic_load(&g_tunes) == tunes,
          "I/Q: a retune above 4294.967295 MHz is refused, the dongle left where it is");
    check(IQ(Tune)(env, NULL, h, 402940000) && atomic_load(&g_freq) == 402940000u, "I/Q: a retune to 402.940 MHz is taken");
    IQ(Close)(env, NULL, h);

    /* An error naming a recording, cut at 255 bytes inside a letter: whole characters only. The
     * path's letters are two bytes each, so one of the two prefixes puts the cut inside one. */
    const char *prefix[] = {"/tmp/kr-iq-sonde-", "/tmp/kr-iq-sonde1-"};
    for (int k = 0; k < 2; k++) {
        char path[512];
        size_t n = (size_t)snprintf(path, sizeof path, "%s", prefix[k]);
        for (int i = 0; i < 120; i++) n += (size_t)snprintf(path + n, sizeof path - n, "\xd7\x90");  /* Hebrew alef */
        snprintf(path + n, sizeof path - n, ".cu8");
        jlong f = IQ(OpenFile)(env, NULL, (jstring)path, 2400000);
        e = (const char *)IQ(LastError)(env, NULL);
        char what[160];
        snprintf(what, sizeof what, "I/Q: an error naming a recording of non-ASCII letters, cut at its end (%zu bytes), is whole UTF-8 (%s)", strlen(e), prefix[k]);
        check(f == 0 && strlen(e) >= 250 && utf8_valid(e), what);
    }
}

static void run(void) {
    /* the bias-T: set as asked at open, off at close, and off at open when not asked for */
    atomic_store(&g_bias, 1);  /* an earlier session left it on */
    jlong h = IQ(Open)(env, NULL, 3, 404500000, 2400000, -100, 0, 0);
    check(h != 0 && atomic_load(&g_bias) == 0, "I/Q: open without -T turns off a bias-T left on");
    IQ(Close)(env, NULL, h);
    h = IQ(Open)(env, NULL, 3, 404500000, 2400000, -100, 0, 1);
    check(h != 0 && atomic_load(&g_bias) == 1, "I/Q: open with -T turns the bias-T on");
    IQ(Close)(env, NULL, h);
    check(atomic_load(&g_bias) == 0, "I/Q: close turns the bias-T off (librtlsdr's close leaves it on)");

    /* HF: an R820T (Blog V3) samples it directly on the Q branch, and only below 24 MHz; an R828D
     * (Blog V4) and a Blog V4 Lite (an R820T) upconvert it in librtlsdr itself, so they are left
     * alone */
    h = IQ(Open)(env, NULL, 3, 8901000, 250000, 400, 0, 0);
    check(h != 0 && atomic_load(&g_direct) == 2, "I/Q: HF on an R820T opens with direct sampling on the Q branch");
    IQ(Tune)(env, NULL, h, 136850000);
    check(atomic_load(&g_direct) == 0, "I/Q: a retune above 24 MHz turns direct sampling off");
    /* which re-initialises the tuner in librtlsdr: the manual gain and the IF filter set again */
    check(atomic_load(&g_inits) == 1 && atomic_load(&g_gain_mode) == 1 && atomic_load(&g_gain) == 402,
          "I/Q: after direct sampling, the tuner has its manual gain again");
    check(atomic_load(&g_bw_set) == 1, "I/Q: after direct sampling, the tuner's IF filter is the sample rate's again");
    IQ(Tune)(env, NULL, h, 8901000);
    check(atomic_load(&g_direct) == 2, "I/Q: a retune back to HF turns it on again");
    IQ(Close)(env, NULL, h);
    h = IQ(Open)(env, NULL, 3, 8901000, 250000, -100, 0, 0);
    IQ(Tune)(env, NULL, h, 136850000);
    check(atomic_load(&g_inits) == 1 && atomic_load(&g_gain_mode) == 0 && atomic_load(&g_bw_set) == 1,
          "I/Q: after direct sampling, automatic gain stays automatic, and the IF filter is set again");
    IQ(Close)(env, NULL, h);
    g_manufact = "RTLSDRBlog";
    g_product = "Blog V4L";
    h = IQ(Open)(env, NULL, 3, 8901000, 250000, -100, 0, 0);
    check(h != 0 && atomic_load(&g_direct) == 0,
          "I/Q: HF on a Blog V4 Lite (an R820T by its tuner type): no direct sampling, librtlsdr upconverts");
    IQ(Close)(env, NULL, h);
    g_product = "Blog V3";
    h = IQ(Open)(env, NULL, 3, 8901000, 250000, -100, 0, 0);
    check(h != 0 && atomic_load(&g_direct) == 2, "I/Q: HF on a Blog V3 (R820T): direct sampling");
    IQ(Close)(env, NULL, h);
    g_manufact = "Realtek";
    g_product = "RTL2838UHIDIR";
    h = IQ(Open)(env, NULL, 3, 404500000, 2400000, -100, 0, 0);
    check(h != 0 && atomic_load(&g_direct) == 0, "I/Q: above 24 MHz an R820T uses its tuner");
    IQ(Close)(env, NULL, h);
    atomic_store(&g_tuner, 6);
    h = IQ(Open)(env, NULL, 3, 8901000, 250000, -100, 0, 0);
    check(h != 0 && atomic_load(&g_direct) == 0, "I/Q: HF on an R828D (Blog V4): no direct sampling, librtlsdr upconverts");
    IQ(Close)(env, NULL, h);
    atomic_store(&g_tuner, 5);

    /* no decoder yet: its samples are discarded, not dropped */
    h = IQ(Open)(env, NULL, 3, 404500000, 2400000, -100, 0, 0);
    ms(200);
    jlong *st = stats(h);
    check(st[0] > 0 && st[2] == 0 && st[7] > 0, "I/Q: with no decoder, samples count as discarded, not dropped");

    /* a decoder that does not read: the pipe, then the ring fill, and the rest is dropped */
    int rfd = IQ(Pipe)(env, NULL, h);
    ms(400);
    st = stats(h);
    check(rfd >= 0 && st[1] > 0 && st[2] > 0, "I/Q: a decoder that falls behind loses samples, counted as dropped");

    /* a retune empties the ring: discarded, not dropped */
    atomic_store(&g_pause, 1);
    ms(50);
    st = stats(h);
    jlong d0 = st[2], x0 = st[7];
    IQ(Tune)(env, NULL, h, 402150000);
    st = stats(h);
    check(st[2] == d0 && st[7] > x0 && st[6] == 1, "I/Q: a retune discards what the ring held; nothing more is dropped");
    atomic_store(&g_pause, 0);

    /* the decoder exits (its end of the pipe closes): from then on samples are discarded */
    close(rfd);
    ms(300);
    d0 = stats(h)[2];
    ms(300);
    check(stats(h)[2] == d0, "I/Q: once the decoder is gone, nothing counts as dropped");

    /* no pipe (the app takes the samples itself): the writer sleeps until there is one */
    IQ(Detach)(env, NULL, h);
    iqsrc_t *s = (iqsrc_t *)(intptr_t)h;
    ms(50);
    int w0 = atomic_load(&s->writer_waits);
    ms(1000);
    int w1 = atomic_load(&s->writer_waits);
    printf("  the writer woke %d times in 1 s with no pipe\n", w1 - w0);
    check(w1 - w0 <= 1, "I/Q: with no pipe, the writer sleeps instead of polling");
    jint n = IQ(Read)(env, NULL, h, (jbyteArray)g_bytes);
    n = IQ(Read)(env, NULL, h, (jbyteArray)g_bytes);
    check(n > 0, "I/Q: the app takes the samples itself");
    /* a new pipe wakes the writer, which writes into it */
    rfd = IQ(Pipe)(env, NULL, h);
    ms(200);
    char tmp[4096];
    fcntl(rfd, F_SETFL, O_NONBLOCK);
    check(read(rfd, tmp, sizeof tmp) > 0, "I/Q: a new pipe wakes the writer");
    close(rfd);

    /* A decoder that is alive but no longer reads (hung, stopped, or kr-sonde waiting on a child):
     * its pipe and the ring fill, and the writer waits on the pipe. A detach (DongleFeed.stop) and
     * a new pipe (the next decoder's start) must not wait for it: the writer used to hold wlock
     * while it waited, so both waited until that decoder went, for good if it never did. */
    g_h = h;
    int stuck = IQ(Pipe)(env, NULL, h);
    ms(500);
    pthread_t t;
    check(returns_within(detach_thread, 1000, &t), "I/Q: a detach does not wait for a decoder that stopped reading");
    close(stuck);  /* the decoder's end goes away: a detach that waited returns now */
    pthread_join(t, NULL);
    stuck = IQ(Pipe)(env, NULL, h);
    ms(500);
    check(returns_within(pipe_thread, 1000, &t), "I/Q: a new pipe does not wait for the last decoder, which stopped reading");
    close(stuck);
    pthread_join(t, NULL);
    ms(200);
    fcntl(g_newfd, F_SETFL, O_NONBLOCK);
    check(g_newfd >= 0 && read(g_newfd, tmp, sizeof tmp) > 0, "I/Q: and the next decoder gets the samples");
    close(g_newfd);

    /* The wall clock set back by 3 s (network time) while no samples come: the app's read still
     * returns after its 200 ms, not 3.2 s, while IqReader holds its read lock (and close waits) */
    IQ(Detach)(env, NULL, h);
    atomic_store(&g_pause, 1);
    ms(50);
    IQ(Read)(env, NULL, h, (jbyteArray)g_bytes);
    IQ(Read)(env, NULL, h, (jbyteArray)g_bytes);
    g_wall_ahead_ns = 3000000000LL;
    double t0 = now_s();
    n = IQ(Read)(env, NULL, h, (jbyteArray)g_bytes);
    double took = now_s() - t0;
    g_wall_ahead_ns = 0;
    atomic_store(&g_pause, 0);
    printf("  a read with no samples took %.2f s, the wall clock set back by 3 s\n", took);
    check(n == 0 && took < 1.0, "I/Q: a change of the wall clock does not stretch a read's 200 ms");
    IQ(Close)(env, NULL, h);

    playback();
    limits();
}
#endif

#if defined(T_UAT) || defined(T_ADSB) || defined(T_TCP)
static void run(void) {
    atomic_store(&g_bias, 1);  /* an earlier session (radiosondes with -T) left it on */
#if defined(T_UAT)
    const char *what = "UAT";
    jlong h = Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeOpenUat(env, NULL, 3, -100, 0);
#elif defined(T_ADSB)
    const char *what = "ADS-B";
    jlong h = Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeOpenAdsb(env, NULL, 3, -100, 0);
#else
    const char *what = "rtl_tcp";
    jlong h = Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeOpen(env, NULL, 3, 0);
#endif
    char msg[128];
    snprintf(msg, sizeof msg, "%s: open turns off a bias-T an earlier session left on", what);
    check(h != 0 && atomic_load(&g_bias) == 0, msg);
    ms(100);
    atomic_store(&g_bias, 1);  /* as a client's 0x0e command would turn it on */
#if defined(T_UAT)
    Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeUatClose(env, NULL, h);
#elif defined(T_ADSB)
    Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeAdsbClose(env, NULL, h);
#else
    Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeClose(env, NULL, h);
#endif
    snprintf(msg, sizeof msg, "%s: close turns the bias-T off", what);
    check(atomic_load(&g_bias) == 0, msg);
}
#endif

#if defined(T_TCP)
#define TCP(f) Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_native##f

/* A client on 127.0.0.1:port, as rtl_433 is one, or another app; -1 if refused (errno) */
static int dial(int port) {
    int c = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port = htons((uint16_t)port);
    if (connect(c, (struct sockaddr *)&a, sizeof a) < 0) {
        int e = errno;
        close(c);
        errno = e;
        return -1;
    }
    return c;
}

/* Bytes the client gets, each within ms of the last (up to cap bytes, 0 for no cap, and for 5 s
 * at most: a server that never hangs up does not hold the test); negative (-1 for none) when the
 * server hung up after them */
static long receive_cap(int c, int ms, long cap) {
    long total = 0;
    static char buf[65536];
    struct pollfd p = {c, POLLIN, 0};
    struct timespec t0, t;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    while ((cap == 0 || total < cap) && poll(&p, 1, ms) > 0) {
        clock_gettime(CLOCK_MONOTONIC, &t);
        if (t.tv_sec - t0.tv_sec > 5) break;
        ssize_t n = recv(c, buf, sizeof buf, MSG_DONTWAIT);
        if (n == 0) return total > 0 ? -total : -1;
        if (n < 0) break;
        total += n;
    }
    return total;
}

static long receive(int c, int ms) { return receive_cap(c, ms, 1L << 20); }

static void command(int c, uint8_t cmd, uint32_t param) {
    uint8_t b[5] = {cmd, (uint8_t)(param >> 24), (uint8_t)(param >> 16), (uint8_t)(param >> 8), (uint8_t)param};
    send(c, b, sizeof b, MSG_NOSIGNAL);
}

static jlong *tcp_stats(jlong h) {
    TCP(Stats)(env, NULL, h);
    return g_longs;
}

static void tcp(void) {
    atomic_store(&g_bias, 0);
    jlong h = TCP(Open)(env, NULL, 3, 0);
    int p1 = TCP(Listen)(env, NULL, h);
    check(h != 0 && p1 > 0, "rtl_tcp: a port for rtl_433's start");
    int a = dial(p1);
    long got = receive(a, 300);
    printf("  the first client: %ld bytes in 0.3 s\n", got);
    check(a >= 0 && got > 12, "rtl_tcp: the first client gets the header and the samples");
    /* the port took its one connection and is closed: no second client, nor one in the backlog */
    int b = dial(p1);
    int refused = b < 0 && errno == ECONNREFUSED;
    printf("  a second client on that port: %s\n", b < 0 ? strerror(errno) : "connected");
    if (b >= 0) close(b);
    check(refused, "rtl_tcp: once a client is taken, its port refuses any other");
    /* the bias-T: not asked for in the dongle's options, so not for a client either */
    command(a, 0x0e, 1);
    ms(150);
    printf("  bias-T after a client's 0x0e 1: %s, refused %lld\n", atomic_load(&g_bias) == 1 ? "ON" : "off", (long long)tcp_stats(h)[7]);
    check(atomic_load(&g_bias) == 0 && tcp_stats(h)[7] == 1, "rtl_tcp: a client cannot turn on a bias-T the options do not ask for");
    /* rtl_433 started again: a new port, and the connection still there (not rtl_433's) let go */
    int p2 = TCP(Listen)(env, NULL, h);
    long tail = receive_cap(a, 1000, 0);  /* what the socket still holds, then the hang-up */
    printf("  the next start's port %d; the old client %s; let go %lld\n", p2, tail < 0 ? "was hung up on" : "is still served",
           (long long)tcp_stats(h)[6]);
    check(p2 > 0 && tail < 0 && tcp_stats(h)[6] == 1, "rtl_tcp: a new start lets go of a connection still there");
    close(a);
    int r = dial(p2);
    got = receive(r, 500);
    check(r >= 0 && got > 12, "rtl_tcp: the next start's client gets the samples");
    if (r >= 0) close(r);
    /* a port no client came to is closed by the next start */
    ms(100);
    int p3 = TCP(Listen)(env, NULL, h);
    int p4 = TCP(Listen)(env, NULL, h);
    ms(100);
    int old = p3 != p4 ? dial(p3) : -1;
    int old_refused = old < 0;
    if (old >= 0) close(old);
    int now = dial(p4);
    got = receive(now, 500);
    check(old_refused && now >= 0 && got > 12, "rtl_tcp: the port of a start no client came to is closed by the next");
    if (now >= 0) close(now);
    TCP(Close)(env, NULL, h);
    check(atomic_load(&g_bias) == 0, "rtl_tcp: off at close");

    /* with -t biastee=1 in rtl_433's options the app allows it */
    jlong h2 = TCP(Open)(env, NULL, 3, 1);
    int q = TCP(Listen)(env, NULL, h2);
    int c = dial(q);
    receive(c, 100);
    command(c, 0x0e, 1);
    ms(150);
    check(atomic_load(&g_bias) == 1, "rtl_tcp: the bias-T on for rtl_433 when the options ask for it");
    close(c);
    TCP(Close)(env, NULL, h2);
    check(atomic_load(&g_bias) == 0, "rtl_tcp: and off again at close");
}
#endif

int main(void) {
    setvbuf(stdout, NULL, _IOLBF, 0);  /* each line as it comes, a test that hangs too */
    run();
#if defined(T_TCP)
    tcp();
#endif
    return failed ? 1 : 0;
}
