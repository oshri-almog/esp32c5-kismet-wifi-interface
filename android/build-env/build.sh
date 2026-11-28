#!/bin/sh
# Build the app: the native parts, the bundled firmware (when there are firmware builds), the unit
# tests and the APK.
#
#   build.sh [REPO]             REPO: the repository's checkout, the current one by default
#
# In the build container (Dockerfile here) the checkout is mounted read-only at /src and the build
# runs on a copy in $WORK (/work), so nothing is written into the checkout:
#
#   docker run --rm -v "$PWD:/src:ro" -v "$PWD/android/dist:/out" esp32c5-kismet-android-build /src/android/build-env/build.sh /src
#
# Before the unit tests it runs the native decoders' tests on a PC build of them
# (native/test/run-native-tests.sh), which also leaves what the app's end-to-end tests need.
#
# FIRMWARE_BUILDS: ESP-IDF build directories of firmware/ to bundle, separated by spaces (default:
# firmware/build_c5 and firmware/build_s3 when they exist). The APK goes to $OUT (default:
# android/dist under the build tree).
set -eu
repo=$(cd "${1:-$(dirname "$0")/../..}" && pwd)
if [ -n "${WORK:-}" ]; then
    mkdir -p "$WORK"
    rsync -a --delete --exclude .gradle --exclude build --exclude app/firmware-assets \
        --exclude native/third_party --exclude native/out --exclude native/build \
        "$repo/android/" "$WORK/android/"
    tree=$WORK/android
else
    tree=$repo/android
fi

# Which source the APK is built from, for its licence notice (native/sources-txt.sh: SOURCES.txt),
# and whether the checkout has changes of its own under android/ (tracked or untracked files),
# which that commit then does not hold
if [ -z "${KR_SOURCE_COMMIT:-}" ]; then
    KR_SOURCE_COMMIT=$(git -C "$repo" rev-parse HEAD 2>/dev/null || true)
    export KR_SOURCE_COMMIT
    if [ -n "$KR_SOURCE_COMMIT" ] && [ -z "${KR_SOURCE_DIRTY:-}" ]; then
        KR_SOURCE_DIRTY=0
        if [ -n "$(git -C "$repo" status --porcelain --untracked-files=normal -- android 2>/dev/null || echo unknown)" ]; then
            KR_SOURCE_DIRTY=1
            echo "android/ has changes that are not committed: SOURCES.txt says this APK's source is not at $KR_SOURCE_COMMIT"
        fi
        export KR_SOURCE_DIRTY
    fi
fi
if [ -z "${KR_SOURCE_REPO:-}" ]; then
    KR_SOURCE_REPO=$(git -C "$repo" config --get remote.origin.url 2>/dev/null | sed -E 's#://[^@/]*@#://#' || true)
    export KR_SOURCE_REPO
fi
sh "$tree/native/build-native.sh"

# The native decoders on recordings, built for this machine (UAT, radiosondes): they also leave the
# PC builds the app's end-to-end tests run on. KR_NATIVE_TESTS=0 skips them (CI runs them as a
# step of their own first); without a C compiler they are skipped.
if [ "${KR_NATIVE_TESTS:-1}" != 0 ]; then
    if command -v cc > /dev/null 2>&1 && command -v python3 > /dev/null 2>&1; then
        sh "$tree/native/test/run-native-tests.sh"
    else
        echo "no C compiler or python3: the native decoder tests and the end-to-end tests are skipped"
    fi
fi

builds=${FIRMWARE_BUILDS:-}
if [ -z "$builds" ]; then
    for d in "$repo/firmware/build_c5" "$repo/firmware/build_s3"; do
        [ -f "$d/flasher_args.json" ] && builds="$builds $d"
    done
fi
rm -rf "$tree/app/firmware-assets"
if [ -n "$builds" ]; then
    # shellcheck disable=SC2086
    sh "$tree/build-env/bundle-firmware.sh" "$tree/app/firmware-assets" $builds
else
    echo "no firmware builds to bundle: the app's flasher will offer only the download and a file"
fi

# The version: git describe, as the firmware's; the version code, the commit count, so that each
# build installs over the one before it
if [ -z "${KR_VERSION_NAME:-}" ]; then
    KR_VERSION_NAME=$(git -C "$repo" describe --tags --always --dirty 2>/dev/null | sed 's/^v//')
    KR_VERSION_NAME=${KR_VERSION_NAME:-0.1.0-dev}
    export KR_VERSION_NAME
fi
if [ -z "${KR_VERSION_CODE:-}" ]; then
    KR_VERSION_CODE=$(git -C "$repo" rev-list --count HEAD 2>/dev/null || echo 1)
    export KR_VERSION_CODE
fi
cd "$tree"
chmod +x gradlew
./gradlew --no-daemon --console=plain testDebugUnitTest assembleRelease

out=${OUT:-$tree/dist}
mkdir -p "$out"
cp app/build/outputs/apk/release/app-release.apk "$out/kismet-remote-$KR_VERSION_NAME.apk"
echo "APK: $out/kismet-remote-$KR_VERSION_NAME.apk"
