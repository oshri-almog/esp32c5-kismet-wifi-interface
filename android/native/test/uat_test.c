/*
 * The app's UAT decoder (../uat.c: dump978's demodulator and decoder) on a PC, against a
 * recording of 8-bit I/Q at 2.083334 MS/s (none is in the repository). Prints each downlink
 * record as the app hands it to Kismet (a "uat978" JSON line), or with -r every frame as dump978
 * prints it ("-<hex>;" downlink, "+<hex>;" uplink, ";rs=N" when corrected), to compare with it.
 *
 * With -t the input is frames in that text form (dump978's sample-data.txt, say), not samples:
 * each line goes where the demodulator's line would, into the frame decoder and the JSON the app
 * makes of it, without any demodulation.
 *
 *   cc -O2 -I third_party/dump978 -I third_party/dump978/fec -o uat_test \
 *       test/uat_test.c third_party/dump978/fec.c third_party/dump978/fec/decode_rs_char.c \
 *       third_party/dump978/fec/init_rs_char.c third_party/dump978/uat_decode.c -lm -lpthread
 *   ./uat_test [-r] [-c BYTES] [-s SEED] FILE.cu8|-
 *   ./uat_test -t [-r] FILE.txt|-
 *
 * -c: the samples go to the decoder BYTES at a time, as the app's callers split them: 262144 (the
 * default) as librtlsdr hands the dongle's buffers over, 208332 as the debug playback does; 0 for
 * random sizes of 2 to 20000 bytes, in whole I/Q pairs (-s seeds them). The frames must not depend
 * on it.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define UAT_TEST
#include "../uat.c"

/* -t: frames as dump978 prints them, a line each, through what its print of a frame reaches */
static int frames_from_text(uat_t *u, FILE *f) {
    char line[LINE_LEN + 2];
    while (fgets(line, sizeof line, f) != NULL) {
        size_t n = strcspn(line, "\r\n");
        line[n] = '\0';
        if (n == 0) continue;
        current = u;
        uat_fprintf(stdout, "%s\n", line);
        uat_fflush(stdout);
        current = NULL;
        for (int k = 0; k < u->q_count; k++) puts(u->queue[(u->q_head + k) % QUEUE_LEN]);
        u->q_head = u->q_count = 0;
    }
    fflush(stdout);
    return 0;
}

int main(int argc, char **argv) {
    int raw = 0, text = 0;
    long chunk = BUF_LEN;
    unsigned seed = 1;
    const char *path = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-r") == 0) raw = 1;
        else if (strcmp(argv[i], "-t") == 0) text = 1;
        else if (strcmp(argv[i], "-c") == 0 && i + 1 < argc) chunk = atol(argv[++i]);
        else if (strcmp(argv[i], "-s") == 0 && i + 1 < argc) seed = (unsigned)atol(argv[++i]);
        else path = argv[i];
    }
    if (path == NULL || chunk < 0 || chunk > (1L << 24)) {
        fprintf(stderr, "usage: %s [-r] [-c BYTES] [-s SEED] FILE.cu8|- (8-bit I/Q, 2.083334 MS/s)\n"
                        "       %s -t [-r] FILE.txt|- (frames as dump978 prints them)\n", argv[0], argv[0]);
        return 2;
    }
    FILE *f = strcmp(path, "-") == 0 ? stdin : fopen(path, "rb");
    if (f == NULL) {
        perror(path);
        return 1;
    }
    srand(seed);
    uat_t *u = uat_new();
    u->raw = raw;
    if (text) {
        int r = frames_from_text(u, f);
        if (f != stdin) fclose(f);
        fprintf(stderr, "%lld downlink, %lld uplink frames\n", (long long)atomic_load(&u->frames), (long long)atomic_load(&u->uplinks));
        uat_free(u);
        return r;
    }
    size_t cap = chunk > 0 ? (size_t)chunk : 20000;
    unsigned char *buf = malloc(cap);
    if (buf == NULL) return 1;
    size_t n;
    for (;;) {
        /* whole I/Q pairs, as every caller of the app's gives them */
        size_t want = chunk > 0 ? (size_t)chunk & ~(size_t)1 : 2 * (size_t)(1 + rand() % 10000);
        if ((n = fread(buf, 1, want, f)) == 0) break;
        uat_feed(u, buf, n & ~(size_t)1);
        for (int k = 0; k < u->q_count; k++) puts(u->queue[(u->q_head + k) % QUEUE_LEN]);
        u->q_head = u->q_count = 0;
        fflush(stdout);
    }
    if (f != stdin) fclose(f);
    free(buf);
    fprintf(stderr, "%lld downlink, %lld uplink frames\n", (long long)atomic_load(&u->frames), (long long)atomic_load(&u->uplinks));
    uat_free(u);
    return 0;
}
