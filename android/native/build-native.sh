#!/bin/sh
# Build the app's native parts for each ABI into out/jniLibs/<abi>/, where Gradle packages them:
#
#   libkrnative.so   JNI: libusb + patched librtlsdr + the rtl_tcp server (krnative.c), the ADS-B
#                    demodulator (adsb.c), the UAT decoder (uat.c + dump978), the FLARM-band
#                    decoder (flarm.c) and the I/Q writer for decoders that run as programs of
#                    their own (iqsrc.c)
#   librtl_433.so    rtl_433, an executable. Android installs the APK's libraries with execute
#                    permission (the app has extractNativeLibs), and an app may run a program from
#                    its own library directory, but from nowhere else it can write.
#   libkrsonde.so, libdft_detect.so, librs41mod.so, libdfm09mod.so, libm10m20mod.so,
#   libimet4iq.so, libimet54mod.so, libmts01mod.so
#                    the radiosonde front end and rs1729's decoders, executables too (programs/)
#   libdumpvdl2.so, libacarsdec.so
#                    the VDL Mode 2 and VHF ACARS decoders, executables too (programs/)
#   libdumphfdl.so   dumphfdl (HFDL) with libacars, liquid-dsp, FFTW and libconfig: one GPL-3.0
#                    executable too (hfdl/)
#   libiridium_sniffer.so
#                    iridium-sniffer (GPL-3.0-or-later) with FFTW (GPL-2.0-or-later) linked in,
#                    patched for the app (patches/iridium-sniffer-kr.patch), an executable; built
#                    with its own CMake, without its voice codec (AGPL-3.0), any SDR driver,
#                    libacars, ZMQ or a GPU
#   libkraero.so     the Inmarsat Aero decoder (kraero.cpp with JAERO's DSP), an executable too,
#                    with the C++ library linked in statically (programs/)
#
# and out/assets/licenses/, which the APK carries and the app shows (Settings, Licences): the
# licence notice COPYING.md, SOURCES.txt (where the source of the APK's GPL programs is: this
# repository's commit, KR_SOURCE_REPO and KR_SOURCE_COMMIT or git's, with KR_SOURCE_DIRTY or git's
# status saying whether the build had changes of its own, and the upstream versions of
# sources.env: sources-txt.sh), and the GPL-2.0, GPL-3.0 and LGPL-2.1 texts, the MIT notices of
# libacars and liquid-dsp and the BSD notices of libcsdr and asn1c, copied from the fetched sources; and out/assets/hfdl/systable.conf,
# dumphfdl's HFDL system table (the ground stations and their frequencies), which the app hands
# to dumphfdl and reads itself.
#
# Needs the NDK (ANDROID_NDK_HOME, or ndk/$NDK_VERSION under ANDROID_HOME) and CMake (cmake on the
# PATH, or the SDK's cmake/$CMAKE_VERSION). ABIS overrides the ABIs, "arm64-v8a" by default; JOBS
# the parallel compile jobs, 2 by default.
#
# SPDX-License-Identifier: GPL-2.0-or-later
set -eu
here=$(cd "$(dirname "$0")" && pwd)
NDK_VERSION=${NDK_VERSION:-27.2.12479018}
CMAKE_VERSION=${CMAKE_VERSION:-3.22.1}
ABIS=${ABIS:-arm64-v8a}
JOBS=${JOBS:-2}
API=26

sdk=${ANDROID_HOME:-${ANDROID_SDK_ROOT:-}}
# The pinned NDK when the SDK has it, whatever ANDROID_NDK_HOME says (a CI runner's image points
# it at an NDK of its own, a newer one), so that every build is made with the NDK the tests ran
# on; else ANDROID_NDK_HOME's
if [ -n "$sdk" ] && [ -f "$sdk/ndk/$NDK_VERSION/build/cmake/android.toolchain.cmake" ]; then
    ndk=$sdk/ndk/$NDK_VERSION
else
    ndk=${ANDROID_NDK_HOME:-$sdk/ndk/$NDK_VERSION}
fi
[ -f "$ndk/build/cmake/android.toolchain.cmake" ] || { echo "no NDK at $ndk" >&2; exit 1; }
echo "NDK: $ndk"
if [ -x "$sdk/cmake/$CMAKE_VERSION/bin/cmake" ]; then
    PATH="$sdk/cmake/$CMAKE_VERSION/bin:$PATH"
fi

sh "$here/fetch-sources.sh"

lic="$here/out/assets/licenses"
rm -rf "$lic"
mkdir -p "$lic"
cp "$here/third_party/rtl_433/COPYING" "$lic/GPL-2.0.txt"
cp "$here/third_party/RS/LICENSE" "$lic/GPL-3.0.txt"
cp "$here/third_party/libusb/COPYING" "$lic/LGPL-2.1.txt"
cp "$here/third_party/libacars/LICENSE.md" "$lic/MIT-libacars.txt"
cp "$here/third_party/liquid-dsp/LICENSE" "$lic/MIT-liquid-dsp.txt"
# the BSD notices a binary of theirs must carry: libcsdr's (dumphfdl's fastddc.c and libcsdr.c,
# fastddc.c's header between its /* and */) and asn1c's run-time in libacars (its README.md's text,
# and the one other copyright line its files carry, xer_support.c's)
sed -n '2,/^\*\//p' "$here/third_party/dumphfdl/src/fastddc.c" | sed '$d' > "$lic/BSD-libcsdr.txt"
{
    echo "asn1c's run-time, in libacars (libacars/asn1/), whose files say \"Redistribution and modifications"
    echo "are permitted subject to BSD license\". The licence, as libacars' README.md gives it:"
    echo
    sed -n '/^- asn1c, Copyright/,/^SUCH DAMAGE\.$/p' "$here/third_party/libacars/README.md" | sed 's/^- //; s/^  and contributors/and contributors/'
    echo
    echo "libacars/asn1/xer_support.c and xer_support.h also carry:"
    grep -h "X/IO Labs" "$here/third_party/libacars/libacars/asn1/xer_support.c" | sed 's/^ \* //'
} > "$lic/BSD-asn1c.txt"
for f in BSD-libcsdr.txt BSD-asn1c.txt; do
    grep -q "Redistributions in binary form must reproduce" "$lic/$f" || { echo "build-native: $f lacks its licence's conditions" >&2; exit 1; }
done
cp "$here/COPYING.md" "$lic/COPYING.md"
# where the source is: this repository's commit (and whether the build had changes of its own), the upstream versions
sh "$here/sources-txt.sh" > "$lic/SOURCES.txt"
rm -rf "$here/out/assets/hfdl"
mkdir -p "$here/out/assets/hfdl"
cp "$here/third_party/dumphfdl/etc/systable.conf" "$here/out/assets/hfdl/systable.conf"

for abi in $ABIS; do
    out="$here/out/jniLibs/$abi"
    mkdir -p "$out"
    common="-G Ninja -DCMAKE_TOOLCHAIN_FILE=$ndk/build/cmake/android.toolchain.cmake -DANDROID_ABI=$abi
            -DANDROID_PLATFORM=android-$API -DCMAKE_BUILD_TYPE=Release"
    # Assertions and debug strings name their source files by their path in this directory, not
    # the build machine's: the same programs from any checkout, and no home directory in the APK
    prefix="-ffile-prefix-map=$here/="

    # shellcheck disable=SC2086
    cmake -S "$here" -B "$here/build/$abi/krnative" $common -DCMAKE_C_FLAGS="$prefix" -DCMAKE_CXX_FLAGS="$prefix" > /dev/null
    cmake --build "$here/build/$abi/krnative" --parallel "$JOBS" > /dev/null
    cp "$here/build/$abi/krnative/libkrnative.so" "$out/"

    # rtl_433 without a driver of its own: it takes its samples from the app's rtl_tcp server.
    # android-compat.h stands in for what Android's C library lacks.
    # shellcheck disable=SC2086
    cmake -S "$here/third_party/rtl_433" -B "$here/build/$abi/rtl_433" $common \
        -DENABLE_RTLSDR=OFF -DENABLE_SOAPYSDR=OFF -DENABLE_OPENSSL=OFF \
        -DBUILD_TESTING=OFF -DBUILD_DOCUMENTATION=OFF \
        -DCMAKE_C_FLAGS="-include $here/android-compat.h $prefix" \
        -DCMAKE_EXE_LINKER_FLAGS="-s -Wl,-z,max-page-size=16384" > /dev/null
    cmake --build "$here/build/$abi/rtl_433" --target rtl_433 --parallel "$JOBS" > /dev/null
    cp "$here/build/$abi/rtl_433/src/rtl_433" "$out/librtl_433.so"

    # The radiosonde front end and the decoders it runs, the VDL2 and ACARS decoders, and the
    # Inmarsat Aero decoder (C++: the NDK's C++ library linked in, so the program needs no
    # libc++_shared.so beside it)
    # shellcheck disable=SC2086
    cmake -S "$here/programs" -B "$here/build/$abi/programs" $common -DANDROID_STL=c++_static \
        -DCMAKE_C_FLAGS="$prefix" -DCMAKE_CXX_FLAGS="$prefix" > /dev/null
    cmake --build "$here/build/$abi/programs" --parallel "$JOBS" > /dev/null
    for p in krsonde dft_detect rs41mod dfm09mod m10m20mod imet4iq imet54mod mts01mod dumpvdl2 acarsdec kraero; do
        cp "$here/build/$abi/programs/lib$p.so" "$out/"
    done

    # HFDL: dumphfdl and what it needs, one program
    # shellcheck disable=SC2086
    cmake -S "$here/hfdl" -B "$here/build/$abi/hfdl" $common -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
        -DCMAKE_C_FLAGS="$prefix" > /dev/null
    cmake --build "$here/build/$abi/hfdl" --target dumphfdl --parallel "$JOBS" > /dev/null
    cp "$here/build/$abi/hfdl/libdumphfdl.so" "$out/"

    # Iridium: FFTW, single precision (NEON on arm64), then iridium-sniffer linked with it.
    # The NDK's toolchain file searches only its sysroot: FFTW's directory is let in (BOTH), which
    # also lets in the build machine's /usr and /usr/local. So every optional package
    # iridium-sniffer looks for is turned off: the find_package ones by CMAKE_DISABLE_FIND_PACKAGE,
    # and libacars and libzmq, which it looks for with plain find_library/find_path when there is
    # no pkg-config, by their variables set to OFF beforehand (a STRING, which find_library takes
    # as already found and does not search again; a -NOTFOUND value it would). A libacars found
    # would be the build machine's, and an iridium-sniffer with libacars refuses --kr-json.
    # FFTW's assertions name their source files: by their path in this directory, not the build
    # machine's (the same program from any checkout)
    neon=""
    case $abi in arm64-v8a) neon="-DENABLE_NEON=ON" ;; esac
    # Unpatched FFTW does not know ENABLE_NEON and would only warn of it, building scalar codelets
    if [ -n "$neon" ] && ! grep -q ENABLE_NEON "$here/third_party/fftw/CMakeLists.txt"; then
        echo "third_party/fftw is not patched (no ENABLE_NEON): run fetch-sources.sh again" >&2
        exit 1
    fi
    fftw="$here/build/$abi/fftw-install"
    # shellcheck disable=SC2086
    # (FFTW 3.3.10 asks for CMake 3.0, which CMake 4 refuses without a policy minimum)
    cmake -S "$here/third_party/fftw" -B "$here/build/$abi/fftw" $common -DENABLE_FLOAT=ON $neon \
        -DCMAKE_C_FLAGS="$prefix" -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
        -DBUILD_SHARED_LIBS=OFF -DBUILD_TESTS=OFF -DDISABLE_FORTRAN=ON -DCMAKE_INSTALL_PREFIX="$fftw" > /dev/null
    cmake --build "$here/build/$abi/fftw" --parallel "$JOBS" > /dev/null
    cmake --install "$here/build/$abi/fftw" > /dev/null
    # shellcheck disable=SC2086
    cmake -S "$here/third_party/iridium-sniffer" -B "$here/build/$abi/iridium-sniffer" $common \
        -DFFTW_ROOT="$fftw" -DFFTW_USE_STATIC_LIBS=ON -DCMAKE_C_FLAGS="$prefix" \
        -DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=BOTH -DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=BOTH \
        -DENABLE_VOICE=OFF -DUSE_OPENCL=OFF -DUSE_VULKAN=OFF \
        -DCMAKE_DISABLE_FIND_PACKAGE_HackRF=ON -DCMAKE_DISABLE_FIND_PACKAGE_BladeRF=ON \
        -DCMAKE_DISABLE_FIND_PACKAGE_UHD=ON -DCMAKE_DISABLE_FIND_PACKAGE_SoapySDR=ON \
        -DCMAKE_DISABLE_FIND_PACKAGE_SDRplay=ON -DCMAKE_DISABLE_FIND_PACKAGE_Sidekiq=ON \
        -DCMAKE_DISABLE_FIND_PACKAGE_PkgConfig=ON -DCMAKE_DISABLE_FIND_PACKAGE_OpenCL=ON \
        -DCMAKE_DISABLE_FIND_PACKAGE_Vulkan=ON \
        -DLIBACARS_LIB:STRING=OFF -DLIBACARS_INC:STRING=OFF -DLIBZMQ_LIB:STRING=OFF -DLIBZMQ_INC:STRING=OFF \
        -DCMAKE_EXE_LINKER_FLAGS="-s -Wl,-z,max-page-size=16384" > /dev/null
    cmake --build "$here/build/$abi/iridium-sniffer" --target iridium-sniffer --parallel "$JOBS" > /dev/null
    cp "$here/build/$abi/iridium-sniffer/iridium-sniffer" "$out/libiridium_sniffer.so"

    echo "built $abi:"
    ls -l "$out"
done
