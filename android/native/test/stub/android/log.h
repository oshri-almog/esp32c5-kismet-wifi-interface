/* A stand-in for Android's log.h, for test/dongle_test.c: the log goes to stderr.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef KR_STUB_ANDROID_LOG_H
#define KR_STUB_ANDROID_LOG_H
#include <stdio.h>
#define ANDROID_LOG_INFO 4
#define ANDROID_LOG_WARN 5
#define __android_log_print(prio, tag, ...) (fprintf(stderr, "%s: ", tag), fprintf(stderr, __VA_ARGS__), fputc('\n', stderr))
#endif
