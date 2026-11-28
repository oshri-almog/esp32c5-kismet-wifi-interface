# SPDX-License-Identifier: MIT
"""
The generated files in NGV_OUT, the folder make_outputs.py --out wrote (skipped when it is not set or not built):
  - reproducibility: the per-file RNG of the scrambler seeds is the same in every Python process
    (PYTHONHASHSEED-independent), and the seeds recorded in the JSON sidecars come from it;
  - station identity: in every frame of ngv_capable_flag.pcap and every MPDU in ngv_as_11p.json the
    GeoNetworking source address (GN_ADDR MID of the source position vector) equals the 802.11 TA;
  - the ngv20 file asks hackrf_transfer for a 20 MHz baseband filter (its signal spans +-9.06 MHz);
  - every playback command follows the Guide-Cabled-RF-Test wiki page (-x 0 -a 0 -p 0, -n, bias-T reset, 30 dB);
  - every NGV PPDU carries the EN 303 797 Profile 2 flag (Table 6), and the IQ files are all Profile 2;
  - NGV_OUT/manifest.json and the README's file table agree with the files (small files re-hashed); the
    table was made on Windows with numpy 2.5.4 (REFERENCE), and off that platform only the rows that do
    not depend on its floating point or line ends are held to their md5 (readme_row_problem).
The README-row rule itself is tested on made-up files, and on ../vectors/ngv, without NGV_OUT.
"""
import hashlib
import json
import os
import re
import subprocess
import sys
import tempfile
import unittest

import numpy as np

import helpers
from ngv import iqio, ngv_mac

OUT = os.environ.get("NGV_OUT") or os.path.join(helpers.ROOT, "out")
TOOLS = os.path.join(helpers.ROOT, "tools")
NAMES = ["ngv10_mcs0", "ngv10_mcs3", "ngv10_dcm", "mixed", "ngv20"]
VECTORS = os.path.join(os.path.dirname(helpers.ROOT), "vectors", "ngv")
# where the README's file table (section 6) was made: there every row must hold byte for byte
REFERENCE = {"platform": "win32", "numpy": "2.5.4"}


def on_reference():
    return sys.platform == REFERENCE["platform"] and np.__version__ == REFERENCE["numpy"]


def readme_rows():
    readme = open(os.path.join(helpers.ROOT, "README.md"), encoding="utf-8").read()
    return dict((m.group(1), (int(m.group(2)), m.group(3)))
                for m in re.finditer(r"^\| (\S+) \| (\d+) \| `([0-9a-f]{32})` \|", readme, re.M))


def readme_row_problem(fn, n, md5, path, file_md5, exact):
    """None if the README row (n bytes, md5) holds for the file at path, else why not.  file_md5 is the
    file's md5 (from manifest.json for the IQ files, which are not re-hashed).  exact (on REFERENCE):
    size and md5 as they are.  Elsewhere:
      - ngv_as_11p.json, ngv_capable_flag.json: size and md5 of the file with CRLF line ends (json.dump
        writes the platform's line end; on Linux their content is otherwise the same, checked 2026-11-24);
      - ngv_as_11p.pcap, NAME.expected_11p.pcap: size only (past each frame's first 7 octets they hold
        the model 802.11p receiver's reading of NGV symbols, which depends on the floating point);
      - NAME.cs8, NAME.c16: size only (rounded from floating-point samples; never compared off Windows);
      - NAME.json: not compared (it records those files' md5s and floating-point levels);
      - the rest (NAME.txt, ngv_capable_flag.pcap): size and md5 as they are."""
    size = os.path.getsize(path)
    if exact:
        got = (size, file_md5)
    elif fn in ("ngv_as_11p.json", "ngv_capable_flag.json"):
        with open(path, "rb") as f:
            d = f.read()
        if b"\r\n" not in d:
            d = d.replace(b"\n", b"\r\n")
        got = (len(d), hashlib.md5(d).hexdigest())
    elif fn.endswith(".json"):
        return None
    elif fn == "ngv_as_11p.pcap" or fn.endswith((".expected_11p.pcap", ".cs8", ".c16")):
        return None if size == n else "%d bytes, the README says %d" % (size, n)
    else:
        got = (size, file_md5)
    return None if got == (n, md5) else "%d bytes md5 %s, the README says %d bytes md5 %s" % (got + (n, md5))


def gn_source_mid(frame):
    """MID of the GN source position vector of an 802.11 data frame (LLC/SNAP or EPD), or None."""
    h = ngv_mac.header_length(frame)
    if frame[h:h + 8] == ngv_mac.LLC_SNAP + b"\x89\x47":
        g = h + 8
    elif frame[h:h + 2] == b"\x89\x47":
        g = h + 2
    else:
        return None
    nh = frame[g] & 0x0F
    if nh == 2:                                  # secured: only the captured signed CAM is used
        i = frame.find(ngv_mac.ITS_CAM_SIGNED[55:61], g)
        return bytes(frame[i:i + 6]) if i >= 0 else None
    ht = frame[g + 5] >> 4                       # Common Header byte 1: HT
    ext = g + 4 + 8
    if ht == 5:                                  # TSB (SHB): SO PV first
        return bytes(frame[ext + 2:ext + 8])
    if ht == 4:                                  # GBC: SN, reserved, then SO PV
        return bytes(frame[ext + 6:ext + 12])
    return None


@unittest.skipUnless(os.path.exists(os.path.join(OUT, "manifest.json")), "NGV_OUT not set or not generated")
class TestOutputs(unittest.TestCase):

    def test_seed_rng_is_process_independent(self):
        code = ("import sys; sys.path.insert(0, %r); sys.path.insert(0, %r); import make_outputs as m; "
                "print([[int(v) for v in m.plan_rng(n).integers(1, 128, 5)] for n in %r])"
                % (TOOLS, helpers.ROOT, NAMES))
        outs = []
        for hs in ("0", "1", "12345"):
            env = dict(os.environ, PYTHONHASHSEED=hs)
            outs.append(subprocess.run([sys.executable, "-c", code], env=env, capture_output=True, text=True,
                                       check=True).stdout)
        self.assertEqual(outs[0], outs[1])
        self.assertEqual(outs[0], outs[2])

    def test_recorded_seeds(self):
        sys.path.insert(0, TOOLS)
        import make_outputs as m
        for name in ("ngv10_mcs0", "ngv10_mcs3", "ngv10_dcm", "ngv20"):
            with self.subTest(file=name):
                info = json.load(open(os.path.join(OUT, name + ".json")))
                seeds = [b["seed"] for b in info["burst_list"]]
                want = [int(v) for v in m.plan_rng(name).integers(1, 128, len(seeds))]
                self.assertEqual(seeds, want)

    def test_gn_source_is_ta(self):
        _lt, recs = iqio.read_pcap(os.path.join(OUT, "ngv_capable_flag.pcap"))
        for i, (_t, pkt) in enumerate(recs):
            rt_len = pkt[2] | (pkt[3] << 8)
            f = pkt[rt_len:]
            with self.subTest(record=i):
                self.assertEqual(gn_source_mid(f), f[10:16])
        for rec in json.load(open(os.path.join(OUT, "ngv_as_11p.json")))["records"]:
            for j, h in enumerate(rec["mpdus_in_ngv_ppdu"]):
                f = bytes.fromhex(h)
                with self.subTest(record=rec["record"], mpdu=j):
                    self.assertEqual(gn_source_mid(f), f[10:16])
        for name in NAMES:
            info = json.load(open(os.path.join(OUT, name + ".json")))
            with self.subTest(file=name):
                self.assertTrue(all(b["station"] for b in info["burst_list"]))

    def test_ngv20_baseband_filter(self):
        for name in NAMES:
            info = json.load(open(os.path.join(OUT, name + ".json")))
            with self.subTest(file=name):
                has_b = "-b 20000000" in info["hackrf_transfer"]
                self.assertEqual(has_b, name == "ngv20")

    def test_playback_commands_follow_procedure(self):
        """Every IQ file's hackrf_transfer line follows Guide-Cabled-RF-Test (S4-S6, 6.6): -p 0 and -a 0
        always (hackrf_transfer sets port power / amp only when given), -x 0 to start, the frequency
        written out in Hz, -s 20000000, -n for 90 s (a run that ends by itself), -R -B; the bias-T reset
        once per session; 30 dB, never below 30 dB, not 50 or 60 dB (the first cabled bench, 2026-11-24);
        the USB rate to watch.  The README says the same and never the old '50-60 dB' or 'never below
        40 dB'."""
        centre = {"ngv10_mcs0": 5900000000, "ngv10_mcs3": 5900000000, "ngv10_dcm": 5900000000,
                  "mixed": 5900000000, "ngv20": 5905000000}
        for name in NAMES:
            info = json.load(open(os.path.join(OUT, name + ".json")))
            with self.subTest(file=name):
                b = " -b 20000000" if name == "ngv20" else ""
                self.assertEqual(info["hackrf_transfer"], "hackrf_transfer -t %s.cs8 -f %d -s 20000000%s "
                                 "-x 0 -a 0 -p 0 -n 1800000000 -R -B" % (name, centre[name], b))
                pb = info["playback"]
                self.assertTrue(pb["once_per_session"].startswith("hackrf_biast -R -t off -o off -b 0"))
                self.assertIn("Guide-Cabled-RF-Test", pb["procedure"])
                self.assertIn("never below 30 dB", pb["attenuation"])
                self.assertIn("50 or 60 dB is too much", pb["attenuation"])
                self.assertIn("40.0 at 20 MS/s", pb["usb_rate"])
        readme = open(os.path.join(helpers.ROOT, "README.md"), encoding="utf-8").read()
        sec6 = readme[readme.index("## 6. Output files"):readme.index("## 7. ")]
        self.assertNotIn("50-60 dB", readme)
        self.assertNotIn("never below 40 dB", readme)
        for s in ("Guide-Cabled-RF-Test", "hackrf_biast -R -t off -o off -b 0", "-x 0 -a 0 -p 0 -n 1800000000 -R -B",
                  "never below 30 dB", "-f 5905000000 -s 20000000 -b 20000000"):
            with self.subTest(readme=s):
                self.assertIn(s, sec6)
        for m in re.finditer(r"hackrf_transfer -t \S+", sec6):         # every command in the section
            line = sec6[m.start():sec6.index("\n", m.start())]
            with self.subTest(command=line):
                self.assertIn("-p 0", line)
                self.assertIn("-a 0", line)
                self.assertIn(" -n ", line)

    def test_etsi_profile2_flags(self):
        """Every NGV PPDU in the outputs carries etsi_profile2 = EN 303 797 V2.1.1 Table 6 (rule typed here:
        1 SS, LTF_REP 0, BPSK-DCM -> 2x-Repeat (10 MHz only), BPSK/QPSK/16-QAM (NGV-MCS 0-4) -> 2x,
        64-QAM/256-QAM (5-9) -> 1x).  ngv20 is Profile 2; in ngv_as_11p.json exactly records 1, 4, 12, 15
        are outside it; NON_NGV_10 frames are Profile 2 (FORMAT NON_NGV_10), plain 802.11p frames not."""
        def table6(d):
            want = "2x-rep" if d["mcs"] == 15 else ("2x" if d["mcs"] <= 4 else "1x")
            return d["ltf"] == want and not (d["bw"] == 20 and d["mcs"] == 15)
        recs = json.load(open(os.path.join(OUT, "ngv_as_11p.json")))["records"]
        for r in recs:
            with self.subTest(record=r["record"]):
                self.assertEqual(r["etsi_profile2"], table6(r["ppdu"]))
                self.assertEqual(r["ppdu"]["etsi_profile2"], r["etsi_profile2"])
                self.assertTrue(r["signature"]["conformant"])
        self.assertEqual([r["record"] for r in recs if not r["etsi_profile2"]], [1, 4, 12, 15])
        for name in NAMES:
            info = json.load(open(os.path.join(OUT, name + ".json")))
            with self.subTest(file=name):
                for b in info["burst_list"]:
                    if b["format"] == "NGV":
                        self.assertEqual(b["etsi_profile2"], table6(b))
                        self.assertTrue(b["etsi_profile2"])          # every IQ file is Profile 2
                    else:
                        self.assertEqual(b["etsi_profile2"], b["format"] == "NON_NGV_10")
        b = json.load(open(os.path.join(OUT, "ngv20.json")))["burst_list"][0]
        self.assertEqual((b["bw"], b["mcs"], b["ltf"], b["midamble"], b["n_ma"]), (20, 5, "1x", 4, 1))
        for r in json.load(open(os.path.join(OUT, "ngv_capable_flag.json")))["records"]:
            with self.subTest(flag_record=r["record"]):
                self.assertEqual(r["etsi_profile2"], r["format"] == "NON_NGV_10")

    def test_manifest_and_readme(self):
        man = json.load(open(os.path.join(OUT, "manifest.json")))
        self.assertEqual(sorted(man), sorted(f for f in os.listdir(OUT) if f != "manifest.json"))
        for fn, v in man.items():
            p = os.path.join(OUT, fn)
            with self.subTest(file=fn):
                self.assertEqual(os.path.getsize(p), v["bytes"])
                if v["bytes"] < 50_000_000:
                    self.assertEqual(hashlib.md5(open(p, "rb").read()).hexdigest(), v["md5"])
        rows = readme_rows()
        self.assertEqual(sorted(rows), sorted(man))
        exact = on_reference()
        for fn, (n, md5) in rows.items():
            with self.subTest(readme=fn):
                self.assertIsNone(readme_row_problem(fn, n, md5, os.path.join(OUT, fn), man[fn]["md5"], exact))


class TestReadmeRowRule(unittest.TestCase):
    """readme_row_problem on files made here and on ../vectors/ngv (no NGV_OUT needed)."""

    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="ngv-readme-rule-")

    def tearDown(self):
        for fn in os.listdir(self.tmp):
            os.remove(os.path.join(self.tmp, fn))
        os.rmdir(self.tmp)

    def put(self, fn, data):
        p = os.path.join(self.tmp, fn)
        with open(p, "wb") as f:
            f.write(data)
        return p, hashlib.md5(data).hexdigest()

    def test_rule(self):
        crlf = b'{\r\n "a": 1\r\n}'
        lf = crlf.replace(b"\r\n", b"\n")
        win = (len(crlf), hashlib.md5(crlf).hexdigest())                # the row as Windows wrote it
        z = "0" * 32
        cases = [   # (file name, content, README row, exact, holds)
            ("ngv_as_11p.json", lf, win, False, True),                  # LF (Linux) file, Windows row
            ("ngv_as_11p.json", lf, win, True, False),                  # ... not on the reference
            ("ngv_capable_flag.json", crlf, win, False, True),
            ("ngv_capable_flag.json", lf + b" ", win, False, False),    # other content
            ("ngv_as_11p.pcap", b"x" * 40, (40, z), False, True),       # float-dependent: size only
            ("ngv_as_11p.pcap", b"x" * 40, (40, z), True, False),
            ("ngv_as_11p.pcap", b"x" * 41, (40, z), False, False),
            ("mixed.expected_11p.pcap", b"y" * 9, (9, z), False, True),
            ("mixed.expected_11p.pcap", b"y" * 8, (9, z), False, False),
            ("ngv20.cs8", b"w" * 6, (6, z), False, True),
            ("ngv20.cs8", b"w" * 5, (6, z), False, False),
            ("ngv20.json", b"{}", (99, z), False, True),                # not compared off the reference
            ("ngv20.json", b"{}", (99, z), True, False),
            ("ngv20.txt", b"t", (1, z), False, False),                  # held to its md5 everywhere
            ("ngv_capable_flag.pcap", b"p", (1, z), False, False),
        ]
        for fn, data, (n, md5), exact, holds in cases:
            p, m = self.put(fn, data)
            with self.subTest(file=fn, exact=exact, holds=holds):
                self.assertEqual(readme_row_problem(fn, n, md5, p, m, exact) is None, holds)
        p, m = self.put("ngv20.txt", b"t")
        with self.subTest(file="ngv20.txt", right_md5=True):
            self.assertIsNone(readme_row_problem("ngv20.txt", 1, m, p, m, False))

    def test_vectors_match_readme(self):
        """../vectors/ngv keeps ngv_as_11p and ngv_capable_flag (made on the reference, the JSON with LF line
        ends): the README's rows hold for them byte for byte, the JSON once its line ends are CRLF again."""
        rows = readme_rows()
        for fn in ("ngv_as_11p.json", "ngv_as_11p.pcap", "ngv_capable_flag.json", "ngv_capable_flag.pcap"):
            p = os.path.join(VECTORS, fn)
            with open(p, "rb") as f:
                d = f.read()
            n, md5 = rows[fn]
            with self.subTest(file=fn):
                if fn.endswith(".json"):
                    self.assertNotIn(b"\r\n", d)
                    self.assertIsNone(readme_row_problem(fn, n, md5, p, hashlib.md5(d).hexdigest(), False))
                else:
                    self.assertEqual((len(d), hashlib.md5(d).hexdigest()), (n, md5))


if __name__ == "__main__":
    unittest.main()
