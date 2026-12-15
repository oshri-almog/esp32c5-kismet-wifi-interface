/*
 * A dongle as a source of raw 8-bit I/Q for a decoder that runs as a program of its own (the
 * app's decoder-process framework, source/DecoderProcess.kt): the radiosonde front end today.
 *
 * librtlsdr reads the dongle on a thread of its own; each buffer goes into a ring, and a writer
 * thread writes the ring into a pipe whose read end is the decoder's stdin. The app makes the pipe
 * (nativeIqPipe), starts the decoder with ProcessBuilder, its stdin redirected from
 * /proc/self/fd/<read end> (Redirect.from opens the path in the app, so the child gets the pipe),
 * and closes its own read end. posix_spawn would hand the descriptor over directly, but it needs
 * API 28 and the app runs from API 26; ProcessBuilder's redirects are there from 26.
 *
 * Should that redirect fail on some phone, the app takes the samples itself (nativeIqRead) and
 * writes them to the process's stdin: the same ring, drained by the app instead of the writer.
 *
 * A full ring drops whole buffers, never part of one, so I and Q stay paired; a decoder that
 * stops reading costs samples, not the dongle. Those count as dropped: the decoder falls behind.
 * The writer holds no lock while it waits for a full pipe, so nativeIqPipe and nativeIqDetach
 * never wait for a decoder that stopped reading (a new pipe, or none, ends that wait: what the
 * writer still held counts as discarded). nativeIqTune retunes the dongle and empties the ring, so
 * what follows is from the new frequency but for the transfers already under way; what it
 * empties, and what comes while no decoder runs, counts as discarded, not dropped.
 *
 * A debug build can play a recording instead of a dongle (nativeIqOpenFile): a thread of its own
 * reads the file at the sample rate, in the dongle's buffer size, into the same ring, so the
 * decoder gets it through the same pipe, the same redirect and the same drop counts as a dongle's.
 * A recording cannot be retuned. It must hold at least one such buffer (MIN_RECORDING, 128 KiB:
 * 27 ms at 2.4 MS/s): one of a few bytes would be opened and read again for every few bytes,
 * on a core of its own and far below the sample rate. One that shrinks below it while it plays
 * ends the playback, with last_error set.
 *
 * The bias-T is set as the app asks at open, and turned off at close: librtlsdr's close leaves
 * it on, and a dongle keeps it until unplugged, powering the antenna port in every later session.
 *
 * Every wait is on CLOCK_MONOTONIC, which a change of the phone's clock does not move.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE  /* pipe2, F_SETPIPE_SZ */
#include <jni.h>

#include <android/log.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <rtl-sdr.h>

#define TAG "krnative"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, TAG, __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, TAG, __VA_ARGS__)

#define AUTO_GAIN (-100)
/* 16 transfers of 128 KiB: 2 MiB of usbfs memory, about 0.44 s at 2.4 MS/s */
#define ASYNC_BUFFERS 16
#define ASYNC_BUFFER_LEN (128 * 1024)
/* the shortest recording the playback takes: one buffer (the app's FilePump.MIN_RECORDING too) */
#define MIN_RECORDING ASYNC_BUFFER_LEN
/* about 0.9 s at 2.4 MS/s */
#define RING_LEN (4 * 1024 * 1024)
#define CHUNK (256 * 1024)
#define PIPE_SIZE (1024 * 1024)

enum { NONE = 0, PIPE, APP };

typedef struct {
    rtlsdr_dev_t *dev;
    int tuner_type;
    int blog_v4;            /* an RTL-SDR Blog V4 or V4 Lite: librtlsdr converts HF up itself */
    int gain;               /* as nativeIqOpen was given it: tenths of a dB, or AUTO_GAIN */
    pthread_t reader, writer;
    int reader_started, writer_started;
    atomic_int stopping;

    pthread_mutex_t lock;   /* the ring and gen */
    pthread_cond_t cond;    /* samples came (on CLOCK_MONOTONIC) */
    uint8_t *ring;
    size_t head, count;
    unsigned gen;           /* bumped each time the ring is emptied: what was taken before is stale */
    int wfd;                /* the pipe's write end, -1 when the app drains the ring itself */
    unsigned pgen;          /* bumped each time wfd changes: a writer that waited on the old one stops */
    pthread_mutex_t wlock;  /* held by the writer while it writes to wfd (not while it waits), and to change wfd */
    pthread_cond_t wcond;   /* wfd changed, or stopping: wakes a writer with nothing to write to */
    uint8_t *chunk;         /* the writer's copy of what it writes */
    int bias;               /* the bias-T is on */

    /* playback (a debug build): a recording instead of a dongle (dev is NULL then) */
    char *path;
    long rate;

    /* dropped: lost because the decoder fell behind (a full ring, a pipe that would not take
     * them); discarded: thrown away on purpose (a retune, a new pipe, no decoder running) */
    atomic_llong bytes_in, bytes_out, dropped, discarded, clipped, sumsq;
    atomic_int last_error;
    atomic_int tunes;
    atomic_int broken;      /* the decoder went away (EPIPE): samples are discarded until a new pipe */
    atomic_int consumer;    /* who takes the ring: NONE (samples are discarded), PIPE or APP */
#ifdef IQSRC_TEST
    atomic_int writer_waits;  /* test only: how often the writer slept with nothing to write to */
#endif
} iqsrc_t;

static __thread char last_error[256];

/*
 * vsnprintf cuts a message at the buffer's end wherever that falls, inside a character of UTF-8
 * too, and a recording's path can hold any (nativeIqOpenFile names it); NewStringUTF takes only
 * whole ones (CheckJNI, on in a debug build, aborts the app on a cut one). This drops a cut
 * sequence at the end.
 */
static void utf8_whole(char *s) {
    size_t n = strlen(s), k = 0;
    while (k < n && k < 3 && ((unsigned char)s[n - 1 - k] & 0xC0) == 0x80) k++;  /* continuation bytes */
    if (k == n) return;
    unsigned char lead = (unsigned char)s[n - 1 - k];
    size_t len = lead < 0x80 ? 1 : lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 0;
    if (len == 1 && k > 0) s[n - k] = '\0';                  /* stray continuation bytes */
    else if (len != 1 && len != k + 1) s[n - 1 - k] = '\0';  /* a sequence cut short (or no lead byte) */
}

static void set_error(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(last_error, sizeof last_error, fmt, ap);
    va_end(ap);
    utf8_whole(last_error);
    LOGW("%s", last_error);
}

/* A frequency librtlsdr can be told: its API takes a uint32_t, so one above 4294.967295 MHz would
 * be tuned less 2^32 Hz without a word (4404.85 MHz to 109.88 MHz) */
static int tunable(jlong freq) {
    return freq > 0 && freq <= (jlong)UINT32_MAX;
}

/*
 * An RTL-SDR Blog V4 or V4 Lite, by the USB strings librtlsdr itself goes by (rtlsdr_open_impl
 * reads them; its rtlsdr_check_dongle_model compares "RTLSDRBlog" and "Blog V4" or "Blog V4L"):
 * librtlsdr 2.0.3 converts HF up by 28.8 MHz through the tuner on both. The V4 has an R828D, but
 * the V4 Lite reports an R820T.
 */
static int is_blog_v4(rtlsdr_dev_t *dev) {
    char manufact[256], product[256];  /* librtlsdr clears and fills 256 bytes of each */
    if (rtlsdr_get_usb_strings(dev, manufact, product, NULL) != 0) return 0;
    manufact[255] = product[255] = '\0';
    return strcmp(manufact, "RTLSDRBlog") == 0 && strncmp(product, "Blog V4", 7) == 0;
}

/*
 * HF (below 24 MHz) on an R820T tuner: the tuner cannot tune it (its PLL does not lock, and
 * librtlsdr still says the frequency was set), but an RTL-SDR Blog V3 samples HF directly on the
 * RTL2832U's Q branch, librtlsdr's direct sampling 2, from the same antenna input. A Blog V4
 * (R828D) and a Blog V4 Lite (an R820T, by its USB strings) are left alone: librtlsdr 2.0.3
 * converts HF up on them by itself, and direct sampling would put the tuner, and with it that
 * path, in standby. Set before each tune; the mode it chose.
 *
 * Direct sampling off again re-initialises the tuner in librtlsdr (tuner->init: every register
 * back to its default, the gain to automatic, the IF filter to DVB-T's), while librtlsdr's own
 * copy of the settings stays: what nativeIqOpen set on the tuner is set again here.
 */
#define HF_DIRECT_BELOW 24000000
static void set_gain(rtlsdr_dev_t *dev, int gain);
static int hf_direct(iqsrc_t *s, jlong freq) {
    int want = (s->tuner_type == RTLSDR_TUNER_R820T && !s->blog_v4 && freq < HF_DIRECT_BELOW) ? 2 : 0;
    int had = rtlsdr_get_direct_sampling(s->dev);
    if (had != want) {
        rtlsdr_set_direct_sampling(s->dev, want);
        if (had != 0 && want == 0) {
            set_gain(s->dev, s->gain);
            rtlsdr_set_tuner_bandwidth(s->dev, 0);  /* 0: the sample rate's, as rtlsdr_set_sample_rate sets it */
        }
    }
    return want;
}

static void on_samples(unsigned char *buf, uint32_t len, void *ctx) {
    iqsrc_t *s = ctx;
    if (atomic_load(&s->stopping)) {
        if (s->dev) rtlsdr_cancel_async(s->dev);
        return;
    }
    long long c = 0, q = 0;
    for (uint32_t i = 0; i < len; i++) {
        int v = (int)buf[i] - 127;
        c += (buf[i] == 0) | (buf[i] == 255);
        q += v * v;
    }
    atomic_fetch_add(&s->clipped, c);
    atomic_fetch_add(&s->sumsq, q);
    atomic_fetch_add(&s->bytes_in, (long long)len);
    len &= ~1u;
    pthread_mutex_lock(&s->lock);
    if (atomic_load(&s->broken) || atomic_load(&s->consumer) == NONE) {
        atomic_fetch_add(&s->discarded, (long long)len);
    } else if (s->count + len > RING_LEN) {
        atomic_fetch_add(&s->dropped, (long long)len);
    } else {
        size_t tail = (s->head + s->count) % RING_LEN;
        size_t first = len < RING_LEN - tail ? len : RING_LEN - tail;
        memcpy(s->ring + tail, buf, first);
        memcpy(s->ring, buf + first, len - first);
        s->count += len;
        pthread_cond_broadcast(&s->cond);
    }
    pthread_mutex_unlock(&s->lock);
}

static void *reader(void *arg) {
    iqsrc_t *s = arg;
    rtlsdr_reset_buffer(s->dev);
    int r = rtlsdr_read_async(s->dev, on_samples, s, ASYNC_BUFFERS, ASYNC_BUFFER_LEN);
    if (r < 0 && !atomic_load(&s->stopping)) {
        atomic_store(&s->last_error, r);
        LOGW("I/Q: rtlsdr_read_async ended with %d", r);
    }
    return NULL;
}

/* now + ns on CLOCK_MONOTONIC */
static struct timespec mono_after(const struct timespec *t0, long long ns) {
    struct timespec t = *t0;
    t.tv_sec += (time_t)(ns / 1000000000LL);
    t.tv_nsec += (long)(ns % 1000000000LL);
    if (t.tv_nsec >= 1000000000L) {
        t.tv_sec++;
        t.tv_nsec -= 1000000000L;
    }
    return t;
}

/* Sleeps until due (CLOCK_MONOTONIC), in steps of at most 100 ms, or until the source closes */
static void sleep_until(iqsrc_t *s, const struct timespec *due) {
    while (!atomic_load(&s->stopping)) {
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        if (now.tv_sec > due->tv_sec || (now.tv_sec == due->tv_sec && now.tv_nsec >= due->tv_nsec)) return;
        struct timespec step = mono_after(&now, 100000000LL);
        if (step.tv_sec > due->tv_sec || (step.tv_sec == due->tv_sec && step.tv_nsec > due->tv_nsec)) step = *due;
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &step, NULL);
    }
}

/* Reads up to len bytes, as many as the file has: the count, -1 on an error */
static ssize_t read_full(int fd, uint8_t *buf, size_t len) {
    size_t got = 0;
    while (got < len) {
        ssize_t n = read(fd, buf + got, len - got);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) return -1;
        if (n == 0) break;
        got += (size_t)n;
    }
    return (ssize_t)got;
}

/*
 * Playback: the recording, again and again, into the ring as the dongle would deliver it (its
 * buffer size, at the sample rate: 2 bytes a sample), until closed. Its pace is kept from its
 * start (bytes sent over the rate), so it neither drifts nor bursts after a slow pass.
 */
static void *file_reader(void *arg) {
    iqsrc_t *s = arg;
    uint8_t *buf = malloc(ASYNC_BUFFER_LEN);
    if (buf == NULL) {
        atomic_store(&s->last_error, -ENOMEM);
        return NULL;
    }
    const long long bps = 2LL * s->rate;
    struct timespec t0;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    long long sent = 0;
    while (!atomic_load(&s->stopping)) {
        int fd = open(s->path, O_RDONLY | O_CLOEXEC);
        if (fd < 0) {
            atomic_store(&s->last_error, -errno);
            LOGW("I/Q: cannot open %s: %s", s->path, strerror(errno));
            break;
        }
        long long pass = 0;
        while (!atomic_load(&s->stopping)) {
            ssize_t n = read_full(fd, buf, ASYNC_BUFFER_LEN);
            if (n < 0) {
                atomic_store(&s->last_error, -errno);
                break;
            }
            n &= ~(ssize_t)1;
            if (n == 0) break;
            on_samples(buf, (uint32_t)n, s);
            sent += n;
            pass += n;
            /* due at sent / bps s from the start; whole seconds apart, as sent * 10^9 would overflow */
            struct timespec due = mono_after(&t0, sent / bps * 1000000000LL + sent % bps * 1000000000LL / bps);
            sleep_until(s, &due);
        }
        close(fd);
        if (pass < MIN_RECORDING && !atomic_load(&s->stopping)) {
            /* emptied or cut short while it played: too few samples to pace, rather than a file
             * opened again for every few bytes */
            if (atomic_load(&s->last_error) == 0) atomic_store(&s->last_error, -EIO);
            LOGW("I/Q: the recording %s now holds too few samples to play back (%lld bytes)", s->path, pass);
            break;
        }
    }
    free(buf);
    return NULL;
}

/*
 * Takes up to max bytes off the ring into out, waiting up to wait_ms for some: the count, or 0.
 * gen, if not NULL, gets the ring's generation they came from.
 */
static size_t take(iqsrc_t *s, uint8_t *out, size_t max, int wait_ms, unsigned *gen) {
    pthread_mutex_lock(&s->lock);
    if (s->count == 0 && wait_ms > 0 && !atomic_load(&s->stopping)) {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);  /* s->cond waits on CLOCK_MONOTONIC */
        ts.tv_nsec += (long)wait_ms * 1000000L;
        ts.tv_sec += ts.tv_nsec / 1000000000L;
        ts.tv_nsec %= 1000000000L;
        pthread_cond_timedwait(&s->cond, &s->lock, &ts);
    }
    size_t n = s->count < max ? s->count : max;
    n &= ~(size_t)1;
    size_t first = n < RING_LEN - s->head ? n : RING_LEN - s->head;
    memcpy(out, s->ring + s->head, first);
    memcpy(out + first, s->ring, n - first);
    if (gen != NULL) *gen = s->gen;
    s->head = (s->head + n) % RING_LEN;
    s->count -= n;
    pthread_mutex_unlock(&s->lock);
    return n;
}

static void empty_ring(iqsrc_t *s) {
    pthread_mutex_lock(&s->lock);
    atomic_fetch_add(&s->discarded, (long long)s->count);
    s->head = (s->head + s->count) % RING_LEN;
    s->count = 0;
    s->gen++;
    pthread_mutex_unlock(&s->lock);
}

static unsigned ring_gen(iqsrc_t *s) {
    pthread_mutex_lock(&s->lock);
    unsigned g = s->gen;
    pthread_mutex_unlock(&s->lock);
    return g;
}

/*
 * Writes the ring into the pipe while there is one; with none, the app drains it (nativeIqRead).
 * It waits without wlock, for samples and for a full pipe alike, so that nativeIqPipe and
 * nativeIqDetach never wait for it, nor for a decoder that stopped reading; it holds wlock only
 * for a write, which never blocks (O_NONBLOCK). After a wait it writes on only to the pipe it had
 * (pgen): a new pipe, or none, ends the write, and what it held is discarded. It throws away what
 * it took before the ring was emptied (a retune, a new pipe): the next decoder starts on samples
 * of its own time, and of the new frequency.
 */
static void *writer(void *arg) {
    iqsrc_t *s = arg;
    /* A decoder that exits leaves a pipe without a reader: EPIPE here, not a SIGPIPE for the app */
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &set, NULL);
    pthread_mutex_lock(&s->wlock);
    while (!atomic_load(&s->stopping)) {
        if (s->wfd < 0 || atomic_load(&s->broken)) {
            /* Nothing to write to (the app drains the ring itself, or the decoder is gone): asleep
             * until a new pipe, or the end */
#ifdef IQSRC_TEST
            atomic_fetch_add(&s->writer_waits, 1);
#endif
            pthread_cond_wait(&s->wcond, &s->wlock);
            continue;
        }
        pthread_mutex_unlock(&s->wlock);
        unsigned gen;
        size_t n = take(s, s->chunk, CHUNK, 100, &gen);
        pthread_mutex_lock(&s->wlock);
        int fd = s->wfd;
        if (n == 0) continue;
        if (fd < 0 || atomic_load(&s->broken) || gen != ring_gen(s)) {
            atomic_fetch_add(&s->discarded, (long long)n);
            continue;
        }
        const unsigned pg = s->pgen;
        int replaced = 0;
        size_t off = 0;
        while (off < n && !atomic_load(&s->stopping)) {
            ssize_t w = write(fd, s->chunk + off, n - off);
            if (w > 0) {
                off += (size_t)w;
                continue;
            }
            if (w < 0 && errno == EINTR) continue;
            if (w < 0 && errno == EAGAIN) {
                /* The pipe is full: the decoder is slow, or has stopped reading. Wait for it without
                 * wlock; fd may be closed and its number reused meanwhile, which costs this poll
                 * at most 100 ms, and is never written to: pgen tells. */
                pthread_mutex_unlock(&s->wlock);
                struct pollfd p = {fd, POLLOUT, 0};
                poll(&p, 1, 100);
                pthread_mutex_lock(&s->wlock);
                if (s->pgen != pg) {
                    replaced = 1;  /* a new pipe, or none: not this decoder's any more */
                    break;
                }
                continue;
            }
            /* EPIPE: the decoder is gone. Its successor gets a pipe of its own. */
            atomic_store(&s->broken, 1);
            break;
        }
        atomic_fetch_add(&s->bytes_out, (long long)off);
        if (off < n) atomic_fetch_add(replaced || atomic_load(&s->broken) ? &s->discarded : &s->dropped, (long long)(n - off));
    }
    pthread_mutex_unlock(&s->wlock);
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

/* gain in tenths of a dB, or AUTO_GAIN: the tuner's own automatic gain */
static void set_gain(rtlsdr_dev_t *dev, int gain) {
    if (gain == AUTO_GAIN) {
        rtlsdr_set_tuner_gain_mode(dev, 0);
    } else {
        rtlsdr_set_tuner_gain_mode(dev, 1);
        rtlsdr_set_tuner_gain(dev, nearest_gain(dev, gain));
    }
}

static void free_iq(iqsrc_t *s) {
    if (s->dev) {
        if (s->bias) rtlsdr_set_bias_tee(s->dev, 0);  /* rtlsdr_close leaves it on */
        rtlsdr_close(s->dev);
    }
    if (s->wfd >= 0) close(s->wfd);
    pthread_mutex_destroy(&s->lock);
    pthread_mutex_destroy(&s->wlock);
    pthread_cond_destroy(&s->cond);
    pthread_cond_destroy(&s->wcond);
    free(s->ring);
    free(s->chunk);
    free(s->path);
    free(s);
}

/* A source with its ring and locks, no dongle yet; NULL without memory */
static iqsrc_t *new_iq(void) {
    iqsrc_t *s = calloc(1, sizeof *s);
    if (s == NULL) return NULL;
    s->wfd = -1;
    pthread_mutex_init(&s->lock, NULL);
    pthread_mutex_init(&s->wlock, NULL);
    /* take() waits on CLOCK_MONOTONIC: a change of the phone's clock (network time) neither
     * stretches nor cuts its 200 ms */
    pthread_condattr_t ca;
    pthread_condattr_init(&ca);
    pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
    pthread_cond_init(&s->cond, &ca);
    pthread_condattr_destroy(&ca);
    pthread_cond_init(&s->wcond, NULL);
    s->ring = malloc(RING_LEN);
    s->chunk = malloc(CHUNK);
    if (s->ring == NULL || s->chunk == NULL) {
        free_iq(s);
        return NULL;
    }
    return s;
}

/* The writer, then the reader (the dongle's, or the recording's): the handle, or 0 */
static jlong start_threads(iqsrc_t *s, void *(*read_fn)(void *)) {
    if (pthread_create(&s->writer, NULL, writer, s) != 0) {
        set_error("cannot start the I/Q writer thread");
        free_iq(s);
        return 0;
    }
    s->writer_started = 1;
    if (pthread_create(&s->reader, NULL, read_fn, s) != 0) {
        set_error("cannot start the I/Q reader thread");
        atomic_store(&s->stopping, 1);
        pthread_mutex_lock(&s->wlock);
        pthread_cond_broadcast(&s->wcond);
        pthread_mutex_unlock(&s->wlock);
        pthread_join(s->writer, NULL);
        free_iq(s);
        return 0;
    }
    s->reader_started = 1;
    return (jlong)(intptr_t)s;
}

/* gain in tenths of a dB, or AUTO_GAIN (-100); ppm 0 for none */
JNIEXPORT jlong JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeIqOpen(JNIEnv *env, jclass cls, jint fd, jlong freq,
                                                                   jint rate, jint gain, jint ppm, jboolean bias) {
    last_error[0] = '\0';
    if (!tunable(freq)) {
        set_error("the dongle cannot tune to %.3f MHz", freq / 1e6);
        return 0;
    }
    iqsrc_t *s = new_iq();
    if (s == NULL) {
        set_error("out of memory for the I/Q ring");
        return 0;
    }
    int r = rtlsdr_open_fd(&s->dev, fd);
    if (r < 0) {
        s->dev = NULL;
        set_error("librtlsdr could not open the dongle (rtlsdr_open_fd: %d)", r);
        free_iq(s);
        return 0;
    }
    s->tuner_type = (int)rtlsdr_get_tuner_type(s->dev);
    s->blog_v4 = is_blog_v4(s->dev);
    s->gain = gain;
    set_gain(s->dev, gain);
    if (ppm != 0) rtlsdr_set_freq_correction(s->dev, ppm);
    /* Always set, off too: an earlier session may have left it on */
    rtlsdr_set_bias_tee(s->dev, bias ? 1 : 0);
    s->bias = bias ? 1 : 0;
    int direct = hf_direct(s, freq);
    if (rtlsdr_set_sample_rate(s->dev, (uint32_t)rate) < 0 || rtlsdr_set_center_freq(s->dev, (uint32_t)freq) < 0) {
        set_error("the dongle cannot tune to %.3f MHz at %d S/s", freq / 1e6, rate);
        free_iq(s);
        return 0;
    }
    jlong h = start_threads(s, reader);
    if (h != 0) {
        LOGI("I/Q on %.3f MHz at %d S/s, tuner type %d, gain %s%s", freq / 1e6, rate, s->tuner_type,
             gain == AUTO_GAIN ? "auto" : "manual", direct ? ", HF by direct sampling (Q branch)" : "");
    }
    return h;
}

/*
 * Playback (debug builds): the recording at path, 8-bit I/Q at rate S/s, in place of a dongle,
 * looped until closed. 0 if it cannot be read or holds less than MIN_RECORDING bytes
 * (nativeIqLastError).
 */
JNIEXPORT jlong JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeIqOpenFile(JNIEnv *env, jclass cls, jstring jpath, jint rate) {
    last_error[0] = '\0';
    const char *cpath = (*env)->GetStringUTFChars(env, jpath, NULL);
    if (cpath == NULL) return 0;
    char *path = strdup(cpath);
    (*env)->ReleaseStringUTFChars(env, jpath, cpath);
    if (path == NULL) return 0;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        set_error("cannot read the recording %s: %s", path, strerror(errno));
        free(path);
        return 0;
    }
    off_t size = lseek(fd, 0, SEEK_END);
    close(fd);
    if (rate <= 0) {
        set_error("no sample rate for the recording %s", path);
        free(path);
        return 0;
    }
    if (size < MIN_RECORDING) {
        set_error("the recording %s holds too few samples to play back (%lld bytes; it needs %d)", path,
                  (long long)(size < 0 ? 0 : size), MIN_RECORDING);
        free(path);
        return 0;
    }
    iqsrc_t *s = new_iq();
    if (s == NULL) {
        set_error("out of memory for the I/Q ring");
        free(path);
        return 0;
    }
    s->path = path;
    s->rate = rate;
    jlong h = start_threads(s, file_reader);
    if (h != 0) LOGI("I/Q: playing back %s at %d S/s", path, rate);
    return h;
}

JNIEXPORT jstring JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeIqLastError(JNIEnv *env, jclass cls) {
    return (*env)->NewStringUTF(env, last_error);
}

JNIEXPORT jint JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeIqTunerType(JNIEnv *env, jclass cls, jlong h) {
    return ((iqsrc_t *)(intptr_t)h)->tuner_type;
}

/*
 * A new pipe for the next decoder: its read end, for the app to hand the decoder as stdin and
 * close; -1 on failure. The write end replaces the last one, whose decoder then reads EOF, and the
 * ring starts empty, so the decoder starts on samples of its own time.
 */
JNIEXPORT jint JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeIqPipe(JNIEnv *env, jclass cls, jlong h) {
    iqsrc_t *s = (iqsrc_t *)(intptr_t)h;
    int p[2];
    if (pipe2(p, O_CLOEXEC) < 0) {
        set_error("pipe: %s", strerror(errno));
        return -1;
    }
    fcntl(p[1], F_SETFL, fcntl(p[1], F_GETFL) | O_NONBLOCK);
#ifdef F_SETPIPE_SZ
    fcntl(p[1], F_SETPIPE_SZ, PIPE_SIZE);  /* a larger pipe where allowed: about 0.2 s at 2.4 MS/s */
#endif
    pthread_mutex_lock(&s->wlock);  /* never held by a writer that waits: this does not wait for a decoder */
    int old = s->wfd;
    s->wfd = p[1];
    s->pgen++;
    empty_ring(s);
    atomic_store(&s->broken, 0);
    atomic_store(&s->consumer, PIPE);
    pthread_cond_broadcast(&s->wcond);
    pthread_mutex_unlock(&s->wlock);
    if (old >= 0) close(old);
    return p[0];
}

/* No pipe: the decoder stopped, or the app drains the ring itself from now on (its first
 * nativeIqRead says so). Until then, samples are discarded. */
JNIEXPORT void JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeIqDetach(JNIEnv *env, jclass cls, jlong h) {
    iqsrc_t *s = (iqsrc_t *)(intptr_t)h;
    pthread_mutex_lock(&s->wlock);
    int old = s->wfd;
    s->wfd = -1;
    s->pgen++;
    empty_ring(s);
    atomic_store(&s->broken, 0);
    atomic_store(&s->consumer, NONE);
    pthread_cond_broadcast(&s->wcond);
    pthread_mutex_unlock(&s->wlock);
    if (old >= 0) close(old);
}

JNIEXPORT void JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeCloseFd(JNIEnv *env, jclass cls, jint fd) {
    if (fd >= 0) close(fd);
}

/*
 * The samples since the last call, into buf, for an app that writes them to the decoder itself:
 * the byte count, 0 if none came within 200 ms, -1 once closed. Only without a pipe.
 */
JNIEXPORT jint JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeIqRead(JNIEnv *env, jclass cls, jlong h, jbyteArray buf) {
    iqsrc_t *s = (iqsrc_t *)(intptr_t)h;
    if (atomic_load(&s->stopping)) return -1;
    int none = NONE;
    atomic_compare_exchange_strong(&s->consumer, &none, APP);  /* the ring fills for the app from now on */
    jsize cap = (*env)->GetArrayLength(env, buf);
    if (cap > CHUNK) cap = CHUNK;
    uint8_t *tmp = malloc((size_t)cap);
    if (tmp == NULL) return 0;
    size_t n = take(s, tmp, (size_t)cap, 200, NULL);
    (*env)->SetByteArrayRegion(env, buf, 0, (jsize)n, (const jbyte *)tmp);
    free(tmp);
    atomic_fetch_add(&s->bytes_out, (long long)n);
    return (jint)n;
}

/* Retunes the dongle, and empties the ring of the old frequency's samples. */
JNIEXPORT jboolean JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeIqTune(JNIEnv *env, jclass cls, jlong h, jlong freq) {
    iqsrc_t *s = (iqsrc_t *)(intptr_t)h;
    if (s->dev == NULL) return JNI_FALSE;  /* a recording: one centre */
    if (!tunable(freq)) {
        set_error("the dongle cannot tune to %.3f MHz", freq / 1e6);
        return JNI_FALSE;  /* left where it is, its samples kept */
    }
    hf_direct(s, freq);
    int r = rtlsdr_set_center_freq(s->dev, (uint32_t)freq);
    empty_ring(s);
    atomic_fetch_add(&s->tunes, 1);
    return r == 0;
}

/* [bytes from the dongle, bytes to the decoder, bytes dropped (the decoder fell behind), last
 *  read_async error, bytes clipped, sum of squares, retunes, bytes discarded (retunes, restarts)] */
JNIEXPORT jlongArray JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeIqStats(JNIEnv *env, jclass cls, jlong h) {
    iqsrc_t *s = (iqsrc_t *)(intptr_t)h;
    jlong v[8] = {
        (jlong)atomic_load(&s->bytes_in), (jlong)atomic_load(&s->bytes_out), (jlong)atomic_load(&s->dropped),
        (jlong)atomic_load(&s->last_error), (jlong)atomic_load(&s->clipped), (jlong)atomic_load(&s->sumsq),
        (jlong)atomic_load(&s->tunes), (jlong)atomic_load(&s->discarded),
    };
    jlongArray out = (*env)->NewLongArray(env, 8);
    if (out != NULL) (*env)->SetLongArrayRegion(env, out, 0, 8, v);
    return out;
}

JNIEXPORT void JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeIqClose(JNIEnv *env, jclass cls, jlong h) {
    iqsrc_t *s = (iqsrc_t *)(intptr_t)h;
    if (s == NULL) return;
    atomic_store(&s->stopping, 1);
    if (s->dev) rtlsdr_cancel_async(s->dev);
    pthread_mutex_lock(&s->lock);
    pthread_cond_broadcast(&s->cond);
    pthread_mutex_unlock(&s->lock);
    pthread_mutex_lock(&s->wlock);
    pthread_cond_broadcast(&s->wcond);
    pthread_mutex_unlock(&s->wlock);
    if (s->reader_started) pthread_join(s->reader, NULL);
    if (s->writer_started) pthread_join(s->writer, NULL);
    free_iq(s);
}
