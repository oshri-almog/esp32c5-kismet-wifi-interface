#!/bin/sh
# SPDX-License-Identifier: MIT
# Reproduces the checks of ../README.md.  Git Bash or any POSIX sh with python3 + numpy and curl; docker
# only for the GNU Radio steps (conda, check2, delivered).  Nothing here transmits; docker containers are
# capped and removed.
# Everything is written under the work folder $RFTEST_WORK, which must be outside the repository and
# outside any cloud-synced folder (SELF-CHECK 2 writes about 2.4 GB): downloads to research/, generated
# files to work/, logs to logs/.  The GNU Radio steps run in throw-away containers (check/grun.sh).
# Each step exits non-zero when a check in it fails.
#
#   RFTEST_WORK=C:/hwtest/work check/run_all.sh fetch      # public reference data into research/ (liquid-wlan,
#                                                          # 802.11-99/107, gr-ieee802-11's wifi_phy_hier.grc), md5-checked
#   RFTEST_WORK=C:/hwtest/work check/run_all.sh conda      # GNU Radio 3.10 + gr-ieee802-11 + gr-foo into the volume hwtest-conda
#   RFTEST_WORK=C:/hwtest/work check/run_all.sh check1     # SELF-CHECK 1, the input-parsing tests and test_rates.py (after fetch; no docker)
#   RFTEST_WORK=C:/hwtest/work check/run_all.sh check2     # SELF-CHECK 2 (test matrix, 4 decode runs, compare, transmitter comparison)
#   RFTEST_WORK=... RFTEST_OUT=C:/hwtest/its check/run_all.sh delivered
#                               # the files make_test_files.py wrote into RFTEST_OUT: int8 spectrum floor and
#                               # a gr-ieee802-11 re-decode of every .cs8
set -e
case "$1" in
fetch | conda | check1 | check2 | delivered) ;;
*) sed -n '11,18p' "$0"; exit 0 ;;
esac
S=$(cd "$(dirname "$0")" && pwd)
GR80211_COMMIT=ad0598e4a874f4b8e1f391a1e0323e80df2b34ff   # bastibl/gr-ieee802-11, the build the conda step pins
G=$(dirname "$S")
: "${RFTEST_WORK:?set RFTEST_WORK to a work folder outside the repository, for example C:/hwtest/work}"
mkdir -p "$RFTEST_WORK"
cd "$RFTEST_WORK"
mkdir -p logs
PY=${PY:-python -B}          # -B: no __pycache__ in the repository

# gr-ieee802-11's pilot symbols and sync words, out of research/gr/wifi_phy_hier.grc (for check1)
gr_sequences() {
    $PY -I - <<'EOF'
t = open("research/gr/wifi_phy_hier.grc").read()
i = t.find("- name: digital_ofdm_carrier_allocator_cvc_0_0_0")
if i < 0:
    raise SystemExit("research/gr/wifi_phy_hier.grc: no digital_ofdm_carrier_allocator_cvc_0_0_0 block")
b = t[i:t.find("\n- name:", i + 10)]
for key in ("pilot_symbols", "sync_words"):
    lines = b[b.find(key + ":"):].split("\n")
    seg = [lines[0]]
    for l in lines[1:]:
        if l.startswith("      "):
            seg.append(l.strip())
        else:
            break
    open("research/gr/%s.txt" % key, "w").write(" ".join(seg))
EOF
}

# run a check with its output on the console and in logs/NAME.log; the step stops with the check's exit
# status when it fails (a pipe into tee would return tee's)
logged() {
    name=$1
    shift
    rc=0
    "$@" > "logs/$name.log" 2>&1 || rc=$?
    cat "logs/$name.log"
    if [ "$rc" -ne 0 ]; then
        echo "run_all.sh: $name FAILED (exit status $rc); log in $RFTEST_WORK/logs/$name.log" >&2
        exit "$rc"
    fi
}

case "$1" in
fetch)
    mkdir -p research/liquid-wlan research/annex research/gr
    C=5b7e214b2528aa159ecae00da1866d8dc774b257
    for f in G1 G2 G3 G4 G5 G6 G7 G8 G9 G11 G12 G13 G14 G16 G17 G18 G21 G22 G24; do
        curl -fsS -o research/liquid-wlan/$f.c "https://raw.githubusercontent.com/pk-mds/liquid-wlan/$C/annex-g-data/$f.c"
    done
    curl -fsS -o research/annex/annexE_1999.doc \
        "https://www.ieee802.org/11/Documents/DocumentArchives/1999_docs/91077a-Annex-E-proposed-text.doc"
    curl -fsS -o research/gr/wifi_phy_hier.grc \
        "https://raw.githubusercontent.com/bastibl/gr-ieee802-11/$GR80211_COMMIT/examples/wifi_phy_hier.grc"
    # every download must be the file the checks were made with (check/research.md5)
    $PY -I - "$S/research.md5" <<'EOF'
import hashlib, sys
rows = [line.split() for line in open(sys.argv[1]) if line.strip()]
bad = 0
for md5, path in rows:
    got = hashlib.md5(open("research/" + path, "rb").read()).hexdigest()
    if got != md5:
        print("research/%s: md5 %s, expected %s" % (path, got, md5))
        bad += 1
print("fetch: %d files, %s" % (len(rows), "md5 OK" if not bad else "%d WRONG" % bad))
sys.exit(1 if bad else 0)
EOF
    $PY -I "$S/annex_tables.py" research/annex/annexE_1999.doc research/annex/annex_tables.json
    gr_sequences
    ;;
conda)
    # gr-ieee802-11 and gr-foo come from a personal channel (ryanvolz): pinned to the builds the checks of
    # 2026-11-23 used (bastibl/gr-ieee802-11 commit ad0598e, gr-foo 9e0e002), so that a newer build cannot
    # change what check1 and check2 compare against
    GR80211=0.0.0.20260519.dev+gad0598e
    GRFOO=0.0.0.20250304.dev+g9e0e002
    mkdir -p research/mm
    curl -sSL -o research/mm/micromamba \
        "https://github.com/mamba-org/micromamba-releases/releases/download/2.9.0-0/micromamba-linux-64"
    docker volume create hwtest-conda
    HW=$(cd . && pwd -W 2>/dev/null || pwd)
    MSYS_NO_PATHCONV=1 docker run --rm --cpus=2 --memory=4g -v hwtest-conda:/opt/conda -v "$HW/research/mm:/mm:ro" \
        python:3.12-slim sh -c "cp /mm/micromamba /opt/conda/micromamba && chmod +x /opt/conda/micromamba && \
        MAMBA_ROOT_PREFIX=/opt/conda /opt/conda/micromamba create -y -n gr -c conda-forge -c ryanvolz \
        python=3.12 gnuradio-core=3.10.12 gnuradio-ieee802_11=$GR80211 gnuradio-foo=$GRFOO numpy"
    # what was installed, for the record
    MSYS_NO_PATHCONV=1 docker run --rm --cpus=2 --memory=4g -v hwtest-conda:/opt/conda:ro python:3.12-slim \
        /opt/conda/micromamba list -r /opt/conda -n gr > logs/conda_env.log
    # gr-ieee802-11's pilot symbols and sync words, out of its installed wifi_phy_hier.grc (the same file
    # as fetch downloads at that commit, md5 in check/research.md5)
    mkdir -p research/gr
    MSYS_NO_PATHCONV=1 docker run --rm --cpus=2 --memory=4g -v hwtest-conda:/opt/conda:ro -v "$HW/research/gr:/out" \
        python:3.12-slim cp /opt/conda/envs/gr/share/gnuradio/examples/ieee802_11/wifi_phy_hier.grc /out/
    gr_sequences
    ;;
check1)
    # needs fetch only, no docker
    logged annex_check $PY -I "$S/annex_check.py" research/liquid-wlan research/annex/annex_tables.json research/gr
    logged test_inputs $PY "$S/test_inputs.py"
    logged test_rates $PY "$S/test_rates.py"
    echo "check1: SELF-CHECK 1, the input parsing and the 12.5 MS/s output all passed"
    ;;
check2)
    mkdir -p work
    $PY -I "$G/make_its_pcap.py" vectors work/vectors.pcap
    $PY -I "$G/make_its_pcap.py" single work/single.pcap
    $PY -I "$S/make_cases.py" work/cases work/vectors.pcap
    # runs A, B, C used GNU Radio's file_source (GR_FILE_SOURCE=1) in one process; run P the padded
    # source, one process per decode
    for run in A B C; do
        GR_FILE_SOURCE=1 "$S/grun.sh" python /w/check/gr_batch.py work/cases/cases.json @@NOMATCH@@ @@ $run \
            > work/cases/batch_$run.log 2>&1
    done
    SUBPROC=1 "$S/grun.sh" python /w/check/gr_batch.py work/cases/cases.json @@NOMATCH@@ @@ P > work/cases/batch_P.log 2>&1
    $PY -I "$S/compare.py" work/cases --md logs/selfcheck2_matrix.md > logs/selfcheck2_matrix.log
    # every burst never decoded in a stream (but at 15 dB), alone between 5 ms of silence
    $PY -I "$S/isolate.py" work/cases work/iso
    SUBPROC=1 "$S/grun.sh" python /w/check/gr_batch.py work/iso/cases.json @@NOMATCH@@ @@ D > work/iso/batch_D.log 2>&1
    $PY -I "$S/compare.py" work/iso > logs/selfcheck2_isolated.log
    # (the generated test files themselves: run_all.sh delivered)
    # the transmitter comparison: 6 frames at every rate (seeds 1..6), then 127 seeds
    mkdir -p work/tx
    for r in 3 4.5 6 9 12 18 24 27; do
        $PY -I "$G/its11p_iq.py" work/vectors.pcap -o work/tx/ours_$r --rate $r --fs 10e6 --seed cycle \
            --gap-ms 0 --lead-ms 0 --tail-ms 0 --formats cf32 --quiet
    done
    "$S/grun.sh" sh /w/check/gr_tx_all.sh
    for r in 3 4.5 6 9 12 18 24 27; do
        echo "=== ours_$r vs gr_$r (6 vector frames, seeds 1..6)"
        $PY -I "$S/compare_tx.py" work/tx/ours_$r.json work/tx/ours_$r.cf32 work/tx/gr_$r.cf32
    done > logs/compare_tx.log
    $PY -I - <<'EOF'
import struct
d = open("work/vectors.pcap", "rb").read()
off, recs = 24, []
while off + 16 <= len(d):
    n = struct.unpack_from("<I", d, off + 8)[0]
    recs.append(d[off:off + 16 + n])
    off += 16 + n
s = open("work/single.pcap", "rb").read()
open("work/single127.pcap", "wb").write(s[:24] + s[24:] * 127)
open("work/denm127.pcap", "wb").write(d[:24] + recs[1] * 127)
open("work/scam127.pcap", "wb").write(d[:24] + recs[2] * 127)
EOF
    for spec in "single127 6 6" "single127 27 27" "single127 cam_4.5 4.5" "single127 cam_18 18" \
                "denm127 denm_3 3" "scam127 scam_6 6"; do
        set -- $spec
        $PY -I "$G/its11p_iq.py" work/$1.pcap -o work/tx/ours127_$2 --rate $3 --fs 10e6 --seed cycle \
            --gap-ms 0 --lead-ms 0 --tail-ms 0 --formats cf32 --quiet
    done
    "$S/grun.sh" sh /w/check/gr_tx_127.sh
    "$S/grun.sh" sh /w/check/gr_tx_127b.sh
    for s in 6 27 cam_4.5 cam_18 denm_3 scam_6; do
        echo "=== ours127_$s vs gr127_$s (the same PSDU 127 times, scrambler seeds 1..127)"
        $PY -I "$S/compare_tx.py" work/tx/ours127_$s.json work/tx/ours127_$s.cf32 work/tx/gr127_$s.cf32
    done > logs/compare_tx127.log
    ;;
delivered)
    : "${RFTEST_OUT:?set RFTEST_OUT to the folder make_test_files.py wrote the test files into}"
    RFTEST_OUT=$RFTEST_OUT $PY -I "$S/spectrum_floor.py" its_ch180_6mbps_20msps its_ch180_3mbps_20msps its_ch180_12mbps_20msps \
        > logs/spectrum_floor.log
    "$S/decode_v11.sh" > logs/decode_v11.log 2>&1
    ;;
esac
