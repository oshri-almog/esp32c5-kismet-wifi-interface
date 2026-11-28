#!/bin/sh
# Builds tests/c/test_firmware.c, which is the firmware's own source (firmware/main/esp32c5_sniffer.c, included
# as it is) with stand-ins for ESP-IDF, FreeRTOS and NimBLE (tests/c/fw_host.h), three times: the ESP32-C5 as
# sdkconfig.defaults has it, the ESP32-S3 (no 5 GHz, so no ITS-G5 and no NGV detector) and the C5 built
# without control frames. All three with the address and undefined behaviour sanitizers, so that a read past
# what the Wi-Fi driver hands over stops the run. Then tests/c/test_firmware.py runs them and checks the
# stream the firmware writes to the USB port, its NGV (802.11bd) detector's records and stats byte for byte
# against tools/fake_board.py's, the board every other suite runs on. tests/c/run.sh runs this as well.
#
#     tests/c/run_fw.sh
#
# Needs a C compiler (CC, default gcc) and python3, nothing of ESP-IDF, Kismet or a board. Linux (the fake
# board is POSIX only). Exit status 0 when every check passed (the last line is "firmware: ALL OK"), 1 when
# one failed or a build did, 2 when firmware/ or tools/fake_board.py is not there.

set -eu

HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../.." && pwd)
for f in firmware/main/esp32c5_sniffer.c tools/fake_board.py; do
    if [ ! -f "$REPO/$f" ]; then
        echo "$REPO/$f is missing: this needs the repository's firmware/ and tools/ next to tests/" >&2
        exit 2
    fi
done
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT

# Each header the firmware includes is the one stand-in, fw_host.h (sdkconfig.h's values too)
for h in sdkconfig.h esp_wifi.h esp_ieee802154.h esp_event.h esp_timer.h esp_log.h esp_rom_sys.h esp_system.h \
        esp_heap_caps.h nvs_flash.h nvs.h freertos/FreeRTOS.h freertos/task.h freertos/queue.h freertos/ringbuf.h \
        nimble/nimble_port.h nimble/nimble_port_freertos.h host/ble_hs.h host/ble_gap.h driver/usb_serial_jtag.h; do
    mkdir -p "$OUT/include/$(dirname "$h")"
    echo '#include "fw_host.h"' > "$OUT/include/$h"
done

# ESP-IDF's own warnings (firmware/build_c5/compile_commands.json), as errors
FLAGS="-std=gnu17 -g -O1 -pthread -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare -Wno-enum-conversion -Werror
    -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer"
for build in c5: s3:-DFW_TARGET_S3 noctrl:-DFW_NO_CTRL; do
    # shellcheck disable=SC2086
    ${CC:-gcc} $FLAGS ${build#*:} -I"$OUT/include" -I"$HERE" -o "$OUT/fw-${build%%:*}" "$HERE/test_firmware.c"
done

# No leak check: the firmware's tasks never end, and the run stops with them waiting
ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=print_stacktrace=1 python3 -B "$HERE/test_firmware.py" "$OUT" "$REPO"
