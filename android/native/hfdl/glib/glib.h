/*
 * The part of GLib that dumphfdl uses, and nothing else: GAsyncQueue, a queue that threads hand
 * pointers through (pdu.c, output-common.c). A whole GLib for Android would be a large build of
 * its own (meson, iconv, libffi, pcre2) for ten functions, so dumphfdl is built against this
 * instead: the same names and the same behaviour for what dumphfdl calls, on pthreads.
 *
 * - g_async_queue_pop() and _pop_unlocked() wait until there is an item;
 * - _push_front() puts an item where the next pop takes it (dumphfdl's output threads put back
 *   a message they could not deliver);
 * - _length() is the number of items (GLib's, less the threads waiting, which dumphfdl only
 *   compares with its high-water mark and with 0);
 * - _lock()/_unlock() hold the queue's lock around the _unlocked() calls.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef KR_GLIB_SHIM_H
#define KR_GLIB_SHIM_H

/* The C headers <glib.h> brings in (glibconfig.h, gtestutils.h, gmessages.h), which dumphfdl's
 * files then use without including them themselves: main.c's INT_MAX, for one. */
#include <errno.h>
#include <float.h>
#include <limits.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

typedef int gint;
typedef void *gpointer;
typedef struct _GAsyncQueue GAsyncQueue;

GAsyncQueue *g_async_queue_new(void);
void g_async_queue_unref(GAsyncQueue *q);
void g_async_queue_lock(GAsyncQueue *q);
void g_async_queue_unlock(GAsyncQueue *q);
void g_async_queue_push(GAsyncQueue *q, gpointer data);
void g_async_queue_push_front(GAsyncQueue *q, gpointer data);
gpointer g_async_queue_pop(GAsyncQueue *q);
gpointer g_async_queue_pop_unlocked(GAsyncQueue *q);
gint g_async_queue_length(GAsyncQueue *q);
gint g_async_queue_length_unlocked(GAsyncQueue *q);

#endif
