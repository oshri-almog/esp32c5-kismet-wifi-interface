/*
 * The app's ADS-B demodulator (../adsb.c) on a PC, against a recording of 8-bit I/Q at 2 MS/s,
 * such as dump1090's testfiles/modes1.bin. Prints every frame it finds, as the app hands them on.
 *
 *   cc -O2 -o adsb_test android/native/test/adsb_test.c -lpthread
 *   ./adsb_test modes1.bin
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define ADSB_TEST
#include "../adsb.c"

int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: %s FILE.bin (8-bit I/Q, 2 MS/s)\n", argv[0]);
        return 2;
    }
    FILE *f = fopen(argv[1], "rb");
    if (f == NULL) {
        perror(argv[1]);
        return 1;
    }
    adsb_t *a = calloc(1, sizeof *a);
    static unsigned char buf[BUF_LEN];
    pthread_mutex_init(&a->lock, NULL);
    a->work = malloc(BUF_LEN);
    init_squares(a);
    size_t n;
    long total = 0;
    /* the buffers librtlsdr hands over, of the same size */
    while ((n = fread(buf, 1, BUF_LEN, f)) > 0) {
        demodulate(a, buf, (uint32_t)(n & ~(size_t)1));
        for (int k = 0; k < a->q_count; k++) puts(a->queue[(a->q_head + k) % QUEUE_LEN]);
        total += a->q_count;
        a->q_head = a->q_count = 0;
    }
    fclose(f);
    fprintf(stderr, "%ld frames with a good CRC\n", total);
    return total > 0 ? 0 : 1;
}
