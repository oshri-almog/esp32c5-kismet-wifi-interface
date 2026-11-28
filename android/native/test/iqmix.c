/*
 * iqmix: builds a test recording for the app's radiosonde front end (kr-sonde) or any other
 * decoder of 8-bit I/Q: sources placed at known offsets in one wideband stream, with Gaussian
 * noise, written as 8-bit unsigned I/Q (cu8, as rtl_sdr writes it) to stdout. Nothing is sent
 * anywhere but stdout.
 *
 *   iqmix [-r RATE] [-n SIGMA] [-l LOOPS] [-g GAP_S] [-p PRE_S] [-t MAX_S] [-s SEED] SOURCE...
 *
 *   RATE    the output's sample rate (2400000); each source's rate must divide it
 *   SIGMA   the noise, in counts of the 8-bit samples, on I and on Q (4)
 *   LOOPS   each source is played this many times, back to back (1): a decoder that needs a
 *           while to find a signal then still sees every frame once
 *   GAP_S   seconds of noise alone after each play of a source (0), so that each play
 *           starts as a recording does, for a decoder that resyncs
 *   PRE_S   seconds of noise alone ahead of the sources (0)
 *   MAX_S   at most this many seconds of each source (all)
 *
 *   SOURCE  KIND:FILE:OFFSET_HZ[:AMP[:DEV_HZ]]
 *           AMP is the source's RMS in counts (20). KIND is one of
 *             cf32@SR   interleaved float32 I/Q at SR S/s (radiosonde_auto_rx's samples)
 *             cu8@SR    interleaved 8-bit unsigned I/Q at SR S/s
 *             wav       a WAV file: two channels are I/Q (8 or 16 bit); one channel is FM audio,
 *                       FM-modulated again with DEV_HZ deviation (2400; negative inverts it)
 *             tone      a carrier (FILE empty)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    float *re, *im;   /* at the source's rate */
    long n;           /* samples */
    long rate;
    int L;            /* interpolation factor */
    double off, amp;
    int tone;
    /* the interpolator's state */
    double zr, zi, rr, ri;
} source_t;

static double bessel_i0(double x) {
    double s = 1.0, t = 1.0;
    for (int k = 1; k < 60; k++) {
        t *= (x / (2.0 * k)) * (x / (2.0 * k));
        s += t;
        if (t < 1e-12 * s) break;
    }
    return s;
}

/* Kaiser lowpass at rate fs, pass to pass_hz, stop from stop_hz, 60 dB; DC gain = gain */
static float *design(double fs, double pass_hz, double stop_hz, double gain, int *ntaps) {
    double atten = 60, df = (stop_hz - pass_hz) / fs;
    int n = (int)ceil((atten - 8.0) / (2.285 * 2.0 * M_PI * df)) + 1;
    double beta = 0.1102 * (atten - 8.7), fc = (pass_hz + stop_hz) / 2.0 / fs, m = (n - 1) / 2.0, sum = 0;
    float *h = calloc((size_t)n, sizeof(float));
    for (int k = 0; k < n; k++) {
        double x = k - m;
        double sinc = x == 0 ? 2 * fc : sin(2 * M_PI * fc * x) / (M_PI * x);
        double r = 2.0 * k / (n - 1) - 1.0;
        h[k] = (float)(sinc * bessel_i0(beta * sqrt(1 - r * r)) / bessel_i0(beta));
        sum += h[k];
    }
    for (int k = 0; k < n; k++) h[k] = (float)(h[k] * gain / sum);
    *ntaps = n;
    return h;
}

static uint32_t rng = 2400;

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

static void *read_all(const char *path, long *len) {
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        perror(path);
        exit(1);
    }
    fseek(f, 0, SEEK_END);
    *len = ftell(f);
    fseek(f, 0, SEEK_SET);
    void *buf = malloc((size_t)*len);
    if (buf == NULL || fread(buf, 1, (size_t)*len, f) != (size_t)*len) {
        fprintf(stderr, "iqmix: cannot read %s\n", path);
        exit(1);
    }
    fclose(f);
    return buf;
}

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

/* A WAV file as I/Q: two channels as they are, one channel (FM audio) modulated again */
static void load_wav(source_t *s, const char *path, double dev, double max_s) {
    long len;
    uint8_t *b = read_all(path, &len);
    if (len < 12 || memcmp(b, "RIFF", 4) || memcmp(b + 8, "WAVE", 4)) {
        fprintf(stderr, "iqmix: %s is not a WAV file\n", path);
        exit(1);
    }
    int channels = 0, bits = 0;
    long rate = 0, at = 12;
    const uint8_t *data = NULL;
    long dlen = 0;
    while (at + 8 <= len) {
        uint32_t clen = le32(b + at + 4);
        if (!memcmp(b + at, "fmt ", 4)) {
            channels = le16(b + at + 10);
            rate = (long)le32(b + at + 12);
            bits = le16(b + at + 22);
        } else if (!memcmp(b + at, "data", 4)) {
            data = b + at + 8;
            dlen = (long)clen;
            if (dlen > len - at - 8) dlen = len - at - 8;
            break;
        }
        at += 8 + (long)clen + (clen & 1);
    }
    if (data == NULL || (bits != 8 && bits != 16) || (channels != 1 && channels != 2)) {
        fprintf(stderr, "iqmix: %s: unsupported WAV (%d channels, %d bits)\n", path, channels, bits);
        exit(1);
    }
    long frames = dlen / (bits / 8) / channels;
    if (max_s > 0 && frames > (long)(max_s * rate)) frames = (long)(max_s * rate);
    s->rate = rate;
    s->n = frames;
    s->re = malloc(sizeof(float) * (size_t)frames);
    s->im = malloc(sizeof(float) * (size_t)frames);
    float *a = malloc(sizeof(float) * (size_t)frames * (size_t)channels);
    for (long i = 0; i < frames * channels; i++)
        a[i] = bits == 8 ? (data[i] - 128.0f) / 128.0f : (int16_t)le16(data + 2 * i) / 32768.0f;
    if (channels == 2) {
        for (long i = 0; i < frames; i++) {
            s->re[i] = a[2 * i];
            s->im[i] = a[2 * i + 1];
        }
    } else {
        /* FM audio: without its DC, scaled by its RMS (a sonde's FSK audio is near square, so
         * its RMS is its level; a spike barely moves it), then modulated: DEV_HZ at that level */
        double mean = 0, sq = 0;
        for (long i = 0; i < frames; i++) mean += a[i];
        mean /= frames > 0 ? frames : 1;
        for (long i = 0; i < frames; i++) {
            a[i] -= (float)mean;
            sq += (double)a[i] * a[i];
        }
        double level = sqrt(sq / (frames > 0 ? frames : 1));
        if (level <= 0) level = 1;
        double ph = 0;
        for (long i = 0; i < frames; i++) {
            double x = a[i] / level;
            if (x > 3) x = 3;  /* a click is not a deviation */
            if (x < -3) x = -3;
            ph += 2 * M_PI * dev * x / rate;
            if (ph > M_PI) ph -= 2 * M_PI;
            if (ph < -M_PI) ph += 2 * M_PI;
            s->re[i] = (float)cos(ph);
            s->im[i] = (float)sin(ph);
        }
    }
    free(a);
    free(b);
}

static void load_raw(source_t *s, const char *kind, const char *path, double max_s) {
    long len;
    void *b = read_all(path, &len);
    s->rate = atol(strchr(kind, '@') + 1);
    int f32 = !strncmp(kind, "cf32", 4);
    long n = f32 ? len / 8 : len / 2;
    if (max_s > 0 && n > (long)(max_s * s->rate)) n = (long)(max_s * s->rate);
    s->n = n;
    s->re = malloc(sizeof(float) * (size_t)n);
    s->im = malloc(sizeof(float) * (size_t)n);
    for (long i = 0; i < n; i++) {
        if (f32) {
            s->re[i] = ((float *)b)[2 * i];
            s->im[i] = ((float *)b)[2 * i + 1];
        } else {
            s->re[i] = (((uint8_t *)b)[2 * i] - 127.5f) / 127.5f;
            s->im[i] = (((uint8_t *)b)[2 * i + 1] - 127.5f) / 127.5f;
        }
    }
    free(b);
}

int main(int argc, char **argv) {
    long rate = 2400000;
    double sigma = 4, pre = 0, max_s = 0, gap = 0;
    int loops = 1;
    source_t src[16];
    int ns = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-r") && i + 1 < argc) rate = atol(argv[++i]);
        else if (!strcmp(argv[i], "-n") && i + 1 < argc) sigma = atof(argv[++i]);
        else if (!strcmp(argv[i], "-l") && i + 1 < argc) loops = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-p") && i + 1 < argc) pre = atof(argv[++i]);
        else if (!strcmp(argv[i], "-g") && i + 1 < argc) gap = atof(argv[++i]);
        else if (!strcmp(argv[i], "-t") && i + 1 < argc) max_s = atof(argv[++i]);
        else if (!strcmp(argv[i], "-s") && i + 1 < argc) rng = (uint32_t)atol(argv[++i]);
        else if (ns < 16) {
            char *spec = strdup(argv[i]);
            char *f[5] = {0};
            int nf = 0;
            for (char *p = spec; nf < 5; nf++) {
                f[nf] = p;
                p = strchr(p, ':');
                if (p == NULL) { nf++; break; }
                *p++ = '\0';
            }
            if (nf < 3) {
                fprintf(stderr, "iqmix: a source is KIND:FILE:OFFSET_HZ[:AMP[:DEV_HZ]]\n");
                return 2;
            }
            source_t *s = &src[ns++];
            memset(s, 0, sizeof *s);
            s->off = atof(f[2]);
            s->amp = nf > 3 && *f[3] ? atof(f[3]) : 20;
            double dev = nf > 4 && *f[4] ? atof(f[4]) : 2400;
            if (!strcmp(f[0], "wav")) load_wav(s, f[1], dev, max_s);
            else if (!strncmp(f[0], "cf32@", 5) || !strncmp(f[0], "cu8@", 4)) load_raw(s, f[0], f[1], max_s);
            else if (!strcmp(f[0], "tone")) s->tone = 1;
            else {
                fprintf(stderr, "iqmix: unknown kind %s\n", f[0]);
                return 2;
            }
            if (!s->tone) {
                if (s->rate <= 0 || rate % s->rate != 0) {
                    fprintf(stderr, "iqmix: %s: %ld S/s does not divide %ld\n", f[1], s->rate, rate);
                    return 2;
                }
                /* the source at the given RMS */
                double p = 0;
                for (long k = 0; k < s->n; k++) p += (double)s->re[k] * s->re[k] + (double)s->im[k] * s->im[k];
                double rms = sqrt(p / (s->n > 0 ? s->n : 1));
                for (long k = 0; k < s->n; k++) {
                    s->re[k] = (float)(s->re[k] * s->amp / rms);
                    s->im[k] = (float)(s->im[k] * s->amp / rms);
                }
                s->L = (int)(rate / s->rate);
            }
            s->zr = 1;
            s->zi = 0;
            s->rr = cos(2 * M_PI * s->off / rate);
            s->ri = sin(2 * M_PI * s->off / rate);
        }
    }
    if (ns == 0) {
        fprintf(stderr, "usage: iqmix [-r RATE] [-n SIGMA] [-l LOOPS] [-g GAP_S] [-p PRE_S] [-t MAX_S] KIND:FILE:OFFSET_HZ[:AMP[:DEV_HZ]]...\n");
        return 2;
    }
    /* one interpolator for each distinct factor; each source's samples loop LOOPS times */
    float *h[16] = {0};
    int nt[16] = {0};
    long total = 0;
    for (int i = 0; i < ns; i++) {
        if (src[i].tone) continue;
        double sr = (double)src[i].rate;
        h[i] = design((double)rate, 0.4 * sr, 0.6 * sr, src[i].L, &nt[i]);
        long len = (src[i].n * src[i].L + (long)(gap * rate)) * loops;
        if (len > total) total = len;
    }
    if (total == 0) total = (long)((max_s > 0 ? max_s : 10) * rate) * loops;
    long pre_n = (long)(pre * rate);
    total += pre_n;
    enum { BLK = 65536 };
    static float acc_re[BLK], acc_im[BLK];
    static uint8_t outb[2 * BLK];
    for (long t0 = 0; t0 < total; t0 += BLK) {
        int n = (int)(total - t0 < BLK ? total - t0 : BLK);
        memset(acc_re, 0, sizeof(float) * (size_t)n);
        memset(acc_im, 0, sizeof(float) * (size_t)n);
        for (int i = 0; i < ns; i++) {
            source_t *s = &src[i];
            for (int j = 0; j < n; j++) {
                long t = t0 + j - pre_n;
                double vr = 0, vi = 0;
                if (t >= 0) {
                    if (s->tone) {
                        vr = s->amp;
                    } else {
                        long play = s->n * s->L, period = play + (long)(gap * rate);
                        long u = t % period;  /* the output sample within one play */
                        if (t < period * loops && u < play) {
                            long base = u / s->L;
                            int phase = (int)(u % s->L);
                            for (int k = phase, m = 0; k < nt[i]; k += s->L, m++) {
                                long x = base - m;
                                if (x < 0) break;
                                vr += h[i][k] * s->re[x];
                                vi += h[i][k] * s->im[x];
                            }
                        }
                    }
                }
                acc_re[j] += (float)(vr * s->zr - vi * s->zi);
                acc_im[j] += (float)(vr * s->zi + vi * s->zr);
                double nzr = s->zr * s->rr - s->zi * s->ri;
                s->zi = s->zr * s->ri + s->zi * s->rr;
                s->zr = nzr;
            }
            double mag = sqrt(s->zr * s->zr + s->zi * s->zi);
            s->zr /= mag;
            s->zi /= mag;
        }
        for (int j = 0; j < n; j++) {
            double i = 127.5 + acc_re[j] + sigma * gauss();
            double q = 127.5 + acc_im[j] + sigma * gauss();
            outb[2 * j] = (uint8_t)(i < 0 ? 0 : i > 255 ? 255 : lround(i));
            outb[2 * j + 1] = (uint8_t)(q < 0 ? 0 : q > 255 ? 255 : lround(q));
        }
        if (fwrite(outb, 1, 2 * (size_t)n, stdout) != 2 * (size_t)n) return 0;  /* the reader left */
    }
    return 0;
}
