# Licences of the Android app and what is in its APK

The app's APK is an **aggregate**: separate programs, each under its own licence, installed
together. Two kinds of part are in it:

- **The app's process**: the app's Kotlin code, the libraries it is built with, and its native
  library `libkrnative.so`, which the app loads (JNI). These run together in one process.
- **Programs of their own**: rtl_433, kr-sonde and rs1729's radiosonde decoders. The app starts
  each as a process of its own and talks to it only through its standard input and output (the
  samples in, lines of text out). The GNU GPL calls programs that communicate this way an
  aggregate, which does not extend one program's licence to the others
  (<https://www.gnu.org/licenses/gpl-faq.html#MereAggregation>).

So no one licence covers the APK as a whole; each part keeps its own, as listed here. The files in
`android/native/` are **GPL-2.0-or-later**, not MIT like the rest of this repository. The app's
Kotlin sources (`android/app/`) are MIT, like the rest of the repository.

The app shows this notice, where the source is, and the licences' texts under Settings, Licences
(the APK's `assets/licenses/`).

## What is in the APK

| In the APK | What it is | Licence | How it runs |
|---|---|---|---|
| `classes*.dex`, `res/`, `resources.arsc`, `AndroidManifest.xml`: the app | `android/app/` (Kotlin, its resources and manifest), compiled with its libraries' resources | MIT | the app's process |
| `classes*.dex`: its libraries, and their files at the APK's root: `kotlin/` (Kotlin's `*.kotlin_builtins`), `DebugProbesKt.bin` and `META-INF/services/` (kotlinx.coroutines), `META-INF/*.version` (each AndroidX and kotlinx library's version), `assets/dexopt/` (AndroidX's baseline profiles, release builds) | Kotlin's standard library and kotlinx.coroutines, AndroidX (core, activity, lifecycle, Compose UI, foundation and Material 3, and the AndroidX libraries they use; `app/build.gradle.kts`), OkHttp 4.12.0 and Okio, JetBrains annotations | **Apache-2.0** (each one's Maven POM) | the app's process |
| `okhttp3/internal/publicsuffix/`: `publicsuffixes.gz` and its `NOTICE` | the Public Suffix List (<https://publicsuffix.org/list/public_suffix_list.dat>), compiled into a data file that OkHttp 4.12.0 ships in its jar and reads to tell a domain's registrable part | **MPL-2.0** (its `NOTICE`: "subject to the terms of the Mozilla Public License, v. 2.0") | data OkHttp reads, in the app's process |
| `META-INF/com/android/build/gradle/`, `META-INF/version-control-info.textproto` (release builds), `kotlin-tooling-metadata.json` | build metadata: the Android Gradle plugin's (`app-metadata.properties`, and the commit built), the Kotlin plugin's | data, no code | never run |
| `lib/arm64-v8a/libandroidx.graphics.path.so` | AndroidX graphics-path 1.0.1, a native part of Compose | **Apache-2.0** (its POM) | loaded into the app's process |
| `lib/arm64-v8a/libkrnative.so` | the app's native library: `krnative.c` (rtl_tcp server), `adsb.c` (ADS-B), `uat.c` (UAT), `iqsrc.c` (the I/Q writer), linked with librtlsdr, libusb, dump978 and its FEC | **GPL-2.0-or-later** as a whole (below) | loaded into the app's process (JNI) |
| `lib/arm64-v8a/librtl_433.so` | rtl_433 25.12, with mongoose and jsmn compiled in | **GPL-2.0-only** as a whole: GPL-2.0-or-later code with mongoose, which is GPL-2.0 only (or a commercial licence), and jsmn, **MIT** (its notice below) | a process of its own |
| `lib/arm64-v8a/libkrsonde.so` | kr-sonde, the radiosonde front end (`krsonde.c`) | GPL-2.0-or-later | a process of its own |
| `lib/arm64-v8a/libdft_detect.so`, `librs41mod.so`, `libdfm09mod.so`, `libm10m20mod.so`, `libimet4iq.so`, `libimet54mod.so`, `libmts01mod.so` | rs1729/RS: radiosonde type detection and decoders | **GPL-3.0** | processes of their own, which kr-sonde starts |
| `assets/firmware/esp32c5/`, `assets/firmware/esp32s3/` (when bundled) | the sniffer firmware the app's flasher writes to ESP32 boards: this repository's `firmware/`, built with ESP-IDF v5.5.5 | the firmware's code MIT (this repository); ESP-IDF **Apache-2.0** (its `LICENSE`, the Wi-Fi, PHY and Bluetooth controller libraries' too), with third-party parts under their own permissive licences: lwIP and wpa_supplicant BSD-3-Clause, FreeRTOS MIT, NimBLE Apache-2.0 with its `NOTICE`, newlib's BSD-style licences and others, whose notices go with it in `assets/licenses/FIRMWARE-THIRD-PARTY.txt` (below) | data: never run on the phone, written to a board |
| `assets/licenses/` | this notice, `SOURCES.txt`, the GPL-2.0, GPL-3.0, LGPL-2.1, Apache-2.0, MIT and MPL-2.0 texts, and with the firmware, `FIRMWARE-THIRD-PARTY.txt` | | |

### The app's process

The app's process holds MIT, Apache-2.0 and GPL-2.0-or-later code together (and OkHttp's MPL-2.0
data file, which is not code, used as OkHttp ships it). Apache-2.0 code cannot
be combined with code under the GPL version 2 only, but it can with the GPL version 3
(<https://www.gnu.org/licenses/license-list.html#apache2>); GPL-2.0-or-later code may be used under
version 3. The process as a whole can therefore be distributed under the GPL version 3, while each
part keeps its own licence.

This decides what may go where:

- `libkrnative.so` takes only code whose licence allows linking into a GPL-2.0-or-later library
  that shares a process with Apache-2.0 code: GPL-2.0-or-later, LGPL-2.1-or-later and permissive
  code, as today. **GPL-2.0-only code never goes into it**, as it shares the process with the
  Apache-2.0 libraries; such code, rtl_433 for one (mongoose), runs as a program of its own.
- **GPL-3.0 code is built only as programs of their own** (rs1729's decoders), never linked into
  `libkrnative.so`. That keeps the library GPL-2.0-or-later, and the decoders' licence apart from
  the rest of the app.

## Each component

### libkrnative.so (GPL-2.0-or-later)

- `krnative.c`, `adsb.c`, `uat.c`, `iqsrc.c`: GPL-2.0-or-later (this directory, each file's
  SPDX line). `adsb.c` is the ADS-B demodulator of librtlsdr's `rtl_adsb` as Kismet's rtladsb
  capture helper adapted it (GPL-2.0-or-later); `uat.c` includes dump978's `dump978.c` unchanged.
- **librtlsdr** (osmocom rtl-sdr v2.0.2): GPL-2.0-or-later (its `src/librtlsdr.c` headers; its
  `COPYING` is the GPL v2 text), with `patches/rtl-sdr-open-fd.patch` (GPL-2.0-or-later, this
  directory).
- **libusb** 1.0.29: LGPL-2.1-or-later (its `COPYING`, `libusb/core.c` header).
- **dump978** (mutability/dump978, commit c7c4ad2): GPL-2.0-or-later (its file headers;
  `LICENSE` is the GPL v2 text). Its `fec/` directory, the Reed-Solomon decoder of Phil Karn's
  fec-3.0.1: "may be used under the terms of the GNU Lesser General Public License" (its file
  headers; `fec/lesser.txt` is LGPL 2.1).

Combined in one library, these make `libkrnative.so` a GPL-2.0-or-later work.

### librtl_433.so (GPL-2.0-only)

rtl_433 25.12 (merbanan/rtl_433): its own sources are GPL-2.0-or-later (`COPYING`, the headers of
`src/rtl_433.c` and the decoders), but it compiles in `mongoose.c` (`src/CMakeLists.txt`), whose
header (`include/mongoose.h`) licenses it under the GPL version 2 only, or a commercial licence.
The program as built is therefore GPL-2.0-only. It runs as a process of its own, reading the
dongle from the app's rtl_tcp server, and is built from its released source unchanged, with
`android-compat.h` (this directory, GPL-2.0-or-later) included ahead of each of its files for a
function Android's C library lacks; `android-compat.h` is in no other part of the APK.

Two parts of it are by other authors:

- **mongoose** (Cesanta Software, `src/mongoose.c`, `include/mongoose.h`): the GPL version 2, as
  above. The amalgamation also holds Cesanta's own `common/` modules (`mg_mem.h`, `cs_base64.c`,
  `mbuf.c`, `str_util.c` and others), whose headers carry the Apache License 2.0; Cesanta holds
  those too, and `mongoose.h` licenses the whole amalgamation under the GPL version 2 (or its
  commercial licence), the terms it comes under here.
- **jsmn** (Serge Zaitsev's JSON parser, <https://github.com/zserge/jsmn>), compiled in from
  `src/jsmn.c` and `include/jsmn.h` (`src/CMakeLists.txt`; rtl_433 parses JSON with it in
  `data_tag.c` and `http_server.c`). Its files carry no notice in rtl_433's tree; upstream licenses
  it under the MIT License, which asks that its copyright and permission notice go with every
  copy. Here it is, from jsmn's `LICENSE`:

  ```text
  Copyright (c) 2010 Serge A. Zaitsev

  Permission is hereby granted, free of charge, to any person obtaining a copy
  of this software and associated documentation files (the "Software"), to deal
  in the Software without restriction, including without limitation the rights
  to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
  copies of the Software, and to permit persons to whom the Software is
  furnished to do so, subject to the following conditions:

  The above copyright notice and this permission notice shall be included in
  all copies or substantial portions of the Software.

  THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
  IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
  FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
  AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
  LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
  OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
  THE SOFTWARE.
  ```

  (The APK's `MIT.txt` is this repository's licence, with this repository's copyright line; the
  notice above is jsmn's.)

### libkrsonde.so (GPL-2.0-or-later)

`krsonde.c` in this directory: the radiosonde front end. It runs rs1729's programs below as
processes of their own, by fork and exec, and passes them samples through pipes; it contains no code
of theirs.

### rs1729/RS programs (GPL-3.0)

rs1729/RS at commit ce44855 (2026-11-13): `scan/dft_detect.c`, `demod/mod/` (`rs41mod.c`,
`dfm09mod.c`, `m10m20mod.c`, `imet54mod.c`, `mts01mod.c`, with `demod_mod.c` and
`bch_ecc_mod.c`) and `imet/imet4iq.c`. The repository's `LICENSE` is the GNU GPL version 3; its
files carry no notice of their own. Built unchanged (`programs/CMakeLists.txt`), each as a program
of its own, never linked into `libkrnative.so` or with any code of a licence that conflicts with
GPL-3.0.

### The app's libraries (Apache-2.0), and the Public Suffix List (MPL-2.0)

The libraries `app/build.gradle.kts` names, and theirs: `androidx.compose` (BOM 2024.12.01:
ui 1.7.6, material3 1.3.1, material-icons-core, ui-tooling-preview), `androidx.activity`
(activity-compose 1.9.3), `androidx.core` (core-ktx 1.15.0), `androidx.lifecycle`
(lifecycle-runtime-compose 2.8.7), `androidx.graphics` (graphics-path 1.0.1, with its native
library), `com.squareup.okhttp3` (okhttp 4.12.0), `com.squareup.okio` (okio 3.6.0),
`org.jetbrains.kotlin` (kotlin-stdlib), `org.jetbrains.kotlinx` (kotlinx-coroutines) and
`org.jetbrains` (annotations), with the libraries these depend on: more of AndroidX
(`androidx.collection`, `androidx.emoji2`, `androidx.profileinstaller`, `androidx.startup` and
others) and Guava's `com.google.guava` listenablefuture. Each one's Maven POM, or its parent's,
licenses it under the Apache License, Version 2.0. (Listed from the release build's runtime
classpath, `gradlew :app:dependencies --configuration releaseRuntimeClasspath`.)

OkHttp's jar also holds `okhttp3/internal/publicsuffix/publicsuffixes.gz`, the Public Suffix List
compiled into OkHttp's own format, with a `NOTICE` that puts it under the Mozilla Public License,
v. 2.0; Android's packaging copies both to the APK's root, unchanged. Its source form is the list
at <https://publicsuffix.org/list/public_suffix_list.dat>, from which OkHttp 4.12.0's build made it
(OkHttp's source: <https://github.com/square/okhttp> at the tag `parent-4.12.0`); the app does not
change it. The MPL-2.0 text is in the APK's `assets/licenses/MPL-2.0.txt` (Debian's
`/usr/share/common-licenses/MPL-2.0`, the licence as Mozilla publishes it).

### The bundled firmware

The sniffer firmware the app can flash (`build-env/bundle-firmware.sh` bundles the builds of
`firmware/`, when the build has them): this repository's code, MIT (`LICENSE`; the firmware's
origins are in `CREDITS.md`), linked with ESP-IDF v5.5.5, whose `LICENSE` is the Apache License
2.0, as is that of its prebuilt Wi-Fi, PHY and Bluetooth controller libraries. The app never runs
it; it writes it to a board.

It also links parts by other authors, whose licences ask that a binary come with their copyright
lines, conditions and `NOTICE` files: lwIP and wpa_supplicant (BSD-3-Clause), the FreeRTOS kernel
(MIT), Apache Mynewt NimBLE and the ESP32-C5's Bluetooth LE controller derived from it
(Apache-2.0, with their `NOTICE`s, and the BSD code NimBLE bundles), Mbed TLS (Apache-2.0),
newlib (its `COPYING.NEWLIB`), TLSF (BSD-3-Clause) and, on the ESP32-S3, the Xtensa HAL and port
(MIT). Their notices, unchanged from ESP-IDF v5.5.5 and its toolchain, with ESP-IDF's own list
(`docs/en/COPYRIGHT.rst`), are `build-env/firmware-notices.txt`, which `build-env/firmware-notices.sh`
makes in Espressif's image of that version. `bundle-firmware.sh` puts it in the APK with the
firmware, as `assets/licenses/FIRMWARE-THIRD-PARTY.txt`, and refuses a firmware build of another
ESP-IDF version, or one whose link maps show a library the notices do not account for, or a
build without its link maps (the app's and the bootloader's `.map`), whose libraries could not be
checked: the CI's firmware artifact uploads them for this (`.github/workflows/android.yml`).
`FIRMWARE_NOTICES_NO_MAP=1` bundles such a build anyway, for a local test; an APK to distribute
should not be built so.

## The corresponding source

Every GPL program in the APK is built from this directory and the upstream sources that
`sources.env` pins, each to a tag or a full commit id:

- this repository at the commit the APK was built from (`android/native/`: the app's native code,
  the patch and the build files `CMakeLists.txt`, `programs/CMakeLists.txt`, `build-native.sh`,
  `fetch-sources.sh`, `sources-txt.sh`, `sources.env`);
- libusb, rtl-sdr, rtl_433, dump978 and RS at the versions in `sources.env`, which
  `fetch-sources.sh` fetches into `third_party/`.

The APK says so itself: `assets/licenses/SOURCES.txt` (`sources-txt.sh`) names the commit and the
versions. A build with changes of its own under `android/`, committed or not (`git status`,
untracked files too), is not at that commit: SOURCES.txt then says so, rather than point to a
commit that does not hold the APK's source. `assets/licenses/` holds the licences' texts, which
`build-native.sh` copies from the fetched sources (GPL-2.0 from rtl_433's `COPYING`, GPL-3.0 from
RS's `LICENSE`, LGPL-2.1 from libusb's `COPYING`; Apache-2.0 from ESP-IDF v5.5.5's `LICENSE`, MIT
from this repository's and MPL-2.0 from Debian's, in `app/src/main/assets/licenses/`), and with
the firmware, its third-party notices (`build-env/bundle-firmware.sh`).
The repository's CI build (`.github/workflows/android.yml`) uploads the source next to the APK, as
the `android-app-source` artifact: the repository at that commit and `third_party/` as fetched.

Whoever distributes the APK must give its recipients this source, or a written offer of it, as
the GPL versions 2 and 3 require; a release of the APK should carry or link to these sources at
the same commits.

## Test tools and test data

- `test/` (`adsb_test.c`, `uat_test.c`, `uat_synth.c`, `iqmix.c`, `dongle_test.c`, `jni_host.c`
  and their stand-ins in `test/stub/`, the simulated dongle `rtlsdr_sim.c` among them, `check.py`,
  `run-native-tests.sh`): GPL-2.0-or-later, this directory. They are built only on a PC, for the
  tests, and are not in the APK.
- Test data are not in the repository. The tests read dump978's `sample-data.txt.gz` and the RS
  repository's recordings (`rs41/wav/`, `imet/wav/`, `iq/dfmIQ.wav`) from the pinned sources
  `fetch-sources.sh` fetches. radiosonde_auto_rx's sample recordings carry no licence: the tests
  use them only when given a local copy (`SONDE_SAMPLES`), and they are never committed or fetched
  by the build.
