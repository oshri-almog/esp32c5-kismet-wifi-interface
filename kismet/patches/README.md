# Upstream Kismet fixes the image carries

The Docker image builds Kismet at its release `kismet-2026-10-R1` (361328d97, 2026-10-29), not at
master, whose changes since have moved lines `add-to-kismet.sh` edits. These are upstream commits made
after that release, applied in order with `git apply` before `add-to-kismet.sh`
(`docker/Dockerfile`, build argument `KISMET_PATCHES`). They are made against `kismet-2026-10-R1` and
may not apply to any other commit: build another `KISMET_REF` with `--build-arg KISMET_PATCHES=`.

| File | Upstream commit | What it fixes |
|---|---|---|
| `0001-uav-bounds-checked-reader-8111da39e.patch` | 8111da39e (2026-11-06) | The Open Drone ID (Remote ID) decoder and the BLE continuity, sensor, battery, broadcast audio and transport discovery parsers read variable-length fields through one bounds-checked reader. Adds `wire_order.h` whole, which came with 80ed6c03 (not in the release). |
| `0002-radiotap-remote-id-cleanups-028e255b7.patch` | 028e255b7 (2026-11-06) | Radiotap and Remote ID decode cleanups (no type-punning unions; `std::bit_cast`), fewer copies in loops, and inherited device records no longer keep generic seen-by entries. One line of `phy_btle.cc` adapted to the release. |
| `0003-build-c-warnings-4d031c1d.patch` | 4d031c1d (2026-11-01) | With gcc 13 and 14 (Debian trixie's is 14), the release put the C++-only `-Wno-dangling-reference` in `CPPFLAGS`. Every C compile then warned about it, and `configure`'s checks for the C warning options failed on that warning, so C was built without `-Wno-unused-function` and `-Wno-format-truncation`: every capture helper, `kismet_cap_esp32c5` included, warned about `capture_framework.h`'s static declarations. |
| `0004-external-io-race-08a4db1a-backport.patch` | part of 08a4db1a (2026-11-06) | A source defined without `type=` makes Kismet probe every driver at start, and cancelling the losing probes raced the replacement of their io: `kis_datasource::close_source_async` read `io_` twice without a lock and SIGSEGVed Kismet now and then, about 1.5 s after "launched successfully". Only the external-io part of the upstream commit (`get_io()`/`swap_io()` under `io_ptr_mutex`, in `kis_external.h`, `kis_external.cc` and `kis_datasource.cc`); the rest of 08a4db1a (34 files) conflicts with the release. |

Each patch says, after its "cherry picked from" line, what had to change for the release.

To build Kismet from source the same way (with this project in `~/esp32c5-kismet-wifi-interface`;
the `git apply` applies all four patches or, if any does not apply, none):

```sh
git -C ~/src/kismet checkout kismet-2026-10-R1
git -C ~/src/kismet apply ~/esp32c5-kismet-wifi-interface/kismet/patches/*.patch
sh ~/esp32c5-kismet-wifi-interface/kismet/add-to-kismet.sh ~/src/kismet
```
