#!/bin/sh
# SPDX-License-Identifier: MIT
# inside the GNU Radio container: gr-ieee802-11's transmitter for every rate
for r in ${RATES:-3 4.5 6 9 12 18 24 27}; do
    rm -f /w/work/tx/gr_$r.cf32
    python /w/check/gr_tx.py /w/work/vectors.pcap $r /w/work/tx/gr_$r.cf32 /w/research/gr/sync_words.txt /w/research/gr/pilot_symbols.txt 2>&1 | grep -v "^MAPPER: encoding\|vmcircbuf"
done
