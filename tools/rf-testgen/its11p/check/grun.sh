#!/bin/sh
# SPDX-License-Identifier: MIT
# Runs a command in the GNU Radio conda env (volume hwtest-conda, read-only) in a capped, throw-away
# container. The work folder $RFTEST_WORK (outside the repository) is mounted at /w, this check/ folder
# at /w/check (read-only) and, when RFTEST_OUT is set, the folder the test files were generated into at
# /w/out (read-only).  Usage: RFTEST_WORK=/path/to/work check/grun.sh python /w/check/gr_rx.py ...
: "${RFTEST_WORK:?set RFTEST_WORK to a work folder outside the repository, for example C:/hwtest/work}"
CHECK=$(cd "$(dirname "$0")" && { pwd -W 2>/dev/null || pwd; })
WORK=$(cd "$RFTEST_WORK" && { pwd -W 2>/dev/null || pwd; })
if [ -n "${RFTEST_OUT:-}" ]; then
    OUT=$(cd "$RFTEST_OUT" && { pwd -W 2>/dev/null || pwd; })
    MSYS_NO_PATHCONV=1 exec docker run --rm --cpus=2 --memory=4g --name "${RFTEST_NAME:-hwtest-gr}-$$" \
        -v hwtest-conda:/opt/conda:ro -v "$WORK:/w" -v "$CHECK:/w/check:ro" -v "$OUT:/w/out:ro" -w /w -e HOME=/tmp -e PYTHONDONTWRITEBYTECODE=1 -e GRDBG -e RATES -e PHASES -e SUBPROC -e CASES -e GR_FILE_SOURCE \
        python:3.12-slim /opt/conda/micromamba run -r /opt/conda -n gr "$@"
fi
MSYS_NO_PATHCONV=1 exec docker run --rm --cpus=2 --memory=4g --name "${RFTEST_NAME:-hwtest-gr}-$$" \
    -v hwtest-conda:/opt/conda:ro -v "$WORK:/w" -v "$CHECK:/w/check:ro" -w /w -e HOME=/tmp -e PYTHONDONTWRITEBYTECODE=1 -e GRDBG -e RATES -e PHASES -e SUBPROC -e CASES -e GR_FILE_SOURCE \
    python:3.12-slim /opt/conda/micromamba run -r /opt/conda -n gr "$@"
