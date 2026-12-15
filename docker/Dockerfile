# syntax=docker/dockerfile:1
#
# Kismet with the ESP32-C5 capture source (the esp32c5 source type and its C helper,
# kismet_cap_esp32c5), for amd64 and arm64 (a Raspberry Pi 4 or 5 with a 64-bit OS).
#
#     docker compose up -d                                  see compose.yaml
#     docker build -f docker/Dockerfile -t esp32c5-kismet .
#     docker build -f docker/Dockerfile --target demo -t esp32c5-kismet:demo .
#
# Build from the repository root: .dockerignore lets only kismet/, docker/ and tools/fake_board.py
# into the context.
#
# Kismet has no release with this source in it yet, so it is built from source here, at its
# release kismet-2026-10-R1, with the upstream fixes in kismet/patches/ and then
# kismet/add-to-kismet.sh applied. Change KISMET_REF to try another commit (--build-arg
# KISMET_REF=<commit>), and set KISMET_PATCHES to nothing when that commit has the fixes, or the
# patches do not apply to it.
#
# Targets:
#   kismet (the default)  Kismet and kismet_cap_esp32c5
#   demo                  the same, plus a fake board, for trying it out without hardware
#
# What the container does when it starts (the roles kismet and helper, or any other command) and
# the environment variables it reads are described at the top of docker/entrypoint.sh.
#
# Without compose, the demo needs nothing but a port:
#     docker run --rm -p 127.0.0.1:2501:2501 \
#         -e KISMET_USER=demo -e KISMET_PASSWORD=demo esp32c5-kismet:demo
# Real boards need the device cgroup to allow the USB serial classes, 166 (ttyACM, the boards'
# native USB) and 188 (ttyUSB); without the rules, the log names the one that is missing:
#     docker run -d \
#         --device-cgroup-rule 'c 166:* rmw' --device-cgroup-rule 'c 188:* rmw' \
#         -p 2501:2501 -v kismet-data:/data -v kismet-home:/root/.kismet esp32c5-kismet
# No capability has to be added (no --cap-add): kismet_cap_esp32c5 drops every capability it
# has and needs none, and kismet_site.conf masks Kismet's other capture helpers, which crash
# without NET_ADMIN.
#
# Every target, build argument, variable, volume and port:
# https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Docker-Reference

ARG DEBIAN=debian:trixie-slim

# ------------------------------------------------------------------------------------------------
FROM ${DEBIAN} AS build

ARG KISMET_REPO=https://github.com/kismetwireless/kismet.git
# kismet-2026-10-R1, by its commit: a tag upstream could move, and the commit is what
# kismet/patches/ are made against and what docker.yml's decoder job tests (keep the two equal)
ARG KISMET_REF=361328d9702457e7ba27b2be796a196180e765e8
# Whether to apply kismet/patches/ (any value but nothing): upstream fixes made after
# kismet-2026-10-R1, against which they are made (the README there says which and why)
ARG KISMET_PATCHES=yes
# Parallel compilers. Kismet's C++ needs about 1.5 GB per compiler, so by default this is as many as
# the free memory allows, and no more than the cores or 4: a 2 GB Raspberry Pi gets 1, not an OOM.
ARG JOBS=

RUN apt-get update \
    && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
        ca-certificates git build-essential pkg-config autoconf automake python3 \
        libwebsockets-dev zlib1g-dev libnl-3-dev libnl-genl-3-dev libcap-dev libpcap-dev \
        libsqlite3-dev libpcre2-dev libssl-dev libusb-1.0-0-dev libdw-dev \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /src
COPY kismet/patches/*.patch /src/esp32c5/kismet/patches/
RUN git clone --filter=blob:none "$KISMET_REPO" kismet \
    && git -C kismet checkout --quiet "$KISMET_REF" \
    && if [ -n "$KISMET_PATCHES" ]; then \
        for p in /src/esp32c5/kismet/patches/*.patch; do \
            echo "applying $p" && sed -i 's/\r$//' "$p" && git -C kismet apply --whitespace=nowarn "$p" || exit 1; \
        done; \
    fi

# Kismet takes an hour and more to build on a Raspberry Pi, the capture helper seconds and the
# ITS-G5 phy minutes. So Kismet is built first with stand-ins for the helper's source and for the
# phy's, and that layer stays cached while only those change; the real ones are built on top of it
# below. A change to any of the three files copied here, a comment included, builds Kismet again.
COPY kismet/add-to-kismet.sh kismet/datasource_esp32c5.h /src/esp32c5/kismet/
COPY kismet/capture_esp32c5/Makefile.in /src/esp32c5/kismet/capture_esp32c5/
# The ADS-B phy's extension (phy_adsb_ext.*, aircraft heard other ways than 1090 MHz) and the
# RADIOSONDE and IRIDIUM phys get stand-ins too, for the reason the ITS-G5 phy's below does: an
# extension that takes no packets, phys that handle none, and empty record parsers and web UI
# modules.
RUN cd /src/esp32c5/kismet && mkdir -p http_data/js \
    && printf '%s\n' '#include <memory>' 'class kis_adsb_phy;' 'class kis_adsb_ext {' 'public:' \
        '    kis_adsb_ext(kis_adsb_phy *) { }' '};' > phy_adsb_ext.h \
    && : > adsb_ext_records.h && : > phy_adsb_ext.cc && : > http_data/js/kismet.ui.adsb_ext.js \
    && printf '%s\n' '#include "phyhandler.h"' \
        'class kis_radiosonde_phy : public kis_phy_handler {' \
        'public:' \
        '    kis_radiosonde_phy(int in_phyid = -1) : kis_phy_handler(in_phyid) { }' \
        '    kis_phy_handler *create_phy_handler(int in_phyid) override { return new kis_radiosonde_phy(in_phyid); }' \
        '};' > phy_radiosonde.h \
    && : > radiosonde_records.h && : > phy_radiosonde.cc && : > http_data/js/kismet.ui.radiosonde.js \
    && printf '%s\n' '#include "phyhandler.h"' \
        'class kis_iridium_phy : public kis_phy_handler {' \
        'public:' \
        '    kis_iridium_phy(int in_phyid = -1) : kis_phy_handler(in_phyid) { }' \
        '    kis_phy_handler *create_phy_handler(int in_phyid) override { return new kis_iridium_phy(in_phyid); }' \
        '};' > phy_iridium.h \
    && : > phy_iridium.cc && : > http_data/js/kismet.ui.iridium.js
# A Windows checkout with core.autocrlf can hand these over with CRLF line ends (.gitattributes
# asks git not to), and sh and make both choke on the CR. The phy's stand-in is a phy that handles
# no packets, which is all kismet_server.cc needs of it, with an empty decoder and web UI module.
RUN sed -i 's/\r$//' /src/esp32c5/kismet/add-to-kismet.sh /src/esp32c5/kismet/capture_esp32c5/Makefile.in \
    && cd /src/esp32c5/kismet \
    && echo 'int main(void) { return 0; }' > capture_esp32c5/capture_esp32c5.c \
    && printf '%s\n' '#include "phyhandler.h"' \
        'class kis_itsg5_phy : public kis_phy_handler {' \
        'public:' \
        '    kis_itsg5_phy(int in_phyid = -1) : kis_phy_handler(in_phyid) { }' \
        '    kis_phy_handler *create_phy_handler(int in_phyid) override { return new kis_itsg5_phy(in_phyid); }' \
        '};' > phy_itsg5.h \
    && mkdir -p http_data/js \
    && : > phy_itsg5.cc && : > its_decode.h && : > its_decode.c && : > http_data/js/kismet.ui.itsg5.js \
    && sh add-to-kismet.sh /src/kismet

# The optional pieces left out are hardware this image is not for (SDRs, Ubertooth, bladeRF)
# or host services a container does not have (NetworkManager, lm-sensors, MQTT).
WORKDIR /src/kismet
RUN ./configure --prefix=/usr --sysconfdir=/etc/kismet --localstatedir=/var \
        --disable-python-tools --disable-librtlsdr --disable-ubertooth --disable-bladerf \
        --disable-btgeiger --disable-libnm --disable-lmsensors --disable-mosquitto \
    && jobs=${JOBS:-$(awk -v cores="$(nproc)" '/^MemAvailable:/ { \
            j = int($2 / 1500000); if (j > cores) j = cores; if (j > 4) j = 4; if (j < 1) j = 1; \
            print j }' /proc/meminfo)} \
    && echo "building with -j$jobs" && echo "$jobs" > /src/jobs \
    && make -j"$jobs"

# The ITS-G5 phy itself, and the ADS-B phy's extension and the RADIOSONDE and IRIDIUM phys, the
# same way.
# add-to-kismet.sh, run again, copies the files that differ from the stand-ins into the tree, with
# a new time, which is what make goes by: it compiles them and what includes their headers
# (kismet_server.cc; phy_adsb.cc and datasource_rtladsb.cc, by phy_adsb.h), and links kismet
# again, with as many compilers as above (/src/jobs), and leaves the rest of Kismet as it is.
COPY kismet/its_decode.h kismet/its_decode.c kismet/phy_itsg5.h kismet/phy_itsg5.cc /src/esp32c5/kismet/
COPY kismet/adsb_ext_records.h kismet/phy_adsb_ext.h kismet/phy_adsb_ext.cc /src/esp32c5/kismet/
COPY kismet/radiosonde_records.h kismet/phy_radiosonde.h kismet/phy_radiosonde.cc /src/esp32c5/kismet/
COPY kismet/phy_iridium.h kismet/phy_iridium.cc /src/esp32c5/kismet/
COPY kismet/http_data/js/kismet.ui.itsg5.js /src/esp32c5/kismet/http_data/js/
COPY kismet/http_data/js/kismet.ui.adsb_ext.js kismet/http_data/js/kismet.ui.radiosonde.js \
    kismet/http_data/js/kismet.ui.iridium.js /src/esp32c5/kismet/http_data/js/
RUN sh /src/esp32c5/kismet/add-to-kismet.sh /src/kismet \
    && make -j"$(cat /src/jobs)"

# The helper itself. "clean" first: the copied source can carry an older time than the stand-in's
# object file, and make would then keep the stand-in.
COPY kismet/capture_esp32c5/capture_esp32c5.c capture_esp32c5/
RUN make -C capture_esp32c5 clean \
    && make -C capture_esp32c5 \
    && make install DESTDIR=/out INSTUSR=root INSTGRP=root SUIDGROUP=root

# Kismet compiles with -g and "make install" copies the programs as they are, which makes
# /usr/bin/kismet about 470 MB, nearly all of it debug information, and the image five times the
# size it needs to be (on a Raspberry Pi's SD card, too). --strip-debug keeps the symbol table, so
# a crash backtrace still names the functions. Only ELF files: kismet_server is a shell script.
RUN find /out -type f -perm -u+x -exec sh -c \
        'for f; do if head -c4 "$f" | grep -q ELF; then strip --strip-debug "$f" || exit 1; fi; done' \
        sh {} +

# The Debian packages that hold the shared libraries the installed programs link against, so the
# runtime stage installs exactly those, whatever this Debian release happens to call them.
RUN find /out -type f -perm -u+x -exec ldd {} + 2>/dev/null \
        | awk '/=> \// { print $3 }' | xargs -r readlink -f | sort -u \
        | xargs -r dpkg -S 2>/dev/null | cut -d: -f1 | sort -u > /runtime-packages.txt \
    && cat /runtime-packages.txt

# ------------------------------------------------------------------------------------------------
FROM ${DEBIAN} AS kismet

COPY --from=build /runtime-packages.txt /tmp/
RUN apt-get update \
    && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
        $(cat /tmp/runtime-packages.txt) ca-certificates \
    && rm -rf /var/lib/apt/lists/* /tmp/runtime-packages.txt

COPY --from=build /out/ /
# Logs to /data, and Kismet's other capture helpers masked (the file says why)
COPY docker/kismet_site.conf /etc/kismet/kismet_site.conf
COPY docker/entrypoint.sh /usr/local/bin/esp32c5-kismet
# Both have to start, i.e. find every library they link against. "kismet --version" prints the
# version and then exits with 1, so its output is what is checked; the capture helper's --version
# exits with 0 (its --help exits with 255).
RUN sed -i 's/\r$//' /usr/local/bin/esp32c5-kismet /etc/kismet/kismet_site.conf \
    && chmod 755 /usr/local/bin/esp32c5-kismet \
    && kismet --version | grep '^Kismet ' \
    && kismet_cap_esp32c5 --version

# /data holds the Kismet logs, /root/.kismet the web login, the API keys and session state
VOLUME ["/data", "/root/.kismet"]
WORKDIR /data
# The web UI, the REST API and remote capture (websocket). The legacy TCP remote capture port 3501
# has no authentication and stays on loopback; see kismet_site.conf.
EXPOSE 2501

ENTRYPOINT ["/usr/local/bin/esp32c5-kismet"]
CMD ["kismet"]

LABEL org.opencontainers.image.title="esp32c5-kismet" \
      org.opencontainers.image.description="Kismet with the ESP32-C5 capture source: Wi-Fi 2.4/5 GHz, Zigbee/Thread, BLE advertising and ITS-G5 (V2X, 802.11p) from ESP32-C5 boards" \
      org.opencontainers.image.licenses="GPL-2.0-or-later"

# ------------------------------------------------------------------------------------------------
FROM kismet AS demo

RUN apt-get update \
    && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends python3 \
    && rm -rf /var/lib/apt/lists/*
COPY tools/fake_board.py /opt/esp32c5/fake_board.py
# The radio of the fake board the entrypoint starts on /tmp/esp32c5-demo, as a source named demo
# (wifi, zigbee, btle or its). With it, no boards are looked for; -e ESP32C5_DEMO= turns it off.
ENV ESP32C5_DEMO=wifi

# ------------------------------------------------------------------------------------------------
# A plain "docker build" makes the Kismet image, not the demo
FROM kismet
