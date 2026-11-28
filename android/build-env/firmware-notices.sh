#!/bin/sh
# Make firmware-notices.txt: the notices of the third-party parts the sniffer firmware links, which
# the APK carries with the firmware (bundle-firmware.sh puts it in as
# assets/licenses/FIRMWARE-THIRD-PARTY.txt). Their licences (BSD-3-Clause, MIT, Apache-2.0 with a
# NOTICE) ask that a binary come with its copyright lines, conditions and NOTICE files; this takes
# them from the ESP-IDF tree and the toolchains the firmware is built with, unchanged.
#
#   firmware-notices.sh OUT
#
# Run it in Espressif's image of the ESP-IDF version the firmware is built with (the image and
# digest of .github/workflows/android.yml and firmware.yml), from the repository's root:
#
#   docker run --rm -v "$PWD/android/build-env:/out" --entrypoint sh \
#       espressif/idf:v5.5.5@sha256:a9231d0697ab8f7517cc072e93b7c83e04907bfbfba80b6440d7dbbf90665cf2 \
#       /out/firmware-notices.sh /out/firmware-notices.txt
#
# and again whenever that version changes: bundle-firmware.sh refuses a firmware build of another
# ESP-IDF version than the notices name, and one that links a library they do not account for.
set -eu
[ $# -eq 1 ] || { echo "usage: $0 OUT" >&2; exit 2; }
out=$1
idf=${IDF_PATH:?the ESP-IDF tree, which Espressif images set}
tools=${IDF_TOOLS_PATH:-/opt/esp}/tools
version=$(git -C "$idf" describe --tags --exact-match 2> /dev/null || cat "$idf/version.txt")
c=$idf/components
rv=$(ls -d "$tools"/riscv32-esp-elf/*/riscv32-esp-elf | head -1)
xt=$(ls -d "$tools"/xtensa-esp-elf/*/xtensa-esp-elf | head -1)
toolchain=$(basename "$(dirname "$rv")")
for f in "$c/lwip/lwip/COPYING" "$c/wpa_supplicant/COPYING" "$c/wpa_supplicant/README" \
    "$c/freertos/FreeRTOS-Kernel/LICENSE.md" "$c/freertos/FreeRTOS-Kernel/tasks.c" \
    "$c/bt/host/nimble/nimble/NOTICE" "$c/bt/host/nimble/nimble/LICENSE" \
    "$c/bt/host/nimble/nimble/porting/nimble/include/os/queue.h" "$c/bt/host/nimble/nimble/porting/nimble/src/os_mbuf.c" \
    "$c/bt/controller/lib_esp32c5/esp32c5-bt-lib/NOTICE" "$c/heap/tlsf/tlsf.c" \
    "$c/xtensa/include/xtensa/hal.h" "$c/xtensa/xtensa_intr.c" "$rv/share/licenses/newlib/COPYING.NEWLIB" \
    "$rv/share/licenses/gcc/COPYING.RUNTIME" "$idf/docs/en/COPYRIGHT.rst" "$c/mbedtls/mbedtls/LICENSE"; do
    [ -f "$f" ] || { echo "$f is not there: is this ESP-IDF tree the one the firmware is built with?" >&2; exit 1; }
done
# the ESP32-S3's toolchain carries the same newlib notice
cmp -s "$rv/share/licenses/newlib/COPYING.NEWLIB" "$xt/share/licenses/newlib/COPYING.NEWLIB" ||
    { echo "the two toolchains' COPYING.NEWLIB differ: carry both" >&2; exit 1; }

# A copyright notice in a C comment, from its "Copyright" line to the end of its MIT text, or of
# its BSD text
notice_block() {
    awk -v end="$2" '/Copyright \(c\)/ { on = 1 } on { sub(/^[ \t]*\*?[ \t]?/, ""); print } on && index($0, end) { exit }' "$1"
}
mit_block() { notice_block "$1" "DEALINGS IN THE SOFTWARE"; }
bsd_block() { notice_block "$1" "SUCH DAMAGE"; }
section() { printf '\n\n==============================================================================\n%s\n==============================================================================\n\n' "$1"; }

{
    cat << EOF
Third-party notices of the sniffer firmware in this app (assets/firmware/)
==========================================================================

ESP-IDF: $version
Toolchain: $toolchain (riscv32-esp-elf for the ESP32-C5, xtensa-esp-elf for the ESP32-S3)

The app carries the sniffer firmware its flasher writes to ESP32 boards (assets/firmware/: the
ESP32-C5 build, and the ESP32-S3 build when it is bundled). The phone never runs it. It is this
repository's firmware/ (MIT: MIT.txt), built with Espressif's ESP-IDF $version and its
toolchain. Espressif's own code in it, its prebuilt Wi-Fi, PHY and Bluetooth controller libraries
among them, is under the Apache License 2.0 (Apache-2.0.txt): ESP-IDF's LICENSE, and the LICENSE
files of components/esp_wifi/lib, components/esp_phy/lib and
components/bt/controller/lib_esp32c3_family.

The firmware also links these parts by other authors (the builds' link maps); their notices
follow, as ESP-IDF $version and its toolchain carry them:

 1. lwIP, the TCP/IP stack (liblwip.a): BSD-3-Clause.
 2. wpa_supplicant and hostapd (libwpa_supplicant.a): BSD-3-Clause. It also holds Fast PBKDF2,
    Copyright (C) 2015 Joseph Birr-Pixton, under the CC0 Public Domain Dedication.
 3. The FreeRTOS kernel (libfreertos.a): MIT.
 4. Apache Mynewt NimBLE, the Bluetooth LE host (libbt.a), and the ESP32-C5's Bluetooth LE
    controller (libble_app.a), which derives from it: Apache-2.0 (Apache-2.0.txt), with their
    NOTICE files and NimBLE's notes on the code it bundles.
 5. Mbed TLS (libmbedcrypto.a, libmbedtls.a, libmbedx509.a): Apache-2.0 (Apache-2.0.txt), which
    the firmware takes it under (it is Apache-2.0 OR GPL-2.0-or-later). It has no NOTICE file.
 6. newlib, the C library (libc.a, libm.a), from the toolchain: the licences in COPYING.NEWLIB.
 7. TLSF, the heap allocator (libheap.a; in the ESP32-S3 build, as the ESP32-C5 has its own in
    ROM): BSD-3-Clause.
 8. The Xtensa port and HAL (libxtensa.a, libxt_hal.a; in the ESP32-S3 build): MIT.
 9. FreeBSD net80211, from which parts of Espressif's Wi-Fi library (libnet80211.a) derive:
    "Copyright (C) 2004-2008 Sam Leffler, Errno Consulting and licensed under the BSD License",
    as ESP-IDF's COPYRIGHT.rst (below) gives it; ESP-IDF carries no other text of it.
10. The GCC runtime (libgcc.a, libstdc++.a): GPL-3.0 with the GCC Runtime Library Exception,
    which puts no condition on a firmware compiled with GCC; its text is here for reference.

Last comes ESP-IDF's own list of the third-party code a firmware may hold, docs/en/COPYRIGHT.rst.
EOF
    section "1. lwIP: components/lwip/lwip/COPYING"
    cat "$c/lwip/lwip/COPYING"
    section "2. wpa_supplicant and hostapd: components/wpa_supplicant/COPYING and README"
    cat "$c/wpa_supplicant/COPYING"
    printf '\n'
    cat "$c/wpa_supplicant/README"
    section "3. The FreeRTOS kernel: components/freertos/FreeRTOS-Kernel (its copyright line, from tasks.c, and LICENSE.md)"
    grep -m1 "FreeRTOS Kernel V" "$c/freertos/FreeRTOS-Kernel/tasks.c" | sed 's/^[ \t]*\*[ \t]*//'
    grep -m1 "Copyright (C)" "$c/freertos/FreeRTOS-Kernel/tasks.c" | sed 's/^[ \t]*\*[ \t]*//'
    printf '\n'
    cat "$c/freertos/FreeRTOS-Kernel/LICENSE.md"
    section "4. Apache Mynewt NimBLE: components/bt/host/nimble/nimble/NOTICE"
    cat "$c/bt/host/nimble/nimble/NOTICE"
    printf '\nNimBLE'"'"'s LICENSE, after the Apache License 2.0 (Apache-2.0.txt), on the code it bundles:\n\n'
    sed -n '/^This product bundles/,$p' "$c/bt/host/nimble/nimble/LICENSE"
    printf '\nThe notices of those of them in the firmware: porting/nimble/include/os/queue.h\n\n'
    bsd_block "$c/bt/host/nimble/nimble/porting/nimble/include/os/queue.h"
    printf '\nporting/nimble/src/os_mbuf.c, which derives from FreeBSD\n\n'
    bsd_block "$c/bt/host/nimble/nimble/porting/nimble/src/os_mbuf.c"
    printf '\nThe ESP32-C5'"'"'s Bluetooth LE controller: components/bt/controller/lib_esp32c5/esp32c5-bt-lib/NOTICE\n\n'
    cat "$c/bt/controller/lib_esp32c5/esp32c5-bt-lib/NOTICE"
    printf '\n'
    section "5. Mbed TLS: components/mbedtls/mbedtls/LICENSE (its first lines; the Apache License 2.0 is Apache-2.0.txt)"
    sed '/^The full text/,$d' "$c/mbedtls/mbedtls/LICENSE"
    section "6. newlib: the toolchain's share/licenses/newlib/COPYING.NEWLIB"
    cat "$rv/share/licenses/newlib/COPYING.NEWLIB"
    section "7. TLSF: components/heap/tlsf (tlsf.c's SPDX lines, and the BSD-3-Clause they name)"
    holder=$(sed -n 's/^.*SPDX-FileCopyrightText:[ \t]*//p' "$c/heap/tlsf/tlsf.c" | head -1)
    grep -q "SPDX-License-Identifier: BSD-3-Clause" "$c/heap/tlsf/tlsf.c" || { echo "tlsf.c is no longer BSD-3-Clause" >&2; exit 1; }
    cat << EOF
Copyright (c) $holder
All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice, this
   list of conditions and the following disclaimer.

2. Redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.

3. Neither the name of the copyright holder nor the names of its
   contributors may be used to endorse or promote products derived from
   this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
EOF
    section "8. The Xtensa HAL and port: components/xtensa/include/xtensa/hal.h (libxt_hal.a) and components/xtensa/xtensa_intr.c (libxtensa.a)"
    mit_block "$c/xtensa/include/xtensa/hal.h"
    printf '\n'
    mit_block "$c/xtensa/xtensa_intr.c"
    section "10. The GCC Runtime Library Exception: the toolchain's share/licenses/gcc/COPYING.RUNTIME"
    cat "$rv/share/licenses/gcc/COPYING.RUNTIME"
    section "ESP-IDF $version: docs/en/COPYRIGHT.rst"
    cat "$idf/docs/en/COPYRIGHT.rst"
} > "$out.tmp"
mv "$out.tmp" "$out"
echo "$out: $(wc -c < "$out") bytes, the notices of ESP-IDF $version and $toolchain"
