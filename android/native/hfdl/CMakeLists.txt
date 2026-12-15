# libdumphfdl.so: dumphfdl (HFDL, the HF data link of aircraft), a program the app runs as a
# process of its own, named lib<name>.so so that Android installs it with the app's libraries
# (see librtl_433.so in ../build-native.sh). It reads the dongle's 8-bit I/Q on stdin (--iq-file -)
# and prints one JSON object a decoded PDU.
#
# What goes into it, each fetched at the version ../sources.env pins (../fetch-sources.sh):
#
#   dumphfdl     GPL-3.0-or-later      src/*.c and its libfec, as its own CMake builds them, without
#                                      SoapySDR, StatsD, SQLite, ZeroMQ and Kafka (none on Android)
#   libacars     MIT                   ACARS and its applications (static, without zlib, libxml2
#                                      and jansson: their extras are not used)
#   liquid-dsp   MIT                   the DSP blocks (static, portable C: no SIMD)
#   FFTW 3       GPL-2.0-or-later      single-precision FFT (static, no threads)
#   libconfig    LGPL-2.1-or-later     the system table's file format (the C library only)
#   glib/        GPL-2.0-or-later      ours: the GAsyncQueue dumphfdl uses, in place of GLib
#
# All of it is one GPL-3.0-or-later program, run as a separate executable; none of it is ever
# linked into the app's library (COPYING.md). ../build-native.sh builds it with the NDK's
# toolchain file, once per ABI; ../test/run-native-tests.sh builds the same for the PC.
#
# SPDX-License-Identifier: GPL-2.0-or-later
cmake_minimum_required(VERSION 3.18)
project(krhfdl C CXX)

set(TP ${CMAKE_CURRENT_SOURCE_DIR}/../third_party)
set(HF ${TP}/dumphfdl/src)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# --- FFTW: single precision, static, no threads, no Fortran
set(ENABLE_FLOAT ON CACHE BOOL "" FORCE)
set(ENABLE_THREADS OFF CACHE BOOL "" FORCE)
set(DISABLE_FORTRAN ON CACHE BOOL "" FORCE)
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
add_subdirectory(${TP}/fftw ${CMAKE_BINARY_DIR}/fftw EXCLUDE_FROM_ALL)
target_compile_options(fftw3f PRIVATE -w)

# --- liquid-dsp: its object libraries, put together here as a static library
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BUILD_AUTOTESTS OFF CACHE BOOL "" FORCE)
set(BUILD_BENCHMARKS OFF CACHE BOOL "" FORCE)
set(ENABLE_SIMD OFF CACHE BOOL "" FORCE)
# Its cmake/FindSIMD.cmake runs test programs (try_run), which a cross build cannot: answer them
# "no" beforehand, as ENABLE_SIMD OFF ignores them anyway (and the PC build is then the same code)
foreach(lang C CXX)
    foreach(type SSE4 AVX AVX2 AVX512 NEON ALTIVEC)
        foreach(i RANGE 0 4)
            set(${lang}_HAS_${type}_${i} "" CACHE INTERNAL "")
        endforeach()
    endforeach()
endforeach()
add_subdirectory(${TP}/liquid-dsp ${CMAKE_BINARY_DIR}/liquid-dsp EXCLUDE_FROM_ALL)
set(LIQUID_PARTS agc audio buffer channel dotprod equalization fec fft filter framing math matrix
    modem multichannel nco optim quantization random sequence utility vector)
set(LIQUID_OBJS)
foreach(p ${LIQUID_PARTS})
    target_compile_options(${p} PRIVATE -w)
    list(APPEND LIQUID_OBJS $<TARGET_OBJECTS:${p}>)
endforeach()
add_library(liquid_static STATIC ${TP}/liquid-dsp/src/libliquid.c ${LIQUID_OBJS})
target_include_directories(liquid_static PRIVATE ${TP}/liquid-dsp/include ${CMAKE_BINARY_DIR}/liquid-dsp)
target_compile_options(liquid_static PRIVATE -w)
# Installed, liquid's header is <liquid/liquid.h>, as dumphfdl includes it
configure_file(${TP}/liquid-dsp/include/liquid.h ${CMAKE_BINARY_DIR}/include/liquid/liquid.h COPYONLY)

# --- libacars: static, without its optional libraries
set(ZLIB OFF CACHE BOOL "" FORCE)
set(LIBXML2 OFF CACHE BOOL "" FORCE)
set(JANSSON OFF CACHE BOOL "" FORCE)
add_subdirectory(${TP}/libacars ${CMAKE_BINARY_DIR}/libacars EXCLUDE_FROM_ALL)
# libacars names its version by "git describe", run in the build tree (its version.cmake): in a
# build tree inside a git checkout of this project, that describes this project, and on its tag
# v0.3.0 libacars would call itself 0.3.0. Its version.c is written here instead, from its
# CMakeLists' own numbers, as programs/CMakeLists.txt does for dumpvdl2 and acarsdec.
file(STRINGS ${TP}/libacars/CMakeLists.txt la_ver REGEX "^set \\(LA_VERSION_(MAJOR|MINOR|PATCH) ")
string(REGEX REPLACE ".*MAJOR ([0-9]+).*MINOR ([0-9]+).*PATCH ([0-9]+).*" "\\1.\\2.\\3" la_version "${la_ver}")
if(NOT la_version MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
    message(FATAL_ERROR "libacars' version not found in its CMakeLists.txt: ${la_version}")
endif()
file(WRITE ${CMAKE_BINARY_DIR}/la/version.c "char const * const LA_VERSION=\"${la_version}\";\n")
get_target_property(la_sources acars_core SOURCES)
list(FIND la_sources ${CMAKE_BINARY_DIR}/libacars/libacars/version.c la_at)
if(la_at EQUAL -1)
    message(FATAL_ERROR "libacars' acars_core has no generated version.c: its build changed")
endif()
list(REMOVE_AT la_sources ${la_at})
list(APPEND la_sources ${CMAKE_BINARY_DIR}/la/version.c)
set_property(TARGET acars_core PROPERTY SOURCES ${la_sources})

# --- libconfig: the C library alone
add_library(config_static STATIC
    ${TP}/libconfig/lib/libconfig.c
    ${TP}/libconfig/lib/grammar.c
    ${TP}/libconfig/lib/scanner.c
    ${TP}/libconfig/lib/scanctx.c
    ${TP}/libconfig/lib/strbuf.c
    ${TP}/libconfig/lib/strvec.c
    ${TP}/libconfig/lib/util.c)
target_include_directories(config_static PUBLIC ${TP}/libconfig/lib)
target_compile_definitions(config_static PRIVATE _GNU_SOURCE HAVE_NEWLOCALE HAVE_USELOCALE HAVE_FREELOCALE)
target_compile_options(config_static PRIVATE -w)

# --- dumphfdl, as src/CMakeLists.txt builds it with none of its optional parts. Its config.h and
# version.c are written here, in the build tree, not into the fetched sources.
file(WRITE ${CMAKE_BINARY_DIR}/include/config.h
    "#pragma once\n#define HAVE_PTHREAD_BARRIERS\n#define LIBZMQ_VER_MAJOR_MIN 3\n#define LIBZMQ_VER_MINOR_MIN 2\n#define LIBZMQ_VER_PATCH_MIN 0\n")
# Its version from its CMakeLists' own numbers, as libacars' above (its version.cmake would run
# "git describe" in this project's checkout)
file(STRINGS ${TP}/dumphfdl/CMakeLists.txt hf_ver REGEX "^set \\(DUMPHFDL_VERSION_(MAJOR|MINOR|PATCH) ")
string(REGEX REPLACE ".*MAJOR ([0-9]+).*MINOR ([0-9]+).*PATCH ([0-9]+).*" "\\1.\\2.\\3" hf_version "${hf_ver}")
if(NOT hf_version MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
    message(FATAL_ERROR "dumphfdl's version not found in its CMakeLists.txt: ${hf_version}")
endif()
file(WRITE ${CMAKE_BINARY_DIR}/version.c "char const * const DUMPHFDL_VERSION=\"${hf_version}\";\n")
add_executable(dumphfdl
    ${HF}/ac_cache.c ${HF}/ac_data.c ${HF}/acars.c ${HF}/block.c ${HF}/cache.c ${HF}/crc.c
    ${HF}/fastddc.c ${HF}/fft.c ${HF}/fmtr-basestation.c ${HF}/fmtr-json.c ${HF}/fmtr-text.c
    ${HF}/globals.c ${HF}/hfdl.c ${HF}/hfnpdu.c ${HF}/input-common.c ${HF}/input-file.c
    ${HF}/input-helpers.c ${HF}/kvargs.c ${HF}/libcsdr.c ${HF}/libcsdr_gpl.c ${HF}/lpdu.c
    ${HF}/main.c ${HF}/metadata.c ${HF}/mpdu.c ${HF}/options.c ${HF}/output-common.c
    ${HF}/output-file.c ${HF}/output-tcp.c ${HF}/output-udp.c ${HF}/pdu.c ${HF}/position.c
    ${HF}/spdu.c ${HF}/systable.c ${HF}/util.c ${HF}/fft_fftw.c ${HF}/libfec/viterbi27_port.c
    ${CMAKE_BINARY_DIR}/version.c
    ${CMAKE_CURRENT_SOURCE_DIR}/glib/gasyncqueue.c)
set_target_properties(dumphfdl PROPERTIES OUTPUT_NAME libdumphfdl SUFFIX .so C_STANDARD 11 C_EXTENSIONS OFF)
target_include_directories(dumphfdl PRIVATE
    ${CMAKE_BINARY_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR}/glib ${HF}
    ${TP}/libacars ${TP}/fftw/api)
target_compile_definitions(dumphfdl PRIVATE _XOPEN_SOURCE=600 _DEFAULT_SOURCE _FILE_OFFSET_BITS=64)
target_compile_options(dumphfdl PRIVATE -O2 -pthread -ffast-math -fno-common -w)
target_link_libraries(dumphfdl PRIVATE acars_static liquid_static fftw3f config_static m)
if(ANDROID)
    # 16 KB pages, as libkrnative.so; stripped
    target_link_options(dumphfdl PRIVATE -Wl,-z,max-page-size=16384 -s)
else()
    target_link_libraries(dumphfdl PRIVATE pthread)
endif()
