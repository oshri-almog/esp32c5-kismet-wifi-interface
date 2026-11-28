# The 802.15.4 (Zigbee/Thread) radio only exists on some targets (C5, C6, H2, C61). On a chip
# without it -- the ESP32-S3, say -- the `ieee802154` component is absent, so requiring it would
# fail the build; the C source compiles out its 802.15.4 paths under CONFIG_SOC_IEEE802154_SUPPORTED.
# Gate on IDF_TARGET, not CONFIG_SOC_IEEE802154_SUPPORTED: the CONFIG_ vars are not yet populated in
# CMake when component requirements are expanded, but IDF_TARGET is -- keep this list in step with
# the chips whose soc_caps set SOC_IEEE802154_SUPPORTED.
set(sniffer_priv_requires esp_wifi esp_event esp_timer esp_ringbuf nvs_flash
                          esp_driver_usb_serial_jtag bt)
if(IDF_TARGET STREQUAL "esp32c5" OR IDF_TARGET STREQUAL "esp32c6"
   OR IDF_TARGET STREQUAL "esp32h2" OR IDF_TARGET STREQUAL "esp32c61")
    list(APPEND sniffer_priv_requires ieee802154)
endif()

idf_component_register(SRCS "esp32c5_sniffer.c"
                       INCLUDE_DIRS "."
                       PRIV_REQUIRES ${sniffer_priv_requires})
