#!/bin/sh
# Writes SOURCES.txt, which the APK carries (assets/licenses/) and the app shows: where the source
# of the APK's GPL programs is. This repository's commit and URL come from KR_SOURCE_COMMIT and
# KR_SOURCE_REPO (build-env/build.sh sets them from the checkout), else from git, here; the
# upstream versions from sources.env.
#
# A commit is the APK's source only when the build had no changes of its own under android/. With
# any (KR_SOURCE_DIRTY=1, or, without KR_SOURCE_COMMIT, git's status of android/ here, untracked
# files too), SOURCES.txt says so, instead of pointing the source offer at a commit that does not
# hold what the APK was built from.
#
#   sh sources-txt.sh [CHECKOUT] > SOURCES.txt      CHECKOUT: a directory of the checkout (default: here)
#
# SPDX-License-Identifier: GPL-2.0-or-later
set -eu
here=$(cd "$(dirname "$0")" && pwd)
co=${1:-$here}
commit=${KR_SOURCE_COMMIT:-}
dirty=${KR_SOURCE_DIRTY:-}
if [ -z "$commit" ]; then
    commit=$(git -C "$co" rev-parse HEAD 2> /dev/null || true)
    if [ -n "$commit" ] && [ -z "$dirty" ]; then
        dirty=0
        top=$(git -C "$co" rev-parse --show-toplevel)
        # tracked changes and untracked files alike; what .gitignore names (builds, fetched sources) is not a change
        changes=$(git -C "$top" status --porcelain --untracked-files=normal -- android 2> /dev/null || echo "unknown")
        if [ -n "$changes" ]; then dirty=1; fi
    fi
fi
# a remote's URL, without any user or token in it
repo_url=${KR_SOURCE_REPO:-$(git -C "$co" config --get remote.origin.url 2> /dev/null | sed -E 's#://[^@/]*@#://#' || true)}
if [ -n "$commit" ] && [ "$dirty" = 1 ]; then
    at="commit $commit, but built with local changes under android/ that are not in that commit"
    at="$at (this APK's own source is not at that commit: ask whoever gave you the APK for it)"
elif [ -n "$commit" ]; then
    at="commit $commit"
else
    at="the commit the APK was built from (this build did not record it)"
fi
. "$here/sources.env"
cat << EOF
The source of this app's programs

The GPL programs in this APK (see "What is in the app") are built from:

- the repository ${repo_url:-of this app}, at $at:
  its android/native/ holds the app's native code, the patches (patches/), the glib
  shims (glibshim/, hfdl/glib/) and the build files;
- these upstream sources, which android/native/fetch-sources.sh fetches, unchanged but
  for the patches named:

  libusb    $LIBUSB_REPO at $LIBUSB_REF
  rtl-sdr   $RTLSDR_REPO at $RTLSDR_REF (patches/rtl-sdr-open-fd.patch)
  rtl_433   $RTL433_REPO at $RTL433_REF
  dump978   $DUMP978_REPO at $DUMP978_REF
  RS        $RS_REPO at $RS_REF
  dumpvdl2  $DUMPVDL2_REPO at $DUMPVDL2_REF (its glib calls: glibshim/)
  libacars  $LIBACARS_REPO at $LIBACARS_REF
  acarsdec  $ACARSDEC_REPO at $ACARSDEC_REF
  cJSON     $CJSON_REPO at $CJSON_REF
  dumphfdl  $DUMPHFDL_REPO at $DUMPHFDL_REF (with hfdl/glib, the app's)
  liquid-dsp $LIQUIDDSP_REPO at $LIQUIDDSP_REF
  libconfig $LIBCONFIG_REPO at $LIBCONFIG_REF
  iridium-sniffer
            $IRIDIUM_REPO at $IRIDIUM_REF
            (patches/iridium-sniffer-kr.patch)
  FFTW      $FFTW_URL, SHA-256 $FFTW_SHA256
            (patches/fftw-cmake-neon.patch)
  jaero_dsp $AERO_REPO at $AERO_REF
            (its jaero_dsp/ only: JAERO's DSP, MIT, and libcorrect, BSD-3-Clause)

A build of the repository's CI publishes this source next to the APK (the android-app-source
artifact). The GPL versions 2 and 3 entitle you to it.
EOF
