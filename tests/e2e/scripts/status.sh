#!/bin/sh
# status.sh
#
# Conducted-test only: never transmit over the air.
#
# Prints the non-zero counters of the ADS-B extension (phy/ADSB/ext) and the
# IRIDIUM phy from a running Kismet, so you can note them before and after each
# file (rejected_json, records_*, reg_map_size, ira/ibc/acars, and so on). Reads
# $KISMET_HOST with $KISMET_USER / $KISMET_PASSWORD (see env.example).
set -u
: "${KISMET_HOST:?set KISMET_HOST to the Kismet host:port, e.g. <kismet-host>:2501}"
KISMET_USER=${KISMET_USER:-kismet}
KISMET_PASSWORD=${KISMET_PASSWORD:-kismet}
PY=${PYTHON:-python}

echo "ADSB/ext:"
curl -s -u "$KISMET_USER:$KISMET_PASSWORD" "http://$KISMET_HOST/phy/ADSB/ext/status.json" \
    | "$PY" -c "import json,sys; d=json.load(sys.stdin); print({k.split('.')[-1]:v for k,v in d.items() if v and 'max' not in k and 'expiry' not in k and 'reg_index' not in k})"

echo "IRIDIUM:"
curl -s -u "$KISMET_USER:$KISMET_PASSWORD" "http://$KISMET_HOST/phy/IRIDIUM/status.json" \
    | "$PY" -c "import json,sys; d=json.load(sys.stdin); print({k.split('.')[-1]:v for k,v in d.items() if v and 'max' not in k})"
