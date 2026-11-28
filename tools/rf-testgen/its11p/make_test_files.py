#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""
make_test_files.py - makes the 802.11p test files of the cabled test, with the exact command lines that
made the published ones (README.md, "Ready test files"), into a folder outside the repository.

    python make_test_files.py --out C:/hwtest/its [--only NAME[,NAME]] [--no-c16] [--msps 12.5]

It writes, into --out:
  its_ch180_scenario_30s.pcap, its_ch180_single_cam.pcap   the input MPDUs (make_its_pcap.py)
  its_ch180_{6,3,12}mbps_20msps.{cs8,c16,txt,json}         30 s, three stations on channel 180
  its_ch180_6mbps_20msps_single.{cs8,c16,cf32,txt,json}    one CAM in a 100 ms file
  wifi11a_ch177_12mbps_play20msps.{cs8,json}               the control file: played at 20 MS/s it is a
                                                           20 MHz 802.11a signal at 12 Mb/s (channel 177)
  generate.log                                             everything the generator printed, each run of
                                                           this script under its own dated header
With --msps 12.5, for a host that cannot feed hackrf_transfer 40 MB/s, it writes instead the same
four 802.11p files at 12.5 MS/s (25 MB/s), .cs8 only, named its_ch180_{6,3,12}mbps_12p5msps and
its_ch180_6mbps_12p5msps_single: the same frames and scrambler seeds, resampled 5/4 from 10 MS/s.  The
control file is a 20 MHz signal and needs 20 MS/s, so it is not made then.

About 11.4 GB with the .c16 twins (4.2 GB without: --no-c16; PortaPack Mayhem cannot play them anyway) and
under a minute for the whole set on an SSD (36 s on the test PC); 2.3 GB with --msps 12.5.  --out must be
a local folder outside the repository and outside any cloud-synced folder (OneDrive, Dropbox, ...), on
an SSD that can feed hackrf_transfer 40 MB/s (25 MB/s at 12.5 MS/s).  Nothing here transmits anything: it
only writes files.
"""
import argparse
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
GEN = os.path.join(HERE, "its11p_iq.py")
PCAP = os.path.join(HERE, "make_its_pcap.py")

SCEN = "its_ch180_scenario_30s.pcap"
SINGLE = "its_ch180_single_cam.pcap"
# name -> (input pcap, generator options without -o), as in README.md
FILES = {
    "its_ch180_6mbps_20msps": (SCEN, "--rate 6 --fs 20e6 --timing pcap --duration-s 30 --seed random "
                                     "--random-seed 180 --backoff-db 6 --formats cs8,c16"),
    "its_ch180_3mbps_20msps": (SCEN, "--rate 3 --fs 20e6 --timing pcap --duration-s 30 --seed random "
                                     "--random-seed 180 --backoff-db 6 --formats cs8,c16"),
    "its_ch180_12mbps_20msps": (SCEN, "--rate 12 --fs 20e6 --timing pcap --duration-s 30 --seed random "
                                      "--random-seed 180 --backoff-db 6 --formats cs8,c16"),
    "its_ch180_6mbps_20msps_single": (SINGLE, "--rate 6 --fs 20e6 --timing period --period-ms 100 "
                                              "--lead-ms 10 --backoff-db 6 --formats cs8,c16,cf32"),
    "wifi11a_ch177_12mbps_play20msps": (SCEN, "--rate 6 --fs 10e6 --timing pcap --duration-s 30 --seed random "
                                              "--random-seed 177 --backoff-db 6 --formats cs8 "
                                              "--center-freq 5.885e9 --quiet"),
}
# --msps 12.5: the 802.11p files at 12.5 MS/s (hackrf_transfer -s 12500000 -b 10000000), cs8 only
FILES_12P5 = {
    "its_ch180_6mbps_12p5msps": (SCEN, "--rate 6 --fs 12.5e6 --timing pcap --duration-s 30 --seed random "
                                       "--random-seed 180 --backoff-db 6 --formats cs8"),
    "its_ch180_3mbps_12p5msps": (SCEN, "--rate 3 --fs 12.5e6 --timing pcap --duration-s 30 --seed random "
                                       "--random-seed 180 --backoff-db 6 --formats cs8"),
    "its_ch180_12mbps_12p5msps": (SCEN, "--rate 12 --fs 12.5e6 --timing pcap --duration-s 30 --seed random "
                                        "--random-seed 180 --backoff-db 6 --formats cs8"),
    "its_ch180_6mbps_12p5msps_single": (SINGLE, "--rate 6 --fs 12.5e6 --timing period --period-ms 100 "
                                                "--lead-ms 10 --backoff-db 6 --formats cs8"),
}


def inside(path, root):
    path, root = os.path.normcase(os.path.realpath(path)), os.path.normcase(os.path.realpath(root))
    return path == root or path.startswith(root + os.sep)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0].strip())
    ap.add_argument("--out", required=True, help="output folder, outside the repository (e.g. C:/hwtest/its)")
    ap.add_argument("--only", default="", help="comma-separated names of the files to make (default: all)")
    ap.add_argument("--no-c16", action="store_true", help="leave out the .c16/.txt Mayhem twins")
    ap.add_argument("--msps", choices=["20", "12.5"], default="20",
                    help="20: the published set; 12.5: the 802.11p files at 12.5 MS/s (.cs8 only, no control "
                         "file), for a host that cannot feed hackrf_transfer 40 MB/s")
    a = ap.parse_args()
    files = FILES if a.msps == "20" else FILES_12P5
    if inside(a.out, REPO):
        sys.exit("--out %s is inside the repository; give a local folder outside it (the files are GBs)" % a.out)
    only = [s for s in a.only.split(",") if s]
    bad = [s for s in only if s not in files]
    if bad:
        sys.exit("unknown name(s) %s; with --msps %s the names are: %s" % (", ".join(bad), a.msps, ", ".join(files)))
    os.makedirs(a.out, exist_ok=True)
    os.chdir(a.out)
    log = open("generate.log", "a", encoding="utf-8")       # kept across runs (--only adds to a set)
    log.write("=== make_test_files.py %s, %s\n" % (" ".join(sys.argv[1:]), time.strftime("%Y-%m-%d %H:%M:%S")))

    def run(args):
        cmd = [sys.executable, "-I"] + args
        print("$ " + " ".join(os.path.basename(x) if x in (GEN, PCAP) else x for x in args), flush=True)
        p = subprocess.run(cmd, capture_output=True, text=True)
        sys.stdout.write(p.stdout)
        sys.stderr.write(p.stderr)
        log.write(p.stdout + p.stderr)
        log.flush()
        if p.returncode:
            sys.exit("failed: %s" % " ".join(args))

    t0 = time.time()
    run([PCAP, "scenario", SCEN, "--seconds", "30", "--repo", REPO])
    run([PCAP, "single", SINGLE])
    for name, (inp, opts) in files.items():
        if only and name not in only:
            continue
        o = opts.split()
        if a.no_c16 and "c16" in o[o.index("--formats") + 1]:
            i = o.index("--formats") + 1
            o[i] = ",".join(f for f in o[i].split(",") if f != "c16")
        run([GEN, inp, "-o", name] + o)
    print("done in %.0f s; files in %s" % (time.time() - t0, os.path.abspath(a.out)))


if __name__ == "__main__":
    main()
