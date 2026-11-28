# The programs the app runs as processes of its own, each named lib<name>.so so that Android
# installs it with the app's libraries, where an app may run it (see librtl_433.so):
#
#   libkrsonde.so      the radiosonde front end (../krsonde.c, GPL-2.0-or-later, ours)
#   libdft_detect.so   rs1729/RS: tells a radiosonde's type             GPL-3.0
#   librs41mod.so, libdfm09mod.so, libm10m20mod.so, libimet54mod.so, libmts01mod.so, libimet4iq.so
#                      rs1729/RS: the decoders                           GPL-3.0
#
# The GPL-3.0 programs are only ever run as separate executables, never linked into the app's
# library (COPYING.md). Built as their Makefile builds them (-O3, demod_mod.c with -Ofast).
# build-native.sh runs this with the NDK's toolchain file, once per ABI; test/run-native-tests.sh
# builds the same sources for the PC.
#
# SPDX-License-Identifier: GPL-2.0-or-later
cmake_minimum_required(VERSION 3.18)
project(krprograms C)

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
