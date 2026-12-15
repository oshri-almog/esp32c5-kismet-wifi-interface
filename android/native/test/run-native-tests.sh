#!/bin/sh
# The app's native decoders on a PC, with no phone, no dongle and no radio (nothing transmits):
#
#   UAT          dump978's sample data (its 1143 messages, downlink and uplink, as text) goes
#                into the app's UAT frame decoder (../uat.c, built here as uat_test -t): its
#                "uat978" records must keep to the contract (its values, ranges and rules:
#                check.py, which must refuse a record outside them), under AddressSanitizer and
#                UBSan too. Frames made for the fields dump978's uat_decode.c reads wrongly or by
#                DO-282A alone (check.py uat-craft: frame bytes, no modulator) must come out as
#                DO-282B gives them. No UAT signal generator is in the repository: only with
#                UAT_SYNTH (a synthesiser of your own) does the demodulator run on I/Q of the same
#                messages, which it must print bit for bit as dump978 built from the same source
#                does, the samples split as the dongle's buffers come (256 KiB), as the debug
#                playback's (208332 bytes) and at random, then a noise sweep for the record, which
#                must never decode a wrong message.
#   FLARM band   test/flarm_test (../flarm.c: ADS-L, OGNTP, the FLARM clear header) on packet
#                fixtures (test/flarm-packets.txt, test identities near 0N 0E): each packet's
#                record, or the reason it is withheld (NoTrack, FLARM V6 and other types, OGN
#                encrypted and non-position packets, ADS-L payloads other than Traffic, reserved
#                keys and versions) or refused (CRC, parity), as flarm-packets.noldpc.expected
#                gives them for the app's build (which has no OGN LDPC: OGN is never sent), and,
#                when test/ogn-ldpc-table.sh can fetch SoftRF's table, as flarm-packets.expected
#                gives them with it; the records must keep to the contract (flarm_contract.py,
#                which must refuse a record outside it). Then noise, under ASan and UBSan, in
#                random chunks: no record; and channels closer than 200 kHz are refused. With
#                FLARM_IQ naming a directory of recordings (NAME.cu8 at 2 MS/s, NAME.args the
#                decoder's options, NAME.records the count; none are committed), each must give
#                its count, the same in any chunks.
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
#   Airband     the glib shim dumpvdl2 is built with (test/glibshim_test, under the sanitizers);
#                dumpvdl2 and acarsdec, built as the app builds them (programs/CMakeLists.txt, with
#                cmake; skipped without it), on their own test recordings made the dongle's 8-bit
#                I/Q (test/airband_iq): dumpvdl2's VDL2 recording must give the two frames its CI
#                expects, as it does from the 16-bit original; acarsdec's four-channel recording,
#                amplitude-modulated onto four channels at 960 kS/s, must give at least the
#                messages acarsdec takes from the audio itself (when built with libsndfile).
#                The JSON lines go to fixtures/ for the app's JVM tests, which make records of
#                them through the app's adapters and hold every record to the contracts.
#   HFDL         dumphfdl (../hfdl, the same CMake build as the APK's, for the PC: CMake needed,
#                else skipped) must start, name its version and libacars', and load the APK's
#                system table; with HFDL_TEST_IQ naming a recording (8-bit unsigned I/Q at
#                250 kS/s, centred on 8901 kHz: no HFDL recording is in the repository or
#                fetched), it decodes it on the preset's 15 channels, as the app runs it (the
#                samples on its stdin), and leaves the lines in work/hfdl.jsonl and the recording
#                in fixtures/ for the app's JVM tests (EndToEndTest.hfdlFromARecording, through
#                HfdlAdapter to Kismet's records); HFDL_TEST_PDUS, if given, is the number of
#                PDUs it must decode.
#   Iridium      iridium-sniffer (third_party, with patches/iridium-sniffer-kr.patch) and FFTW
#                built with CMake, as build-native.sh builds them for the phone: --kr-json must
#                refuse every output that carries content (voice, pages, ACARS text, the web map,
#                the feeds: exit 2), and read the app's samples from stdin (-f -), its first line
#                its start line, and nothing but bursts, ring alerts, broadcasts, ACARS fields and
#                stats ever. CMake is the system's, else the Android SDK's (with its Ninja), as
#                build-native.sh takes it; skipped when there is neither.
#   Aero         kr-aero (../kraero.cpp, with JAERO's DSP and libcorrect, built here as for the app)
#                on JAERO's own sample recordings (fetched at a pinned commit, checked by SHA-256,
#                read with stb_vorbis, fetched the same way): its Aero-H (10500 bps) recording as
#                audio (kr-aero's test mode: JAERO's own front end) must give at least 150
#                messages; its first minute placed in an RTL dongle's stream (test/aeromix) on a
#                channel of the plan, kr-aero's whole path (filter bank, search for the dongle's
#                error, demodulator fed I/Q) the same messages, nearly all of them, on 1 thread as
#                on 4; under AddressSanitizer and UBSan, as built for speed. Every line kept to its
#                fields and ranges, and no text (check.py aero-json). With ffmpeg, its P-channel
#                (600 bps) recording, which is Opus, the same way on two P-channels. Noise gives no
#                message; an option it cannot take is refused, and why said, by --check too.
#   SOURCES.txt  in a git checkout made for the test, the APK's pointer to its source must name
#                the commit only when android/ has no changes of its own.
#   Local only   with SONDE_SAMPLES naming a directory of radiosonde_auto_rx's sample recordings
#                (rs41_96k_float.bin ...; they carry no licence, so they are never committed or
#                fetched here), the same for RS41, DFM, M10, M20, iMet-4, iMet-54 and MTS-01, four
#                and three to a stream: several channels at once. With IRIDIUM_SAMPLES naming a
#                directory with gr-iridium's prbs15-2M-20dB.sigmf-data (no licence of its own: local
#                only), iridium-sniffer --kr-json must give a burst line for every frame its own
#                RAW output has, and its lines go to OUT/iridium (*.kr.jsonl) for the app's
#                IridiumContractTest. With AERO_SAMPLES naming a
#                directory of synthetic Inmarsat Aero recordings (NAME.cu8, at 1.536 MS/s centred
#                on 1545.6 MHz, with NAME.json, the messages in them), kr-aero must decode every
#                message in each, and none that is not (check.py aero-manifest). They are made
#                outside this repository and never committed.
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
# fetch-sources.sh does nothing for a source already at its pinned version: run it when one is
# missing (a tree fetched before a source was added) and it fetches that one
for src in dump978 RS dumpvdl2 acarsdec dumphfdl iridium-sniffer fftw inmarsat-sniffer; do
    [ -d "$tp/$src" ] || { sh "$here/fetch-sources.sh"; break; }
done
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

echo "== UAT: dump978's sample data through the app's frame decoder"
# The frames as dump978 printed them, into what the app makes of a frame the demodulator found
# (uat_test -t): no I/Q, as no UAT signal generator is in the repository
zcat "$tp/dump978/sample-data.txt.gz" | sed 's/;.*/;/' > "$work/uat_msgs.txt"
total=$(wc -l < "$work/uat_msgs.txt")
down=$(grep -c '^-' "$work/uat_msgs.txt")
echo "messages: $total in the sample data ($down downlink)"
cp "$work/uat_msgs.txt" "$fx/uat_frames.txt"
"$bin/uat_test" -t "$work/uat_msgs.txt" > "$fx/uat_frames.jsonl" 2> /dev/null
echo "$down" > "$fx/uat_frames.expected"
if $PY "$here/test/check.py" uat-json "$fx/uat_frames.jsonl" "$down"; then pass "uat978 records of dump978's sample frames"; else fail "uat978 records of dump978's sample frames"; fi
if "$bin/uat_test_san" -t "$work/uat_msgs.txt" > "$work/uat_frames_san.jsonl" 2> "$work/uat_frames_san.err" &&
    cmp -s "$work/uat_frames_san.jsonl" "$fx/uat_frames.jsonl"; then
    pass "the same under AddressSanitizer and UBSan"
else
    fail "UAT frames${san:+ under the sanitizers}: $(grep -m1 -E 'ERROR|runtime error' "$work/uat_frames_san.err" || echo "not as without them")"
fi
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
# it does not set (no ground target, no ADS-R, no code 37-39 in a call sign), frames are made
# (check.py uat-craft: frame bytes, as dump978 prints a frame; no modulator) for the frame decoder
$PY "$here/test/check.py" uat-craft "$work/uat_crafted.txt"
"$bin/uat_test_san" -t "$work/uat_crafted.txt" > "$work/uat_crafted.jsonl" 2> "$work/uat_crafted.err" || true
if $PY "$here/test/check.py" uat-crafted "$work/uat_crafted.jsonl"; then
    pass "UAT frames made for DO-282B's fields: as DO-282B gives them"
else
    fail "UAT frames made for DO-282B's fields$(grep -m1 -E 'ERROR|runtime error' "$work/uat_crafted.err" | sed 's/^/: /')"
fi
# The demodulator (dump978's, in uat.c) on I/Q of the same messages, only where a UAT baseband
# synthesiser is given (UAT_SYNTH: a program that writes 8-bit I/Q at 2.083334 MS/s of messages in
# dump978's text form, with the arguments SEED SIGMA AMPLITUDE OFFSET_HZ). None is in the
# repository: a UAT signal generator could feed a transmitter.
if [ -n "${UAT_SYNTH:-}" ] && [ -x "$UAT_SYNTH" ]; then
    echo "== UAT: the demodulator on I/Q of the sample data (UAT_SYNTH, local only)"
    "$UAT_SYNTH" 1 4 60 15000 < "$work/uat_msgs.txt" > "$fx/uat.cu8"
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
    if $PY "$here/test/check.py" uat-json "$fx/uat.jsonl" "$down"; then pass "uat978 records from I/Q"; else fail "uat978 records from I/Q"; fi
    "$UAT_SYNTH" 1 4 60 15000 < "$work/uat_crafted.txt" > "$work/uat_crafted.cu8"
    "$bin/uat_test_san" "$work/uat_crafted.cu8" > "$work/uat_crafted_iq.jsonl" 2> /dev/null || true
    if $PY "$here/test/check.py" uat-crafted "$work/uat_crafted_iq.jsonl"; then pass "crafted UAT frames from I/Q"; else fail "crafted UAT frames from I/Q"; fi
    echo "noise sweep (amplitude 60, -40 kHz off): the app's decoder against dump978's own, and no wrong downlink"
    for s in 6 10 14 18 22; do
        "$UAT_SYNTH" 1 "$s" 60 -40000 < "$work/uat_msgs.txt" > "$work/sweep.cu8"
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
else
    rm -f "$fx/uat.cu8" "$fx/uat.jsonl" "$fx/uat.expected"
    echo "UAT: no UAT_SYNTH, the demodulator's tests on I/Q are skipped (the frame decoder's ran above)"
fi

echo "== FLARM band: packet fixtures and noise through the app's decoder"
# shellcheck disable=SC2086
$CC -O2 -Wall -Wextra -Wno-unused-parameter -Werror -o "$bin/flarm_test" "$here/test/flarm_test.c" -lm -lpthread
# shellcheck disable=SC2086
$CC -O1 -Wall -Wextra -Wno-unused-parameter $san -o "$bin/flarm_test_san" "$here/test/flarm_test.c" -lm -lpthread
# the fixtures for the app's JVM tests (EndToEndTest), which run them through FlarmAdapter
cp "$here/test/flarm-packets.txt" "$here/test/flarm-packets.noldpc.expected" "$fx/"
"$bin/flarm_test_san" -p "$here/test/flarm-packets.txt" > "$work/flarm_packets.txt" 2> "$work/flarm_packets.err" || true
if cmp -s "$work/flarm_packets.txt" "$here/test/flarm-packets.noldpc.expected"; then
    pass "FLARM-band packet fixtures, as the app is built (no OGN LDPC): $(grep -c ' {' "$work/flarm_packets.txt") records, $(grep -c ' withheld ' "$work/flarm_packets.txt") withheld, $(grep -c ' rejected ' "$work/flarm_packets.txt") refused"
else
    fail "FLARM-band packet fixtures: $(diff "$here/test/flarm-packets.noldpc.expected" "$work/flarm_packets.txt" | grep -m1 '^[<>]' || grep -m1 -E 'ERROR|runtime error' "$work/flarm_packets.err")"
fi
if grep -q '"protocol":"ogn"' "$work/flarm_packets.txt"; then fail "an OGN record from a build without the LDPC"; fi
ldpc_h=$OUT/obj/ogn_ldpc_table.h
if sh "$here/test/ogn-ldpc-table.sh" "$ldpc_h" > /dev/null 2>&1; then
    # shellcheck disable=SC2086
    $CC -O1 -Wall -Wextra -Wno-unused-parameter $san -DKR_OGN_LDPC -I"$OUT/obj" -o "$bin/flarm_test_ldpc" \
        "$here/test/flarm_test.c" -lm -lpthread
    "$bin/flarm_test_ldpc" -p "$here/test/flarm-packets.txt" > "$work/flarm_packets_ldpc.txt" 2> "$work/flarm_packets_ldpc.err" || true
    if cmp -s "$work/flarm_packets_ldpc.txt" "$here/test/flarm-packets.expected"; then
        pass "FLARM-band packet fixtures with OGN's LDPC (SoftRF's table, host only)"
    else
        fail "FLARM-band packet fixtures with OGN's LDPC: $(diff "$here/test/flarm-packets.expected" "$work/flarm_packets_ldpc.txt" | grep -m1 '^[<>]')"
    fi
    sed -n 's/^[a-z0-9_]* {/{/p' "$work/flarm_packets_ldpc.txt" > "$work/flarm_records.jsonl"
else
    echo "SKIP: OGN's LDPC table (no network for test/ogn-ldpc-table.sh): the OGN fixtures with it"
    sed -n 's/^[a-z0-9_]* {/{/p' "$work/flarm_packets.txt" > "$work/flarm_records.jsonl"
fi
if $PY "$here/test/flarm_contract.py" "$work/flarm_records.jsonl" > "$work/flarm_contract.txt"; then
    pass "FLARM-band records keep to the contract ($(tail -1 "$work/flarm_contract.txt"))"
else
    fail "FLARM-band records outside the contract: $(head -1 "$work/flarm_contract.txt")"
fi
# ... and the check refuses a record outside it: each of these changes alone
good='{"protocol":"ogn","address":"0e0001","address_type":"ogn","icao":false,"relay_count":0,"emergency":false,"stealth":false,"lat":0.060007,"lon":0.080013,"fix_quality":1,"fix_3d":true,"time_s":30,"dop":1.2,"alt_msl_m":900,"gs_ms":30.1,"track_deg":119.9,"climb_ms":-0.5,"turn_dps":3.0,"aircraft_type":1,"aircraft_type_name":"glider","fec_corrected":0,"freq_khz":868200,"level_dbfs":-40.0,"snr_db":30.0,"freq_err_khz":0.0}'
echo "$good" > "$work/flarm_good.jsonl"
if $PY "$here/test/flarm_contract.py" "$work/flarm_good.jsonl" > /dev/null; then took=0; else took=1; fail "flarm_contract.py refuses the contract's own record"; fi
for bad in '"stealth":true' '"address":"0E0001"' '"address_type":"icao"' '"relay_count":4' '"fix_3d":false' \
    '"aircraft_type":2' '"dop":0.5' '"freq_khz":900000' '"freq_err_khz":75.0' '"protocol":"famp"' '"fec_corrected":7'; do
    key=${bad%%:*}
    echo "$good" | sed "s/$key:[^,}]*/$bad/" > "$work/flarm_bad.jsonl"
    if $PY "$here/test/flarm_contract.py" "$work/flarm_bad.jsonl" > /dev/null; then took=1; echo "  flarm_contract.py took $bad"; fi
done
for extra in '"text":"hello"' '"no_track":true' '"payload":"00ff"'; do
    echo "$good" | sed "s/}\$/,$extra}/" > "$work/flarm_bad.jsonl"
    if $PY "$here/test/flarm_contract.py" "$work/flarm_bad.jsonl" > /dev/null; then took=1; echo "  flarm_contract.py took $extra"; fi
done
if [ "$took" -eq 0 ]; then pass "flarm_contract.py holds a record to the contract's values, ranges and rules"; else fail "flarm_contract.py took a record outside the contract"; fi
# noise alone, in random chunks, under ASan and UBSan: nothing may come out of it
$PY -c "import random, sys; r = random.Random(7); sys.stdout.buffer.write(bytes(min(255, max(0, int(round(127.5 + r.gauss(0, 30))))) for _ in range(8000000)))" > "$work/flarm_noise.cu8"
for c in "-C 868862500 -c 868200000,868400000,869525000" "-C 916600000 -c 916200000"; do
    # shellcheck disable=SC2086
    if "$bin/flarm_test_san" -k 0 -s 5 $c "$work/flarm_noise.cu8" > "$work/flarm_noise.jsonl" 2> "$work/flarm_noise.err" &&
        [ ! -s "$work/flarm_noise.jsonl" ]; then
        pass "FLARM band, noise ($c): no record"
    else
        fail "FLARM band, noise ($c): $(grep -m1 -E 'ERROR|runtime error' "$work/flarm_noise.err" || wc -l < "$work/flarm_noise.jsonl") "
    fi
done
rm -f "$work/flarm_noise.cu8"
# channels nearer than 200 kHz would each send the same packet (one is taken 60 kHz off): refused
if "$bin/flarm_test" -C 868862500 -c 868200000,868250000 /dev/null > /dev/null 2> "$work/flarm_close.err"; then
    fail "FLARM band: channels 50 kHz apart were taken"
elif grep -q "closer than 200 kHz" "$work/flarm_close.err"; then
    pass "FLARM band: channels closer than 200 kHz are refused"
else
    fail "FLARM band, channels 50 kHz apart: $(head -1 "$work/flarm_close.err")"
fi
if [ -n "${FLARM_IQ:-}" ]; then
    for f in "$FLARM_IQ"/*.cu8; do
        n=$(basename "$f" .cu8)
        [ -f "$FLARM_IQ/$n.args" ] && [ -f "$FLARM_IQ/$n.records" ] || continue
        args=$(cat "$FLARM_IQ/$n.args")
        want=$(cat "$FLARM_IQ/$n.records")
        # shellcheck disable=SC2086
        "$bin/flarm_test" $args "$f" > "$work/flarm_iq.jsonl" 2> /dev/null
        # shellcheck disable=SC2086
        "$bin/flarm_test_san" -k 0 -s 9 $args "$f" > "$work/flarm_iq_r.jsonl" 2> "$work/flarm_iq_r.err" || true
        got=$(wc -l < "$work/flarm_iq.jsonl")
        if [ "$got" -eq "$want" ] && $PY "$here/test/flarm_contract.py" "$work/flarm_iq.jsonl" > /dev/null &&
            [ "$(sort "$work/flarm_iq.jsonl")" = "$(sort "$work/flarm_iq_r.jsonl")" ]; then
            pass "FLARM band, $n: $got records, in any chunks"
        else
            fail "FLARM band, $n: $got records ($want expected)"
        fi
    done
fi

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

# CMake: the system's, else the Android SDK's, which comes with Ninja (and there may be no make)
if ! command -v cmake > /dev/null 2>&1; then
    sdk=${ANDROID_HOME:-${ANDROID_SDK_ROOT:-}}
    for c in "$sdk/cmake/${CMAKE_VERSION:-3.22.1}/bin" "$sdk"/cmake/*/bin; do
        if [ -n "$sdk" ] && [ -x "$c/cmake" ]; then
            PATH="$c:$PATH"
            break
        fi
    done
fi
gen=""
if ! command -v make > /dev/null 2>&1 && command -v ninja > /dev/null 2>&1; then gen="-G Ninja"; fi

echo "== airband: dumpvdl2's and acarsdec's test recordings through the app's builds of them"
$CC -O2 -Wall -o "$bin/airband_iq" "$here/test/airband_iq.c" -lm
# the glib shim dumpvdl2 is built with, under the sanitizers where there are any
# shellcheck disable=SC2086
$CC -O1 -Wall -Wextra $san -I"$here/glibshim" -o "$bin/glibshim_test" "$here/test/glibshim_test.c" "$here/glibshim/glibshim.c" -lpthread
if "$bin/glibshim_test" > "$work/glibshim.txt" 2>&1; then pass "airband: the glib shim's queue and byte array"; else fail "airband: the glib shim ($(head -3 "$work/glibshim.txt"))"; fi
if command -v cmake > /dev/null 2>&1; then
    gen=""
    command -v ninja > /dev/null 2>&1 && gen="-G Ninja"
    # shellcheck disable=SC2086
    cmake -S "$here/programs" -B "$OUT/airband" $gen -DCMAKE_BUILD_TYPE=Release > "$work/airband_cmake.log" 2>&1 &&
        cmake --build "$OUT/airband" --target dumpvdl2 acarsdec -j "${JOBS:-2}" >> "$work/airband_cmake.log" 2>&1 &&
        cp "$OUT/airband/libdumpvdl2.so" "$OUT/airband/libacarsdec.so" "$bin/" || fail "airband: the build (see $work/airband_cmake.log)"
    if [ -x "$bin/libdumpvdl2.so" ]; then
        V=$tp/dumpvdl2/test/vdl2_model_16b_1050kHz.wav
        "$bin/airband_iq" s16 < "$V" > "$fx/vdl2_model.cu8"
        vdl() { "$bin/libdumpvdl2.so" --iq-file "$1" --sample-format "$2" --centerfreq 136975000 --output "decoded:$3:file:path=-" 136975000; }
        vdl "$V" S16_LE json > "$work/vdl2_s16.jsonl" 2> /dev/null || true
        vdl "$fx/vdl2_model.cu8" U8 json > "$fx/vdl2_model.jsonl" 2> /dev/null || true
        vdl "$fx/vdl2_model.cu8" U8 text > "$work/vdl2_u8.txt" 2> /dev/null || true
        # dumpvdl2's CI: its two frames (a TAF and a METAR, X.25 data to an aircraft) end in these
        # octets, which the text output dumps in hex
        ci=$(grep -Ec '20 2d 52 41 20 42 52 20 4f 56 43 30 30 35 0a|20 53 4c 50 31 33 35 0a' "$work/vdl2_u8.txt" || true)
        want=$(grep -c '^{' "$work/vdl2_s16.jsonl" || true)
        got=$(grep -c '^{' "$fx/vdl2_model.jsonl" || true)
        if [ "$want" -ge 2 ] && [ "$got" -ge "$want" ] && [ "$ci" = 2 ]; then
            pass "airband: dumpvdl2's recording as 8-bit I/Q, $got frames (from 16 bits: $want), its CI's 2 among them"
        else
            fail "airband: dumpvdl2's recording ($want frames from 16 bits, $got from 8, $ci of its CI's 2)"
        fi
    fi
    if [ -x "$bin/libacarsdec.so" ]; then
        A=$tp/acarsdec/test.wav
        # its four channels on four frequencies around the dongle's centre, 225-275 kHz apart:
        # acarsdec's channel filter (a sum over each 1/12000 s) lets a neighbour 25 kHz away
        # through only about 28 dB down, which costs this recording its weakest message when its
        # channels are the preset's neighbours
        "$bin/airband_iq" am 960000 131687500 131325000 131550000 131825000 132050000 < "$A" > "$fx/acars_test.cu8"
        "$bin/libacarsdec.so" -T --output json:file:path=- --iqfile file="$fx/acars_test.cu8",sr=960000,format=U8 -c 131.6875 \
            131.325 131.550 131.825 132.050 > "$fx/acars_test.jsonl" 2> /dev/null || true
        got=$(grep -c '^{' "$fx/acars_test.jsonl" || true)
        # the floor: what acarsdec takes from the audio itself (a reference build with libsndfile),
        # else the count this test first saw
        floor=${ACARS_TEST_MESSAGES:-0}
        if pkg-config --exists sndfile 2> /dev/null; then
            ACD=$tp/acarsdec
            # shellcheck disable=SC2046
            if $CC -O2 -w -DHAVE_CJSON -DWITH_SNDFILE -include strings.h -include netinet/in.h -I"$tp/cJSON" -o "$bin/acarsdec_snd" \
                "$ACD/acars.c" "$ACD/acarsdec.c" "$ACD/label.c" "$ACD/msk.c" "$ACD/soundfile.c" "$ACD/output.c" "$ACD/netout.c" \
                "$ACD/fileout.c" "$ACD/lib.c" "$ACD/statsd.c" "$ACD/iqfile.c" "$tp/cJSON/cJSON.c" $(pkg-config --cflags --libs sndfile) -lm -lpthread 2> "$work/acarsdec_snd.log"; then
                "$bin/acarsdec_snd" --output json:file:path=- --sndfile "$A" > "$work/acars_snd.jsonl" 2> /dev/null || true
                floor=$(grep -c '^{' "$work/acars_snd.jsonl" || true)
            fi
        fi
        if [ "$got" -gt 0 ] && [ "$got" -ge "$floor" ]; then
            pass "airband: acarsdec's recording as AM I/Q at 960 kS/s, $got messages (from the audio: $floor)"
        else
            fail "airband: acarsdec's recording, $got messages (from the audio: $floor)"
        fi
    fi
else
    echo "no cmake: dumpvdl2 and acarsdec are not checked"
fi

echo "== Inmarsat Aero: kr-aero on JAERO's sample recordings"
# kr-aero (../kraero.cpp) with JAERO's DSP and libcorrect (third_party/inmarsat-sniffer/jaero_dsp),
# as programs/CMakeLists.txt builds them for the app. The recordings and stb_vorbis (to read them)
# are fetched here at pinned commits and checked by their SHA-256 (MIT: JAERO; stb_vorbis public
# domain or MIT); without the network, or a C++ compiler, these tests are skipped
CXX=${CXX:-c++}
JAERO_REF=1d4e515921244aec1d85a03f5f38b4e7818fdbe6
JAERO_H_SHA=9f57c17f90da372e16aba8ec3707c5b9ff1337583a7f4bc194824f9dfc5b57aa
JAERO_P_SHA=96b8331f3745885e2af873a56c5a1f927534d112adfe12925ea1ae3929ba8235
STB_REF=033efa1bcb750136ac98e997d53833b758e0089b
STB_SHA=97a8febc738e6a29fafc8d8bc557c7f17ad3db7ba6544485f59395cc6008b764
am=$OUT/aero-material
mkdir -p "$am" "$OUT/obj/aero" "$OUT/obj/aero_san"
pinned() { # URL SHA256 FILE: fetched once, and only ever used with that hash
    if [ ! -f "$3" ] || [ "$(sha256sum "$3" | cut -d' ' -f1)" != "$2" ]; then
        rm -f "$3"
        curl -fsSL --retry 3 -o "$3.part" "$1" 2> /dev/null && mv "$3.part" "$3" || { rm -f "$3.part"; return 1; }
    fi
    [ "$(sha256sum "$3" | cut -d' ' -f1)" = "$2" ]
}
if ! command -v "$CXX" > /dev/null 2>&1; then
    echo "no C++ compiler ($CXX): kr-aero's tests are skipped"
else
    JD=$tp/inmarsat-sniffer/jaero_dsp
    jsrc="DSP aerol mskdemodulator oqpskdemodulator coarsefreqestimate fftrwrapper fftwrapper jfft jconvolutionalcodec"
    for f in "$JD"/libcorrect/src/convolutional/*.c; do
        o=c_$(basename "$f" .c).o
        $CC -O3 -w -UNDEBUG -I"$JD/libcorrect/include" -c "$f" -o "$OUT/obj/aero/$o"
        # shellcheck disable=SC2086
        $CC -O1 -w -UNDEBUG $san -I"$JD/libcorrect/include" -c "$f" -o "$OUT/obj/aero_san/$o"
    done
    for f in $jsrc; do
        $CXX -std=c++17 -O3 -w -UNDEBUG -I"$JD" -I"$JD/libcorrect/include" -c "$JD/$f.cpp" -o "$OUT/obj/aero/j_$f.o"
        # shellcheck disable=SC2086
        $CXX -std=c++17 -O1 -w -UNDEBUG $san -I"$JD" -I"$JD/libcorrect/include" -c "$JD/$f.cpp" -o "$OUT/obj/aero_san/j_$f.o"
    done
    aflags="-std=c++17 -Wall -Wextra -Wno-unused-parameter -UNDEBUG -I$JD -I$JD/libcorrect/include"
    # shellcheck disable=SC2086
    $CXX -O3 $aflags -o "$bin/libkraero.so" "$here/kraero.cpp" "$OUT"/obj/aero/*.o -lm -lpthread
    # shellcheck disable=SC2086
    $CXX -O1 $aflags $san -o "$bin/kraero_san" "$here/kraero.cpp" "$OUT"/obj/aero_san/*.o -lm -lpthread
    $CC -O2 -Wall -Wextra -o "$bin/aeromix" "$here/test/aeromix.c" -lm
    KA=$bin/libkraero.so
    KAS=$bin/kraero_san

    # its options: each refused (status 2, an error line saying why) or taken, under --check, which
    # reads nothing; --check refuses --help and a second --check, with which every run would end at once
    ok=1
    for c in "--channels 1546137300:8400|C-channel voice" "--channels 1547000000:600|outside" "--rate 2048000|--rate" \
        "--rate 1536000x|--rate" "--search 60000|--search" "--threads 0|--threads" "--threads 9|--threads" \
        "--offset|--offset" "--stats -1|--stats" "--channels 1545.114134M:700|--channels" "--channels ,|--channels" \
        "--audio 48000:8400|--audio" "--bogus|unknown option" "--help|--help" "-h|-h" "--check|--check twice"; do
        args=${c%%|*}
        want=${c#*|}
        # shellcheck disable=SC2086
        "$KAS" --check $args < /dev/null > "$work/aero_check.out" 2> "$work/aero_check.err" && st=0 || st=$?
        if [ "$st" != 2 ] || ! grep -q '^{"kr":"error","message":".*'"$(printf '%s' "$want" | sed 's/[][\.*^$-]/\\&/g')" "$work/aero_check.out" ||
            ! grep -q '^kr-aero: ' "$work/aero_check.err"; then
            ok=0
            echo "  $args: status $st, $(head -c 200 "$work/aero_check.out")"
        fi
    done
    for args in "" "--no-10500" "--channels 1545114134:600,1545124261:1200 --search 20000 --offset -1500" \
        "--channels 1545.114134M:600 --stats 0 --threads 1" "--rate 3072000"; do
        # shellcheck disable=SC2086
        "$KAS" --check $args < /dev/null > "$work/aero_check.out" 2>&1 && st=0 || st=$?
        [ "$st" = 0 ] && [ ! -s "$work/aero_check.out" ] || { ok=0; echo "  $args: status $st, $(head -c 200 "$work/aero_check.out")"; }
    done
    "$KA" --help 2> "$work/aero_help.txt" && grep -q -- "--channels" "$work/aero_help.txt" || { ok=0; echo "  --help"; }
    if [ "$ok" = 1 ]; then pass "kr-aero refuses what it cannot take, and says why"; else fail "kr-aero's options"; fi

    # noise only (10 s): nothing decoded, nothing broken (under AddressSanitizer and UBSan, where
    # the compiler has them)
    head -c 30720000 /dev/urandom | "$KAS" --stats 5 > "$work/aero_noise.kr" 2> "$work/aero_noise.err" && st=0 || st=$?
    if [ "$st" = 0 ] && [ "$(grep -c '"msg"' "$work/aero_noise.kr")" = 0 ] &&
        grep -q '^{"kr":"stats","seconds":10,' "$work/aero_noise.kr" && $PY "$here/test/check.py" aero-json "$work/aero_noise.kr" 0 > /dev/null; then
        pass "kr-aero on noise: no message"
    else
        fail "kr-aero on noise: status $st$(grep -m1 -E 'ERROR|runtime error' "$work/aero_noise.err" | sed 's/^/: /')"
    fi

    jaero=https://raw.githubusercontent.com/jontio/JAERO/$JAERO_REF/samples
    if command -v sha256sum > /dev/null 2>&1 && command -v curl > /dev/null 2>&1 &&
        pinned "https://raw.githubusercontent.com/nothings/stb/$STB_REF/stb_vorbis.c" "$STB_SHA" "$am/stb_vorbis.c" &&
        pinned "$jaero/10.5k_sample.ogg" "$JAERO_H_SHA" "$am/10.5k_sample.ogg"; then
        $CC -O2 -w -c "$am/stb_vorbis.c" -o "$OUT/obj/stb_vorbis.o"
        $CC -O2 -Wall -Wextra -o "$bin/ogg2s16" "$here/test/ogg2s16.c" "$OUT/obj/stb_vorbis.o" -lm
        # JAERO's Aero-H (10500 bps) recording: 4 minutes of a receiver's audio at 44.1 kHz, the
        # channel near 6 kHz; to 48 kHz, the rate JAERO's demodulator takes
        "$bin/ogg2s16" "$am/10.5k_sample.ogg" 48000 > "$work/aeroh.s16" 2> /dev/null
        "$KA" --audio 48000:10500:6000 < "$work/aeroh.s16" > "$work/aeroh_audio.kr"
        # 159 messages (117 ACARS) when this was written; the decoder's own front end, as JAERO's
        if $PY "$here/test/check.py" aero-json "$work/aeroh_audio.kr" 150 110; then pass "kr-aero on JAERO's Aero-H recording"; else fail "kr-aero on JAERO's Aero-H recording"; fi
        # the same recording's first 60 s placed in the dongle's stream on an Aero-H channel of the
        # plan (1546.0053 MHz, 405.3 kHz above the centre): kr-aero's whole path (its filter bank,
        # its search for the dongle's error, the demodulator fed I/Q) must find what the audio
        # gives, nothing it does not (it can miss the first seconds, while it locks: 36 of 36 when
        # this was written, 34 before the search's ties went to the nearer offset), on 1 thread
        # as on 4, the same
        head -c 5760000 "$work/aeroh.s16" > "$work/aeroh60.s16"
        "$KA" --audio 48000:10500:6000 < "$work/aeroh60.s16" > "$work/aeroh60_audio.kr"
        "$bin/aeromix" -t 60 "$work/aeroh60.s16:6000:405300:9000" > "$fx/aero.cu8"
        "$KA" < "$fx/aero.cu8" > "$fx/aero.kr"
        "$KA" --threads 1 < "$fx/aero.cu8" > "$work/aero_t1.kr"
        if $PY "$here/test/check.py" aero-json "$fx/aero.kr" 25 && $PY "$here/test/check.py" aero-same "$work/aeroh60_audio.kr" "$fx/aero.kr" 0.85; then
            pass "kr-aero's I/Q path on the Aero-H recording, as its audio"
        else
            fail "kr-aero's I/Q path on the Aero-H recording"
        fi
        grep '"msg"' "$fx/aero.kr" | sort > "$work/a"
        grep '"msg"' "$work/aero_t1.kr" | sort > "$work/b"
        if cmp -s "$work/a" "$work/b"; then pass "kr-aero on 1 thread and on 4: the same messages"; else fail "kr-aero on 1 thread and on 4 differ"; fi
        grep -c '"msg"' "$fx/aero.kr" > "$fx/aero.expected"
        # the same, a minute of it under AddressSanitizer and UBSan (JAERO's code as well)
        if "$KAS" --audio 48000:10500:6000 < "$work/aeroh60.s16" > "$work/aeroh_san.kr" 2> "$work/aeroh_san.err" &&
            cmp -s "$work/aeroh60_audio.kr" "$work/aeroh_san.kr"; then
            pass "kr-aero on the Aero-H recording${san:+ under AddressSanitizer and UBSan}: as built for speed"
        else
            fail "kr-aero on the Aero-H recording${san:+ under AddressSanitizer and UBSan}$(grep -m1 -E 'ERROR|runtime error' "$work/aeroh_san.err" | sed 's/^/: /')"
        fi
    else
        echo "JAERO's recordings or stb_vorbis could not be fetched: kr-aero's tests on them are skipped"
    fi
    # JAERO's P-channel (600 bps) recording is Opus, which only ffmpeg here reads (a damaged
    # stream): with ffmpeg, its two channels (1 and 6 kHz in the audio: 11 and 4 messages when this
    # was written) by the audio, and placed on two P-channels of the plan (10 and 3 of them: the
    # I/Q path loses the first message of a channel while it finds the dongle's error and locks);
    # and the same with the search 10 times as wide (--search 30000, for a dongle or a HackRF
    # without a TCXO), which must find the same offset, not one a channel spacing away
    if command -v ffmpeg > /dev/null 2>&1 && pinned "$jaero/600bps_sample.ogg" "$JAERO_P_SHA" "$am/600bps_sample.ogg"; then
        ffmpeg -nostdin -loglevel error -i "$am/600bps_sample.ogg" -f s16le -ac 1 -ar 48000 -y "$work/aerop.s16" 2> /dev/null || true
        "$KA" --audio 48000:600:1000 < "$work/aerop.s16" > "$work/aerop1_audio.kr"
        "$KA" --audio 48000:600:6000 < "$work/aerop.s16" > "$work/aerop6_audio.kr"
        "$bin/aeromix" "$work/aerop.s16:1000:-485866:1500" "$work/aerop.s16:6000:-440712:1500" > "$work/aerop.cu8"
        "$KA" --no-10500 < "$work/aerop.cu8" > "$work/aerop.kr"
        "$KA" --no-10500 --search 30000 < "$work/aerop.cu8" > "$work/aerop_wide.kr"
        cat "$work/aerop1_audio.kr" "$work/aerop6_audio.kr" > "$work/aerop_audio.kr"
        if $PY "$here/test/check.py" aero-json "$work/aerop1_audio.kr" 10 10 && $PY "$here/test/check.py" aero-json "$work/aerop6_audio.kr" 4 4 &&
            $PY "$here/test/check.py" aero-same "$work/aerop_audio.kr" "$work/aerop.kr" 0.75 &&
            $PY "$here/test/check.py" aero-offset "$work/aerop_wide.kr" 200 &&
            $PY "$here/test/check.py" aero-same "$work/aerop_audio.kr" "$work/aerop_wide.kr" 0.75; then
            pass "kr-aero on JAERO's P-channel recording, by its audio and its I/Q path"
        else
            fail "kr-aero on JAERO's P-channel recording"
        fi
    else
        echo "no ffmpeg (or no recording): JAERO's P-channel recording is not tried"
    fi
fi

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

echo "== HFDL: dumphfdl, built as the APK's"
if command -v cmake > /dev/null 2>&1; then
    # shellcheck disable=SC2086
    cmake -S "$here/hfdl" -B "$OUT/hfdl" $gen -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5 > "$work/hfdl-cmake.log" 2>&1 &&
        cmake --build "$OUT/hfdl" --target dumphfdl --parallel "${JOBS:-2}" > "$work/hfdl-build.log" 2>&1 ||
        { tail -20 "$work/hfdl-build.log" "$work/hfdl-cmake.log" 2> /dev/null; fail "dumphfdl builds for the PC"; }
    hf=$OUT/hfdl/libdumphfdl.so
    if [ -x "$hf" ]; then
        # the versions sources.env pins (DUMPHFDL_REF, LIBACARS_REF), not a number written here
        hfv=$(sed -n 's/^DUMPHFDL_REF=v//p' "$here/sources.env"); lav=$(sed -n 's/^LIBACARS_REF=v//p' "$here/sources.env")
        if [ -n "$hfv" ] && [ -n "$lav" ] && "$hf" --version 2>&1 | grep -qF "dumphfdl $hfv (libacars $lav)"; then
            pass "dumphfdl names its version ($hfv, libacars $lav)"
        else
            fail "dumphfdl --version: $("$hf" --version 2>&1 | head -1), not dumphfdl $hfv (libacars $lav)"
        fi
        # the system table the APK carries, loaded; a window of the preset; no input: it ends
        if : | "$hf" --iq-file - --sample-format CU8 --sample-rate 250000 --centerfreq 8901 \
            --system-table "$tp/dumphfdl/etc/systable.conf" --output decoded:json:file:path=- 8885 8942 > "$work/hfdl-empty.jsonl" 2> "$work/hfdl-empty.log" &&
            grep -q "System table loaded" "$work/hfdl-empty.log" && [ ! -s "$work/hfdl-empty.jsonl" ]; then
            pass "dumphfdl takes the app's options and the system table"
        else
            fail "dumphfdl with the app's options"; tail -5 "$work/hfdl-empty.log"
        fi
        if [ -n "${HFDL_TEST_IQ:-}" ]; then
            cp "$HFDL_TEST_IQ" "$fx/hfdl.cu8"
            "$hf" --iq-file - --sample-format CU8 --sample-rate 250000 --centerfreq 8901.000 \
                --system-table "$tp/dumphfdl/etc/systable.conf" --output decoded:json:file:path=- \
                8825 8834 8843 8885 8886 8894 8912 8921 8927 8936 8939 8942 8948 8957 8977 < "$fx/hfdl.cu8" > "$work/hfdl.jsonl" 2> "$work/hfdl.log" || true
            n=$(grep -c '"hfdl"' "$work/hfdl.jsonl" || true)
            echo "HFDL: $n PDUs decoded from $HFDL_TEST_IQ"
            echo "$n" > "$fx/hfdl.expected"
            if [ -n "${HFDL_TEST_PDUS:-}" ]; then
                if [ "$n" = "$HFDL_TEST_PDUS" ]; then pass "HFDL: $n PDUs, as expected"; else fail "HFDL: $n PDUs, not $HFDL_TEST_PDUS"; fi
            elif [ "$n" -gt 0 ]; then pass "HFDL: $n PDUs"; else fail "HFDL: nothing decoded"; fi
        else
            rm -f "$fx/hfdl.cu8" "$fx/hfdl.expected"
            echo "HFDL: no HFDL_TEST_IQ, no recording decoded"
        fi
    fi
else
    echo "HFDL: no cmake, dumphfdl not built (skipped)"
fi
if command -v cmake > /dev/null 2>&1 && [ -d "$tp/iridium-sniffer" ] && [ -d "$tp/fftw" ]; then
    echo "== Iridium: iridium-sniffer --kr-json, with $(cmake --version | head -1)"
    ib=$OUT/iridium-build
    mkdir -p "$ib" "$OUT/iridium"
    # FFTW 3.3.10 asks for CMake 3.0, which CMake 4 refuses without a policy minimum
    if [ ! -f "$ib/fftw-install/lib/libfftw3f.a" ] && [ ! -f "$ib/fftw-install/lib64/libfftw3f.a" ]; then
        # shellcheck disable=SC2086
        { cmake -S "$tp/fftw" -B "$ib/fftw" $gen -DCMAKE_BUILD_TYPE=Release -DENABLE_FLOAT=ON -DBUILD_SHARED_LIBS=OFF \
            -DBUILD_TESTS=OFF -DDISABLE_FORTRAN=ON -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
            -DCMAKE_INSTALL_PREFIX="$ib/fftw-install" > "$ib/fftw.log" 2>&1 &&
            cmake --build "$ib/fftw" --parallel "${JOBS:-2}" >> "$ib/fftw.log" 2>&1 &&
            cmake --install "$ib/fftw" >> "$ib/fftw.log" 2>&1; } ||
            { tail -20 "$ib/fftw.log"; fail "FFTW builds for iridium-sniffer (see $ib/fftw.log)"; }
    fi
    # shellcheck disable=SC2086
    { cmake -S "$tp/iridium-sniffer" -B "$ib/sniffer" $gen -DCMAKE_BUILD_TYPE=Release -DFFTW_ROOT="$ib/fftw-install" \
        -DFFTW_USE_STATIC_LIBS=ON -DENABLE_VOICE=OFF -DUSE_OPENCL=OFF -DUSE_VULKAN=OFF \
        -DCMAKE_DISABLE_FIND_PACKAGE_HackRF=ON -DCMAKE_DISABLE_FIND_PACKAGE_BladeRF=ON -DCMAKE_DISABLE_FIND_PACKAGE_UHD=ON \
        -DCMAKE_DISABLE_FIND_PACKAGE_SoapySDR=ON -DCMAKE_DISABLE_FIND_PACKAGE_SDRplay=ON -DCMAKE_DISABLE_FIND_PACKAGE_Sidekiq=ON \
        -DCMAKE_DISABLE_FIND_PACKAGE_PkgConfig=ON \
        -DLIBACARS_LIB:STRING=OFF -DLIBACARS_INC:STRING=OFF -DLIBZMQ_LIB:STRING=OFF -DLIBZMQ_INC:STRING=OFF \
        > "$ib/sniffer.log" 2>&1 &&
        cmake --build "$ib/sniffer" --target iridium-sniffer --parallel "${JOBS:-2}" >> "$ib/sniffer.log" 2>&1; } ||
        { tail -20 "$ib/sniffer.log"; fail "iridium-sniffer builds (see $ib/*.log)"; }
    irs=$ib/sniffer/iridium-sniffer
fi
if [ -x "${irs:-}" ]; then
    ircmd="-f - --format=cu8 -r 2400000 -c 1625500000 --kr-json"
    # every output that carries content is refused, exit 2, before a sample is read
    ok=1
    for o in --voice --acars-json --parsed --position --web --gsmtap --save-bursts=/tmp/x --diagnostic \
        --station=X --basestation --feed=udp://127.0.0.1:1 --acars-udp=127.0.0.1:1; do
        st=0
        # shellcheck disable=SC2086
        "$irs" $ircmd "$o" < /dev/null > "$work/ir-refuse.out" 2> "$work/ir-refuse.err" || st=$?
        # --voice is refused by the build itself (no voice codec): exit 1
        if [ "$o" = --voice ]; then want=1; else want=2; fi
        if [ "$st" != "$want" ] || [ -s "$work/ir-refuse.out" ]; then
            echo "  $o: exit $st, $(tail -1 "$work/ir-refuse.err")"
            ok=0
        fi
    done
    if [ "$ok" = 1 ]; then pass "iridium-sniffer --kr-json refuses every output that carries content"; else fail "iridium-sniffer --kr-json's refusals"; fi
    # the app's samples on stdin: 2 s of an idle dongle (silence), its start line first, and no
    # line of a kind --kr-json does not make; on stderr, no waypoint database (--kr-json takes no
    # position out of ACARS text), whose lines would fill the tail the app reports an exit by
    # shellcheck disable=SC2086
    head -c 9600000 /dev/zero | tr '\000' '\177' | HOME=$OUT/iridium "$irs" $ircmd > "$work/ir-idle.out" 2> "$work/ir-idle.err" || true
    if head -1 "$work/ir-idle.out" | grep -q '^{"kr":"start","center_hz":1625500000,"rate":2400000,' &&
        ! grep -v '^{"kr":"\(start\|burst\|ira\|ibc\|acars\|stats\)"' "$work/ir-idle.out" | grep -q . &&
        ! grep -q waypoint "$work/ir-idle.err"; then
        pass "iridium-sniffer reads stdin and prints only its --kr-json kinds"
    else
        fail "iridium-sniffer on stdin: $(head -2 "$work/ir-idle.out") $(tail -2 "$work/ir-idle.err")"
    fi
    if [ -n "${IRIDIUM_SAMPLES:-}" ] && [ -f "$IRIDIUM_SAMPLES/prbs15-2M-20dB.sigmf-data" ]; then
        echo "== Iridium: gr-iridium's prbs15 recording (local only)"
        P="-f $IRIDIUM_SAMPLES/prbs15-2M-20dB.sigmf-data --format=cf32 -r 2000000 -c 1622000000"
        # shellcheck disable=SC2086
        HOME=$OUT/iridium "$irs" $P > "$work/ir-prbs15.raw" 2> /dev/null || true
        # shellcheck disable=SC2086
        HOME=$OUT/iridium "$irs" $P --kr-json > "$OUT/iridium/prbs15.kr.jsonl" 2> /dev/null || true
        raw=$(grep -c '^RAW: ' "$work/ir-prbs15.raw" || true)
        kr=$(grep -c '^{"kr":"burst"' "$OUT/iridium/prbs15.kr.jsonl" || true)
        if [ "$raw" -gt 0 ] && [ "$raw" = "$kr" ]; then pass "prbs15: $kr bursts, as many as its RAW output"; else fail "prbs15: $kr bursts, RAW $raw"; fi
    fi
else
    echo "no cmake, iridium-sniffer and FFTW not fetched, or no iridium-sniffer built: the Iridium checks are skipped"
fi

if [ -n "${AERO_SAMPLES:-}" ] && [ -x "$bin/libkraero.so" ]; then
    echo "== Inmarsat Aero: synthetic recordings (local only)"
    for f in "$AERO_SAMPLES"/*.cu8; do
        [ -f "$f" ] && [ -f "${f%.cu8}.json" ] || continue
        "$bin/libkraero.so" < "$f" > "$work/aero_local.kr"
        if $PY "$here/test/check.py" aero-manifest "${f%.cu8}.json" "$work/aero_local.kr"; then pass "kr-aero on $(basename "$f")"; else fail "kr-aero on $(basename "$f")"; fi
    done
fi

echo
if [ "$failed" -eq 0 ]; then
    echo "all native tests passed"
else
    echo "$failed native test(s) failed"
    exit 1
fi
