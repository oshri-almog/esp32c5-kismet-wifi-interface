#!/bin/sh
# start-capture.sh MODE FREQUENCY GAIN "EXTRA" [GPS]
#
# Conducted-test only: never transmit over the air.
#
# Sets the dongle with set-source.sh, taps "Start capture" in the app, waits for
# the source to come up, and prints the tail of the app's source log (so you can
# see the dongle start before you play the HackRF file). Start the dongle BEFORE
# the HackRF, and wait for the card to say it is running.
#
#   ADB=... DONGLE_SERIAL=... sh start-capture.sh "Inmarsat Aero" 1545600k 40 "--search 30000" false
#
# TAILN (default 8) is how many log lines to print.
set -u
export MSYS_NO_PATHCONV=1
: "${ADB:?set ADB to the phone's adb address, e.g. <phone-adb-address>}"
APP_PKG=${APP_PKG:-com.example.kismetremote}
A="adb -s $ADB"
DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)

sh "$DIR/set-source.sh" "$@" >/dev/null || exit 1
sleep 4
# Swipe the board/dongle list up so the Start button is on screen, then tap it.
$A shell input swipe 540 600 540 1900 200; sleep 1
sh "$DIR/tap.sh" "Start capture" >/dev/null || { echo "no Start button"; exit 1; }
sleep 12
P=$($A shell pidof "$APP_PKG" | tr -d '\r')
$A logcat -d --pid="$P" 2>/dev/null \
    | grep -E "KismetRemote|krnative" \
    | grep -vE "NEWSOURCE|OPENREQ|OPENREPORT|-> DATA|<- PING|-> PONG" \
    | tail -"${TAILN:-8}" | cut -c19-
