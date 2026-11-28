/*
 * The firmware's own code, firmware/main/esp32c5_sniffer.c, built for this machine and run: its tasks (the
 * stream writer, the command reader, the channel hopper and app_main), its Wi-Fi callback and the stream it
 * writes to the USB port, against stand-ins for ESP-IDF, FreeRTOS and NimBLE (fw_host.h). The source is
 * included whole, as it is, so every static of it is the firmware's own. tests/c/run_fw.sh builds this with
 * the address and undefined behaviour sanitizers, and tests/c/test_firmware.py drives it and says what is
 * checked.
 *
 * The tasks are threads, but only one runs at a time, and each until it blocks, as on the single-core
 * ESP32-C5: a task blocks in vTaskDelay, ulTaskNotifyTake, xSemaphoreTake, xRingbufferReceive or
 * usb_serial_jtag_read_bytes, and runs again, the highest priority first, once what it waits for is there or
 * its time is up; a task made, or woken, with a higher priority than the one running takes over at once.
 * The time is esp_timer's and moves only when the script moves it, so a run comes out the same every time.
 * The Wi-Fi driver's callback is called from the script itself, as the driver's task (priority 23) would.
 *
 * The script, on standard input, a command a line; after each, the tasks run until all of them wait:
 *   BOOT wifi|154|ble|its        the radio NVS holds (wifi: nothing stored), then app_main; the first command
 *   T <us>                       the time esp_timer_get_time() gives from now on (echoed: NOW <us>)
 *   RX <text>                    the host sends the line <text>; RXHEX <hex>: the bytes <hex>
 *   CB <type> <rx_ctrl hex> <payload hex>|-
 *                                the driver calls the promiscuous callback the firmware set, with a block of
 *                                exactly rx_ctrl's 64 bytes and the payload, as the driver allocates it;
 *                                CBQ the same, and the tasks wait until after the next command (a burst)
 *   PUT <hex>                    an item put on the ring buffer as it is
 *   FULL 0|1                     the ring buffer takes no item; USBFAIL 0|1: writes to the port time out
 *   NOHEAP 0|1                   heap_caps_get_allocated_size() says 0, a size that bounds nothing
 *   PHYFAIL <MHz>|0              phy_change_channel() fails for that frequency (0: for none)
 *   LAYOUT <rx_ctrl hex>         prints the rx_ctrl fields the firmware reads
 * What the firmware does, a line each:
 *   USB <hex>                    a write to the USB port, the capture stream
 *   ITEM <hex>                   an item put on the ring buffer
 *   FILTER <hex>, CTRL <hex>     the promiscuous filter, the control frame filter set
 *   PROMISC 0|1, PHY11P <enable> <mode>, PHYCH <MHz>, WIFICH <channel>, BAND <mode>
 *   LOG <E|W|I> <text>           a log line (UART0)
 *   NVS <value>, RESTART
 * and END when the script is done.
 */
#define _GNU_SOURCE
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <malloc.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

#define app_main fw_app_main
#include "../../firmware/main/esp32c5_sniffer.c"
#undef app_main

static void hex_line(const char *kind, const void *data, size_t n) {
    const uint8_t *p = data;

    printf("%s ", kind);
    for (size_t i = 0; i < n; i++)
        printf("%02x", p[i]);
    printf("\n");
}

static void die(const char *what) {
    printf("ABORT %s\n", what);
    fflush(stdout);
    fprintf(stderr, "test_firmware: %s\n", what);
    abort();
}

/* ---------------------------------------------------------------------------------------------
 * Tasks: one runs at a time, holding g_cpu; the script's thread runs when none does
 * ------------------------------------------------------------------------------------------- */

enum wait_kind { W_READY, W_DELAY, W_NOTIFY, W_MUTEX, W_RING, W_USB_READ };

struct fw_task {
    pthread_t thread;
    TaskFunction_t fn;
    void *arg;
    char name[24];
    UBaseType_t priority;
    enum wait_kind wait;
    int64_t until;              /* when the wait ends, whatever comes */
    struct fw_ring *ring;       /* W_RING */
    struct fw_queue *mutex;     /* W_MUTEX */
    uint32_t notified;
    pthread_cond_t cv;
    struct fw_task *next;
};

struct fw_item {
    struct fw_item *next;
    uint8_t *data;
    size_t size;
    bool complete;
};

struct fw_ring {
    size_t size, used;
    struct fw_item *head, *tail; /* sent (or being sent) and not yet received, in order */
    struct fw_item *out;         /* received and not yet returned */
};

struct fw_queue {
    size_t item_size;
    bool full;
    uint8_t *slot;
    bool held; /* a mutex */
};

static pthread_mutex_t g_cpu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_script_cv = PTHREAD_COND_INITIALIZER;
static struct fw_task *g_tasks;
static struct fw_task *g_running; /* NULL: the script */
static int64_t g_now;

static uint8_t *g_rx;
static size_t g_rx_len, g_rx_pos;
static bool g_full, g_usb_fail, g_no_heap;
static wifi_promiscuous_cb_t g_promisc_cb;
static int g_nvs_mode = -1;

static int64_t deadline(TickType_t ticks) {
    return ticks == portMAX_DELAY ? INT64_MAX : g_now + (int64_t)ticks * 1000;
}

static bool ring_ready(const struct fw_ring *ring) {
    return ring->head && ring->head->complete;
}

static bool task_ready(const struct fw_task *t) {
    switch (t->wait) {
    case W_READY: return true;
    case W_DELAY: return g_now >= t->until;
    case W_NOTIFY: return t->notified > 0 || g_now >= t->until;
    case W_MUTEX: return !t->mutex->held;
    case W_RING: return ring_ready(t->ring) || g_now >= t->until;
    case W_USB_READ: return g_rx_pos < g_rx_len || g_now >= t->until;
    }
    return false;
}

static struct fw_task *highest_ready(void) {
    struct fw_task *best = NULL;

    for (struct fw_task *t = g_tasks; t; t = t->next) {
        if (t != g_running && task_ready(t) && (!best || t->priority > best->priority))
            best = t;
    }
    return best;
}

/* In a task: wait for kind (and until), letting the script, and through it the other tasks, run */
static void block(enum wait_kind kind, int64_t until) {
    struct fw_task *self = g_running;

    if (!self)
        die("a blocking call outside any task");
    self->wait = kind;
    self->until = until;
    g_running = NULL;
    pthread_cond_signal(&g_script_cv);
    while (g_running != self)
        pthread_cond_wait(&self->cv, &g_cpu);
}

/* In a task: a task of higher priority is ready, so it runs first */
static void maybe_yield(void) {
    struct fw_task *t = highest_ready();

    if (g_running && t && t->priority > g_running->priority)
        block(W_READY, 0);
}

static void *task_entry(void *arg) {
    struct fw_task *self = arg;

    pthread_mutex_lock(&g_cpu);
    while (g_running != self)
        pthread_cond_wait(&self->cv, &g_cpu);
    self->fn(self->arg);
    die("a task returned");
    return NULL;
}

/* The script's side: run the tasks until every one of them waits */
static void settle(void) {
    for (unsigned n = 0;; n++) {
        struct fw_task *t = highest_ready();

        if (!t)
            return;
        if (n > 1000000)
            die("a task never waits");
        g_running = t;
        pthread_cond_signal(&t->cv);
        while (g_running != NULL)
            pthread_cond_wait(&g_script_cv, &g_cpu);
    }
}

BaseType_t xTaskCreate(TaskFunction_t fn, const char *name, uint32_t stack_depth, void *arg, UBaseType_t priority,
                       TaskHandle_t *created) {
    struct fw_task *t = calloc(1, sizeof(*t));
    struct fw_task **tail = &g_tasks;

    if (!t)
        die("out of memory");
    t->fn = fn;
    t->arg = arg;
    snprintf(t->name, sizeof(t->name), "%s", name);
    t->priority = priority;
    t->wait = W_READY;
    pthread_cond_init(&t->cv, NULL);
    while (*tail)
        tail = &(*tail)->next;
    *tail = t;
    if (pthread_create(&t->thread, NULL, task_entry, t) != 0)
        die("pthread_create");
    if (created)
        *created = t;
    maybe_yield();
    return pdTRUE;
}

void vTaskDelay(TickType_t ticks) {
    int64_t until = deadline(ticks);

    while (g_now < until)
        block(W_DELAY, until);
}

BaseType_t xTaskNotifyGive(TaskHandle_t task) {
    if (task) {
        task->notified++;
        maybe_yield();
    }
    return pdTRUE;
}

uint32_t ulTaskNotifyTake(BaseType_t clear_on_exit, TickType_t ticks) {
    int64_t until = deadline(ticks);

    for (;;) {
        struct fw_task *self = g_running;
        if (self && self->notified) {
            uint32_t value = self->notified;
            self->notified = clear_on_exit ? 0 : value - 1;
            return value;
        }
        if (g_now >= until)
            return 0;
        block(W_NOTIFY, until);
    }
}

QueueHandle_t xQueueCreate(UBaseType_t length, UBaseType_t item_size) {
    struct fw_queue *q = calloc(1, sizeof(*q));

    if (!q || length != 1 || !(q->slot = calloc(1, item_size)))
        die("xQueueCreate: one item only");
    q->item_size = item_size;
    return q;
}

BaseType_t xQueueOverwrite(QueueHandle_t queue, const void *item) {
    memcpy(queue->slot, item, queue->item_size);
    queue->full = true;
    return pdTRUE;
}

BaseType_t xQueueReceive(QueueHandle_t queue, void *item, TickType_t ticks) {
    if (queue->full) {
        memcpy(item, queue->slot, queue->item_size);
        queue->full = false;
        return pdTRUE;
    }
    if (ticks != 0)
        die("xQueueReceive: only without waiting");
    return pdFALSE;
}

SemaphoreHandle_t xSemaphoreCreateMutex(void) {
    struct fw_queue *m = calloc(1, sizeof(*m));

    if (!m)
        die("out of memory");
    return m;
}

BaseType_t xSemaphoreTake(SemaphoreHandle_t mutex, TickType_t ticks) {
    while (mutex->held) {
        if (ticks != portMAX_DELAY)
            die("xSemaphoreTake: only for good");
        g_running->mutex = mutex;
        block(W_MUTEX, INT64_MAX);
    }
    mutex->held = true;
    return pdTRUE;
}

BaseType_t xSemaphoreGive(SemaphoreHandle_t mutex) {
    mutex->held = false;
    maybe_yield();
    return pdTRUE;
}

/* ---------------------------------------------------------------------------------------------
 * The ring buffer, no-split: whole items in order, each costing its 8-byte header and its size rounded
 * up to 4 bytes, none larger than half the buffer less a header. Each item is a block of its own size,
 * so the sanitizer sees a write past it.
 * ------------------------------------------------------------------------------------------- */

static size_t item_cost(size_t size) {
    return 8 + ((size + 3) & ~(size_t)3);
}

RingbufHandle_t xRingbufferCreate(size_t size, RingbufferType_t type) {
    struct fw_ring *ring = calloc(1, sizeof(*ring));

    if (!ring || type != RINGBUF_TYPE_NOSPLIT)
        die("xRingbufferCreate: no-split only");
    ring->size = size;
    return ring;
}

BaseType_t xRingbufferSendAcquire(RingbufHandle_t ring, void **item, size_t size, TickType_t ticks) {
    struct fw_item *it;

    if (ticks != 0)
        die("xRingbufferSendAcquire: only without waiting");
    if (g_full || size > ring->size / 2 - 8 || ring->used + item_cost(size) > ring->size)
        return pdFALSE;
    if (!(it = calloc(1, sizeof(*it))) || !(it->data = malloc(size ? size : 1)))
        die("out of memory");
    it->size = size;
    ring->used += item_cost(size);
    if (ring->tail)
        ring->tail->next = it;
    else
        ring->head = it;
    ring->tail = it;
    *item = it->data;
    return pdTRUE;
}

BaseType_t xRingbufferSendComplete(RingbufHandle_t ring, void *item) {
    for (struct fw_item *it = ring->head; it; it = it->next) {
        if (it->data == item) {
            it->complete = true;
            hex_line("ITEM", it->data, it->size);
            maybe_yield();
            return pdTRUE;
        }
    }
    die("xRingbufferSendComplete: not an item acquired");
    return pdFALSE;
}

BaseType_t xRingbufferSend(RingbufHandle_t ring, const void *item, size_t size, TickType_t ticks) {
    void *p;

    if (xRingbufferSendAcquire(ring, &p, size, ticks) != pdTRUE)
        return pdFALSE;
    memcpy(p, item, size);
    return xRingbufferSendComplete(ring, p);
}

BaseType_t xRingbufferSendFromISR(RingbufHandle_t ring, const void *item, size_t size, BaseType_t *woken) {
    *woken = pdFALSE;
    return xRingbufferSend(ring, item, size, 0);
}

void *xRingbufferReceive(RingbufHandle_t ring, size_t *size, TickType_t ticks) {
    int64_t until = deadline(ticks);

    for (;;) {
        if (ring_ready(ring)) {
            struct fw_item *it = ring->head;
            ring->head = it->next;
            if (!ring->head)
                ring->tail = NULL;
            it->next = ring->out;
            ring->out = it;
            *size = it->size;
            return it->data;
        }
        if (g_now >= until)
            return NULL;
        g_running->ring = ring;
        block(W_RING, until);
    }
}

void vRingbufferReturnItem(RingbufHandle_t ring, void *item) {
    for (struct fw_item **pp = &ring->out; *pp; pp = &(*pp)->next) {
        struct fw_item *it = *pp;
        if (it->data == item) {
            *pp = it->next;
            ring->used -= item_cost(it->size);
            free(it->data);
            free(it);
            return;
        }
    }
    die("vRingbufferReturnItem: not an item received");
}

/* ---------------------------------------------------------------------------------------------
 * The rest of ESP-IDF, NimBLE and the PHY library: what the firmware asks is printed
 * ------------------------------------------------------------------------------------------- */

const char *esp_err_to_name(esp_err_t err) {
    return err == ESP_OK ? "ESP_OK" : err == ESP_FAIL ? "ESP_FAIL" : "ESP_ERR";
}

void fw_check_failed(esp_err_t err, const char *expr) {
    printf("LOG E ESP_ERROR_CHECK failed: %s = %d\n", expr, err);
    die("ESP_ERROR_CHECK");
}

esp_err_t fw_check_logged(esp_err_t err, const char *expr) {
    if (err != ESP_OK)
        printf("LOG E %s = %d\n", expr, err);
    return err;
}

void fw_log(char level, const char *tag, const char *fmt, ...) {
    va_list ap;

    (void)tag;
    printf("LOG %c ", level);
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
}

size_t fw_strlcpy(char *dst, const char *src, size_t size) {
    size_t n = strlen(src);

    if (size) {
        size_t k = n < size - 1 ? n : size - 1;
        memcpy(dst, src, k);
        dst[k] = '\0';
    }
    return n;
}

int64_t esp_timer_get_time(void) {
    return g_now;
}

/* The size of the block malloc gave (the sanitizer's malloc gives it exact), or 0 (NOHEAP 1) */
size_t heap_caps_get_allocated_size(void *ptr) {
    return g_no_heap ? 0 : malloc_usable_size(ptr);
}

void esp_restart(void) {
    printf("RESTART\n");
    fflush(stdout);
    _exit(0);
}

void esp_rom_install_channel_putc(int channel, void (*putc)(char c)) {
    (void)channel;
    (void)putc;
}

esp_err_t esp_event_loop_create_default(void) {
    return ESP_OK;
}

esp_err_t nvs_flash_init(void) {
    return ESP_OK;
}

esp_err_t nvs_flash_erase(void) {
    return ESP_OK;
}

esp_err_t nvs_open(const char *name, nvs_open_mode_t mode, nvs_handle_t *handle) {
    *handle = 1;
    return (mode == NVS_READONLY && g_nvs_mode < 0) ? ESP_ERR_NVS_NOT_FOUND : ESP_OK;
}

esp_err_t nvs_get_u8(nvs_handle_t handle, const char *key, uint8_t *value) {
    if (g_nvs_mode < 0)
        return ESP_ERR_NVS_NOT_FOUND;
    *value = (uint8_t)g_nvs_mode;
    return ESP_OK;
}

esp_err_t nvs_set_u8(nvs_handle_t handle, const char *key, uint8_t value) {
    g_nvs_mode = value;
    printf("NVS %u\n", value);
    return ESP_OK;
}

esp_err_t nvs_commit(nvs_handle_t handle) {
    return ESP_OK;
}

void nvs_close(nvs_handle_t handle) {
}

esp_err_t usb_serial_jtag_driver_install(usb_serial_jtag_driver_config_t *config) {
    return ESP_OK;
}

int usb_serial_jtag_read_bytes(void *buf, uint32_t length, TickType_t ticks) {
    int64_t until = deadline(ticks);

    for (;;) {
        if (g_rx_pos < g_rx_len) {
            size_t n = g_rx_len - g_rx_pos < length ? g_rx_len - g_rx_pos : length;
            memcpy(buf, g_rx + g_rx_pos, n);
            g_rx_pos += n;
            return (int)n;
        }
        if (g_now >= until)
            return 0;
        block(W_USB_READ, until);
    }
}

int usb_serial_jtag_write_bytes(const void *src, size_t size, TickType_t ticks) {
    if (g_usb_fail)
        return 0;
    hex_line("USB", src, size);
    return (int)size;
}

static wifi_promiscuous_filter_t g_filter, g_ctrl_filter;
static wifi_band_mode_t g_band = WIFI_BAND_MODE_2G_ONLY;

esp_err_t esp_wifi_init(const wifi_init_config_t *config) {
    return ESP_OK;
}

esp_err_t esp_wifi_set_storage(wifi_storage_t storage) {
    return ESP_OK;
}

esp_err_t esp_wifi_set_mode(wifi_mode_t mode) {
    return mode == WIFI_MODE_NULL ? ESP_OK : ESP_FAIL; /* receive only */
}

esp_err_t esp_wifi_start(void) {
    return ESP_OK;
}

esp_err_t esp_wifi_stop(void) {
    printf("WIFISTOP\n");
    return ESP_OK;
}

esp_err_t esp_wifi_get_band_mode(wifi_band_mode_t *band_mode) {
    *band_mode = g_band;
    return ESP_OK;
}

esp_err_t esp_wifi_set_band_mode(wifi_band_mode_t band_mode) {
    g_band = band_mode;
    printf("BAND %d\n", (int)band_mode);
    return ESP_OK;
}

esp_err_t esp_wifi_get_country(wifi_country_t *country) {
    memset(country, 0, sizeof(*country));
    country->policy = WIFI_COUNTRY_POLICY_AUTO;
    return ESP_OK;
}

esp_err_t esp_wifi_set_country_code(const char *country, bool ieee80211d_enabled) {
    return ESP_OK;
}

esp_err_t esp_wifi_set_channel(uint8_t primary, wifi_second_chan_t second) {
    printf("WIFICH %u\n", primary);
    return ESP_OK;
}

esp_err_t esp_wifi_set_promiscuous_filter(const wifi_promiscuous_filter_t *filter) {
    g_filter = *filter;
    printf("FILTER %08x\n", (unsigned)filter->filter_mask);
    return ESP_OK;
}

esp_err_t esp_wifi_get_promiscuous_filter(wifi_promiscuous_filter_t *filter) {
    *filter = g_filter;
    return ESP_OK;
}

esp_err_t esp_wifi_set_promiscuous_ctrl_filter(const wifi_promiscuous_filter_t *filter) {
    g_ctrl_filter = *filter;
    printf("CTRL %08x\n", (unsigned)filter->filter_mask);
    return ESP_OK;
}

esp_err_t esp_wifi_get_promiscuous_ctrl_filter(wifi_promiscuous_filter_t *filter) {
    *filter = g_ctrl_filter;
    return ESP_OK;
}

esp_err_t esp_wifi_set_promiscuous_rx_cb(wifi_promiscuous_cb_t cb) {
    g_promisc_cb = cb;
    return ESP_OK;
}

esp_err_t esp_wifi_set_promiscuous(bool enable) {
    printf("PROMISC %d\n", enable ? 1 : 0);
    return ESP_OK;
}

#if CONFIG_SOC_WIFI_SUPPORT_5G
int phy_11p_set(int enable, int mode) {
    printf("PHY11P %d %d\n", enable, mode);
    return 0;
}

static int g_phy_fail_mhz;

int phy_change_channel(int freq_mhz, int ignored1, int ignored2, int bandwidth) {
    printf("PHYCH %d\n", freq_mhz);
    return freq_mhz == g_phy_fail_mhz ? -1 : 0;
}
#endif

esp_err_t esp_ieee802154_enable(void) {
    return ESP_OK;
}

esp_err_t esp_ieee802154_disable(void) {
    return ESP_OK;
}

esp_err_t esp_ieee802154_set_promiscuous(bool enable) {
    return ESP_OK;
}

esp_err_t esp_ieee802154_set_coordinator(bool enable) {
    return ESP_OK;
}

esp_err_t esp_ieee802154_set_rx_when_idle(bool enable) {
    return ESP_OK;
}

esp_err_t esp_ieee802154_set_channel(uint8_t channel) {
    return ESP_OK;
}

esp_err_t esp_ieee802154_receive(void) {
    return ESP_OK;
}

/* The script never sends TXTEST; were it to, nothing is sent here either */
esp_err_t esp_ieee802154_transmit(const uint8_t *frame, bool cca) {
    printf("LOG E esp_ieee802154_transmit refused by the test\n");
    return ESP_FAIL;
}

esp_err_t esp_ieee802154_receive_handle_done(const uint8_t *frame) {
    return ESP_OK;
}

struct ble_hs_cfg ble_hs_cfg;

int ble_gap_disc(uint8_t own_addr_type, int32_t duration_ms, const struct ble_gap_disc_params *params,
                 ble_gap_event_fn *cb, void *cb_arg) {
    printf("BLESCAN passive %d\n", params->passive);
    return 0;
}

int ble_gap_disc_cancel(void) {
    return 0;
}

esp_err_t nimble_port_init(void) {
    return ESP_OK;
}

void nimble_port_run(void) {
}

int nimble_port_stop(void) {
    return 0;
}

/* The host task is not run: the controller is "ready" at once */
void nimble_port_freertos_init(TaskFunction_t host_task) {
    if (ble_hs_cfg.sync_cb)
        ble_hs_cfg.sync_cb();
}

void nimble_port_freertos_deinit(void) {
}

/* ---------------------------------------------------------------------------------------------
 * The script
 * ------------------------------------------------------------------------------------------- */

static void main_task(void *arg) {
    fw_app_main();
}

static size_t unhex(const char *h, uint8_t **out) {
    size_t n = strlen(h) / 2;
    uint8_t *p = malloc(n ? n : 1);

    if (!p)
        die("out of memory");
    for (size_t i = 0; i < n; i++) {
        unsigned v;
        if (sscanf(h + 2 * i, "%2x", &v) != 1)
            die("bad hex");
        p[i] = (uint8_t)v;
    }
    *out = p;
    return n;
}

static void rx_append(const uint8_t *p, size_t n) {
    uint8_t *grown = realloc(g_rx, g_rx_len + n);

    if (!grown)
        die("out of memory");
    g_rx = grown;
    memcpy(g_rx + g_rx_len, p, n);
    g_rx_len += n;
}

static void callback(char *args) {
    char *save = NULL;
    char *type = strtok_r(args, " ", &save);
    char *rx = strtok_r(NULL, " ", &save);
    char *payload = strtok_r(NULL, " ", &save);
    uint8_t *rx_bytes, *pl = NULL;
    size_t rx_n, pl_n = 0;

    if (!type || !rx || !payload)
        die("CB <type> <rx_ctrl hex> <payload hex>|-");
    rx_n = unhex(rx, &rx_bytes);
    if (strcmp(payload, "-") != 0)
        pl_n = unhex(payload, &pl);
    /* The driver's block: rx_ctrl, then the octets it has, nothing more */
    uint8_t *buf = malloc(sizeof(wifi_pkt_rx_ctrl_t) + pl_n);
    if (!buf)
        die("out of memory");
    memset(buf, 0, sizeof(wifi_pkt_rx_ctrl_t));
    memcpy(buf, rx_bytes, rx_n < sizeof(wifi_pkt_rx_ctrl_t) ? rx_n : sizeof(wifi_pkt_rx_ctrl_t));
    if (pl_n)
        memcpy(buf + sizeof(wifi_pkt_rx_ctrl_t), pl, pl_n);
    if (!g_promisc_cb)
        die("CB: the firmware set no promiscuous callback");
    g_promisc_cb(buf, (wifi_promiscuous_pkt_type_t)atoi(type));
    free(buf);
    free(rx_bytes);
    free(pl);
}

static void layout(const char *hex) {
    uint8_t *b;
    wifi_pkt_rx_ctrl_t rx;

    memset(&rx, 0, sizeof(rx));
    size_t n = unhex(hex, &b);
    memcpy(&rx, b, n < sizeof(rx) ? n : sizeof(rx));
    free(b);
    printf("LAYOUT rssi %d rate %u noise_floor %d channel %u cur_bb_format %u sig_len %u dump_len %u rx_state %u\n",
           (int)rx.rssi, (unsigned)rx.rate, (int)rx.noise_floor, (unsigned)rx.channel,
#if CONFIG_SOC_WIFI_HE_SUPPORT
           (unsigned)rx.cur_bb_format,
#else
           0u,
#endif
           (unsigned)rx.sig_len, (unsigned)rx.dump_len, (unsigned)rx.rx_state);
}

int main(void) {
    char *line = NULL;
    size_t cap = 0;
    ssize_t len;
    bool booted = false;

    setvbuf(stdout, NULL, _IOLBF, 0);
    pthread_mutex_lock(&g_cpu);
    while ((len = getline(&line, &cap, stdin)) >= 0) {
        line[strcspn(line, "\r\n")] = '\0';
        if (strncmp(line, "BOOT ", 5) == 0) {
            const char *m = line + 5;
            if (booted)
                die("BOOT twice");
            booted = true;
            g_nvs_mode = strcmp(m, "its") == 0 ? SNIFFER_MODE_ITS : strcmp(m, "ble") == 0 ? SNIFFER_MODE_BLE
                         : strcmp(m, "154") == 0 ? SNIFFER_MODE_154 : -1;
            xTaskCreate(main_task, "main", 3584, NULL, 1, NULL);
        } else if (strncmp(line, "T ", 2) == 0) {
            int64_t t = strtoll(line + 2, NULL, 10);
            if (t < g_now)
                die("T: the time goes forward only");
            g_now = t;
            printf("NOW %lld\n", (long long)t);
        } else if (strncmp(line, "RX ", 3) == 0) {
            rx_append((const uint8_t *)line + 3, strlen(line + 3));
            rx_append((const uint8_t *)"\n", 1);
        } else if (strncmp(line, "RXHEX ", 6) == 0) {
            uint8_t *p;
            size_t n = unhex(line + 6, &p);
            rx_append(p, n);
            free(p);
        } else if (strncmp(line, "CB ", 3) == 0) {
            callback(line + 3);
        } else if (strncmp(line, "CBQ ", 4) == 0) {
            callback(line + 4);
            continue;
        } else if (strncmp(line, "PUT ", 4) == 0) {
            uint8_t *p;
            size_t n = unhex(line + 4, &p);
            if (xRingbufferSend(s_ringbuf, p, n, 0) != pdTRUE)
                printf("PUTFAIL\n");
            free(p);
        } else if (strncmp(line, "FULL ", 5) == 0) {
            g_full = atoi(line + 5) != 0;
        } else if (strncmp(line, "NOHEAP ", 7) == 0) {
            g_no_heap = atoi(line + 7) != 0;
        } else if (strncmp(line, "PHYFAIL ", 8) == 0) {
#if CONFIG_SOC_WIFI_SUPPORT_5G
            g_phy_fail_mhz = atoi(line + 8);
#endif
        } else if (strncmp(line, "USBFAIL ", 8) == 0) {
            g_usb_fail = atoi(line + 8) != 0;
        } else if (strncmp(line, "LAYOUT ", 7) == 0) {
            layout(line + 7);
        } else if (line[0] != '\0' && line[0] != '#') {
            die("unknown command");
        }
        if (booted)
            settle();
    }
    printf("END\n");
    fflush(stdout);
    _exit(0);
}
