/*
 * JAERO's sample recordings (a receiver's USB audio: 16-bit mono at 48 kHz, one Inmarsat Aero
 * channel at a known audio frequency) placed in an RTL dongle's I/Q stream, for kr-aero's tests
 * of its whole path (filter bank, search, demodulators): each recording is made complex (a
 * Hilbert filter), brought from its audio frequency to 0 Hz, upsampled by 32 to 1.536 MS/s and
 * moved to its offset from the stream's centre; white noise under them all, then 8-bit
 * unsigned I/Q on stdout. A recording that ends is silent after its end.
 *
 *   aeromix [-t SECONDS] [-n NOISE] [-l LEVEL] [-s SEED] AUDIO.s16:AUDIO_HZ:OFFSET_HZ[:HALF_BW] ... > OUT.cu8
 *
 *   HALF_BW  keep only +-HALF_BW Hz around AUDIO_HZ (default 12000): a recording of a receiver's
 *            audio may hold a second channel, which must not come along
 *
 *   -t  the stream's length (default: the longest recording's)
 *   -n  the noise's RMS in 8-bit counts (default 4)
 *   -l  each recording's RMS in the stream, counts (default 12)
 *   -s  the noise's seed (default 1)
 *
 * A recording of something received, moved in frequency: nothing is made up here.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define AUDIO_RATE 48000.0
#define UP 32
#define OUT_RATE (AUDIO_RATE * UP)
#define HTAPS 127 /* the Hilbert filter, odd */
#define PTAPS 16  /* the interpolator's taps a phase */
#define LTAPS 255 /* the channel filter at 48 kHz */
#define MAXIN 8

typedef struct {
    FILE *f;
    double audio_hz, offset_hz;
    double hist[HTAPS];  /* the audio, newest last */
    double lp[LTAPS];  /* the channel filter */
    double lp_i[LTAPS], lp_q[LTAPS];  /* its input, newest first */
    double complex_i[PTAPS], complex_q[PTAPS];  /* the baseband at 48 kHz, newest first */
    long long k;  /* audio samples taken */
    double gain;
    int ended;
} Input;

static double hilbert[HTAPS];
static double interp[UP * PTAPS];

static double blackman(double i, double n) { return 0.42 - 0.5 * cos(2 * M_PI * i / (n - 1)) + 0.08 * cos(4 * M_PI * i / (n - 1)); }

static void design(void)
{
    int c = HTAPS / 2;
    for (int i = 0; i < HTAPS; i++) {
        int n = i - c;
        hilbert[i] = (n % 2) ? 2.0 / (M_PI * n) * blackman(i, HTAPS) : 0.0;
    }
    /* a low pass at 15 kHz of the 48 kHz input, at the output rate, unit gain after zero stuffing */
    int len = UP * PTAPS;
    double fc = 15000.0 / OUT_RATE;
    double sum = 0;
    for (int i = 0; i < len; i++) {
        double x = i - (len - 1) / 2.0;
        interp[i] = (x == 0 ? 2 * fc : sin(2 * M_PI * fc * x) / (M_PI * x)) * blackman(i, len);
        sum += interp[i];
    }
    for (int i = 0; i < len; i++) interp[i] *= UP / sum;
}

/* the next audio sample of [in], made complex and brought to 0 Hz, into its history */
static void step(Input *in)
{
    int16_t s = 0;
    if (!in->ended && fread(&s, 2, 1, in->f) != 1) in->ended = 1;
    if (in->ended) s = 0;
    memmove(in->hist, in->hist + 1, (HTAPS - 1) * sizeof(double));
    in->hist[HTAPS - 1] = s;
    double q = 0;
    for (int i = 0; i < HTAPS; i++) q += hilbert[i] * in->hist[HTAPS - 1 - i];
    double re = in->hist[HTAPS - 1 - HTAPS / 2];
    /* the analytic signal re + jq holds the audio's positive frequencies: down by audio_hz */
    double ph = -2 * M_PI * in->audio_hz * (double)in->k / AUDIO_RATE;
    double c = cos(ph), sn = sin(ph);
    memmove(in->complex_i + 1, in->complex_i, (PTAPS - 1) * sizeof(double));
    memmove(in->complex_q + 1, in->complex_q, (PTAPS - 1) * sizeof(double));
    memmove(in->lp_i + 1, in->lp_i, (LTAPS - 1) * sizeof(double));
    memmove(in->lp_q + 1, in->lp_q, (LTAPS - 1) * sizeof(double));
    in->lp_i[0] = re * c - q * sn;
    in->lp_q[0] = re * sn + q * c;
    double a = 0, b = 0;
    for (int i = 0; i < LTAPS; i++) {
        a += in->lp[i] * in->lp_i[i];
        b += in->lp[i] * in->lp_q[i];
    }
    in->complex_i[0] = a;
    in->complex_q[0] = b;
    in->k++;
}

static double gauss(void)
{
    double u = (rand() + 1.0) / (RAND_MAX + 2.0), v = (rand() + 1.0) / (RAND_MAX + 2.0);
    return sqrt(-2 * log(u)) * cos(2 * M_PI * v);
}

int main(int argc, char **argv)
{
    double seconds = 0, noise = 4, level = 12;
    unsigned seed = 1;
    Input in[MAXIN];
    int nin = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-t") && i + 1 < argc) seconds = atof(argv[++i]);
        else if (!strcmp(argv[i], "-n") && i + 1 < argc) noise = atof(argv[++i]);
        else if (!strcmp(argv[i], "-l") && i + 1 < argc) level = atof(argv[++i]);
        else if (!strcmp(argv[i], "-s") && i + 1 < argc) seed = (unsigned)atoi(argv[++i]);
        else if (nin < MAXIN) {
            char path[1024];
            double a, o, bw = 12000;
            const char *p1 = strchr(argv[i], ':');
            int got = p1 ? sscanf(p1 + 1, "%lf:%lf:%lf", &a, &o, &bw) : 0;
            if (!p1 || p1 - argv[i] >= (long)sizeof path || got < 2 || !(bw > 100 && bw <= 20000)) {
                fprintf(stderr, "aeromix: AUDIO.s16:AUDIO_HZ:OFFSET_HZ[:HALF_BW], not %s\n", argv[i]);
                return 2;
            }
            memcpy(path, argv[i], p1 - argv[i]);
            path[p1 - argv[i]] = 0;
            memset(&in[nin], 0, sizeof in[nin]);
            in[nin].f = fopen(path, "rb");
            if (!in[nin].f) {
                fprintf(stderr, "aeromix: cannot read %s\n", path);
                return 1;
            }
            in[nin].audio_hz = a;
            in[nin].offset_hz = o;
            /* the channel filter: a low pass at bw, unit gain */
            double sum = 0, fc = bw / AUDIO_RATE;
            for (int t = 0; t < LTAPS; t++) {
                double x = t - (LTAPS - 1) / 2.0;
                in[nin].lp[t] = (x == 0 ? 2 * fc : sin(2 * M_PI * fc * x) / (M_PI * x)) * blackman(t, LTAPS);
                sum += in[nin].lp[t];
            }
            for (int t = 0; t < LTAPS; t++) in[nin].lp[t] /= sum;
            nin++;
        } else {
            fprintf(stderr, "aeromix: at most %d recordings\n", MAXIN);
            return 2;
        }
    }
    if (!nin) {
        fprintf(stderr, "usage: aeromix [-t S] [-n NOISE] [-l LEVEL] [-s SEED] AUDIO.s16:AUDIO_HZ:OFFSET_HZ ... > OUT.cu8\n");
        return 2;
    }
    srand(seed);
    design();
    /* each recording's gain: its RMS (over its whole length) to [level] */
    long long longest = 0;
    for (int j = 0; j < nin; j++) {
        double ss = 0;
        long long n = 0;
        int16_t b[4096];
        size_t r;
        while ((r = fread(b, 2, 4096, in[j].f)) > 0) {
            for (size_t i = 0; i < r; i++) ss += (double)b[i] * b[i];
            n += (long long)r;
        }
        rewind(in[j].f);
        if (n > longest) longest = n;
        /* the complex baseband carries the audio's RMS times 1 (re) and 1 (q): twice its power */
        in[j].gain = n ? level / sqrt(2.0 * ss / (double)n + 1e-9) : 0;
    }
    long long total = seconds > 0 ? (long long)(seconds * AUDIO_RATE) : longest;
    uint8_t out[2 * UP];
    for (long long k = 0; k < total; k++) {
        for (int j = 0; j < nin; j++) step(&in[j]);
        for (int p = 0; p < UP; p++) {
            double re = noise / sqrt(2.0) * gauss(), im = noise / sqrt(2.0) * gauss();
            long long n = k * UP + p;
            for (int j = 0; j < nin; j++) {
                double a = 0, b = 0;
                for (int t = 0; t < PTAPS; t++) {
                    double h = interp[t * UP + p];
                    a += h * in[j].complex_i[t];
                    b += h * in[j].complex_q[t];
                }
                double ph = 2 * M_PI * fmod(in[j].offset_hz * (double)n / OUT_RATE, 1.0);
                double c = cos(ph), sn = sin(ph);
                re += in[j].gain * (a * c - b * sn);
                im += in[j].gain * (a * sn + b * c);
            }
            double vi = round(re + 127.5), vq = round(im + 127.5);
            out[2 * p] = (uint8_t)(vi < 0 ? 0 : vi > 255 ? 255 : vi);
            out[2 * p + 1] = (uint8_t)(vq < 0 ? 0 : vq > 255 ? 255 : vq);
        }
        fwrite(out, 1, sizeof out, stdout);
    }
    for (int j = 0; j < nin; j++) fclose(in[j].f);
    return 0;
}
