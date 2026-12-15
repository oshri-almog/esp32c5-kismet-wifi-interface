#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Builds and runs tests/c/test_adsb_ext.cc: the records of the ADS-B phy's extension,
# kismet/adsb_ext_records.h (the heard-via names, the MAC namespaces, the uat978 parser and those of
# the other aircraft links: vdl2, acars, hfdl, hfdl_gs, adsl, ogn, flarm, satcom, iridium_sat and
# iridium_activity), on their own, with no Kismet build: only a C++20 compiler and a Kismet source
# tree, for its nlohmann/json.hpp. The record files are tests/sdr/'s uat978, airband, hfdl, flarm,
# aero and iridium .jsonl and their _hostile.jsonl.
#
#     tests/c/run_adsb_ext.sh KISMET_TREE
#
# The test is built with every warning an error, and run again built with the address and
# undefined behaviour sanitizers where the compiler has them, so that a read outside a record fails
# the run instead of passing unseen. CXX picks another compiler.
#
# Exit status 0 when every check passed (the last line is ALL OK), 1 when one failed or the build
# did.

set -eu

HERE=$(cd "$(dirname "$0")" && pwd)
TREE=${1:?usage: $0 KISMET_TREE (for nlohmann/json.hpp)}
CXX=${CXX:-c++}
[ -f "$TREE/nlohmann/json.hpp" ] || { echo "$TREE has no nlohmann/json.hpp" >&2; exit 1; }

OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT

FLAGS="-std=gnu++20 -Wall -Wextra -Werror -I $HERE/../../kismet -I $TREE"

# shellcheck disable=SC2086
"$CXX" $FLAGS -O2 -o "$OUT/test_adsb_ext" "$HERE/test_adsb_ext.cc"
echo "test_adsb_ext.cc builds with -Wall -Wextra -Werror"
"$OUT/test_adsb_ext" "$HERE/../sdr"

# The sanitizers, when this compiler has them
echo 'int main() { return 0; }' > "$OUT/probe.cc"
if "$CXX" -fsanitize=address,undefined -fno-sanitize-recover=all "$OUT/probe.cc" \
        -o "$OUT/probe" > /dev/null 2>&1 && "$OUT/probe"; then
    # shellcheck disable=SC2086
    "$CXX" $FLAGS -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all \
        -o "$OUT/test_adsb_ext_san" "$HERE/test_adsb_ext.cc"
    echo "again, with the address and undefined behaviour sanitizers"
    "$OUT/test_adsb_ext_san" "$HERE/../sdr"
else
    echo "no address sanitizer here: reads outside a record are checked by the test alone"
fi
