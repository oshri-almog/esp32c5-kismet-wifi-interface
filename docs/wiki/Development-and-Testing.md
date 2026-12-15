This page is for contributors: how the repository is laid out, which tests exist, what each one needs and checks, and how to test on real boards. How to report a problem or send a change is on [Contributing](Contributing).

## Repository layout

```text
firmware/                      ESP-IDF 5.5 project: the board's firmware
  main/esp32c5_sniffer.c       the whole firmware, in one file
  main/Kconfig.projbuild       the menuconfig options ("Packet Sniffer Configuration")
  sdkconfig.defaults           the build settings a fresh clone starts from
  partitions.csv               the partition table (needs 2 MB of flash or more)
kismet/                        the Kismet side, GPL-2.0-or-later (COPYING.md says why)
  datasource_esp32c5.h         the server-side source type "esp32c5"
  capture_esp32c5/             the C helper kismet_cap_esp32c5: capture_esp32c5.c, Makefile.in
  phy_itsg5.h, phy_itsg5.cc    the ITSG5 phy: ITS-G5 (V2X) stations as devices of their own
  its_decode.h, its_decode.c   its frame decoder, plain C99 (GeoNetworking, BTP, CAM, DENM, the NGV signature)
  http_data/js/kismet.ui.itsg5.js  its web UI module: device details and the V2X tab
  phy_adsb_ext.h, phy_adsb_ext.cc  an extension of Kismet's ADSB phy: the Android app's aircraft on UAT 978 MHz,
                               VDL2, VHF ACARS, HFDL, the FLARM band and satcom, one device per aircraft, heard via
  adsb_ext_records.h           its record parser (the Iridium records' too) and MAC namespaces, plain C++ with no Kismet type
  http_data/js/kismet.ui.adsb_ext.js  its web UI module: the Heard via column and the aircraft details
  phy_radiosonde.h, phy_radiosonde.cc  the RADIOSONDE phy: a device per radiosonde from the Android app
  radiosonde_records.h         its record parser, serial keys and MACs, plain C++ with no Kismet type
  http_data/js/kismet.ui.radiosonde.js  its web UI module: device details and the Radiosondes tab
  phy_iridium.h, phy_iridium.cc  the IRIDIUM phy: the Iridium satellites and each receiver's Iridium activity, from the Android app
  http_data/js/kismet.ui.iridium.js  its web UI module: the Iridium tab
  add-to-kismet.sh             copies all of these into a Kismet source tree and wires them into its build
  patches/                     the upstream Kismet fixes applied on top of kismet-2026-10-R1 (its README.md lists them)
esp32c5_kismet/                the Python remote helper (python -m esp32c5_kismet.remote)
  board.py                     the serial link to a board: port lock, handshake, stream parser
  kismet_v3.py                 Kismet's external capture protocol, version 3
  remote.py                    the command line, source definitions and connections to Kismet
docker/                        Dockerfile, entrypoint.sh, kismet_site.conf
compose.yaml                   the kismet, demo and helper services
tools/fake_board.py            a pseudo-terminal that behaves like a board
tools/rf-testgen/              the test-signal generators of the cabled RF test (802.11p, 802.11bd), their tests and fixtures
tools/sdr_replay.py            replays JSON records into Kismet as the Android app's RTL-SDR sources send them
tests/
  test_board.py                offline: the Python remote helper's link to a board
  test_kismet_v3.py            offline: the Python remote helper's Kismet side
  c/run.sh, c/test_parser.c    the C parser harness for the C helper
  c/run_its.sh, c/test_its_decode.c  the ITS-G5 decoder's tests, with no Kismet tree
  kismet_e2e.sh                fake board -> C helper -> a real Kismet
  remote_e2e.sh                fake board -> Python remote helper -> a real Kismet
  rid_e2e.sh                   fake board's drone (Open Drone ID) -> C helper -> a real Kismet
  docker_smoke.sh              the demo image, no hardware
  c/run_adsb_ext.sh, c/test_adsb_ext.cc      the ADSB phy extension's record tests, with no Kismet build
  c/run_radiosonde.sh, c/test_radiosonde.cc  the RADIOSONDE phy's record tests, likewise
  sdr_e2e.sh                   tools/sdr_replay.py -> a real Kismet in a container: aircraft and radiosondes
  sdr/                         the record files sdr_e2e.sh and the record tests replay
android/                       the Android app, Kismet Remote (see Android-App)
  app/src/test/                the app's JVM unit tests (JUnit, run by Gradle)
  native/test/                 the app's native decoders' tests on a PC: run-native-tests.sh
web/                           the web flasher: its page and manifest, with placeholders that CI fills in
docs/wiki/                     the pages of this wiki
.github/workflows/docker.yml   CI: the ITS-G5 decoder's and the record parsers' tests; builds the Docker image, runs
                               the smoke test and the Remote ID test on it, and publishes it
.github/workflows/android.yml  CI: builds the firmware and the Android app, runs the app's native and unit tests,
                               attaches the APK to releases
.github/workflows/firmware.yml CI: builds the firmware and the flasher site, deploys the site, attaches the image to releases
.github/workflows/wiki.yml     copies docs/wiki/ to the GitHub wiki
.github/dependabot.yml         monthly updates of the pinned GitHub Actions
requirements.txt               the Python remote helper's packages
README.md, CREDITS.md, LICENSE the overview, credits and prior art, the MIT licence
```

- There is no Python package to install: no `setup.py`, no `pyproject.toml`. The Python remote helper and its tests run from the repository root.
- `firmware/build/`, `firmware/sdkconfig`, `.venv/`, capture files (`*.pcap`, `*.pcapng`, `*.kismet`) and a compose `.env` file, which can hold a Kismet login, are git-ignored.
- `.gitattributes` keeps every text file LF on checkout, whatever `core.autocrlf` says. The scripts run on Linux and inside the Docker image, and a script with CRLF line endings does not start there.

## The tests at a glance

| Test | What it checks | Needs | Runs on | Last recorded result |
|---|---|---|---|---|
| `tests/test_board.py` | The Python remote helper's link to a board: stream framing, channel specs, port names, the port lock (and on Linux the tty's exclusive mode and `/proc/locks`), the handshake against a fake board inside the test, the time `START` gives the board and the packet times when the clock is set while it captures, finding a board by its MAC, the NGV detector's `START` word, the board's answer and its counters record | Python and pyserial | Windows, Linux | `ALL OK` on WSL2, the Pi, Windows and in a Debian 13 container ([counts](#last-recorded-runs)) |
| `tests/test_kismet_v3.py` | The Python remote helper's Kismet side: protocol bytes, UUIDs compared with the C helper's, source definitions, one board per source, the 802.15.4 rewrap, the BTLE CRC fix-up, hopping and refused channel sets, the command line, where the login and the API key go, a redirect that must not be followed, the HTTP proxy from the environment and `no_proxy`, a refused login said by its status on one line, a stop signal that arrives while the helper waits, whole sessions against a fake Kismet over TCP and over a websocket (a packet's time from a board that keeps the time `START` gave it among them), and over TLS when `openssl` is available; `ngv=` and `--ngv`, the NGV detector's counters as a message and never a packet, a record the board cut short sent with its original length | Python and `requirements.txt`; `openssl` on the `PATH` for the TLS session | Windows, Linux | `ALL OK` on WSL2, the Pi, Windows and in a Debian 13 container ([counts](#last-recorded-runs)) |
| `tests/c/run.sh` | The C helper: stream parser, "capturing", 802.15.4, BTLE and ITS-G5 handling, the time `START` gives the board and the packet times when the clock is set while it captures, source names, `channel=` and refused channels, the probe, `--list`, finding a board by MAC, the port lock and exclusive mode, the reason told to Kismet, the PING watchdog, the signals that end a remote helper, the capability drop, the remote login, `--ssl-certificate` turning on TLS, the port in the `Host` header, the NGV detector's option, `START` word, answer, records and messages; then, through `tests/c/run_fw.sh`, the firmware's own source run on this machine ([The firmware host test](#the-firmware-host-test)) | gcc, and a Kismet tree patched with `add-to-kismet.sh` and built; python3, `firmware/` and `tools/` for the firmware part | Linux | `ALL OK` on WSL2 and the Pi before the firmware part; with it, in a Debian 13 container as `nobody` ([counts](#last-recorded-runs)) |
| `tests/c/run_its.sh` | The ITSG5 phy's frame decoder, `kismet/its_decode.c`: test vectors and hand-built frames of every GeoNetworking header type, signed and not, CAM and DENM fields, EPD framing and the Duration/ID, the NGV signature against 16 test vectors and every NGV-SIG word, and thousands of frames cut short or changed at random, under the address and undefined-behaviour sanitizers; given pcap files, every frame in them too | A C compiler (and a C++ one, to build the decoder as C++ too) | Linux | `ALL OK` in a Debian 13 container ([counts](#last-recorded-runs)) |
| `tests/kismet_e2e.sh` | The fake board, through the C helper, into a real Kismet, as a local source and over remote capture; ITS-G5 through the ITSG5 phy, with what it records of each station, forwarded packets and roadside units, two sources hearing the same frames, a station's packet streams, and what three of its settings leave in a kismetdb; the NGV detector, and Kismet's two settings that turn it and its alert off, a replay of NGV test vectors, its alert under a rate limit, EPD frames, replays out of order and of frames cut short, and a step of the clock | Kismet built with the esp32c5 source (and, for the ITS-G5 cases, the ITSG5 phy), python3, curl, port 2501 free; `openssl` for the TLS cases | Linux | `ALL OK` in a Debian 13 container, on WSL2 and on the Pi ([counts](#last-recorded-runs)) |
| `tests/remote_e2e.sh` | The fake board, through the Python remote helper, into a real Kismet, over the websocket and over legacy TCP; the NGV detector with `--ngv` | The same, plus a Python with `requirements.txt`, `ss` and `ip`; ports 2511 and 3511 free | Linux | `ALL OK` in a Debian 13 container, on WSL2 and on the Pi ([counts](#last-recorded-runs)) |
| `tests/docker_smoke.sh` | The demo image: each radio, ITS-G5 included, then ITS-G5 with the NGV detector, a bad `ESP32C5_NGV`, and the `helper` role feeding Kismet in a second container | Docker, curl, Python | Linux, Windows (Git Bash) | 45 checks, `ALL OK`, on Docker Desktop, and in CI on amd64 and arm64 for the tags `v0.2.0` (2026-11-28) and `v0.3.0` (2026-12-15); 22 checks, before ITS-G5, in CI earlier |
| `tests/rid_e2e.sh` | The fake board's drone Remote ID, in a Wi-Fi beacon and in BTLE advertisements, through the C helper into Kismet's own UAV phys ([below](#testsrid_e2esh-drone-remote-id)) | Kismet `kismet-2026-10-R1` or later built with the esp32c5 source, python3, port 2501 free; or the demo image | Linux | 2 checks, `ALL OK`, in CI on amd64 and arm64 for `v0.3.0` (2026-12-15) |
| `tests/c/run_adsb_ext.sh`, `tests/c/run_radiosonde.sh` | The record parsers of the ADSB phy's extension (with the Iridium records) and of the RADIOSONDE phy, on `tests/sdr/` ([The aircraft and radiosonde tests](#the-aircraft-and-radiosonde-tests)) | A C++20 compiler and Kismet's `nlohmann/json.hpp` | Linux | 1588 and 4086 checks, `ALL OK`, with and without the sanitizers (2026-12-15, and in CI for `v0.3.0`) |
| `tests/sdr_e2e.sh` | The Android app's aircraft, satellite and radiosonde records replayed into a real Kismet in containers ([below](#testssdr_e2esh-the-end-to-end-test)) | Docker, curl, Python | Linux, Windows (Git Bash) | 606 checks, `ALL OK`, on 2026-12-14 ([below](#the-aircraft-and-radiosonde-tests)) |
| `android/native/test/run-native-tests.sh`, the app's JVM unit tests | The app's decoders built for a PC, on recordings and packet fixtures, and its Kotlin code ([Android App](Android-App#building-the-app)) | See [The Android app's tests](#the-android-apps-tests) | Linux | All passed in CI for `v0.3.0` (2026-12-15) |
| Real boards | What no fake can show: the radios, the USB port, `TXTEST` between boards | Two or more flashed boards | See [Testing on real hardware](#testing-on-real-hardware) | See that section |

Only the last row needs a board. Of these tests CI runs the Docker smoke test and `tests/rid_e2e.sh`; in a job of their own, `tests/c/run_its.sh`, `run_adsb_ext.sh` and `run_radiosonde.sh`; and the Android app's native and unit tests. It also builds the firmware, but never runs it, on a board or in `run_fw.sh` ([CI](#ci)). Run the others yourself.

### Last recorded runs

These are the last runs of the Python, C and end-to-end tests. Each number is the count of `PASS` lines; every run ended with `ALL OK` but the one the table marks. A blank cell was not run that way. The counts grow as tests are added.

**With the code of 2026-11-27 and 28** (before `v0.3.0`; Kismet then was `cfe427074`, not yet R1), ITS-G5 with its 802.11bd (NGV) support and the helpers' following of a step of the clock included, on 2026-11-27 and 28, on a Windows 11 PC: the Python tests on Windows and in the container, the rest in the container only. The container is Debian 13 (trixie) under Docker Desktop, the build stage of the project's image, with the Kismet tree it builds. No board was involved.

| Where | Run as | `tests/c/run.sh` | `run_its.sh` | `kismet_e2e.sh` | `remote_e2e.sh` | `test_board.py` | `test_kismet_v3.py` |
|---|---|---|---|---|---|---|---|
| Debian 13 container, amd64 | root | 682 + 1 `FAIL` + 1 `SKIP` | 246 | 231 + 1 `SKIP` | 150 | 370 | 521 |
| | an unprivileged user (`nobody`) | 664 + 3 `SKIP` | | | | | |
| Windows 11 | Python on Windows | Linux only | Linux only | Linux only | Linux only | 354 + 2 `SKIP` | 521 + 1 `SKIP` (from Git Bash, with `openssl` on the `PATH`) |

- **`tests/c/run.sh`'s counts** include the 197 checks of the firmware host test, `run_fw.sh`, which it runs after `test_parser`.
- **The one `FAIL`**, as root in the container, is `serial_close ends it all the same`. The code from before the ITS-G5 changes fails it in the same container too, so it comes from the container's pseudo-terminals, not from the change. As `nobody` every check passed.
- **The `kismet_e2e.sh` SKIP** is the network-namespace case: `unshare -n` is not permitted in an unprivileged container. `kismet_e2e.sh` ran twice, with `ALL OK` both times, and its clock-step case passed both times (and in seven earlier runs).
- **With the aircraft and radiosonde phys** ([The aircraft and radiosonde tests](#the-aircraft-and-radiosonde-tests)) merged into `add-to-kismet.sh`, every count of this table came out the same again on 2026-11-28, in a Kismet built with them, `kismet_e2e.sh` twice; so did the Docker smoke test, three times.
- **The end-to-end runs** used the helpers, the fake board and the ITSG5 phy as they are now. The phy also passed end-to-end checks of its own in the project's images, with the fake board through each helper and with recorded captures, and the Docker smoke test passed on the demo image.
- **`run_its.sh`** decoded 23,758 frames cut short or changed at random, and none was read outside its frame. With four sample captures of ITS-G5 traffic and three short frames given as pcap files, it made 253 checks, all passed; with the four pcaps of `tools/rf-testgen/vectors/` as well, 257: in the two of the project's NGV generator, 16 NGV PPDUs, all strict matches, and 16 group-addressed frames with Duration/ID 2 against 8 with 0. A pcap of the records the firmware's own detector code made, on a PC, gave 247, with its 16 NGV PPDUs strict matches too.
- **The Android app's** 65 unit tests passed in its build container (see [Android App](Android-App#building-the-app)).

**In CI, on the `v0.3.0` tag** (2026-12-15), on GitHub's runners: `run_its.sh` 246 checks; `run_adsb_ext.sh` 1588 and `run_radiosonde.sh` 4086, each built with and without the sanitizers; on the amd64 and the arm64 demo image, the Docker smoke test's 45 checks and `rid_e2e.sh`'s 2; the Android app's native tests, 114 `PASS` lines and `all native tests passed` (skipped: the UAT demodulator on I/Q and an HFDL recording, as no UAT signal generator or HFDL recording is in the repository, and JAERO's 600 bps recording, as the runner had no ffmpeg), then its JVM unit tests. Every one ended `ALL OK`, or passed. The Python, C harness and Kismet end-to-end tests are not in CI; their last counts are the ones above.

**Before the ITS-G5 changes**, the last runs of the code as it then was, on 2026-10-02 and before:

| Platform | Run as | `tests/c/run.sh` | `kismet_e2e.sh` | `remote_e2e.sh` | `test_board.py` | `test_kismet_v3.py` |
|---|---|---|---|---|---|---|
| WSL2: Ubuntu 24.04, libwebsockets 4.3.3, Python 3.12.3 | root | 342 | 108 | 120 | 254 | 460 |
| | an unprivileged user (`nobody`) | 318 + 3 `SKIP` | | | | |
| Raspberry Pi 4: Debian 13 arm64, libwebsockets 4.3.5, Python 3.13.5, websocket-client 1.9.2 | a normal user | 318 + 3 `SKIP` | 104 + 1 `SKIP` | 120 | 253 + 1 `SKIP` | 460 |
| | root | 337 + 1 `SKIP` | | | 254 | |
| Windows 11: Python 3.13.2, websocket-client 1.9.2, pyserial 3.5 | from PowerShell | Linux only | Linux only | Linux only | 238 + 2 `SKIP` | 458 + 2 `SKIP` |

What the `SKIP` lines are (the tables under the Python and C tests below give their exact text):

- **`tests/c/run.sh`, not as root:** the 3 checks that need root: the exclusive mode, setuid root, and the capabilities. **As root on the Pi:** the exclusive mode across device nodes, `no /dev/ttyS* without hardware to try it on`.
- **`kismet_e2e.sh` on the Pi:** the case of a bare `esp32c5` with no board (case 16 then, 40 now), which is skipped while Espressif boards are plugged in, as they were on the Pi.
- **`test_board.py` on the Pi, not as root:** the open refused with EBUSY, which needs root and `capsh`.
- **Windows:** `test_board.py` skips the port key through a symbolic link (no permission to make one) and the POSIX-only pseudo-terminal and lock tests. `test_kismet_v3.py` skips the real symbolic link, for the same reason, and the TLS session, as there was no `openssl` on the `PATH`. With Git's `openssl` on the `PATH` the TLS session runs: 460 plus 1 `SKIP`.

In the first remote case of `kismet_e2e.sh` (case 10 then, 34 now) the first packet reached Kismet over `--connect` 939 ms after the helper started in WSL2, and 910 ms after it on the Pi.

### Which tests to run for a change

| You changed | Run |
|---|---|
| `esp32c5_kismet/` | `test_board.py` and `test_kismet_v3.py`; on Linux also `remote_e2e.sh` |
| `kismet/capture_esp32c5/capture_esp32c5.c` | `tests/c/run.sh`, `kismet_e2e.sh`, `remote_e2e.sh` (it checks that the C helper is refused a board the Python remote helper holds), the Docker smoke test |
| `kismet/datasource_esp32c5.h`, `kismet/add-to-kismet.sh`, `kismet/capture_esp32c5/Makefile.in` | Rebuild Kismet with the script, then everything in the row above |
| `kismet/its_decode.c`, `kismet/its_decode.h` | `tests/c/run_its.sh`, with captures of ITS-G5 traffic if you have them; then as for the phy, below |
| `kismet/phy_itsg5.cc`, `kismet/phy_itsg5.h`, `kismet/http_data/js/kismet.ui.itsg5.js` | Rebuild Kismet with the script (only the phy's files, `kismet_server.cc` and the link compile again), then `kismet_e2e.sh` and `remote_e2e.sh`, whose ITS-G5 cases check the phy's devices, and the Docker smoke test. The web UI module has no test but a syntax check (`node --check`) |
| `tools/fake_board.py` | `kismet_e2e.sh`, `remote_e2e.sh`, `tests/c/run_fw.sh` (the firmware is checked against the fake board's records), the Docker smoke test |
| `docker/`, `compose.yaml`, `.dockerignore` | The Docker smoke test and `tests/rid_e2e.sh` in the demo image, and a check of each compose profile: `docker compose config -q`, `docker compose --profile demo config -q` and `docker compose --profile helper config -q` |
| `firmware/` | Build it, run `tests/c/run_fw.sh`, then the hardware checks. CI builds it too, but runs it nowhere. `run_fw.sh` runs the firmware's own source on this machine, against stand-ins for ESP-IDF and a model of the Wi-Fi driver, and holds its boot, its `START` answers, its ITS-G5 stream, its NGV detector's records and its counters to the fake board's byte for byte. It does not check the radiotap header of Wi-Fi mode, or 802.15.4 and Bluetooth LE records at all: no command drives those receive paths. Every other test uses the fake board alone. What only a board shows is what the real radio and driver do. Whatever reaches `main` is what the web flasher installs. |
| `web/` | Look at the page that CI builds for the pull request: download the run's `site` artifact, unpack it, serve it with `python -m http.server` in that folder and open `http://localhost:8000` in Chrome or Edge. Web Serial works only on HTTPS or `localhost`, so opening the file straight from disk is no test of the **Install** button. |
| `android/` | [The Android app's tests](#the-android-apps-tests): the native tests for `android/native/`, the JVM unit tests for the app; for a record the app sends to Kismet, also the tests of [the aircraft and radiosonde tests](#the-aircraft-and-radiosonde-tests) that read `tests/sdr/` |
| The line protocol or the stream format | All of the above, with the change made in both helpers and in the fake board |

## Setting up

### Python

On Linux, use a virtual environment in the repository root (`.venv` is git-ignored):

```bash
cd esp32c5-kismet-wifi-interface
python3 -m venv .venv
.venv/bin/python -m pip install -r requirements.txt
```

On Windows, in PowerShell:

```powershell
cd esp32c5-kismet-wifi-interface
python -m pip install -r requirements.txt
```

- `requirements.txt` asks for pyserial, msgpack and websocket-client 1.9.1 or newer. websocket-client 1.9.1 needs Python 3.10 or newer, so `requirements.txt` needs 3.10. The helper has run with real boards on Python 3.13 (3.13.2 on Windows 11, 3.13.5 on Raspberry Pi OS with Debian 13), and its tests also on 3.12.3 (Ubuntu 24.04 in WSL2). On the Pi an earlier version of it also passed its tests and captured from a board on 3.10, 3.11 and 3.12. Python 3.9 cannot install `requirements.txt`; with websocket-client 1.8.0 instead, that earlier version's tests passed and a capture ran there too.
- On Debian and Ubuntu, install with pip into a virtual environment (`sudo apt install python3-venv` if `venv` is missing), not from apt. The packaged `python3-websocket` is 1.7.0 on Ubuntu 24.04 and 1.8.0 on Debian 13. Versions before 1.9.1 raise an error on Linux when Kismet resets the connection. The helper recovers from that error (on the Pi it reconnected after Kismet was killed, with 1.7.0, 1.8.0 and 1.9.2 alike), but install with pip so that you get 1.9.1 or newer.

### Linux tools for the C harness and the end-to-end tests

- A Kismet source tree at `kismet-2026-10-R1` (with the upstream fixes in `kismet/patches/`), patched with `kismet/add-to-kismet.sh`, configured, built and installed. Follow [Building Kismet with ESP32-C5 Support](Building-Kismet-with-ESP32-C5-Support). The examples on this page use the layout of the Raspberry Pi that was tested: the tree in `~/src/kismet`, Kismet installed to `~/kismet-install`.
- gcc (Debian's `build-essential`), python3 and curl.
- WSL2 works for all of it: the C harness and both end-to-end tests have run on WSL2. See [Install on WSL2](Install-on-WSL2).

> **Warning:** Build Kismet in WSL2 with `make -j4` at most. A `make -j20` there used up the host's memory, and the WSL distribution had to be terminated. On a Raspberry Pi 4 with 8 GB, `make -j4` took about 78 minutes.

## The offline Python tests

From the repository root, on Linux:

```bash
.venv/bin/python tests/test_board.py
.venv/bin/python tests/test_kismet_v3.py
```

On Windows:

```powershell
python tests/test_board.py
python tests/test_kismet_v3.py
```

- Neither file opens a serial port or needs Kismet. `test_board.py` has a fake board of its own inside the test. `test_kismet_v3.py` also plays Kismet, over TCP and over a websocket, and over a websocket with TLS when `openssl` is on the `PATH` to make a test certificate.
- `test_board.py` feeds the Python remote helper the same streams that `tests/c/test_parser.c` feeds the C helper, so both helpers are held to one parser rule.
- `test_kismet_v3.py` compares the Python remote helper's UUIDs with values compiled from the C helper's code.
- Each check prints a `PASS` line. The first `FAIL` stops the file with exit status 1. A clean run ends with `ALL OK` and exit status 0.
- Both files remove the temporary directories they make when they exit.

These `SKIP` lines are expected:

| Line | File | Why |
|---|---|---|
| `SKIP pseudo-terminal and lock tests (POSIX only)` | `test_board.py`, on Windows | Pseudo-terminals and `flock` exist only on POSIX |
| `SKIP the helper stopped with Ctrl+Break twice (no console to send a console event in)` | `test_kismet_v3.py`, on Windows | The test runs without a console window. Ctrl+Break reaches the helper the check starts only through a console the two share |
| `SKIP port key through a symbolic link (no permission to make one here)` | `test_board.py` | Windows without the right to make symbolic links |
| `SKIP a real symbolic link (no permission to make one here)` | `test_kismet_v3.py` | The same |
| `SKIP an open refused with EBUSY (needs root and capsh, to try it without CAP_SYS_ADMIN)` | `test_board.py`, on Linux | Not run as root, or no `capsh`. The check opens a port held in exclusive mode from a process without `CAP_SYS_ADMIN`, since the exclusive mode lets a process with it through |
| `SKIP wss to localhost with a certificate for localhost (no openssl to make one)` | `test_kismet_v3.py` | No `openssl` on the `PATH` to make a test certificate |

Before you send a change to `board.py`, also run both files on Linux: the pseudo-terminal and lock cases run only on POSIX, and the exclusive-mode and `/proc/locks` cases only on Linux (on other POSIX systems they are left out without a word). The counts of the last runs are under [Last recorded runs](#last-recorded-runs). An earlier version of `test_kismet_v3.py` also passed on Linux with websocket-client 1.7.0, 1.8.0 and 1.9.1.

Several cases in `test_kismet_v3.py` make the helper log errors on purpose, so its log is hidden. `TEST_DEBUG=1` shows it:

```bash
TEST_DEBUG=1 .venv/bin/python tests/test_kismet_v3.py
```

## The C parser harness

`tests/c/run.sh` compiles `tests/c/test_parser.c`, which includes this repository's `kismet/capture_esp32c5/capture_esp32c5.c` as it is. It builds against a Kismet tree's `config.h`, `capture_framework.h` and `libkismetdatasource.a`. The calls that would reach a Kismet server are replaced by stubs that record what they are given; the rest of the capture framework is Kismet's own. Linux only.

1. Build Kismet with the source once: the tree must have been through `add-to-kismet.sh`, `./configure` and `make`.
2. Run the harness against that tree:

   ```bash
   sh tests/c/run.sh ~/src/kismet
   ```

   Without an argument it uses `$KISMET_SRC`, then `~/src/kismet`. Set `CC` to use a compiler other than gcc.

It compiles the repository's copy of the helper, not the tree's, so you can re-run it after every edit without copying anything into the tree or rebuilding Kismet.

| Part | What it checks |
|---|---|
| `test_framing` | The stream parser: start markers with and without the helper's nonce, the PCAP header, records, damaged records; fed in chunks of 1, 3, 7, 11, 64 and 4096 bytes and all at once |
| `test_capturing` | "capturing" is said only once the PCAP header has the radio's link type; in ITS-G5 mode Wi-Fi's 127 is refused, with the lost sync that says what the board lacks, and 147 captures |
| `test_injection` | Frames whose payload holds the whole restart signature (`<<START>>` and a PCAP header) are passed on as data |
| `test_154`, `test_wifi_freq` | The 802.15.4 TAP header rewrapped as link type 230, with channel and signal; the frequency in every radio's signal block |
| `test_its` | ITS-G5 records passed on as link type 127, with the radiotap frequency and its ITS channel in the signal block; no channel for a frequency that is no ITS channel, no block without a radiotap Channel field |
| `test_ngv_option`, `test_ngv_start_line` | `ngv=off`, `on` and `all` in any case, and the refusals in their words; `START` ending in ` NGV=CAND` or ` NGV=ALL` for an ITS-G5 source only, and unchanged otherwise |
| `test_ngv_marker` | The board's answer after the nonce, each of `OFF`, `CAND`, `ALL` and `NO`, in the marker and in the restart signature; any other word makes no marker; the `capturing` status and the refusal for each answer |
| `test_ngv_records`, `test_ngv_oldfw` | Errored and metadata-only records passed on as they are, a record cut short included; the counters record turned into its message, and never into a packet, on the first record of each stream and then once a minute when it changed; on another radio left alone; firmware without the detector said once, the capture going on, an answer of `OFF` said as `NGV=OFF` |
| `test_btle` | The CRC fix-up for older firmware (flags `0x0013` against `0x0C13`), with a CRC vector that Wireshark's BTLE dissector accepts |
| `test_clock`, `test_clock_thread` | The time `START` gives the board, in microseconds, and the packet times when this machine's clock is set while the board captures: on a clock the test sets, a step either way followed, one of 50 ms in all followed and said, one of 10 ms or less not, a suspend not taken for a step, a new `START` starting again; then through the capture thread itself, against a pseudo-terminal board that keeps time as the firmware does, with the clock set an hour ahead while it captures |
| `test_definitions` | Source names, `mode=`, `channel=` |
| `test_sysfs` | `--list` and finding a board by its MAC |
| `test_probe`, `test_remote_busy` | Which definitions the helper claims when Kismet probes; a remote helper that does not offer a port another process holds |
| `test_open`, `test_exclusive` | Opening a port, the port lock, and the tty's exclusive mode; channel sets, BTLE 38 and 39 reported as 37, and a refused channel; ITS-G5 opening on 180 as link type 127, offering one channel, and not telling the board again the channel it was last told |
| `test_say_why`, `test_ping_watchdog` | The reason told to Kismet, as a message and as an error; the websocket PING watchdog |
| `test_end_on_signal`, `test_end_with_parent` | The signals that end a remote helper (not one it was started ignoring, as under `nohup`), and its capture process ending with its parent |
| `test_capabilities` | The helper dropping every capability, as root, with Docker's default set and installed setuid root; setuid root still opening a user's own pseudo-terminal |
| `test_login` | The remote login from `KISMET_CAP_APIKEY`, `KISMET_CAP_USER` and `KISMET_CAP_PASSWORD`, read as the framework reads it; the Basic `Authorization` header and the `KISMET` cookie; a user name with ':' in the URI; a login too long refused; none of it over `--tcp`; the warning for a login that cannot log in |
| `test_ssl_and_host` | `--ssl-certificate` in each spelling turning on TLS, but not over `--tcp`; the `Host` header with the port, without it for the scheme's own port (80, or 443 with `--ssl`), and the length limit of libwebsockets before 4.2 |

- The boards it lists and finds sit on a sysfs tree the test makes up under `/tmp`, and their ports are pseudo-terminals. Boards plugged into the machine make no difference.
- Run it as root to include the checks that need root: the exclusive mode (on a `/dev/ttyS*` with no hardware behind it, when the machine has one; a port with hardware is not touched), the capabilities, and setuid root. The login checks test the framework as `add-to-kismet.sh` patches it, so the tree must have been patched by this repository's script.
- Each check prints `PASS` or `FAIL`. `test_parser` runs every check, then prints `ALL OK` or `<n> FAILED`. `run.sh` then runs the [firmware host test](#the-firmware-host-test), `run_fw.sh`, and its own last line is `ALL OK` (exit status 0) or `test_parser exit <n>, run_fw.sh exit <m>: FAILED` (exit status 1). A build that fails also gives exit status 1.
- A tree without the files it needs gives `<tree>/<file> is missing: give a Kismet tree patched with kismet/add-to-kismet.sh and built` and exit status 2. A copy of `tests/` without the repository's `firmware/` and `tools/` beside it makes `run_fw.sh` exit with status 2, and so `run.sh` fail.
- The counts of the last runs, as root and as another user, are under [Last recorded runs](#last-recorded-runs). In the helper's reviews, deliberate bugs (mutations) were put into it one at a time to check that these tests catch them; each of seven in the clock code failed 3 to 14 of the clock checks, and each of seven in the NGV detector's code 3 to 23 checks.

These `SKIP` lines are expected:

| Line | Why |
|---|---|
| `SKIP exclusive mode: needs root, to make device nodes and to open as a process without CAP_SYS_ADMIN` | Not run as root |
| `SKIP exclusive mode across device nodes: no /dev/ttyS* without hardware to try it on` | Run as root on a machine with no spare `/dev/ttyS*` |
| `SKIP setuid root: the capture process ends with its parent after opening a port of the user's: needs root` | Not run as root |
| `SKIP capabilities as root, in Docker and setuid root: needs root` | Not run as root |
| `SKIP exclusive mode: built without libcap, or no TIOCGEXCL`, `SKIP capabilities: built without libcap, the helper keeps what it is given` | A Kismet configured without libcap: the helper then drops no capability |

Run as root inside a Docker container, one check fails, `serial_close ends it all the same`, with the current code and with the code from before the ITS-G5 changes alike: it comes from the container's pseudo-terminals. On WSL2 and the Pi, as root, it passed.

## The firmware host test

`tests/c/run_fw.sh` builds `tests/c/test_firmware.c`, which includes the firmware's own source, `firmware/main/esp32c5_sniffer.c`, as it is, with stand-ins for ESP-IDF, FreeRTOS and NimBLE in `tests/c/fw_host.h`, written from their documented interfaces. `tests/c/run.sh` runs it after `test_parser`; it also runs on its own, from the repository root:

```bash
sh tests/c/run_fw.sh
```

- It needs a C compiler (`CC`, default gcc) with the address and undefined-behaviour sanitizers, and python3; no ESP-IDF, Kismet or board. Linux only, as the fake board is.
- It builds the firmware three times, each with the sanitizers and with ESP-IDF's own warning flags as errors: the ESP32-C5 as `sdkconfig.defaults` has it, the ESP32-S3, and the C5 built without control frames.
- The firmware's tasks (the stream writer, the command reader, the channel hopper and `app_main`) run as threads, one at a time and the highest priority first, as on the single-core chip, on a clock that only the test moves, so a run comes out the same every time. The Wi-Fi callback is handed a block of exactly the bytes the driver allocates, its 64-byte `rx_ctrl` and the frame as received, so a read past it stops the run; `heap_caps_get_allocated_size()` gives its exact size.
- `tests/c/test_firmware.py` drives them and holds what the firmware writes to the USB port to the records of `tools/fake_board.py` byte for byte: the boot and `START`, with every `NGV=` answer on every radio, and the line reader; the promiscuous filter switch, `0x37` to `0x7f` and back; the 16 NGV test vectors and the four frames that are none, in `CAND` and `ALL`; the radiotap Rate of each of the eight rate codes, and 0 for a code that is none; receptions that ended early and frames over 4095 octets; good frames at the edges of the size bound (4, 11458 and 11459 octets with the FCS: one record, of 11454 octets, and one counted oversize); a `dump_len` that says more than the driver's block holds, a block of the 64-byte `rx_ctrl` alone, and a block size that bounds nothing; the counters record at the marker and every 5 s, and cleared at each `START`, the `truncated` count too; the rate limit, its record bucket with short frames, its burst still capped after an idle gap, and its byte bucket with long ones; a full ring buffer, whose refused records cost no token of the rate limit, the writer's guard and the detector off, metadata-only and cut records (Flags `0x40`) dropped with the rest; the time `START` is taken at, the UART0 lines, `MODE`, ITS-G5 channel lists (an odd channel, 170 and 186 refused with nothing tuned, a range kept to its even channels and hopped only on their frequencies), hopping in order with a refused frequency skipped, `DWELL` and its refused values, the UART0 drop counts, a `MISC` callback with `rx_state` 0, and the S3 and no-control-frames builds. In Wi-Fi mode it checks only that frames are passed on, not their radiotap header; 802.15.4 and Bluetooth LE it does not check, as no command drives their receive paths.
- Each check prints `PASS fw: ...` or `FAIL fw: ...`; the last line is `firmware: ALL OK` (exit status 0) or `firmware: <n> FAILED` (exit status 1, as for a build that fails). Without the firmware's source or the fake board next to `tests/` it says `<path> is missing: this needs the repository's firmware/ and tools/ next to tests/` and exits with status 2.
- AddressSanitizer may fail to start on a kernel whose address-space randomisation is set high, as on recent Ubuntu; `sudo sysctl -w vm.mmap_rnd_bits=28` first.
- The last run passed 197 checks in the Debian 13 container ([Last recorded runs](#last-recorded-runs)). In its reviews, 58 deliberate bugs put into the firmware one at a time were each caught, 57 by failing checks and one by the build; the 12 newest, which the 184 checks before them missed, were in channel hopping, `DWELL`, the UART0 drop counts, the time `START` is taken at, a resent channel lock, the rate limit while the ring buffer is full and the errored and misc counts (1 to 3 checks each); the 6 before them, which an earlier version of the test missed, were the `truncated` count not cleared at `START` (2 checks), a record's token of the rate limit taken before the ring buffer took the record (1), a good frame of the FCS alone passed on and a frame of exactly the size bound counted oversize (2 each), and the 4.5 Mb/s rate code given the radiotap Rate of 6 or of 12 Mb/s (1 each); the 2 before them were ITS-G5 mode taking odd channels (5 checks) and taking channel 170 (2); the 3 before those were a block of the `rx_ctrl` alone read without a bound (3 checks, one stopped by the sanitizer), the writer's guard ignoring the bad-FCS flag (1) and the record bucket's burst not capped after an idle gap (2); and the 8 before those were the byte bucket not charged, not checked, at a tenth of its rate or with four times its burst (4 checks each), the counters, the last callback's fields or the block size not cleared at `START` (2, 2 and 1), and the copy not bounded by the driver's block (3, stopped by the sanitizer). The firmware from before its `dump_len` bound fails 6 checks, stopped by the sanitizer. Three bugs put into the paths it does not check, the Wi-Fi radiotap frequency, the 802.15.4 LQI and the BLE PDU length byte, passed all its checks.
- What it cannot show is what the chip itself does: the Wi-Fi driver is a model, made from a reading of its closed library (the size of the block it hands over, when it calls back, what the filters let through). [Still to check on hardware](#still-to-check-on-hardware) lists those questions.

## The ITS-G5 decoder test

`tests/c/run_its.sh` builds and runs `tests/c/test_its_decode.c`, the tests of `kismet/its_decode.c`, the frame decoder of the ITSG5 phy. It needs no Kismet tree, only a C compiler: the decoder is plain C99 with no Kismet include, so that it can be tested on its own. Run it from the repository root:

```bash
sh tests/c/run_its.sh
```

- It builds the decoder as C99 with `-pedantic -Werror`, and as C++17 too when there is a C++ compiler (`CC` and `CXX` pick others).
- It runs the test with the address and undefined-behaviour sanitizers, when the compiler has them, so that a read outside a frame stops the run instead of passing unseen. Without them it says `no address sanitizer here: reads outside a frame are checked by the test alone`.
- The frames are the author's three test vectors from the ESP32-C5 ITS-G5 receiver firmware this decoder comes from, checked field by field against `tshark`, and frames the test builds: every GeoNetworking header type, forwarding, the sign of the speed in its position vector, signed packets with a digest, a certificate or a self signer, CAM fields in both protocol versions (1 and 2, which differ in the width of the curvature, and so in where every field after it lies) and DENM fields; the ITS PDU header up to the highest protocol version it takes, a VAM's 3, and not at 4, where the message is still a VAM by its port; and a PDU with message ID 0 on each of the 14 ports it knows: no header, and that port's message type. Then each of them cut at every byte and with bytes changed at random. No bytes from Wireshark or a pcap are in the test.
- For 802.11bd (NGV): the CAM, DENM and signed CAM rebuilt in EPD framing, decoding to the same fields as in LLC/SNAP; the EPD frames that must be refused; the Duration/ID and group fields; the NGV signature on the 16 frames that the project's NGV generator's 802.11p receiver model delivered for 16 NGV PPDUs, whole and without their FCS, every one a strict match with the NGV-SIG as sent; the NGV ranging NDP that `kismet_e2e.sh` replays, a strict NDP; every single-bit change of their octets 0 to 5, none of which may match; the 372 valid NGV-SIG words among all 2^24; how many words the signature accepts at every length from 9 to 4095, 211,048 pairs in all, equal to the generator's reference implementation; for every accepted pair, the data symbols, midambles and LENGTH worked out again from the NGV-LTF lengths, with a pinned checksum of them all that the reference gives too; and every refusal leaving its output cleared, the EPD refusals pinned octet by octet. The generator and its reference are the project's own (MIT), in `tools/rf-testgen/` ([Test-signal generators](#test-signal-generators)); the test itself holds only the 16 frames' lengths, first 7 octets and NGV-SIGs.
- Give it pcap files, `sh tests/c/run_its.sh capture.pcap ...`, and it decodes every frame in them too, cut and changed the same way, and counts their Duration/ID values. A frame whose radiotap Flags say its FCS is bad is tried as an NGV PPDU. `--dump` prints one line per frame, to set beside `tshark`'s decoding of the same file.
- Each check prints `PASS` or `FAIL`; the last line is `ALL OK` (exit status 0), or the run exits with 1.

The last run passed 246 checks, 253 with seven pcap files, and 257 with eleven, the four of `tools/rf-testgen/vectors/` among them ([Last recorded runs](#last-recorded-runs)). CI runs it in the Docker workflow's `decoder` job, on `ubuntu-24.04`.

## The aircraft and radiosonde tests

Kismet's side of the Android app's UAT 978 MHz, other aircraft-link and radiosonde decoders, the ADSB phy's extension and the RADIOSONDE and IRIDIUM phys ([Aircraft and Radiosondes](Aircraft-and-Radiosondes)), has tests of its own. None needs a phone, a dongle or a board: a replay tool sends Kismet the records the app would.

| Test | What it checks | Needs | Last run |
|---|---|---|---|
| `sh tests/c/run_adsb_ext.sh KISMET_TREE` | The extension's records, `kismet/adsb_ext_records.h`, with no Kismet build: the heard-via names and bits, the MAC of every address qualifier and TIS-B site, all 2^24 ICAO addresses against those MACs, the uat978 contract's three examples field by field, every field at its edges and of the wrong type, every line of `tests/sdr/uat978_hostile.jsonl` as its comment says, the link of a 1090 MHz DF18 frame and the relayed-position hold; 10,000 valid records changed at random and 5,000 made at random. The other links' parsers: the registration hash, N-number and pairing vectors, the registration index (the ICAO database by registration) and the pairing check with it, the registration map and its order, the copy filter, lowercase-only hex, an HFDL ground station's frequency list, every record of the airband, HFDL, FLARM-band, Aero and Iridium example and hostile files against their `# expect` lines, and 3,200 of their examples changed at random, none of which may keep a field outside its contract; what the kismetdb logs of a `uat978` record (the fields taken, no other) | A C++20 compiler, and a Kismet source tree for its `nlohmann/json.hpp` | 1588 checks, `ALL OK` (2026-12-15, with and without the sanitizers) |
| `sh tests/c/run_radiosonde.sh KISMET_TREE [RECORD_FILE]` | The RADIOSONDE phy's records, `kismet/radiosonde_records.h`: the serial and type rules, the FNV-1a hash and every example MAC, the iMet-4 names (merged, kept apart, the frequency-only key, bad dates, the table's 64), every field's range at both edges, the contract's examples, every line of `tests/sdr/radiosonde_hostile.jsonl` (or `RECORD_FILE`), and 10,000 records changed at random | The same | 4086 checks, `ALL OK` (2026-12-15, with and without the sanitizers) |
| `sh tests/sdr_e2e.sh [IMAGE]` | A real Kismet, in throwaway containers of a Docker image: the replayed records, as the app sends them, through a remote `rtladsb` or `rtl433` source, and what Kismet made of them through its REST API and its log | Docker, curl, and a Python 3.10 or newer with `requirements.txt`; an image built with these changes | 606 checks, `ALL OK`, with `BASELINE_IMAGE` (2026-12-14, the last whole run recorded here, below; use an image without a fake board, such as a plain build, not a demo image); the baseline comparisons `SKIP` without it |

Both unit tests build with `-Wall -Wextra -Werror`, run, then build again with the address and undefined-behaviour sanitizers, where the compiler has them, and run again; `CXX` picks another compiler. Each prints `PASS` or `FAIL` lines, the number of checks and `ALL OK` (exit status 0), or exits with 1. The tree only lends its JSON library: an unpatched Kismet clone does.

### `tools/sdr_replay.py`: the replay tool

It connects to Kismet's remote capture websocket as the app does, as a remote `rtladsb` or `rtl433` source: Kismet's v3 protocol, framed by `esp32c5_kismet/kismet_v3.py`, and the JSON report built as the app's `KismetV3.jsonreport()` builds it. It answers Kismet's open, probe, configure and ping requests as the app's RTL-SDR source does, sends each record as one packet with a JSON block, and the receiver's GPS block when it has one, keeps the source open a while, and closes it. Nothing in it touches a radio.

```bash
python tools/sdr_replay.py --user admin --password PASSWORD --source rtl433 \
    --gps 37.1,-122.2,30 --tag s1,s2 tests/sdr/radiosonde.jsonl
python tools/sdr_replay.py --connect 192.168.1.50:2501 --apikey KEY --source rtladsb \
    --channel 978MHz --tag ex1 tests/sdr/uat978.jsonl
```

| Option | Default | Meaning |
|---|---|---|
| `--connect HOST:PORT` | `127.0.0.1:2501` | Kismet's web port |
| `--ssl`, `--insecure`, `--endpoint PATH` | `ws://`, `/datasource/remote/remotesource.ws` | `wss://`, without checking the certificate, and another websocket path |
| `--user`, `--password` or `--apikey` | `KISMET_USER`, `KISMET_PASSWORD`, `KISMET_APIKEY` | A Kismet login, or an API key with the `datasource` role |
| `--source` | (required) | `rtladsb` or `rtl433` |
| `--serial`, `--name`, `--uuid` | `00000001`, `replay-<source>-<serial>`, the uuid Kismet's own helper gives a dongle of that serial | The source's definition is `<source>-<serial>:name=<name>` |
| `--channel` | `1090MHz` or `433.920000MHz` | The channel the source reports: `978MHz` for UAT, as the app; `404.850000MHz` for its radiosonde preset |
| `--gps LAT,LON[,ALT]` | none | The receiver's GPS block on every record; a record's own `gps` wins |
| `--tag TAG[,TAG...]` | all records | Only the records with one of these tags; repeatable |
| `--interval`, `--repeat`, `--hold`, `--open-timeout` | 0.02 s, 1, 2 s, 20 s | Between records; the whole set again; how long the source stays open after the last; how long to wait for Kismet to open it |
| `--check` | | Only read the files and print how many records they hold |

The record files are JSON Lines: blank lines and lines starting with `#` are comments, and every other line is one object. `{"type": ..., "json": ..., "gps": ..., "ts": ..., "tag": ..., "repeat": ...}` is a record: its JSON block's type, its content (an object or any JSON value, sent compact, or a string sent as it is, to send JSON that does not parse), the receiver's GPS for it (`null` for none), the JSON block's time, a tag for `--tag`, and how many times to send it. `{"sleep": 1.5}` pauses, and `{"flood": {"count": N, "type": ..., "json": TEMPLATE, "set": {FIELD: {"format": "S{:05d}", "start": 0}}}}` sends N records made from a template, with a field numbered in each (`{"start": 1000, "step": 100}` for a number). `-` reads standard input. The exit status is 0 when every record was sent, 1 when Kismet refused or closed the connection or did not open the source in time, and 2 for bad arguments or a bad file; it says each step on standard error, and `sent N records to <definition>` at the end.

The files in `tests/sdr/`:

| File | What it holds |
|---|---|
| `uat978.jsonl` | the uat978 contract's examples and records made from them, tagged by case |
| `uat978_hostile.jsonl` | records that must be refused, or have fields dropped, each with a comment that says what Kismet must do with it |
| `adsb_1090.jsonl` | 1090 MHz Mode S frames with a valid CRC, as the app's ADS-B preset sends them (`{"adsb": "*<hex>;"}`), with the same ICAO addresses as some UAT records |
| `rtladsb_json.jsonl` | `RTLadsb` records with an `icao` field, for the ADSB phy's JSON fix |
| `radiosonde.jsonl` | tagged by case: one record of each sonde type, the contract's examples among them (`s1`), the iMet-4 names (`s2`), a 101-record track (`s3`), types other than `RADIOSONDE` (`s6`), a record after the hostile ones (`s7`), a flood of 2,000 sondes for the device cap (`s8`) and one sonde from two decoders (`s9`). Replay it with `--tag`: the whole file fills the default `radiosonde_max_devices` of 1024, and Kismet refuses every new sonde until it restarts |
| `radiosonde_hostile.jsonl` | the radiosonde records that must be refused, or have fields dropped, with their comments |
| `rtl433.jsonl` | an ordinary rtl_433 sensor and the app's interim RFSENSOR form of a radiosonde, which must stay RFSENSOR's |
| `airband.jsonl`, `hfdl.jsonl`, `flarm.jsonl`, `aero.jsonl`, `iridium.jsonl` | the other links' contracts' examples (`vdl2` and `acars`; `hfdl` and `hfdl_gs`; `adsl`, `ogn` and `flarm`; `satcom`; `satcom`, `iridium_sat` and `iridium_activity`), test identities only, near 0N 0E |
| `airband_hostile.jsonl` ... `iridium_hostile.jsonl` | the records of those contracts that must be refused, or have fields dropped, each with an `# expect` line |
| `aircraft_links.jsonl` | records across the links, tagged by case: a 1090 MHz identification of `f00001`, a VDL2 pair that comes after the registration device (`vdl2f5`, `acars5b`), ACARS through a learned pair (`acars1`), copies on a neighbouring channel in both orders (`copy7a`, `copy7b`, `copy8a`, `copy8b`) and a US address with a registration not its own (`pia`) |

### `tests/sdr_e2e.sh`: the end-to-end test

```bash
sh tests/sdr_e2e.sh esp32c5-kismet:latest                              # Linux
PYTHON=python sh tests/sdr_e2e.sh esp32c5-kismet:latest                # Windows, from Git Bash
BASELINE_IMAGE=esp32c5-kismet:before sh tests/sdr_e2e.sh esp32c5-kismet:latest  # with an image from before
```

Each group of cases gets a new Kismet container of `IMAGE` (default `esp32c5-kismet:latest`), capped in CPU and memory, with no source of its own, a web login, logging off and the group's settings in an override file; its log is checked for a crash or a JSON error, and it is removed after. The groups: `uat`, `uatcap` and `uatorder` for aircraft; `links` (cases L0 to L10) for the other aircraft links and the IRIDIUM phy, `linksdb` (L11), which runs Kismet with a kismetdb log (`SDR_LOG=1`) and reads its `data` table, and `linksexp` (L12), with `adsb_ext_hfdl_link_expiry=5`; and `sonde`, `sondetrack`, `sonderx`, `sondecap`, `sonde2` and `sondeorder` for radiosondes (the two `order` groups run with `override_remote_timestamp=false`, so a record's own time is kept). Their cases, U1 to U10 and S1 to S11, are those [Aircraft and Radiosondes](Aircraft-and-Radiosondes#what-has-been-checked-and-what-has-not) lists. It prints `PASS`, `FAIL` or `SKIP` for each check, and `ALL OK` at the end, with exit status 0 when every check passed, 1 otherwise. A run takes several minutes.

| Variable | Default | Meaning |
|---|---|---|
| `PYTHON` | `python3` | The Python that replays the records and reads Kismet's JSON (`python` on Windows) |
| `SDR_PORT` | `2597` | The host port, on 127.0.0.1, that each container's 2501 is published on |
| `SDR_NAME` | `esp32c5-sdr` | The containers' names, `<SDR_NAME>-<group>` |
| `SDR_CPUS`, `SDR_MEMORY` | `2`, `4g` | Each container's caps |
| `BASELINE_IMAGE` | none | An image of this project built from the files before these changes: the cases that check that something stayed as it was (1090 MHz aircraft, the JSON fix's bug, RFSENSOR) compare against it; unset, those comparisons are skipped |
| `SDR_GROUPS` | all | The groups to run, separated by spaces or commas |
| `SDR_KISMET` | none | `HOST:PORT` of a Kismet that runs already, with the login below: no container is started, and only `uat` and `sonde`, which need no settings of their own, run; the rest are skipped |
| `SDR_USER`, `SDR_PASSWORD` | `sdr`, `sdr-e2e` | The web login |

`SDR_KISMET` is how the changes were first tried on `kismet-2026-10-R1`, before the project moved to it: 364 checks passed there, and 3 were skipped, those that read the Kismet log or compare with the baseline. Since the move, R1 is the Kismet the suite's own container runs.

**The other aircraft links**, 2026-12-14, on images built from `docker/Dockerfile` (R1) with them: the whole suite gave 588 `PASS` and 1 `FAIL`, U6's comparison with a baseline image of the earlier Kismet commit (`cfe427074`), whose ADSB phy places aircraft otherwise. The `uat` and `sonde` groups again with an R1 image without the extension as `BASELINE_IMAGE`: 382 `PASS`, `ALL OK`. The `links` and `linksdb` groups alone: 118 `PASS`, `ALL OK`; the kismetdb had 215 data rows, one per record replayed, 105 of them refused records logged as `{"refused": ...}`, and none with any of the denied markers. After the review fixes of the same day (a withheld registration/address pair kept out of the kismetdb, the ICAO database read by registration for the pairing check, the HFDL link-id expiry, lowercase-only hex), on images rebuilt from `docker/Dockerfile`: the whole suite with an R1 image without the extension as `BASELINE_IMAGE` gave 606 `PASS`, `ALL OK`, of them 135 in `links`, `linksdb` and `linksexp`; the kismetdb had 217 data rows (the L5 pair's two records added), 105 refused, none with denied content, none with the withheld pair, and 6 VDL2 rows with a pair that passed. The `linksexp` case L12 failed, as it should, when Kismet overrode the records' times (`override_remote_timestamp` left at its default), and passed with them kept.

**Run on R1**, 2026-11-29, against the images the project's `docker/Dockerfile` builds from R1: 459 checks passed, 2 `SKIP` (the baseline comparisons, no `BASELINE_IMAGE`).

**Earlier runs, on the commit the project built before R1 (`cfe427074`)**, on 2026-11-24 and again on 2026-11-28 with the same counts, after the ITS-G5 changes of those days were merged, on a Windows 11 PC with Docker Desktop, from Git Bash, against an amd64 image of the project's Kismet commit built with these changes (by a Dockerfile of the tests' own, not `docker/Dockerfile`): 428 checks passed with `BASELINE_IMAGE` set to an image from just before them, and 416, with 2 `SKIP`, the baseline comparisons, without. On 2026-11-28, after the out-of-order cases U10 and S10 were added, the suite had 461 checks: 460 passed and the one failure was a baseline comparison against a demo image, whose fake board adds Wi-Fi devices; the radiosonde groups re-run against a plain baseline image passed (189), as did the two new groups (33). Later that day case S11 (track points `radiosonde_track_interval` apart) was added to the `sondeorder` group, which was re-run on its own: all its checks passed, the 5 of S11 among them, and the 3 track checks of S11 failed against a Kismet changed to keep the points 1,000 times further apart. The whole suite, then of 466 checks, was re-run on 2026-11-28: 466 passed with `BASELINE_IMAGE` set to a plain image without these changes, and 454, with 2 `SKIP`, without. The unit tests ran in the image's build stage, Debian 13 with g++ 14.

**Which tests to run for a change** to these files:

| You changed | Run |
|---|---|
| `kismet/adsb_ext_records.h` | `run_adsb_ext.sh`, then as for the extension, below |
| `kismet/radiosonde_records.h` | `run_radiosonde.sh`, then as for the phy, below |
| `kismet/phy_adsb_ext.h`, `kismet/phy_adsb_ext.cc`, `kismet/http_data/js/kismet.ui.adsb_ext.js` | Rebuild Kismet with the script (the extension, `phy_adsb.cc`, `datasource_rtladsb.cc` and `kismet_server.cc` compile again, and `kismet` is linked), then `sdr_e2e.sh` with `BASELINE_IMAGE`. The web UI module has no test but a syntax check (`node --check`) and a check that Kismet serves it |
| `kismet/phy_iridium.h`, `kismet/phy_iridium.cc`, `kismet/http_data/js/kismet.ui.iridium.js` | Rebuild Kismet with the script (the phy and `kismet_server.cc`), then `sdr_e2e.sh` with `SDR_GROUPS="links linksdb linksexp"` |
| `kismet/phy_radiosonde.h`, `kismet/phy_radiosonde.cc`, `kismet/http_data/js/kismet.ui.radiosonde.js` | Rebuild Kismet with the script (the phy and `kismet_server.cc`), then `sdr_e2e.sh` with `BASELINE_IMAGE`, which checks RFSENSOR against it; the web UI module as above |
| `tools/sdr_replay.py`, `tests/sdr/*.jsonl` | `sdr_e2e.sh`; for the hostile files, the unit test that reads them too |

CI runs the two unit tests, `run_adsb_ext.sh` and `run_radiosonde.sh`, in the Docker workflow's `decoder` job, against Kismet's `nlohmann/` directory checked out at `kismet-2026-10-R1`; it does not run `sdr_e2e.sh`. A Kismet tree that was built before the script added these files needs `configure` again, or `./config.status Makefile`, before `make`, as [Aircraft and Radiosondes](Aircraft-and-Radiosondes#what-you-need) says.

## The Android app's tests

The Android app ([Android App](Android-App)) has two suites of its own. Neither needs a phone, a dongle or a board.

- **The native tests**, `android/native/test/run-native-tests.sh`. They build the app's decoders and its dongle code for the PC from the same pinned sources as the APK's, and run them on recordings and packet fixtures: UAT on dump978's sample frames, the FLARM band on `android/native/test/flarm-packets.txt`, the I/Q writer over a simulated dongle (HF direct sampling on an R820T and not on a Blog V4 or V4 Lite among it), the radiosonde front end on the RS repository's recordings, dumpvdl2 and acarsdec on their own test recordings, dumphfdl and iridium-sniffer with the app's options, and kr-aero on JAERO's Aero-H recording; each decoder's records held to their contract, partly under the address and undefined-behaviour sanitizers. Run `sh android/native/fetch-sources.sh` first, which fetches the pinned sources into `android/native/third_party/`. They need a C compiler and python3; kr-aero's part needs a C++ compiler, the airband, HFDL and Iridium parts CMake (the system's, or the Android SDK's), and JAERO's 600 bps recording ffmpeg, and each is skipped without it. The UAT demodulator's tests on I/Q need a UAT signal synthesiser, which the repository does not have, and are skipped. Each check prints `PASS: ...` or `FAIL: ...`; the last line is `all native tests passed`, or the number that failed and exit status 1. The script's header lists every part, and the variables that add local recordings.
- **The JVM unit tests**, JUnit, in `android/app/src/test/`: the adapters on the decoders' real lines and on hostile ones, the contracts, the board link against a simulated board, the Kismet protocol byte for byte against the Python helper's, and end-to-end runs through the app's code on the PC builds the native tests leave in `android/native/build/host/`. Gradle runs them as `./gradlew testDebugUnitTest` in `android/`; `build.sh` runs it after `android/native/build-native.sh` and the native tests.

`android/build-env/build.sh` runs both, the native tests first, then builds the APK ([Android App](Android-App#building-the-app)); `KR_NATIVE_TESTS=0` skips the native tests. CI runs them for pushes to `main` and pull requests that change `android/`, `firmware/` or `tests/sdr/`, and for version tags ([The Android app](#the-android-app) under CI). The counts of their last CI run are under [Last recorded runs](#last-recorded-runs).

## Test-signal generators

`tools/rf-testgen/` holds the generators of the files that [Guide: Cabled RF Test](Guide-Cabled-RF-Test) plays through a HackRF: an IEEE 802.11p IQ generator, `its11p/`, and an IEEE 802.11bd (NGV) generator with a reference receiver, `ngv/`, in Python 3 with numpy. They only write files; nothing in them transmits. Their IQ files, 11.4 GB and 18 GB (4.2 GB and about 6 GB without the `.c16` copies, `--no-c16`), go to a folder outside the repository given with `--out`; `make_test_files.py --msps 12.5` and `make_outputs.py --fs 12.5e6` write 12.5 MS/s sets for a host that cannot feed a HackRF 40 MB/s; `tools/rf-testgen/README.md` is the index. `vectors/` keeps the small NGV pcaps and JSON whose values `tests/c/test_its_decode.c`, `tools/fake_board.py` and `kismet_e2e.sh` carry, and which `run_its.sh` replays when given them, and the 802.11p scenario that the guide's `compare_capture.py` checks a capture against.

| Suite | Run, from the repository root | Needs | Last run |
|---|---|---|---|
| The fixtures | `python tools/rf-testgen/test_vectors.py`: everything in `vectors/` regenerated in a temporary folder and compared byte for byte, the JSON's line ends aside; off the reference platform (Windows with numpy 2.5.4) the octets after the first 7 of `ngv_as_11p.pcap`'s frames, the model receiver's reading of NGV symbols, may differ, and a `WARN` line says so; on it, any difference fails | Python, numpy | 9 `PASS`, `ALL OK`, on Windows 11 with Python 3.13.2 and numpy 2.5.4, every file byte for byte; in a Linux container with Python 3.12.16 and numpy 2.5.5, 8 `PASS` and 1 `WARN`, `ALL OK, 1 WARN`: 10 of the 16 frames of `ngv_as_11p.pcap` differed after their first 7 octets |
| The NGV tests | `cd tools/rf-testgen/ngv && python tests/run_tests.py`, with `NGV_OUT` set to the `make_outputs.py --out` folder and `NGV_TAVILDAR_H` to a copy of tavildar/LDPC's `WiFiLDPC.h` (its `README.md`, section 5); without them the tests that need them are skipped. The check of the generated files against the MD5 table of its `README.md` is exact only on the reference platform, Windows with numpy 2.5.4; elsewhere it checks the files whose bytes depend on floating point by size | Python, numpy | 97 tests, 5178 cases, all passed, in 131 s, on the same Windows PC; without the two variables 97 tests, 4972 cases passed and 9 tests skipped. In the Linux container, 4972 cases without the variables and 4984 with `NGV_TAVILDAR_H` only, all passed |
| The 802.11p self-checks | `RFTEST_WORK=D:/rf-test/work sh tools/rf-testgen/its11p/check/run_all.sh fetch`, then `check1`: the IEEE 802.11 worked OFDM example, the input parsing (with `compare_capture.py`'s handling of records with a bad FCS) and the 12.5 MS/s resampling (`its11p/check/test_rates.py`). `fetch` downloads the public reference data, gr-ieee802-11's `wifi_phy_hier.grc` among it, and checks each download's MD5. `conda` once, then `check2`: gr-ieee802-11 as an independent receiver and transmitter. With `RFTEST_OUT` set to the folder of the generated files, `delivered`: their int8 spectrum floor and a gr-ieee802-11 re-decode | Python, numpy, curl and a POSIX shell; Docker for `conda`, `check2` and `delivered`, which run GNU Radio in capped throw-away containers; `fetch` and `check1` need no Docker | `check1`: 56 of 56 checks, the input parsing 13 `OK`, `ALL OK`, and `test_rates.py` 16 of 16, on Windows and in the Linux container. Every step exits with a non-zero status when a check in it fails. `check2`: 16,221 of 18,240 burst decodes over four runs, every one byte-exact and none wrong (gr-ieee802-11's misses vary from run to run: 16,228 in the run before); the 29 bursts never decoded in a stream all decoded alone; all 810 bursts the same as gr-ieee802-11's transmitter's (correlation 1.000000000). `delivered`: 1172, 1155 and 1200 of 1200 frames and 1 of 1, byte-exact, as before. Host side on Windows, GNU Radio 3.10.12 in the containers |

`RFTEST_WORK` is a work folder outside the repository: the downloads, about 2.4 GB of intermediate files and the logs go there. CI runs none of these suites.

## The fake board

`tools/fake_board.py` makes a pseudo-terminal that speaks the firmware's line protocol and streams made-up traffic that depends on the channel it is tuned to. The end-to-end tests, the Docker demo image and [Try It Without Hardware](Try-It-Without-Hardware) all use it instead of a board. It needs only Python's standard library, and it runs on POSIX systems only: Linux, WSL2.

```bash
python3 tools/fake_board.py /tmp/esp32c5-fake
```

It puts a link to a new `/dev/pts/N` at the path you give, starts in Wi-Fi mode and prints what it does on its standard output:

```text
[fake] booted in wifi mode on /tmp/esp32c5-fake -> /dev/pts/3
```

In a second terminal, give it to Kismet as a source. `/tmp/esp32c5-fake` is the path from the first command:

```bash
kismet -c esp32c5:device=/tmp/esp32c5-fake
```

The C helper also accepts the pseudo-terminal by name, for example `esp32c5-pts/3`.

Run the fake board as the same user as Kismet, or as the helper that opens it: the pseudo-terminal belongs to whoever starts the fake board (mode 0620), and `kismet_cap_esp32c5` drops every capability, root's power to open other users' files included. For a Kismet started with `sudo`, start the fake board with `sudo` too.

### Options

```text
python3 tools/fake_board.py PATH [MODE] [--garble N] [--inject N] [--restart-every N] [--vanish] [--old-firmware] [--lacks RADIO] [--firmware-clock] [--remote-id] [--silent]
```

| Option | What it does |
|---|---|
| `PATH` | Where the port appears. It is a symbolic link to the pseudo-terminal. |
| `MODE` | The radio it boots with: `WIFI` (the default), `802154` (also `ZIGBEE`, `THREAD`), `BLE` (also `BT`, `BLUETOOTH`) or `ITS` (also `V2X`, `ITSG5`, `80211P`) |
| `--garble N` | Every Nth record gets a header no stream can contain, so the helper has to resynchronise |
| `--inject N` | Every Nth record is a frame whose payload holds the whole restart signature, `<<START>>` and a PCAP header, as anyone on the air could send |
| `--restart-every N` | Every Nth record the board restarts its stream in place, as after a reset that keeps the port: alternately right after a record and after a record cut short |
| `--vanish` | On a radio change the port goes away for 2 s and comes back as a new pseudo-terminal behind the same path. Without it the port stays open through the reboot, as it did on the real boards. |
| `--old-firmware` | BTLE records the way older firmware sends them: no CRC flags, CRC zeroed |
| `--lacks RADIO` | Firmware without that radio, `BLE`, `802154` or `ITS` (or their other names): `BLE` and `802154` as the sibling project's 1.0.0 and 1.1.0 are, `ITS` as firmware from before ITS-G5 mode, or an ESP32-S3, is. `MODE` for it is ignored, and `START` is answered in the link type of the radio the board is on. `--lacks NGV` is firmware from before the NGV detector: `START`'s `NGV=` is ignored and the marker has no answer. A radio and `NGV` may both be given |
| `--firmware-clock` | Records stamped as the firmware stamps them: by its own clock from boot, plus the difference to the time the last `START` with a time gave, taken when its line was read. A `START` without a time keeps that difference; a reboot starts again from 0 |
| `--remote-id` | Also a drone sending Remote ID (Open Drone ID, ASTM F3411) as fixed test bytes: a Basic ID message (serial `ESP32C5FAKERID000001`, a multirotor) and a Location message at the neutral test position 0.5, 0.5, 120 m. Every other record on Wi-Fi channel 6 is its beacon from `02:e5:c5:00:00:d1`, with both messages in the ASTM vendor element (OUI `FA:0B:BC`, type `0x0D`); in BTLE every other record is a legacy advertisement from `d1:00:00:c5:e5:5a` (the bytes `5a e5 c5 00 00 d1`, sent least significant first), service data of UUID `0xFFFA`, the two messages in turn. For `tests/rid_e2e.sh` |
| `--silent` | Says nothing at all and ignores what it is sent, as a board with other firmware, or stuck in its ROM download mode, does |

The Nth record is counted from the last `START` the fake answered, so each of these lands in a stream a helper asked for and is reading.

### What it sends

| Radio | Traffic | What Kismet shows |
|---|---|---|
| Wi-Fi | Beacons from three access points: `ESP32C5-FAKE-24` on channel 6, `ESP32C5-FAKE-5LOW` on 36, `ESP32C5-FAKE-5HIGH` on 149 | The three access points, once hopping reaches their channels |
| 802.15.4 | Data frames to broadcast from node `0x1001` on channel 15 and node `0x2501` on channel 25 | Devices `10:01`, `25:01` and `FF:FF` |
| BTLE | Advertisements from `C6:00:00:C5:E5:5A`, named `ESP32C5-FAKE` | The advertiser `ESP32C5-FAKE` |
| ITS-G5 | On channel 180: CAMs and DENMs from `02:1A:2B:3C:4D:5E`, signed CAMs from `FE:38:4C:E0:B8:90`, with Duration/ID 2 as an 802.11bd station sends them, and frames that are no GeoNetworking from `02:E5:C5:00:00:B4`. On 176: CAMs from `02:E5:C5:00:00:B0`. Each as the firmware sends it: link type 147, radiotap at 5000 + 5 × channel MHz with the half-rate flag, no FCS, and every frame with a sequence number of its own | The first two as ITSG5 devices (and Wi-Fi devices too, by default); the third as a Wi-Fi device only; the fourth once the source is on 176. [ITS-G5 Capture](ITS-G5-Capture#the-fake-board) has their fields |

It sends about 100 records a second while tuned to a channel with traffic, and nothing on other channels.

**With the NGV detector.** A `START` with `NGV=CAND` or `NGV=ALL`, in ITS-G5 mode, gets the answer the firmware gives, and the fake then also "hears" what an 802.11p receiver makes of 802.11bd packets: for every ten frames on 180, one of the 14 test vectors on 5900 MHz, as a frame with a bad FCS whose first 7 octets are those of the project's NGV generator, and four frames with errors that are none (a candidate that does not match, one at 6 Mb/s, a metadata-only one and one of 3 octets); on 182, the two test vectors on 5910 MHz. It passes them on as the firmware's rules say, rate-limited, in the firmware's record layouts, with its counters record first after the marker and every 5 s. A reception that ended early, its `dump_len` short of `sig_len` (`NgvHeard(dump_len=...)`; the fake board makes none by default), is cut to `dump_len` octets, as the firmware cuts it. `write_ngv_pcap(path)` in the same file writes the 16 test vectors and the four frames that are none as a pcap that Kismet replays.

### How it differs from a real board

- **A radio change reboots it in 0.53 s**, the time measured on the real board from `MODE` to the boot marker. Anything sent during the reboot is lost, and the fake logs it as `[fake] rebooting, lost: <line>`. The end-to-end tests use that line to check that no `START` is lost.
- **It remembers its radio only while it runs.** Each start boots in the `MODE` on its command line.
- **It reads command words in any case.** The firmware's are case-sensitive: it refuses `start`.
- **It ignores `TXTEST`** and any command it does not know, and it has no UART log and no drop counters.
- **It refuses `CHANNELS 0` and `CHANNELS AUTO`**, which make the firmware go back to its built-in list, and in 802.15.4 it starts locked on channel 15, where the firmware hops 11 to 26. Under Kismet neither matters: the helpers always send a channel.
- **Its timestamps are wall-clock time** whatever `START` says, unless `--firmware-clock` makes it keep time as the firmware does. The end-to-end tests use that option in their clock-step case only, and the fake boards inside `test_board.py`, `test_kismet_v3.py` and `tests/c/test_parser.c` keep time as the firmware does too.
- **It prints `ESP-ROM:esp32c5-fake` before its first boot marker**, so the helpers' handling of boot text gets exercised.
- **It logs every `CHANNELS` it takes**, the one channel it is locked on already included, which the firmware passes over without a word. So the tests can count what a helper sent: in ITS-G5 mode, `CHANNELS 180` once, with `START`.
- **Its ITS-G5 frames are test vectors**: the three that the project author's ESP32-C5 ITS-G5 receiver tests its parser with (the signed CAM among them is a test fixture of the vanetza ITS stack), and frames built from them. The DENM differs from its vector in one field: the speed in its GeoNetworking position vector, 0 there, is the CAM's 13.89 m/s, so that the car does not show 50 and 0 km/h by turns. The signed CAM differs from its vector in its Duration/ID, 2 where the vector has 0, so that its station stands for an 802.11bd one. Nothing was recorded off the air.
- **Its NGV frames are made up past their first 7 octets**, which come from the project's NGV generator; it has no rx_ctrl of a real radio, only one laid out as the ESP32-C5's.

## The Kismet end-to-end tests

Both scripts start their own Kismet with a login in a temporary `--homedir` and logging off, feed it from the fake board, and check what Kismet reports through its REST API. Some ITS-G5 cases of `kismet_e2e.sh` log a kismetdb into the temporary directory, and check what it holds too.

```mermaid
flowchart LR
    F["tools/fake_board.py<br/>pseudo-terminal"] -->|"line protocol,<br/>PCAP stream"| C["kismet_cap_esp32c5<br/>(kismet_e2e.sh)"]
    F -->|"line protocol,<br/>PCAP stream"| P["python -m esp32c5_kismet.remote<br/>(remote_e2e.sh)"]
    C -->|"IPC: packets"| K["Kismet<br/>temporary --homedir, --no-logging"]
    K -.->|"starts"| C
    P -->|"websocket or --tcp"| K
    T["the test script"] -->|"REST: sources, devices"| K
```

- Both need a Kismet built with the esp32c5 source and installed, with `kismet_cap_esp32c5` next to `kismet`. Kismet starts helpers only from the bin directory it was configured with (`--prefix` or `--bindir`), not from the directory the `kismet` binary runs from. Point `KISMET` at an installed `kismet`: one left in the source tree runs whatever `kismet_cap_esp32c5` is installed under its prefix.
- Both print a `== <case>` heading, a few lines of what Kismet reported, `PASS` or `FAIL` for each check, and `ALL OK` at the end.
- On a failure they exit with status 1, keep their logs in a temporary directory and print where it is (`--- logs kept in <dir>`).
- Each case runs for 15 to 40 seconds, so a full run takes several minutes.

### `tests/kismet_e2e.sh`: the C helper

```bash
KISMET=~/kismet-install/bin/kismet sh tests/kismet_e2e.sh
```

Without `KISMET` it runs the `kismet` on the `PATH`. It starts Kismet on port 2501, so stop any other Kismet first. It needs python3 and curl, but no Python packages, and `openssl` to make certificates for the TLS cases, which print `SKIP` without it. The remote cases run the `kismet_cap_esp32c5` next to `KISMET`, or the one `HELPER` names, and reach Kismet through a relay of the script's own that logs the head of every request. Every Kismet it starts has the login `e2e`, with a password that holds '&', a space and `%41`. The cases:

1. Wi-Fi on 2.4 and 5 GHz with Kismet hopping, and a damaged record every 50.
2. Frames whose payload holds the whole restart signature.
3. A board that restarts its stream in place every 40 records.
4. 802.15.4 as `esp32c5zigbee-<port>`, with the board booting in Wi-Fi and rebooting, its port staying open.
5. 802.15.4 with `--vanish`: the port goes away in the reboot and comes back as another.
6. Wi-Fi locked with `channel=36,channel_hop=false`, and a second source on the same board, which must be refused as in use.
7. BTLE, set to channel 38 and shown as 37, then set to 40, which the helper refuses while the source goes on capturing.
8. BTLE from older firmware, which the helper fixes up.
9. BTLE on firmware without it (`--lacks BLE`): one `lost sync` per attempt, never "capturing", and the helper's 15 s reason in Kismet's log.
10. ITS-G5 as `esp32c5its-<port>`, with the board booting in Wi-Fi and rebooting in place: Kismet offered channel 180 alone; the board tuned only to 180, told it with `START` and not again for Kismet's hops; the two stations on 180 ITSG5 devices by their MAC, at 5900000 kHz; the frame that is no GeoNetworking left to dot11, and dot11 keeping its own device of each station (`itsg5_hide_dot11` is off); nothing from 176. Then what the phy records of each station: the car station 1234567, a `V2X Vehicle` named `passengerCar 0012D687`, its CAMs and DENMs counted, none secured or forwarded, at the position, heading and speed it reports, its DENM's cause 94 (`stationaryVehicle`) and sub-cause 0; and the signed CAMs' station 0x4CE0B890, `passengerCar 4CE0B890`, every CAM secured, ITS-AID 36, signed with a certificate (digest `127cff384ce0b890`), at its CAM's position, speed and heading. And the fields the V2X tab shows: the car 4.5 m long and 1.8 m wide, role `default`, its last GeoNetworking header SHB or GBC, moving, on channel 180; the signed CAMs' station 4.2 m by 1.8 m, its last header SHB, moving, on channel 180.
11. ITS-G5 with `channels="176,180"` (and `mode=v2x`): the UUID's mode digit 4, Kismet hopping the two, the vehicle on 176 seen with the stations on 180; then a set to 184 taken, the source staying there, and one to 36 refused with Kismet logging why.
12. ITS-G5 with `channel=176`: offered 176 alone, so the board is told 176 and never 180, and nothing from 180 is seen.
13. ITS-G5 with `itsg5_log_data=false`, logged to a kismetdb in the test's directory: Kismet saying the packets get no ITSG5 data record, the two stations on 180 ITSG5 devices all the same, no `ITSG5` row in the `data` table, and the stations' packets logged all the same.
14. ITS-G5 with `dot11_ap_only_survey=true`, logged to a kismetdb: Kismet saying the frames are taken from dot11, as with `itsg5_hide_dot11=true`; the two stations on 180 ITSG5 devices, and dot11 with no device of them; their packets logged as `ITSG5`, with an `ITSG5` data row for each; the car's CAMs and DENMs giving it the same speed, 13.89 m/s, in their GeoNetworking headers; and the `ITSG5` rows with the right station IDs, the DENM's cause 94 and sub-cause 0, and the signed CAM's ITS-AID 36.
15. ITS-G5 with `itsg5_hide_dot11=true`, logged to a kismetdb: Kismet saying the frames are taken from dot11; the two stations on 180 ITSG5 devices only, with no dot11 device of them; the frame that is no GeoNetworking dot11's still; and in the kismetdb the stations' packets all `ITSG5`, none `IEEE802.11`, each from its station to the broadcast address, the frame's receiver.
16. ITS-G5 replayed from a pcap at full speed (`realtime=false`) on 8 packet threads: 40 stations of 300 packets each, whose older packets Kismet often finishes after their newest. Each station's packets are by turns a CAM, a CAM without a fix (a speed and an altitude but no position) and a GeoNetworking packet with no CAM (a position and a speed but no altitude), each with values of its own. Every station's last message, position, altitude, speed and heading must be from the newest packet that gave them, as its `last_time` is the newest packet's.
17. ITS-G5 replayed from a pcap built from the fake board's frames: the car's CAM; then its own DENM again as a forwarder sends it (remaining hop limit 9 of 10, its own MAC in the source position vector) from another position; then a DENM of another station that the car forwards (the same hop limit, a source position vector with that station's MAC, position and station ID): both packets are counted as forwarded, the car's position is its own repeated DENM's and not the other station's, its station ID and type stay its own CAM's, and no device is made for the station that first sent it. A roadside unit whose CAM says station type 15 while its GeoNetworking address says 5: a `V2X RSU`, `roadSideUnit 0E5C50F1`. A vehicle's CAM with heading 90, then a GeoNetworking packet with no CAM from another position and a heading that is none (3601): the position is the newer packet's, the heading the CAM's, and marked not known. A roadside unit that sends no CAM, only a DENM whose GeoNetworking address says station type 15 and whose common header says it is not moving: a `V2X RSU`, `roadSideUnit 0E5C50F3`, not mobile, one DENM and no CAM. And every station on channel 180, from its frequency, as a pcap gives no channel.
18. The pcap of case 17 and a copy of it replayed at once by two `type=pcapfile` sources, the second added through `add_source.cmd`: Kismet takes the second copy of each frame as a duplicate of the first, so each station's whole ITSG5 record, its packet count included, is the one a single source gave in case 17, and its device is seen by both sources.
19. A station's packet stream, `/devices/pcap/by-key/<key>/packets.pcapng`, with the fake board in ITS-G5 mode: for 8 s, the streams of the car's IEEE802.11 device and of its ITSG5 device both carry its GeoNetworking frames. The case then stops the board, checks that Kismet still runs, and kills Kismet with `SIGKILL`, the streams still open: Kismet `cfe427074` could crash when a stream's client went, or when it was stopped with one open (an upstream bug); `kismet-2026-10-R1`, which the project builds now, has the fix (98febef7, 0d58a114).
20. ITS-G5 on firmware without it (`--lacks ITS`): Wi-Fi's link type refused, said once per attempt with what the board lacks, never "capturing", the helper's 15 s reason saying the board answers in Wi-Fi's link type, and no Wi-Fi frame passed for ITS-G5.
21. ITS-G5 with `ngv=on`, the NGV detector: `NGV=CAND` in `START` and in the board's answer; `capturing (its, NGV detector on)` and the counters message in Kismet's messages; one NGV activity record, the source's on 5900000 kHz (channel 180), with NGV PPDUs matched, all strict, every frame with a bad FCS a candidate, the one that is none not matched; the last NGV-SIG one of the test vectors'; no device from a frame with a bad FCS, the ITSG5 and IEEE802.11 devices those of case 10; the station sending Duration/ID 2 a Release 2 one and the one sending 0 not; one `NGVACTIVITY` alert; and `ITSG5NGV` rows in a kismetdb.
22. ITS-G5 with `ngv=all`: the metadata-only and 3-octet frames counted short, the 6 Mb/s one at another rate, NGV PPDUs matched, and every frame with a bad FCS counted once.
23. ITS-G5 with `ngv=off`, the default: no `NGV=` in `START` and a plain answer, nothing said of the detector, `[]` from `/phy/ITSG5/ngv_activity.json`, and the Duration/ID 2 station a Release 2 one all the same.
24. `ngv=on` on firmware without the detector (`--lacks NGV`): the message said once, the capture going on, the stations there, and no NGV activity.
25. `ngv=` wrong in itself, `ngv=maybe` and `ngv=on` with `mode=wifi`: each refused with its reason shown in Kismet, and the board never asked to start.
26. A pcap of the 16 NGV test vectors and the four frames that are none, written by `fake_board.write_ngv_pcap()`, with one of them on 5180 MHz, and two more on 5900 MHz, a test vector with a bit of its 7th octet changed and an NGV ranging NDP, replayed: every count exact on 5900 and 5910 MHz, the changed vector a match but not a strict one, the NDP counted in `ndp_matches` and none in `cut_matches`, no record for 5180 MHz, which is no ITS-G5 frequency, no device, and an alert for each frequency.
27. The pcap of case 26 replayed with `itsg5_ngv_detect=false`: Kismet saying `Frames with a bad FCS are not looked at for 802.11bd (NGV) PPDUs (itsg5_ngv_detect)`, `[]` from `/phy/ITSG5/ngv_activity.json`, no `NGVACTIVITY` alert and no device.
28. The same pcap with `itsg5_ngv_alert=false`: every NGV activity count as with the alert on, on 5900 and 5910 MHz, and no `NGVACTIVITY` alert.
29. The pcap of case 26 replayed with `itsg5_log_data=false`, logged to a kismetdb: every NGV activity count as with the data rows logged, and no `ITSG5NGV` row in the kismetdb, as `itsg5_log_data` decides those rows too.
30. The `NGVACTIVITY` alert under Kismet's rate limit, `alert=NGVACTIVITY,10/min,1/sec`: the pcap of case 26, without its two frames more, replayed, one alert for the two frequencies at first; then the source closed and opened again, the pcap replayed again, 28 and 4 matches, and the alert held back raised at a later match, one for each frequency.
31. EPD frames replayed from a pcap, from a station sending Duration/ID 0 and one sending 2: both counted as EPD, the first not a Release 2 station and the second one, by the Duration/ID rule alone. A third station sends Duration/ID 0 to the broadcast address and 2 to a single station: its individually addressed frames are no sign and are not counted, and it is not a Release 2 station. A fourth sends group-addressed frames with Duration/ID 2 in LLC/SNAP framing: none counted as EPD, and it is a Release 2 station.
32. ITS-G5 frames and NGV PPDUs replayed from a pcap on 8 packet threads, each station's newest frame first and its oldest last: every station's last Duration/ID is its newest frame's and its first NGV sign its oldest frame's time; on 5900 MHz the last NGV-SIG is the newest PPDU's and the first match time the oldest's; and the signed-CAM station's signer, signer ID and ITS-AID are its newest packet's, a digest and ITS-AID 37.
33. NGV PPDUs that the board cut short, a reception that ended early, replayed from a pcap: the 16 test vectors cut to 20 or 7 octets, with their original length kept: every one matched, strictly, by its original length, on 5900 and 5910 MHz, and counted in `cut_matches`; the last NGV-SIG one of the test vectors', with its own LENGTH.
34. This machine's clock set while a board captures, on a clock of Kismet's own: the fake board with `--firmware-clock`, and Kismet and its helper under an `LD_PRELOAD` shim, built in the case with `cc`, that adds the seconds in a shared file to their `CLOCK_REALTIME`, so that the machine's clock is never touched. Steps of +8 s, then -3600 s: each said once in Kismet's messages, to within 0.05 s; one `START` for it all; and the kismetdb's packet times following each step, within 1 s. +8 s and no more, because the capture framework ends a source that has had no PING for 15 s by the wall clock. Without a C compiler the case prints `SKIP`.
35. Remote capture over the websocket (`--connect`, with retry, started as `nohup` starts it): the login in an `Authorization` header and nowhere in the request line, the port in the `Host` and `Origin` headers, the first packet within 3 s and more every second after, no empty `INFO: ` line after a channel set, no libwebsockets notices, a second remote helper for the same board refused, `close_source.cmd` followed by a reconnect, and `kill -TERM` ending the capture process with the helper.
36. An API key, which must go in Kismet's session cookie and not in the request line. The script prints only the key's length, `a datasource key from Kismet (<n> characters)`, so the key stays out of saved test logs.
37. A login, and then an API key, too long for the request's headers: each refused with a reason, nothing sent.
38. A websocket answered with a redirect, eight ways: to another host, to another port, to `https://`, to a path on the same server, with no `Location`, echoing the request's query with the login in it, with control bytes in the `Location`, and over TLS. In each, the helper must make exactly one request and nothing may connect to where the redirect points; the helper must say so with the status and where it pointed, without the query and with control bytes percent-encoded, and end.
39. Remote capture over TLS, through a relay of the script's own, with `--ssl-certificate` and no `--ssl`: the helper must speak TLS, check the relay's certificate against that CA, and capture, with the bare host as TLS's server name, the port in `Host` and `Origin`, and the login in the Basic header.
40. No libwebsockets `rejecting message on queue depth` warnings from a helper in a network namespace of its own with 200 routes. This needs `unshare` and `ip`, and root or user namespaces; the case prints `SKIP` without them.
41. A bare `esp32c5` with no board plugged in. Kismet has to hand it to the helper and keep retrying, instead of giving up with `Unable to find driver`. This case is skipped when an Espressif USB-Serial-JTAG device (USB ID 303a:1001) is plugged in.

Cases 10 to 33 need a Kismet built with the current `add-to-kismet.sh`: all of them but 25 and 33 for its ITSG5 phy, and 21 to 32 for this version of the phy, with its NGV detector. The counts of the last runs, and how soon the first packet came in case 34, are under [Last recorded runs](#last-recorded-runs).

**Kismet's probe, and a Kismet that dies during a case.** Every source the script gives Kismet has its type, `type=esp32c5` (`type=pcapfile` for the replays of cases 16 to 18 and 26 to 33), but case 41's: that case is there to test the probe. The remote cases give Kismet no source of its own. A definition without a type is probed, and at `cfe427074` (and on plain R1 without `kismet/patches/`; patch 0004 fixes it) the probe now and then crashes Kismet as it starts, about once in 15 to 120 starts in these tests ([Source Definitions](Source-Definitions#probing-and-when-to-add-typeesp32c5)). So case 41 can still fail now and then for that reason alone. A Kismet that ends during a case, for whatever reason, fails the run (case 19 kills its own Kismet only after checking that it still runs), and the script says how it ended, with the last five lines of its log:

```text
   Kismet is no longer running: killed by signal 11 (SIGSEGV). The end of its log:
     ...
     INFO: Found type 'esp32c5' for 'esp32c5:name=fake-noboard'
     FATAL: Remote side closed read pipe
FAIL Kismet ran through the noboard case
```

The rest of that case's checks then fail too, most with `no JSON from Kismet in ...`. It is the probe's crash when the case is `noboard` (case 41), the signal is 11, and the kept `kismet-noboard.log` has `Probing interface 'esp32c5' to find datasource type`, a few lines later `Found type 'esp32c5' for ...`, and at its end the helper's `FATAL: Remote side closed read pipe`. Run the script again. Any other case, or another signal, is something else: signal 6 (SIGABRT), for example, is Kismet ending itself on an error, after a backtrace in its log. While Kismet runs, the check prints nothing, so it adds no `PASS` line to a clean run. `remote_e2e.sh` adds one local source through Kismet's REST API, in case 10; it now has `type=esp32c5`, so the probe is not run there either.

### `tests/remote_e2e.sh`: the Python remote helper

```bash
KISMET=~/kismet-install/bin/kismet PYTHON="$PWD/.venv/bin/python" sh tests/remote_e2e.sh
```

- `PYTHON` must have pyserial, msgpack and websocket-client. Otherwise the script stops with `the helper needs pyserial, msgpack and websocket-client for <python> (PYTHONPATH=<path>)`. Give it as an absolute path: the script starts the helper from a temporary directory.
- It also needs `python3` on the `PATH` for its own checks, curl, `ss` and `ip`. `ip` finds this machine's own address for the proxy case; without it, or on a machine with only loopback addresses, that part prints `SKIP`.
- Its Kismet listens on port 2511 for the web and on 3511 for legacy TCP remote capture, so a Kismet on 2501 and 3501 is left alone. Set `HTTP_PORT` and `TCP_PORT` to use other ports.
- It stops only the processes it started.

The cases:

1. Wi-Fi over the websocket, the helper stopped with SIGTERM. Every websocket case logs in with a password that holds '&', which the helper sends in an `Authorization` header.
2. Wi-Fi over legacy TCP as `esp32c5-<port>`, stopped with SIGINT.
3. 802.15.4 as `esp32c5zigbee-<port>`, with the board rebooting in place.
4. BTLE, with the login from `KISMET_CAP_USER` and `KISMET_CAP_PASSWORD`; the password must not appear on the helper's command line. A channel set to 38 must show as 37, and one to 40 must be refused as the C helper refuses it: HTTP 200, the source going on on 37, and the refusal in Kismet's log.
5. ITS-G5 as `esp32c5its-<port>`, with the board booting in Wi-Fi and rebooting in place: `capturing (its)`, on 180, the only channel offered; the board tuned only to 180 and told it with `START`, not for each of Kismet's hops; the two stations on 180 ITSG5 devices by their MAC; and the UUID `E5C50004-...`. It needs a Kismet with the ITSG5 phy.
6. ITS-G5 with `--ngv on` and no `ngv=` in the definition: `NGV=CAND` in `START`, `capturing (its, NGV detector on)`, the counters message in the helper's log and Kismet's, NGV PPDUs matched on 5900 MHz as in `kismet_e2e.sh`, and the Duration/ID 2 station a Release 2 one, the other not. Then `ngv=on` on firmware without the detector: the message said once, as an error in Kismet's log, the capture going on, no NGV activity. It needs a Kismet with this version's ITSG5 phy.
7. BTLE from older firmware, with an API key (role `datasource`) from `KISMET_CAP_APIKEY`, through a proxy that logs each request: the key must go in the `KISMET` cookie, and no request line may hold it.
8. Frames whose payload holds the restart signature.
9. A board that restarts its stream in place.
10. `channel=36,channel_hop=false` on a source Kismet already knows as hopping. Then a second source on the same board: from a second Python remote helper, on another radio or as the very same source, which must not be offered to Kismet at all; from `kismet_cap_esp32c5`; and twice in one helper, which must refuse to start.
11. A board another process holds: not offered until it is free, while the helper's other source captures, and taken within about 5 s of its release.
12. A wrong API key: Kismet's refusal must be one log line, `401 Unauthorized` and the hint, at every attempt, with nothing of Kismet's page and not the key.
13. An HTTP proxy in `http_proxy`: `--connect 127.0.0.1` must not use it; this machine's own address must go through it, with `CONNECT`, and capture; and with `no_proxy` covering that address the helper must go direct and capture.
14. Kismet killed and started again: the helper must reconnect with the same UUID.

Every time the helper is stopped it must exit with status 0, within 10 s, and nothing may be left running at the end. The counts of the last runs are under [Last recorded runs](#last-recorded-runs).

### `tests/rid_e2e.sh`: drone Remote ID

```sh
KISMET=~/kismet-install/bin/kismet sh tests/rid_e2e.sh
# or in the demo image, which has Kismet and Python (the test needs no curl):
docker run --rm -v "$PWD:/repo:ro" --entrypoint sh esp32c5-kismet:demo /repo/tests/rid_e2e.sh
```

Kismet `kismet-2026-10-R1` decodes Open Drone ID itself (`uav_parsers/opendroneid.cc` and `phy_uav_drone.cc`): from Wi-Fi beacons and NAN action frames (the ASTM vendor element) and from BTLE advertisements, legacy and extended (service data of UUID `0xFFFA`), as well as DJI DroneID in a Wi-Fi vendor element. This test sends only Wi-Fi beacons and legacy BTLE advertisements: NAN action frames, extended advertisements and DJI DroneID are not covered here. This test checks that path through the ESP32-C5 source: the fake board with `--remote-id`, once in Wi-Fi locked on channel 6 and once in BTLE, each through `kismet_cap_esp32c5` into a Kismet on port 2501 (or `RID_PORT`). Each case passes when the drone's MAC is a `Drone / UAV` device of that phy (`IEEE802.11`, then `BTLE`), with the serial number in `uav.serialnumber` or `uav.remoteid.serial` and a telemetry position within 0.001 degrees of 0.5, 0.5 at an altitude of 120 m ± 2 m. 2 `PASS` lines and `ALL OK`; a failed case also prints the last 30 lines of its Kismet's and its fake board's logs. The test stops at once when something answers on its port already; `RID_PORT` moves it, Kismet included (the test gives its Kismet `httpd_port` in an override file). A case whose Kismet exits early fails at once. CI runs it in each architecture's demo image (`.github/workflows/docker.yml`).

## The Docker smoke test

`tests/docker_smoke.sh` runs the demo image with its fake board in each radio, ITS-G5 included, where it checks that the ITSG5 phy decodes the fake stations. It runs the ITS-G5 demo again with `ESP32C5_NGV=on`, given as `ESP32C5_DEMO=V2X` so that the entrypoint's reading of ITS-G5's names in any case is tested too, where the phy has to find NGV PPDUs within a minute, and checks that `ESP32C5_NGV=bogus` stops the container with status 2. Then it runs the `helper` role in one container, feeding Kismet in a second one over remote capture. No hardware is needed.

1. Build the demo image from the repository root:

   ```bash
   docker build -f docker/Dockerfile --target demo -t esp32c5-kismet:demo .
   ```

2. Run the test on Linux:

   ```bash
   sh tests/docker_smoke.sh esp32c5-kismet:demo
   ```

   On Windows, in Git Bash, where Python is `python`:

   ```bash
   PYTHON=python sh tests/docker_smoke.sh esp32c5-kismet:demo
   ```

   Where your user is not in the `docker` group, as on the tested Pi, both commands fail with a permission error on `/var/run/docker.sock`. Run both with sudo there:

   ```bash
   sudo docker build -f docker/Dockerfile --target demo -t esp32c5-kismet:demo .
   sudo sh tests/docker_smoke.sh esp32c5-kismet:demo
   ```

   The Pi built its images this way; the smoke test itself has not been run on the Pi. Its recorded runs are on Docker Desktop and in CI.

- It needs Docker, curl and Python on the host (`PYTHON`, default `python3`).
- It uses host port 2599 and containers and a network named `esp32c5-smoke*`, and removes them afterwards with their volumes. Set `SMOKE_PORT` and `SMOKE_NAME` to run it beside another copy.
- Every container runs with Docker's default capabilities and no more, so the test also shows that nothing in the image needs `NET_ADMIN`. It also checks that Kismet's list of interfaces (the web UI's Data Sources window) answers, which it never does when one of Kismet's own capture helpers crashes on start.
- The `helper` role logs in with a password that holds '&', a space and `%41`. An image built before the login moved into HTTP headers fails that part: its entrypoint refuses such a password.
- It prints `PASS` or `FAIL` for each check and `ALL OK` at the end; the exit status is 0 or 1.
- The first build of the demo image took about 18.5 minutes on a fast Windows PC, and rebuilds from cache took seconds. On GitHub's runners it takes about 25 to 30 minutes. On a Raspberry Pi 4 (8 GB), building both images took about 80 minutes, almost all of it the Kismet compile.
- CI ran it, before the ITS-G5 part was added, on amd64 and on arm64: all 22 checks passed, in about 2 minutes each. With the ITS-G5 part, and the checks that each demo source is opened by its type (no probe in Kismet's log, and `type=esp32c5` in the definition Kismet reports), it had 35 checks, which all passed on an amd64 demo image built from the files of the time, from Git Bash on Windows. With the NGV part it has 45 checks, which all passed the same way on a demo image built from the current files. Neither form had run in CI then; since, the 45 checks have all passed in CI on amd64 and on arm64 for the version tags `v0.2.0` (2026-11-28) and `v0.3.0` (2026-12-15).

## CI

There are four workflows: `.github/workflows/docker.yml`, named "Docker image", `.github/workflows/firmware.yml`, named "Firmware and web flasher", `.github/workflows/android.yml`, named "Android app", which builds the firmware and the Android app, runs the app's tests and attaches the APK to releases ([The Android app](#the-android-app)), and `.github/workflows/wiki.yml`, named "Wiki", which copies `docs/wiki/` to the GitHub wiki on every change to it on `main`, or when run by hand.

### The Docker image

| | |
|---|---|
| **When** | Pushes to `main` and pull requests that change `kismet/**`, `docker/**`, `.dockerignore`, `tools/fake_board.py`, `tests/docker_smoke.sh`, `tests/rid_e2e.sh`, `tests/c/run_its.sh`, `tests/c/test_its_decode.c`, `tests/c/run_adsb_ext.sh`, `tests/c/test_adsb_ext.cc`, `tests/c/run_radiosonde.sh`, `tests/c/test_radiosonde.cc`, `tests/sdr/**` or the workflow itself; version tags such as `v1.2.3` and `v1.2.3-rc.1`, whatever they change; manual runs |
| **Decoder job** | On `ubuntu-24.04`, with a 10-minute limit: `sh tests/c/run_its.sh`, the ITS-G5 decoder's tests, which need only the runner's C compiler; then `run_adsb_ext.sh` and `run_radiosonde.sh`, the record parsers' tests, against Kismet's `nlohmann/` directory alone, checked out at `kismet-2026-10-R1` (keep that commit equal to `KISMET_REF` in `docker/Dockerfile`) |
| **Where** | Each architecture on its own native runner: linux/amd64 on `ubuntu-24.04` (120-minute limit), linux/arm64 on `ubuntu-24.04-arm` (180-minute limit). Under emulation the Kismet build would take hours. |
| **What** | Build the demo image with the GitHub Actions cache, run `tests/docker_smoke.sh` on it, then `tests/rid_e2e.sh` inside it, then build the Kismet image |
| **Publishing** | Only for version tags and manual runs: both architectures are pushed by digest, then joined under the image tags listed on [Docker Reference](Docker-Reference) |
| **Actions** | Pinned to commit SHAs; `.github/dependabot.yml` updates them monthly |

CI has run on GitHub for pushes to `main`, for pull requests and for the version tag `v0.1.0`: each time both architectures built the demo image and passed the smoke test. The `v0.1.0` run published the images to `ghcr.io/oshri-almog/esp32c5-kismet`, as `0.1.0`, `0.1`, `latest` and `sha-b5fa22a`, and the demo as `0.1.0-demo`, `demo` and `sha-b5fa22a-demo`, each tag for amd64 and arm64. The package is public, so pulls need no login. No manual run has been made, so that way of publishing has not run.

The tags `v0.2.0` (2026-11-28) and `v0.3.0` (2026-12-15) ran the same way, the decoder job included, and published `0.2.0`, `0.2`, `0.2.0-demo` and `sha-918e0f5[-demo]`, then `0.3.0`, `0.3`, `0.3.0-demo` and `sha-414ab4e[-demo]`, and `latest` and `demo` each time; `latest` and `demo` are now `v0.3.0`'s. For `v0.3.0` the publish job failed on its first attempt, while joining the two architectures under their tags (a layer copy within ghcr.io failed), and passed when the failed job was re-run; the builds and tests were not run again.

### The firmware and the web flasher

| | |
|---|---|
| **When** | Pull requests and pushes to `main` that change `firmware/**`, `web/**` or the workflow itself; version tags such as `v1.2.3` and `v1.2.3-rc.1`, whatever they change; manual runs |
| **What** | Build the firmware for `esp32c5` in the `espressif/idf:v5.5.5` container and make the merged image as on [Flashing the Firmware](Flashing-the-Firmware#make-the-merged-image). Then build the site from `web/`: the image as `firmware/esp32c5-kismet-merged.bin`, and the version (`git describe`), the commit and the image's SHA-256 filled into the page and the manifest. The SHA-256 also goes on the manifest's and the image's URLs as `?sha256=`, so a browser holding Pages' 10-minute cache of an older build fetches the new files. Both are kept as artifacts of the run, `firmware` and `site`. The build fails if the firmware's version is not what `git describe` gives, or ends in `-dirty` |
| **Pull requests** | Build only: nothing is deployed or released |
| **Pages** | Pushes to `main` and manual runs on `main` deploy the site to GitHub Pages, https://oshri-almog.github.io/esp32c5-kismet-wifi-interface/. Runs on the same branch or tag take turns, so two deploys never run at once and an older build never replaces a newer site; a newer push to a pull request cancels its older run. Version tags do not deploy it |
| **Releases** | A version tag attaches the merged image to the GitHub Release of that tag, as `esp32c5-kismet-<tag>-merged.bin` with a `.sha256` file. If there is no release, it creates one as a draft and publishes it once the files are on it, since a published release takes no more files when the repository has immutable releases turned on; a draft that exists is published the same way. A tag on a commit that does not have this workflow, such as one made before it was added, starts no run and gets no image. A failed upload is retried by re-running the failed job; a manual run on a tag only builds. Only this job may write to the repository's contents |
| **Actions** | Pinned to commit SHAs; `.github/dependabot.yml` updates them monthly. The ESP-IDF container is pinned by its digest too, which Dependabot does not update: change its tag and digest together |

In the artifacts of other runs the image is named `esp32c5-kismet-<version>-merged.bin` after `git describe`; on the site it is always `firmware/esp32c5-kismet-merged.bin`. For the deploy to work, the repository's Pages source has to be "GitHub Actions" (**Settings → Pages → Build and deployment**); the `github-pages` environment lets only the default branch deploy.

The tag `v0.1.0` ran the build and the release job: its release has `esp32c5-kismet-v0.1.0-merged.bin` and `esp32c5-kismet-v0.1.0-merged.bin.sha256`. The site that offers `v0.1.0` was deployed from the same commit by a manual run on `main`, which built the firmware again. Both files are the same firmware, version `v0.1.0`, but from separate runs, so their SHA-256 differ.

The tags `v0.2.0` and `v0.3.0` did the same: their releases have `esp32c5-kismet-v0.2.0-merged.bin` and `esp32c5-kismet-v0.3.0-merged.bin`, each with its `.sha256`, next to the Android app's files ([below](#the-android-app)). `firmware/` did not change between them, so the two images are the same firmware, built by separate runs. The site has not been deployed since 2026-11-28 (commit `64e739e`, version `v0.1.0-6-g64e739e`), which has the same `firmware/` and `web/` as both tags.

### The Android app

| | |
|---|---|
| **When** | Pushes to `main` and pull requests that change `android/**`, `firmware/**`, `tests/sdr/**` (the app's tests read the Aero and Iridium example and hostile records there) or the workflow itself; version tags, whatever they change; manual runs. A newer push to a pull request cancels its older run |
| **Firmware job** | Builds `firmware/` for the ESP32-C5, and for the ESP32-S3 when the checkout has `firmware/sdkconfig.defaults.esp32s3`, in the same `espressif/idf:v5.5.5` container and digest as the firmware workflow, for the app's flasher to bundle |
| **APK job** | The app's ADS-B demodulator on dump1090's `testfiles/modes1.bin` (fetched at a pinned commit, its SHA-256 checked); `android/native/fetch-sources.sh` and the native tests ([The Android app's tests](#the-android-apps-tests)); then `android/build-env/build.sh` with `KR_NATIVE_TESTS=0`: the native parts, the JVM unit tests and the release APK with the firmware bundled. The APK is kept as the run's `android-app` artifact, and as `android-app-source` the corresponding source of its GPL programs: the repository at the commit built and the pinned upstream sources as fetched |
| **Signing** | With the project's release key when the repository's secrets hold it (`KR_KEYSTORE_BASE64`, `KR_KEYSTORE_PASSWORD`, `KR_KEY_ALIAS`, `KR_KEY_PASSWORD`), so that each APK installs over the one before. Without them, as in a fork, the run warns, and `android/app/build.gradle.kts` signs the APK with the debug key instead |
| **Release job** | Version tags only: attaches `kismet-remote-<version>.apk`, the source as `kismet-remote-<tag>-source-repository.tar.gz` and `kismet-remote-<tag>-source-android-native-third-party.tar.gz`, and their SHA-256 in `kismet-remote-<tag>.sha256` to the tag's release. The firmware workflow runs on the same tag; whichever comes second finds the release the first made as a draft, and the release is published once the files are on it |
| **Actions** | Pinned to commit SHAs, as in the other workflows |

The tags `v0.2.0` and `v0.3.0` ran it: the `v0.3.0` release has `kismet-remote-0.3.0.apk`, signed with the same key as `v0.2.0`'s, the two source archives and `kismet-remote-v0.3.0.sha256`.

### What CI does not run

CI does **not** run the Python offline tests, the C harness (with the firmware host test), `kismet_e2e.sh`, `remote_e2e.sh`, `sdr_e2e.sh` or the test-signal generators' suites, and it never runs the firmware on a board. Of the C tests it runs the ITS-G5 decoder's, `run_its.sh`, and the record parsers', `run_adsb_ext.sh` and `run_radiosonde.sh`. A pull request that only touches `esp32c5_kismet/`, `compose.yaml`, `requirements.txt`, `tools/sdr_replay.py`, `tools/rf-testgen/`, or files in `tests/` other than `docker_smoke.sh`, `rid_e2e.sh`, `sdr/` and the `c/` files of the decoder job runs no CI at all. Run the tests for your change yourself, and say in the pull request which ones you ran.

## Working on the C helper

1. Build Kismet with the source once ([Building Kismet with ESP32-C5 Support](Building-Kismet-with-ESP32-C5-Support)).
2. Edit `kismet/capture_esp32c5/capture_esp32c5.c`, and run the harness after each change:

   ```bash
   sh tests/c/run.sh ~/src/kismet
   ```

3. Get the changed files into the tree and build it. From the repository root, run the script again, then `make`:

   ```bash
   sh kismet/add-to-kismet.sh ~/src/kismet
   make -C ~/src/kismet
   ```

   The script copies a file into the tree only when it differs from the tree's copy (it prints `copied <file>` for each one), and an unchanged file keeps its time. So after a change to `capture_esp32c5.c` alone, `make` rebuilds only the helper. After a change to `datasource_esp32c5.h`, which `kismet_server.cc` includes, it also recompiles `kismet_server.cc` and relinks `kismet` (about 490 MB with its debug information): on the Raspberry Pi 4 a build that did so took about 3 minutes. A run that adds one of the script's capture framework fixes recompiles every capture helper once, but not `kismet`: on the Raspberry Pi 4 that took 8.5 s.

   After a change to `capture_esp32c5/Makefile.in`, run `./configure` in the tree again, with the flags you used the first time, before `make`: the helper's Makefile is made from it by `configure`.

4. Install it next to `kismet`, the way you installed Kismet. The example is for a Kismet installed under your home directory without sudo, as on the tested Pi:

   ```bash
   make -C ~/src/kismet install INSTUSR=$(id -un) INSTGRP=$(id -gn) SUIDGROUP=$(id -gn)
   ```

   `make install` never replaces configuration files that are already installed.

5. Run the end-to-end tests:

   ```bash
   KISMET=~/kismet-install/bin/kismet sh tests/kismet_e2e.sh
   ```

> **Note:** After a run of the script that edits Kismet's `Makefile.in` or regenerates `configure`, as the first run on a tree does, `make` prints `'Makefile.in' or 'configure' are more current than this Makefile.  You should re-run 'configure'.` on every run until `./configure` runs again. It is only a notice, and `make` carries on. A later run that finds everything in place changes neither file, and the notice does not come back. Run `./configure` again, with the flags you used the first time, after a change to `capture_esp32c5/Makefile.in` (step 3) and on a tree configured before the script's first run: its Makefile was made from Kismet's own `Makefile.in`, which has no esp32c5 helper, so it builds without it.

For the Docker image, rebuild the demo target and run the smoke test. The image builds Kismet with a stand-in for the helper's source and copies the real `capture_esp32c5.c` in only afterwards, so a change to that file alone leaves the Kismet build cached and rebuilds only the helper and the layers after it: about a minute on the Raspberry Pi 4. The ITSG5 phy has stand-ins too, so a change to its files recompiles only them, `kismet_server.cc` and the link: about 1 to 1.5 minutes on a Windows PC. A change to `datasource_esp32c5.h`, `add-to-kismet.sh` or `Makefile.in` rebuilds Kismet, and so does a change of `JOBS` ([Docker Reference](Docker-Reference#build-arguments)).

The same goes for a Kismet tree outside Docker: after a change to the phy's files, run `add-to-kismet.sh` again and `make`, and only the phy, `kismet_server.cc` and `kismet` are rebuilt.

## Moving to a newer Kismet commit

No Kismet release has the esp32c5 source yet, so the project pins Kismet `kismet-2026-10-R1` (with the upstream fixes in `kismet/patches/`). On the Pi, a build of the earlier commit the project pinned, `cfe427074`, printed `Kismet 2026.09.0-cfe427074`; an R1 build prints `Kismet 2026.10.R1-9ea2ca0e9`, the commit R1's `version.c` names, not the checked-out `361328d97`. To try another commit (change `<commit>` to the one you want):

1. Clone Kismet into a fresh directory, check out the commit and add the source. Run the last command from the repository root:

   ```bash
   git clone https://github.com/kismetwireless/kismet.git ~/src/kismet-next
   git -C ~/src/kismet-next checkout <commit>
   sh kismet/add-to-kismet.sh ~/src/kismet-next
   ```

2. If the script stops with `anchor not found, Kismet has changed: <anchor>`, Kismet has moved the CatSniffer helper's lines that the script anchors its edits on. Update the anchors in `add-to-kismet.sh`.
3. The script's seven fixes to `capture_framework.c` (the metadata leak, the websocket's 5 s bursts, a closed websocket's missed wake-up, the login in HTTP headers with redirects refused, libwebsockets' queue warnings, the empty `INFO: ` line, the port in the `Host` header) are each skipped once Kismet has the fix itself; the login and Host header fixes are recognised only in this script's own version. If the code a fix replaces has changed shape, the script prints a note naming it and carries on, for example `capture_framework.c: cf_commit_packet has changed, its metadata leak not fixed`, `capture_framework.c: the websocket login has changed, it still goes in the URI` or `capture_framework.c: the websocket's Host header has changed, its port not added`. Check each note: the helper still builds without the fix, but keeps the bug it fixed. [Building Kismet with ESP32-C5 Support](Building-Kismet-with-ESP32-C5-Support) lists every note.
4. Configure the tree with a prefix of its own, build it and install it there. Kismet starts helpers from the bin directory it was configured with, so the new `kismet` has to be installed before it runs its own `kismet_cap_esp32c5`. With the same prefix as your working Kismet, `make install` would overwrite that install. The `configure` flags are the ones from [Building Kismet with ESP32-C5 Support](Building-Kismet-with-ESP32-C5-Support) with another `--prefix`. The example installs into `~/kismet-next-install` without sudo:

   ```bash
   cd ~/src/kismet-next
   ./configure --prefix=$HOME/kismet-next-install --disable-python-tools --disable-librtlsdr \
       --disable-ubertooth --disable-bladerf --disable-btgeiger
   make -j4
   make install INSTUSR=$(id -un) INSTGRP=$(id -gn) SUIDGROUP=$(id -gn)
   ```

5. From the repository root, run the C harness and both end-to-end tests against the new tree and its install:

   ```bash
   sh tests/c/run.sh ~/src/kismet-next
   KISMET=~/kismet-next-install/bin/kismet sh tests/kismet_e2e.sh
   KISMET=~/kismet-next-install/bin/kismet PYTHON="$PWD/.venv/bin/python" sh tests/remote_e2e.sh
   ```

   Each test runs the helper installed next to the `kismet` that `KISMET` names, so these use the new install, not your working one. This layout, a second install beside the first, has not been tried yet.

6. For the image, pass the commit as a build argument and run the smoke test. The default is `KISMET_REF` in `docker/Dockerfile`. `KISMET_PATCHES=` (empty) leaves out `kismet/patches/`, which are made against `kismet-2026-10-R1` and may not apply to another commit.

   ```bash
   docker build -f docker/Dockerfile --target demo --build-arg KISMET_REF=<commit> --build-arg KISMET_PATCHES= -t esp32c5-kismet:demo .
   ```

## Building the firmware

From an ESP-IDF 5.5 shell:

```bash
cd firmware
idf.py set-target esp32c5
idf.py build
idf.py merge-bin -o esp32c5-kismet-merged.bin
```

- `set-target` is needed once. `merge-bin` builds first and writes `firmware/build/esp32c5-kismet-merged.bin`, which flashes at offset 0x0. Flashing, backups and board quirks are on [Flashing the Firmware](Flashing-the-Firmware).
- `warning: ignoring malformed line` is harmless: `sdkconfig.defaults` starts with a UTF-8 byte order mark, and the line it names is a comment.
- The app version is what `git describe` prints. In a tree with no commits it is `1`, with a `Could not use 'git describe' to determine PROJECT_VER` warning. In a tree with uncommitted changes it ends in `-dirty`. Build any firmware you publish from a clean, committed tree.
- CI builds the firmware the same way, in Espressif's `espressif/idf:v5.5.5` container, from a checkout with the whole history and the tags, so that `git describe` gives the same version as in a clone. The [web flasher](https://oshri-almog.github.io/esp32c5-kismet-wifi-interface/) and the releases offer merged images built this way ([CI](#ci)). Each run builds its own, and the build writes its time into the bootloader and the app, so two builds of the same commit differ in a few bytes and have different SHA-256. For `v0.1.0`, the release's file and the flasher's differ in 108 bytes: the build times, and the hashes and checksums that follow from them.
- The build options are under `idf.py menuconfig` → *Packet Sniffer Configuration*.

## Testing on real hardware

Only capture on networks and devices you own or are authorised to test.

### What has been tested

| Setup | What ran |
|---|---|
| Raspberry Pi 4, 8 GB, Debian 13 (trixie) arm64; four ESP32-C5 boards on a powered USB hub, as `/dev/ttyACM0` to `/dev/ttyACM3` | The native Kismet build; backups and flashing of all four boards; each radio into Kismet through the C helper; `TXTEST` between every pair of boards; the C helper and the Python remote helper as remote sources; four boards as sources at once; the sibling project's firmware 1.0.0, 1.1.0 and 1.2.0 on one board; the Docker build of both images (about 80 minutes) and the Kismet image with the four boards; on 2026-10-02, the helpers as of `v0.1.0` with the boards: that day's changes to remote capture, and four sources at once; and the Docker image as of `v0.1.0`, built on the Pi, with the boards: the `kismet` service, the `helper` role and the demo |
| Windows 11; two of the same boards, as COM30 and COM32 | The Python remote helper feeding Kismet in WSL2 and in Docker Desktop, with an early version of the helper. On 2026-10-02, with the helper as of commit `f8e6792` and one board on COM32: feeding Kismet on the Pi across the local network (Wi-Fi and BLE captured; the 802.15.4 source ran but received nothing) and Kismet in WSL2 (Wi-Fi), from PowerShell, cmd and Git Bash, with every login form, and stopping with Ctrl+C, Ctrl+Break and `kill -INT`. Later that day, the helper as of `v0.1.0` with the same board, feeding Kismet in WSL2 (not the Pi): Wi-Fi, BLE and 802.15.4; a Kismet restart; a refused login on one line; two helpers on one board; `http_proxy` set with `--connect 127.0.0.1`; and stopping with one, two or three presses of Ctrl+C or Ctrl+Break |
| GitHub Actions, Ubuntu 24.04 runners, amd64 and arm64 | The Docker image build, the smoke test and `rid_e2e.sh`; on amd64 also the decoder and parser tests, the firmware builds and the Android app's build and tests ([CI](#ci)) |
| A Samsung Galaxy S10 (Android 12) with the Android app | Boards, rtl_433 and ADS-B on 2026-11-22; the aircraft presets on a cabled bench on 2026-12-14, and again on the release build on 2026-12-15 ([Android App](Android-App#what-was-tested), [Aircraft and Radiosondes](Aircraft-and-Radiosondes#the-app-on-a-cabled-bench-2026-12-14)) |
| An ESP32-C5 board fed through the Android app into a Kismet built on R1 | Drone Remote ID received over the air on 2026-12-13, on Wi-Fi (channel 6) and on Bluetooth LE, from a second ESP32-C5 running a transmit-only test firmware that is not part of this project ([Wi-Fi Capture](Wi-Fi-Capture#drone-remote-id)) |
| Not run | macOS, the BSDs, Fedora and Arch; a setuid-root install on real boards; most of Kismet's web UI in a browser (the tests read Kismet's REST API; the parts looked at in headless Edge, by scripts and screenshots, are the V2X tab — see [ITS-G5 Capture](ITS-G5-Capture#the-web-ui) — and the device list, the aircraft, drone (Remote ID) and Iridium device details and the Iridium tab — see [Aircraft and Radiosondes](Aircraft-and-Radiosondes#the-web-ui)); anything of ITS-G5 on a board, as there is no ITS-G5 traffic near the test site, the NGV detector included |

The hardware results on this wiki come from runs on the Pi, the latest on 2026-10-02 with the boards on firmware image `01a50bd6` (the start of the merged image's SHA-256). One run that day used the helpers as they were just before that day's changes to remote capture, and put the previous round of changes on real boards: logins and API keys through a logging proxy and through TLS, a user name with ':', a refused BTLE channel 40 with both helpers, the helpers' stderr, a missing named port, four sources at once, a four-board Wi-Fi survey and 30 minutes of Kismet logging from two boards. A later one ran the code with those changes, with libwebsockets 4.3.5, Python 3.13.5 and websocket-client 1.9.2: `add-to-kismet.sh` brought the tree that the script's previous version had patched up to date in place (a second run changed nothing, and the result matched a fresh `cfe427074` tree patched by the same script), the rebuilt helper was installed without sudo, the test suites passed, and those changes ran with the boards: redirects refused by both helpers without connecting where they pointed, the port in `Host` and `Origin` for both, the C helper's TLS with `--ssl-certificate` alone, the Python remote helper's proxy rules and its one-line refusal, its corrected status texts, and 200 of 200 `TXTEST` frames through the C helper and through the Python remote helper. The last, with the helpers as of `v0.1.0`, passed the test suites again and ran four sources at once, through the C helper started by Kismet and through one Python remote helper process, without an error while the BTLE board kept its radio; starts that switched it to BLE together with two other boards still made it drop off USB, and sometimes hang ([Troubleshooting](Troubleshooting#a-board-stops-answering-after-a-radio-switch)). The helpers' changes since `v0.1.0`, ITS-G5 with its NGV detector and the following of a step of the clock, have run with the fake board only ([Last recorded runs](#last-recorded-runs)), and the boards' firmware is that of `v0.1.0`, without ITS-G5 mode. The Docker image's run with the boards is on [Install with Docker](Install-with-Docker). [Still to check on hardware](#still-to-check-on-hardware) lists what needs a new run.

### Seeing what the firmware does

The board's native USB port carries only the capture stream and your command lines. The firmware answers nothing on USB except `START`: whether a command was accepted or refused shows only in its log on UART0.

- UART0 runs at 115200 baud, 8N1, TX on GPIO11 and RX on GPIO12. On a devkit it is the USB connector marked UART. A board with only the native USB-C port, such as the Seeed Studio XIAO ESP32C5, needs a USB-UART adapter on those two pins. <!-- VERIFY: which header pins of the XIAO ESP32C5 carry GPIO11 and GPIO12, and a serial terminal that reads UART0 without resetting a devkit -->
- A status line comes every 10 s, with the drop counters that are reported nowhere else:

  ```text
  I (123456) sniffer: Wi-Fi ch   6 of 1 (250 ms) | captured 1234 | dropped: buffer 0, usb 0, oversize 0
  ```

- The boot log has an `App version:` line. It is the only way to read the firmware version.

The commands and every log message are listed on [Firmware Protocol](Firmware-Protocol).

### Talking to a board by hand

Do not open a board's native USB port with a serial terminal. On this port DTR and RTS drive reset and boot mode, and a program that raises them can reboot the board or leave it in its ROM download mode.

Use `open_serial()` from the Python remote helper's `board.py` instead. It clears DTR and RTS in the order that does not reset the chip: on Windows before the port opens, elsewhere RTS and then DTR right after it opens (opening the port raises both lines there). It also takes the same port lock as the helpers. When a source holds the board, it is refused with `... is already in use by another capture ...`. The next section uses it.

### `TXTEST` between two boards

`TXTEST [n]` makes a board send n IEEE 802.15.4 test frames, 20 ms apart. It works only in 802.15.4 mode, on the channel the board is on at that moment. A second board then proves the receive path without any Zigbee or Thread equipment nearby.

> **Warning:** `TXTEST` is the only command that makes a board transmit. Use it only where you are allowed to transmit on 2.4 GHz, and on an 802.15.4 channel that none of your own Zigbee or Thread networks uses.

The example uses board A on `/dev/ttyACM0` as the receiver (a Kismet source) and board B on `/dev/ttyACM1` as the sender (not a source). Change the ports to yours.

1. Start Kismet with board A on 802.15.4, locked to channel 20:

   ```bash
   ~/kismet-install/bin/kismet --no-ncurses --no-logging -c 'esp32c5:device=/dev/ttyACM0,mode=zigbee,channel=20,channel_hop=false,name=c5-rx'
   ```

   On the Pi this kept the source on channel 20, not hopping, with the C helper and with the Python remote helper. A source that is already running can be locked through Kismet's REST API instead. Take the source's UUID from `/datasource/all_sources.json`: it starts with `E5C50002` for 802.15.4 and ends with the board's MAC. In the command, replace the UUID with yours and `admin:PASSWORD` with your Kismet login:

   ```bash
   curl -s -u admin:PASSWORD --data-urlencode 'json={"channel":"20"}' http://localhost:2501/datasource/by-uuid/E5C50002-0000-0000-0000-F0F5BD010203/set_channel.cmd
   ```

2. From the repository root, send board B its commands:

   ```bash
   .venv/bin/python - /dev/ttyACM1 <<'EOF'
   import sys
   import time
   from esp32c5_kismet import board

   ser = board.open_serial(sys.argv[1])  # clears DTR and RTS without a reset; refused if a source holds the board
   ser.write(b"MODE 802154\n")           # reboots the board if it is on another radio
   time.sleep(1.5)                       # the reboot takes about 0.5 s; anything sent meanwhile is lost
   ser.write(b"CHANNELS 20\n")           # one channel is a lock; the default 802.15.4 list hops 11-26
   time.sleep(0.5)                       # let the board retune before it transmits
   ser.write(b"TXTEST 200\n")            # 200 frames, 20 ms apart: about 4 s
   time.sleep(5)
   board.close_serial(ser)
   EOF
   ```

   On the Pi this script ran as written, with the virtual environment's Python and with Debian's `python3` and its `python3-serial` package, and 200 of 200 frames reached Kismet. The pause after `CHANNELS` matters: the firmware handles commands in a task with a higher priority than the one that changes channel, so without it `TXTEST` starts before the board has left the channel it was hopping on, and the first frame goes out there.

   The USB port usually stays open through the reboot, but on the test boards some radio switches made a board drop off USB and come back. Then the write after `MODE` fails. Run the script again: the board is now in 802.15.4 mode and does not reboot.

3. Check what board A received:

   ```bash
   curl -s -u admin:PASSWORD http://localhost:2501/datasource/all_sources.json | python3 -m json.tool | grep -E '"kismet.datasource.(name|channel|hopping|num_packets)"'
   ```

   `c5-rx` should show channel `"20"`, hopping `0` and `num_packets` 200, plus anything else that transmits on channel 20. Kismet's device list then has the 802.15.4 devices `00:01` (the sender) and `FF:FF` (the broadcast address).

4. Board B now remembers 802.15.4. The next time a helper opens it for another radio, it reboots once. Put it back on Wi-Fi before you flash it with the merged image: a board flashed while it is on 802.15.4 can come up deaf to Wi-Fi ([Flashing the Firmware](Flashing-the-Firmware#the-radio-is-kept-in-flash)).

Results on the Pi: `TXTEST 200` into Kismet gave 200 of 200 packets, with device `00:01` at 200 packets on channel 20 and +9 dBm at close range. Board to board, all 12 ordered pairs of the four boards received 50 of 50 frames on channel 20. On channel 15, with no Zigbee or Thread equipment nearby, every board received nothing, as expected.

### Other checks worth repeating

| Check | How | Result on the Pi |
|---|---|---|
| Time to capture | Kismet's log: `Data source '...' launched successfully`, then `<name> capturing (<radio>)` | With the 0.8 s wait after `MODE`: 1.0 to 1.5 s when the board was already on the radio; about 1.5 s when it had to switch, 2.5 s when it dropped off USB and came back. Again on 2026-10-02: 0.99 s, 1.50 to 1.64 s, and 2.5 to 3 s |
| Recovery from a killed local helper | Take the source's `kismet.datasource.ipc_pid` from `/datasource/all_sources.json` and `kill -9` it. A helper's command line holds no port name, so `pkill -f /dev/ttyACM0` finds nothing. | Error at once, `Attempting to re-open source` after 5.8 s, capturing after 6.4 s (earlier code) |
| Several Wi-Fi boards | Two or more Wi-Fi sources in one Kismet | `Splitting channels for interfaces using 'esp32c5' among 2 interfaces`; the two boards were never on the same channel at once. On 2026-10-02 four boards: `... among 4 interfaces`, and no two on one channel in 1,986 samples over 20 s |
| BLE records | Records read from the boards directly | 757 of 757 with a valid CRC and the "CRC checked" and "CRC valid" flags (earlier code) |
| Remote capture start | Poll `/datasource/all_sources.json` from starting the helper to the first packet | C helper over the websocket: 1.2 to 1.4 s (5 to 6 s before the framework fix in `add-to-kismet.sh`); over `--tcp`: 1.2 to 1.6 s; the Python remote helper: 1.4 to 1.8 s (earlier code). On 2026-10-02 the Python remote helper on Windows, feeding the Pi across the local network: 1.3 to 1.8 s |

### Still to check on hardware

These are fixed or changed in the code but have not run on a board since:

- The Python remote helper's `could not open <port>: <error>` text, for an open error that does not name the port. On the Pi the open errors named the port themselves, so this form has run only in the unit tests.
- Python's `--list` on Linux leaving out a board another capture holds (the C helper's `--list` does, on the Pi).
- Finding a board again by its MAC when two boards swap tty names, and a board unplugged for more than 20 s. On 2026-10-02 one board dropped off USB and came back many times, and both helpers reopened its port each time, but it always came back under the same name.
- Why one test board drops off USB at a Kismet start where several boards switch radio at once, and sometimes then stops answering ([what was seen](Troubleshooting#a-board-stops-answering-after-a-radio-switch)): the firmware, or the power on its hub port. Moving it to another port, or swapping it with another board, would tell them apart.
- That a board a helper on the host holds is refused inside a container. The other direction passed on the Pi: the host could not open a board the container was capturing from.
- **The board's clock** ([How It Works](How-It-Works#the-boards-clock)): both helpers following a step of the machine's clock while a board captures, so far tested only against fake boards that keep time as the firmware does; and how far a real board's crystal drifts from the host's over days, so far only estimated, at up to about 0.9 s a day. Best checked on a Pi without a real-time clock that gets its time from NTP or GPS after Kismet started.
- **ITS-G5, all of it.** No board has run the mode. To check, near ITS-G5 traffic: that a board receives 802.11p at all, with the PHY calls in the order the firmware makes them before promiscuous mode starts; what the driver reports as each frame's channel; whether the signal and noise are right at 10 MHz; hopping between ITS-G5 channels, and how long a retune takes; that Wi-Fi works again after a switch back from ITS-G5; and the Android app with a board on V2X.
- **The NGV detector** ([ITS-G5 Capture](ITS-G5-Capture#a-test-with-a-real-ngv-signal)): whether frames received with a bad FCS reach the firmware at all, with their octets or as metadata only; whether the filter change takes effect without promiscuous mode being turned off and on (the UART0 readback `0x0000007f`); whether reading an errored frame's octets is safe, and whether its `dump_len` says how many octets the radio wrote; that the callback is handed the driver's heap block, as a disassembly of the driver says, so that the UART0 line's `block` is about 64 + `sig_len` for a whole frame and changes with its size; which rate code the radio gives an NGV packet's L-SIG; whether its `sig_len` counts the FCS; and whether it gives up on an NGV packet at its NGV-STF. Only a conducted test with an NGV signal, or NGV traffic, can show them.
- **`START`'s time taken when the line is read**: checked only on a PC, by `tests/c/run_fw.sh`.
- **The ESP32-S3's refusals**: `MODE ITS` refused and its link type kept, and 5 GHz Wi-Fi channels refused by its channel parser. These have run only in the firmware's build, in a test of its parser on a PC and in the fake board. Its answer `NO` to a `START` with `NGV=`, from a build with the detector compiled out, has only been built.
- **`CHANNELS` that repeats the lock**, which the firmware now passes over without a log line, on any radio. Checked only with the firmware's parser on a PC.
- **An ESP32-C5 built for one band** (`SNIFFER_BAND` 2.4 GHz or 5 GHz) refusing the other band's Wi-Fi channels in its parser. Checked only by building each variant and with the firmware's parser on a PC; this project's builds have both bands.

## Results that look like failures but are not

Scripts should check the text of these, not the exit status.

| What you see | Why |
|---|---|
| `kismet --version` exits with status 1 | Kismet does that by design |
| `kismet_cap_esp32c5 --help` exits with status 255 | The capture framework does that |
| `kismet_cap_esp32c5 --list` prints to stderr and exits with status 2 | The capture framework does that; use `kismet_cap_esp32c5 --list 2>&1` |
| `python -m esp32c5_kismet.remote --list` exits with status 1 | No board was found, or on Linux every board is in use by another capture |
| `ERROR: Tried to re-register duplicate alert FLIPPERZERO` at every Kismet start | An upstream quirk of Kismet cfe427074, not on R1; harmless. Do not treat `ERROR` lines in Kismet's log as failures by themselves. |
| A source shows an old error text while it runs | Kismet keeps the last `error_reason` after a reconnect or re-open |
| A local source's `error_reason` says only `IPC connection closed` after the C helper gave up | Kismet ignores the error frame a local helper sends; the helper's reason is in Kismet's log, as an `ERROR:` line just before. Kismet also sometimes starts two re-opens of a failed local source at once, and the second ends with `IPC connection closed` too. |
| `tests/kismet_e2e.sh`, now and then: `Kismet is no longer running: killed by signal 11 (SIGSEGV)` and `FAIL Kismet ran through the noboard case` | Kismet's probe crashing as it starts, an upstream race at `cfe427074` and in plain R1, fixed by `kismet/patches/0004`, in the one case that starts Kismet with an untyped source. Run the script again ([the C helper's end-to-end test](#testskismet_e2esh-the-c-helper)) |
| `tests/c/run.sh` as root in a Docker container: `FAIL serial_close ends it all the same` | The container's pseudo-terminals; the code from before the ITS-G5 changes fails it there too. Run as an unprivileged user, or outside a container, it passes |
| Kismet shows an ITS-G5 source as hopping, though the board stays on 180 | The source offers one channel, and Kismet hops that list of one ([Channel Control](Channel-Control#its-g5-one-channel-by-default)) |
| `packets.frequency` in the kismetdb log is 0 for every 802.15.4 and BTLE packet | A Kismet limit: its 802.15.4 and BTLE code never sets a packet's frequency, whatever the helper sends. The device records have the right frequency. |
| The IEEE802.11 device of an ITS-G5 station, or of 802.11p frames with no GeoNetworking, has no channel, frequency, signal or location | A Kismet limit: its 802.11 phy records those for a data frame only through its BSSID, or for a frame sent to an access point, and ITS-G5 frames have the broadcast BSSID and neither DS bit set. The ITSG5 device and the packets have them ([ITS-G5 Capture](ITS-G5-Capture#devices)). |
| A remote source closed with `close_source.cmd` runs again 5 s later | The helper reconnects, and Kismet runs the source again. To stop a remote source, stop its helper. |
| A remote source keeps an option its new definition no longer has | Kismet keeps, until it restarts, every option of a UUID it knows that the new definition leaves out: write the option out (`channel_hop=true`, say) or restart Kismet |
