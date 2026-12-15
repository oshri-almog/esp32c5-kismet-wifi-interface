#!/bin/sh
# tap.sh "exact text" [nth]
#
# Conducted-test only: never transmit over the air.
#
# Taps the centre of the nth (default 1) on-screen node whose text is exactly the
# first argument, by dumping the UI hierarchy with uiautomator. Used to press
# "Start capture" in the app. $ADB is the phone's adb address (see env.example).
set -u
export MSYS_NO_PATHCONV=1
: "${ADB:?set ADB to the phone's adb address, e.g. <phone-adb-address>}"
A="adb -s $ADB"

$A shell uiautomator dump /sdcard/ui.xml >/dev/null
B=$($A shell cat /sdcard/ui.xml | tr '>' '\n' | grep -F "text=\"$1\"" | grep -o 'bounds="[^"]*"' | sed -n "${2:-1}p")
[ -z "$B" ] && { echo "not on screen: $1"; exit 1; }
set -- $(echo "$B" | tr -c '0-9' ' ')
X=$(( ($1 + $3) / 2 )); Y=$(( ($2 + $4) / 2 ))
[ "$Y" -le 0 ] && { echo "zero bounds"; exit 1; }
$A shell input tap "$X" "$Y" && echo "tapped at $X,$Y"
