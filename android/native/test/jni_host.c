/*
 * The app's I/Q writer (../iqsrc.c) as a JNI library for the PC, over the simulated dongle
 * (stub/rtlsdr_sim.c: no USB, no radio), for the app's JVM tests: they load it as libkrnative.so
 * (app/build.gradle.kts puts build/host/jni on java.library.path) and run the app's own
 * DongleFeed, DecoderProcess and SondeRunner over the real native code, a dongle's and a
 * recording's. Built by run-native-tests.sh with the JDK's jni.h; only the I/Q writer's functions
 * are in it.
 *
 *   cc -shared -fPIC -I$JAVA_HOME/include -I$JAVA_HOME/include/linux -Itest/stub \
 *      -o build/host/jni/libkrnative.so test/jni_host.c -lpthread
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE
#include "../iqsrc.c"

#include "stub/rtlsdr_sim.c"
