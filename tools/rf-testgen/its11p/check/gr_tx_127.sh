#!/bin/sh
# SPDX-License-Identifier: MIT
# inside the GNU Radio container: gr-ieee802-11's transmitter, the CAM 127 times (scrambler seeds 1..127)
for r in 6 27; do
    rm -f /w/work/tx/gr127_$r.cf32
    python /w/check/gr_tx.py /w/work/single127.pcap $r /w/work/tx/gr127_$r.cf32 /w/research/gr/sync_words.txt /w/research/gr/pilot_symbols.txt 2>&1 | grep "gr_tx:"
done
