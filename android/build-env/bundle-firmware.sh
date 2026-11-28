#!/bin/sh
# Bundle sniffer firmware builds with the app, for its flasher:
#
#   bundle-firmware.sh OUT_DIR BUILD_DIR...
#
# Each BUILD_DIR is an ESP-IDF build directory of firmware/ (idf.py build, for any target: the
# ESP32-C5 and the ESP32-S3). Its flasher_args.json says which files go at which offset. OUT_DIR
# gets firmware/manifest.json, in the format of ESP Web Tools' manifests (the web flasher's), and
# the files; the app's build takes OUT_DIR as an assets directory (app/firmware-assets).
#
# With them goes licenses/FIRMWARE-THIRD-PARTY.txt: the notices of the third-party parts the
# firmware links (lwIP, wpa_supplicant, FreeRTOS, NimBLE, newlib and others), whose licences ask
# that a binary come with them. They are firmware-notices.txt here, made from the ESP-IDF tree by
# firmware-notices.sh, for one ESP-IDF version: a build of another (its project_description.json)
# is refused, and so is one whose link maps (the app's and the bootloader's .map) show a library
# the notices do not account for, and one without its link maps, whose libraries cannot be
# checked (the CI's firmware artifact must carry them: .github/workflows/android.yml). For a local
# test, FIRMWARE_NOTICES_NO_MAP=1 bundles a build without them anyway, checking its ESP-IDF
# version alone; an APK to distribute should not be built so.
set -eu
[ $# -ge 2 ] || { echo "usage: $0 OUT_DIR BUILD_DIR..." >&2; exit 2; }
python3 - "${FIRMWARE_NOTICES:-$(dirname "$0")/firmware-notices.txt}" "$@" <<'EOF'
import json, os, re, shutil, sys

notices_path, out, dirs = sys.argv[1], sys.argv[2], sys.argv[3:]
no_map_ok = os.environ.get("FIRMWARE_NOTICES_NO_MAP", "") == "1"
with open(notices_path, encoding="utf-8") as f:
    notices = f.read()
m = re.search(r"^ESP-IDF: (\S+)$", notices, re.M)
if not m:
    sys.exit("%s names no ESP-IDF version" % notices_path)
notices_idf = m.group(1)

# Each library a build links, and what in the notices covers it: a third party's (its heading or
# its words there)...
THIRD_PARTY = {
    "liblwip.a": "1. lwIP",
    "libwpa_supplicant.a": "2. wpa_supplicant",
    "libfreertos.a": "3. The FreeRTOS kernel",
    "libbt.a": "4. Apache Mynewt NimBLE",
    "libble_app.a": "Bluetooth LE controller: components/bt/controller/lib_esp32c5",
    "libmbedcrypto.a": "5. Mbed TLS",
    "libmbedtls.a": "5. Mbed TLS",
    "libmbedx509.a": "5. Mbed TLS",
    "libc.a": "6. newlib",
    "libm.a": "6. newlib",
    "libheap.a": "7. TLSF",
    "libxtensa.a": "8. The Xtensa",
    "libxt_hal.a": "8. The Xtensa",
    "libnet80211.a": "FreeBSD net80211",
    "libgcc.a": "GCC Runtime Library Exception",
    "libstdc++.a": "GCC Runtime Library Exception",
}
# ...or Espressif's own code, Apache-2.0 (with every libesp_*.a), or this repository's (main, MIT)
OWN = {
    "libpp.a", "libphy.a", "libcoexist.a", "libmesh.a", "libespnow.a", "libcore.a", "libbtbb.a", "libbtdm_app.a",
    "libhal.a", "libsoc.a", "libefuse.a", "libspi_flash.a", "libnvs_flash.a", "libnvs_sec_provider.a",
    "libbootloader_support.a", "libpthread.a", "liblog.a", "libvfs.a", "libapp_update.a", "libriscv.a", "libcxx.a",
    "libnewlib.a", "libieee802154.a", "libmain.a",
}
for lib, words in THIRD_PARTY.items():
    if words not in notices:
        sys.exit("%s does not hold the notice for %s (%r)" % (notices_path, lib, words))


def check(d):
    """The build's ESP-IDF version, and the libraries its link maps show, against the notices"""
    try:
        with open(os.path.join(d, "project_description.json")) as f:
            desc = json.load(f)
    except (OSError, ValueError) as e:
        sys.exit("%s: no project_description.json (%s): which ESP-IDF built it, so which notices go with it, is not known" % (d, e))
    idf = desc.get("git_revision", "")
    if idf != notices_idf:
        sys.exit("%s: built with ESP-IDF %s, but the firmware notices (%s) are ESP-IDF %s's: make them anew with "
                 "firmware-notices.sh in that version's image" % (d, idf or "(not said)", notices_path, notices_idf))
    maps = [os.path.join(d, os.path.splitext(desc.get("app_elf", ""))[0] + ".map"), os.path.join(d, "bootloader", "bootloader.map")]
    missing = [p for p in maps if not os.path.isfile(p)]
    if missing and not no_map_ok:
        sys.exit("%s: no link map %s: which libraries the firmware links, so whether the notices cover them, cannot be "
                 "checked. Bundle a build directory that has its maps (the CI uploads them with the firmware), or set "
                 "FIRMWARE_NOTICES_NO_MAP=1 for a local test" % (d, " or ".join(missing)))
    libs = set()
    for p in maps:
        if os.path.isfile(p):
            with open(p, encoding="utf-8", errors="replace") as f:
                libs |= set(re.findall(r"([^\s/\\()]+\.a)\(", f.read()))
    unknown = sorted(l for l in libs if l not in THIRD_PARTY and l not in OWN and not l.startswith("libesp_"))
    if unknown:
        sys.exit("%s links %s, which the firmware notices do not account for: add their notices to "
                 "firmware-notices.sh, and the libraries to bundle-firmware.sh" % (d, ", ".join(unknown)))
    return len(libs)


families = {"esp32c5": "ESP32-C5", "esp32s3": "ESP32-S3"}
dest = os.path.join(out, "firmware")
shutil.rmtree(dest, ignore_errors=True)
os.makedirs(dest)
builds, version = [], ""
for d in dirs:
    with open(os.path.join(d, "flasher_args.json")) as f:
        args = json.load(f)
    chip = args["extra_esptool_args"]["chip"]
    if chip not in families:
        sys.exit("%s: a build for %s, which the sniffer firmware does not support" % (d, chip))
    linked = check(d)
    os.makedirs(os.path.join(dest, chip), exist_ok=True)
    parts = []
    for offset, path in sorted(args["flash_files"].items(), key=lambda kv: int(kv[0], 16)):
        name = "%s/%s" % (chip, os.path.basename(path))
        shutil.copyfile(os.path.join(d, path), os.path.join(dest, name))
        parts.append({"path": name, "offset": int(offset, 16)})
    builds.append({"chipFamily": families[chip], "parts": parts})
    try:
        with open(os.path.join(d, "project_description.json")) as f:
            version = version or json.load(f).get("project_version", "")
    except (OSError, ValueError):
        pass
    print("bundled %s from %s: %s" % (families[chip], d, ", ".join("%s@0x%x" % (p["path"], p["offset"]) for p in parts)))
    print("  its notices: ESP-IDF %s's, %s" % (notices_idf, "%d libraries in its link maps, each accounted for" % linked if linked
                                               else "no link map to check its libraries against (FIRMWARE_NOTICES_NO_MAP=1: only its ESP-IDF version was checked)"))
with open(os.path.join(dest, "manifest.json"), "w") as f:
    json.dump({"name": "ESP32-C5 Kismet firmware", "version": version, "builds": builds}, f, indent=2)
licences = os.path.join(out, "licenses")
os.makedirs(licences, exist_ok=True)
shutil.copyfile(notices_path, os.path.join(licences, "FIRMWARE-THIRD-PARTY.txt"))
EOF
