/*
 * kr-sonde: the radiosonde front end of the app's "Radiosondes 400-406 MHz" preset. A program of
 * its own (libkrsonde.so, installed like librtl_433.so), one per dongle, which the app's
 * decoder-process framework starts with the dongle's samples on stdin.
 *
 * It reads 8-bit I/Q on stdin (2.4 MS/s by default: the app's I/Q writer, or a recording) and:
 *
 *  - searches the spectrum: a 2048-point FFT of every 10 ms block, averaged over a dwell (5 s),
 *    gives the peaks that stand --snr dB over the median, inside the usable part of the window
 *    (+-0.95 MHz at 2.4 MS/s), away from the never-scan list (403.20 MHz: the RTL's 14 x 28.8 MHz
 *    spur) and from frequencies where nothing was found lately;
 *  - gives each new peak a channel of its own: one shared front end converts each block once,
 *    and each channel mixes it to 0 Hz and decimates it, 2.4 MS/s -> 240 kHz -> 48 kHz (Kaiser
 *    FIRs), into 16-bit I/Q at 48 kHz, which is what radiosonde_auto_rx feeds the decoders;
 *  - runs dft_detect on the channel to tell the sonde's type, then that type's decoder from
 *    rs1729/RS (rs41mod, dfm09mod, m10m20mod, imet4iq, imet54mod, mts01mod), each a program of its
 *    own reading the channel on stdin: the decoders are GPL-3.0 and stay separate executables. A
 *    channel keeps its last 8 s, so the decoder starts on the samples dft_detect saw;
 *  - prints each frame a decoder prints as one JSON line, with the channel's frequency;
 *  - asks for the next window when this one has no sonde ({"kr":"tune"}): the app retunes the
 *    dongle, and the samples of the next --settle seconds are skipped. A window with a sonde
 *    being decoded keeps the dongle: one dongle decodes the sondes of one window at a time;
 *  - leaves alone, for --block seconds and twice as long each time again (to 8 times), a
 *    frequency where dft_detect found nothing it knows, or whose decoder gave no frame within
 *    --first-frame seconds: a signal it cannot decode does not hold the dongle on its window.
 *    A decoder that prints 256 KiB without a frame (a real one prints a few hundred bytes a
 *    frame) is let go at once, as one that gave none.
 *
 * All its timing is in samples, not wall time, so a recording gives the same result at any speed;
 * the one exception is --nodrop's wait for a slow decoder, bounded by --stall seconds of wall time.
 * Each pass of its loop reads at most one buffer from each child and one from its input, so a
 * child that prints faster than kr-sonde reads cannot keep it from its samples, nor its timers.
 * Output, one JSON object a line on stdout (the app's SondeAdapter reads them):
 *   {"kr":"start",...}  {"kr":"scan",...}  {"kr":"tune","freq_hz":N}  {"kr":"detect",...}
 *   {"kr":"frame","freq_hz":N,"type":"RS41","decoder":"rs41mod","snr_db":S,"t":T,"json":{...}}
 *   {"kr":"lost",...}  {"kr":"end",...}
 *
 * The decoders are found as <--bin>/lib<name>.so, the names the app installs them under; kr-sonde
 * checks at its start that each is there, and says which is not ({"kr":"error"}, status 2). Run
 * with --help for the options. Status 2 is always a configuration error (an option, a value or a
 * program), which starting it again does not cure; --check checks them and exits (0: all good),
 * which the app runs before it opens the dongle. Each value is read whole and kept to its range
 * ("--max-channels two" is an error, not 0), and under --check, --help, -h and a second --check
 * are errors too: given to a run, they would end it at once with status 0, before any sample.
 *
 * Single threaded; children by fork and execv (posix_spawn needs API 28, and the app runs from
 * 26), an exec that fails told by a status pipe.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define OUT_RATE 48000
#define STAGE1_RATE 240000
#define FFT_N 2048
#define MAX_WIN 8
#define MAX_CH 8
#define MAX_NEVER 16
#define MAX_BLOCKED 64
#define HISTORY_S 8
#define LINE_MAX_LEN 8192
/* what a decoder may print without a frame (dft_detect: without ending) before it is let go */
#define DECODE_BUDGET (256 * 1024)
#define DETECT_BUDGET (64 * 1024)

enum { CH_FREE = 0, CH_DETECT, CH_DECODE };

typedef struct {
    int state;
    double off;             /* Hz from the window's centre */
    long freq;              /* absolute Hz */
    double zr, zi, rr, ri;  /* the channel's oscillator */
    float *h1r, *h1i;       /* stage 1 history, twice its length: always contiguous */
    int h1pos, c1;
    float *h2r, *h2i;
    int h2pos, c2;
    uint8_t *ring;          /* the channel's 16-bit I/Q at 48 kHz: its last HISTORY_S seconds */
    int64_t wpos, rpos, start_pos;
    long long dropped;
    pid_t pid;
    int in_w, out_r;
    char line[LINE_MAX_LEN];
    size_t line_len;
    size_t unframed;        /* bytes the child printed since its last frame (dft_detect: in all) */
    char detect_out[512];
    size_t detect_len;
    char type[16];
    const char *decoder;
    int64_t started, last_frame;  /* sample times */
    double last_fed;              /* wall time (CLOCK_MONOTONIC, s) the child last took samples, or was started */
    double snr;
    long long frames;
} chan_t;

/* options */
static long g_rate = 2400000;
static long g_windows[MAX_WIN];
static int g_nwin = 0;
static int g_win = 0;
static long g_center = 0;
static double g_snr = 10.0;
static long g_never[MAX_NEVER];
static int g_nnever = 0;
static long g_usable = 950000;
static int g_maxch = 4;
static double g_dwell = 5.0, g_detect = 5.0, g_timeout = 120.0, g_block_s = 60.0, g_settle = 0.6;
static double g_first = 30.0;   /* a decoder's first frame, at the latest */
static double g_stall = 10.0;   /* --nodrop: wall seconds a child may take no samples before it is let go */
static int g_nodrop = 0, g_verbose = 0, g_check = 0;
static const char *g_bin = ".";

/* state */
static chan_t g_ch[MAX_CH];
static int g_d1, g_d2;
static int g_n1, g_n2;
static float *g_h1, *g_h2;
static int g_block;             /* samples a block: 10 ms */
static float *g_in_re, *g_in_im;
static int64_t g_t;             /* samples processed so far */
static int64_t g_skip;          /* samples still to skip after a retune */
static double g_acc[FFT_N];
static int g_nacc;
static float g_fre[FFT_N], g_fim[FFT_N], g_tw_re[FFT_N / 2], g_tw_im[FFT_N / 2], g_hann[FFT_N];
static int g_bitrev[FFT_N];
/* strikes: how often in a row the frequency was left; the block doubles with each, up to 8 x */
static struct { long freq; int64_t until; int strikes; } g_blocked[MAX_BLOCKED];
static volatile sig_atomic_t g_stop = 0;
static int g_devnull = -1;
static size_t g_ring_len;
static long long g_frames_total = 0;

static double now_s(void) { return (double)g_t / (double)g_rate; }

static double wall_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + ts.tv_nsec / 1e9;
}

static void out(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void out(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    putchar('\n');
    fflush(stdout);
}

static void logv(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void logv(const char *fmt, ...) {
    if (!g_verbose) return;
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "kr-sonde %.2f: ", now_s());
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

/* ---- filters ------------------------------------------------------------------------------ */

static double bessel_i0(double x) {
    double s = 1.0, t = 1.0;
    for (int k = 1; k < 60; k++) {
        t *= (x / (2.0 * k)) * (x / (2.0 * k));
        s += t;
        if (t < 1e-12 * s) break;
    }
    return s;
}

/* A Kaiser-window lowpass: pass to pass_hz, stop from stop_hz, atten_db down, at rate fs */
static float *design(double fs, double pass_hz, double stop_hz, double atten_db, int *ntaps) {
    double df = (stop_hz - pass_hz) / fs;
    int n = (int)ceil((atten_db - 8.0) / (2.285 * 2.0 * M_PI * df)) + 1;
    if ((n & 1) == 0) n++;
    double beta = atten_db > 50 ? 0.1102 * (atten_db - 8.7) : 0.5842 * pow(atten_db - 21, 0.4) + 0.07886 * (atten_db - 21);
    double fc = (pass_hz + stop_hz) / 2.0 / fs;
    float *h = calloc((size_t)n, sizeof(float));
    double sum = 0, m = (n - 1) / 2.0;
    for (int k = 0; k < n; k++) {
        double x = k - m;
        double sinc = x == 0 ? 2 * fc : sin(2 * M_PI * fc * x) / (M_PI * x);
        double r = 2.0 * k / (n - 1) - 1.0;
        double w = bessel_i0(beta * sqrt(1 - r * r)) / bessel_i0(beta);
        h[k] = (float)(sinc * w);
        sum += h[k];
    }
    for (int k = 0; k < n; k++) h[k] = (float)(h[k] / sum);
    *ntaps = n;
    return h;
}

/* ---- FFT (radix 2) ------------------------------------------------------------------------ */

static void fft_init(void) {
    int lg = 0;
    while ((1 << lg) < FFT_N) lg++;
    for (int i = 0; i < FFT_N; i++) {
        int r = 0;
        for (int b = 0; b < lg; b++) r |= ((i >> b) & 1) << (lg - 1 - b);
        g_bitrev[i] = r;
        g_hann[i] = (float)(0.5 - 0.5 * cos(2 * M_PI * i / FFT_N));
    }
    for (int k = 0; k < FFT_N / 2; k++) {
        g_tw_re[k] = (float)cos(2 * M_PI * k / FFT_N);
        g_tw_im[k] = (float)-sin(2 * M_PI * k / FFT_N);
    }
}

static void fft(float *re, float *im) {
    for (int i = 0; i < FFT_N; i++) {
        int j = g_bitrev[i];
        if (j > i) {
            float t = re[i]; re[i] = re[j]; re[j] = t;
            t = im[i]; im[i] = im[j]; im[j] = t;
        }
    }
    for (int len = 2; len <= FFT_N; len <<= 1) {
        int half = len / 2, step = FFT_N / len;
        for (int i = 0; i < FFT_N; i += len) {
            for (int j = 0; j < half; j++) {
                float wr = g_tw_re[j * step], wi = g_tw_im[j * step];
                float xr = re[i + j + half], xi = im[i + j + half];
                float tr = xr * wr - xi * wi, ti = xr * wi + xi * wr;
                re[i + j + half] = re[i + j] - tr;
                im[i + j + half] = im[i + j] - ti;
                re[i + j] += tr;
                im[i + j] += ti;
            }
        }
    }
}

/* ---- children ----------------------------------------------------------------------------- */

/*
 * Starts argv[0] with pipes for its stdin and stdout: its pid, or -1 (errno set) if it could not
 * be started. An exec that fails is told by a status pipe (close-on-exec: EOF once the exec
 * worked, else the child's errno), so a program that is missing or not one is an error, not a
 * child that ends at once and looks like one that found nothing.
 */
static pid_t spawn(char *const argv[], int *in_w, int *out_r) {
    int in[2], o[2], st[2];
    if (pipe2(in, O_CLOEXEC) < 0) return -1;
    if (pipe2(o, O_CLOEXEC) < 0) {
        close(in[0]);
        close(in[1]);
        return -1;
    }
    if (pipe2(st, O_CLOEXEC) < 0) {
        close(in[0]);
        close(in[1]);
        close(o[0]);
        close(o[1]);
        return -1;
    }
    pid_t pid = fork();
    if (pid == 0) {
        dup2(in[0], 0);
        dup2(o[1], 1);
        if (!g_verbose && g_devnull >= 0) dup2(g_devnull, 2);
        prctl(PR_SET_PDEATHSIG, SIGKILL);  /* never outlive kr-sonde */
        signal(SIGPIPE, SIG_DFL);
        execv(argv[0], argv);
        int e = errno;
        ssize_t w = write(st[1], &e, sizeof e);
        (void)w;
        _exit(127);
    }
    int fork_errno = errno;
    close(in[0]);
    close(o[1]);
    close(st[1]);
    if (pid < 0) {
        close(in[1]);
        close(o[0]);
        close(st[0]);
        errno = fork_errno;
        return -1;
    }
    int e = 0;
    ssize_t n;
    while ((n = read(st[0], &e, sizeof e)) < 0 && errno == EINTR) {
    }
    close(st[0]);
    if (n > 0) {
        int status;
        waitpid(pid, &status, 0);
        close(in[1]);
        close(o[0]);
        errno = e;
        return -1;
    }
    fcntl(in[1], F_SETFL, fcntl(in[1], F_GETFL) | O_NONBLOCK);
    fcntl(o[0], F_SETFL, fcntl(o[0], F_GETFL) | O_NONBLOCK);
    *in_w = in[1];
    *out_r = o[0];
    return pid;
}

static void exe_path(char *buf, size_t len, const char *name) {
    snprintf(buf, len, "%s/lib%s.so", g_bin, name);
}

/* The decoder for a type dft_detect names, with radiosonde_auto_rx's options for 48 kHz I/Q */
typedef struct {
    const char *detect;  /* dft_detect's name, a prefix */
    const char *type;    /* ours */
    const char *decoder;
    const char *args[12];
} sonde_t;

static const sonde_t SONDES[] = {
    {"RS41", "RS41", "rs41mod", {"--ecc2", "--crc", "--ptu2", "--json", "--IQ", "0.0", "--lpIQ", "--dc", "-", "48000", "16", NULL}},
    {"DFM", "DFM", "dfm09mod", {"--ecc", "--json", "--dist", "--auto", "--IQ", "0.0", "--lpIQ", "--dc", "-", "48000", "16", NULL}},
    {"M10", "M10", "m10m20mod", {"--json", "--ptu", "--IQ", "0.0", "--lpIQ", "--dc", "-", "48000", "16", NULL}},
    {"M20", "M20", "m10m20mod", {"--json", "--ptu", "--IQ", "0.0", "--lpIQ", "--dc", "-", "48000", "16", NULL}},
    {"IMET4", "IMET4", "imet4iq", {"--iq", "0.0", "--lpIQ", "--dc", "-", "48000", "16", "--json", NULL}},
    {"IMET1RS", "IMET4", "imet4iq", {"--iq", "0.0", "--lpIQ", "--dc", "-", "48000", "16", "--json", NULL}},
    {"IMET5", "IMET54", "imet54mod", {"--ecc", "--json", "--ptu", "--IQ", "0.0", "--lpIQ", "--dc", "-", "48000", "16", NULL}},
    {"MTS01", "MTS01", "mts01mod", {"--json", "--IQ", "0.0", "--lpIQ", "--dc", "-", "48000", "16", NULL}},
};
#define NSONDES (sizeof SONDES / sizeof SONDES[0])

static const sonde_t *sonde_for(const char *name) {
    for (size_t i = 0; i < NSONDES; i++) {
        if (strncmp(name, SONDES[i].detect, strlen(SONDES[i].detect)) == 0) return &SONDES[i];
        if (strcmp(name, SONDES[i].type) == 0) return &SONDES[i];
    }
    return NULL;
}

/* The decoder for a type a user names (--channel): the whole name, ours or dft_detect's where it
 * is another (IMET1RS, IMET5), never a prefix, so that a typo ("RS41junk", "M10X") is an error
 * rather than an RS41 or an M10 */
static const sonde_t *sonde_named(const char *name) {
    for (size_t i = 0; i < NSONDES; i++)
        if (strcmp(name, SONDES[i].type) == 0 || strcmp(name, SONDES[i].detect) == 0) return &SONDES[i];
    return NULL;
}

/* ---- channels ----------------------------------------------------------------------------- */

static void set_offset(chan_t *c, double off) {
    c->off = off;
    c->freq = g_center + (long)llround(off);
    double w = -2.0 * M_PI * off / (double)g_rate;
    c->rr = cos(w);
    c->ri = sin(w);
}

static chan_t *new_channel(double off, double snr) {
    for (int i = 0; i < MAX_CH; i++) {
        chan_t *c = &g_ch[i];
        if (c->state != CH_FREE) continue;
        float *h1r = c->h1r, *h1i = c->h1i, *h2r = c->h2r, *h2i = c->h2i;
        uint8_t *ring = c->ring;
        memset(c, 0, sizeof *c);
        c->h1r = h1r; c->h1i = h1i; c->h2r = h2r; c->h2i = h2i; c->ring = ring;
        memset(c->h1r, 0, sizeof(float) * 2 * (size_t)g_n1);
        memset(c->h1i, 0, sizeof(float) * 2 * (size_t)g_n1);
        memset(c->h2r, 0, sizeof(float) * 2 * (size_t)g_n2);
        memset(c->h2i, 0, sizeof(float) * 2 * (size_t)g_n2);
        c->zr = 1.0;
        c->zi = 0.0;
        set_offset(c, off);
        c->pid = -1;
        c->in_w = c->out_r = -1;
        c->snr = snr;
        c->started = c->last_frame = g_t;
        return c;
    }
    return NULL;
}

static void stop_child(chan_t *c) {
    if (c->in_w >= 0) close(c->in_w);
    if (c->out_r >= 0) close(c->out_r);
    c->in_w = c->out_r = -1;
    if (c->pid > 0) {
        kill(c->pid, SIGTERM);
        int st;
        for (int i = 0; i < 50 && waitpid(c->pid, &st, WNOHANG) == 0; i++) usleep(10 * 1000);
        if (waitpid(c->pid, &st, WNOHANG) == 0) {
            kill(c->pid, SIGKILL);
            waitpid(c->pid, &st, 0);
        }
    }
    c->pid = -1;
}

static void block_freq(long freq);

/* why: NULL at the end (of the input, or stopped), when nothing is blocked */
static void free_channel(chan_t *c, const char *why) {
    if (c->state == CH_DECODE) {
        out("{\"kr\":\"lost\",\"freq_hz\":%ld,\"type\":\"%s\",\"frames\":%lld,\"dropped\":%lld,\"reason\":\"%s\",\"t\":%.2f}",
            c->freq, c->type, c->frames, c->dropped, why ? why : (g_stop ? "stopped" : "end of input"), now_s());
        /* A decoder that never gave a frame: what dft_detect named is not one it decodes */
        if (why != NULL && c->frames == 0) block_freq(c->freq);
    }
    stop_child(c);
    c->state = CH_FREE;
}

static int start_detect(chan_t *c) {
    char exe[512], t[16];
    exe_path(exe, sizeof exe, "dft_detect");
    snprintf(t, sizeof t, "%g", g_detect);
    char *argv[] = {exe, "-t", t, "--iq", "--bw", "15", "--dc", "-", "48000", "16", NULL};
    c->pid = spawn(argv, &c->in_w, &c->out_r);
    if (c->pid < 0) return -1;
    c->state = CH_DETECT;
    c->rpos = c->start_pos;
    c->last_fed = wall_s();
    logv("dft_detect on %ld Hz, pid %d", c->freq, c->pid);
    return 0;
}

/* invert: dft_detect found the signal's polarity reversed (a negative score), which the FSK
 * decoders are told; imet4iq's AFSK has none */
static int start_decoder(chan_t *c, const sonde_t *s, int invert) {
    char exe[512];
    exe_path(exe, sizeof exe, s->decoder);
    char *argv[16];
    int n = 0;
    argv[n++] = exe;
    if (invert && strcmp(s->decoder, "imet4iq") != 0) argv[n++] = "--invert";
    for (int i = 0; s->args[i] != NULL && n < 15; i++) argv[n++] = (char *)s->args[i];
    argv[n] = NULL;
    c->pid = spawn(argv, &c->in_w, &c->out_r);
    if (c->pid < 0) return -1;
    c->state = CH_DECODE;
    snprintf(c->type, sizeof c->type, "%s", s->type);
    c->decoder = s->decoder;
    c->line_len = 0;
    c->unframed = 0;
    /* from the oldest samples kept: what dft_detect saw */
    int64_t oldest = c->wpos - (int64_t)g_ring_len;
    c->rpos = c->start_pos > oldest ? c->start_pos : oldest;
    c->last_frame = g_t;
    c->last_fed = wall_s();
    logv("%s on %ld Hz, pid %d", s->decoder, c->freq, c->pid);
    return 0;
}

static int blocked(long freq) {
    for (int i = 0; i < MAX_BLOCKED; i++) {
        if (g_blocked[i].until > g_t && labs(g_blocked[i].freq - freq) < 10000) return 1;
    }
    return 0;
}

/* Nothing to decode at freq: left alone for --block seconds, twice as long as the time before
 * when it was left within 10 min of that block's end, up to 8 times as long */
static void block_freq(long freq) {
    int at = -1, oldest = 0;
    for (int i = 0; i < MAX_BLOCKED; i++) {
        if (g_blocked[i].strikes > 0 && labs(g_blocked[i].freq - freq) < 10000) {
            at = i;
            break;
        }
        if (g_blocked[i].until < g_blocked[oldest].until) oldest = i;
    }
    if (at < 0) {
        at = oldest;
        g_blocked[at].strikes = 0;
    } else if (g_t - g_blocked[at].until > (int64_t)(600.0 * g_rate)) {
        g_blocked[at].strikes = 0;  /* long ago: afresh */
    }
    int k = g_blocked[at].strikes < 3 ? g_blocked[at].strikes : 3;
    g_blocked[at].freq = freq;
    g_blocked[at].until = g_t + (int64_t)(g_block_s * (double)(1 << k) * g_rate);
    g_blocked[at].strikes++;
    logv("%ld Hz left alone for %.0f s", freq, g_block_s * (double)(1 << k));
}

/* dft_detect has ended: its answer, "RS41: 0.9885 , +125.0Hz", and the decoder for it */
static void detect_done(chan_t *c) {
    c->detect_out[c->detect_len] = '\0';
    char name[32] = "";
    double score = 0, ofs = 0;
    char *colon = strchr(c->detect_out, ':');
    if (colon && colon - c->detect_out < (long)sizeof name) {
        char *start = c->detect_out;
        while (*start == ' ' || *start == '\n') start++;
        size_t len = (size_t)(colon - start);
        if (len < sizeof name) {
            memcpy(name, start, len);
            name[len] = '\0';
        }
        score = atof(colon + 1);
        char *comma = strchr(colon, ',');
        if (comma) ofs = atof(comma + 1);
    }
    stop_child(c);
    const sonde_t *s = name[0] ? sonde_for(name) : NULL;
    if (s == NULL) {
        out("{\"kr\":\"detect\",\"freq_hz\":%ld,\"type\":%s%s%s,\"decoder\":null,\"t\":%.2f}", c->freq,
            name[0] ? "\"" : "", name[0] ? name : "null", name[0] ? "\"" : "", now_s());
        block_freq(c->freq);
        c->state = CH_FREE;
        return;
    }
    if (fabs(ofs) < 10000) set_offset(c, c->off + ofs);
    out("{\"kr\":\"detect\",\"freq_hz\":%ld,\"type\":\"%s\",\"detected\":\"%s\",\"score\":%.3f,\"offset_hz\":%.1f,\"decoder\":\"%s\",\"t\":%.2f}",
        c->freq, s->type, name, score, ofs, s->decoder, now_s());
    if (start_decoder(c, s, score < 0) < 0) {
        out("{\"kr\":\"error\",\"message\":\"cannot start %s: %s\"}", s->decoder, strerror(errno));
        c->state = CH_FREE;
    }
}

/*
 * A frame line: one JSON object, whole (its strings closed, its braces and brackets matched, and
 * nothing after it), with an "id" key at its top level. Anything else a decoder prints is not a
 * frame, and does not keep its channel.
 */
static int is_frame(const char *line) {
    int depth = 0, in_str = 0, has_id = 0;
    const char *key = NULL;
    for (const char *p = line; *p; p++) {
        if (in_str) {
            if (*p == '\\') {
                if (p[1] == '\0') return 0;
                p++;
            } else if (*p == '"') {
                in_str = 0;
                if (key != NULL && depth == 1 && p - key == 2 && strncmp(key, "id", 2) == 0) {
                    const char *q = p + 1;
                    while (*q == ' ' || *q == '\t') q++;
                    if (*q == ':') has_id = 1;
                }
                key = NULL;
            }
            continue;
        }
        if (*p == '"') {
            in_str = 1;
            key = p + 1;
        } else if (*p == '{' || *p == '[') {
            if (depth == 0 && (p != line || *p != '{')) return 0;
            depth++;
        } else if (*p == '}' || *p == ']') {
            if (--depth < 0) return 0;
            if (depth == 0 && p[1] != '\0') return 0;  /* something after the object */
        } else if (depth == 0) {
            return 0;
        }
    }
    return depth == 0 && !in_str && has_id;
}

/* One line a decoder printed: a frame if it is one */
static void decoder_line(chan_t *c, char *line) {
    while (*line == ' ' || *line == '\t') line++;
    size_t n = strlen(line);
    while (n > 0 && (line[n - 1] == '\r' || line[n - 1] == ' ')) line[--n] = '\0';
    if (n < 2 || !is_frame(line)) {
        logv("%s: %s", c->decoder, line);
        return;
    }
    c->frames++;
    g_frames_total++;
    c->last_frame = g_t;
    c->unframed = 0;
    out("{\"kr\":\"frame\",\"freq_hz\":%ld,\"type\":\"%s\",\"decoder\":\"%s\",\"snr_db\":%.1f,\"t\":%.2f,\"json\":%s}",
        c->freq, c->type, c->decoder, c->snr, now_s(), line);
}

/*
 * Reads what the child printed: one buffer a call, so that a child that prints faster than this
 * parses (a decoder gone wrong) cannot hold the loop here, away from the input and the timers. A
 * child that prints more than its budget without a frame (dft_detect: without ending) is let go.
 */
static void read_child(chan_t *c) {
    char buf[4096];
    ssize_t n;
    while ((n = read(c->out_r, buf, sizeof buf)) < 0 && errno == EINTR) {
    }
    if (n < 0) return;  /* EAGAIN */
    if (n == 0) {       /* the child is done */
        if (c->state == CH_DETECT) {
            detect_done(c);
        } else {
            if (c->line_len > 0) {
                c->line[c->line_len] = '\0';
                decoder_line(c, c->line);
                c->line_len = 0;
            }
            free_channel(c, "the decoder exited");
        }
        return;
    }
    if (c->state == CH_DETECT) {
        for (ssize_t i = 0; i < n && c->detect_len < sizeof c->detect_out - 1; i++) c->detect_out[c->detect_len++] = buf[i];
        c->unframed += (size_t)n;
        if (c->unframed > DETECT_BUDGET) {
            logv("dft_detect on %ld Hz printed %zu bytes without ending: let go", c->freq, c->unframed);
            stop_child(c);
            block_freq(c->freq);
            c->state = CH_FREE;
        }
        return;
    }
    for (ssize_t i = 0; i < n; i++) {
        c->unframed++;
        if (buf[i] == '\n') {
            c->line[c->line_len] = '\0';
            decoder_line(c, c->line);
            c->line_len = 0;
        } else if (c->line_len < LINE_MAX_LEN - 1) {
            c->line[c->line_len++] = buf[i];
        }
    }
    if (c->unframed > DECODE_BUDGET) {
        char why[64];
        snprintf(why, sizeof why, "%d KiB printed without a frame", DECODE_BUDGET / 1024);
        free_channel(c, why);
    }
}

/* Writes what the child has not had yet; drops what fell out of the ring */
static void write_child(chan_t *c) {
    if (c->in_w < 0) return;
    int64_t oldest = c->wpos - (int64_t)g_ring_len;
    if (c->rpos < oldest) {
        c->dropped += (oldest - c->rpos) / 4;
        c->rpos = oldest;
    }
    while (c->rpos < c->wpos) {
        size_t at = (size_t)(c->rpos % (int64_t)g_ring_len);
        size_t len = (size_t)(c->wpos - c->rpos);
        if (len > g_ring_len - at) len = g_ring_len - at;
        ssize_t w = write(c->in_w, c->ring + at, len);
        if (w > 0) {
            c->rpos += w;
            c->last_fed = wall_s();
            continue;
        }
        if (w < 0 && errno == EINTR) continue;
        if (w < 0 && errno == EAGAIN) return;
        /* EPIPE: the child stopped reading, as dft_detect does once it knows */
        close(c->in_w);
        c->in_w = -1;
        return;
    }
}

/* Mixes and decimates one block into the channel's ring */
static void channel_block(chan_t *c) {
    const float *h1 = g_h1, *h2 = g_h2;
    double zr = c->zr, zi = c->zi;
    const double rr = c->rr, ri = c->ri;
    int16_t outbuf[2 * 4096];
    int nout = 0;
    for (int i = 0; i < g_block; i++) {
        float xr = g_in_re[i], xi = g_in_im[i];
        float mr = (float)(xr * zr - xi * zi), mi = (float)(xr * zi + xi * zr);
        double nzr = zr * rr - zi * ri;
        zi = zr * ri + zi * rr;
        zr = nzr;
        c->h1r[c->h1pos] = c->h1r[c->h1pos + g_n1] = mr;
        c->h1i[c->h1pos] = c->h1i[c->h1pos + g_n1] = mi;
        if (++c->h1pos == g_n1) c->h1pos = 0;
        if (++c->c1 < g_d1) continue;
        c->c1 = 0;
        const float *wr = c->h1r + c->h1pos, *wi = c->h1i + c->h1pos;
        float ar = 0, ai = 0;
        for (int k = 0; k < g_n1; k++) {
            ar += h1[k] * wr[k];
            ai += h1[k] * wi[k];
        }
        c->h2r[c->h2pos] = c->h2r[c->h2pos + g_n2] = ar;
        c->h2i[c->h2pos] = c->h2i[c->h2pos + g_n2] = ai;
        if (++c->h2pos == g_n2) c->h2pos = 0;
        if (++c->c2 < g_d2) continue;
        c->c2 = 0;
        const float *vr = c->h2r + c->h2pos, *vi = c->h2i + c->h2pos;
        float br = 0, bi = 0;
        for (int k = 0; k < g_n2; k++) {
            br += h2[k] * vr[k];
            bi += h2[k] * vi[k];
        }
        float sr = br * 200.0f, si = bi * 200.0f;
        outbuf[nout++] = (int16_t)(sr > 32767 ? 32767 : sr < -32768 ? -32768 : sr);
        outbuf[nout++] = (int16_t)(si > 32767 ? 32767 : si < -32768 ? -32768 : si);
    }
    double mag = sqrt(zr * zr + zi * zi);
    c->zr = zr / mag;
    c->zi = zi / mag;
    /* into the ring; what overwrites unsent samples counts as dropped when the child gets there */
    size_t bytes = (size_t)nout * 2;
    const uint8_t *p = (const uint8_t *)outbuf;
    while (bytes > 0) {
        size_t at = (size_t)(c->wpos % (int64_t)g_ring_len);
        size_t len = bytes < g_ring_len - at ? bytes : g_ring_len - at;
        memcpy(c->ring + at, p, len);
        c->wpos += (int64_t)len;
        p += len;
        bytes -= len;
    }
}

/* ---- scanning ----------------------------------------------------------------------------- */

static int cmp_float(const void *a, const void *b) {
    float x = *(const float *)a, y = *(const float *)b;
    return x < y ? -1 : x > y;
}

static int active_channels(void) {
    int n = 0;
    for (int i = 0; i < MAX_CH; i++) n += g_ch[i].state != CH_FREE;
    return n;
}

static void tune(long freq) {
    g_center = freq;
    out("{\"kr\":\"tune\",\"freq_hz\":%ld,\"t\":%.2f}", freq, now_s());
    g_skip = (int64_t)(g_settle * g_rate);
    g_nacc = 0;
    memset(g_acc, 0, sizeof g_acc);
}

/* The averaged spectrum's peaks: new channels for new sondes, or the next window if none */
static void scan(void) {
    double binhz = (double)g_rate / FFT_N;
    static float avg[FFT_N], sorted[FFT_N];
    int nu = 0;
    for (int k = 0; k < FFT_N; k++) {
        int b = (k + FFT_N / 2) % FFT_N;  /* index 0: -rate/2 */
        avg[k] = (float)(g_acc[b] / g_nacc);
        double f = (k - FFT_N / 2) * binhz;
        if (fabs(f) <= g_usable && fabs(f) > 1.5 * binhz) sorted[nu++] = avg[k];
    }
    g_nacc = 0;
    memset(g_acc, 0, sizeof g_acc);
    /* main() keeps --usable to some bins; were there none, the scan would still be told, and the
     * window left, rather than kr-sonde stay on its first for good, saying nothing */
    float noise = 0;
    if (nu > 0) {
        qsort(sorted, (size_t)nu, sizeof(float), cmp_float);
        noise = sorted[nu / 2];
    }
    float thres = noise * (float)pow(10.0, g_snr / 10.0);

    struct { double off; float pow; } peaks[64];
    int np = 0;
    /* A noise floor of 0 (a constant input: a stalled dongle, a synthetic recording) is no
     * spectrum: no peaks, so no snr of inf (not JSON) and no channels at quantization noise. The
     * test is made before any division, as -ffast-math assumes finite results. */
    int usable = nu > 0 && noise > 0;
    for (int k = 4; k < FFT_N - 4 && np < 64 && usable; k++) {
        double f = (k - FFT_N / 2) * binhz;
        if (fabs(f) > g_usable || fabs(f) <= 1.5 * binhz || avg[k] < thres) continue;
        int is_max = 1;
        for (int d = -4; d <= 4; d++) {
            if (d != 0 && (avg[k + d] > avg[k] || (avg[k + d] == avg[k] && d < 0))) is_max = 0;
        }
        if (!is_max) continue;
        /* The signal's centre: the power-weighted mean over +-10 bins (+-11.7 kHz at 2.4 MS/s),
         * of the bins 3 dB or more over the noise. A wide FSK sonde (M10, M20: 9600 Bd) shows two
         * lobes, and its strongest bin is one of them, kHz off the carrier. */
        double wsum = 0, fsum = 0;
        for (int d = -10; d <= 10; d++) {
            if (k + d < 0 || k + d >= FFT_N) continue;
            double p = avg[k + d] - noise;
            if (avg[k + d] >= 2 * noise) {
                wsum += p;
                fsum += p * (k + d - FFT_N / 2) * binhz;
            }
        }
        double off = wsum > 0 ? fsum / wsum : f;
        off = round(off / 500.0) * 500.0;
        peaks[np].off = off;
        peaks[np].pow = avg[k];
        np++;
    }
    /* strongest first */
    for (int i = 1; i < np; i++) {
        for (int j = i; j > 0 && peaks[j].pow > peaks[j - 1].pow; j--) {
            double o = peaks[j].off; float p = peaks[j].pow;
            peaks[j] = peaks[j - 1];
            peaks[j - 1].off = o;
            peaks[j - 1].pow = p;
        }
    }
    char list[2048];
    size_t used = 0;
    int listed = 0, started = 0;
    list[0] = '\0';
    for (int i = 0; i < np; i++) {
        long freq = g_center + (long)llround(peaks[i].off);
        double snr = 10.0 * log10(peaks[i].pow / noise);
        int skip = 0;
        for (int j = 0; j < i; j++) skip |= fabs(peaks[j].off - peaks[i].off) < 15000;  /* the same signal */
        if (skip) continue;
        for (int j = 0; j < g_nnever; j++) skip |= labs(g_never[j] - freq) < 10000;
        if (skip) continue;
        if (listed < 16 && used < sizeof list - 64) {
            used += (size_t)snprintf(list + used, sizeof list - used, "%s{\"freq_hz\":%ld,\"snr_db\":%.1f}",
                                     listed ? "," : "", freq, snr);
            listed++;
        }
        for (int j = 0; j < MAX_CH; j++) skip |= g_ch[j].state != CH_FREE && labs(g_ch[j].freq - freq) < 15000;
        if (skip || blocked(freq) || active_channels() >= g_maxch) continue;
        chan_t *c = new_channel(peaks[i].off, snr);
        if (c == NULL) continue;
        c->start_pos = c->wpos;
        if (start_detect(c) < 0) {
            c->state = CH_FREE;
            out("{\"kr\":\"error\",\"message\":\"cannot start dft_detect: %s\"}", strerror(errno));
            continue;
        }
        started++;
    }
    out("{\"kr\":\"scan\",\"window_hz\":%ld,\"noise_db\":%.1f,\"peaks\":[%s],\"detecting\":%d,\"channels\":%d,\"t\":%.2f}",
        g_center, 10.0 * log10(noise > 0 ? noise : 1e-20), list, started, active_channels(), now_s());
    if (active_channels() == 0 && g_nwin > 1) {
        g_win = (g_win + 1) % g_nwin;
        tune(g_windows[g_win]);
    }
}

/* One block of samples: the spectrum, every channel, the timers */
static void process_block(const uint8_t *buf) {
    if (g_skip > 0) {
        g_skip -= g_block;
        g_t += g_block;
        return;
    }
    for (int i = 0; i < g_block; i++) {
        g_in_re[i] = buf[2 * i] - 127.5f;
        g_in_im[i] = buf[2 * i + 1] - 127.5f;
    }
    if (g_block >= FFT_N) {
        for (int i = 0; i < FFT_N; i++) {
            g_fre[i] = g_in_re[i] * g_hann[i];
            g_fim[i] = g_in_im[i] * g_hann[i];
        }
        fft(g_fre, g_fim);
        for (int i = 0; i < FFT_N; i++) g_acc[i] += (double)g_fre[i] * g_fre[i] + (double)g_fim[i] * g_fim[i];
        g_nacc++;
    }
    for (int i = 0; i < MAX_CH; i++) {
        if (g_ch[i].state != CH_FREE) channel_block(&g_ch[i]);
    }
    g_t += g_block;
    for (int i = 0; i < MAX_CH; i++) {
        chan_t *c = &g_ch[i];
        /* a decoder that has given no frame yet gets --first-frame seconds, then --timeout */
        double limit = c->frames == 0 && g_first < g_timeout ? g_first : g_timeout;
        if (c->state == CH_DECODE && g_t - c->last_frame > (int64_t)(limit * g_rate)) {
            char why[64];
            snprintf(why, sizeof why, "no frame for %.0f s", limit);
            free_channel(c, why);
        } else if (c->state == CH_DETECT && g_t - c->started > (int64_t)((g_detect + 5) * g_rate)) {
            stop_child(c);  /* dft_detect should have ended by itself */
            block_freq(c->freq);
            c->state = CH_FREE;
        }
    }
    if (g_nacc >= (int)(g_dwell * 100)) scan();
}

/* ---- main --------------------------------------------------------------------------------- */

static void on_signal(int sig) { (void)sig; g_stop = 1; }

/*
 * Option values: each read whole, or kr-sonde says which is not and exits with status 2, so that
 * --check names a typo on the card ("--max-channels two", "--timeout 2m") instead of taking 0, or
 * the number before the typo, for it.
 */
static void bad_value(const char *opt, const char *v, const char *what) __attribute__((noreturn));
static void bad_value(const char *opt, const char *v, const char *what) {
    fprintf(stderr, "kr-sonde: %s \"%s\": %s (kr-sonde --help lists the options)\n", opt, v, what);
    exit(2);
}

/* A decimal number, digits and its sign, point and exponent only: strtod also takes "inf", "nan"
 * and hex, and with -ffast-math (this file's build) isfinite() cannot be relied on to say no */
static int decimal(const char *s, const char *end) {
    return end > s && strspn(s, "0123456789+-.eE") >= (size_t)(end - s);
}

/* A number from lo to hi, the whole of v; integer: a whole one */
static double parse_num(const char *opt, const char *v, double lo, double hi, int integer) {
    char *end;
    errno = 0;
    double x = strtod(v, &end);
    if (!decimal(v, end) || *end != '\0' || errno == ERANGE || (integer && x != floor(x)))
        bad_value(opt, v, integer ? "not a whole number" : "not a number");
    if (x < lo || x > hi) {
        char why[96];
        snprintf(why, sizeof why, "out of range: from %g to %g", lo, hi);
        bad_value(opt, v, why);
    }
    return x;
}

/* A frequency, Hz or with k, M or G after it ("404.85M"), over 0 */
static long parse_hz(const char *opt, const char *s) {
    char *end;
    errno = 0;
    double v = strtod(s, &end);
    int ok = decimal(s, end) && errno != ERANGE;
    if (*end == 'k' || *end == 'K') v *= 1e3, end++;
    else if (*end == 'M' || *end == 'm') v *= 1e6, end++;
    else if (*end == 'G' || *end == 'g') v *= 1e9, end++;
    if (!ok || *end != '\0' || v < 1 || v > 1e11) bad_value(opt, s, "not a frequency (Hz, or with k, M or G)");
    return (long)llround(v);
}

/* Frequencies, a comma between each: at least one, at most max */
static int parse_list(const char *opt, const char *s, long *outv, int max) {
    int n = 0;
    char *copy = strdup(s), *save = NULL;
    for (char *tok = strtok_r(copy, ",", &save); tok; tok = strtok_r(NULL, ",", &save)) {
        if (n == max) {
            char why[64];
            snprintf(why, sizeof why, "more than %d frequencies", max);
            bad_value(opt, s, why);
        }
        outv[n++] = parse_hz(opt, tok);
    }
    free(copy);
    if (n == 0) bad_value(opt, s, "no frequency");
    return n;
}

static void usage(void) {
    fprintf(stderr,
            "usage: kr-sonde [options] < iq.cu8\n"
            "  --bin DIR          where lib<decoder>.so are (default .)\n"
            "  --rate HZ          input sample rate, a multiple of 240 kHz (default 2400000)\n"
            "  --windows F,F...   the windows' centres, Hz or with k/M (default: --center alone)\n"
            "  --center F         where the dongle is tuned now (default: the first window)\n"
            "  --snr DB           peak threshold over the median, 0 to 60 (default 10)\n"
            "  --never F,F...     never scanned, besides 403.2M (the RTL's spur), which always is\n"
            "  --usable HZ        usable half width of a window, Hz or with k/M, at most rate/2\n"
            "                     (default 950000)\n"
            "  --max-channels N   1 to 8 (default 4)   --dwell S (5)   --detect S (5)   --timeout S (120)\n"
            "  --first-frame S    a decoder's first frame at the latest (30), then --timeout\n"
            "  --block S          a frequency left alone after nothing was decoded there (60; doubling\n"
            "                     each time again, to 8 x)   --settle S after a retune (0.6)\n"
            "  --channel F:TYPE   a channel from the start, no scan or detection (RS41, DFM, M10,\n"
            "                     M20, IMET4, IMET54, MTS01; TYPE:inv for an inverted signal),\n"
            "                     F within --usable of every window and of --center\n"
            "  --nodrop           wait for slow decoders instead of dropping (recordings), but\n"
            "                     let one go that took nothing for --stall S of wall time (10)\n"
            "  --check            check the options and the programs, and exit: 0 if all is well,\n"
            "                     else 2 and why on stderr (2 is always such an error); --help,\n"
            "                     -h and a second --check, which end a run at once, are errors\n"
            "  -v                 log to stderr\n");
}

int main(int argc, char **argv) {
    struct { long freq; const sonde_t *s; int invert; const char *spec; } pre[MAX_CH];
    int npre = 0;
    g_never[g_nnever++] = 403200000;  /* the RTL's spur: 14 x its 28.8 MHz crystal, always */
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *v = i + 1 < argc ? argv[i + 1] : NULL;
#define NEXT (v ? (i++, v) : (fprintf(stderr, "kr-sonde: %s needs a value (kr-sonde --help lists the options)\n", a), exit(2), ""))
        if (!strcmp(a, "--bin")) g_bin = NEXT;
        else if (!strcmp(a, "--rate")) g_rate = parse_hz(a, NEXT);
        else if (!strcmp(a, "--windows")) g_nwin = parse_list(a, NEXT, g_windows, MAX_WIN);
        else if (!strcmp(a, "--center")) g_center = parse_hz(a, NEXT);
        else if (!strcmp(a, "--snr")) g_snr = parse_num(a, NEXT, 0, 60, 0);
        else if (!strcmp(a, "--never")) g_nnever += parse_list(a, NEXT, g_never + g_nnever, MAX_NEVER - g_nnever);
        else if (!strcmp(a, "--usable")) g_usable = parse_hz(a, NEXT);  /* its range once the rate is known */
        else if (!strcmp(a, "--max-channels")) g_maxch = (int)parse_num(a, NEXT, 1, MAX_CH, 1);
        else if (!strcmp(a, "--dwell")) g_dwell = parse_num(a, NEXT, 0.1, 3600, 0);
        else if (!strcmp(a, "--detect")) g_detect = parse_num(a, NEXT, 0.5, 600, 0);
        else if (!strcmp(a, "--timeout")) g_timeout = parse_num(a, NEXT, 1, 86400, 0);
        else if (!strcmp(a, "--first-frame")) g_first = parse_num(a, NEXT, 1, 86400, 0);
        else if (!strcmp(a, "--block")) g_block_s = parse_num(a, NEXT, 0, 86400, 0);
        else if (!strcmp(a, "--settle")) g_settle = parse_num(a, NEXT, 0, 60, 0);
        else if (!strcmp(a, "--nodrop")) g_nodrop = 1;
        else if (!strcmp(a, "--stall")) g_stall = parse_num(a, NEXT, 0.1, 3600, 0);
        else if (!strcmp(a, "-v")) g_verbose = 1;
        else if (!strcmp(a, "--check")) {
            /* A second one is the card's (the app puts its own first): a run given it would only
             * check, and exit 0 at once, every time it is started */
            if (g_check) {
                fprintf(stderr, "kr-sonde: --check is not an option to run kr-sonde with: it only checks the options, and exits\n");
                return 2;
            }
            g_check = 1;
        } else if (!strcmp(a, "--channel")) {
            const char *spec = NEXT;
            const char *colon = strchr(spec, ':');
            char t[32] = "";
            int inv = 0;
            const sonde_t *s = NULL;
            /* TYPE or TYPE:inv, whole: one too long for t is no type, not its first characters */
            if (colon && colon - spec < 32 && snprintf(t, sizeof t, "%s", colon + 1) < (int)sizeof t) {
                size_t n = strlen(t);
                if (n > 4 && strcmp(t + n - 4, ":inv") == 0) {
                    t[n - 4] = '\0';
                    inv = 1;
                }
                s = sonde_named(t);
            }
            if (s == NULL || npre == MAX_CH) {
                fprintf(stderr, "kr-sonde: --channel %s: not FREQ:TYPE of a type kr-sonde decodes, or too many\n", spec);
                return 2;
            }
            char f[32];
            snprintf(f, sizeof f, "%.*s", (int)(colon - spec), spec);
            pre[npre].freq = parse_hz(a, f);
            pre[npre].s = s;
            pre[npre].invert = inv;
            pre[npre].spec = spec;
            npre++;
        } else if (!strcmp(a, "--help") || !strcmp(a, "-h")) {
            /* Asked by --check (the app's, before it opens the dongle): an option of the card's,
             * with which every run would print this and exit 0 at once, read nothing, and be
             * started again for ever. Not one to run kr-sonde with, then: status 2, saying so */
            if (g_check) {
                fprintf(stderr, "kr-sonde: %s lists kr-sonde's options; it is not one to run it with\n", a);
                return 2;
            }
            usage();
            return 0;
        } else {
            /* one line, which the app shows as why kr-sonde exited */
            fprintf(stderr, "kr-sonde: unknown option %s (kr-sonde --help lists the options)\n", a);
            return 2;
        }
    }
    if (g_rate <= 0 || g_rate % STAGE1_RATE != 0) {
        fprintf(stderr, "kr-sonde: the rate must be a multiple of %d Hz\n", STAGE1_RATE);
        return 2;
    }
    /* The usable half width: some bins of the scan's FFT (a value meant as kHz, "--usable 950",
     * would leave none, and kr-sonde would never scan nor leave its first window), and no more
     * than the window holds */
    {
        long lo = (long)ceil(16.0 * (double)g_rate / FFT_N), hi = g_rate / 2;
        if (g_usable < lo || g_usable > hi) {
            fprintf(stderr, "kr-sonde: --usable %ld: the usable half width of a window must be from %ld to %ld Hz at %ld S/s (kr-sonde --help lists the options)\n",
                    g_usable, lo, hi, g_rate);
            return 2;
        }
    }
    if (g_nwin == 0 && g_center == 0 && npre == 0) {
        fprintf(stderr, "kr-sonde: no --windows, --center or --channel (kr-sonde --help lists the options)\n");
        return 2;
    }
    if (g_center == 0) g_center = g_nwin > 0 ? g_windows[0] : pre[0].freq;
    for (int i = 0; i < g_nwin; i++) if (g_windows[i] == g_center) g_win = i;
    /* A --channel inside the usable half width of every window, and of --center: its mixer is
     * periodic in the rate, so one further out would decode a signal at another frequency (F
     * less a multiple of the rate) and say it was at F, and the scan would decode the real one a
     * second time. Every window, not only this run's: kr-sonde moves on to the others, and the
     * app starts it again on whichever window the dongle is on, with the same options. Its 16 kHz
     * passband inside the rate's half too, should --usable be up to that half */
    for (int i = 0; i < npre; i++) {
        long half = g_usable < g_rate / 2 - 16000 ? g_usable : g_rate / 2 - 16000;
        for (int w = -1; w < g_nwin; w++) {
            long c = w < 0 ? g_center : g_windows[w];
            if (labs(pre[i].freq - c) > half) {
                fprintf(stderr, "kr-sonde: --channel %s: %ld Hz from the window at %ld Hz, outside its usable half width of %ld Hz; a channel must be inside every window (kr-sonde --help lists the options)\n",
                        pre[i].spec, labs(pre[i].freq - c), c, half);
                return 2;
            }
        }
    }

    /* Every program it may run, there and executable: else it says which, and ends */
    {
        const char *names[1 + NSONDES];
        size_t nn = 0;
        names[nn++] = "dft_detect";
        for (size_t i = 0; i < NSONDES; i++) {
            int seen = 0;
            for (size_t j = 0; j < nn; j++) seen |= strcmp(names[j], SONDES[i].decoder) == 0;
            if (!seen) names[nn++] = SONDES[i].decoder;
        }
        for (size_t i = 0; i < nn; i++) {
            char exe[512];
            exe_path(exe, sizeof exe, names[i]);
            if (access(exe, X_OK) != 0) {
                int e = errno;
                out("{\"kr\":\"error\",\"message\":\"%s is missing or cannot be run: %s\"}", exe, strerror(e));
                fprintf(stderr, "kr-sonde: %s is missing or cannot be run (%s)\n", exe, strerror(e));
                return 2;
            }
        }
    }
    if (g_check) return 0;  /* the options and the programs are good */

    signal(SIGPIPE, SIG_IGN);
    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);
    setvbuf(stdout, NULL, _IOLBF, 0);
    g_devnull = open("/dev/null", O_WRONLY | O_CLOEXEC);

    g_d1 = (int)(g_rate / STAGE1_RATE);
    g_d2 = STAGE1_RATE / OUT_RATE;
    /* stage 1: pass +-16 kHz, stop where aliases of stage 2's input would land inside +-32 kHz;
     * stage 2: pass +-16 kHz, stop from 32 kHz, so nothing folds into the decoders' band */
    g_h1 = design((double)g_rate, 16000, STAGE1_RATE - 32000, 70, &g_n1);
    g_h2 = design(STAGE1_RATE, 16000, 32000, 70, &g_n2);
    g_block = (int)(g_rate / 100);
    g_in_re = malloc(sizeof(float) * (size_t)g_block);
    g_in_im = malloc(sizeof(float) * (size_t)g_block);
    g_ring_len = (size_t)HISTORY_S * OUT_RATE * 4;
    for (int i = 0; i < MAX_CH; i++) {
        g_ch[i].h1r = calloc(2 * (size_t)g_n1, sizeof(float));
        g_ch[i].h1i = calloc(2 * (size_t)g_n1, sizeof(float));
        g_ch[i].h2r = calloc(2 * (size_t)g_n2, sizeof(float));
        g_ch[i].h2i = calloc(2 * (size_t)g_n2, sizeof(float));
        g_ch[i].ring = malloc(g_ring_len);
        if (!g_ch[i].h1r || !g_ch[i].h1i || !g_ch[i].h2r || !g_ch[i].h2i || !g_ch[i].ring) {
            fprintf(stderr, "kr-sonde: out of memory\n");
            return 1;
        }
    }
    fft_init();

    char wl[512], nl[512];
    size_t used = 0;
    wl[0] = nl[0] = '\0';
    for (int i = 0; i < g_nwin; i++) used += (size_t)snprintf(wl + used, sizeof wl - used, "%s%ld", i ? "," : "", g_windows[i]);
    used = 0;
    for (int i = 0; i < g_nnever; i++) used += (size_t)snprintf(nl + used, sizeof nl - used, "%s%ld", i ? "," : "", g_never[i]);
    out("{\"kr\":\"start\",\"rate\":%ld,\"window_hz\":%ld,\"windows\":[%s],\"usable_hz\":%ld,\"never\":[%s],\"first_frame_s\":%.0f,\"stage_taps\":[%d,%d]}",
        g_rate, g_center, wl, g_usable, nl, g_first, g_n1, g_n2);

    for (int i = 0; i < npre; i++) {
        chan_t *c = new_channel((double)(pre[i].freq - g_center), 0);
        if (c == NULL || start_decoder(c, pre[i].s, pre[i].invert) < 0) {
            out("{\"kr\":\"error\",\"message\":\"cannot start %s\"}", pre[i].s->decoder);
            return 1;
        }
        c->start_pos = 0;
        out("{\"kr\":\"detect\",\"freq_hz\":%ld,\"type\":\"%s\",\"decoder\":\"%s\",\"given\":true,\"t\":0.00}", c->freq, c->type, c->decoder);
    }

    size_t block_bytes = (size_t)g_block * 2;
    uint8_t *buf = malloc(block_bytes);
    size_t have = 0;
    int eof = 0;
    int64_t out_per_block = (int64_t)(g_block / (g_d1 * g_d2)) * 4;
    struct pollfd fds[1 + 2 * MAX_CH];
    int idx[1 + 2 * MAX_CH];
    double eof_wait = 0;
    while (!g_stop) {
        int can_read = !eof;
        if (can_read && g_nodrop) {
            /* Wait for a slow child, which holds the input; but a child that has taken nothing for
             * --stall s of wall time has stopped reading, and is let go: the input, counted in
             * samples, would never move on again, nor the child's timeouts with it */
            double wall = wall_s();
            for (int i = 0; i < MAX_CH; i++) {
                chan_t *c = &g_ch[i];
                if (c->state == CH_FREE || c->in_w < 0 || c->wpos + out_per_block - c->rpos <= (int64_t)g_ring_len) continue;
                if (wall - c->last_fed <= g_stall) {
                    can_read = 0;
                    continue;
                }
                logv("%s on %ld Hz took no samples for %.0f s", c->state == CH_DECODE ? c->decoder : "dft_detect", c->freq, g_stall);
                if (c->state == CH_DECODE) {
                    free_channel(c, "the decoder stopped reading");
                } else {
                    stop_child(c);
                    block_freq(c->freq);
                    c->state = CH_FREE;
                }
            }
        }
        int n = 0;
        if (can_read) {
            fds[n].fd = 0;
            fds[n].events = POLLIN;
            idx[n++] = -1;
        }
        for (int i = 0; i < MAX_CH; i++) {
            chan_t *c = &g_ch[i];
            if (c->state == CH_FREE) continue;
            if (c->in_w >= 0 && c->rpos < c->wpos) {
                fds[n].fd = c->in_w;
                fds[n].events = POLLOUT;
                idx[n++] = i;
            }
            if (c->out_r >= 0) {
                fds[n].fd = c->out_r;
                fds[n].events = POLLIN;
                idx[n++] = i;
            }
        }
        if (n == 0) {
            if (eof) break;
            usleep(10 * 1000);
            continue;
        }
        int r = poll(fds, (nfds_t)n, 200);
        if (r < 0 && errno != EINTR) break;
        for (int k = 0; k < n && r > 0; k++) {
            if (!fds[k].revents) continue;
            if (idx[k] < 0) {
                ssize_t got = read(0, buf + have, block_bytes - have);
                if (got < 0 && (errno == EINTR || errno == EAGAIN)) continue;
                if (got <= 0) {
                    eof = 1;
                    continue;
                }
                have += (size_t)got;
                if (have == block_bytes) {
                    process_block(buf);
                    have = 0;
                }
                continue;
            }
            chan_t *c = &g_ch[idx[k]];
            if (c->state == CH_FREE) continue;
            if (fds[k].fd == c->out_r && (fds[k].revents & (POLLIN | POLLHUP | POLLERR))) read_child(c);
            else if (fds[k].fd == c->in_w && (fds[k].revents & (POLLOUT | POLLERR | POLLHUP))) write_child(c);
        }
        if (eof) {
            /* the end of the input: each child gets what is left, then EOF, and ends by itself */
            int busy = 0;
            for (int i = 0; i < MAX_CH; i++) {
                chan_t *c = &g_ch[i];
                if (c->state == CH_FREE) continue;
                busy = 1;
                if (c->in_w >= 0 && c->rpos >= c->wpos) {
                    close(c->in_w);
                    c->in_w = -1;
                }
            }
            if (!busy) break;
            struct timespec ts;
            clock_gettime(CLOCK_MONOTONIC, &ts);
            double nowm = ts.tv_sec + ts.tv_nsec / 1e9;
            if (eof_wait == 0) eof_wait = nowm;
            else if (nowm - eof_wait > 30) break;
        }
    }
    for (int i = 0; i < MAX_CH; i++) {
        if (g_ch[i].state != CH_FREE) free_channel(&g_ch[i], NULL);
    }
    out("{\"kr\":\"end\",\"frames\":%lld,\"t\":%.2f}", g_frames_total, now_s());
    return 0;
}
