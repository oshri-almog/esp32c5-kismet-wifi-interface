/*
 * GAsyncQueue for dumphfdl, on pthreads: see glib.h. A doubly linked list under one mutex, and a
 * condition variable that a pop waits on while the list is empty. An item is never NULL in
 * dumphfdl's use (GLib refuses NULL too).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <pthread.h>
#include <stdlib.h>

#include "glib.h"

struct item {
    struct item *prev, *next;
    gpointer data;
};

struct _GAsyncQueue {
    pthread_mutex_t lock;
    pthread_cond_t cond;
    struct item *head, *tail;
    gint length;
    gint refs;
};

static void *must(void *p) {
    if (p == NULL) abort();  /* as GLib's g_new: out of memory ends the program */
    return p;
}

GAsyncQueue *g_async_queue_new(void) {
    GAsyncQueue *q = must(calloc(1, sizeof(*q)));
    pthread_mutex_init(&q->lock, NULL);
    pthread_cond_init(&q->cond, NULL);
    q->refs = 1;
    return q;
}

void g_async_queue_unref(GAsyncQueue *q) {
    if (q == NULL) return;
    pthread_mutex_lock(&q->lock);
    int last = --q->refs == 0;
    pthread_mutex_unlock(&q->lock);
    if (!last) return;
    for (struct item *i = q->head; i != NULL;) {
        struct item *n = i->next;
        free(i);
        i = n;
    }
    pthread_cond_destroy(&q->cond);
    pthread_mutex_destroy(&q->lock);
    free(q);
}

void g_async_queue_lock(GAsyncQueue *q) {
    pthread_mutex_lock(&q->lock);
}

void g_async_queue_unlock(GAsyncQueue *q) {
    pthread_mutex_unlock(&q->lock);
}

static void push_unlocked(GAsyncQueue *q, gpointer data, int front) {
    struct item *i = must(calloc(1, sizeof(*i)));
    i->data = data;
    if (q->head == NULL) {
        q->head = q->tail = i;
    } else if (front) {
        i->next = q->head;
        q->head->prev = i;
        q->head = i;
    } else {
        i->prev = q->tail;
        q->tail->next = i;
        q->tail = i;
    }
    q->length++;
    pthread_cond_signal(&q->cond);
}

void g_async_queue_push(GAsyncQueue *q, gpointer data) {
    pthread_mutex_lock(&q->lock);
    push_unlocked(q, data, 0);
    pthread_mutex_unlock(&q->lock);
}

void g_async_queue_push_front(GAsyncQueue *q, gpointer data) {
    pthread_mutex_lock(&q->lock);
    push_unlocked(q, data, 1);
    pthread_mutex_unlock(&q->lock);
}

gpointer g_async_queue_pop_unlocked(GAsyncQueue *q) {
    while (q->head == NULL) pthread_cond_wait(&q->cond, &q->lock);
    struct item *i = q->head;
    q->head = i->next;
    if (q->head != NULL) q->head->prev = NULL;
    else q->tail = NULL;
    q->length--;
    gpointer data = i->data;
    free(i);
    return data;
}

gpointer g_async_queue_pop(GAsyncQueue *q) {
    pthread_mutex_lock(&q->lock);
    gpointer data = g_async_queue_pop_unlocked(q);
    pthread_mutex_unlock(&q->lock);
    return data;
}

gint g_async_queue_length_unlocked(GAsyncQueue *q) {
    return q->length;
}

gint g_async_queue_length(GAsyncQueue *q) {
    pthread_mutex_lock(&q->lock);
    gint n = q->length;
    pthread_mutex_unlock(&q->lock);
    return n;
}
