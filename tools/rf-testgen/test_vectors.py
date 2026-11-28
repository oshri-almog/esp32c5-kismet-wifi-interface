#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""The fixtures in vectors/ must be exactly what the generators make today.

    python tools/rf-testgen/test_vectors.py

Regenerates, into a temporary folder outside the repository (deleted afterwards):
  vectors/its11p/its_ch180_scenario_30s.pcap, its_ch180_single_cam.pcap   (its11p/make_its_pcap.py)
  vectors/ngv/ngv_as_11p.pcap/.json, ngv_capable_flag.pcap/.json           (ngv/tools/make_outputs.py
                                                                           --skip-iq: no IQ files)
and compares them byte for byte (the JSON with LF line ends, as git keeps them).  Only off the platform
the vectors were made on (Windows, numpy 2.5.4: REFERENCE) may the octets after each frame's first 7 in
ngv_as_11p.pcap differ, see same_prefixes(); such a file gets a WARN line, not PASS.  Python 3 + numpy,
a few seconds; nothing transmits.  Prints a PASS, WARN or FAIL line per file and ALL OK at the end (with
WARN lines only: ALL OK, n WARN), like the repository's other tests.
"""
import os
import shutil
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
VEC = os.path.join(HERE, "vectors")
FAILS = []
WARNS = []
# where vectors/ was made: there every file must regenerate byte for byte (the JSON's line ends aside)
REFERENCE = {"platform": "win32", "numpy": "2.5.4"}


def on_reference():
    try:
        import numpy
    except ImportError:
        return False
    return sys.platform == REFERENCE["platform"] and numpy.__version__ == REFERENCE["numpy"]


def check(name, ok, detail=""):
    """ok: True (PASS), False (FAIL) or "warn" (WARN: the same within the platform tolerance)."""
    word = "WARN" if ok == "warn" else ("PASS" if ok else "FAIL")
    print("%s %s%s" % (word, name, (": " + detail) if detail else ""), flush=True)
    if not ok:
        FAILS.append(name)
    elif ok == "warn":
        WARNS.append(name)


def run(args):
    p = subprocess.run([sys.executable, "-I", "-B"] + args, capture_output=True, text=True)
    if p.returncode:
        sys.stdout.write(p.stdout + p.stderr)
    return p.returncode == 0


def same(made, ref, tolerant):
    """-> (True | "warn" | False, detail).  tolerant: off the reference platform, where ngv_as_11p.pcap
    may differ after its frames' first 7 octets ("warn")."""
    if not os.path.exists(made):
        return False, "not made"
    a, b = open(made, "rb").read(), open(ref, "rb").read()
    if ref.endswith(".json"):
        # json.dump writes the platform's line end (CRLF on Windows), and git keeps LF (.gitattributes)
        a, b = a.replace(b"\r\n", b"\n"), b.replace(b"\r\n", b"\n")
    if a == b:
        return True, "byte for byte, %d bytes%s" % (len(a), ", LF line ends" if ref.endswith(".json") else "")
    if ref.endswith("ngv_as_11p.pcap"):
        r = same_prefixes(a, b)
        if r and tolerant:
            return "warn", r + "; accepted off the reference platform %(platform)s, numpy %(numpy)s" % REFERENCE
        if r:
            return False, r + "; on the reference platform the whole file must be the same"
    n = next((i for i, (x, y) in enumerate(zip(a, b)) if x != y), min(len(a), len(b)))
    return False, "%d bytes made, %d in vectors/, first difference at offset %d" % (len(a), len(b), n)


def records(d):
    off, out = 24, []
    while off + 16 <= len(d):
        n = struct.unpack_from("<I", d, off + 8)[0]
        out.append((d[off:off + 16], d[off + 16:off + 16 + n]))
        off += 16 + n
    return out if off == len(d) else None


def same_prefixes(a, b):
    """ngv_as_11p.pcap holds what a model 802.11p receiver decodes of NGV PPDUs: the first 7 octets of each
    frame are fixed by the NGV preamble, the rest is the model's reading of NGV symbols as 3 Mb/s BPSK,
    which can come out otherwise with another platform's floating point (it did on Linux with numpy
    2.5.5).  The repository's tests use only the frames' lengths and first 7 octets.  So: the same file
    header, record headers, radiotap headers, lengths and first 7 octets; None if anything else differs."""
    ra, rb = records(a), records(b)
    if a[:24] != b[:24] or ra is None or rb is None or len(ra) != len(rb):
        return None
    tails = 0
    for (ha, pa), (hb, pb) in zip(ra, rb):
        rt = pa[2] | (pa[3] << 8)
        if ha != hb or len(pa) != len(pb) or pa[:rt + 7] != pb[:rt + 7]:
            return None
        tails += pa[rt + 7:] != pb[rt + 7:]
    return ("%d bytes, the same but for %d of %d frames after their first 7 octets (the receiver model's reading of "
            "NGV symbols, platform-dependent)" % (len(a), tails, len(ra)))


def main():
    tolerant = not on_reference()
    if tolerant:
        print("INFO not the reference platform (%(platform)s, numpy %(numpy)s): ngv_as_11p.pcap may differ after "
              "its frames' first 7 octets (WARN)" % REFERENCE, flush=True)
    tmp = tempfile.mkdtemp(prefix="rf-testgen-vectors-")
    try:
        gen = os.path.join(HERE, "its11p", "make_its_pcap.py")
        ok = run([gen, "scenario", os.path.join(tmp, "its_ch180_scenario_30s.pcap"), "--seconds", "30"])
        ok = run([gen, "single", os.path.join(tmp, "its_ch180_single_cam.pcap")]) and ok
        check("make_its_pcap.py ran", ok)
        for fn in ("its_ch180_scenario_30s.pcap", "its_ch180_single_cam.pcap"):
            r, d = same(os.path.join(tmp, fn), os.path.join(VEC, "its11p", fn), tolerant)
            check("vectors/its11p/%s regenerates" % fn, r, d)
        out = os.path.join(tmp, "ngv")
        ok = run([os.path.join(HERE, "ngv", "tools", "make_outputs.py"), "--skip-iq", "--out", out])
        check("make_outputs.py --skip-iq ran", ok)
        for fn in ("ngv_as_11p.pcap", "ngv_as_11p.json", "ngv_capable_flag.pcap", "ngv_capable_flag.json"):
            r, d = same(os.path.join(out, fn), os.path.join(VEC, "ngv", fn), tolerant)
            check("vectors/ngv/%s regenerates" % fn, r, d)
        extra = sorted(set(os.listdir(os.path.join(VEC, "ngv"))) - {"ngv_as_11p.pcap", "ngv_as_11p.json",
                                                                    "ngv_capable_flag.pcap", "ngv_capable_flag.json"})
        check("vectors/ngv holds only those four files", not extra, ", ".join(extra))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    if FAILS:
        print("%d FAILED" % len(FAILS))
    else:
        print("ALL OK" + (", %d WARN" % len(WARNS) if WARNS else ""))
    sys.exit(1 if FAILS else 0)


if __name__ == "__main__":
    main()
