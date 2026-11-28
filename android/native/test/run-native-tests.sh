#!/bin/sh
# The app's native decoders on a PC, with no phone, no dongle and no radio (nothing transmits):
#
#   UAT          test/uat_synth turns dump978's sample data (its 1143 messages, downlink and
#                uplink) into I/Q at 2.083334 MS/s. The app's UAT decoder (../uat.c, built here as
#                uat_test) must print every message bit for bit, as dump978 built from the same
#                source prints them; its "uat978" records must keep to the contract (its values,
#                ranges and rules: check.py, which must refuse a record outside them). Frames made
#                for the fields dump978's uat_decode.c reads wrongly or by DO-282A alone (check.py
#                uat-craft) must come out as DO-282B gives them. The same again under
#                AddressSanitizer and UBSan, the samples split as the dongle's buffers come
#                (256 KiB), as the debug playback's (208332 bytes) and at random: the frames must
#                not depend on it. A noise sweep follows, for the record, which must never decode a
#                wrong message.
#   Dongle code  test/dongle_test, over a simulated dongle (test/stub: no USB): the I/Q writer's
#                bias-T, its dropped and discarded samples and its idle writer; a detach and a new
#                pipe that do not wait for a decoder that stopped reading; its waits on a clock
#                the wall clock does not move; the playback of a recording through its ring and
#                pipe, at the sample rate; a frequency above librtlsdr's uint32_t refused, and its
#                error messages cut in whole UTF-8 characters; the bias-T of the UAT, ADS-B and
#                rtl_tcp code; the rtl_tcp server's one connection a port, a new port for each
#                start of rtl_433, and a client's bias-T refused unless allowed. With a JDK, the
#                writer is built as a JNI library too (test/jni_host.c) for the app's JVM tests.
#   Radiosondes  test/iqmix places the RS repository's recordings in a 2.4 MS/s stream at known
#                offsets, with noise, played twice; kr-sonde (../krsonde.c) with rs1729's decoders
#                (built here) must find, detect and decode them: the same frames and serials as
#                the decoder run directly on the recording. The RS repository's iMet recording is
#                an iMet-1-AB, which none of the app's decoders takes: kr-sonde must name it and
#                leave it. Then its scan: retunes between windows, and the never-scan list
#                (403.20 MHz, always, and what --never adds). With stand-in decoders (shell
#                scripts): a signal dft_detect names but whose decoder gives no frame (within
#                --first-frame), or prints lines that are not frames (within --timeout), must
#                not hold the dongle on its window; under --nodrop, one that stops reading must be
#                let go (--stall); one that prints without end, junk or frames, or a dft_detect
#                that does, must not keep kr-sonde from its input; a program that is missing, or
#                that exec refuses, must be named as an error, not taken for "no radiosonde"; an
#                option kr-sonde does not know is named, by --check too, and so is a value it
#                cannot read whole or that is out of range; --check refuses --help, -h and a
#                second --check, with which every run would end at once.
#   SOURCES.txt  in a git checkout made for the test, the APK's pointer to its source must name
#                the commit only when android/ has no changes of its own.
#   Local only   with SONDE_SAMPLES naming a directory of radiosonde_auto_rx's sample recordings
#                (rs41_96k_float.bin ...; they carry no licence, so they are never committed or
#                fetched here), the same for RS41, DFM, M10, M20, iMet-4, iMet-54 and MTS-01, four
#                and three to a stream: several channels at once.
#
# The builds and the recordings go to OUT (build/host by default), where the app's JVM tests find
# them (app/build.gradle.kts: kr.hostdir) for their end-to-end runs through the app's framework.
#
#   sh native/test/run-native-tests.sh          (after native/fetch-sources.sh)
#
# SPDX-License-Identifier: GPL-2.0-or-later
set -eu
here=$(cd "$(dirname "$0")/.." && pwd)
tp=$here/third_party
OUT=${OUT:-$here/build/host}
CC=${CC:-cc}
PY=${PYTHON:-python3}
bin=$OUT/bin
work=$OUT/work
fx=$OUT/fixtures
mkdir -p "$bin" "$work" "$fx" "$OUT/obj"
[ -d "$tp/dump978" ] && [ -d "$tp/RS" ] || sh "$here/fetch-sources.sh"
failed=0
pass() { echo "PASS: $*"; }
fail() { echo "FAIL: $*"; failed=$((failed + 1)); }
export LC_ALL=C

echo "== building for the PC with $($CC --version | head -1)"
d978="$tp/dump978/fec.c $tp/dump978/fec/decode_rs_char.c $tp/dump978/fec/init_rs_char.c"
$CC -O2 -Wall -o "$bin/adsb_test" "$here/test/adsb_test.c" -lpthread
# shellcheck disable=SC2086
$CC -O2 -Wall -Wextra -Wno-unused-parameter -I"$tp/dump978" -I"$tp/dump978/fec" -o "$bin/uat_test" \
    "$here/test/uat_test.c" $d978 "$tp/dump978/uat_decode.c" -lm -lpthread
# shellcheck disable=SC2086
$CC -O2 -w -I"$tp/dump978" -I"$tp/dump978/fec" -o "$bin/dump978" "$tp/dump978/dump978.c" $d978 -lm
$CC -O2 -Wall -o "$bin/uat_synth" "$here/test/uat_synth.c" -lm
# AddressSanitizer and UBSan, where the compiler has them
san=""
if echo 'int main(void) { return 0; }' | $CC -x c -fsanitize=address,undefined -o "$OUT/obj/san_probe" - 2> /dev/null; then
    san="-fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer -g"
fi
export ASAN_OPTIONS=detect_leaks=0:abort_on_error=0 UBSAN_OPTIONS=print_stacktrace=1
# shellcheck disable=SC2086
$CC -O1 -Wall -Wextra -Wno-unused-parameter $san -I"$tp/dump978" -I"$tp/dump978/fec" -o "$bin/uat_test_san" \
    "$here/test/uat_test.c" $d978 "$tp/dump978/uat_decode.c" -lm -lpthread
stub="-I$here/test/stub"
# shellcheck disable=SC2086
$CC -O1 -Wall -Wno-unused-function $san $stub -DT_IQ -DIQSRC_TEST -o "$bin/dongle_test_iq" "$here/test/dongle_test.c" -lpthread
# shellcheck disable=SC2086
$CC -O1 -w $san $stub -DT_UAT -I"$tp/dump978" -I"$tp/dump978/fec" -o "$bin/dongle_test_uat" "$here/test/dongle_test.c" \
    $d978 "$tp/dump978/uat_decode.c" -lm -lpthread
# shellcheck disable=SC2086
$CC -O1 -w $san $stub -DT_ADSB -o "$bin/dongle_test_adsb" "$here/test/dongle_test.c" -lpthread
# shellcheck disable=SC2086
$CC -O1 -w $san $stub -DT_TCP -o "$bin/dongle_test_tcp" "$here/test/dongle_test.c" -lpthread
# The I/Q writer as a JNI library for the PC (test/jni_host.c, over the simulated dongle), which
# the app's JVM tests load as libkrnative.so: the app's own Kotlin over the real native code. It
# needs a JDK's jni.h (JAVA_HOME, or javac's JDK); without one those tests are skipped.
jdk=""
for d in "${JAVA_HOME:-}" "$(dirname "$(dirname "$(readlink -f "$(command -v javac 2> /dev/null || echo /nonexistent)")")")"; do
    if [ -n "$d" ] && [ -f "$d/include/jni.h" ]; then
        jdk=$d
        break
    fi
done
rm -rf "$OUT/jni"
if [ -n "$jdk" ]; then
    mkdir -p "$OUT/jni"
    $CC -O1 -Wall -Wno-unused-function -shared -fPIC -I"$jdk/include" -I"$jdk/include/linux" -I"$here/test/stub" \
        -o "$OUT/jni/libkrnative.so" "$here/test/jni_host.c" -lpthread
else
    echo "no JDK (jni.h): the JVM tests on the native I/Q writer will be skipped"
fi
$CC -O2 -Wall -o "$bin/iqmix" "$here/test/iqmix.c" -lm
$CC -O3 -ffast-math -Wall -Wextra -Wno-unused-parameter -o "$bin/libkrsonde.so" "$here/krsonde.c" -lm
# kr-sonde under ASan and UBSan too (it reads decoders' lines and the card's options), for every
# case but the floods, whose 60 s limit is for the app's build
# shellcheck disable=SC2086
$CC -O1 -Wall -Wextra -Wno-unused-parameter $san -o "$bin/krsonde_san" "$here/krsonde.c" -lm
KS=$bin/krsonde_san
RS=$tp/RS
$CC -Ofast -w -c "$RS/demod/mod/demod_mod.c" -o "$OUT/obj/demod_mod.o"
$CC -O3 -w -c "$RS/demod/mod/bch_ecc_mod.c" -o "$OUT/obj/bch_ecc_mod.o"
for d in rs41mod dfm09mod m10m20mod imet54mod mts01mod; do
    extra=""
    [ "$d" = rs41mod ] && extra="$OUT/obj/bch_ecc_mod.o"
    # shellcheck disable=SC2086
    $CC -O3 -w -I"$RS/demod/mod" -o "$bin/lib$d.so" "$RS/demod/mod/$d.c" "$OUT/obj/demod_mod.o" $extra -lm
done
$CC -O3 -w -o "$bin/libimet4iq.so" "$RS/imet/imet4iq.c" -lm
$CC -Ofast -w -o "$bin/libdft_detect.so" "$RS/scan/dft_detect.c" -lm

echo "== UAT: dump978's sample data through the app's decoder"
zcat "$tp/dump978/sample-data.txt.gz" | sed 's/;.*/;/' > "$work/uat_msgs.txt"
total=$(wc -l < "$work/uat_msgs.txt")
down=$(grep -c '^-' "$work/uat_msgs.txt")
"$bin/uat_synth" 1 4 60 15000 < "$work/uat_msgs.txt" > "$fx/uat.cu8"
"$bin/uat_test" -r "$fx/uat.cu8" > "$work/uat_raw.txt" 2> /dev/null
"$bin/dump978" < "$fx/uat.cu8" > "$work/dump978.txt"
if cmp -s "$work/uat_raw.txt" "$work/dump978.txt"; then
    pass "the app's UAT decoder prints what dump978 prints ($(wc -l < "$work/dump978.txt") frames)"
else
    fail "the app's UAT decoder and dump978 differ"
fi
sort "$work/uat_msgs.txt" > "$work/a"
sed 's/;.*/;/' "$work/uat_raw.txt" | sort > "$work/b"
same=$(comm -12 "$work/a" "$work/b" | wc -l)
missing=$(comm -23 "$work/a" "$work/b" | wc -l)
extra=$(comm -13 "$work/a" "$work/b" | wc -l)
echo "messages: $total in the sample data ($down downlink), $same decoded bit for bit, $missing missing, $extra extra"
if [ "$same" -eq "$total" ] && [ "$extra" -eq 0 ]; then pass "UAT round trip $same/$total"; else fail "UAT round trip $same/$total"; fi
echo "UAT: the same, split as the dongle, the playback and at random would split it${san:+ (AddressSanitizer, UBSan)}"
for c in 262144 208332 65536 0:1 0:2 0:3; do
    size=${c%%:*}
    seed=${c#*:}
    [ "$seed" = "$c" ] && seed=1
    label=$size
    [ "$size" = 0 ] && label="random (seed $seed)"
    if "$bin/uat_test_san" -r -c "$size" -s "$seed" "$fx/uat.cu8" > "$work/uat_chunk.txt" 2> "$work/uat_chunk.err" &&
        cmp -s "$work/uat_chunk.txt" "$work/dump978.txt"; then
        pass "UAT in chunks of $label bytes: as dump978"
    else
        fail "UAT in chunks of $label bytes: $(grep -m1 -E 'ERROR|runtime error' "$work/uat_chunk.err" || echo "not as dump978")"
    fi
done
"$bin/uat_test" "$fx/uat.cu8" > "$fx/uat.jsonl" 2> /dev/null
echo "$down" > "$fx/uat.expected"
if $PY "$here/test/check.py" uat-json "$fx/uat.jsonl" "$down"; then pass "uat978 records"; else fail "uat978 records"; fi
# ... and the check holds a record to the contract's values and ranges, not its field names alone:
# each of these values alone is outside it
good='{"address":"a66ef1","address_qualifier":0,"address_type":"adsb_icao","icao":true,"relay":"none","payload_type":1,"freq_khz":978000,"rs_errors":0,"lat":37.45338,"lon":-122.096429,"nic":9,"alt_baro_ft":1000,"airground":"airborne_subsonic","ns_vel_kt":-99,"ew_vel_kt":65,"gs_kt":118,"track_deg":146,"vert_rate_fpm":-192,"vert_rate_src":"geo","utc_coupled":true,"emitter_category":1,"emitter_category_code":"A1","squawk":"1200","emergency":0,"uat_version":2,"sil":3,"transmit_mso":12,"nac_p":9,"nac_v":1,"nic_baro":1,"uat_in":true,"es_in":false,"acas":true,"acas_ra_active":false,"ident":false,"atc_services":false,"alt_secondary_geo_ft":1100}'
echo "$good" > "$work/uat_good.jsonl"
if $PY "$here/test/check.py" uat-json "$work/uat_good.jsonl" 1 > /dev/null; then took=0; else took=1; fail "check.py refuses the contract's own record"; fi
for bad in '"address_type":"adsb_bogus"' '"relay":"via_mars"' '"payload_type":99' '"rs_errors":42' '"nic":99' \
    '"airground":"flying"' '"gs_kt":-1' '"track_deg":720' '"vert_rate_src":"guess"' '"squawk":"ABCDEFGH"' \
    '"squawk":"1289"' '"uat_version":1' '"address_qualifier":6'; do
    key=${bad%%:*}
    echo "$good" | sed "s/$key:[^,}]*/$bad/" > "$work/uat_bad.jsonl"
    if $PY "$here/test/check.py" uat-json "$work/uat_bad.jsonl" 1 > /dev/null; then took=1; echo "  check.py took $bad"; fi
done
# a call sign in the squawk's place: none with a trailing space, of padding only, or with '.'
for bad in '"callsign":"N123AB "' '"callsign":"        "' '"callsign":"N1.AB"' '"callsign":"N123AB123"'; do
    echo "$good" | sed "s/\"squawk\":[^,}]*/$bad/" > "$work/uat_bad.jsonl"
    if $PY "$here/test/check.py" uat-json "$work/uat_bad.jsonl" 1 > /dev/null; then took=1; echo "  check.py took $bad"; fi
done
echo "$good" | sed 's/"squawk":[^,}]*/"callsign":"N1 AB"/' > "$work/uat_bad.jsonl"
$PY "$here/test/check.py" uat-json "$work/uat_bad.jsonl" 1 > /dev/null || { took=1; echo "  check.py refused the call sign N1 AB"; }
if [ "$took" -eq 0 ]; then pass "check.py holds a uat978 record to the contract's values, ranges and rules"; else fail "check.py took a uat978 record outside the contract"; fi
# The sample data has version-2 mode-status flags (68 frames with UAT IN and 1090ES IN), read above
# as DO-282B gives them; for the other fields uat_decode.c reads wrongly or by DO-282A alone, which
# it does not set (no ground target, no ADS-R, no code 37-39 in a call sign), frames are made, through
# the same synthesis and decoder (and dump978, which must find them too)
$PY "$here/test/check.py" uat-craft "$work/uat_crafted.txt"
"$bin/uat_synth" 1 4 60 15000 < "$work/uat_crafted.txt" > "$work/uat_crafted.cu8"
"$bin/uat_test_san" "$work/uat_crafted.cu8" > "$work/uat_crafted.jsonl" 2> "$work/uat_crafted.err" || true
if $PY "$here/test/check.py" uat-crafted "$work/uat_crafted.jsonl"; then
    pass "UAT frames made for DO-282B's fields: as DO-282B gives them"
else
    fail "UAT frames made for DO-282B's fields$(grep -m1 -E 'ERROR|runtime error' "$work/uat_crafted.err" | sed 's/^/: /')"
fi
echo "noise sweep (amplitude 60, -40 kHz off): the app's decoder against dump978's own, and no wrong downlink"
for s in 6 10 14 18 22; do
    "$bin/uat_synth" 1 "$s" 60 -40000 < "$work/uat_msgs.txt" > "$work/sweep.cu8"
    "$bin/uat_test" -r "$work/sweep.cu8" > "$work/sweep_app.txt" 2> /dev/null
    "$bin/dump978" < "$work/sweep.cu8" > "$work/sweep_dump978.txt"
    sed 's/;.*/;/' "$work/sweep_app.txt" | sort > "$work/c"
    ok=$(comm -12 "$work/a" "$work/c" | wc -l)
    down=$(comm -13 "$work/a" "$work/c" | grep -c '^-' || true)
    up=$(comm -13 "$work/a" "$work/c" | grep -c '^+' || true)
    same_as=$(cmp -s "$work/sweep_app.txt" "$work/sweep_dump978.txt" && echo "as dump978" || echo "NOT as dump978")
    awk -v s="$s" -v ok="$ok" -v t="$total" -v d="$down" -v u="$up" -v m="$same_as" 'BEGIN { printf "  sigma %2d (%.1f dB a sample): %4d of %d decoded, %s; wrong: %d downlink, %d uplink (dropped by the app)\n", s, 10*log(3600/(2*s*s))/log(10), ok, t, m, d, u }'
    [ "$down" -eq 0 ] || fail "UAT decoded $down wrong downlink messages at sigma $s"
    cmp -s "$work/sweep_app.txt" "$work/sweep_dump978.txt" || fail "UAT at sigma $s: the app's decoder and dump978 differ"
done
rm -f "$work/sweep.cu8"

echo "== the dongle code over a simulated dongle"
for t in iq uat adsb tcp; do
    if "$bin/dongle_test_$t" > "$work/dongle_$t.txt" 2> "$work/dongle_$t.err"; then
        grep '^PASS' "$work/dongle_$t.txt" || true
    else
        grep -E '^(PASS|FAIL)' "$work/dongle_$t.txt" || true
        fail "dongle_test_$t$(grep -m1 -E 'ERROR|runtime error' "$work/dongle_$t.err" | sed 's/^/: /')"
    fi
done

# kr-sonde on a mix, against the decoder alone on the recording
#   sonde_case NAME TYPE "REFERENCE COMMAND" "IQMIX ARGS" "KR-SONDE ARGS" [--superset]
# The recording is played twice with 2 s of noise between (iqmix -l 2 -g 2): kr-sonde needs a few
# seconds to find a sonde, and the second play starts as a recording starts.
sonde_case() {
    name=$1 type=$2
    sh -c "$3" 2> /dev/null | grep '^{' > "$work/$name.ref" || true
    # shellcheck disable=SC2086
    # kr-sonde's own status kept, not the pipe's: a crash or a sanitizer's abort after its last
    # frame fails the case, and so does output that does not end with its "end" line
    # shellcheck disable=SC2086
    "$bin/iqmix" $4 > "$work/$name.cu8"
    ks "$name" --bin "$bin" --nodrop $5 < "$work/$name.cu8"
    rm -f "$work/$name.cu8"
    # shellcheck disable=SC2086
    if [ "$st" = 0 ] && $PY "$here/test/check.py" sonde "$work/$name.ref" "$work/$name.kr" "$type" "" ${6:-} &&
        $PY "$here/test/check.py" scan "$work/$name.kr" end=1 > /dev/null; then
        pass "radiosonde $name"
    else
        fail "radiosonde $name (kr-sonde's status $st)"
    fi
}
# ks NAME KR-SONDE-ARGS...: the sanitizer build of kr-sonde on stdin, to $work/NAME.kr; status in $st
ks() {
    n=$1
    shift
    st=0
    "$KS" "$@" > "$work/$n.kr" 2> "$work/$n.log" || st=$?
    [ "$st" = 0 ] || echo "  kr-sonde ($n): status $st$(grep -m1 -E 'ERROR|runtime error' "$work/$n.log" | sed 's/^/: /')"
}

echo "== radiosondes: the RS repository's recordings through kr-sonde"
# The RS41 recordings' audio has its polarity reversed: --auto for the decoder alone; through
# kr-sonde, dft_detect's negative score has the decoder told (--invert)
sonde_case rs41-20140717 RS41 \
    "'$bin/librs41mod.so' --auto --ecc2 --crc --ptu2 --json '$RS/rs41/wav/20140717_402MHz.wav'" \
    "-n 4 -l 2 -g 2 -s 1 wav:$RS/rs41/wav/20140717_402MHz.wav:300000:20:2400" "--windows 405000000"
sonde_case rs41-pre RS41 \
    "'$bin/librs41mod.so' --auto --ecc2 --crc --ptu2 --json '$RS/rs41/wav/rs41pre_20150802.wav'" \
    "-n 4 -l 2 -g 2 -s 2 wav:$RS/rs41/wav/rs41pre_20150802.wav:-450000:20:2400" "--windows 404500000"
# The DFM recording holds two sondes close together, DFM-219892 (12.7 km up) and DFM-314377
# (7.7 km): dfm09mod alone, on the recording's 100 kHz I/Q, decodes a few frames of the first;
# through kr-sonde it decodes more of it, and the second. Every frame of the decoder alone's must
# be there; the others are listed
sonde_case dfm-iq DFM \
    "'$bin/libdfm09mod.so' --ecc --json --dist --auto --IQ 0.0 --lpIQ --dc '$RS/iq/dfmIQ.wav'" \
    "-n 4 -l 2 -g 2 -s 4 wav:$RS/iq/dfmIQ.wav:-200000:20" "--windows 405000000" --superset
"$bin/iqmix" -n 4 -s 3 "wav:$RS/imet/wav/20150505_403MHz.wav:-600000:20:4500" > "$work/in.cu8"
ks imet1ab --bin "$bin" --nodrop --windows 403600000 < "$work/in.cu8"
if [ "$st" = 0 ] && $PY "$here/test/check.py" scan "$work/imet1ab.kr" detect=403000000 type=IMET1AB frames=0 end=1; then
    pass "an iMet-1-AB named and left undecoded"
else
    fail "an iMet-1-AB named and left undecoded"
fi
# The JVM's end-to-end fixture: 30 s of an RS41 recording once (the app's playback loops it), and
# the frames rs41mod alone decodes from the same 30 s
$PY "$here/test/check.py" cutwav "$RS/rs41/wav/rs41pre_20150802.wav" "$work/rs41pre30.wav" 30 > /dev/null
"$bin/librs41mod.so" --auto --ecc2 --crc --ptu2 --json "$work/rs41pre30.wav" 2> /dev/null | grep '^{' > "$fx/sonde_rs41.ref" || true
"$bin/iqmix" -n 4 -s 7 "wav:$work/rs41pre30.wav:-450000:20:2400" > "$fx/sonde_rs41.cu8"
echo "fixture: $(wc -l < "$fx/sonde_rs41.ref") RS41 frames in $(( $(wc -c < "$fx/sonde_rs41.cu8") / 4800000 )) s at 2.4 MS/s"

echo "== radiosondes: kr-sonde's scan"
"$bin/iqmix" -t 12 -n 4 "tone::0:0" > "$work/in.cu8"
ks hop --bin "$bin" --nodrop --dwell 2 --windows 404500000,402150000 < "$work/in.cu8"
if [ "$st" = 0 ] && $PY "$here/test/check.py" scan "$work/hop.kr" tune=3 end=1; then pass "window hopping"; else fail "window hopping"; fi
# A constant input (a stalled dongle, a made-up recording): its noise floor is 0, so it has no
# peaks, and every line is JSON (no "snr_db":inf), in the app's -ffast-math build as well
ok=1
for c in 128 127; do
    $PY -c "import sys; sys.stdout.buffer.write(bytes([$c]) * (12 * 4800000))" > "$work/in.cu8"
    ks "const$c" --bin "$bin" --nodrop --dwell 2 --detect 2 --windows 404500000,402150000 < "$work/in.cu8"
    [ "$st" = 0 ] && $PY "$here/test/check.py" scan "$work/const$c.kr" tune=3 detects=0 frames=0 unreadable=0 end=1 || ok=0
    "$bin/libkrsonde.so" --bin "$bin" --nodrop --dwell 2 --detect 2 --windows 404500000,402150000 < "$work/in.cu8" \
        > "$work/const$c-app.kr" 2> /dev/null || ok=0
    $PY "$here/test/check.py" scan "$work/const$c-app.kr" tune=3 detects=0 frames=0 unreadable=0 end=1 || ok=0
done
if [ "$ok" = 1 ]; then pass "a constant input: no peaks, and no line that is not JSON"; else fail "a constant input (noise floor 0)"; fi
"$bin/iqmix" -t 12 -n 4 "tone::100000:30" "tone::200000:30" > "$work/in.cu8"
ks never --bin "$bin" --nodrop --dwell 2 --detect 2 --windows 403000000 < "$work/in.cu8"
if [ "$st" = 0 ] && $PY "$here/test/check.py" scan "$work/never.kr" peak=403100000 nopeak=403200000 detect=403100000 end=1; then
    pass "never-scan 403.20 MHz"
else
    fail "never-scan 403.20 MHz"
fi
# --never adds to 403.20 MHz, which stays never scanned; 403.50 MHz, on neither, is scanned
"$bin/iqmix" -t 12 -n 4 "tone::200000:30" "tone::500000:30" "tone::900000:30" > "$work/in.cu8"
ks never2 --bin "$bin" --nodrop --dwell 2 --detect 2 --never 403900000 --windows 403000000 < "$work/in.cu8"
if [ "$st" = 0 ] && $PY "$here/test/check.py" scan "$work/never2.kr" peak=403500000 nopeak=403200000 nopeak=403900000 end=1; then
    pass "--never adds to 403.20 MHz"
else
    fail "--never adds to 403.20 MHz"
fi
# Stand-in programs for kr-sonde (shell scripts in a --bin of their own): every program it checks
# for at its start, each taking its input and printing nothing, but for those a test gives. Their
# stdout stays open (fd 3) while they run, as a real decoder's does: one that closed it would end
# its channel as "the decoder exited", not by kr-sonde's limits, which the tests are for
fake_bin() {
    fb=$work/fake-$1
    rm -rf "$fb"
    mkdir -p "$fb"
    for p in dft_detect rs41mod dfm09mod m10m20mod imet4iq imet54mod mts01mod; do
        printf '#!/bin/sh\nexec 3>&1\nexec cat > /dev/null\n' > "$fb/lib$p.so"
        chmod +x "$fb/lib$p.so"
    done
    # dft_detect names an RS41 once it has had 5 s of the channel
    cat > "$fb/libdft_detect.so" << 'EOS'
#!/bin/sh
head -c 480000 > /dev/null
echo "RS41: -0.95 , +300.0Hz"
EOS
}
# Stand-in decoders: dft_detect names an RS41, and its decoder gives nothing (silent: kr-sonde
# lets it go after --first-frame, 5 s), or lines that are not frames (junk: after --timeout, 10 s,
# as --first-frame is 30 s then). Either way the channel ends, its frequency is left alone, and
# kr-sonde moves on to the other window, which it never did while such a channel held it.
for kind in silent junk; do
    fake_bin "$kind"
    limit="--timeout 10"
    lost="no frame for 10 s"
    if [ "$kind" = silent ]; then
        limit="--first-frame 5 --timeout 10"
        lost="no frame for 5 s"
    else
        # lines that look like JSON objects but are not frames, every 0.5 s of its input
        cat > "$fb/librs41mod.so" << 'EOS'
#!/bin/sh
while [ "$(head -c 96000 | wc -c)" -gt 0 ]; do
    echo '{garbage}'
    echo '{ "type": "RS41", "frame": 4, "id": "S1", "x": "}'
    echo '{"frame": 5, "ids": "S1"}'
    echo '{"id": "S1"} trailing'
done
EOS
    fi
    # shellcheck disable=SC2086
    "$bin/iqmix" -t 45 -n 4 "tone::100000:30" > "$work/in.cu8"
    # shellcheck disable=SC2086
    ks "stuck-$kind" --bin "$fb" --nodrop --dwell 2 --detect 2 $limit --windows 404500000,402150000 < "$work/in.cu8"
    if [ "$st" = 0 ] && $PY "$here/test/check.py" scan "$work/stuck-$kind.kr" detect=404600000 tune=2 frames=0 "lost=$lost" end=1; then
        pass "a decoder that gives no frame ($kind) does not hold the window ($lost)"
    else
        fail "a decoder that gives no frame ($kind) does not hold the window ($lost)"
    fi
done
# Stand-ins that print without end, faster than kr-sonde reads them. kr-sonde reads one buffer of
# a child a pass, so its input and its timers go on; and a decoder that prints 256 KiB with no
# frame, or a dft_detect 64 KiB without ending, is let go at once. The input is a file, always
# readable: kr-sonde takes one 10 ms block of it each pass, so where its frames fall tells how
# many passes their reading took.
"$bin/iqmix" -t 12 -n 4 "tone::100000:30" > "$work/tone12.cu8"
flood() { # NAME CHECKS...: kr-sonde on the file with the stand-ins in $fb, in 60 s at most
    n=$1
    shift
    st=0
    timeout 60 "$bin/libkrsonde.so" --bin "$fb" --nodrop --dwell 2 --detect 2 --windows 404500000,402150000 \
        < "$work/tone12.cu8" > "$work/flood-$n.kr" 2> /dev/null || st=$?
    [ "$st" = 0 ] && $PY "$here/test/check.py" scan "$work/flood-$n.kr" end=1 "$@"
}
fake_bin flood-junk
printf '#!/bin/sh\nexec yes "{garbage}"\n' > "$fb/librs41mod.so"
if flood junk detect=404600000 frames=0 "lost=256 KiB printed without a frame" tune=1; then
    pass "a decoder that prints junk without end is let go, and kr-sonde goes on"
else
    fail "a decoder that prints junk without end is let go, and kr-sonde goes on (status $st: 124 is the time limit)"
fi
fake_bin flood-frames
# 30000 frames at once, then quiet; once only (a marker), not at each detection
cat > "$fb/librs41mod.so" << 'EOS'
#!/bin/sh
exec 3>&1
if [ ! -f "$0.done" ]; then
    touch "$0.done"
    yes '{ "type": "RS41", "frame": 1, "id": "S1" }' | head -n 30000
fi
exec cat > /dev/null
EOS
if flood frames frames=30000 framespan=1; then
    pass "a decoder that prints frames faster than kr-sonde reads does not stop its input"
else
    fail "a decoder that prints frames faster than kr-sonde reads does not stop its input (status $st)"
fi
fake_bin flood-detect
printf '#!/bin/sh\nexec yes "RS41: 0.95 , +0Hz"\n' > "$fb/libdft_detect.so"
if flood detect detects=0 firsttune=5; then
    pass "a dft_detect that prints without end is let go at once"
else
    fail "a dft_detect that prints without end is let go at once (status $st)"
fi
rm -f "$work/tone12.cu8" "$work/in.cu8"
# --nodrop (recordings) waits for a slow decoder, but not for one that has stopped reading its
# input: kr-sonde's time is the input's, so it would never move on again, nor time the decoder
# out. Let go after --stall s of wall time, it goes on to the end of the input.
fake_bin stalled
printf '#!/bin/sh\nexec sleep 600\n' > "$fb/librs41mod.so"
st=0
"$bin/iqmix" -t 40 -n 4 "tone::100000:30" | timeout 120 "$KS" --bin "$fb" --nodrop --dwell 2 --detect 2 \
    --stall 3 --windows 404500000,402150000 > "$work/stalled.kr" 2> /dev/null || st=$?
if [ "$st" = 0 ] && $PY "$here/test/check.py" scan "$work/stalled.kr" detect=404600000 "lost=the decoder stopped reading" tune=2 end=1; then
    pass "--nodrop lets a decoder go that stopped reading, and kr-sonde goes on"
else
    fail "--nodrop lets a decoder go that stopped reading (kr-sonde's status $st: 124 is still waiting at the time limit)"
fi
# A decoder program that is not there, or cannot be run: said so, not taken for "no radiosonde"
mkdir -p "$work/no-programs"
"$bin/libkrsonde.so" --bin "$work/no-programs" --windows 404500000 < /dev/null > "$work/noprog.kr" 2> /dev/null && st=0 || st=$?
if [ "$st" = 2 ] && $PY "$here/test/check.py" scan "$work/noprog.kr" "error=libdft_detect.so is missing" detects=0; then
    pass "kr-sonde says which of its programs is missing"
else
    fail "kr-sonde says which of its programs is missing (status $st)"
fi
fake_bin noexec
printf 'not a program\n' > "$fb/libdft_detect.so"  # executable, but exec refuses it (ENOEXEC)
"$bin/iqmix" -t 12 -n 4 "tone::100000:30" | "$bin/libkrsonde.so" --bin "$fb" --dwell 2 --detect 2 \
    --windows 404500000 > "$work/noexec.kr" 2> /dev/null || true
if $PY "$here/test/check.py" scan "$work/noexec.kr" peak=404600000 "error=cannot start dft_detect" detects=0; then
    pass "a program that exec refuses is an error, not \"no radiosonde\""
else
    fail "a program that exec refuses is an error, not \"no radiosonde\""
fi
# An option kr-sonde does not know: it exits at once, and its last line names it
"$bin/libkrsonde.so" --windows 404500000 -R 40 < /dev/null > /dev/null 2> "$work/badopt.err" && st=0 || st=$?
if [ "$st" = 2 ] && tail -1 "$work/badopt.err" | grep -q 'unknown option -R'; then
    pass "kr-sonde names an option it does not know"
else
    fail "kr-sonde names an option it does not know (status $st: $(tail -1 "$work/badopt.err"))"
fi
# --check, which the app runs before it opens the dongle: 0 and nothing read for good options and
# programs, else 2 and why (an option, a value, a program), the samples never read
ok=1
"$bin/libkrsonde.so" --bin "$bin" --windows 404850000,402940000 --center 402940000 --snr 8 --check < /dev/zero > "$work/check.out" 2>&1 &&
    [ ! -s "$work/check.out" ] || { ok=0; echo "  good options: $(tail -1 "$work/check.out")"; }
for c in "--snr8 8|unknown option --snr8" "--snr|--snr needs a value" "--channel 404M:RS99|not FREQ:TYPE"; do
    args=${c%%|*}
    want=${c#*|}
    # shellcheck disable=SC2086
    "$bin/libkrsonde.so" --bin "$bin" --windows 404850000 --check $args < /dev/zero > "$work/check.out" 2>&1 && st=0 || st=$?
    [ "$st" = 2 ] && tail -1 "$work/check.out" | grep -q -- "$want" || { ok=0; echo "  $args: status $st, $(tail -1 "$work/check.out")"; }
done
"$bin/libkrsonde.so" --bin "$work/no-programs" --windows 404850000 --check < /dev/zero > "$work/check.out" 2>&1 && st=0 || st=$?
[ "$st" = 2 ] && tail -1 "$work/check.out" | grep -q "libdft_detect.so is missing" || { ok=0; echo "  no programs: status $st"; }
if [ "$ok" = 1 ]; then pass "kr-sonde --check: 0 for good options, 2 and why for a bad one or a missing program"; else fail "kr-sonde --check"; fi
# --channel F:TYPE: TYPE whole (a typo is no RS41 nor M10), and F inside every window's usable half
# width: a channel further out would be aliased by its mixer, a signal elsewhere decoded and said
# to be at F; and the app starts kr-sonde again on whichever window the dongle is on
ok=1
long=RS41AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA
for c in "404.0M:RS41junk|not FREQ:TYPE" "404.0M:M10X|not FREQ:TYPE" "404.0M:RS41:invX|not FREQ:TYPE" "404.0M:$long|not FREQ:TYPE" \
    "404.0M:RS4|not FREQ:TYPE" "404.0M|not FREQ:TYPE" \
    "401.65M:RS41|outside its usable half width" "401.5M:RS41|outside its usable half width" \
    "405.3M:RS41|2360000 Hz from the window at 402940000 Hz" "403.0M:RS41|1850000 Hz from the window at 404850000 Hz"; do
    args=${c%%|*}
    want=${c#*|}
    "$bin/libkrsonde.so" --check --bin "$bin" --windows 404850000,402940000 --center 404850000 --channel "$args" < /dev/zero > "$work/check.out" 2>&1 && st=0 || st=$?
    [ "$st" = 2 ] && tail -1 "$work/check.out" | grep -q -- "$want" || { ok=0; echo "  --channel $args: status $st, $(tail -1 "$work/check.out")"; }
done
# good ones: a single window, every type by its name (and dft_detect's, IMET1RS, IMET5), :inv;
# two windows with a --usable that reaches F from both
for args in "--windows 405300000 --channel 405.3M:RS41" "--windows 405300000 --channel 404.5M:DFM:inv" \
    "--windows 405300000 --channel 405.0M:M10 --channel 405.1M:M20 --channel 405.2M:IMET4 --channel 405.4M:IMET54" \
    "--windows 405300000 --channel 405.5M:MTS01 --channel 405.6M:IMET1RS --channel 405.7M:IMET5" \
    "--windows 404850000,402940000 --usable 1M --channel 403.9M:RS41" "--center 404000000 --channel 404.9M:RS41:inv"; do
    # shellcheck disable=SC2086
    "$bin/libkrsonde.so" --check --bin "$bin" $args < /dev/zero > "$work/check.out" 2>&1 && st=0 || st=$?
    [ "$st" = 0 ] || { ok=0; echo "  $args: status $st, $(tail -1 "$work/check.out")"; }
done
# and a run with an aliased channel never decodes: the fixture's RS41 at 404.05 MHz, asked for at
# 401.65 MHz (2.4 MHz below, the same mixer), is refused, not reported at 401.65 MHz
"$bin/libkrsonde.so" --bin "$bin" --nodrop --windows 404500000 --channel 401.65M:RS41:inv < "$fx/sonde_rs41.cu8" > "$work/alias.kr" 2> "$work/alias.err" && st=0 || st=$?
[ "$st" = 2 ] && ! grep -q '"freq_hz":401650000' "$work/alias.kr" || { ok=0; echo "  an aliased channel ran: status $st, $(grep -c '"freq_hz":401650000' "$work/alias.kr") lines at 401.65 MHz"; }
if [ "$ok" = 1 ]; then pass "kr-sonde --channel: its type whole, its frequency inside every window"; else fail "kr-sonde --channel"; fi
# Options that would end every run at once with status 0, before a sample (--help, -h, the card's
# own --check: the app's comes first), and so be started again for ever: errors under --check.
# kr-sonde --help alone still lists the options, and exits 0.
ok=1
for c in "--help|is not one to run it with" "-h|is not one to run it with" "--check|is not an option to run kr-sonde with"; do
    args=${c%%|*}
    want=${c#*|}
    # shellcheck disable=SC2086
    "$bin/libkrsonde.so" --check --bin "$bin" --windows 404850000 --snr 8 $args < /dev/zero > "$work/check.out" 2>&1 && st=0 || st=$?
    [ "$st" = 2 ] && tail -1 "$work/check.out" | grep -q -- "$want" || { ok=0; echo "  $args: status $st, $(tail -1 "$work/check.out")"; }
done
"$bin/libkrsonde.so" --help > /dev/null 2> "$work/check.out" && grep -q -- "--max-channels" "$work/check.out" || { ok=0; echo "  --help alone: $(tail -1 "$work/check.out")"; }
if [ "$ok" = 1 ]; then pass "kr-sonde --check refuses --help, -h and a second --check, which end a run at once"; else fail "kr-sonde --check and --help"; fi
# Values read whole and kept to their range: a typo is named, not read as 0 or as its first digits
ok=1
for c in "--max-channels two|--max-channels \"two\": not a whole number" "--timeout 2m|--timeout \"2m\": not a number" \
    "--snr eight|--snr \"eight\": not a number" "--snr nan|--snr \"nan\": not a number" "--rate 0x249F00|not a frequency" \
    "--max-channels 0|out of range" "--max-channels 2.5|not a whole number" \
    "--dwell 0|out of range" "--never 403.9X|not a frequency" "--windows 404.85M,,x|not a frequency" \
    "--usable 950|must be from 18750 to 1200000 Hz" "--usable 2M|must be from 18750 to 1200000 Hz" "--center 0|not a frequency"; do
    args=${c%%|*}
    want=${c#*|}
    # shellcheck disable=SC2086
    "$bin/libkrsonde.so" --check --bin "$bin" --windows 404850000 $args < /dev/zero > "$work/check.out" 2>&1 && st=0 || st=$?
    [ "$st" = 2 ] && tail -1 "$work/check.out" | grep -q -- "$want" || { ok=0; echo "  $args: status $st, $(tail -1 "$work/check.out")"; }
done
for args in "--max-channels 8 --snr 0 --timeout 120 --first-frame 30" "--usable 950k --dwell 2.5 --block 0 --settle 0" \
    "--windows 404.85M,402.94M --center 402.94M --never 404.1M,405.5M" "--rate 2.4M --detect 2 --stall 3"; do
    # shellcheck disable=SC2086
    "$bin/libkrsonde.so" --check --bin "$bin" --windows 404850000 $args < /dev/zero > "$work/check.out" 2>&1 && st=0 || st=$?
    [ "$st" = 0 ] || { ok=0; echo "  $args: status $st, $(tail -1 "$work/check.out")"; }
done
if [ "$ok" = 1 ]; then pass "kr-sonde reads each value whole and in its range"; else fail "kr-sonde's option values"; fi

echo "== the APK's pointer to its source (SOURCES.txt)"
# A commit is the APK's source only when android/ had no changes of its own: in a checkout made
# here (git), SOURCES.txt must name the commit when clean, and say it is not the source when a file
# under android/ is changed or untracked; a change elsewhere, or an ignored build, does not count
if command -v git > /dev/null 2>&1; then
    g=$work/srcptr
    rm -rf "$g"
    mkdir -p "$g/android/native"
    cp "$here/sources.env" "$here/sources-txt.sh" "$g/android/native/"
    printf 'build/\n' > "$g/.gitignore"
    git -C "$g" init -q 2> /dev/null
    git -C "$g" add -A
    git -C "$g" -c user.name=test -c user.email=test@example.invalid commit -q -m test
    c=$(git -C "$g" rev-parse HEAD)
    srcptr() { KR_SOURCE_COMMIT="${1:-}" KR_SOURCE_DIRTY="${2:-}" KR_SOURCE_REPO=https://example.invalid/r sh "$g/android/native/sources-txt.sh"; }
    ok=1
    mkdir -p "$g/android/native/build" && touch "$g/android/native/build/x.o" "$g/README.md"
    srcptr > "$work/src-clean.txt"
    grep -q "at commit $c:" "$work/src-clean.txt" && ! grep -q "local changes" "$work/src-clean.txt" || { ok=0; echo "  clean: $(grep -m1 'repository' "$work/src-clean.txt")"; }
    touch "$g/android/native/new.c"
    srcptr > "$work/src-untracked.txt"
    grep -q "commit $c, but built with local changes" "$work/src-untracked.txt" || { ok=0; echo "  untracked: $(grep -m1 'repository' "$work/src-untracked.txt")"; }
    rm "$g/android/native/new.c"
    echo "# changed" >> "$g/android/native/sources.env"
    srcptr > "$work/src-changed.txt"
    grep -q "but built with local changes" "$work/src-changed.txt" || { ok=0; echo "  changed: $(grep -m1 'repository' "$work/src-changed.txt")"; }
    srcptr abc123 1 > "$work/src-given.txt"
    grep -q "commit abc123, but built with local changes" "$work/src-given.txt" || ok=0
    srcptr abc123 > "$work/src-given-clean.txt"
    grep -q "at commit abc123:" "$work/src-given-clean.txt" || ok=0
    if [ "$ok" = 1 ]; then pass "SOURCES.txt names the commit only when android/ has no changes of its own"; else fail "SOURCES.txt's commit"; fi
else
    echo "no git: SOURCES.txt's commit is not checked"
fi

if [ -n "${SONDE_SAMPLES:-}" ]; then
    echo "== radiosondes: radiosonde_auto_rx's samples (local only), several channels at once"
    S=$SONDE_SAMPLES
    T=${SAMPLE_SECONDS:-60}
    bytes=$((T * 96000 * 8))
    ref() { # decoder args... < first T seconds of the sample
        f=$1; shift
        head -c "$bytes" "$S/$f" | "$@" 2> /dev/null | grep '^{' || true
    }
    iq="--IQ 0.0 --lpIQ --dc - 96000 32"
    # shellcheck disable=SC2086
    ref rs41_96k_float.bin "$bin/librs41mod.so" --ecc2 --crc --ptu2 --json $iq > "$work/rs41.ref"
    # shellcheck disable=SC2086
    ref dfm09_96k_float.bin "$bin/libdfm09mod.so" --ecc --json --dist --auto $iq > "$work/dfm09.ref"
    # shellcheck disable=SC2086
    ref m20_96k_float.bin "$bin/libm10m20mod.so" --json --ptu $iq > "$work/m20.ref"
    ref imet4_96k_float.bin "$bin/libimet4iq.so" --iq 0.0 --lpIQ --dc - 96000 32 --json > "$work/imet4.ref"
    # shellcheck disable=SC2086
    ref m10_96k_float.bin "$bin/libm10m20mod.so" --json --ptu $iq > "$work/m10.ref"
    # shellcheck disable=SC2086
    ref imet54_96k_float.bin "$bin/libimet54mod.so" --ecc --json --ptu $iq > "$work/imet54.ref"
    # shellcheck disable=SC2086
    ref mts01_96k_float.bin "$bin/libmts01mod.so" --json $iq > "$work/mts01.ref"
    "$bin/iqmix" -n 4 -l 2 -g 2 -t "$T" -s 5 \
        "cf32@96000:$S/rs41_96k_float.bin:-600000:20" "cf32@96000:$S/dfm09_96k_float.bin:-200000:20" \
        "cf32@96000:$S/m20_96k_float.bin:250000:20" "cf32@96000:$S/imet4_96k_float.bin:650000:20" |
        "$bin/libkrsonde.so" --bin "$bin" --nodrop --windows 404500000 > "$work/mixA.kr" 2> "$work/mixA.log" || true
    "$bin/iqmix" -n 4 -l 2 -g 2 -t "$T" -s 6 \
        "cf32@96000:$S/m10_96k_float.bin:-500000:20" "cf32@96000:$S/imet54_96k_float.bin:-100000:20" \
        "cf32@96000:$S/mts01_96k_float.bin:400000:20" |
        "$bin/libkrsonde.so" --bin "$bin" --nodrop --windows 404500000 > "$work/mixB.kr" 2> "$work/mixB.log" || true
    for c in rs41:RS41:404500000:-600000:A dfm09:DFM:404500000:-200000:A m20:M20:404500000:250000:A imet4:IMET4:404500000:650000:A \
        m10:M10:404500000:-500000:B imet54:IMET54:404500000:-100000:B mts01:MTS01:404500000:400000:B; do
        n=${c%%:*}; rest=${c#*:}; t=${rest%%:*}; rest=${rest#*:}; w=${rest%%:*}; rest=${rest#*:}; o=${rest%%:*}; m=${rest#*:}
        # dfm09mod alone misses the first frame at the recording's start, which kr-sonde gets on
        # the second play (after the gap): every frame of the decoder alone's, the others listed
        superset=""
        [ "$t" = DFM ] && superset=--superset
        # shellcheck disable=SC2086
        if $PY "$here/test/check.py" sonde "$work/$n.ref" "$work/mix$m.kr" "$t" $((w + o)) $superset; then pass "auto_rx sample $n"; else fail "auto_rx sample $n"; fi
    done
fi

echo
if [ "$failed" -eq 0 ]; then
    echo "all native tests passed"
else
    echo "$failed native test(s) failed"
    exit 1
fi
