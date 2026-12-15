/*
 * The glib shim (../glibshim) as dumpvdl2 uses it: a queue between threads that keeps its items in
 * order, none lost or doubled, with producers and a consumer that waits; the queue's lock held
 * across _length_unlocked and _pop_unlocked; a byte array that grows. Built under ASan and UBSan
 * by run-native-tests.sh where the compiler has them.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "glib.h"

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>

#define PRODUCERS 4
#define ITEMS 20000

static GAsyncQueue *q;
static int failed;

static void check(int ok, const char *what) {
	if (!ok) {
		printf("FAIL: %s\n", what);
		failed++;
	}
}

static void *producer(void *arg) {
	intptr_t id = (intptr_t)arg;
	for (intptr_t i = 1; i <= ITEMS; i++) g_async_queue_push(q, (gpointer)(id * 1000000 + i));
	return NULL;
}

int main(void) {
	q = g_async_queue_new();
	check(g_async_queue_length(q) == 0, "a new queue is empty");
	pthread_t t[PRODUCERS];
	for (intptr_t p = 0; p < PRODUCERS; p++) pthread_create(&t[p], NULL, producer, (void *)(p + 1));
	/* each producer's items come in its order, every one once */
	intptr_t last[PRODUCERS + 1] = { 0 };
	for (int n = 0; n < PRODUCERS * ITEMS; n++) {
		intptr_t v = (intptr_t)g_async_queue_pop(q);
		intptr_t id = v / 1000000, i = v % 1000000;
		if (id < 1 || id > PRODUCERS || i != last[id] + 1) {
			check(0, "items in each producer's order, none lost or doubled");
			break;
		}
		last[id] = i;
	}
	for (int p = 0; p < PRODUCERS; p++) pthread_join(t[p], NULL);
	check(g_async_queue_length(q) == 0, "the queue is empty after every item was taken");
	/* the lock held across a look and a take, as output-common.c does */
	g_async_queue_push(q, (gpointer)7);
	g_async_queue_push(q, (gpointer)8);
	g_async_queue_lock(q);
	check(g_async_queue_length_unlocked(q) == 2, "_length_unlocked counts the items");
	check((intptr_t)g_async_queue_pop_unlocked(q) == 7, "_pop_unlocked takes the first");
	g_async_queue_unlock(q);
	check((intptr_t)g_async_queue_pop(q) == 8 && g_async_queue_length(q) == 0, "then the second");
	/* a byte array that grows */
	GByteArray *a = g_byte_array_new();
	guint8 chunk[37];
	for (int i = 0; i < 37; i++) chunk[i] = (guint8)i;
	for (int k = 0; k < 1000; k++) check(g_byte_array_append(a, chunk, sizeof chunk) == a, "_append returns the array");
	check(a->len == 37000, "37000 bytes appended");
	int same = 1;
	for (guint i = 0; i < a->len; i++) same &= a->data[i] == (guint8)(i % 37);
	check(same, "the bytes as appended");
	guint8 *kept = g_byte_array_free(a, FALSE);
	check(kept != NULL && kept[36] == 36, "_free(FALSE) hands the data over");
	free(kept);
	g_byte_array_free(g_byte_array_new(), TRUE);
	if (!failed) printf("glib shim: all checks passed\n");
	return failed != 0;
}
