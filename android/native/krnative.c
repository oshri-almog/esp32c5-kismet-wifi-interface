/*
 * The app's native side: an rtl_tcp server on an RTL-SDR dongle that the app opened through
 * Android's USB host API.
 *
 * An Android app may not open /dev/bus/usb itself. It asks UsbManager for the device, gets a file
 * descriptor of the device node from UsbDeviceConnection, and hands it to nativeOpen(), which opens
 * the dongle with librtlsdr's rtlsdr_open_fd() (patches/rtl-sdr-open-fd.patch: libusb wraps the
 * descriptor instead of enumerating the bus). The dongle is then served on 127.0.0.1, on a port of
 * its own, in the rtl_tcp protocol, to rtl_433, which the app runs as a separate process with
 * "-d rtl_tcp:127.0.0.1:<port>". rtl_433 itself stays unmodified, and one rtl_433 per dongle runs
 * in a process of its own, where its global state and its exit() cannot touch the app.
 *
 * The protocol is rtl_tcp's (rtl-sdr's src/rtl_tcp.c): the server sends "RTL0", the tuner type and
 * the number of tuner gains (both u32, big endian), then raw 8-bit I/Q samples for as long as the
 * client stays; the client sends 5-byte commands, a command byte and a u32 parameter, big endian.
 *
 * 127.0.0.1 is every app's on a phone: any app with the INTERNET permission can connect to it, and
 * TCP tells the server nothing of who connected (Android gives apps no way to learn a loopback
 * peer's app: SO_PEERCRED is for Unix sockets, /proc/net is closed to apps). So the dongle is
 * reachable as briefly as rtl_433 allows: a listening socket of its own for each start of rtl_433
 * (nativeListen, on a new random port), which takes one connection and is closed at once, so that
 * nothing else can connect, or wait in the backlog, while rtl_433 is served. A connection still
 * there when rtl_433 is started again is not rtl_433's (that one has exited) and is let go. And a
 * client may switch the bias-T on (0x0e) only when the dongle's options ask for it
 * (nativeOpen's allowBias: rtl_433's -t biastee=1), so that no other app can power the antenna
 * port. What is left: another app that finds the port in the moment before rtl_433 connects gets
 * the samples, and can retune the dongle, until rtl_433 is started again.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <jni.h>

#include <android/log.h>
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <rtl-sdr.h>

#define TAG "krnative"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, TAG, __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, TAG, __VA_ARGS__)

/* librtlsdr's defaults (rtl_tcp uses the same): 15 buffers of 256 KiB would be 3.75 MiB of usbfs
 * memory per dongle; 16 of 64 KiB keep the latency at rtl_433's rates well under 100 ms. */
#define ASYNC_BUFFERS 16
#define ASYNC_BUFFER_LEN (64 * 1024)

typedef struct {
    rtlsdr_dev_t *dev;
    /* The listening socket of the next rtl_433 start (nativeListen), -1 when there is none: the
     * server takes one connection on it, then closes it. Under client_lock; listen_taken: the
     * server thread has it in accept(), so only that thread closes it (nativeListen and
     * nativeClose shut it down, under the lock, to wake it) */
    int listen_fd;
    int listen_taken;
    pthread_cond_t listen_cond;
    int port;
    int allow_bias;         /* a client may turn the bias-T on: the dongle's options ask for it */
    int tuner_type;
    int *gains;
    int ngains;
    pthread_t thread;
    int thread_started;
    atomic_int stopping;
    atomic_int client_fd;   /* -1 when no client is being served */
    /* Held around every change of client_fd and around nativeClose's shutdown() of it, so that
     * nativeClose never shuts down a descriptor serve() has closed (and the app may have reused) */
    pthread_mutex_t client_lock;
    atomic_int client_left; /* the client hung up (rtl_433 exited): read_async's end is no error */
    atomic_llong bytes;     /* samples sent, in bytes */
    atomic_int clients;     /* clients served so far */
    atomic_int last_error;  /* rtlsdr_read_async()'s last failure, 0 if none */
    atomic_llong clipped;   /* sample bytes at 0 or 255: the ADC clipping, a gain set too high */
    atomic_llong sumsq;     /* the sum of (byte - 127)^2: the signal level, noise included */
    atomic_int let_go;      /* connections still held when rtl_433 was started again: not rtl_433's */
    atomic_int bias_refused; /* 0x0e commands to turn the bias-T on, which the options did not allow */
} server_t;

/* How hot the dongle runs, for the app's card: clipped bytes and the sum of squares of a buffer.
 * A few cycles a byte, on samples arriving at a few MB/s. */
static void measure(const unsigned char *buf, uint32_t len, long long *clipped, long long *sumsq) {
    long long c = 0, s = 0;
    for (uint32_t i = 0; i < len; i++) {
        int v = (int)buf[i] - 127;
        c += (buf[i] == 0) | (buf[i] == 255);
        s += v * v;
    }
    *clipped = c;
    *sumsq = s;
}

static __thread char last_error[256];

/*
 * vsnprintf cuts a message at the buffer's end wherever that falls, inside a character of UTF-8
 * too; NewStringUTF takes only whole ones (CheckJNI, on in a debug build, aborts the app on a cut
 * one). This drops a cut sequence at the end.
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

static int send_all(int fd, const void *buf, size_t len) {
    const uint8_t *p = buf;
    while (len > 0) {
        ssize_t n = send(fd, p, len, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        p += n;
        len -= (size_t)n;
    }
    return 0;
}

static void on_samples(unsigned char *buf, uint32_t len, void *ctx) {
    server_t *s = ctx;
    int fd = atomic_load(&s->client_fd);
    if (fd < 0 || atomic_load(&s->stopping) || send_all(fd, buf, len) < 0) {
        rtlsdr_cancel_async(s->dev);
        return;
    }
    long long c, q;
    measure(buf, len, &c, &q);
    atomic_fetch_add(&s->clipped, c);
    atomic_fetch_add(&s->sumsq, q);
    atomic_fetch_add(&s->bytes, (long long)len);
}

static void apply_command(server_t *s, uint8_t cmd, uint32_t param) {
    rtlsdr_dev_t *d = s->dev;
    switch (cmd) {
    case 0x01: rtlsdr_set_center_freq(d, param); break;
    case 0x02: rtlsdr_set_sample_rate(d, param); break;
    case 0x03: rtlsdr_set_tuner_gain_mode(d, (int)param); break;
    case 0x04: rtlsdr_set_tuner_gain(d, (int)param); break;
    case 0x05: rtlsdr_set_freq_correction(d, (int)param); break;
    case 0x06: rtlsdr_set_tuner_if_gain(d, (int)(param >> 16), (int)(int16_t)(param & 0xffff)); break;
    case 0x07: rtlsdr_set_testmode(d, (int)param); break;
    case 0x08: rtlsdr_set_agc_mode(d, (int)param); break;
    case 0x09: rtlsdr_set_direct_sampling(d, (int)param); break;
    case 0x0a: rtlsdr_set_offset_tuning(d, (int)param); break;
    case 0x0b: rtlsdr_set_xtal_freq(d, param, 0); break;
    case 0x0c: rtlsdr_set_xtal_freq(d, 0, param); break;
    case 0x0d:
        if (param < (uint32_t)s->ngains)
            rtlsdr_set_tuner_gain(d, s->gains[param]);
        break;
    case 0x0e:
        /* Power on the antenna port only when the dongle's options ask for it: another app that
         * reaches the server must not switch it on (an LNA or a short could take it) */
        if (param != 0 && !s->allow_bias) {
            atomic_fetch_add(&s->bias_refused, 1);
            LOGW("rtl_tcp: a client asked for the bias-T, which the dongle's options do not: refused");
            break;
        }
        rtlsdr_set_bias_tee(d, param != 0);
        break;
    default: break;
    }
}

/* Reads the client's commands until it leaves, then ends the sample stream. */
static void *commands(void *arg) {
    server_t *s = arg;
    int c = atomic_load(&s->client_fd);
    uint8_t b[5];
    for (;;) {
        size_t got = 0;
        while (got < sizeof b) {
            ssize_t n = recv(c, b + got, sizeof b - got, 0);
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0)
                goto done;
            got += (size_t)n;
        }
        uint32_t param = ((uint32_t)b[1] << 24) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 8) | b[4];
        apply_command(s, b[0], param);
    }
done:
    atomic_store(&s->client_left, 1);
    rtlsdr_cancel_async(s->dev);
    return NULL;
}

static void *serve(void *arg) {
    server_t *s = arg;
    for (;;) {
        /* the listening socket of the next rtl_433 start */
        pthread_mutex_lock(&s->client_lock);
        while (s->listen_fd < 0 && !atomic_load(&s->stopping))
            pthread_cond_wait(&s->listen_cond, &s->client_lock);
        if (atomic_load(&s->stopping)) {
            pthread_mutex_unlock(&s->client_lock);
            break;
        }
        int lfd = s->listen_fd;
        s->listen_taken = 1;
        pthread_mutex_unlock(&s->client_lock);

        int c = accept4(lfd, NULL, NULL, SOCK_CLOEXEC);
        int err = errno;
        /* One connection a socket: it is closed at once, so that while it is served nothing else
         * can connect or wait in the backlog. One nativeListen replaced meanwhile is closed too,
         * and a connection it took let go: no rtl_433 is told that port any more. A passing
         * failure (a signal, a connection reset before it was taken) listens on. */
        pthread_mutex_lock(&s->client_lock);
        int current = s->listen_fd == lfd;
        int stopping = atomic_load(&s->stopping);
        int keep = current && c < 0 && !stopping;
        if (current && !keep)
            s->listen_fd = -1;
        if (!keep)
            s->listen_taken = 0;
        if (c >= 0 && current && !stopping) {
            /* the client from here on, under the same lock: a nativeListen that comes next lets
             * it go, and nativeClose shuts it down */
            atomic_store(&s->client_left, 0);
            atomic_store(&s->client_fd, c);
        }
        pthread_mutex_unlock(&s->client_lock);
        if (!keep)
            close(lfd);
        if (c < 0) {
            if (stopping)
                break;
            if (keep && err != EINTR)
                usleep(100 * 1000);
            continue;
        }
        if (!current || stopping) {
            close(c);
            continue;
        }
        int one = 1;
        setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);

        struct {
            char magic[4];
            uint32_t tuner_type;
            uint32_t gain_count;
        } header;
        memcpy(header.magic, "RTL0", 4);
        header.tuner_type = htonl((uint32_t)s->tuner_type);
        header.gain_count = htonl((uint32_t)s->ngains);
        if (send_all(c, &header, sizeof header) < 0) {
            pthread_mutex_lock(&s->client_lock);
            atomic_store(&s->client_fd, -1);
            pthread_mutex_unlock(&s->client_lock);
            close(c);
            continue;
        }
        atomic_fetch_add(&s->clients, 1);
        pthread_t cmd_thread;
        int have_cmd_thread = pthread_create(&cmd_thread, NULL, commands, s) == 0;

        rtlsdr_reset_buffer(s->dev);
        int r = rtlsdr_read_async(s->dev, on_samples, s, ASYNC_BUFFERS, ASYNC_BUFFER_LEN);
        /* An end the client asked for (it hung up) can return an error too: only one that came
         * while it was still there is the dongle's (unplugged, or gone from the bus) */
        int failed = r < 0 && !atomic_load(&s->stopping) && !atomic_load(&s->client_left);
        if (failed) {
            atomic_store(&s->last_error, r);
            LOGW("rtlsdr_read_async ended with %d", r);
        }

        pthread_mutex_lock(&s->client_lock);
        atomic_store(&s->client_fd, -1);
        pthread_mutex_unlock(&s->client_lock);
        shutdown(c, SHUT_RDWR);  /* ends the command thread's recv() */
        if (have_cmd_thread)
            pthread_join(cmd_thread, NULL);
        close(c);
        if (failed)
            usleep(500 * 1000);  /* a dongle that is gone fails at once: no busy loop */
    }
    return NULL;
}

static void free_server(server_t *s) {
    if (s->listen_fd >= 0)
        close(s->listen_fd);  /* one the server thread never took (it has ended) */
    if (s->dev) {
        rtlsdr_set_bias_tee(s->dev, 0);  /* a client may have turned it on (0x0e); close leaves it so */
        rtlsdr_close(s->dev);
    }
    free(s->gains);
    pthread_cond_destroy(&s->listen_cond);
    pthread_mutex_destroy(&s->client_lock);
    free(s);
}

/*
 * The dongle, for rtl_433; no port yet (nativeListen gives one for each start of rtl_433).
 * allowBias: a client may turn the bias-T on (the dongle's options hold rtl_433's -t biastee).
 */
JNIEXPORT jlong JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeOpen(JNIEnv *env, jclass cls, jint fd, jboolean allowBias) {
    last_error[0] = '\0';
    server_t *s = calloc(1, sizeof *s);
    if (s == NULL) {
        set_error("out of memory");
        return 0;
    }
    s->listen_fd = -1;
    s->allow_bias = allowBias ? 1 : 0;
    atomic_init(&s->client_fd, -1);
    pthread_mutex_init(&s->client_lock, NULL);
    pthread_cond_init(&s->listen_cond, NULL);

    int r = rtlsdr_open_fd(&s->dev, fd);
    if (r < 0) {
        s->dev = NULL;
        set_error("librtlsdr could not open the dongle (rtlsdr_open_fd: %d)", r);
        free_server(s);
        return 0;
    }
    s->tuner_type = (int)rtlsdr_get_tuner_type(s->dev);
    /* Off, whatever an earlier session left on: the dongle keeps its bias-T until unplugged */
    rtlsdr_set_bias_tee(s->dev, 0);
    int n = rtlsdr_get_tuner_gains(s->dev, NULL);
    if (n > 0) {
        s->gains = calloc((size_t)n, sizeof(int));
        if (s->gains != NULL)
            s->ngains = rtlsdr_get_tuner_gains(s->dev, s->gains);
    }

    if (pthread_create(&s->thread, NULL, serve, s) != 0) {
        set_error("cannot start the server thread");
        free_server(s);
        return 0;
    }
    s->thread_started = 1;
    LOGI("rtl_tcp server for the dongle, tuner type %d, %d gains, bias-T %s", s->tuner_type, s->ngains,
         s->allow_bias ? "allowed" : "refused");
    return (jlong)(intptr_t)s;
}

/*
 * A new port on 127.0.0.1 for the next start of rtl_433, -1 on failure (nativeLastError). It takes
 * one connection, rtl_433's, and closes. The port of the last start, if rtl_433 never connected to
 * it, is closed; a connection still served is let go, as it is not rtl_433's: that one has exited.
 */
JNIEXPORT jint JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeListen(JNIEnv *env, jclass cls, jlong h) {
    server_t *s = (server_t *)(intptr_t)h;
    last_error[0] = '\0';
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        set_error("socket: %s", strerror(errno));
        return -1;
    }
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;  /* a free port, at random */
    socklen_t alen = sizeof addr;
    if (bind(fd, (struct sockaddr *)&addr, sizeof addr) < 0 || listen(fd, 1) < 0 ||
        getsockname(fd, (struct sockaddr *)&addr, &alen) < 0) {
        set_error("cannot listen on 127.0.0.1: %s", strerror(errno));
        close(fd);
        return -1;
    }
    int port = ntohs(addr.sin_port);
    pthread_mutex_lock(&s->client_lock);
    int old = s->listen_fd;
    if (old >= 0) {
        if (s->listen_taken)
            shutdown(old, SHUT_RDWR);  /* wakes the server thread's accept(); it closes the socket */
        else
            close(old);
    }
    s->listen_fd = fd;
    s->listen_taken = 0;
    s->port = port;
    int c = atomic_load(&s->client_fd);
    if (c >= 0)
        shutdown(c, SHUT_RDWR);  /* not rtl_433's: let go */
    pthread_cond_broadcast(&s->listen_cond);
    pthread_mutex_unlock(&s->client_lock);
    if (c >= 0) {
        atomic_fetch_add(&s->let_go, 1);
        LOGW("rtl_tcp: a connection still held the dongle as rtl_433 started again: let go");
    }
    LOGI("rtl_tcp server on 127.0.0.1:%d for one connection", port);
    return port;
}

JNIEXPORT jstring JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeLastError(JNIEnv *env, jclass cls) {
    return (*env)->NewStringUTF(env, last_error);
}

JNIEXPORT jint JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativePort(JNIEnv *env, jclass cls, jlong h) {
    return ((server_t *)(intptr_t)h)->port;
}

JNIEXPORT jint JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeTunerType(JNIEnv *env, jclass cls, jlong h) {
    return ((server_t *)(intptr_t)h)->tuner_type;
}

/* [bytes of samples sent, clients served, a client connected now (0/1), last read_async error,
 *  bytes clipped, sum of squares, connections let go at a start of rtl_433, bias-T requests
 *  refused] */
JNIEXPORT jlongArray JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeStats(JNIEnv *env, jclass cls, jlong h) {
    server_t *s = (server_t *)(intptr_t)h;
    jlong v[8] = {
        (jlong)atomic_load(&s->bytes),
        (jlong)atomic_load(&s->clients),
        atomic_load(&s->client_fd) >= 0 ? 1 : 0,
        (jlong)atomic_load(&s->last_error),
        (jlong)atomic_load(&s->clipped),
        (jlong)atomic_load(&s->sumsq),
        (jlong)atomic_load(&s->let_go),
        (jlong)atomic_load(&s->bias_refused),
    };
    jlongArray out = (*env)->NewLongArray(env, 8);
    if (out != NULL)
        (*env)->SetLongArrayRegion(env, out, 0, 8, v);
    return out;
}

JNIEXPORT void JNICALL
Java_io_github_oshrialmog_kismetremote_rtl_RtlNative_nativeClose(JNIEnv *env, jclass cls, jlong h) {
    server_t *s = (server_t *)(intptr_t)h;
    if (s == NULL)
        return;
    atomic_store(&s->stopping, 1);
    pthread_mutex_lock(&s->client_lock);
    if (s->listen_fd >= 0 && s->listen_taken)
        shutdown(s->listen_fd, SHUT_RDWR);  /* wakes accept(); the server thread closes it */
    pthread_cond_broadcast(&s->listen_cond);
    int c = atomic_load(&s->client_fd);
    if (c >= 0)
        shutdown(c, SHUT_RDWR);  /* unblocks a send() to a client that stopped reading */
    pthread_mutex_unlock(&s->client_lock);
    rtlsdr_cancel_async(s->dev);
    if (s->thread_started)
        pthread_join(s->thread, NULL);
    free_server(s);
}
