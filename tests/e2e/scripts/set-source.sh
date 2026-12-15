#!/bin/sh
# set-source.sh MODE FREQUENCY GAIN "EXTRA" [GPS]
#
# Conducted-test only: never transmit over the air.
#
# Stops the Kismet Remote app, sets the RTL-SDR dongle ($DONGLE_SERIAL) to the
# given mode/frequency/gain/extra (and useGps, default false), turns the ESP32-C5
# boards off, and relaunches the app. Values come from the environment; see
# env.example (ADB, APP_PKG, DONGLE_SERIAL).
#
#   ADB=<phone-adb-address> DONGLE_SERIAL=00000001 \
#       sh set-source.sh Iridium 1625500k 40 "" false
set -u
export MSYS_NO_PATHCONV=1
: "${ADB:?set ADB to the phone's adb address, e.g. <phone-adb-address>}"
: "${DONGLE_SERIAL:?set DONGLE_SERIAL to the RTL-SDR serial, e.g. 00000001}"
APP_PKG=${APP_PKG:-com.example.kismetremote}
GPS=${5:-false}
A="adb -s $ADB"
DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)

$A shell am force-stop "$APP_PKG"
$A shell run-as "$APP_PKG" cat shared_prefs/settings.xml > "$DIR/cur.xml"
python "$DIR/set-source.py" "$DIR/cur.xml" "$DIR/new.xml" "$DONGLE_SERIAL" "$1" "$2" "$3" "$4" "$GPS" || exit 1
$A push "$DIR/new.xml" /data/local/tmp/kr-settings.xml >/dev/null
$A shell "run-as $APP_PKG cp /data/local/tmp/kr-settings.xml shared_prefs/settings.xml && rm /data/local/tmp/kr-settings.xml"
$A shell monkey -p "$APP_PKG" -c android.intent.category.LAUNCHER 1 >/dev/null 2>&1
echo set
