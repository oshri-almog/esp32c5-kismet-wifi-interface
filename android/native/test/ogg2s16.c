/*
 * An Ogg Vorbis recording to 16-bit mono samples (its first channel) on stdout, resampled to
 * RATE when it is given: JAERO's sample recordings for kr-aero's --audio test mode, whose
 * demodulators take 48 kHz. Built against stb_vorbis (public domain or MIT), which
 * run-native-tests.sh fetches at a pinned commit. The recording's own rate goes to stderr.
 *
 *   ogg2s16 FILE.ogg [RATE] > FILE.s16
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

int stb_vorbis_decode_filename(const char *filename, int *channels, int *sample_rate, short **output);

/* the windowed sinc (Blackman, 32 zero crossings a side) at [x] input samples, cut at [fc] of the
 * input rate */
static double kernel(double x, double fc)
{
    const double half = 32.0;
    if (fabs(x) >= half) return 0.0;
    double w = 0.42 + 0.5 * cos(M_PI * x / half) + 0.08 * cos(2.0 * M_PI * x / half);
    double s = x == 0.0 ? 2.0 * fc : sin(2.0 * M_PI * fc * x) / (M_PI * x);
    return s * w;
}

int main(int argc, char **argv)
{
    int channels = 0, rate = 0;
    short *pcm = NULL;
    if (argc < 2 || argc > 3) {
        fprintf(stderr, "usage: ogg2s16 FILE.ogg [RATE] > FILE.s16\n");
        return 2;
    }
    long out_rate = argc == 3 ? strtol(argv[2], NULL, 10) : 0;
    if (argc == 3 && (out_rate < 8000 || out_rate > 192000)) {
        fprintf(stderr, "ogg2s16: RATE is 8000 to 192000\n");
        return 2;
    }
    int n = stb_vorbis_decode_filename(argv[1], &channels, &rate, &pcm);
    if (n <= 0 || channels < 1 || rate <= 0) {
        fprintf(stderr, "ogg2s16: cannot read %s\n", argv[1]);
        return 1;
    }
    fprintf(stderr, "%d\n", rate);
    if (!out_rate || out_rate == rate) {
        for (int i = 0; i < n; i++) fwrite(&pcm[(size_t)i * channels], 2, 1, stdout);
    } else {
        double ratio = (double)rate / (double)out_rate;  // input samples an output sample
        double fc = 0.5 * (ratio > 1.0 ? 1.0 / ratio : 1.0) * 0.95;
        long last = (long)floor((n - 1) / ratio);
        for (long k = 0; k <= last; k++) {
            double t = k * ratio;
            long c = (long)floor(t);
            double acc = 0.0;
            for (long i = c - 31; i <= c + 32; i++) {
                if (i < 0 || i >= n) continue;
                acc += pcm[(size_t)i * channels] * kernel(t - (double)i, fc);
            }
            if (acc > 32767.0) acc = 32767.0;
            if (acc < -32768.0) acc = -32768.0;
            short v = (short)lrint(acc);
            fwrite(&v, 2, 1, stdout);
        }
    }
    free(pcm);
    return 0;
}
