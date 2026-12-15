# Licence of this directory

The files in `kismet/` are **GPL-2.0-or-later**, not MIT like the rest of this repository.

They are written to become part of Kismet, which is licensed under the GNU General Public License
version 2 or later, and the capture helper links against Kismet's capture framework. The C and C++
files carry Kismet's licence header (the ITS-G5 ones an SPDX line too), and `add-to-kismet.sh` and
the web UI module an SPDX line; `capture_esp32c5/Makefile.in` is Kismet's own capture helper
makefile with the names changed. See Kismet's `LICENSE` or <https://www.gnu.org/licenses/gpl-2.0.html>.

- `datasource_esp32c5.h`: the server-side source type
- `capture_esp32c5/`: the capture helper, `kismet_cap_esp32c5`
- `phy_itsg5.h`, `phy_itsg5.cc`: the ITSG5 phy, which decodes ITS-G5 (V2X, IEEE 802.11p) frames
  into devices of their own
- `its_decode.h`, `its_decode.c`: its frame decoder, plain C. The decoder is derived from
  `its_parse.c` in the author's ITS-G5 receiver firmware (esp32-c5-its-rx), and its DENM part
  from `decode_denm` in the same project's `its_web.py`, both by the author of this repository
- `http_data/js/kismet.ui.itsg5.js`: the phy's web UI module
- `phy_adsb_ext.h`, `phy_adsb_ext.cc`, `adsb_ext_records.h`: an extension of Kismet's ADS-B phy for aircraft heard other ways than 1090 MHz, from the Android app's records (UAT 978 MHz `uat978`, VDL2 `vdl2`, VHF ACARS `acars`, HFDL `hfdl` and `hfdl_gs`, FLARM, OGN and ADS-L `flarm`, `ogn` and `adsl`, and Inmarsat Aero and Iridium ACARS `satcom`), and its record parsers
- `http_data/js/kismet.ui.adsb_ext.js`: its web UI module (the "Heard via" column)
- `phy_iridium.h`, `phy_iridium.cc`: the IRIDIUM phy, the Iridium satellites and the receiver's activity from the Android app's `iridium_sat` and `iridium_activity` records
- `http_data/js/kismet.ui.iridium.js`: its web UI module
- `phy_radiosonde.h`, `phy_radiosonde.cc`, `radiosonde_records.h`: the RADIOSONDE phy, a device for each radiosonde the Android app decodes, and its record parser
- `http_data/js/kismet.ui.radiosonde.js`: its web UI module (the Radiosondes tab)
- `add-to-kismet.sh`: copies the above into a Kismet source tree and wires them into its build
- `patches/`: upstream Kismet commits made after its release, which the Docker image applies before `add-to-kismet.sh` (`patches/README.md`); Kismet's own code
