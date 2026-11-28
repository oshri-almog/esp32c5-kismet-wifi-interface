/*
 * A stand-in for the JDK's jni.h, for test/dongle_test.c: the types and the few JNIEnv functions
 * the app's native code uses, so that it builds for a PC without a JDK. dongle_test.c gives the
 * functions an implementation of its own.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef KR_STUB_JNI_H
#define KR_STUB_JNI_H
#include <stdint.h>

typedef int32_t jint;
typedef int64_t jlong;
typedef uint8_t jboolean;
typedef int8_t jbyte;
typedef jint jsize;
typedef void *jobject;
typedef jobject jclass, jstring, jarray, jbyteArray, jlongArray, jobjectArray;

#define JNIEXPORT
#define JNICALL
#define JNI_ABORT 2
#define JNI_FALSE 0
#define JNI_TRUE 1

struct JNINativeInterface_;
typedef const struct JNINativeInterface_ *JNIEnv;

struct JNINativeInterface_ {
    jstring (*NewStringUTF)(JNIEnv *, const char *);
    jsize (*GetArrayLength)(JNIEnv *, jarray);
    void (*SetByteArrayRegion)(JNIEnv *, jbyteArray, jsize, jsize, const jbyte *);
    jbyte *(*GetByteArrayElements)(JNIEnv *, jbyteArray, jboolean *);
    void (*ReleaseByteArrayElements)(JNIEnv *, jbyteArray, jbyte *, jint);
    jlongArray (*NewLongArray)(JNIEnv *, jsize);
    void (*SetLongArrayRegion)(JNIEnv *, jlongArray, jsize, jsize, const jlong *);
    jclass (*FindClass)(JNIEnv *, const char *);
    jobjectArray (*NewObjectArray)(JNIEnv *, jsize, jclass, jobject);
    void (*SetObjectArrayElement)(JNIEnv *, jobjectArray, jsize, jobject);
    void (*DeleteLocalRef)(JNIEnv *, jobject);
    const char *(*GetStringUTFChars)(JNIEnv *, jstring, jboolean *);
    void (*ReleaseStringUTFChars)(JNIEnv *, jstring, const char *);
};

#endif
