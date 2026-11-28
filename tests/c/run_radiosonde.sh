#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Builds and runs tests/c/test_radiosonde.cc: the record parser, keys and MAC addresses of the
# RADIOSONDE Kismet phy (kismet/radiosonde_records.h) on their own, with no Kismet but the
# nlohmann/json.hpp at the root of a Kismet source tree, and a C++20 compiler.
#
#     tests/c/run_radiosonde.sh KISMET_TREE [RECORD_FILE]
#
# RECORD_FILE is the hostile records' file, tests/sdr/radiosonde_hostile.jsonl by default. The test
# is built with every warning an error, then run; then built again with the address and undefined
# behaviour sanitizers, where the compiler has them, and run again, so that a read outside a
# string or an overflow fails the run instead of passing unseen. CXX picks another compiler.
#
# Exit status 0 when every check passed (the last line is ALL OK), 1 when one failed or the build
# did.

set -eu

HERE=$(cd "$(dirname "$0")" && pwd)
TREE=${1:?usage: $0 KISMET_TREE [RECORD_FILE]}
RECORDS=${2:-$HERE/../sdr/radiosonde_hostile.jsonl}
CXX=${CXX:-c++}

[ -f "$TREE/nlohmann/json.hpp" ] || { echo "$TREE has no nlohmann/json.hpp" >&2; exit 1; }

OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT

FLAGS="-std=gnu++20 -Wall -Wextra -Werror -I $HERE/../../kismet -I $TREE"

# shellcheck disable=SC2086
"$CXX" $FLAGS -O2 -o "$OUT/test_radiosonde" "$HERE/test_radiosonde.cc"
echo "== built with -Wall -Wextra -Werror"
"$OUT/test_radiosonde" "$RECORDS"

echo 'int main() { return 0; }' > "$OUT/probe.cc"
if "$CXX" -fsanitize=address,undefined -fno-sanitize-recover=all "$OUT/probe.cc" \
        -o "$OUT/probe" > /dev/null 2>&1 && "$OUT/probe"; then
    # shellcheck disable=SC2086
    "$CXX" $FLAGS -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all \
        -o "$OUT/test_radiosonde_san" "$HERE/test_radiosonde.cc"
    echo "== built with the address and undefined behaviour sanitizers"
    "$OUT/test_radiosonde_san" "$RECORDS"
else
    echo "no sanitizers here: the run above is the only one"
fi
