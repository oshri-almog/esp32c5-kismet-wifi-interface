#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""
SELF-CHECK 2, step 3 (host): compare what gr-ieee802-11 decoded (rx_<case>_<run>[_ph1].pcap: MPDUs
without FCS, each one through decode_mac's CRC-32 check) byte for byte with the MPDUs each generated
file carries (its .json), burst by burst in order; check that the wireshark_connector pcap of the same
run holds the same frames.  Every case is decoded in several runs (A, B, C) and, at 20 MS/s, at both
decimation phases; the receiver is not deterministic from run to run (GNU Radio's buffer boundaries
fall elsewhere each time), so per-run counts and their union are both given.

    python compare.py WORKDIR [--md OUT.md] [--cases a.json,b.json]
"""
import glob
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, ".."))
import its11p_iq as g  # noqa: E402


def frames_of(path, radiotap=False):
    out = []
    for _, lt, rec in g.read_capture(path):
        if lt == 127:
            frame, flags, _ = g.parse_radiotap(rec)
            if flags is not None and flags & 0x10:
                frame = frame[:-4]
            out.append(frame)
        else:
            out.append(rec)
    return out


def match(want, got):
    """In order: each decoded MPDU must be the next expected one or a later one (bursts missed)."""
    exact = wrong = 0
    i = 0
    hits = set()
    for d in got:
        j = i
        while j < len(want) and want[j] != d:
            j += 1
        if j < len(want):
            exact += 1
            hits.add(j)
            i = j + 1
        else:
            wrong += 1
    return exact, wrong, hits


def compare_case(c):
    gen = json.load(open(c["gen"]))
    psdus = [bytes.fromhex(h) for h in gen["psdus_hex"]]
    want = [psdus[b["psdu_id"]][:-4] for b in gen["bursts"]]           # MPDU without FCS, in burst order
    d = c.get("rxdir") or os.path.dirname(c["iq"])
    pat = re.compile(re.escape("rx_" + c["name"]) + r"_([A-Z])(_ph1)?\.pcap$")
    runs = []
    union = set()
    wrong_all = 0
    ws_all = True
    for f in sorted(glob.glob(os.path.join(d, "rx_" + c["name"] + "_*.pcap"))):
        m = pat.search(os.path.basename(f))
        if not m:
            continue
        got = frames_of(f)
        exact, wrong, hits = match(want, got)
        ws_path = f[:-5] + ".radiotap.pcap"
        ws_same = frames_of(ws_path) == got if os.path.exists(ws_path) else None
        if ws_same is False:
            ws_all = False
        runs.append({"run": m.group(1) + (m.group(2) or ""), "decoded": len(got), "exact": exact, "wrong": wrong})
        union |= hits
        wrong_all += wrong
    if not runs:
        return dict(c, status="not run")
    missed = ["#%d(%dB)" % (k, len(want[k]) + 4) for k in range(len(want)) if k not in union]
    return dict(c, expected=len(want), runs=runs, union=len(union), wrong=wrong_all, ws_same=ws_all,
                missed_list=missed)


def main():
    work = sys.argv[1]
    md = sys.argv[sys.argv.index("--md") + 1] if "--md" in sys.argv else None
    cases = []
    for cf in (sys.argv[sys.argv.index("--cases") + 1].split(",") if "--cases" in sys.argv else ["cases.json"]):
        cases += json.load(open(os.path.join(work, cf)))
    rows = [compare_case(c) for c in cases]
    lines = ["| case | fmt | MS/s | Mb/s | impairment | bursts | decodes (run/phase: byte-exact) | union byte-exact | wrong | wireshark pcap = sink |",
             "|" + "---|" * 10]
    for r in rows:
        if r.get("status") == "not run":
            lines.append("| %s | %s | | | | | not run | | | |" % (r["name"], r["fmt"]))
            continue
        per = " ".join("%s:%d" % (x["run"], x["exact"]) for x in r["runs"])
        lines.append("| %s | %s | %g | %g | %s | %d | %s | %d | %d | %s |" % (
            r["name"], r["fmt"], r["fs"] / 1e6, r["rate"], r["impairment"], r["expected"], per,
            r["union"], r["wrong"], "yes" if r["ws_same"] else "NO"))
    text = "\n".join(lines)
    print(text)
    print()
    for r in rows:
        if r.get("missed_list"):
            print("  never decoded in %-26s %s" % (r["name"], " ".join(r["missed_list"])))
    # summary
    summ = {}
    for r in rows:
        if r.get("status") == "not run":
            continue
        k = (r["impairment"], r["fmt"], r["fs"])
        s = summ.setdefault(k, {"bursts": 0, "decodes": 0, "decodes_exact": 0, "attempts": 0, "union": 0, "wrong": 0})
        s["bursts"] += r["expected"]
        s["union"] += r["union"]
        s["wrong"] += r["wrong"]
        for x in r["runs"]:
            s["attempts"] += r["expected"]
            s["decodes"] += x["decoded"]
            s["decodes_exact"] += x["exact"]
    print()
    summary = ["| impairment | fmt | MS/s | bursts | burst decodes over all runs/phases | of them byte-exact | per-decode success | bursts decoded in >= 1 run (union) | wrong MPDUs |",
               "|" + "---|" * 9]
    tot = {"bursts": 0, "decodes": 0, "decodes_exact": 0, "attempts": 0, "union": 0, "wrong": 0}
    for k, s in sorted(summ.items(), key=lambda kv: (kv[0][2], kv[0][0], kv[0][1])):
        summary.append("| %s | %s | %g | %d | %d / %d | %d | %.1f %% | %d / %d (%.1f %%) | %d |" % (
            k[0], k[1], k[2] / 1e6, s["bursts"], s["decodes"], s["attempts"], s["decodes_exact"],
            100.0 * s["decodes_exact"] / s["attempts"], s["union"], s["bursts"], 100.0 * s["union"] / s["bursts"],
            s["wrong"]))
        for kk in tot:
            tot[kk] += s[kk]
    summary.append("| **all** | | | %d | %d / %d | %d | %.1f %% | %d / %d | %d |" % (
        tot["bursts"], tot["decodes"], tot["attempts"], tot["decodes_exact"],
        100.0 * tot["decodes_exact"] / tot["attempts"], tot["union"], tot["bursts"], tot["wrong"]))
    print("\n".join(summary))
    if md:
        with open(md, "w") as f:
            f.write("\n".join(summary) + "\n\n" + text + "\n")
    json.dump(rows, open(os.path.join(work, "results.json"), "w"), indent=1)


if __name__ == "__main__":
    main()
