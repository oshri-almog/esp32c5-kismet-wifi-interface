# Licences of the Android app and what is in its APK

The app's APK is an **aggregate**: separate programs, each under its own licence, installed
together. Two kinds of part are in it:

- **The app's process**: the app's Kotlin code, the libraries it is built with, and its native
  library `libkrnative.so`, which the app loads (JNI). These run together in one process.
- **Programs of their own**: rtl_433, kr-sonde, rs1729's radiosonde decoders, dumpvdl2, acarsdec,
  dumphfdl, iridium-sniffer and kr-aero. The app starts
  each as a process of its own and talks to it only through its standard input and output (the
  samples in, lines of text out). The GNU GPL calls programs that communicate this way an
  aggregate, which does not extend one program's licence to the others
  (<https://www.gnu.org/licenses/gpl-faq.html#MereAggregation>).

So no one licence covers the APK as a whole; each part keeps its own, as listed here. The files in
`android/native/` are **GPL-2.0-or-later**, not MIT like the rest of this repository, but for
`patches/iridium-sniffer-kr.patch`, which is GPL-3.0-or-later like the program it changes. The app's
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
| `lib/arm64-v8a/libkrnative.so` | the app's native library: `krnative.c` (rtl_tcp server), `adsb.c` (ADS-B), `uat.c` (UAT), `flarm.c` (FLARM band: ADS-L, OGN, the FLARM clear header), `iqsrc.c` (the I/Q writer), linked with librtlsdr, libusb, dump978 and its FEC | **GPL-2.0-or-later** as a whole (below) | loaded into the app's process (JNI) |
| `lib/arm64-v8a/librtl_433.so` | rtl_433 25.12, with mongoose and jsmn compiled in | **GPL-2.0-only** as a whole: GPL-2.0-or-later code with mongoose, which is GPL-2.0 only (or a commercial licence), and jsmn, **MIT** (its notice below) | a process of its own |
| `lib/arm64-v8a/libkrsonde.so` | kr-sonde, the radiosonde front end (`krsonde.c`) | GPL-2.0-or-later | a process of its own |
| `lib/arm64-v8a/libdumphfdl.so` | dumphfdl 1.7.0, the HFDL decoder, linked with libacars, liquid-dsp, FFTW, libconfig and this directory's `hfdl/glib/` | **GPL-3.0-or-later** as a whole (below) | a process of its own |
| `assets/hfdl/systable.conf` | dumphfdl's HFDL system table (`etc/systable.conf`): the ground stations' names, locations and frequencies | data from dumphfdl's repository (GPL-3.0-or-later) | data the app and dumphfdl read |
| `lib/arm64-v8a/libdft_detect.so`, `librs41mod.so`, `libdfm09mod.so`, `libm10m20mod.so`, `libimet4iq.so`, `libimet54mod.so`, `libmts01mod.so` | rs1729/RS: radiosonde type detection and decoders | **GPL-3.0** | processes of their own, which kr-sonde starts |
| `lib/arm64-v8a/libdumpvdl2.so` | dumpvdl2 2.7.0, the VDL Mode 2 decoder, with libacars 2.2.3, the asn1c runtime both carry, Phil Karn's Reed-Solomon decoder and `glibshim/` (this directory) compiled in | **GPL-3.0-or-later** as a whole: dumpvdl2's own code GPL-3.0-or-later; libacars **MIT** and asn1c's runtime **BSD-2-Clause** (their notices below); the Reed-Solomon code LGPL; `glibshim/` GPL-2.0-or-later | a process of its own |
| `lib/arm64-v8a/libacarsdec.so` | acarsdec 4.7, the VHF ACARS decoder, with libacars 2.2.3 and cJSON 1.7.19 compiled in | **GPL-2.0-only** as a whole: acarsdec's files are under the GNU Library GPL version 2 (their headers) and its `LICENSE.md` is the GPL version 2; libacars and cJSON **MIT**, asn1c's runtime **BSD-2-Clause** (their notices below) | a process of its own |
| `lib/arm64-v8a/libiridium_sniffer.so` | iridium-sniffer (alphafox02), the Iridium burst detector, demodulator and decoder, with the app's patch, FFTW 3.3.10 linked in statically, and cJSON and two MIT headers compiled in; without its voice codec | **GPL-3.0-or-later** as a whole: its own code GPL-3.0-or-later, FFTW GPL-2.0-or-later, cJSON and the headers **MIT** (their notices below) | a process of its own |
| `lib/arm64-v8a/libkraero.so` | kr-aero, the Inmarsat Aero decoder (`kraero.cpp`), with JAERO's DSP as inmarsat-sniffer ports it (`jaero_dsp/`) and libcorrect's convolutional code compiled in | **GPL-3.0-or-later** as a whole, to be safe: `kraero.cpp` GPL-2.0-or-later; `jaero_dsp/` **MIT** and libcorrect **BSD-3-Clause** (their notices below), with one header of the port's that carries no notice of its own (below) | a process of its own |
| `assets/firmware/esp32c5/`, `assets/firmware/esp32s3/` (when bundled) | the sniffer firmware the app's flasher writes to ESP32 boards: this repository's `firmware/`, built with ESP-IDF v5.5.5 | the firmware's code MIT (this repository); ESP-IDF **Apache-2.0** (its `LICENSE`, the Wi-Fi, PHY and Bluetooth controller libraries' too), with third-party parts under their own permissive licences: lwIP and wpa_supplicant BSD-3-Clause, FreeRTOS MIT, NimBLE Apache-2.0 with its `NOTICE`, newlib's BSD-style licences and others, whose notices go with it in `assets/licenses/FIRMWARE-THIRD-PARTY.txt` (below) | data: never run on the phone, written to a board |
| `assets/licenses/` | this notice, `SOURCES.txt`, the GPL-2.0, GPL-3.0, LGPL-2.1, Apache-2.0, MIT and MPL-2.0 texts, libacars' and liquid-dsp's MIT notices (`MIT-libacars.txt`, `MIT-liquid-dsp.txt`), libcsdr's and asn1c's BSD notices (`BSD-libcsdr.txt`, `BSD-asn1c.txt`), and with the firmware, `FIRMWARE-THIRD-PARTY.txt` | | |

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
- **GPL-3.0 code is built only as programs of their own** (rs1729's decoders, dumpvdl2,
  dumphfdl, iridium-sniffer, kr-aero), never linked into `libkrnative.so`. That keeps the library
  GPL-2.0-or-later, and the decoders' licence apart from the rest of the app.
- **GPL-3.0 and GPL-2.0-only code never go into one program**: dumpvdl2 (GPL-3.0-or-later) and
  acarsdec (GPL-2.0-only) are two programs, each built with its own copy of libacars (MIT), and
  never linked with each other.
- **AGPL code is never built.** iridium-sniffer's voice codec (its `codec/` directory, AGPL-3.0)
  is left out of the app's build (`-DENABLE_VOICE=OFF`, which is upstream's default): the app
  decodes no voice.

## Each component

### libkrnative.so (GPL-2.0-or-later)

- `krnative.c`, `adsb.c`, `uat.c`, `flarm.c`, `iqsrc.c`: GPL-2.0-or-later (this directory, each
  file's SPDX line). `adsb.c` is the ADS-B demodulator of librtlsdr's `rtl_adsb` as Kismet's
  rtladsb capture helper adapted it (GPL-2.0-or-later); `uat.c` includes dump978's `dump978.c`
  unchanged. `flarm.c` is the app's own, written from the published protocol descriptions (EASA's
  ADS-L SRD-860 specification, the OGN wiki's OGN tracking protocol) and from facts (sync words,
  bit positions, check polynomials) read in SoftRF; it contains no code of SoftRF's or of any
  other project. It does not contain OGN's LDPC parity-check matrix, which exists only in
  SoftRF (GPL-3.0-or-later, from the unlicensed ogn-tracker): built for the APK, `flarm.c`
  cannot verify an OGN packet and never sends one (below, "Test tools").
- **librtlsdr** (osmocom rtl-sdr v2.0.3): GPL-2.0-or-later (its `src/librtlsdr.c` headers; its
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

### libdumpvdl2.so (GPL-3.0-or-later)

dumpvdl2 v2.7.0 (szpajder/dumpvdl2): its sources are GPL-3.0-or-later (`LICENSE`, the headers of
`src/dumpvdl2.c` and its other files). Built from its released source unchanged
(`programs/CMakeLists.txt`), with no SDR driver: it reads the dongle's samples from its standard
input. It compiles in:

- **libacars** v2.2.3 (szpajder/libacars), the ACARS and ARINC 622 decoder: **MIT** (its
  `LICENSE.md`; notice below).
- the **asn1c** runtime (Lev Walkin's ASN.1 compiler's skeleton files, in dumpvdl2's `src/asn1/`
  and libacars's `libacars/asn1/`): "Redistribution and modifications are permitted subject to
  BSD license" (their headers); asn1c's licence is the BSD 2-Clause licence, below.
- dumpvdl2's `src/libfec/`, Phil Karn's Reed-Solomon decoder: "May be used under the terms of the
  GNU Lesser General Public License (LGPL)" (its headers).
- `glibshim/` (this directory, GPL-2.0-or-later): the few GLib calls dumpvdl2 makes (a queue
  between its threads, a byte array), so that GLib is not needed on Android.

Combined, the program is GPL-3.0-or-later.

### libacarsdec.so (GPL-2.0-only)

acarsdec v4.7 (f00b4r0/acarsdec): its files' headers license them under the GNU Library General
Public License version 2, and its `LICENSE.md` is the GNU GPL version 2; the program as built is
taken as **GPL-2.0-only** (the Library GPL allows its code to be used under the GPL version 2).
Built from its released source unchanged (`programs/CMakeLists.txt`), reading the dongle's samples
from its standard input (its `--iqfile` input on `/proc/self/fd/0`), with **libacars** v2.2.3 (MIT, and
asn1c's BSD runtime) and **cJSON** v1.7.19 (DaveGamble/cJSON, MIT) compiled in. It is never built
into one program with dumpvdl2 or any other GPL-3.0 code.

The notices of the permissive parts, as their licences ask:

- libacars (`LICENSE.md`):

  ```text
  MIT License

  Copyright (c) 2018-2023 Tomasz Lemiech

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

- cJSON (`LICENSE`):

  ```text
  Copyright (c) 2009-2017 Dave Gamble and cJSON contributors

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

- the asn1c runtime (its files' headers: "Copyright (c) 2003, 2005 Lev Walkin
  <vlm@lionet.info>. All rights reserved. Redistribution and modifications are permitted subject
  to BSD license."), under asn1c's BSD 2-Clause licence:

  ```text
  Redistribution and use in source and binary forms, with or without
  modification, are permitted provided that the following conditions
  are met:
  1. Redistributions of source code must retain the above copyright
     notice, this list of conditions and the following disclaimer.
  2. Redistributions in binary form must reproduce the above copyright
     notice, this list of conditions and the following disclaimer in the
     documentation and/or other materials provided with the distribution.

  THIS SOFTWARE IS PROVIDED BY THE AUTHOR AND CONTRIBUTORS ``AS IS'' AND
  ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
  IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
  ARE DISCLAIMED.  IN NO EVENT SHALL THE AUTHOR OR CONTRIBUTORS BE LIABLE
  FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
  DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
  OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
  HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
  LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
  OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
  SUCH DAMAGE.
  ```

### libdumphfdl.so (GPL-3.0-or-later)

dumphfdl 1.7.0 (szpajder/dumphfdl, the tag `v1.7.0`), the HFDL decoder, built as one program
(`hfdl/CMakeLists.txt`) from its released source unchanged, and run by the app as a process of its
own: it reads the dongle's samples on its standard input and writes JSON lines on its output. Its
parts, all linked into it:

- **dumphfdl**: GPL-3.0-or-later (its files' SPDX lines; `LICENSE` is the GPL v3 text), with
  `src/spdu.c` GPL-2.0-or-later. Its `libcsdr.c` and `fastddc.c` (Andras Retzler's libcsdr,
  Copyright (c) 2014) are **BSD-3-Clause** (their headers; the notice and its conditions, which a
  binary must carry, are in the APK as `assets/licenses/BSD-libcsdr.txt`), `libcsdr_gpl.c`
  is GPL-3.0-or-later, and `libfec/viterbi27_port.c` (Phil Karn's) "may be used under the terms of
  the GNU Lesser General Public License".
- **libacars** 2.2.3 (szpajder/libacars): **MIT** (`LICENSE.md`, in the APK as
  `assets/licenses/MIT-libacars.txt`), with the asn1c run-time files in `libacars/asn1/` (Lev
  Walkin's, and X/IO Labs' in `xer_support.c`, "permitted subject to BSD license"): **BSD-2-Clause**,
  the text libacars' `README.md` gives, in the APK as `assets/licenses/BSD-asn1c.txt`. Built
  without zlib, libxml2 and Jansson.
- **liquid-dsp** 1.7.0 (jgaeddert/liquid-dsp): **MIT** (`LICENSE`, in the APK as
  `assets/licenses/MIT-liquid-dsp.txt`).
- **FFTW** 3.3.10 (the release tarball, `fftw.org`, pinned by its SHA-256 in `sources.env`):
  GPL-2.0-or-later (`COPYING`), single precision only.
- **libconfig** 1.8.3 (hyperrealm/libconfig): LGPL-2.1-or-later (its file headers; `COPYING.LIB`),
  its C library only.
- `hfdl/glib/` (this directory): a stand-in for the one part of GLib dumphfdl uses, its
  asynchronous queue (`GAsyncQueue`), on POSIX threads; GPL-2.0-or-later. No GLib code is in it or
  in the APK.

GPL-2.0-or-later, LGPL-2.1-or-later, MIT and BSD code may all be used under the GPL version 3, so
the program as a whole is GPL-3.0-or-later. It is never linked into `libkrnative.so`.

### libiridium_sniffer.so (GPL-3.0-or-later)

iridium-sniffer (alphafox02/iridium-sniffer) at commit 404c8ce (2026-11-14): its repository's
`LICENSE` is the GNU GPL version 3, and its files carry `SPDX-License-Identifier:
GPL-3.0-or-later`. Its burst detector, demodulator and frame output are ports of gr-iridium's
(Free Software Foundation, GPL-3.0-or-later, as their headers say); its SDR abstraction and
threading are adapted from Mike Ryan's ice9-bluetooth-sniffer (ICE9 Consulting LLC), which its
README names as GPL-2.0. ice9-bluetooth-sniffer's repository has the GNU GPL version 2 as its
`LICENSE`, and its files carry a copyright line alone: no version and no "or any later version"
is stated in them. The GPL version 2's section 9 says that where a program does not specify a
version number of the licence, the recipient may choose any version ever published by the Free
Software Foundation; this project reads the code that way and takes it under the GPL version 3,
so it can be combined into iridium-sniffer's GPL-3.0-or-later program. The app's build keeps that
code to the least all the same: of the ICE9-derived files only `sdr.h` (28 lines: sample-format constants and the sample
buffer's struct) is compiled in; the SDR drivers (`hackrf.c`, `bladerf.c`, `soapysdr.c`) and the
OpenCL code are not built, and the patch takes `main.c`'s include of `pthread_barrier.h` out
(nothing uses that barrier). The app builds it with:

- `patches/iridium-sniffer-kr.patch` (this directory, GPL-3.0-or-later): `-f -` reads the samples
  from its standard input, and `--kr-json` prints one JSON line per burst, ring alert, broadcast
  and ACARS block, of identifiers, positions and levels alone (`kr_output.c`, `kr_output.h`), and
  refuses to run with any output that carries more (voice, pager messages, SBD payloads, the web
  map, the feeds);
- none of its SDR drivers, GPU code, libacars or ZMQ (`build-native.sh` turns each off), and not
  its voice codec (`codec/`, AGPL-3.0-or-later, which upstream builds only with `-DENABLE_VOICE=ON`);
- **FFTW** 3.3.10 (<https://www.fftw.org/>, the release tarball, by its SHA-256 in `sources.env`),
  single precision, linked in statically: GPL-2.0-or-later (its `COPYING` and `COPYRIGHT`), with
  `patches/fftw-cmake-neon.patch` (GPL-2.0-or-later, this directory), which lets its CMake build
  use its own NEON code on arm64.

Combined, the program is a GPL-3.0-or-later work. It runs as a process of its own, reading the
dongle's samples from the app's pipe and printing lines of text, never linked into
`libkrnative.so`.

Three parts of it are by other authors, under the MIT License, whose notices go with every copy:

- **cJSON** (`cJSON.c`, `cJSON.h`), compiled in:

  ```text
  Copyright (c) 2009-2017 Dave Gamble and cJSON contributors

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

- **blocking_queue.h** and **fair_lock.h** (Felipe Einsfeld Kersting), compiled in, each with
  the same notice:

  ```text
  MIT License

  Copyright (c) 2020 Felipe Kersting

  Permission is hereby granted, free of charge, to any person obtaining a copy
  of this software and associated documentation files (the "Software"), to deal
  in the Software without restriction, including without limitation the rights
  to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
  copies of the Software, and to permit persons to whom the Software is
  furnished to do so, subject to the following conditions:

  The above copyright notice and this permission notice shall be included in all
  copies or substantial portions of the Software.

  THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
  IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
  FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
  AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
  LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
  OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
  SOFTWARE.
  ```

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

### libkraero.so (GPL-3.0-or-later as a whole)

kr-aero, the Inmarsat Aero decoder of the "Inmarsat Aero 1545 MHz" preset: `kraero.cpp` in this
directory (GPL-2.0-or-later), compiled with these files of alphafox02/inmarsat-sniffer at commit
38b6422 (2026-10-19), unchanged (`programs/CMakeLists.txt`):

- `jaero_dsp/`: `DSP.cpp`, `aerol.cpp`, `mskdemodulator.cpp`, `oqpskdemodulator.cpp`,
  `coarsefreqestimate.cpp`, `fftrwrapper.cpp`, `fftwrapper.cpp`, `jfft.cpp`,
  `jconvolutionalcodec.cpp` and their headers: JAERO's demodulators and decoder (Jonathan Olds,
  <https://github.com/jontio/JAERO>), made free of Qt by inmarsat-sniffer. The directory's
  `LICENSE` is the MIT License, and each of these files' header says MIT, but `DSP.h`'s, which
  carries JAERO's copyright line alone (the directory's `LICENSE` covers it). inmarsat-sniffer's own
  licence (its top-level `LICENSE`) is GPL-3.0-or-later; none of its other files is built.
  One header the port added, `jaero_dsp/hilbert_usb.h` (a Hilbert filter after SDRReceiver's, MIT),
  carries no notice of its own: it may be under the repository's GPL-3.0-or-later rather than the
  directory's MIT. kr-aero is therefore distributed under the GPL version 3 or later as a whole,
  which `kraero.cpp`'s GPL-2.0-or-later allows; it runs as a process of its own, as rs1729's
  programs do, and is never linked into `libkrnative.so`.
- `jaero_dsp/libcorrect/src/convolutional/` and its headers: libcorrect's convolutional code
  (Viterbi decoder), BSD-3-Clause; its Reed-Solomon code is not built.

jaero_dsp's MIT notice, from its `LICENSE`:

```text
The MIT License (MIT)

Copyright (c) 2015-2019 Jonathan Olds

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

libcorrect's BSD-3-Clause notice, from `jaero_dsp/libcorrect/LICENSE`:

```text
Copyright (c) 2016, Brian Armstrong
All rights reserved.

Redistribution and use in source and binary forms, with or without modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice, this list of conditions and the following disclaimer.

2. Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the following disclaimer in the documentation and/or other materials provided with the distribution.

3. Neither the name of the copyright holder nor the names of its contributors may be used to endorse or promote products derived from this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

kr-aero prints identifiers only (the aircraft's AES ID, the ground station, the ACARS
registration, label and block ID), never a message's text, and the app sends them only to the
user's own Kismet.

## The corresponding source

Every GPL program in the APK is built from this directory and the upstream sources that
`sources.env` pins, each to a tag or a full commit id:

- this repository at the commit the APK was built from (`android/native/`: the app's native code,
  the patches (`patches/`: librtlsdr's, iridium-sniffer's and FFTW's), dumpvdl2's glib shim
  (`glibshim/`) and the build files `CMakeLists.txt`, `programs/CMakeLists.txt`,
  `hfdl/CMakeLists.txt` with `hfdl/glib/`, `build-native.sh`, `fetch-sources.sh`, `sources-txt.sh`,
  `sources.env`);
- libusb, rtl-sdr, rtl_433, dump978, RS, dumpvdl2, libacars, acarsdec, cJSON, dumphfdl,
  liquid-dsp, libconfig, iridium-sniffer, FFTW and inmarsat-sniffer at the versions in
  `sources.env`, which `fetch-sources.sh` fetches into `third_party/` (FFTW as its release tarball,
  checked against its SHA-256).

The APK says so itself: `assets/licenses/SOURCES.txt` (`sources-txt.sh`) names the commit and the
versions. A build with changes of its own under `android/`, committed or not (`git status`,
untracked files too), is not at that commit: SOURCES.txt then says so, rather than point to a
commit that does not hold the APK's source. `assets/licenses/` holds the licences' texts, which
`build-native.sh` copies from the fetched sources (GPL-2.0 from rtl_433's `COPYING`, GPL-3.0 from
RS's `LICENSE`, LGPL-2.1 from libusb's `COPYING`, libacars' and liquid-dsp's MIT notices from
their `LICENSE.md` and `LICENSE`, libcsdr's BSD notice from dumphfdl's `src/fastddc.c` and asn1c's
from libacars' `README.md`; Apache-2.0 from ESP-IDF v5.5.5's `LICENSE`, MIT
from this repository's and MPL-2.0 from Debian's, in `app/src/main/assets/licenses/`), and with
the firmware, its third-party notices (`build-env/bundle-firmware.sh`).
The repository's CI build (`.github/workflows/android.yml`) uploads the source next to the APK, as
the `android-app-source` artifact: the repository at that commit and `third_party/` as fetched.

Whoever distributes the APK must give its recipients this source, or a written offer of it, as
the GPL versions 2 and 3 require; a release of the APK should carry or link to these sources at
the same commits.

## Test tools and test data

- `test/` (`adsb_test.c`, `uat_test.c`, `flarm_test.c`, `iqmix.c`, `aeromix.c`,
  `ogg2s16.c`, `airband_iq.c`, `glibshim_test.c`, `dongle_test.c`, `jni_host.c` and their
  stand-ins in `test/stub/`, the simulated dongle `rtlsdr_sim.c` among them, `check.py`,
  `flarm_contract.py`, `ogn-ldpc-table.sh`, `run-native-tests.sh`): GPL-2.0-or-later, this
  directory. They are built only on a PC, for the tests, and are not in the APK. No signal
  generator of a band anyone could be misled on is among them: the UAT tests take dump978's
  sample frames as text, and a UAT synthesiser runs only when a tester gives one of their own
  (`UAT_SYNTH`).
- `test/flarm-packets.txt` and its `.expected` outputs: packet fixtures of this directory
  (GPL-2.0-or-later), with test identities and positions near 0N 0E, no recording of real traffic.
- OGN's LDPC table: `test/ogn-ldpc-table.sh` fetches SoftRF's `ldpc.cpp` at the commit it pins
  (`SOFTRF_REF`, 06a2eb35; not in `sources.env`, as nothing of SoftRF is in the APK) and writes `test/ogn_ldpc_table.h` (never committed;
  `.gitignore`), which only the PC test build of `flarm_test` includes (`-DKR_OGN_LDPC`). That
  program is then GPL-3.0-or-later as a whole; it is not distributed. The APK has no LDPC table
  (neither SoftRF's in a program of its own nor one of the app's own), so it leaves OGN packets
  unverified and sends none.
- Test data are not in the repository. The tests read dump978's `sample-data.txt.gz`, the RS
  repository's recordings (`rs41/wav/`, `imet/wav/`, `iq/dfmIQ.wav`), dumpvdl2's
  `test/vdl2_model_16b_1050kHz.wav` and acarsdec's `test.wav` from the pinned sources
  `fetch-sources.sh` fetches, and JAERO's sample recordings with stb_vorbis to read them (the
  kr-aero item below); none of them is shipped. radiosonde_auto_rx's sample recordings carry no licence: the tests
  use them only when given a local copy (`SONDE_SAMPLES`), and they are never committed or fetched
  by the build.
- HFDL: the tests feed dumphfdl's JSON lines to the app's adapter from fixtures (`app/src/test/`).
  `run-native-tests.sh` decodes a recording only when given one (`HFDL_TEST_IQ`); none is
  committed.
- No recording of Iridium signals, and nothing that makes one, is in the repository: the Iridium
  tests use JSON lines of the decoder's output, and run the decoder on its options and on 2 s of
  an idle dongle's samples (the same byte over and over, made by the test). gr-iridium's test recording (`test-data/prbs15-2M-20dB.sigmf-data`) carries no
  licence of its own (gr-iridium's code is GPL-3.0-or-later by its file headers; the repository
  has no licence file): the tests use it only when given a local copy (`IRIDIUM_SAMPLES`), and
  it is never committed or fetched by the build.
- kr-aero's tests fetch, at pinned commits and checked by their SHA-256, JAERO's sample
  recordings (`samples/10.5k_sample.ogg`, `samples/600bps_sample.ogg`; JAERO's repository, MIT)
  and stb_vorbis (`stb_vorbis.c`, public domain or MIT), with which `ogg2s16.c` reads them; none
  is in the repository or the APK. Synthetic Inmarsat Aero recordings are used only when given a
  local copy (`AERO_SAMPLES`): they are made outside this repository and never committed.
