# Credits and prior art

Everything in this repository was written for it, except where a file says otherwise. Nothing here
should be read as an endorsement by the authors named below, who had no part in it.

## Where this comes from

**[esp32c5-wireshark-sniffer](https://github.com/oshri-almog/esp32c5-wireshark-sniffer).** The
firmware in [`firmware/`](firmware/) started as that project's firmware, and the serial stream code
in [`esp32c5_kismet/board.py`](esp32c5_kismet/board.py) as its `host/sniffer.py`. The board speaks
the same line protocol in both projects, so a board on that project's firmware 1.2.0 works here,
and one flashed here is expected to work there (not yet tried). The changes made here are listed
in the README.

That project in turn owes its approach to Abir Mojumder's ESP32 packet sniffer sketch and to
[@xdavidhu](https://github.com/xdavidhu)'s SerialShark; see its own CREDITS.md.

## Standing on

- **[Kismet](https://www.kismetwireless.net/)**, by Mike Kershaw (dragorn) and contributors. The C
  helper in [`kismet/`](kismet/) is built on Kismet's capture framework
  (`capture_framework.c`) and is meant to become part of Kismet; it follows the layout of the
  serial capture sources already there, in particular `capture_freaklabs_zigbee_v2` and
  `capture_catsniffer_zigbee`. The Python remote helper implements Kismet's external capture
  protocol (v3) from `kis_external_packet.h` and `capture_framework.c`.
- **Espressif's ESP-IDF**: the `esp_wifi` promiscuous mode, the IEEE 802.15.4 driver, and NimBLE.
- **radiotap**, the **IEEE 802.15.4 TAP** link type, and the **Bluetooth LE link layer
  pseudo-header** (LINKTYPE 256), which carry the per-frame radio metadata.
- **[Wireshark](https://www.wireshark.org/)**, whose BTLE dissector accepts the advertising CRC
  of the test packet the helpers' CRC code is checked against.
- **msgpack**, **websocket-client** and **pyserial** for the Python helper.
- **[ESP Web Tools](https://github.com/esphome/esp-web-tools)** by ESPHome (Apache-2.0), with
  Espressif's esptool-js inside it, which the web flasher in [`web/`](web/) runs on.
- **[Vanetza](https://github.com/riebl/vanetza)** (riebl/vanetza, LGPL-3.0), an open-source ETSI
  C-ITS protocol stack. The signed CAM test frame from `fe:38:4c:e0:b8:90` (`ITS_CAM_SIGNED` in
  [`tools/fake_board.py`](tools/fake_board.py)) carries, byte for byte, the 325-octet secured
  GeoNetworking packet of Vanetza's test `vanetza/geonet/tests/router_indicate.cpp`
  (`create_secured_packet()`), inside an 802.11 QoS data header and LLC/SNAP of this project's own; the
  fake board also sets its Duration/ID to 2. The same packet is in the ITS-G5 tests that take their
  frames from the fake board (`tests/c/test_its_decode.c`, `tools/rf-testgen/its11p/make_its_pcap.py`,
  the NGV generator's `ngv/ngv/ngv_mac.py`) and in the frames of `tools/rf-testgen/vectors/` and of the
  802.11p test files. It is used as test data only: no Vanetza code is in this repository or linked
  into anything it builds, and this credit names its source and licence.
- **[tavildar/LDPC](https://github.com/tavildar/LDPC)** by Saurabh Tavildar (MIT). Its
  `LdpcC/WiFiLDPC.h` holds the twelve IEEE 802.11 LDPC matrix prototypes. The NGV test-signal
  generator's tables, [`tools/rf-testgen/ngv/ngv/ldpc_tables.py`](tools/rf-testgen/ngv/ngv/ldpc_tables.py),
  have the same numbers, are checked against that file, and carry its copyright notice.
- **[gr-ieee802-11](https://github.com/bastibl/gr-ieee802-11)** by Bastian Bloessl (GPL-3.0), with
  GNU Radio and gr-foo: the independent 802.11p receiver and transmitter that the test-signal
  generators in [`tools/rf-testgen/`](tools/rf-testgen/) are checked against. They are installed
  separately; the check scripts in `tools/rf-testgen` import them at run time inside a throw-away
  container, and none of their code is in this repository. The 802.11p
  generator's first self-check also reads, at run time, liquid-wlan's typing of the 802.11a
  worked-example tables and the public draft IEEE 802.11-99/107, which it downloads first. Its
  `fetch` step also downloads gr-ieee802-11's `examples/wifi_phy_hier.grc` (GPL-3.0) at a pinned
  commit, md5-checked, and the self-check reads that file's pilot and sync sequences on the host,
  outside any container; the file is not in this repository.
