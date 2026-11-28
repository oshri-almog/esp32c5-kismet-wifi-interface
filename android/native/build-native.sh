#!/bin/sh
# Build the app's native parts for each ABI into out/jniLibs/<abi>/, where Gradle packages them:
#
#   libkrnative.so   JNI: libusb + patched librtlsdr + the rtl_tcp server (krnative.c), the ADS-B
#                    demodulator (adsb.c), the UAT decoder (uat.c + dump978) and the I/Q writer
#                    for decoders that run as programs of their own (iqsrc.c)
#   librtl_433.so    rtl_433, an executable. Android installs the APK's libraries with execute
#                    permission (the app has extractNativeLibs), and an app may run a program from
#                    its own library directory, but from nowhere else it can write.
#   libkrsonde.so, libdft_detect.so, librs41mod.so, libdfm09mod.so, libm10m20mod.so,
#   libimet4iq.so, libimet54mod.so, libmts01mod.so
#                    the radiosonde front end and rs1729's decoders, executables too (programs/)
#
# and out/assets/licenses/, which the APK carries and the app shows (Settings, Licences): the
# licence notice COPYING.md, SOURCES.txt (where the source of the APK's GPL programs is: this
# repository's commit, KR_SOURCE_REPO and KR_SOURCE_COMMIT or git's, with KR_SOURCE_DIRTY or git's
# status saying whether the build had changes of its own, and the upstream versions of
# sources.env: sources-txt.sh), and the GPL-2.0, GPL-3.0 and LGPL-2.1 texts, copied from the
# fetched sources.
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
ndk=${ANDROID_NDK_HOME:-$sdk/ndk/$NDK_VERSION}
[ -f "$ndk/build/cmake/android.toolchain.cmake" ] || { echo "no NDK at $ndk" >&2; exit 1; }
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
cp "$here/COPYING.md" "$lic/COPYING.md"
# where the source is: this repository's commit (and whether the build had changes of its own), the upstream versions
sh "$here/sources-txt.sh" > "$lic/SOURCES.txt"

for abi in $ABIS; do
    out="$here/out/jniLibs/$abi"
    mkdir -p "$out"
    common="-G Ninja -DCMAKE_TOOLCHAIN_FILE=$ndk/build/cmake/android.toolchain.cmake -DANDROID_ABI=$abi
            -DANDROID_PLATFORM=android-$API -DCMAKE_BUILD_TYPE=Release"

    # shellcheck disable=SC2086
    cmake -S "$here" -B "$here/build/$abi/krnative" $common > /dev/null
    cmake --build "$here/build/$abi/krnative" --parallel "$JOBS" > /dev/null
    cp "$here/build/$abi/krnative/libkrnative.so" "$out/"

    # rtl_433 without a driver of its own: it takes its samples from the app's rtl_tcp server.
    # android-compat.h stands in for what Android's C library lacks.
    # shellcheck disable=SC2086
    cmake -S "$here/third_party/rtl_433" -B "$here/build/$abi/rtl_433" $common \
        -DENABLE_RTLSDR=OFF -DENABLE_SOAPYSDR=OFF -DENABLE_OPENSSL=OFF \
        -DBUILD_TESTING=OFF -DBUILD_DOCUMENTATION=OFF \
        -DCMAKE_C_FLAGS="-include $here/android-compat.h" \
        -DCMAKE_EXE_LINKER_FLAGS="-s -Wl,-z,max-page-size=16384" > /dev/null
    cmake --build "$here/build/$abi/rtl_433" --target rtl_433 --parallel "$JOBS" > /dev/null
    cp "$here/build/$abi/rtl_433/src/rtl_433" "$out/librtl_433.so"

    # The radiosonde front end and the decoders it runs
    # shellcheck disable=SC2086
    cmake -S "$here/programs" -B "$here/build/$abi/programs" $common > /dev/null
    cmake --build "$here/build/$abi/programs" --parallel "$JOBS" > /dev/null
    for p in krsonde dft_detect rs41mod dfm09mod m10m20mod imet4iq imet54mod mts01mod; do
        cp "$here/build/$abi/programs/lib$p.so" "$out/"
    done

    echo "built $abi:"
    ls -l "$out"
done
