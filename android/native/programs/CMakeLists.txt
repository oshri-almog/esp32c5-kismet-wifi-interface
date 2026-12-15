# The programs the app runs as processes of its own, each named lib<name>.so so that Android
# installs it with the app's libraries, where an app may run it (see librtl_433.so):
#
#   libkrsonde.so      the radiosonde front end (../krsonde.c, GPL-2.0-or-later, ours)
#   libdft_detect.so   rs1729/RS: tells a radiosonde's type             GPL-3.0
#   librs41mod.so, libdfm09mod.so, libm10m20mod.so, libimet54mod.so, libmts01mod.so, libimet4iq.so
#                      rs1729/RS: the decoders                           GPL-3.0
#   libdumpvdl2.so     dumpvdl2: VDL Mode 2                              GPL-3.0-or-later
#                      with libacars (MIT) and ../glibshim (ours, GPL-2.0-or-later) for glib
#   libacarsdec.so     acarsdec: VHF ACARS                               GPL-2.0-only
#                      with libacars (MIT) and cJSON (MIT)
#   libkraero.so       the Inmarsat Aero decoder (../kraero.cpp, GPL-2.0-or-later, ours), with
#                      JAERO's DSP (jaero_dsp, MIT) and libcorrect's Viterbi decoder
#                      (BSD-3-Clause) compiled in; GPL-3.0-or-later as a whole, to be safe
#                      (jaero_dsp/hilbert_usb.h carries no notice: COPYING.md)
#
# The GPL-3.0 programs are only ever run as separate executables, never linked into the app's
# library (COPYING.md). acarsdec is GPL-2.0-only, so it is a program of its own too, never linked
# with GPL-3.0 code: each of the two gets its own copy of libacars, whose MIT licence allows both.
# rs1729's decoders are built as their Makefile builds them (-O3, demod_mod.c with -Ofast).
# build-native.sh runs this with the NDK's toolchain file, once per ABI; test/run-native-tests.sh
# builds the same sources for the PC.
#
# SPDX-License-Identifier: GPL-2.0-or-later
cmake_minimum_required(VERSION 3.18)
project(krprograms C CXX)

set(RS ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/RS)

function(program name)
    add_executable(${name} ${ARGN})
    set_target_properties(${name} PROPERTIES OUTPUT_NAME lib${name} SUFFIX .so)
    target_link_libraries(${name} PRIVATE m)
    # 16 KB pages, as libkrnative.so
    target_link_options(${name} PRIVATE -Wl,-z,max-page-size=16384 -s)
endfunction()

program(krsonde ${CMAKE_CURRENT_SOURCE_DIR}/../krsonde.c)
target_compile_options(krsonde PRIVATE -O3 -ffast-math -Wall -Wextra -Wno-unused-parameter)

add_library(rs_demod OBJECT ${RS}/demod/mod/demod_mod.c)
target_compile_options(rs_demod PRIVATE -Ofast -w)
add_library(rs_bch OBJECT ${RS}/demod/mod/bch_ecc_mod.c)
target_compile_options(rs_bch PRIVATE -O3 -w)

foreach(dec rs41mod dfm09mod m10m20mod imet54mod mts01mod)
    program(${dec} ${RS}/demod/mod/${dec}.c $<TARGET_OBJECTS:rs_demod>)
    target_include_directories(${dec} PRIVATE ${RS}/demod/mod)
    target_compile_options(${dec} PRIVATE -O3 -w)
endforeach()
target_sources(rs41mod PRIVATE $<TARGET_OBJECTS:rs_bch>)

program(imet4iq ${RS}/imet/imet4iq.c)
target_compile_options(imet4iq PRIVATE -O3 -w)
program(dft_detect ${RS}/scan/dft_detect.c)
target_compile_options(dft_detect PRIVATE -Ofast -w)

# --- VDL Mode 2 and VHF ACARS ---
# Built from their sources with the options their CMake files would pick on a system without the
# optional libraries: no SDR drivers (the samples come on stdin), no SQLite, ZeroMQ, protobuf,
# statsd client, zlib, libxml2, jansson, libsndfile or ALSA.
find_package(Threads REQUIRED)

# libacars (MIT): ARINC-622 (ADS-C, CPDLC) and MIAM decoding for both programs; an object
# library each program links its own copy of
set(LA ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/libacars)
include(${LA}/libacars/asn1/CMakeLists.inc)
list(TRANSFORM ASN_MODULE_SOURCES PREPEND ${LA}/libacars/asn1/)
set(LA_ASN1 ${ASN_MODULE_SOURCES})
file(STRINGS ${LA}/CMakeLists.txt la_ver REGEX "^set \\(LA_VERSION_(MAJOR|MINOR|PATCH) ")
string(REGEX REPLACE ".*MAJOR ([0-9]+).*MINOR ([0-9]+).*PATCH ([0-9]+).*" "\\1.\\2.\\3" LA_VERSION "${la_ver}")
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/la/version.c "char const * const LA_VERSION=\"${LA_VERSION}\";\n")
# its config.h: what its CMake finds on Linux and in the NDK alike
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/la/config.h
    "#define HAVE_STRSEP\n#define HAVE_MEMMEM\n#define LFIND_NMEMB_SIZE_SIZE_T\n#define HAVE_SYS_TIME_H\n#define HAVE_UNISTD_H\n")
add_library(libacars OBJECT
    ${LA_ASN1}
    ${CMAKE_CURRENT_BINARY_DIR}/la/version.c)
foreach(f acars adsc arinc asn1-format-common asn1-format-cpdlc-text asn1-format-cpdlc-json asn1-util
        bitstream configuration cpdlc crc dict hash json libacars list media-adv miam miam-core ohma
        reassembly util vstring)
    target_sources(libacars PRIVATE ${LA}/libacars/${f}.c)
endforeach()
target_include_directories(libacars PUBLIC ${LA} PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/la ${LA}/libacars ${LA}/libacars/asn1)
target_compile_definitions(libacars PRIVATE _XOPEN_SOURCE=600 _POSIX_C_SOURCE=200809L _DEFAULT_SOURCE)
target_compile_options(libacars PRIVATE -O2 -fno-common -w)
set_target_properties(libacars PROPERTIES C_STANDARD 11 C_EXTENSIONS OFF)
# its ASN.1 code wants alloca.h from stdlib.h (as its asn1/CMakeLists.txt arranges by leaving out
# _XOPEN_SOURCE and _POSIX_C_SOURCE there)
set_source_files_properties(${LA_ASN1} PROPERTIES COMPILE_OPTIONS "-U_XOPEN_SOURCE;-U_POSIX_C_SOURCE")

# dumpvdl2 (GPL-3.0-or-later), its glib calls served by ../glibshim
set(VDL ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/dumpvdl2/src)
include(${VDL}/asn1/CMakeLists.inc)
list(TRANSFORM ASN_MODULE_SOURCES PREPEND ${VDL}/asn1/)
set(VDL_ASN1 ${ASN_MODULE_SOURCES})
# The asn1c runtime (BER, DER, PER, XER codecs, the basic types) is in libacars too, of the same
# asn1c: dumpvdl2's 29 files of it are libacars's byte for byte but for asn1c's debug output,
# which neither builds. Upstream, dumpvdl2's copies stand in for libacars.so's at run time;
# linked statically, each would be defined twice, so libacars's alone are used
foreach(f ${ASN_MODULE_SOURCES})
    get_filename_component(n ${f} NAME)
    if(EXISTS ${LA}/libacars/asn1/${n})
        list(REMOVE_ITEM VDL_ASN1 ${f})
    endif()
endforeach()
file(STRINGS ${VDL}/../CMakeLists.txt vdl_ver REGEX "^set \\(DUMPVDL2_VERSION_(MAJOR|MINOR|PATCH) ")
string(REGEX REPLACE ".*MAJOR ([0-9]+).*MINOR ([0-9]+).*PATCH ([0-9]+).*" "\\1.\\2.\\3" VDL_VERSION "${vdl_ver}")
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/vdl/version.c "char const * const DUMPVDL2_VERSION=\"${VDL_VERSION}\";\n")
# its config.h: no optional library; sincosf, which bionic and glibc have
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/vdl/config.h
    "#ifndef _CONFIG_H\n#define _CONFIG_H\n#define HAVE_PTHREAD_BARRIERS\n#define LIBZMQ_VER_MAJOR_MIN 3\n#define LIBZMQ_VER_MINOR_MIN 2\n#define LIBZMQ_VER_PATCH_MIN 0\n#define SINCOSF sincosf\n#endif\n")
program(dumpvdl2
    ${VDL_ASN1}
    ${VDL}/libfec/decode_rs_char.c ${VDL}/libfec/init_rs_char.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../glibshim/glibshim.c
    ${CMAKE_CURRENT_BINARY_DIR}/vdl/version.c
    $<TARGET_OBJECTS:libacars>)
foreach(f acars ac_data asn1-format-icao-json asn1-format-icao-text asn1-util atn avlc bitstream
        chebyshev clnp cotp crc decode demod dumpvdl2 esis fmtr-json fmtr-pp_acars fmtr-text gs_data
        icao idrp kvargs output-common output-file output-udp reassembly rs tlv util x25 xid)
    target_sources(dumpvdl2 PRIVATE ${VDL}/${f}.c)
endforeach()
# the shim's glib.h, and the config.h written above, ahead of anything a system has. Not asn1/:
# its files include each other quoted, and its Time.h would be <time.h> on a case-blind disk
# (a Windows folder mounted into the build container)
target_include_directories(dumpvdl2 BEFORE PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../glibshim ${CMAKE_CURRENT_BINARY_DIR}/vdl
    ${VDL} ${LA})
target_compile_definitions(dumpvdl2 PRIVATE _XOPEN_SOURCE=600 _DEFAULT_SOURCE _FILE_OFFSET_BITS=64)
target_compile_options(dumpvdl2 PRIVATE -O2 -ffast-math -fno-common -w)
set_target_properties(dumpvdl2 PROPERTIES C_STANDARD 11 C_EXTENSIONS OFF)
set_source_files_properties(${VDL_ASN1} PROPERTIES COMPILE_OPTIONS "-U_XOPEN_SOURCE")
target_link_libraries(dumpvdl2 PRIVATE Threads::Threads)

# acarsdec (GPL-2.0-only), with libacars and cJSON (its JSON output)
set(ACD ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/acarsdec)
set(CJSON ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/cJSON)
program(acarsdec
    ${ACD}/acars.c ${ACD}/acarsdec.c ${ACD}/label.c ${ACD}/msk.c ${ACD}/iqfile.c ${ACD}/output.c
    ${ACD}/netout.c ${ACD}/fileout.c ${ACD}/lib.c ${ACD}/statsd.c
    ${CJSON}/cJSON.c
    $<TARGET_OBJECTS:libacars>)
target_include_directories(acarsdec PRIVATE ${ACD} ${CJSON} ${LA})
target_compile_definitions(acarsdec PRIVATE HAVE_CJSON HAVE_LIBACARS)
# Android's C library declares bzero/strcasecmp and htons elsewhere than glibc's headers bring in
target_compile_options(acarsdec PRIVATE -O3 -ffast-math -w "SHELL:-include strings.h" "SHELL:-include netinet/in.h")
target_link_libraries(acarsdec PRIVATE Threads::Threads)

# kr-aero: inmarsat-sniffer's jaero_dsp/ (JAERO's DSP without Qt, MIT) and the libcorrect it
# carries (its convolutional code only), built unchanged. Their assert()s stay in (-UNDEBUG): a
# broken invariant ends kr-aero, which the app starts again, rather than reading past a buffer.
set(JD ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/inmarsat-sniffer/jaero_dsp)
file(GLOB CORRECT_SRC ${JD}/libcorrect/src/convolutional/*.c)
add_library(correct OBJECT ${CORRECT_SRC})
target_include_directories(correct PRIVATE ${JD}/libcorrect/include)
target_compile_options(correct PRIVATE -O3 -w -UNDEBUG)
add_library(jaero OBJECT ${JD}/DSP.cpp ${JD}/aerol.cpp ${JD}/mskdemodulator.cpp ${JD}/oqpskdemodulator.cpp
    ${JD}/coarsefreqestimate.cpp ${JD}/fftrwrapper.cpp ${JD}/fftwrapper.cpp ${JD}/jfft.cpp ${JD}/jconvolutionalcodec.cpp)
target_include_directories(jaero PRIVATE ${JD} ${JD}/libcorrect/include)
target_compile_options(jaero PRIVATE -O3 -w -UNDEBUG)
set_target_properties(jaero PROPERTIES CXX_STANDARD 17)
program(kraero ${CMAKE_CURRENT_SOURCE_DIR}/../kraero.cpp $<TARGET_OBJECTS:jaero> $<TARGET_OBJECTS:correct>)
target_include_directories(kraero PRIVATE ${JD} ${JD}/libcorrect/include)
target_compile_options(kraero PRIVATE -O3 -Wall -Wextra -Wno-unused-parameter -UNDEBUG)
set_target_properties(kraero PROPERTIES CXX_STANDARD 17)
