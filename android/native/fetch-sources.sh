#!/bin/sh
# Fetch the native sources at the versions sources.env pins, into third_party/, and patch librtlsdr
# so that it opens a device from the file descriptor Android's USB host API hands an app,
# iridium-sniffer for the app's output (--kr-json) and FFTW's CMake for NEON.
# Run again after changing sources.env: a source at another version is fetched afresh.
#
# SPDX-License-Identifier: GPL-2.0-or-later
set -eu
here=$(cd "$(dirname "$0")" && pwd)
. "$here/sources.env"
tp="$here/third_party"
mkdir -p "$tp"

fetch() { # name repo ref: a tag, or a full commit id
    dir="$tp/$1"
    if [ -f "$dir/.fetched" ] && [ "$(cat "$dir/.fetched")" = "$3" ]; then
        return
    fi
    rm -rf "$dir"
    if printf '%s' "$3" | grep -Eq '^[0-9a-f]{40}$'; then
        # A commit: fetched by its id (GitHub serves any commit of a repository this way)
        git init -q "$dir"
        git -C "$dir" fetch -q --depth 1 "$2" "$3"
        git -C "$dir" -c advice.detachedHead=false checkout -q FETCH_HEAD
        [ "$(git -C "$dir" rev-parse HEAD)" = "$3" ] || { echo "$1: fetched the wrong commit" >&2; exit 1; }
    else
        git -c advice.detachedHead=false clone -q --depth 1 --branch "$3" "$2" "$dir"
    fi
    echo "$3" > "$dir/.fetched"
    echo "fetched $1 $3"
}

# name url sha256: a release tarball, checked, unpacked without its top directory
fetch_tarball() {
    dir="$tp/$1"
    if [ -f "$dir/.fetched" ] && [ "$(cat "$dir/.fetched")" = "$3" ]; then
        return
    fi
    rm -rf "$dir" "$dir.tar.gz"
    curl -fsSL -o "$dir.tar.gz" "$2"
    got=$( (sha256sum "$dir.tar.gz" 2> /dev/null || shasum -a 256 "$dir.tar.gz") | cut -d' ' -f1)
    if [ "$got" != "$3" ]; then
        rm -f "$dir.tar.gz"
        echo "$1: $2 is not the file sources.env pins (SHA-256 $got, not $3)" >&2
        exit 1
    fi
    mkdir -p "$dir"
    tar -xzf "$dir.tar.gz" -C "$dir" --strip-components=1
    rm -f "$dir.tar.gz"
    echo "$3" > "$dir/.fetched"
    echo "fetched $1 $2"
}

# A source patched with an older version of its patch (.patched holds the patch's SHA-256) is
# fetched afresh, and patched again; so is an FFTW marked patched whose CMakeLists.txt has no
# ENABLE_NEON (an earlier version of this script, run inside a checkout, skipped the patch)
for p in iridium-sniffer:iridium-sniffer-kr fftw:fftw-cmake-neon; do
    d=$tp/${p%%:*}
    if [ -f "$d/.patched" ] && [ "$(cat "$d/.patched")" != "$(sha256sum "$here/patches/${p#*:}.patch" | cut -d' ' -f1)" ]; then
        rm -rf "$d"
    fi
done
if [ -f "$tp/fftw/.patched" ] && ! grep -q ENABLE_NEON "$tp/fftw/CMakeLists.txt"; then
    rm -rf "$tp/fftw"
fi

fetch libusb "$LIBUSB_REPO" "$LIBUSB_REF"
fetch rtl-sdr "$RTLSDR_REPO" "$RTLSDR_REF"
fetch rtl_433 "$RTL433_REPO" "$RTL433_REF"
fetch dump978 "$DUMP978_REPO" "$DUMP978_REF"
fetch RS "$RS_REPO" "$RS_REF"
fetch dumpvdl2 "$DUMPVDL2_REPO" "$DUMPVDL2_REF"
fetch libacars "$LIBACARS_REPO" "$LIBACARS_REF"
fetch acarsdec "$ACARSDEC_REPO" "$ACARSDEC_REF"
fetch cJSON "$CJSON_REPO" "$CJSON_REF"
fetch dumphfdl "$DUMPHFDL_REPO" "$DUMPHFDL_REF"
fetch liquid-dsp "$LIQUIDDSP_REPO" "$LIQUIDDSP_REF"
fetch libconfig "$LIBCONFIG_REPO" "$LIBCONFIG_REF"
fetch iridium-sniffer "$IRIDIUM_REPO" "$IRIDIUM_REF"
fetch_tarball fftw "$FFTW_URL" "$FFTW_SHA256"
fetch inmarsat-sniffer "$AERO_REPO" "$AERO_REF"

# Applies patch $2 in third_party/$1 and checks that it took ($3 in $1/$4 afterwards). git apply
# looks for a repository from the directory up: FFTW, unpacked from a tarball, has none of its
# own, and inside this repository's checkout (CI, a clone) git apply would take the patch's paths
# as the checkout's, skip every file outside it, and still succeed. GIT_CEILING_DIRECTORIES stops
# the search at third_party/, so the patch applies to the plain files; the clones (rtl-sdr,
# iridium-sniffer) still find their own .git below it.
apply_patch() {
    (cd "$tp/$1" && GIT_CEILING_DIRECTORIES="$tp" git apply "$here/patches/$2.patch")
    if ! grep -q -- "$3" "$tp/$1/$4"; then
        echo "$1: patches/$2.patch did not apply ($3 is not in $4)" >&2
        exit 1
    fi
}
if [ ! -f "$tp/rtl-sdr/.patched" ]; then
    apply_patch rtl-sdr rtl-sdr-open-fd rtlsdr_open_fd include/rtl-sdr.h
    touch "$tp/rtl-sdr/.patched"
    echo "patched rtl-sdr"
fi
if [ ! -f "$tp/iridium-sniffer/.patched" ]; then
    apply_patch iridium-sniffer iridium-sniffer-kr kr_output.c CMakeLists.txt
    sha256sum "$here/patches/iridium-sniffer-kr.patch" | cut -d' ' -f1 > "$tp/iridium-sniffer/.patched"
    echo "patched iridium-sniffer"
fi
if [ ! -f "$tp/fftw/.patched" ]; then
    # not a git checkout: git apply works on plain files as well
    apply_patch fftw fftw-cmake-neon ENABLE_NEON CMakeLists.txt
    sha256sum "$here/patches/fftw-cmake-neon.patch" | cut -d' ' -f1 > "$tp/fftw/.patched"
    echo "patched fftw"
fi
