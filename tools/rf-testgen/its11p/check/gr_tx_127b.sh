#!/bin/sh
# SPDX-License-Identifier: MIT
# inside the GNU Radio container: more 127-seed runs of gr-ieee802-11's transmitter
for spec in "single127 cam 4.5" "single127 cam 18" "denm127 denm 3" "scam127 scam 6"; do
    set -- $spec
    rm -f /w/work/tx/gr127_$2_$3.cf32
    python /w/check/gr_tx.py /w/work/$1.pcap $3 /w/work/tx/gr127_$2_$3.cf32 /w/research/gr/sync_words.txt /w/research/gr/pilot_symbols.txt 2>&1 | grep "gr_tx:"
done
