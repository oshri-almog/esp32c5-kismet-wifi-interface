/*
 * What firmware/main/esp32c5_sniffer.c needs of ESP-IDF, FreeRTOS and NimBLE, for building that file on
 * this machine: tests/c/test_firmware.c includes the firmware's source as it is, and tests/c/run_fw.sh
 * makes each header the firmware includes ("sdkconfig.h", "esp_wifi.h", "freertos/ringbuf.h" ...) a
 * one-line file that includes this one. Written for the test from the documented interfaces, with only
 * the names, values and layouts the firmware relies on; the functions are test_firmware.c's.
 *
 * The configuration is sdkconfig.defaults' (the one firmware/build_c5 has), or with FW_TARGET_S3 the
 * ESP32-S3's (sdkconfig.defaults.esp32s3: no 5 GHz, no 802.15.4, no HE), and FW_NO_CTRL builds the
 * menuconfig variant without control frames.
 */
#ifndef FW_HOST_H
#define FW_HOST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* ---- sdkconfig.h ---- */
#ifdef FW_TARGET_S3
#define CONFIG_SOC_WIFI_SUPPORT_5G 0
#define CONFIG_SOC_WIFI_HE_SUPPORT 0
#define CONFIG_SOC_IEEE802154_SUPPORTED 0
#define CONFIG_SNIFFER_BAND_2G 1
#else
#define CONFIG_SOC_WIFI_SUPPORT_5G 1
#define CONFIG_SOC_WIFI_HE_SUPPORT 1
#define CONFIG_SOC_IEEE802154_SUPPORTED 1
#define CONFIG_SNIFFER_BAND_DUAL 1
#endif
#define CONFIG_SOC_USB_SERIAL_JTAG_SUPPORTED 1
#define CONFIG_SNIFFER_HOP_INTERVAL_MS 250
#define CONFIG_SNIFFER_START_CHANNEL 6
#define CONFIG_SNIFFER_2G_MAX_CHANNEL 13
#define CONFIG_SNIFFER_LINKTYPE_RADIOTAP 1
#ifdef FW_NO_CTRL
#define CONFIG_SNIFFER_CAPTURE_CTRL_FRAMES 0
#else
#define CONFIG_SNIFFER_CAPTURE_CTRL_FRAMES 1
#endif
#define CONFIG_SNIFFER_RINGBUF_SIZE 65536
#define CONFIG_SNIFFER_USB_TX_BUF_SIZE 32768

/* ---- esp_err.h, esp_attr.h, esp_log.h ---- */
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL (-1)
#define ESP_ERR_NVS_NOT_FOUND 0x1102
#define ESP_ERR_NVS_NO_FREE_PAGES 0x110d
#define ESP_ERR_NVS_NEW_VERSION_FOUND 0x1110
const char *esp_err_to_name(esp_err_t err);
void fw_check_failed(esp_err_t err, const char *expr);
esp_err_t fw_check_logged(esp_err_t err, const char *expr);
#define ESP_ERROR_CHECK(x) do { esp_err_t fw_rc_ = (x); if (fw_rc_ != ESP_OK) fw_check_failed(fw_rc_, #x); } while (0)
#define ESP_ERROR_CHECK_WITHOUT_ABORT(x) fw_check_logged((x), #x)
#define IRAM_ATTR

void fw_log(char level, const char *tag, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
#define ESP_LOGE(tag, ...) fw_log('E', tag, __VA_ARGS__)
#define ESP_LOGW(tag, ...) fw_log('W', tag, __VA_ARGS__)
#define ESP_LOGI(tag, ...) fw_log('I', tag, __VA_ARGS__)

/* Not in every C library; the firmware's only use is the nonce */
size_t fw_strlcpy(char *dst, const char *src, size_t size);
#define strlcpy fw_strlcpy

/* ---- FreeRTOS: one tick a millisecond ---- */
typedef int BaseType_t;
typedef unsigned int UBaseType_t;
typedef uint32_t TickType_t;
#define pdTRUE 1
#define pdFALSE 0
#define portMAX_DELAY ((TickType_t)0xffffffffu)
#define pdMS_TO_TICKS(ms) ((TickType_t)(ms))
#define portYIELD_FROM_ISR() ((void)0)

typedef struct fw_task *TaskHandle_t;
typedef void (*TaskFunction_t)(void *);
BaseType_t xTaskCreate(TaskFunction_t fn, const char *name, uint32_t stack_depth, void *arg, UBaseType_t priority,
                       TaskHandle_t *created);
void vTaskDelay(TickType_t ticks);
BaseType_t xTaskNotifyGive(TaskHandle_t task);
uint32_t ulTaskNotifyTake(BaseType_t clear_on_exit, TickType_t ticks);

typedef struct fw_queue *QueueHandle_t;
typedef struct fw_queue *SemaphoreHandle_t;
QueueHandle_t xQueueCreate(UBaseType_t length, UBaseType_t item_size);
BaseType_t xQueueOverwrite(QueueHandle_t queue, const void *item);
BaseType_t xQueueReceive(QueueHandle_t queue, void *item, TickType_t ticks);
SemaphoreHandle_t xSemaphoreCreateMutex(void);
BaseType_t xSemaphoreTake(SemaphoreHandle_t mutex, TickType_t ticks);
BaseType_t xSemaphoreGive(SemaphoreHandle_t mutex);

typedef struct fw_ring *RingbufHandle_t;
typedef enum { RINGBUF_TYPE_NOSPLIT = 0, RINGBUF_TYPE_ALLOWSPLIT, RINGBUF_TYPE_BYTEBUF } RingbufferType_t;
RingbufHandle_t xRingbufferCreate(size_t size, RingbufferType_t type);
BaseType_t xRingbufferSendAcquire(RingbufHandle_t ring, void **item, size_t size, TickType_t ticks);
BaseType_t xRingbufferSendComplete(RingbufHandle_t ring, void *item);
BaseType_t xRingbufferSend(RingbufHandle_t ring, const void *item, size_t size, TickType_t ticks);
BaseType_t xRingbufferSendFromISR(RingbufHandle_t ring, const void *item, size_t size, BaseType_t *woken);
void *xRingbufferReceive(RingbufHandle_t ring, size_t *size, TickType_t ticks);
void vRingbufferReturnItem(RingbufHandle_t ring, void *item);

/* ---- esp_timer.h, esp_system.h, esp_rom_sys.h, esp_event.h ---- */
int64_t esp_timer_get_time(void);
void esp_restart(void) __attribute__((noreturn));

/* ---- esp_heap_caps.h ---- */
size_t heap_caps_get_allocated_size(void *ptr);
void esp_rom_install_channel_putc(int channel, void (*putc)(char c));
esp_err_t esp_event_loop_create_default(void);

/* ---- nvs.h, nvs_flash.h ---- */
typedef uint32_t nvs_handle_t;
typedef enum { NVS_READONLY, NVS_READWRITE } nvs_open_mode_t;
esp_err_t nvs_flash_init(void);
esp_err_t nvs_flash_erase(void);
esp_err_t nvs_open(const char *name, nvs_open_mode_t mode, nvs_handle_t *handle);
esp_err_t nvs_get_u8(nvs_handle_t handle, const char *key, uint8_t *value);
esp_err_t nvs_set_u8(nvs_handle_t handle, const char *key, uint8_t value);
esp_err_t nvs_commit(nvs_handle_t handle);
void nvs_close(nvs_handle_t handle);

/* ---- driver/usb_serial_jtag.h ---- */
typedef struct {
    uint32_t tx_buffer_size;
    uint32_t rx_buffer_size;
} usb_serial_jtag_driver_config_t;
esp_err_t usb_serial_jtag_driver_install(usb_serial_jtag_driver_config_t *config);
int usb_serial_jtag_read_bytes(void *buf, uint32_t length, TickType_t ticks);
int usb_serial_jtag_write_bytes(const void *src, size_t size, TickType_t ticks);

/* ---- esp_wifi.h ---- */
typedef enum { WIFI_PKT_MGMT, WIFI_PKT_CTRL, WIFI_PKT_DATA, WIFI_PKT_MISC } wifi_promiscuous_pkt_type_t;
#define WIFI_PROMIS_FILTER_MASK_MGMT (1)
#define WIFI_PROMIS_FILTER_MASK_CTRL (1 << 1)
#define WIFI_PROMIS_FILTER_MASK_DATA (1 << 2)
#define WIFI_PROMIS_FILTER_MASK_MISC (1 << 3)
#define WIFI_PROMIS_FILTER_MASK_DATA_MPDU (1 << 4)
#define WIFI_PROMIS_FILTER_MASK_DATA_AMPDU (1 << 5)
#define WIFI_PROMIS_FILTER_MASK_FCSFAIL (1 << 6)
#define WIFI_PROMIS_CTRL_FILTER_MASK_ALL (0xFF800000)
typedef struct {
    uint32_t filter_mask;
} wifi_promiscuous_filter_t;

/* The driver's 64-byte rx_ctrl, the fields the firmware reads where the ESP32-C5's (MAC version 3, ESP-IDF
 * v5.5.5) has them, as the Firmware-Protocol wiki page and tools/fake_board.py (ngv_rx_ctrl) lay them out.
 * The S3 build gets the same 64 bytes with sig_mode added: a test layout, not that chip's, since nothing of
 * the S3 is compared byte for byte. */
typedef struct __attribute__((packed)) {
    signed rssi : 8;              /* byte 0 */
    unsigned rate : 5;            /* byte 1, bits 0-4: the L-SIG's rate code (or 802.11b's rate) */
    unsigned : 1;
#if CONFIG_SOC_WIFI_HE_SUPPORT
    unsigned : 2;
#else
    unsigned sig_mode : 2;        /* byte 1, bits 6-7: 0 legacy (11a/b/g), 1 HT, 3 VHT */
#endif
    unsigned : 16;                /* bytes 2-3: the L-SIG's LENGTH among them */
    uint8_t fw_reserved_4[16];    /* bytes 4-19: HE-SIG-A, rxend_state (8), timestamp (12-15) */
    signed noise_floor : 8;       /* byte 20 */
    unsigned : 24;
    uint8_t fw_reserved_24[4];
    unsigned channel : 8;         /* byte 28: the driver's channel */
    unsigned : 24;
    uint8_t fw_reserved_32[4];
    unsigned : 12;
    unsigned cur_bb_format : 4;   /* byte 37, bits 4-7 */
    uint8_t fw_reserved_38[18];   /* bytes 38-55: the channel estimate's length (38-39) among them */
    unsigned sig_len : 14;        /* bytes 56-57: the MPDU's length, FCS included */
    unsigned : 2;
    unsigned dump_len : 14;       /* bytes 58-59: the octets of it written, the FCS not counted */
    unsigned : 2;
    unsigned rx_state : 8;        /* byte 60: 0 received, others an error */
    unsigned : 24;
} wifi_pkt_rx_ctrl_t;

typedef struct {
    wifi_pkt_rx_ctrl_t rx_ctrl;
    uint8_t payload[];
} wifi_promiscuous_pkt_t;

typedef void (*wifi_promiscuous_cb_t)(void *buf, wifi_promiscuous_pkt_type_t type);
#define RX_BB_FORMAT_11B 0

typedef struct {
    int unused;
} wifi_init_config_t;
#define WIFI_INIT_CONFIG_DEFAULT() { 0 }
typedef enum { WIFI_STORAGE_FLASH, WIFI_STORAGE_RAM } wifi_storage_t;
typedef enum { WIFI_MODE_NULL = 0, WIFI_MODE_STA, WIFI_MODE_AP, WIFI_MODE_APSTA } wifi_mode_t;
typedef enum { WIFI_SECOND_CHAN_NONE = 0, WIFI_SECOND_CHAN_ABOVE, WIFI_SECOND_CHAN_BELOW } wifi_second_chan_t;
typedef enum { WIFI_COUNTRY_POLICY_AUTO, WIFI_COUNTRY_POLICY_MANUAL } wifi_country_policy_t;
typedef struct {
    char cc[3];
    uint8_t schan;
    uint8_t nchan;
    int8_t max_tx_power;
    wifi_country_policy_t policy;
} wifi_country_t;
typedef enum { WIFI_BAND_MODE_2G_ONLY = 1, WIFI_BAND_MODE_5G_ONLY, WIFI_BAND_MODE_AUTO } wifi_band_mode_t;

esp_err_t esp_wifi_init(const wifi_init_config_t *config);
esp_err_t esp_wifi_set_storage(wifi_storage_t storage);
esp_err_t esp_wifi_set_mode(wifi_mode_t mode);
esp_err_t esp_wifi_start(void);
esp_err_t esp_wifi_stop(void);
esp_err_t esp_wifi_get_band_mode(wifi_band_mode_t *band_mode);
esp_err_t esp_wifi_set_band_mode(wifi_band_mode_t band_mode);
esp_err_t esp_wifi_get_country(wifi_country_t *country);
esp_err_t esp_wifi_set_country_code(const char *country, bool ieee80211d_enabled);
esp_err_t esp_wifi_set_channel(uint8_t primary, wifi_second_chan_t second);
esp_err_t esp_wifi_set_promiscuous_filter(const wifi_promiscuous_filter_t *filter);
esp_err_t esp_wifi_get_promiscuous_filter(wifi_promiscuous_filter_t *filter);
esp_err_t esp_wifi_set_promiscuous_ctrl_filter(const wifi_promiscuous_filter_t *filter);
esp_err_t esp_wifi_get_promiscuous_ctrl_filter(wifi_promiscuous_filter_t *filter);
esp_err_t esp_wifi_set_promiscuous_rx_cb(wifi_promiscuous_cb_t cb);
esp_err_t esp_wifi_set_promiscuous(bool enable);

/* ---- esp_ieee802154.h ---- */
typedef struct {
    bool pending;
    int8_t rssi;
    uint8_t lqi;
    uint64_t timestamp;
    uint8_t channel;
} esp_ieee802154_frame_info_t;
esp_err_t esp_ieee802154_enable(void);
esp_err_t esp_ieee802154_disable(void);
esp_err_t esp_ieee802154_set_promiscuous(bool enable);
esp_err_t esp_ieee802154_set_coordinator(bool enable);
esp_err_t esp_ieee802154_set_rx_when_idle(bool enable);
esp_err_t esp_ieee802154_set_channel(uint8_t channel);
esp_err_t esp_ieee802154_receive(void);
esp_err_t esp_ieee802154_transmit(const uint8_t *frame, bool cca);
esp_err_t esp_ieee802154_receive_handle_done(const uint8_t *frame);
void esp_ieee802154_receive_done(uint8_t *frame, esp_ieee802154_frame_info_t *frame_info);

/* ---- NimBLE: nimble/nimble_port*.h, host/ble_hs.h, host/ble_gap.h ---- */
#define BLE_HCI_ADV_RPT_EVTYPE_ADV_IND 0
#define BLE_HCI_ADV_RPT_EVTYPE_DIR_IND 1
#define BLE_HCI_ADV_RPT_EVTYPE_SCAN_IND 2
#define BLE_HCI_ADV_RPT_EVTYPE_NONCONN_IND 3
#define BLE_HCI_ADV_RPT_EVTYPE_SCAN_RSP 4
#define BLE_ADDR_PUBLIC 0
#define BLE_ADDR_RANDOM 1
#define BLE_ADDR_PUBLIC_ID 2
#define BLE_ADDR_RANDOM_ID 3
#define BLE_OWN_ADDR_PUBLIC 0
#define BLE_HS_FOREVER INT32_MAX
#define BLE_HS_EALREADY 2
#define BLE_GAP_EVENT_DISC 7
typedef struct {
    uint8_t type;
    uint8_t val[6];
} ble_addr_t;
struct ble_gap_disc_desc {
    uint8_t event_type;
    uint8_t length_data;
    ble_addr_t addr;
    int8_t rssi;
    const uint8_t *data;
    ble_addr_t direct_addr;
};
struct ble_gap_event {
    uint8_t type;
    union {
        struct ble_gap_disc_desc disc;
    };
};
struct ble_gap_disc_params {
    uint16_t itvl;
    uint16_t window;
    uint8_t filter_policy;
    uint8_t limited : 1;
    uint8_t passive : 1;
    uint8_t filter_duplicates : 1;
};
typedef int ble_gap_event_fn(struct ble_gap_event *event, void *arg);
int ble_gap_disc(uint8_t own_addr_type, int32_t duration_ms, const struct ble_gap_disc_params *params,
                 ble_gap_event_fn *cb, void *cb_arg);
int ble_gap_disc_cancel(void);
struct ble_hs_cfg {
    void (*sync_cb)(void);
};
extern struct ble_hs_cfg ble_hs_cfg;
esp_err_t nimble_port_init(void);
void nimble_port_run(void);
int nimble_port_stop(void);
void nimble_port_freertos_init(TaskFunction_t host_task);
void nimble_port_freertos_deinit(void);

#endif /* FW_HOST_H */
