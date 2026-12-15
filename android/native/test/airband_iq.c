/*
 * airband_iq: the public test recordings of dumpvdl2 and acarsdec as the dongle's 8-bit I/Q, for
 * the app's VDL2 and ACARS decoders (run-native-tests.sh). Nothing transmits; files only.
 *
 *   airband_iq s16 < in.wav > out.cu8
 *       dumpvdl2's test/vdl2_model_16b_1050kHz.wav: 16-bit I/Q at 1.05 MS/s behind a 44-byte WAV
 *       header (which calls it 44.1 kHz stereo), to unsigned 8-bit I/Q at the same rate.
 *
 *   airband_iq am RATE CENTRE F1 [F2 ...] < in.wav > out.cu8
 *       acarsdec's test.wav: 16-bit audio at 12 kHz, one channel per frequency F1..Fn (Hz), each
 *       amplitude-modulated (depth 0.8) on its carrier F - CENTRE, at RATE samples/s (a whole
 *       multiple of 12000: the audio interpolated linearly), summed, scaled to 0.8 of full scale.
 *       The WAV's format is read from its header: PCM, 16 bits, as many channels as frequencies.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t u8(double v) {
	long x = lround(v * 127.5 + 127.5);
	return (uint8_t)(x < 0 ? 0 : x > 255 ? 255 : x);
}

static unsigned le16(const uint8_t *p) { return p[0] | (p[1] << 8); }
static unsigned long le32(const uint8_t *p) { return le16(p) | ((unsigned long)le16(p + 2) << 16); }

static int s16(void) {
	uint8_t hdr[44], in[4096], out[2048];
	if (fread(hdr, 1, 44, stdin) != 44 || memcmp(hdr, "RIFF", 4) || memcmp(hdr + 8, "WAVE", 4)) {
		fprintf(stderr, "airband_iq: not a WAV file\n");
		return 1;
	}
	size_t n;
	while ((n = fread(in, 1, sizeof in, stdin)) >= 2) {
		for (size_t i = 0; i + 1 < n; i += 2) out[i / 2] = u8((int16_t)le16(in + i) / 32768.0);
		fwrite(out, 1, n / 2, stdout);
	}
	return 0;
}

static int am(int argc, char **argv) {
	if (argc < 5) return 2;
	long rate = atol(argv[2]);
	double centre = atof(argv[3]);
	int nf = argc - 4;
	if (rate <= 0 || rate % 12000) {
		fprintf(stderr, "airband_iq: the rate must be a multiple of 12000\n");
		return 2;
	}
	/* the header's chunks: fmt (PCM, channels, 12 kHz, 16 bits), then data */
	uint8_t ck[8], fmt[16];
	if (fread(ck, 1, 4, stdin) != 4 || memcmp(ck, "RIFF", 4) || fread(ck, 1, 8, stdin) != 8 || memcmp(ck + 4, "WAVE", 4)) {
		fprintf(stderr, "airband_iq: not a WAV file\n");
		return 1;
	}
	unsigned channels = 0;
	for (;;) {
		if (fread(ck, 1, 8, stdin) != 8) {
			fprintf(stderr, "airband_iq: no data chunk\n");
			return 1;
		}
		unsigned long len = le32(ck + 4);
		if (!memcmp(ck, "fmt ", 4)) {
			if (len < 16 || fread(fmt, 1, 16, stdin) != 16) return 1;
			channels = le16(fmt + 2);
			if (le16(fmt) != 1 || le32(fmt + 4) != 12000 || le16(fmt + 14) != 16) {
				fprintf(stderr, "airband_iq: not 16-bit PCM at 12 kHz\n");
				return 1;
			}
			for (unsigned long i = 16; i < len + (len & 1); i++) getchar();
		} else if (!memcmp(ck, "data", 4)) {
			break;
		} else {
			for (unsigned long i = 0; i < len + (len & 1); i++) getchar();
		}
	}
	if (channels != (unsigned)nf) {
		fprintf(stderr, "airband_iq: the WAV has %u channels, %d frequencies given\n", channels, nf);
		return 1;
	}
	double *step = calloc(nf, sizeof *step), *ph = calloc(nf, sizeof *ph), *prev = calloc(nf, sizeof *prev), *cur = calloc(nf, sizeof *cur);
	int16_t *frame = calloc(nf, sizeof *frame);
	long up = rate / 12000;
	uint8_t *out = malloc(2 * up);
	if (!step || !ph || !prev || !cur || !frame || !out) return 1;
	for (int k = 0; k < nf; k++) step[k] = 2 * M_PI * (atof(argv[4 + k]) - centre) / rate;
	const double depth = 0.8, gain = 0.8 / nf / (1 + depth);
	uint8_t raw[2];
	for (;;) {
		int k;
		for (k = 0; k < nf; k++) {
			if (fread(raw, 1, 2, stdin) != 2) break;
			cur[k] = (int16_t)le16(raw) / 32768.0;
		}
		if (k < nf) break;
		for (long j = 0; j < up; j++) {
			double t = (double)j / up, i = 0, q = 0;
			for (k = 0; k < nf; k++) {
				double a = gain * (1 + depth * (prev[k] + (cur[k] - prev[k]) * t));
				i += a * cos(ph[k]);
				q += a * sin(ph[k]);
				ph[k] = fmod(ph[k] + step[k], 2 * M_PI);
			}
			out[2 * j] = u8(i);
			out[2 * j + 1] = u8(q);
		}
		fwrite(out, 1, 2 * up, stdout);
		memcpy(prev, cur, nf * sizeof *cur);
	}
	return 0;
}

int main(int argc, char **argv) {
	if (argc >= 2 && !strcmp(argv[1], "s16")) return s16();
	if (argc >= 5 && !strcmp(argv[1], "am")) return am(argc, argv);
	fprintf(stderr, "usage: airband_iq s16 < in.wav > out.cu8\n       airband_iq am RATE CENTRE F1 [F2 ...] < in.wav > out.cu8\n");
	return 2;
}
