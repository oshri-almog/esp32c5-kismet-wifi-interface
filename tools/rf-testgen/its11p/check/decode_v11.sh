#!/bin/sh
# SPDX-License-Identifier: MIT
# Re-decode of the files made by its11p_iq.py 1.1 with gr-ieee802-11 (the reviewer's front end,
# check/gr_decode_v11.py = the review's gr_decode.py + the full missing list), one capped container at a
# time.  RFTEST_OUT is the folder the test files were generated into (make_test_files.py --out), RFTEST_WORK
# a work folder; both outside the repository.  Results go to $RFTEST_WORK/logs/decode_v11.jsonl.
: "${RFTEST_OUT:?set RFTEST_OUT to the folder the test files were generated into}"
: "${RFTEST_WORK:?set RFTEST_WORK to a work folder outside the repository}"
mkdir -p "$RFTEST_WORK/logs"
G=$(dirname "$0")
P=/w/out/its_ch180_scenario_30s.pcap
R=/w/logs/decode_v11.jsonl
run() { "$G/grun.sh" python /w/check/gr_decode_v11.py "$@" --out $R 2>&1 | grep RESULT; }
run /w/out/its_ch180_6mbps_20msps.cs8  cs8 $P --snr 50 --sig-rms 18.1 --label v11-6M-cs8-snr50
run /w/out/its_ch180_3mbps_20msps.cs8  cs8 $P --snr 50 --sig-rms 15.3 --label v11-3M-cs8-snr50
run /w/out/its_ch180_12mbps_20msps.cs8 cs8 $P --snr 50 --sig-rms 18.0 --label v11-12M-cs8-snr50
run /w/out/its_ch180_6mbps_20msps_single.cs8 cs8 /w/out/its_ch180_single_cam.pcap --snr 50 --sig-rms 21.8 --label v11-single-cs8
echo ALLDONE
