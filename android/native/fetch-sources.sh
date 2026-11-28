#!/bin/sh
# Fetch the native sources at the versions sources.env pins, into third_party/, and patch librtlsdr
# so that it opens a device from the file descriptor Android's USB host API hands an app.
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

fetch libusb "$LIBUSB_REPO" "$LIBUSB_REF"
fetch rtl-sdr "$RTLSDR_REPO" "$RTLSDR_REF"
fetch rtl_433 "$RTL433_REPO" "$RTL433_REF"
fetch dump978 "$DUMP978_REPO" "$DUMP978_REF"
fetch RS "$RS_REPO" "$RS_REF"

if [ ! -f "$tp/rtl-sdr/.patched" ]; then
    (cd "$tp/rtl-sdr" && git apply "$here/patches/rtl-sdr-open-fd.patch")
    touch "$tp/rtl-sdr/.patched"
    echo "patched rtl-sdr"
fi
