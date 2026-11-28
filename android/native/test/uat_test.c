/*
 * The app's UAT decoder (../uat.c: dump978's demodulator and decoder) on a PC, against a
 * recording of 8-bit I/Q at 2.083334 MS/s, such as test/uat_synth.c makes. Prints each downlink
 * record as the app hands it to Kismet (a "uat978" JSON line), or with -r every frame as dump978
 * prints it ("-<hex>;" downlink, "+<hex>;" uplink, ";rs=N" when corrected), to compare with it.
 *
 *   cc -O2 -I third_party/dump978 -I third_party/dump978/fec -o uat_test \
 *       test/uat_test.c third_party/dump978/fec.c third_party/dump978/fec/decode_rs_char.c \
 *       third_party/dump978/fec/init_rs_char.c third_party/dump978/uat_decode.c -lm -lpthread
 *   ./uat_test [-r] [-c BYTES] [-s SEED] FILE.cu8|-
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

int main(int argc, char **argv) {
    int raw = 0;
    long chunk = BUF_LEN;
    unsigned seed = 1;
    const char *path = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-r") == 0) raw = 1;
        else if (strcmp(argv[i], "-c") == 0 && i + 1 < argc) chunk = atol(argv[++i]);
        else if (strcmp(argv[i], "-s") == 0 && i + 1 < argc) seed = (unsigned)atol(argv[++i]);
        else path = argv[i];
    }
    if (path == NULL || chunk < 0 || chunk > (1L << 24)) {
        fprintf(stderr, "usage: %s [-r] [-c BYTES] [-s SEED] FILE.cu8|- (8-bit I/Q, 2.083334 MS/s)\n", argv[0]);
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
