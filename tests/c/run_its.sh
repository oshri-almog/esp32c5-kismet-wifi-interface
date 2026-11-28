#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Builds and runs tests/c/test_its_decode.c: the ITS-G5 decoder of the ITSG5 Kismet phy,
# kismet/its_decode.c, on its own, with no Kismet tree and nothing else but a C compiler. The
# frames are the author's three esp32-c5-its test frames and ones the test builds, field by field,
# with their 802.11bd (NGV) forms: EPD framing, and the frames an 802.11p receiver delivers for an
# NGV PPDU, which the NGV signature tells; give it pcap files and it decodes every frame in them
# too, cut at every byte and with bytes changed at random (one with a bad FCS as an NGV PPDU), and
# with --dump prints a line for each frame to set beside tshark's.
#
#     tests/c/run_its.sh [--dump] [CAPTURE.pcap ...]
#
# The decoder is built as C99 with every warning an error, and the test with the address and
# undefined behaviour sanitizers where the compiler has them, so that a read outside a frame
# fails the run instead of passing unseen. It is compiled as C++ too, when there is a C++
# compiler, since it is meant to build as either. CC and CXX pick other compilers.
#
# Exit status 0 when every check passed (the last line is ALL OK), 1 when one failed or the build
# did.

set -eu

HERE=$(cd "$(dirname "$0")" && pwd)
SRC="$HERE/../../kismet/its_decode.c"
CC=${CC:-cc}
CXX=${CXX:-c++}

OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT

"$CC" -std=c99 -pedantic -Wall -Wextra -Werror -O2 -c "$SRC" -o "$OUT/its_decode.o"
if command -v "$CXX" > /dev/null 2>&1; then
    "$CXX" -x c++ -std=c++17 -Wall -Wextra -Werror -O2 -c "$SRC" -o "$OUT/its_decode_cxx.o"
    echo "its_decode.c builds as C99 and as C++"
else
    echo "its_decode.c builds as C99 ($CXX not found, not tried as C++)"
fi

# The sanitizers, when this compiler has them: a frame read past its end then stops the run
SANITIZE=
echo 'int main(void) { return 0; }' > "$OUT/probe.c"
if "$CC" -fsanitize=address,undefined -fno-sanitize-recover=all "$OUT/probe.c" \
        -o "$OUT/probe" > /dev/null 2>&1 && "$OUT/probe"; then
    SANITIZE="-fsanitize=address,undefined -fno-sanitize-recover=all"
else
    echo "no address sanitizer here: reads outside a frame are checked by the test alone"
fi

# shellcheck disable=SC2086
"$CC" -std=c99 -Wall -Wextra -g -O1 $SANITIZE -o "$OUT/test_its_decode" \
    "$HERE/test_its_decode.c" "$SRC"
"$OUT/test_its_decode" "$@"
