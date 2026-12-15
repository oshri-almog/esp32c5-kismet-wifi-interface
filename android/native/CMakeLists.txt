# libkrnative.so: libusb and librtlsdr, linked statically, and the JNI side of the app's RTL-SDR
# support: an rtl_tcp server on a dongle the app opened through Android's USB host API
# (krnative.c), the ADS-B demodulator (adsb.c), the UAT decoder (uat.c, with dump978), the
# FLARM-band decoder (flarm.c: ADS-L, OGN, the FLARM clear header) and the I/Q writer that feeds
# decoders running as programs of their own (iqsrc.c).
# build-native.sh builds it with the NDK's toolchain file, once per ABI; rtl_433 and the
# programs in programs/ are built on their own.
#
# SPDX-License-Identifier: GPL-2.0-or-later
cmake_minimum_required(VERSION 3.18)
project(krnative C)

set(TP ${CMAKE_CURRENT_SOURCE_DIR}/third_party)

# libusb, as its android/jni/libusb.mk builds it
add_library(usb1 STATIC
    ${TP}/libusb/libusb/core.c
    ${TP}/libusb/libusb/descriptor.c
    ${TP}/libusb/libusb/hotplug.c
    ${TP}/libusb/libusb/io.c
    ${TP}/libusb/libusb/sync.c
    ${TP}/libusb/libusb/strerror.c
    ${TP}/libusb/libusb/os/linux_usbfs.c
    ${TP}/libusb/libusb/os/events_posix.c
    ${TP}/libusb/libusb/os/threads_posix.c
    ${TP}/libusb/libusb/os/linux_netlink.c)
target_include_directories(usb1
    PRIVATE ${TP}/libusb/android ${TP}/libusb/libusb/os
    PUBLIC ${TP}/libusb/libusb)
target_compile_options(usb1 PRIVATE -fvisibility=hidden -pthread -w)
target_link_libraries(usb1 PUBLIC log)

add_library(rtlsdr STATIC
    ${TP}/rtl-sdr/src/librtlsdr.c
    ${TP}/rtl-sdr/src/tuner_e4k.c
    ${TP}/rtl-sdr/src/tuner_fc0012.c
    ${TP}/rtl-sdr/src/tuner_fc0013.c
    ${TP}/rtl-sdr/src/tuner_fc2580.c
    ${TP}/rtl-sdr/src/tuner_r82xx.c)
target_include_directories(rtlsdr PUBLIC ${TP}/rtl-sdr/include)
# rtlsdr_STATIC: no dllexport decoration; DETACH_KERNEL_DRIVER: a kernel with the DVB driver
# would have claimed the dongle, as on a Linux PC
target_compile_definitions(rtlsdr PUBLIC rtlsdr_STATIC PRIVATE DETACH_KERNEL_DRIVER)
target_compile_options(rtlsdr PRIVATE -fvisibility=hidden -w)
target_link_libraries(rtlsdr PUBLIC usb1)

# dump978 (UAT): its demodulator is compiled into uat.c; its FEC (LGPL-2.1) and its decoder here.
# GPL-2.0-or-later and LGPL-2.1, as the rest of the library: no change to its licence.
add_library(dump978 STATIC
    ${TP}/dump978/fec.c
    ${TP}/dump978/fec/decode_rs_char.c
    ${TP}/dump978/fec/init_rs_char.c
    ${TP}/dump978/uat_decode.c)
target_include_directories(dump978 PUBLIC ${TP}/dump978 ${TP}/dump978/fec)
target_compile_options(dump978 PRIVATE -O2 -fvisibility=hidden -w)

add_library(krnative SHARED krnative.c adsb.c uat.c flarm.c iqsrc.c)
target_compile_options(krnative PRIVATE -Wall -Wextra -Wno-unused-parameter)
target_link_libraries(krnative PRIVATE rtlsdr dump978 log m)
# 16 KB pages, which newer Android devices use
target_link_options(krnative PRIVATE -Wl,-z,max-page-size=16384 -Wl,--gc-sections -s)
