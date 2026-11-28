#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""
SELF-CHECK 2, step 2 (GNU Radio container): decode every case of cases.json with gr_rx.py's WifiRx
(gr-ieee802-11 wifi_rx / wifi_phy_hier) in one process, one flowgraph per case.

    python gr_batch.py /w/HOSTWORK_AS_W/cases.json HOST_PREFIX CONTAINER_PREFIX
"""
import json
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gr_rx  # noqa: E402


def main():
    cases_path, host_prefix, cont_prefix = sys.argv[1], sys.argv[2], sys.argv[3]
    tag = sys.argv[4] if len(sys.argv) > 4 else "A"
    only = sys.argv[5] if len(sys.argv) > 5 and sys.argv[5] else None
    names = set(os.environ["CASES"].split(",")) if os.environ.get("CASES") else None
    cases = json.load(open(cases_path))
    tmap = lambda p: p.replace("\\", "/").replace(host_prefix.replace("\\", "/"), cont_prefix)  # noqa: E731
    for c in cases:
        if only and only not in c["name"]:
            continue
        if names is not None and c["name"] not in names:
            continue
        iq = tmap(c["iq"])
        phases = [int(p) for p in os.environ.get("PHASES", "0,1").split(",")]
        for phase in (phases if c["fs"] == 20e6 else (0,)):
            out = os.path.join(c.get("rxdir") or os.path.dirname(iq), "rx_%s_%s%s" % (c["name"], tag, "_ph1" if phase else ""))
            args = [iq, c["fmt"], str(c["fs"]), out, "--timeout", str(c.get("timeout", 300)), "--phase", str(phase)]
            if c.get("rx_snr") is not None:
                args += ["--rx-snr", str(c["rx_snr"])]
            t0 = time.time()
            if os.environ.get("SUBPROC"):
                # one process per decode: many flowgraphs with Python blocks in one process can crash
                import subprocess
                subprocess.run([sys.executable, os.path.join(os.path.dirname(os.path.abspath(__file__)), "gr_rx.py")] + args)
            else:
                sys.argv = ["gr_rx.py"] + args
                gr_rx.main()
            sys.stdout.flush()
            print("  case %s run %s phase %d done in %.1f s" % (c["name"], tag, phase, time.time() - t0), flush=True)


if __name__ == "__main__":
    main()
