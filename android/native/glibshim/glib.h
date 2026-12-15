/*
 * The little of glib that dumpvdl2 uses, so that it builds for Android without glib: its queues
 * between threads (GAsyncQueue: decode.c, output-common.c) and a growing byte array (GByteArray:
 * asn1-format-icao-text.c). Only the functions dumpvdl2 calls, with glib's meaning:
 *
 *   g_async_queue_new, _push, _pop (waits for an item), _length (items queued), _lock, _unlock,
 *   _length_unlocked, _pop_unlocked (the caller holds the queue's lock)
 *   g_byte_array_new, _append (returns the array), _free (frees the data too when asked)
 *
 * dumpvdl2's queues never have a thread waiting while another asks their length, so _length is
 * the number of items (glib's would subtract the waiting threads). Out of memory ends the
 * program, as glib's allocators do. Like glib.h, it brings in the C library's common headers,
 * which some of dumpvdl2's files rely on it for (fmtr-text.c: time.h).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef KR_GLIB_SHIM_H
#define KR_GLIB_SHIM_H

#include <limits.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef TRUE
#define TRUE 1
#endif
#ifndef FALSE
#define FALSE 0
#endif

typedef int gint;
typedef unsigned int guint;
typedef int gboolean;
typedef uint8_t guint8;
typedef void *gpointer;

typedef struct _GAsyncQueue GAsyncQueue;

GAsyncQueue *g_async_queue_new(void);
void g_async_queue_push(GAsyncQueue *q, gpointer data);
gpointer g_async_queue_pop(GAsyncQueue *q);
gint g_async_queue_length(GAsyncQueue *q);
void g_async_queue_lock(GAsyncQueue *q);
void g_async_queue_unlock(GAsyncQueue *q);
gint g_async_queue_length_unlocked(GAsyncQueue *q);
gpointer g_async_queue_pop_unlocked(GAsyncQueue *q);

typedef struct {
    guint8 *data;
    guint len;
} GByteArray;

GByteArray *g_byte_array_new(void);
GByteArray *g_byte_array_append(GByteArray *array, const guint8 *data, guint len);
guint8 *g_byte_array_free(GByteArray *array, gboolean free_segment);

#endif
