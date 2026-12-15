/*
 * glib's GAsyncQueue and GByteArray as dumpvdl2 uses them, on pthreads (glib.h says which).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "glib.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct item {
    struct item *next;
    gpointer data;
};

struct _GAsyncQueue {
    pthread_mutex_t lock;
    pthread_cond_t ready;
    struct item *head, *tail;
    gint length;
};

static void *xalloc(size_t n)
{
    void *p = calloc(1, n ? n : 1);
    if (p == NULL) {
        fprintf(stderr, "glib shim: out of memory\n");
        abort();
    }
    return p;
}

GAsyncQueue *g_async_queue_new(void)
{
    GAsyncQueue *q = xalloc(sizeof(*q));
    pthread_mutex_init(&q->lock, NULL);
    pthread_cond_init(&q->ready, NULL);
    return q;
}

static void push_unlocked(GAsyncQueue *q, gpointer data)
{
    struct item *it = xalloc(sizeof(*it));
    it->data = data;
    if (q->tail != NULL)
        q->tail->next = it;
    else
        q->head = it;
    q->tail = it;
    q->length++;
    pthread_cond_signal(&q->ready);
}

void g_async_queue_push(GAsyncQueue *q, gpointer data)
{
    pthread_mutex_lock(&q->lock);
    push_unlocked(q, data);
    pthread_mutex_unlock(&q->lock);
}

gpointer g_async_queue_pop_unlocked(GAsyncQueue *q)
{
    while (q->head == NULL)
        pthread_cond_wait(&q->ready, &q->lock);
    struct item *it = q->head;
    q->head = it->next;
    if (q->head == NULL)
        q->tail = NULL;
    q->length--;
    gpointer data = it->data;
    free(it);
    return data;
}

gpointer g_async_queue_pop(GAsyncQueue *q)
{
    pthread_mutex_lock(&q->lock);
    gpointer data = g_async_queue_pop_unlocked(q);
    pthread_mutex_unlock(&q->lock);
    return data;
}

gint g_async_queue_length_unlocked(GAsyncQueue *q)
{
    return q->length;
}

gint g_async_queue_length(GAsyncQueue *q)
{
    pthread_mutex_lock(&q->lock);
    gint n = q->length;
    pthread_mutex_unlock(&q->lock);
    return n;
}

void g_async_queue_lock(GAsyncQueue *q)
{
    pthread_mutex_lock(&q->lock);
}

void g_async_queue_unlock(GAsyncQueue *q)
{
    pthread_mutex_unlock(&q->lock);
}

GByteArray *g_byte_array_new(void)
{
    return xalloc(sizeof(GByteArray));
}

GByteArray *g_byte_array_append(GByteArray *array, const guint8 *data, guint len)
{
    if (len == 0)
        return array;
    guint8 *grown = realloc(array->data, (size_t)array->len + len);
    if (grown == NULL) {
        fprintf(stderr, "glib shim: out of memory\n");
        abort();
    }
    memcpy(grown + array->len, data, len);
    array->data = grown;
    array->len += len;
    return array;
}

guint8 *g_byte_array_free(GByteArray *array, gboolean free_segment)
{
    guint8 *data = array->data;
    free(array);
    if (free_segment) {
        free(data);
        return NULL;
    }
    return data;
}
