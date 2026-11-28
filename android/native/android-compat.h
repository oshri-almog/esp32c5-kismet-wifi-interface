/*
 * Included ahead of every rtl_433 source file (build-native.sh: -include).
 *
 * Android's C library has no pthread_cancel(). rtl_433 calls it only in its rtl_tcp output
 * (output_rtltcp.c, "-F rtl_tcp"), a server the app never starts: rtl_433 runs here as a client
 * of the app's own rtl_tcp server. So a stub that cancels nothing is enough.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef KR_ANDROID_COMPAT_H
#define KR_ANDROID_COMPAT_H

#include <errno.h>
#include <pthread.h>

static inline int pthread_cancel(pthread_t thread)
{
    (void)thread;
    return ENOSYS;
}

#endif
