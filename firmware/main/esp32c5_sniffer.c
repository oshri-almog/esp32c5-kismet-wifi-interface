/*
 * ESP32-C5 sniffer firmware: listens with one radio at a time -- Wi-Fi (2.4 and 5 GHz), IEEE 802.15.4
 * (Zigbee, Thread), Bluetooth LE advertising or ITS-G5 (IEEE 802.11p at 5.9 GHz, receive only) -- and
 * streams what it hears as PCAP over the native USB port, to the C helper kismet_cap_esp32c5 or the
 * Python remote helper. Protocol, layouts, log lines:
 * https://github.com/oshri-almog/esp32c5-kismet-wifi-interface/wiki/Firmware-Protocol
 * ESP-IDF port, for the ESP32-C5, of the CprE 543 Arduino sketch (original author: Abir Mojumder), by way
 * of esp32c5-wireshark-sniffer, whose firmware speaks the same protocol.
 *
 * Other targets: the same source also builds for chips without an 802.15.4 radio -- notably the
 * ESP32-S3 (2.4 GHz Wi-Fi + Bluetooth LE, no 5 GHz, no Zigbee/Thread). Everything specific to
 * 802.15.4 is compiled out when CONFIG_SOC_IEEE802154_SUPPORTED is 0, MODE 802154/ZIGBEE/THREAD is
 * then refused, and the 5 GHz band paths are already gated behind CONFIG_SOC_WIFI_SUPPORT_5G. ITS-G5
 * is one of those paths, so MODE ITS is refused as well. Build it with `idf.py set-target esp32s3`
 * (see firmware/README.md); to the Kismet helpers an S3 board is an `esp32c5` source like any other,
 * since they key on the USB-JTAG id and the PCAP stream, not the chip.
 *
 * Data path:  radio driver --sniff_out() / esp_ieee802154_receive_done() / sniff_ble()--> ring buffer
 *             --serial_writer_task()--> USB-Serial-JTAG. Logs go to UART0 (see sdkconfig.defaults), never
 *             to the USB port, because any text inside the stream would corrupt the capture.
 * Host commands (ASCII lines of up to 255 characters; command words in capitals; only START is answered):
 *   START [<unix time in us>|0] [<nonce>] [NGV=OFF|CAND|ALL]
 *                                           restart the stream: "\n<<START>>[ <nonce>]\n" + PCAP global header.
 *                                           A non-zero time makes the packet timestamps wall-clock time, as
 *                                           of when the line was read. NGV= (only after a time and a valid
 *                                           nonce) sets the 802.11bd (NGV) detector for this stream, ITS-G5
 *                                           mode only, and the marker then ends " NGV=OFF|CAND|ALL|NO" (NO:
 *                                           refused). Without it the detector is off; it is never stored.
 *   CHANNELS <spec>                         channels to scan: "6", "1,6,11", "1-11" or "1-13,36,149-165".
 *                                           A list of one channel is a lock. "0", "AUTO" or no argument
 *                                           restores the list from menuconfig. CHANNEL is the same command.
 *                                           In Wi-Fi mode only channels of the bands menuconfig chose.
 *                                           In ITS mode only the even channels 172 to 184; the default is 180.
 *                                           The one channel the radio is locked on already changes nothing.
 *   DWELL <ms>                              time on each channel of a list before the next one, 20 to 60000
 *   MODE WIFI|802154|BLE|ITS                which radio (also ZIGBEE, THREAD; BT, BLUETOOTH; V2X, ITSG5,
 *                                           80211P; in any case). Kept in NVS and applied at boot, so
 *                                           another radio reboots the board.
 *   TXTEST [<n>]                            802.15.4 mode only: transmit n test frames (default 10), 20 ms
 *                                           apart. The only command that makes the board transmit at all;
 *                                           nothing ever transmits at 5.9 GHz.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <inttypes.h>
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/ringbuf.h"
#include "esp_wifi.h"
#if CONFIG_SOC_IEEE802154_SUPPORTED
#include "esp_ieee802154.h"
#endif
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/ble_gap.h"
#include "esp_event.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_system.h"
#include "esp_heap_caps.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "driver/usb_serial_jtag.h"

#if !CONFIG_SOC_USB_SERIAL_JTAG_SUPPORTED
#error "This firmware streams the capture over the USB-Serial-JTAG port, which this target does not have"
#endif

//bounds for the dwell time the host may ask for, in milliseconds
#define MIN_DWELL_MS 20
#define MAX_DWELL_MS 60000

//The line a host waits for, with its own nonce after it, before it reads the PCAP stream that follows
#define START_MARKER "<<START>>"
#define NONCE_MAX_LEN 16

//A host may ask "CAPS" to learn what this board can do before it offers the user a radio. The reply is
//one text line, "<<CAPS>> v=1 chip=<idf-target> radios=<csv>\n", listing the radios this firmware's
//chip can actually capture with. Firmware from before this answers nothing, so a host that hears no
//reply offers every radio as it always has (and the firmware's refusal is the feedback, as before).
#define CAPS_MARKER "<<CAPS>>"
#define CAPS_VERSION 1
#if CONFIG_SOC_IEEE802154_SUPPORTED
#define CAPS_RADIO_154 ",802154"
#else
#define CAPS_RADIO_154 ""
#endif
#if CONFIG_SOC_WIFI_SUPPORT_5G
#define CAPS_RADIO_ITS ",its"
#else
#define CAPS_RADIO_ITS ""
#endif
//Wi-Fi and BLE are on every ESP32 this firmware builds for; 802.15.4 and 5 GHz ITS-G5 are the chip's.
//HaLow (802.11ah) needs a separate MM6108 transceiver and its own firmware, so this build never has it.
#define CAPS_RADIOS "wifi,ble" CAPS_RADIO_154 CAPS_RADIO_ITS

#define FCS_LEN 4
//Longest MPDU 802.11 allows (a VHT/HE A-MSDU; sig_len is 14 bits wide on the ESP32-C5). Such a frame arrives
//in several chained RX buffers, which the driver joins into one payload before it calls the callback.
#define MAX_FRAME_LEN 11454

#define USB_RX_BUF_SIZE 256 //the driver requires more than 64
#define USB_WRITE_TIMEOUT pdMS_TO_TICKS(100)
#define USB_START_TIMEOUT pdMS_TO_TICKS(1000)

static const char *TAG = "sniffer";

//PCAP file format (https://wiki.wireshark.org/Development/LibpcapFileFormat). The ESP32-C5 is little
//endian, so writing these structs as they are gives the byte order the 0xa1b2c3d4 magic number announces.
typedef struct __attribute__((packed)) {
    uint32_t magic_num;     /* with 0xa1b2c3d4 every packet has a timestamp in seconds and microseconds */
    uint16_t version_major; /* major version number */
    uint16_t version_minor; /* minor version number */
    uint32_t thiszone;      /* GMT to local correction */
    uint32_t sigfigs;       /* accuracy of timestamps */
    uint32_t snaplen;       /* max length of captured packets, in octets */
    uint32_t network;       /* data link type */
} pcap_global_hdr_t;

typedef struct __attribute__((packed)) {
    uint32_t ts_sec;
    uint32_t ts_usec;
    uint32_t incl_len; /* number of octets of packet saved in file */
    uint32_t orig_len; /* actual length of packet */
} pcap_rec_hdr_t;

//Radiotap header with the fields Flags, Channel, dBm Antenna Signal and dBm Antenna Noise.
//Fields are aligned to their own size counted from the start of this header, hence the pad byte.
//Wi-Fi mode sends it unless menuconfig asks for plain 802.11; ITS-G5 mode always does.
typedef struct __attribute__((packed)) {
    uint8_t it_version;
    uint8_t it_pad;
    uint16_t it_len;
    uint32_t it_present;
    uint8_t flags;
    uint8_t pad0;
    uint16_t chan_freq;  /* MHz */
    uint16_t chan_flags;
    int8_t dbm_antsignal;
    int8_t dbm_antnoise;
} radiotap_hdr_t;
_Static_assert(sizeof(radiotap_hdr_t) == 16, "radiotap header layout");

#define RADIOTAP_PRESENT ((1u << 1) | (1u << 3) | (1u << 5) | (1u << 6))
#define RADIOTAP_CHAN_CCK 0x0020
#define RADIOTAP_CHAN_OFDM 0x0040
#define RADIOTAP_CHAN_2GHZ 0x0080
#define RADIOTAP_CHAN_5GHZ 0x0100
#define RADIOTAP_CHAN_HALF 0x4000 /* half rate: a 10 MHz channel, as 802.11p uses */
//The longest header an 802.11 record puts in front of the frame, in either mode
#define LINK_HDR_LEN sizeof(radiotap_hdr_t)

#if CONFIG_SNIFFER_LINKTYPE_RADIOTAP
#define PCAP_NETWORK 127 /* LINKTYPE_IEEE802_11_RADIOTAP */
#define WIFI_RADIOTAP true
#else
#define PCAP_NETWORK 105 /* LINKTYPE_IEEE802_11 */
#define WIFI_RADIOTAP false
#endif

/* ---------------------------------------------------------------------------------------------
 * IEEE 802.15.4: Zigbee and Thread
 *
 * Both are carried over 802.15.4, so one sniffer serves both. The board sends the raw MAC frames
 * and Wireshark works out which stack each frame belongs to.
 *
 * Link type 283 is to 802.15.4 what radiotap is to Wi-Fi: TLVs in front of every frame. The
 * plainer 802.15.4 link types will not do, because
 *   - the radio hands us no FCS (the hardware checks it, then overwrites those two bytes with the
 *     RSSI and LQI). A link type that claims an FCS makes Wireshark read them as one, mark every
 *     frame bad and stop dissecting Zigbee or Thread at all, and
 *   - there is nowhere else to record which channel a frame was heard on.
 * ------------------------------------------------------------------------------------------- */

#define PCAP_NETWORK_154 283 /* LINKTYPE_IEEE802_15_4_TAP */

#define TAP_TLV_FCS_TYPE 0x0000
#define TAP_TLV_RSS 0x0001
#define TAP_TLV_CH_ASSIGN 0x0003
#define TAP_TLV_SOF_TS 0x0005
#define TAP_TLV_LQI 0x000A
#define TAP_FCS_NONE 0

//Every TLV is type, length, value, padded to a 4 byte boundary, and tap_len counts the 4 byte
//preamble as well. Wireshark is strict about all of it and shows nothing when it is wrong.
typedef struct __attribute__((packed)) {
    uint8_t version; /* must be 0 */
    uint8_t reserved;
    uint16_t tap_len;

    uint16_t fcs_type_tlv;
    uint16_t fcs_type_len;
    uint8_t fcs_type;
    uint8_t fcs_type_pad[3];

    uint16_t rss_tlv;
    uint16_t rss_len;
    float rss; /* dBm */

    uint16_t ch_tlv;
    uint16_t ch_len;
    uint16_t channel;
    uint8_t ch_page;
    uint8_t ch_pad;

    uint16_t lqi_tlv;
    uint16_t lqi_len;
    uint8_t lqi;
    uint8_t lqi_pad[3];

    uint16_t sof_tlv;
    uint16_t sof_len;
    uint64_t sof_ts_ns;
} tap154_hdr_t;
_Static_assert(sizeof(tap154_hdr_t) == 48, "802.15.4 TAP header layout");

//A frame is at most 127 bytes including the 2 byte FCS that never reaches us
#define MAX_154_MPDU_LEN (127 - 2)
#define CHANNEL_IS_154(c) ((c) >= 11 && (c) <= 26)
#define DEFAULT_154_CHANNEL 15 /* a common Zigbee channel; the host usually sets its own anyway */

/* ---------------------------------------------------------------------------------------------
 * Bluetooth LE: advertising
 *
 * What this is, and what it is not. The radio has no promiscuous mode for Bluetooth -- there is no
 * esp_ble_set_promiscuous() to match the Wi-Fi one, on this chip or any other Espressif part. What
 * it does have is a passive scan, which hands over every advertising packet it hears without ever
 * transmitting. So this captures advertising: beacons, trackers, and everything a device says
 * before anyone talks to it. It cannot follow a connection, so once two devices pair up and move
 * to the data channels they go silent as far as this is concerned. For that you need hardware that
 * hops with them, such as an nRF52840 running Nordic's sniffer firmware.
 *
 * Link type 256 carries a small pseudo-header in front of each packet, the same one the nRF
 * sniffer produces, so Wireshark dissects what we send with its ordinary BTLE dissector.
 * ------------------------------------------------------------------------------------------- */

#define PCAP_NETWORK_BLE 256 /* LINKTYPE_BLUETOOTH_LE_LL_WITH_PHDR */

//Advertising uses three channels, numbered 37, 38 and 39 above the 37 data channels
#define CHANNEL_IS_BLE(c) ((c) >= 37 && (c) <= 39)
#define DEFAULT_BLE_CHANNEL 37

//Every advertising packet starts with this, by definition: it is fixed by the specification
#define BLE_ADV_ACCESS_ADDRESS 0x8E89BED6u
#define BLE_CRC_LEN 3
//An advertising payload is 6 bytes of address plus at most 31 of data, after a 2 byte header
#define MAX_BLE_PDU_LEN (2 + 6 + 6 + 31)

typedef struct __attribute__((packed)) {
    uint8_t rf_channel;     /* the RF index, not the advertising channel number: see ble_rf_channel() */
    int8_t signal_dbm;
    int8_t noise_dbm;
    uint8_t aa_offenses;
    uint32_t ref_access_address;
    uint16_t flags;
} ble_phdr_t;
_Static_assert(sizeof(ble_phdr_t) == 10, "Bluetooth LE pseudo-header layout");

#define BLE_PHDR_DEWHITENED 0x0001
#define BLE_PHDR_SIGNAL_VALID 0x0002
#define BLE_PHDR_REF_AA_VALID 0x0010
#define BLE_PHDR_CRC_CHECKED 0x0400
#define BLE_PHDR_CRC_VALID 0x0800

//The advertising CRC: 24 bits, polynomial x^24+x^10+x^9+x^6+x^4+x^3+x+1, shifted in least
//significant bit first from a preset of 0x555555, sent least significant byte first. The preset is
//bit-reversed per byte to suit the reflected shift register.
//
//The controller never hands the received CRC over, so this computes it for the PDU as rebuilt from
//the HCI report. That is the CRC that was on the air whenever the rebuilt PDU is the one that was
//sent -- but HCI reports do not carry the header's ChSel bit, so for an ADV_IND or ADV_DIRECT_IND
//from a device using channel selection algorithm #2 (many BLE 5 devices) the header byte is
//recorded with ChSel clear, and the CRC is that of the recorded bytes, not of the transmitted ones.
static void ble_adv_crc(const uint8_t *pdu, size_t len, uint8_t out[3])
{
    uint32_t state = 0xAAAAAA; /* 0x555555, each byte bit-reversed */
    for (size_t i = 0; i < len; i++) {
        uint8_t cur = pdu[i];
        for (int bit = 0; bit < 8; bit++) {
            bool next = ((state ^ cur) & 1) != 0;
            cur >>= 1;
            state >>= 1;
            if (next) {
                state |= 1u << 23;
                state ^= 0x5A6000;
            }
        }
    }
    out[0] = state & 0xFF;
    out[1] = (state >> 8) & 0xFF;
    out[2] = (state >> 16) & 0xFF;
}

/* ---------------------------------------------------------------------------------------------
 * ITS-G5: IEEE 802.11p at 5.9 GHz (V2X), receive only
 *
 * Vehicles and roadside units in Europe broadcast CAM, DENM, SPATEM, MAPEM and the other ITS
 * messages as 802.11 data frames sent outside the context of any network (OCB), on the 10 MHz
 * channels 172 to 184 (5860 to 5920 MHz). 180, at 5900 MHz, is the control channel the CAMs are
 * sent on. 802.11p is 802.11a's OFDM at half the clock, so the Wi-Fi radio can receive it once its
 * PHY is told to: ITS mode is the Wi-Fi radio retuned, not a radio of its own.
 *
 * Receive only. Nothing in this mode transmits, and nothing must: the band is reserved for ITS
 * equipment (in some countries for other services too), and the board is approved for none of it.
 * The firmware's only transmit path, TXTEST, works in 802.15.4 mode alone.
 *
 * The Wi-Fi driver has no 802.11p setting. The PHY is reached through two functions of Espressif's
 * PHY library, libphy.a, that no header declares, called as the esp32-c5-its firmware and
 * OpenTrafficMap's ESP32-C5 receivers call them:
 *   phy_11p_set(enable, mode)         With enable set, rewrites four baseband registers and a block
 *                                     of analog trims (most likely the filter and ADC bandwidth);
 *                                     with enable clear, writes the normal values back, the trims
 *                                     from the calibration data. Only mode 0 is known to work; 1
 *                                     selects other register values whose purpose is not known.
 *   phy_change_channel(MHz, 1, 0, 0)  Retunes the PHY to a frequency given in MHz. The second and
 *                                     third arguments are ignored, the fourth is the bandwidth (0:
 *                                     no secondary channel), and it always returns 0. The driver
 *                                     makes this same call when it changes channel, but between a
 *                                     MAC shutdown and restart that a direct call goes without.
 * Known from disassembling libphy.a of ESP-IDF v5.5.5, the version the CI builds with (the boot
 * ROM's copy of phy_11p_set is only linked for a minimum chip revision of 1.2; this project keeps
 * the default, 1.0):
 *   - The 802.11p setting survives every retune. The PHY's channel change, phy_chip_set_chan(),
 *     ends by calling phy_11p_set() again with the stored arguments whenever enable is set, so the
 *     order of the two calls does not matter and moving between ITS channels keeps the setting.
 *   - Every frequency above 5835 MHz shares one calibration bucket, so all the ITS channels are
 *     treated alike.
 * Not known, because nobody has tried it on hardware: whether hopping between ITS channels works
 * (every firmware this comes from tunes once, at boot), how long a retune takes, whether retuning
 * from the hop task without the driver's MAC shutdown is safe, whether RSSI and noise floor are
 * right at 10 MHz, whether 802.11p reception works in this image with its Bluetooth LE and
 * 802.15.4 stacks linked in, and whether Wi-Fi comes back healthy after ITS mode. Hence the
 * default of one channel, 180, and no hopping unless the host asks for it.
 *
 * The records are the Wi-Fi ones, radiotap + 802.11 frame without the FCS, with two differences.
 * The radiotap Channel field carries the half-rate flag (10 MHz). And the PCAP link type is 147,
 * LINKTYPE_USER0, not radiotap's 127: the bytes are radiotap all the same, and the hosts relabel
 * them 127 on the way to Kismet, but the distinct number is how a host knows that the board really
 * switched to ITS. Firmware without this mode ignores MODE ITS and goes on sending Wi-Fi as 127.
 * ------------------------------------------------------------------------------------------- */

#define PCAP_NETWORK_ITS 147 /* LINKTYPE_USER0, here radiotap + 802.11 */

//The even channels 172 to 184, each 10 MHz wide. Channel n is at 5000 + 5n MHz, as in 5 GHz Wi-Fi.
#define CHANNEL_IS_ITS(c) ((c) >= 172 && (c) <= 184 && (c) % 2 == 0)
#define ITS_CHANNEL_MHZ(c) (5000 + 5 * (c))
#define DEFAULT_ITS_CHANNEL 180 /* the control channel, 5900 MHz */
//The Wi-Fi channel the driver is put on before the PHY is moved to 5.9 GHz. Why 140 in particular is
//not known; it is what every receiver this comes from does. The driver goes on believing it is on 140.
#define ITS_DRIVER_CHANNEL 140

#if CONFIG_SOC_WIFI_SUPPORT_5G
//In libphy.a, declared by no header: see above. What phy_11p_set returns is not known, so it is ignored.
extern int phy_11p_set(int enable, int mode);
extern int phy_change_channel(int freq_mhz, int ignored1, int ignored2, int bandwidth);
#endif

/* ---------------------------------------------------------------------------------------------
 * The 802.11bd (NGV) detector, ITS-G5 mode only, off unless a host's START asks for it
 *
 * An 802.11bd (NGV, "ITS-G5 Release 2") PPDU starts with the same legacy preamble an 802.11p
 * receiver locks on to: an L-SIG at 3 Mb/s whose LENGTH is a multiple of 3. The radio cannot decode
 * the rest (LDPC, midambles, a new tone plan: IEEE 802.11-2024 clause 32), but it decodes the
 * symbols after the L-SIG as if they were 802.11p data, and an FCS-failed frame comes out whose
 * first octets are the RL-SIG, NGV-SIG and RNGV-SIG. The hosts (Kismet's ITSG5 phy) recognise an
 * NGV PPDU by those octets. What this firmware does is pass such frames on, which it never does
 * otherwise: it asks the driver for MISC and FCS-failed frames (WIFI_PROMIS_FILTER_MASK_FCSFAIL,
 * which Espressif documents as not to be opened in general) and forwards them, rate-limited, in
 * records of their own (below), with the driver's whole rx_ctrl, so that a cabled test can tell
 * apart "nothing arrives", "errored frames arrive but none matches" and "matches".
 *
 * Whether the ESP32-C5 delivers FCS-failed frames at all, with how many octets, and whether it
 * restarts on the NGV-STF, is not known: it rests on a disassembly of the closed driver, and no NGV
 * PPDU has reached a board yet. Hence a mode of the stream, chosen by each host with each START and
 * never stored, so that a board left in it cannot surprise the next host.
 *
 *   OFF   today's filter and records, byte for byte
 *   CAND  errored frames reported at 3 Mb/s (L-SIG rate code 0x0B) with at least 7 octets
 *   ALL   every errored frame and every MISC callback (metadata only)
 *
 * Records (little-endian), all under the ITS-G5 link type, radiotap + payload:
 *   radiotap  it_len 100 (80 for stats), present Flags | Rate | Channel | dBm signal | dBm noise |
 *             TLV (0x1000006E); Flags 0x50 (FCS at the end, FCS failed), or 0x40 when the frame was
 *             cut or holds no FCS; then one vendor-namespace TLV (type 30) with OUI 02:E5:C5 (a
 *             locally administered placeholder), sub-namespace 0 and a vendor type:
 *             1 an errored frame, 2 metadata only (MISC), 3 the detector's counters
 *   type 1/2  version 1, mode (1 CAND, 2 ALL), packet type (0 MGMT, 1 CTRL, 2 DATA, 3 MISC), 0,
 *             u32 the callback's number in this stream, then the driver's rx_ctrl, 64 bytes as they
 *             are; then the frame: min(sig_len, 4095) octets, FCS included, or the dump_len octets the
 *             MAC wrote when its reception ended short of sig_len (type 1 only)
 *   type 3    version 1, mode, u16 0, u32 uptime ms, u32 seen, errored, misc, candidates, forwarded,
 *             rate_limited, ring_full, truncated, u8 last rx_state, rate, bb format, packet type,
 *             u16 last sig_len, dump_len, u32 the filter read back. Sent first after the marker and
 *             every 5 s, by the writer task.
 * ------------------------------------------------------------------------------------------- */

#define NGV_SUPPORTED (CONFIG_SOC_WIFI_SUPPORT_5G && CONFIG_SOC_WIFI_HE_SUPPORT)

typedef enum {
    NGV_OFF = 0,
    NGV_CAND = 1,
    NGV_ALL = 2,
} ngv_mode_t;

//What a START asked for: nothing (no NGV= word: the detector is off and the marker as it always was),
//one of the three modes, or a word that is none of them
typedef enum {
    NGV_REQ_NONE = 0,
    NGV_REQ_OFF,
    NGV_REQ_CAND,
    NGV_REQ_ALL,
    NGV_REQ_BAD,
} ngv_req_t;

static const char *ngv_mode_name(ngv_mode_t mode)
{
    return mode == NGV_ALL ? "ALL" : mode == NGV_CAND ? "CAND" : "OFF";
}

#if NGV_SUPPORTED
#define NGV_RT_LEN 100           /* types 1 and 2 */
#define NGV_RT_STATS_LEN 80      /* type 3 */
#define NGV_MAX_PAYLOAD 4095     /* the largest L-SIG LENGTH, so an NGV PPDU is never cut */
#define NGV_RATE_CODE_3M 0x0B    /* L-SIG RATE 1101: 6 Mb/s at 20 MHz, 3 Mb/s at 10 MHz (WIFI_PHY_RATE_6M) */
#define NGV_MIN_OCTETS 7         /* RL-SIG, NGV-SIG and RNGV-SIG, as an 802.11p receiver decodes them */
#define NGV_RT_PRESENT 0x1000006Eu
#define NGV_RT_FLAG_FCS 0x10
#define NGV_RT_FLAG_BADFCS 0x40
#define NGV_RT_TLV_VENDOR 30
#define NGV_VENDOR_ERRORED 1
#define NGV_VENDOR_META 2
#define NGV_VENDOR_STATS 3
//Two token buckets per stream: records, and bytes on the wire (record header + radiotap + frame)
#define NGV_RECORDS_PER_S 50
#define NGV_RECORDS_BURST 100
#define NGV_BYTES_PER_S 65536
#define NGV_BYTES_BURST 65536
#define NGV_STATS_PERIOD_US 5000000
static const uint8_t s_ngv_oui[3] = { 0x02, 0xE5, 0xC5 };

_Static_assert(sizeof(wifi_pkt_rx_ctrl_t) == 64, "rx_ctrl as the NGV records carry it");

//Set by the writer task alone (restart_stream), read by the Wi-Fi callback
static volatile ngv_mode_t s_ngv_mode = NGV_OFF;
//Bumped with every restart: the callback starts its token buckets afresh when it changes
static volatile uint32_t s_ngv_gen;
//Per stream, reset in restart_stream; a lost increment while resetting is accepted
static volatile uint32_t s_ngv_seen, s_ngv_errored, s_ngv_misc, s_ngv_candidates, s_ngv_forwarded,
    s_ngv_rate_limited, s_ngv_ring_full, s_ngv_truncated;
static volatile uint8_t s_ngv_last_rx_state, s_ngv_last_rate, s_ngv_last_bb_format, s_ngv_last_type;
static volatile uint16_t s_ngv_last_sig_len, s_ngv_last_dump_len, s_ngv_last_block;
#endif

//Which radio is capturing. All of them share one antenna path, and 802.15.4 has the lower priority
//in the coexistence arbiter, so running two at once would quietly lose frames. It is one at a time.
//ITS-G5 counts as a radio of its own here, although it is the Wi-Fi one with its PHY retuned.
//
//The radio is chosen once, at boot, and never handed over while running. Doing it at runtime looks
//like it works, because frames arrive on the radio just started, but it leaves the PHY in a state
//that no reset clears: two boards switched to 802.15.4 and back captured no Wi-Fi at all afterwards,
//on firmware that had never been changed, until they were physically unplugged. So MODE writes the
//wanted radio to NVS and reboots, and each boot initialises exactly one of them.
typedef enum {
    SNIFFER_MODE_WIFI = 0,
    SNIFFER_MODE_154,
    SNIFFER_MODE_BLE,
    SNIFFER_MODE_ITS = 3, /* the numbers are stored in NVS, so a new mode only ever goes at the end */
} sniffer_mode_t;
#define SNIFFER_MODE_MAX SNIFFER_MODE_ITS

//Set once in app_main() before any task that reads it exists, so it needs no locking
static sniffer_mode_t s_mode = SNIFFER_MODE_WIFI;

//How the log lines name each mode's radio
static const char *mode_radio_name(sniffer_mode_t mode)
{
    switch (mode) {
    case SNIFFER_MODE_154: return "802.15.4";
    case SNIFFER_MODE_BLE: return "Bluetooth LE";
    case SNIFFER_MODE_ITS: return "ITS-G5";
    default:               return "Wi-Fi";
    }
}

#define NVS_NAMESPACE "sniffer"
#define NVS_KEY_MODE "mode"

#define MAX_RECORD_LEN (sizeof(pcap_rec_hdr_t) + LINK_HDR_LEN + MAX_FRAME_LEN)
//A record is sent with a single all-or-nothing write, and a ring buffer item may not be larger than half
//the buffer (minus its own 8 byte header), so the largest frame has to fit in both.
_Static_assert(MAX_RECORD_LEN <= CONFIG_SNIFFER_RINGBUF_SIZE / 2 - 8, "ring buffer too small for one record");
_Static_assert(MAX_RECORD_LEN <= CONFIG_SNIFFER_USB_TX_BUF_SIZE, "USB TX buffer too small for one record");
_Static_assert(sizeof(pcap_rec_hdr_t) + sizeof(tap154_hdr_t) + MAX_154_MPDU_LEN < MAX_RECORD_LEN,
               "an 802.15.4 record must fit in the same buffers as a Wi-Fi one");
_Static_assert(sizeof(pcap_rec_hdr_t) + sizeof(ble_phdr_t) + 4 + MAX_BLE_PDU_LEN + BLE_CRC_LEN
               < MAX_RECORD_LEN, "a Bluetooth LE record must fit in the same buffers as a Wi-Fi one");

static pcap_global_hdr_t s_pcap_global_hdr = {
    .magic_num = 0xa1b2c3d4,
    .version_major = 2,
    .version_minor = 4,
    .thiszone = 0,
    .sigfigs = 0,
    .snaplen = 65535,
    .network = PCAP_NETWORK,
};

typedef struct {
    bool has_time;
    int64_t epoch_us;
    int64_t rx_us; /* esp_timer when the START line was read: epoch_us is the time then */
    char nonce[NONCE_MAX_LEN + 1];
    ngv_req_t ngv;
} start_req_t;

static RingbufHandle_t s_ringbuf;
static QueueHandle_t s_start_queue;
static TaskHandle_t s_hop_task;

//Only the writer task touches the offset: the capture callbacks store the raw esp_timer value in the
//record and the writer turns it into a PCAP timestamp just before sending.
static int64_t s_time_offset_us;

static volatile uint32_t s_captured;
static volatile uint32_t s_dropped_ringbuf;
static volatile uint32_t s_dropped_usb;
static volatile uint32_t s_oversize;

//The channels the radio can tune to at all. A channel outside these sets is refused by the driver.
#define CHANNEL_IS_2G(c) ((c) >= 1 && (c) <= 14)
#define CHANNEL_IS_5G(c) (((c) >= 36 && (c) <= 64 && ((c) - 36) % 4 == 0) || \
                          ((c) >= 100 && (c) <= 144 && ((c) - 100) % 4 == 0) || \
                          ((c) >= 149 && (c) <= 177 && ((c) - 149) % 4 == 0))
#define CHANNEL_IS_VALID(c) (CHANNEL_IS_2G(c) || CHANNEL_IS_5G(c))
//The highest number a CHANNELS spec may hold: Wi-Fi's 177 in every mode but ITS-G5, whose channels run
//to 184 (see max_channel_number()). Which numbers below it are channels at all is up to the mode
//(channel_ok()).
#define MAX_CHANNEL_NUMBER 177
#define MAX_ITS_CHANNEL_NUMBER 184

#if CONFIG_SNIFFER_BAND_5G
_Static_assert(CHANNEL_IS_5G(CONFIG_SNIFFER_START_CHANNEL), "start channel is not a 5 GHz channel");
#elif CONFIG_SNIFFER_BAND_2G
_Static_assert(CHANNEL_IS_2G(CONFIG_SNIFFER_START_CHANNEL), "start channel is not a 2.4 GHz channel");
#else
_Static_assert(CHANNEL_IS_VALID(CONFIG_SNIFFER_START_CHANNEL), "start channel is not a Wi-Fi channel");
#endif

static const uint8_t s_5g_channels[] = {
    36, 40, 44, 48, 52, 56, 60, 64,
    100, 104, 108, 112, 116, 120, 124, 128, 132, 136, 140, 144,
    149, 153, 157, 161, 165,
};

//The scan list: the channels visited in turn, s_dwell_ms on each. A list of one channel is a lock.
//Both are set at boot from menuconfig and can be replaced at any time by the host (CHANNELS, DWELL).
//Room for every channel CHANNEL_IS_VALID accepts, not just the default list: 1-14, eight in UNII-1/2,
//twelve in UNII-2C and eight from 149 to 177, so "CHANNELS 1-177" keeps all 42.
#define MAX_SCAN_CHANNELS (14 + 8 + 12 + 8)
_Static_assert(14 + sizeof(s_5g_channels) <= MAX_SCAN_CHANNELS, "the default list must fit the scan list");

static SemaphoreHandle_t s_scan_mutex; /* guards the three fields below */
static uint8_t s_scan_list[MAX_SCAN_CHANNELS];
static bool s_scan_refused[MAX_SCAN_CHANNELS]; /* channels the driver would not tune to */
static size_t s_scan_count;
static size_t s_scan_idx;

static volatile uint32_t s_dwell_ms = CONFIG_SNIFFER_HOP_INTERVAL_MS;
static volatile uint8_t s_channel; /* the channel the radio is on right now */

static void build_default_list(uint8_t *list, size_t *count);
static bool parse_channel_spec(const char *spec, uint8_t *list, size_t *count);
static void set_scan_list(const uint8_t *list, size_t count);
static void save_mode(sniffer_mode_t mode);
static void wifi_promiscuous_start(void);
#if CONFIG_SOC_WIFI_SUPPORT_5G
static void its_phy_start(void);
#endif
static bool ble_start_scan(void);

/* ---------------------------------------------------------------------------------------------
 * Capture: runs in the Wi-Fi driver task, so it must not block, log or touch the USB port
 * ------------------------------------------------------------------------------------------- */

static void fill_radiotap(radiotap_hdr_t *rt, const wifi_pkt_rx_ctrl_t *rx_ctrl)
{
    uint8_t ch = rx_ctrl->channel ? rx_ctrl->channel : s_channel;
#if CONFIG_SOC_WIFI_HE_SUPPORT
    bool cck = rx_ctrl->cur_bb_format == RX_BB_FORMAT_11B;
#else
    bool cck = rx_ctrl->sig_mode == 0 && rx_ctrl->rate < 8;
#endif

    rt->it_version = 0;
    rt->it_pad = 0;
    rt->it_len = sizeof(*rt);
    rt->it_present = RADIOTAP_PRESENT;
    rt->flags = 0; /* the FCS is stripped, so "frame includes FCS" stays clear */
    rt->pad0 = 0;
    if (s_mode == SNIFFER_MODE_ITS) {
        //Never rx_ctrl->channel here: the driver still thinks it is on ITS_DRIVER_CHANNEL and is
        //reported to say 140, which would read as 5700 MHz. Only the PHY was moved, by this firmware,
        //so the channel it was moved to is the one to report.
        rt->chan_freq = ITS_CHANNEL_MHZ(s_channel);
        rt->chan_flags = RADIOTAP_CHAN_5GHZ | RADIOTAP_CHAN_OFDM | RADIOTAP_CHAN_HALF;
    } else if (ch <= 14) {
        rt->chan_freq = (ch == 14) ? 2484 : 2407 + 5 * ch;
        rt->chan_flags = RADIOTAP_CHAN_2GHZ | (cck ? RADIOTAP_CHAN_CCK : RADIOTAP_CHAN_OFDM);
    } else {
        rt->chan_freq = 5000 + 5 * ch;
        rt->chan_flags = RADIOTAP_CHAN_5GHZ | RADIOTAP_CHAN_OFDM;
    }
    rt->dbm_antsignal = rx_ctrl->rssi;
    rt->dbm_antnoise = rx_ctrl->noise_floor;
}

#if NGV_SUPPORTED
//The radiotap Rate field (500 kb/s units) of an L-SIG rate code at half rate (10 MHz); 0 for none
static uint8_t ngv_rate_500k(uint8_t code)
{
    switch (code) {
    case 0x0B: return 6;
    case 0x0F: return 9;
    case 0x0A: return 12;
    case 0x0E: return 18;
    case 0x09: return 24;
    case 0x0D: return 36;
    case 0x08: return 48;
    case 0x0C: return 54;
    default:   return 0;
    }
}

static void put16(uint8_t *p, uint16_t v)
{
    p[0] = v & 0xFF;
    p[1] = v >> 8;
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = v & 0xFF;
    p[1] = (v >> 8) & 0xFF;
    p[2] = (v >> 16) & 0xFF;
    p[3] = v >> 24;
}

//The first 28 bytes of a detector record's radiotap header: the fields and the vendor TLV's head
static void ngv_radiotap_head(uint8_t *rt, uint16_t it_len, uint8_t flags, uint8_t rate, int8_t signal,
                              int8_t noise, uint16_t vendor_type)
{
    memset(rt, 0, it_len);
    rt[0] = 0;                       /* it_version */
    rt[1] = 0;
    put16(rt + 2, it_len);
    put32(rt + 4, NGV_RT_PRESENT);
    rt[8] = flags;
    rt[9] = rate;
    put16(rt + 10, ITS_CHANNEL_MHZ(s_channel)); /* as fill_radiotap: the channel the PHY was moved to */
    put16(rt + 12, RADIOTAP_CHAN_5GHZ | RADIOTAP_CHAN_OFDM | RADIOTAP_CHAN_HALF);
    rt[14] = (uint8_t)signal;
    rt[15] = (uint8_t)noise;
    put16(rt + 16, NGV_RT_TLV_VENDOR);
    put16(rt + 18, it_len - 20);     /* the TLV's own 4 bytes and the 16 before it are not counted */
    memcpy(rt + 20, s_ngv_oui, sizeof(s_ngv_oui));
    rt[23] = 0;                      /* sub-namespace */
    put16(rt + 24, vendor_type);
    /* 26-27 reserved, already 0 */
}

//A callback the normal path drops -- a frame received with errors, or a MISC one -- while the detector
//is on. Counted, and in ALL, or in CAND when it is a candidate, passed on in a record of its own. In
//the Wi-Fi driver task, like sniff_out(): no blocking, no logging.
static void ngv_seen(const wifi_promiscuous_pkt_t *pak, wifi_promiscuous_pkt_type_t type, ngv_mode_t mode)
{
    static uint32_t gen = UINT32_MAX;
    static int64_t last_us, rec_tokens, byte_tokens; /* the buckets, in millionths of a record or byte */
    const wifi_pkt_rx_ctrl_t *rx = &pak->rx_ctrl;
    const bool errored = rx->rx_state != 0;
    const bool misc = type == WIFI_PKT_MISC;
    const uint32_t sig_len = rx->sig_len;

    const uint32_t seq = ++s_ngv_seen;
    if (errored) {
        s_ngv_errored++;
    }
    if (misc) {
        s_ngv_misc++;
    }
    const bool candidate = errored && !misc && rx->rate == NGV_RATE_CODE_3M && sig_len >= NGV_MIN_OCTETS;
    if (candidate) {
        s_ngv_candidates++;
    }
    s_ngv_last_rx_state = rx->rx_state;
    s_ngv_last_rate = rx->rate;
    s_ngv_last_bb_format = rx->cur_bb_format;
    s_ngv_last_type = (uint8_t)type;
    s_ngv_last_sig_len = (uint16_t)sig_len;
    s_ngv_last_dump_len = (uint16_t)rx->dump_len;
    //The driver's block, malloc'd for each callback and freed after it (IDF v5.5.5 libpp): the rx_ctrl and
    //the octets the MAC wrote, whatever dump_len says. Shown on the UART0 line; below 64 it bounds nothing.
    const size_t block = heap_caps_get_allocated_size((void *)pak);
    s_ngv_last_block = block > UINT16_MAX ? UINT16_MAX : (uint16_t)block;

    if (!(mode == NGV_ALL || (mode == NGV_CAND && candidate))) {
        return;
    }

    const uint16_t vendor_type = misc ? NGV_VENDOR_META : NGV_VENDOR_ERRORED;
    uint32_t n = misc ? 0 : (sig_len > NGV_MAX_PAYLOAD ? NGV_MAX_PAYLOAD : sig_len);
    //The driver's copy of the frame holds only the octets the MAC wrote, which is fewer than the L-SIG's LENGTH
    //when the reception ended early: then dump_len (the FCS not counted) says how many, and no more is read
    const uint32_t dump_len = rx->dump_len;
    if (!misc && dump_len + FCS_LEN < sig_len && n > dump_len) {
        n = dump_len;
    }
    //Nor more than the block holds, when dump_len says more than was written: a reception cut within the
    //FCS, or a dump_len that did not shrink with it. TLSF may hand out up to 15 octets more than asked, so a record
    //may hold that many the MAC did not write (Flags 0x50 if they reach sig_len), but never reads past the block.
    if (!misc && block >= sizeof(*rx) && n > block - sizeof(*rx)) {
        n = (uint32_t)(block - sizeof(*rx));
    }
    const uint32_t incl_len = NGV_RT_LEN + n;
    const uint32_t bytes = sizeof(pcap_rec_hdr_t) + incl_len;

    //Refilled from the time now, without timers. A record needs a token from both buckets.
    int64_t now_us = esp_timer_get_time();
    if (gen != s_ngv_gen) {
        gen = s_ngv_gen;
        last_us = now_us;
        rec_tokens = (int64_t)NGV_RECORDS_BURST * 1000000;
        byte_tokens = (int64_t)NGV_BYTES_BURST * 1000000;
    }
    int64_t elapsed = now_us - last_us;
    if (elapsed > 0) {
        if (elapsed > 10000000) {
            elapsed = 10000000; /* more than fills both buckets, and no overflow */
        }
        last_us = now_us;
        rec_tokens += elapsed * NGV_RECORDS_PER_S;
        if (rec_tokens > (int64_t)NGV_RECORDS_BURST * 1000000) {
            rec_tokens = (int64_t)NGV_RECORDS_BURST * 1000000;
        }
        byte_tokens += elapsed * NGV_BYTES_PER_S;
        if (byte_tokens > (int64_t)NGV_BYTES_BURST * 1000000) {
            byte_tokens = (int64_t)NGV_BYTES_BURST * 1000000;
        }
    }
    if (rec_tokens < 1000000 || byte_tokens < (int64_t)bytes * 1000000) {
        s_ngv_rate_limited++;
        return;
    }

    uint8_t *item = NULL;
    if (xRingbufferSendAcquire(s_ringbuf, (void **)&item, bytes, 0) != pdTRUE) {
        s_ngv_ring_full++;
        return;
    }
    rec_tokens -= 1000000;
    byte_tokens -= (int64_t)bytes * 1000000;

    pcap_rec_hdr_t rec = {
        .incl_len = incl_len,
        .orig_len = misc ? incl_len : NGV_RT_LEN + sig_len,
    };
    memcpy(&rec.ts_sec, &now_us, sizeof(now_us)); /* raw for now, see finish_record() */
    memcpy(item, &rec, sizeof(rec));

    uint8_t *rt = item + sizeof(rec);
    //Bad FCS, and the FCS at the end when all of it is there; a record without it says only the first
    const uint8_t flags = (!misc && n == sig_len && n >= FCS_LEN) ? (NGV_RT_FLAG_FCS | NGV_RT_FLAG_BADFCS)
                                                                  : NGV_RT_FLAG_BADFCS;
    ngv_radiotap_head(rt, NGV_RT_LEN, flags, ngv_rate_500k(rx->rate), rx->rssi, rx->noise_floor, vendor_type);
    rt[28] = 1;                                    /* version */
    rt[29] = (uint8_t)mode;
    rt[30] = (uint8_t)(type <= WIFI_PKT_MISC ? type : WIFI_PKT_MISC);
    rt[31] = 0;
    put32(rt + 32, seq);
    memcpy(rt + 36, rx, sizeof(*rx));
    if (n) {
        memcpy(item + sizeof(rec) + NGV_RT_LEN, pak->payload, n);
    }
    xRingbufferSendComplete(s_ringbuf, item);
    s_ngv_forwarded++;
    //Cut at NGV_MAX_PAYLOAD, dump_len or the block; a metadata-only record never holds the frame, so it is not cut
    if (!misc && n < sig_len) {
        s_ngv_truncated++;
    }
}
#endif /* NGV_SUPPORTED */

//Callback method to capture promiscuous packets
static void sniff_out(void *buf, wifi_promiscuous_pkt_type_t type)
{
    //received packet
    const wifi_promiscuous_pkt_t *pak = (const wifi_promiscuous_pkt_t *)buf;

    //MISC packets have no payload, and a non-zero rx_state marks a frame received with errors. Both are
    //dropped, unless the NGV detector is on, in ITS-G5 mode (ngv_seen()).
    if (type == WIFI_PKT_MISC || pak->rx_ctrl.rx_state != 0) {
#if NGV_SUPPORTED
        ngv_mode_t ngv = s_ngv_mode;
        if (s_mode == SNIFFER_MODE_ITS && ngv != NGV_OFF) {
            ngv_seen(pak, type, ngv);
        }
#endif
        return;
    }
#if NGV_SUPPORTED && !CONFIG_SNIFFER_CAPTURE_CTRL_FRAMES
    //The detector asks for control frames too, since an errored frame is typed by its damaged frame
    //control field; good ones stay out, as without it
    if (s_mode == SNIFFER_MODE_ITS && type == WIFI_PKT_CTRL) {
        return;
    }
#endif

    //sig_len counts the 4 byte FCS. None of the 802.11 link types here announces an FCS, so it is
    //cut off, otherwise Wireshark shows the frames as malformed.
    uint32_t len = pak->rx_ctrl.sig_len;
    if (len <= FCS_LEN) {
        return;
    }
    len -= FCS_LEN;
    if (len > MAX_FRAME_LEN) {
        s_oversize++;
        return;
    }

    //time of receiving packet (64 bit, the 32 bit rx_ctrl.timestamp wraps after 71 minutes)
    int64_t now_us = esp_timer_get_time();

    //One ring buffer item is one complete PCAP record, so a record is either sent whole or dropped whole
    //and the stream never loses its framing. The payload is only valid until this callback returns.
    const uint32_t hdr_len = (WIFI_RADIOTAP || s_mode == SNIFFER_MODE_ITS) ? sizeof(radiotap_hdr_t) : 0;
    uint32_t incl_len = hdr_len + len;
    uint8_t *item = NULL;
    if (xRingbufferSendAcquire(s_ringbuf, (void **)&item, sizeof(pcap_rec_hdr_t) + incl_len, 0) != pdTRUE) {
        s_dropped_ringbuf++;
        return;
    }

    pcap_rec_hdr_t rec = {
        .incl_len = incl_len,
        .orig_len = incl_len,
    };
    memcpy(&rec.ts_sec, &now_us, sizeof(now_us)); /* raw for now, see finish_record() */
    memcpy(item, &rec, sizeof(rec));
    if (hdr_len) {
        radiotap_hdr_t rt;
        fill_radiotap(&rt, &pak->rx_ctrl);
        memcpy(item + sizeof(rec), &rt, sizeof(rt));
    }
    memcpy(item + sizeof(rec) + hdr_len, pak->payload, len);
    xRingbufferSendComplete(s_ringbuf, item);
    s_captured++;
}

/* ---------------------------------------------------------------------------------------------
 * IEEE 802.15.4 capture. Unlike the Wi-Fi callback this one runs in the INTERRUPT handler, inside
 * the driver's own critical section, so it must be in IRAM, must not block, and has to use the
 * FromISR ring buffer calls. The frame is built in a small stack buffer first because
 * SendAcquire has no ISR form.
 * ------------------------------------------------------------------------------------------- */

#if CONFIG_SOC_IEEE802154_SUPPORTED
static void IRAM_ATTR fill_tap154(tap154_hdr_t *t, const esp_ieee802154_frame_info_t *fi)
{
    memset(t, 0, sizeof(*t));
    t->version = 0;
    t->tap_len = sizeof(*t);

    t->fcs_type_tlv = TAP_TLV_FCS_TYPE;
    t->fcs_type_len = 1;
    t->fcs_type = TAP_FCS_NONE; /* the radio really does not give us one */

    t->rss_tlv = TAP_TLV_RSS;
    t->rss_len = 4;
    t->rss = (float)fi->rssi;

    t->ch_tlv = TAP_TLV_CH_ASSIGN;
    t->ch_len = 3;
    t->channel = fi->channel;
    t->ch_page = 0;

    t->lqi_tlv = TAP_TLV_LQI;
    t->lqi_len = 1;
    t->lqi = fi->lqi;

    t->sof_tlv = TAP_TLV_SOF_TS;
    t->sof_len = 8;
    t->sof_ts_ns = fi->timestamp * 1000ULL; /* the driver counts microseconds, the TLV wants ns */
}

void IRAM_ATTR esp_ieee802154_receive_done(uint8_t *frame, esp_ieee802154_frame_info_t *frame_info)
{
    //frame[0] is the PHY length byte and counts the 2 byte FCS, which is not in the buffer: the
    //hardware has already overwritten those two bytes with the RSSI and the LQI. So the MAC frame
    //is frame[1] .. frame[len-2], which is len-2 bytes.
    uint8_t phy_len = frame[0];
    if (phy_len > 2 && phy_len - 2 <= MAX_154_MPDU_LEN) {
        uint32_t len = (uint32_t)phy_len - 2;
        uint32_t incl_len = sizeof(tap154_hdr_t) + len;
        int64_t now_us = esp_timer_get_time();

        uint8_t item[sizeof(pcap_rec_hdr_t) + sizeof(tap154_hdr_t) + MAX_154_MPDU_LEN];
        pcap_rec_hdr_t rec = {
            .incl_len = incl_len,
            .orig_len = incl_len,
        };
        memcpy(&rec.ts_sec, &now_us, sizeof(now_us)); /* raw for now, see finish_record() */
        memcpy(item, &rec, sizeof(rec));
        fill_tap154((tap154_hdr_t *)(item + sizeof(rec)), frame_info);
        memcpy(item + sizeof(rec) + sizeof(tap154_hdr_t), frame + 1, len);

        BaseType_t woken = pdFALSE;
        if (xRingbufferSendFromISR(s_ringbuf, item, sizeof(rec) + incl_len, &woken) == pdTRUE) {
            s_captured++;
        } else {
            s_dropped_ringbuf++;
        }
        if (woken) {
            portYIELD_FROM_ISR();
        }
    } else {
        s_oversize++;
    }

    //Must happen on every path. It is the only thing that gives the buffer back, and once all of
    //them are held the driver silently drops every later frame.
    esp_ieee802154_receive_handle_done(frame);
}
#endif /* CONFIG_SOC_IEEE802154_SUPPORTED */

/* ---------------------------------------------------------------------------------------------
 * Bluetooth LE capture: runs in the NimBLE host task, so it may block but must not dawdle
 * ------------------------------------------------------------------------------------------- */

//Advertising channels 37, 38 and 39 are not RF channels 37, 38 and 39. They sit at 2402, 2426 and
//2480 MHz, which are RF indices 0, 12 and 39, and the pseudo-header wants the RF index. This is
//not cosmetic: Wireshark uses it to decide whether a packet is an advertising or a data channel
//one, so an advertising PDU labelled 37 is read as a data PDU and its type comes out "Unknown".
static uint8_t ble_rf_channel(uint8_t adv_channel)
{
    switch (adv_channel) {
    case 37: return 0;
    case 38: return 12;
    default: return 39;
    }
}

//The controller reports what it heard, not the bytes it heard, so the advertising PDU has to be
//put back together from the pieces: the type, the address and whether it was random, and the
//payload exactly as transmitted. Two header bits are not in the report and are always recorded
//clear: ChSel (bit 5, set by devices using channel selection algorithm #2) and the RFU bit 4.
static uint8_t ble_pdu_type(uint8_t event_type)
{
    switch (event_type) {
    case BLE_HCI_ADV_RPT_EVTYPE_ADV_IND:     return 0x0;
    case BLE_HCI_ADV_RPT_EVTYPE_DIR_IND:     return 0x1;
    case BLE_HCI_ADV_RPT_EVTYPE_NONCONN_IND: return 0x2;
    case BLE_HCI_ADV_RPT_EVTYPE_SCAN_RSP:    return 0x4;
    case BLE_HCI_ADV_RPT_EVTYPE_SCAN_IND:    return 0x6;
    default:                                 return 0x0;
    }
}

static void sniff_ble(const struct ble_gap_disc_desc *d)
{
    const bool directed = (d->event_type == BLE_HCI_ADV_RPT_EVTYPE_DIR_IND);
    const uint8_t data_len = directed ? 0 : d->length_data;
    if (data_len > 31) {
        s_oversize++;
        return;
    }

    uint8_t pdu[MAX_BLE_PDU_LEN];
    //Header: type in the low nibble, TxAdd (bit 6) set when the advertiser's address is random,
    //RxAdd (bit 7) the same for the target of a directed advertisement.
    uint8_t head = ble_pdu_type(d->event_type);
    if (d->addr.type == BLE_ADDR_RANDOM || d->addr.type == BLE_ADDR_RANDOM_ID) {
        head |= 0x40;
    }
    if (directed && (d->direct_addr.type == BLE_ADDR_RANDOM ||
                     d->direct_addr.type == BLE_ADDR_RANDOM_ID)) {
        head |= 0x80;
    }

    //NimBLE keeps addresses in on-air order already, so they go straight in
    size_t n = 2;
    memcpy(pdu + n, d->addr.val, 6);
    n += 6;
    if (directed) {
        memcpy(pdu + n, d->direct_addr.val, 6);
        n += 6;
    } else if (data_len) {
        memcpy(pdu + n, d->data, data_len);
        n += data_len;
    }
    pdu[0] = head;
    pdu[1] = (uint8_t)(n - 2);

    const uint32_t incl_len = sizeof(ble_phdr_t) + 4 + n + BLE_CRC_LEN;
    int64_t now_us = esp_timer_get_time();

    uint8_t item[sizeof(pcap_rec_hdr_t) + sizeof(ble_phdr_t) + 4 + MAX_BLE_PDU_LEN + BLE_CRC_LEN];
    pcap_rec_hdr_t rec = {
        .incl_len = incl_len,
        .orig_len = incl_len,
    };
    memcpy(&rec.ts_sec, &now_us, sizeof(now_us)); /* raw for now, see finish_record() */
    memcpy(item, &rec, sizeof(rec));

    //The channel is the one thing this header cannot tell the truth about: no HCI advertising
    //report carries it, and the scan covers all three anyway, so every packet is reported as
    //channel 37. Wireshark needs a valid advertising channel here or it reads the PDU as a data
    //channel one and cannot name its type at all.
    //
    //The CRC it can. The controller only reports advertising packets whose CRC checked out, so
    //"CRC checked" and "CRC valid" are both true of every packet that reaches this function. The
    //received CRC itself is not handed over, so it is computed again below, over the bytes as
    //recorded (see ble_adv_crc() for when those differ from the ones sent). Kismet relies on the
    //flags: without them it checks the CRC itself and drops the packet when that fails, which a
    //zeroed CRC always does.
    ble_phdr_t phdr = {
        .rf_channel = ble_rf_channel(DEFAULT_BLE_CHANNEL),
        .signal_dbm = d->rssi,
        .noise_dbm = 0,
        .aa_offenses = 0,
        .ref_access_address = BLE_ADV_ACCESS_ADDRESS,
        .flags = BLE_PHDR_DEWHITENED | BLE_PHDR_SIGNAL_VALID | BLE_PHDR_REF_AA_VALID
                 | BLE_PHDR_CRC_CHECKED | BLE_PHDR_CRC_VALID,
    };
    uint8_t *p = item + sizeof(rec);
    memcpy(p, &phdr, sizeof(phdr));
    p += sizeof(phdr);
    const uint32_t aa = BLE_ADV_ACCESS_ADDRESS;
    memcpy(p, &aa, sizeof(aa));
    p += sizeof(aa);
    memcpy(p, pdu, n);
    p += n;
    ble_adv_crc(pdu, n, p);

    if (xRingbufferSend(s_ringbuf, item, sizeof(rec) + incl_len, 0) == pdTRUE) {
        s_captured++;
    } else {
        s_dropped_ringbuf++;
    }
}

static int ble_gap_event(struct ble_gap_event *event, void *arg)
{
    if (event->type == BLE_GAP_EVENT_DISC) {
        sniff_ble(&event->disc);
    }
    return 0;
}

/* ---------------------------------------------------------------------------------------------
 * Serial output: the writer task is the only one that writes to the USB port
 * ------------------------------------------------------------------------------------------- */

//Replace the raw esp_timer value stored by the capture callbacks with the PCAP timestamp (seconds,
//microseconds)
static void finish_record(uint8_t *item)
{
    int64_t raw_us;
    memcpy(&raw_us, item, sizeof(raw_us));
    uint64_t ts = (uint64_t)(raw_us + s_time_offset_us);
    uint32_t sec = ts / 1000000ULL;
    uint32_t usec = ts % 1000000ULL;
    memcpy(item, &sec, sizeof(sec));
    memcpy(item + sizeof(sec), &usec, sizeof(usec));
}

//Start marker line followed by the PCAP global header, sent in one piece. ngv is the word after the
//nonce, " NGV=..." without the space, or NULL for none: only a START that asked about NGV gets one.
static bool send_start(const char *nonce, const char *ngv)
{
    uint8_t out[1 + sizeof(START_MARKER) + 1 + NONCE_MAX_LEN + sizeof(" NGV=CAND") + 1 + sizeof(s_pcap_global_hdr)];
    int n;
    if (nonce && nonce[0]) {
        n = snprintf((char *)out, sizeof(out), "\n" START_MARKER " %s%s%s\n", nonce, ngv ? " NGV=" : "",
                     ngv ? ngv : "");
    } else {
        n = snprintf((char *)out, sizeof(out), "\n" START_MARKER "\n");
    }
    memcpy(out + n, &s_pcap_global_hdr, sizeof(s_pcap_global_hdr));
    n += sizeof(s_pcap_global_hdr);
    return usb_serial_jtag_write_bytes(out, n, USB_START_TIMEOUT) == n;
}

//The one-line answer to a "CAPS" command: see CAPS_MARKER above. The whole line is a compile-time
//constant, so this is a single small write. A host sends CAPS only while the board is idle (not
//streaming), so this does not race the writer task's stream; mid-stream it would read as one damaged
//record and cost a single resync, which is harmless.
static bool send_caps(void)
{
    static const char caps[] =
        "\n" CAPS_MARKER " v=1 chip=" CONFIG_IDF_TARGET " radios=" CAPS_RADIOS "\n";
    int n = (int)(sizeof(caps) - 1);
    return usb_serial_jtag_write_bytes((const uint8_t *)caps, n, USB_START_TIMEOUT) == n;
}

#if NGV_SUPPORTED
//The promiscuous filter of each detector mode: OFF is the one wifi_promiscuous_start() always set, the
//detector's adds control frames (an errored frame is typed by its damaged frame control field, so some
//arrive as control frames), MISC and FCS-failed frames
static uint32_t wifi_filter_mask(ngv_mode_t mode)
{
    uint32_t mask = WIFI_PROMIS_FILTER_MASK_MGMT | WIFI_PROMIS_FILTER_MASK_DATA |
                    WIFI_PROMIS_FILTER_MASK_DATA_MPDU | WIFI_PROMIS_FILTER_MASK_DATA_AMPDU;
#if CONFIG_SNIFFER_CAPTURE_CTRL_FRAMES
    mask |= WIFI_PROMIS_FILTER_MASK_CTRL;
#endif
    if (mode != NGV_OFF) {
        mask |= WIFI_PROMIS_FILTER_MASK_CTRL | WIFI_PROMIS_FILTER_MASK_MISC | WIFI_PROMIS_FILTER_MASK_FCSFAIL;
    }
    return mask;
}

//The control frame subtype filter wifi_promiscuous_start() left in place, put back on leaving NGV mode
static wifi_promiscuous_filter_t s_ctrl_filter_off;
static uint32_t s_filter_logged = UINT32_MAX;

static uint32_t filter_readback(void)
{
    wifi_promiscuous_filter_t f = { 0 };
    return esp_wifi_get_promiscuous_filter(&f) == ESP_OK ? f.filter_mask : 0;
}

//Switches the filter between OFF and the detector's, in place: promiscuous mode stays on
static void ngv_set_filter(ngv_mode_t mode)
{
    if (mode != NGV_OFF) {
        const wifi_promiscuous_filter_t ctrl = { .filter_mask = WIFI_PROMIS_CTRL_FILTER_MASK_ALL };
        ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_set_promiscuous_ctrl_filter(&ctrl));
    } else {
        ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_set_promiscuous_ctrl_filter(&s_ctrl_filter_off));
    }
    const wifi_promiscuous_filter_t filter = { .filter_mask = wifi_filter_mask(mode) };
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_set_promiscuous_filter(&filter));
}

//A stats record (type 3), written straight to the port, all or nothing, as the first record of a
//stream with the detector on and every NGV_STATS_PERIOD_US after
static void ngv_send_stats(ngv_mode_t mode)
{
    uint8_t out[sizeof(pcap_rec_hdr_t) + NGV_RT_STATS_LEN];
    int64_t now_us = esp_timer_get_time();
    pcap_rec_hdr_t rec = {
        .incl_len = NGV_RT_STATS_LEN,
        .orig_len = NGV_RT_STATS_LEN,
    };
    memcpy(&rec.ts_sec, &now_us, sizeof(now_us));
    memcpy(out, &rec, sizeof(rec));
    uint8_t *rt = out + sizeof(rec);
    ngv_radiotap_head(rt, NGV_RT_STATS_LEN, NGV_RT_FLAG_BADFCS, 0, -128, -128, NGV_VENDOR_STATS);
    uint8_t *d = rt + 28;
    d[0] = 1;                                      /* version */
    d[1] = (uint8_t)mode;
    put32(d + 4, (uint32_t)(now_us / 1000));
    put32(d + 8, s_ngv_seen);
    put32(d + 12, s_ngv_errored);
    put32(d + 16, s_ngv_misc);
    put32(d + 20, s_ngv_candidates);
    put32(d + 24, s_ngv_forwarded);
    put32(d + 28, s_ngv_rate_limited);
    put32(d + 32, s_ngv_ring_full);
    put32(d + 36, s_ngv_truncated);
    d[40] = s_ngv_last_rx_state;
    d[41] = s_ngv_last_rate;
    d[42] = s_ngv_last_bb_format;
    d[43] = s_ngv_last_type;
    put16(d + 44, s_ngv_last_sig_len);
    put16(d + 46, s_ngv_last_dump_len);
    put32(d + 48, filter_readback());
    finish_record(out);
    if (usb_serial_jtag_write_bytes(out, sizeof(out), USB_WRITE_TIMEOUT) != (int)sizeof(out)) {
        s_dropped_usb++;
    }
}
#endif /* NGV_SUPPORTED */

//The detector mode a START asks for, and the word the marker answers with (NULL: the START did not ask)
static ngv_mode_t ngv_mode_for(const start_req_t *req, const char **answer)
{
    *answer = NULL;
    if (req->ngv == NGV_REQ_NONE) {
        return NGV_OFF;
    }
    if (req->ngv == NGV_REQ_BAD) {
        ESP_LOGW(TAG, "NGV needs OFF, CAND or ALL");
        *answer = "NO";
        return NGV_OFF;
    }
#if NGV_SUPPORTED
    if (s_mode == SNIFFER_MODE_ITS) {
        ngv_mode_t mode = req->ngv == NGV_REQ_ALL ? NGV_ALL : req->ngv == NGV_REQ_CAND ? NGV_CAND : NGV_OFF;
        *answer = ngv_mode_name(mode);
        return mode;
    }
#endif
    ESP_LOGW(TAG, "NGV needs the ITS-G5 radio");
    *answer = "NO";
    return NGV_OFF;
}

//by_host: a START asked for it; otherwise this is the boot's stream
static void restart_stream(const start_req_t *req, bool by_host)
{
    const char *answer;
    ngv_mode_t ngv = ngv_mode_for(req, &answer);
    if (by_host) {
        ESP_LOGI(TAG, "stream restarted by host%s, NGV %s", req->has_time ? ", clock synchronised" : "",
                 answer && strcmp(answer, "NO") == 0 ? "NO" : ngv_mode_name(ngv));
    }
#if NGV_SUPPORTED
    //The new mode, its counters and its token buckets first, then the filter: errored frames the new
    //filter lets in are judged by the new mode. Leaving the detector, records already queued are
    //dropped below and by the writer's guard.
    ngv_mode_t was = s_ngv_mode;
    s_ngv_mode = NGV_OFF;
    s_ngv_seen = s_ngv_errored = s_ngv_misc = s_ngv_candidates = s_ngv_forwarded = 0;
    s_ngv_rate_limited = s_ngv_ring_full = s_ngv_truncated = 0;
    s_ngv_last_rx_state = s_ngv_last_rate = s_ngv_last_bb_format = s_ngv_last_type = 0;
    s_ngv_last_sig_len = s_ngv_last_dump_len = s_ngv_last_block = 0;
    s_ngv_gen++;
    s_ngv_mode = ngv;
    if ((was == NGV_OFF) != (ngv == NGV_OFF)) {
        ngv_set_filter(ngv);
    }
    if (s_mode == SNIFFER_MODE_ITS && by_host) {
        uint32_t filter = filter_readback();
        if (filter != s_filter_logged) {
            s_filter_logged = filter;
            ESP_LOGI(TAG, "promiscuous filter 0x%08" PRIx32, filter);
        }
    }
#endif
    //Frames captured before the restart belong to the previous stream
    size_t size;
    void *item;
    while ((item = xRingbufferReceive(s_ringbuf, &size, 0)) != NULL) {
        vRingbufferReturnItem(s_ringbuf, item);
    }
    //The time START gave is the time when its line was read, not now: the writer picks the request up
    //only between waits on the ring buffer, up to a tenth of a second later
    if (req->has_time) {
        s_time_offset_us = req->epoch_us - req->rx_us;
    }
    if (!send_start(req->nonce, answer)) {
        ESP_LOGW(TAG, "start marker not sent, is the host reading the port?");
    }
#if NGV_SUPPORTED
    if (ngv != NGV_OFF) {
        ngv_send_stats(ngv);
    }
#endif
}

static void serial_writer_task(void *arg)
{
    //Sent once at boot like the Arduino sketch did, so resetting the board also (re)starts a capture
    start_req_t req = { 0 };
    restart_stream(&req, false);
#if NGV_SUPPORTED
    int64_t stats_at = esp_timer_get_time();
#endif

    for (;;) {
        if (xQueueReceive(s_start_queue, &req, 0) == pdTRUE) {
            restart_stream(&req, true);
#if NGV_SUPPORTED
            stats_at = esp_timer_get_time();
#endif
        }

        size_t size;
        uint8_t *item = xRingbufferReceive(s_ringbuf, &size, pdMS_TO_TICKS(100));
#if NGV_SUPPORTED
        ngv_mode_t ngv = s_ngv_mode;
        if (ngv != NGV_OFF && esp_timer_get_time() - stats_at >= NGV_STATS_PERIOD_US) {
            stats_at = esp_timer_get_time();
            ngv_send_stats(ngv);
        }
#endif
        if (item == NULL) {
            continue;
        }
#if NGV_SUPPORTED
        //A detector record queued before the detector went off belongs to no stream that asked for it.
        //Only in ITS-G5 mode, the one where item[24] is the radiotap Flags (a good frame's are 0).
        if (s_mode == SNIFFER_MODE_ITS && ngv == NGV_OFF && size > 24 && (item[24] & NGV_RT_FLAG_BADFCS)) {
            vRingbufferReturnItem(s_ringbuf, item);
            continue;
        }
#endif
        finish_record(item);
        //All or nothing: when the host is not reading, the write times out and the record is dropped
        if (usb_serial_jtag_write_bytes(item, size, USB_WRITE_TIMEOUT) != (int)size) {
            s_dropped_usb++;
        }
        vRingbufferReturnItem(s_ringbuf, item);
    }
}

/* ---------------------------------------------------------------------------------------------
 * Host commands
 * ------------------------------------------------------------------------------------------- */

static bool nonce_is_valid(const char *s)
{
    size_t n = strlen(s);
    if (n == 0 || n > NONCE_MAX_LEN) {
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        bool alnum = (s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'z') || (s[i] >= 'A' && s[i] <= 'Z');
        if (!alnum) {
            return false;
        }
    }
    return true;
}

//"NGV=OFF", "NGV=CAND" or "NGV=ALL", in any case; NGV_REQ_BAD for another value, NGV_REQ_NONE for a
//word that is no NGV= at all
static ngv_req_t parse_ngv_word(const char *word)
{
    if (word == NULL || strncasecmp(word, "NGV=", 4) != 0) {
        return NGV_REQ_NONE;
    }
    const char *v = word + 4;
    if (strcasecmp(v, "OFF") == 0) {
        return NGV_REQ_OFF;
    }
    if (strcasecmp(v, "CAND") == 0) {
        return NGV_REQ_CAND;
    }
    if (strcasecmp(v, "ALL") == 0) {
        return NGV_REQ_ALL;
    }
    return NGV_REQ_BAD;
}

//rx_us: the esp_timer value when the line's last byte was read
static void handle_command(char *line, int64_t rx_us)
{
    char *save = NULL;
    char *cmd = strtok_r(line, " \t\r", &save);
    if (cmd == NULL) {
        return;
    }

    if (strcmp(cmd, "START") == 0) {
        start_req_t req = { 0 };
        char *time_arg = strtok_r(NULL, " \t\r", &save);
        char *nonce_arg = strtok_r(NULL, " \t\r", &save);
        char *ngv_arg = strtok_r(NULL, " \t\r", &save);
        req.rx_us = rx_us;
        if (time_arg) {
            char *end;
            unsigned long long epoch_us = strtoull(time_arg, &end, 10);
            if (*end == '\0' && epoch_us != 0 && epoch_us <= INT64_MAX) {
                req.has_time = true;
                req.epoch_us = (int64_t)epoch_us;
            }
        }
        if (nonce_arg && nonce_is_valid(nonce_arg)) {
            strlcpy(req.nonce, nonce_arg, sizeof(req.nonce));
            //Only as the third word, after a time and a valid nonce; the rest is ignored, as ever
            req.ngv = parse_ngv_word(ngv_arg);
        }
        xQueueOverwrite(s_start_queue, &req);
    } else if (strcmp(cmd, "CHANNEL") == 0 || strcmp(cmd, "CHANNELS") == 0) {
        //One channel ("6"), several ("1,6,11"), a range ("1-11") or a mix ("1-13,36,149-165").
        //"0", "AUTO" or no argument goes back to the list built from menuconfig.
        char *spec = strtok_r(NULL, " \t\r", &save);
        uint8_t list[MAX_SCAN_CHANNELS];
        size_t count = 0;
        if (spec == NULL || strcmp(spec, "0") == 0 || strcasecmp(spec, "AUTO") == 0) {
            build_default_list(list, &count);
        } else if (!parse_channel_spec(spec, list, &count)) {
            ESP_LOGW(TAG, "cannot use channel list '%s'", spec);
            return;
        }
        set_scan_list(list, count);
    } else if (strcmp(cmd, "MODE") == 0) {
        //Which radio to listen with. This decides the PCAP link type, so the host has to send it
        //before START. Asking for the radio that is already running costs nothing; asking for
        //another one remembers the choice and reboots, because the radio is only chosen at boot.
        char *what = strtok_r(NULL, " \t\r", &save);
        sniffer_mode_t wanted;
        if (what == NULL) {
            ESP_LOGW(TAG, "MODE needs WIFI, 802154, BLE or ITS");
            return;
        }
        if (strcasecmp(what, "WIFI") == 0) {
            wanted = SNIFFER_MODE_WIFI;
        } else if (strcasecmp(what, "802154") == 0 || strcasecmp(what, "ZIGBEE") == 0
                   || strcasecmp(what, "THREAD") == 0) {
#if CONFIG_SOC_IEEE802154_SUPPORTED
            wanted = SNIFFER_MODE_154;
#else
            ESP_LOGW(TAG, "802.15.4 (Zigbee/Thread) is not supported on this chip; it has no such radio");
            return;
#endif
        } else if (strcasecmp(what, "BLE") == 0 || strcasecmp(what, "BT") == 0
                   || strcasecmp(what, "BLUETOOTH") == 0) {
            wanted = SNIFFER_MODE_BLE;
        } else if (strcasecmp(what, "ITS") == 0 || strcasecmp(what, "V2X") == 0
                   || strcasecmp(what, "ITSG5") == 0 || strcasecmp(what, "80211P") == 0) {
#if CONFIG_SOC_WIFI_SUPPORT_5G
            wanted = SNIFFER_MODE_ITS;
#else
            //Staying in the current mode keeps its link type, which is how the host learns of this
            ESP_LOGW(TAG, "ITS-G5 (802.11p) is not supported on this chip; it has no 5 GHz radio");
            return;
#endif
        } else {
            ESP_LOGW(TAG, "unknown mode '%s'", what);
            return;
        }
        if (wanted == s_mode) {
            return; /* already listening with that radio: the common case, and free */
        }
        //From here on the hop task must not retune a radio that is being shut down. It tunes only
        //while it holds the scan list, and nothing gives the list back before the reset.
        xSemaphoreTake(s_scan_mutex, portMAX_DELAY);
        //Give the radio back before the reset takes the firmware away from it. A reset alone leaves
        //the 802.15.4 blocks powered and configured, and Wi-Fi has been seen to come up deaf after
        //that, on a board that only removing power would bring back.
        if (s_mode == SNIFFER_MODE_154) {
#if CONFIG_SOC_IEEE802154_SUPPORTED
            ESP_ERROR_CHECK_WITHOUT_ABORT(esp_ieee802154_disable());
#endif
        } else if (s_mode == SNIFFER_MODE_BLE) {
            ble_gap_disc_cancel();
            nimble_port_stop();
        } else if (s_mode == SNIFFER_MODE_ITS) {
#if CONFIG_SOC_WIFI_SUPPORT_5G
            //For the same reason the PHY is handed back from 802.11p to Wi-Fi first. In code,
            //phy_11p_set(0, 0) writes back everything phy_11p_set(1, 0) changed; whether Wi-Fi then
            //comes up healthy after the reset has not been tried.
            ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_set_promiscuous(false));
            phy_11p_set(0, 0);
            ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_stop());
#endif
        } else {
            ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_set_promiscuous(false));
            ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_stop());
        }
        save_mode(wanted);
        ESP_LOGI(TAG, "restarting to capture with the %s radio", mode_radio_name(wanted));
        //Let the log line reach UART0 before the reset cuts it off
        vTaskDelay(pdMS_TO_TICKS(50));
        esp_restart();
    } else if (strcmp(cmd, "TXTEST") == 0) {
#if !CONFIG_SOC_IEEE802154_SUPPORTED
        ESP_LOGW(TAG, "TXTEST needs the 802.15.4 radio, which this chip does not have");
        return;
#else
        //Send a few 802.15.4 frames, so a second board can prove the receive path works even when
        //there is no Zigbee or Thread hardware around to listen to.
        if (s_mode != SNIFFER_MODE_154) {
            ESP_LOGW(TAG, "TXTEST only works in 802.15.4 mode");
            return;
        }
        char *count_arg = strtok_r(NULL, " \t\r", &save);
        int count = count_arg ? atoi(count_arg) : 10;
        if (count < 1 || count > 1000) {
            count = 10;
        }
        static const char payload[] = "esp32c5-wireshark-sniffer self test";
        for (int i = 0; i < count; i++) {
            uint8_t frame[1 + 9 + sizeof(payload) + 2];
            uint8_t *p = frame + 1;
            *p++ = 0x41; /* data frame, PAN ID compressed */
            *p++ = 0x88; /* short destination and source addresses */
            *p++ = (uint8_t)i;    /* sequence number */
            *p++ = 0x34; *p++ = 0x12; /* destination PAN 0x1234 */
            *p++ = 0xff; *p++ = 0xff; /* broadcast */
            *p++ = 0x01; *p++ = 0x00; /* source address 0x0001 */
            memcpy(p, payload, sizeof(payload));
            p += sizeof(payload);
            //The length byte counts the FCS that the hardware appends for us
            frame[0] = (uint8_t)(p - frame - 1 + 2);
            esp_err_t err = esp_ieee802154_transmit(frame, false);
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "transmit failed: %s", esp_err_to_name(err));
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(20));
        }
        ESP_LOGI(TAG, "sent %d test frames on channel %u", count, s_channel);
#endif /* CONFIG_SOC_IEEE802154_SUPPORTED */
    } else if (strcmp(cmd, "DWELL") == 0) {
        char *ms_arg = strtok_r(NULL, " \t\r", &save);
        char *end;
        unsigned long ms = ms_arg ? strtoul(ms_arg, &end, 10) : 0;
        if (ms_arg == NULL || *end != '\0' || ms < MIN_DWELL_MS || ms > MAX_DWELL_MS) {
            ESP_LOGW(TAG, "DWELL needs a time in ms between %d and %d", MIN_DWELL_MS, MAX_DWELL_MS);
            return;
        }
        s_dwell_ms = (uint32_t)ms;
        xTaskNotifyGive(s_hop_task); /* use the new dwell time from now, not after the old one */
        ESP_LOGI(TAG, "dwell time %lu ms", ms);
    } else if (strcmp(cmd, "CAPS") == 0 || strcmp(cmd, "CAP") == 0 || strcasecmp(cmd, "IDENTIFY") == 0) {
        //What radios this board can capture with, so a host offers only those. See CAPS_MARKER.
        send_caps();
    } else {
        ESP_LOGW(TAG, "unknown command '%s'", cmd);
    }
}

static void command_task(void *arg)
{
    //Long enough for every channel the radio has, spelled out one by one ("CHANNELS 1,2,3,...,177").
    //The Kismet helpers send one channel at a time, but another host may hand over a whole list, and
    //a list cut short here would be dropped as too long rather than half applied.
    char line[256];
    size_t len = 0;
    bool overflow = false;

    for (;;) {
        uint8_t rx[32];
        int n = usb_serial_jtag_read_bytes(rx, sizeof(rx), pdMS_TO_TICKS(200));
        //START's time is the time now, give or take the USB transfer: taken before the line is parsed
        //and long before the writer gets to it
        int64_t now_us = esp_timer_get_time();
        for (int i = 0; i < n; i++) {
            if (rx[i] == '\n') {
                line[len] = '\0';
                if (!overflow) {
                    handle_command(line, now_us);
                }
                len = 0;
                overflow = false;
            } else if (len < sizeof(line) - 1) {
                line[len++] = (char)rx[i];
            } else {
                overflow = true; /* too long to be a command, ignore up to the next newline */
            }
        }
    }
}

/* ---------------------------------------------------------------------------------------------
 * Channel hopping
 * ------------------------------------------------------------------------------------------- */

//The list menuconfig asks for: one channel when hopping is off, otherwise every channel of the chosen bands.
//In 802.15.4 mode the numbering is a different one entirely, so the whole of 11..26 is the sensible start.
static void build_default_list(uint8_t *list, size_t *count)
{
    size_t n = 0;
    if (s_mode == SNIFFER_MODE_154) {
        for (uint8_t ch = 11; ch <= 26; ch++) {
            list[n++] = ch;
        }
        *count = n;
        return;
    }
    if (s_mode == SNIFFER_MODE_BLE) {
        //One entry, because the radio has no choice to offer: see ble_start_scan(). The scan
        //covers 37, 38 and 39 whatever this says.
        list[n++] = DEFAULT_BLE_CHANNEL;
        *count = n;
        return;
    }
    if (s_mode == SNIFFER_MODE_ITS) {
        //The control channel alone, whatever menuconfig says about Wi-Fi. Hopping over all seven ITS
        //channels would spend six turns in seven away from the one the CAMs are sent on, and is
        //untested on hardware besides. The host can still ask for other channels or a list.
        list[n++] = DEFAULT_ITS_CHANNEL;
        *count = n;
        return;
    }
#if CONFIG_SNIFFER_CHANNEL_HOPPING
#if !CONFIG_SNIFFER_BAND_5G
    for (uint8_t ch = 1; ch <= CONFIG_SNIFFER_2G_MAX_CHANNEL; ch++) {
        list[n++] = ch;
    }
#endif
#if CONFIG_SNIFFER_BAND_5G || CONFIG_SNIFFER_BAND_DUAL
    for (size_t i = 0; i < sizeof(s_5g_channels); i++) {
        list[n++] = s_5g_channels[i];
    }
#endif
#else
    list[n++] = CONFIG_SNIFFER_START_CHANNEL;
#endif
    *count = n;
}

//False when the list is full: a channel is never dropped without the host hearing of it
static bool list_add(uint8_t *list, size_t *count, unsigned ch)
{
    for (size_t i = 0; i < *count; i++) {
        if (list[i] == ch) {
            return true; /* already asked for, do not spend dwell time on it twice */
        }
    }
    if (*count >= MAX_SCAN_CHANNELS) {
        return false;
    }
    list[(*count)++] = (uint8_t)ch;
    return true;
}

//Which channels the current radio can tune to. Getting this wrong is not a cosmetic problem:
//esp_ieee802154_set_channel() asserts on anything outside 11..26 and would panic the board, and in
//ITS-G5 mode the PHY tunes to whatever frequency it is handed, with no check of its own.
static bool channel_ok(unsigned long ch)
{
    switch (s_mode) {
    case SNIFFER_MODE_154: return CHANNEL_IS_154(ch);
    case SNIFFER_MODE_BLE: return ch == DEFAULT_BLE_CHANNEL; /* the radio offers no choice */
    case SNIFFER_MODE_ITS: return CHANNEL_IS_ITS(ch);
    //Wi-Fi: the bands menuconfig chose, which wifi_sniffer_init() makes the driver's band mode, and the
    //2.4 GHz band alone on a chip without a 5 GHz radio. The driver refuses a channel of any other band,
    //and a lock on one would be retried every second for good, so it is refused here with the rest of
    //the spec.
#if CONFIG_SOC_WIFI_SUPPORT_5G && CONFIG_SNIFFER_BAND_DUAL
    default:               return CHANNEL_IS_VALID(ch);
#elif CONFIG_SOC_WIFI_SUPPORT_5G && CONFIG_SNIFFER_BAND_5G
    default:               return CHANNEL_IS_5G(ch);
#else
    default:               return CHANNEL_IS_2G(ch);
#endif
    }
}

//177 in every mode, as it always was, so that a spec that names a number above it is refused there
//as before; only ITS-G5 mode, whose channels run to 184, takes numbers up to that
static unsigned long max_channel_number(void)
{
    return s_mode == SNIFFER_MODE_ITS ? MAX_ITS_CHANNEL_NUMBER : MAX_CHANNEL_NUMBER;
}

//Parse "6", "1,6,11", "1-11" or "1-13,36,149-165" (or "11-26" in 802.15.4 mode, "172-184" in ITS-G5
//mode). A single number has to be a real channel; a range quietly keeps the real ones inside it, so
//"36-64" gives 36,40,...,64 and "172-184" gives the seven ITS channels.
static bool parse_channel_spec(const char *spec, uint8_t *list, size_t *count)
{
    const unsigned long max = max_channel_number();
    *count = 0;
    while (*spec) {
        char *end;
        unsigned long lo = strtoul(spec, &end, 10);
        if (end == spec || lo == 0 || lo > max) {
            return false;
        }
        unsigned long hi = lo;
        if (*end == '-') {
            spec = end + 1;
            hi = strtoul(spec, &end, 10);
            if (end == spec || hi < lo || hi > max) {
                return false;
            }
            for (unsigned long ch = lo; ch <= hi; ch++) {
                if (channel_ok(ch) && !list_add(list, count, ch)) {
                    return false;
                }
            }
        } else {
            if (!channel_ok(lo) || !list_add(list, count, lo)) {
                return false;
            }
        }
        if (*end == ',') {
            spec = end + 1;
            continue;
        }
        if (*end != '\0') {
            return false;
        }
        break;
    }
    return *count > 0;
}

static void set_scan_list(const uint8_t *list, size_t count)
{
    char text[MAX_SCAN_CHANNELS * 4 + 1];
    int len = 0;

    xSemaphoreTake(s_scan_mutex, portMAX_DELAY);
    //The lock already in place, with the radio on its channel: nothing to do, and nothing to log. Hosts
    //resend the channel they are on, the Android app several times a second in ITS-G5 mode. A lock the
    //radio has not reached yet is set again as any list is, which retries it at once.
    if (count == 1 && s_scan_count == 1 && s_scan_list[0] == list[0] && s_channel == list[0]) {
        xSemaphoreGive(s_scan_mutex);
        return;
    }
    memcpy(s_scan_list, list, count);
    memset(s_scan_refused, 0, sizeof(s_scan_refused)); /* a new list deserves a fresh try */
    s_scan_count = count;
    s_scan_idx = 0;
    for (size_t i = 0; i < count && len < (int)sizeof(text) - 5; i++) {
        len += snprintf(text + len, sizeof(text) - len, i ? ",%u" : "%u", list[i]);
    }
    xSemaphoreGive(s_scan_mutex);

    ESP_LOGI(TAG, "scanning %u channel(s): %s", (unsigned)count, text);
    if (s_hop_task) {
        xTaskNotifyGive(s_hop_task); /* apply now instead of at the end of the current dwell */
    }
}

static bool set_channel(uint8_t ch)
{
    esp_err_t err;
    if (s_mode == SNIFFER_MODE_154) {
#if CONFIG_SOC_IEEE802154_SUPPORTED
        if (!CHANNEL_IS_154(ch)) {
            return false; /* the driver would assert and take the board down with it */
        }
        err = esp_ieee802154_set_channel(ch);
        if (err == ESP_OK) {
            //esp_ieee802154_set_channel() only stores the number. The radio is not retuned until the
            //driver next enters receive, which it does here: without this the board answers every
            //channel change with "fine" and quietly stays on the channel it booted with.
            err = esp_ieee802154_receive();
        }
#else
        return false; /* no 802.15.4 radio on this chip; this mode is never selected */
#endif
    } else if (s_mode == SNIFFER_MODE_BLE) {
        //Nothing to tune: the controller scans all three advertising channels and will not be told
        //to do otherwise. The list is a single entry so the hop task settles and stops asking.
        s_channel = DEFAULT_BLE_CHANNEL;
        return ch == DEFAULT_BLE_CHANNEL && ble_start_scan();
    } else if (s_mode == SNIFFER_MODE_ITS) {
#if CONFIG_SOC_WIFI_SUPPORT_5G
        //Straight to the PHY, never through esp_wifi_set_channel(): that would put the radio back on
        //a Wi-Fi channel with 802.11p still applied. The channel is checked here because the PHY
        //takes any frequency it is given. This is the only call that tunes in ITS mode, hops included.
        if (!CHANNEL_IS_ITS(ch)) {
            return false;
        }
        err = (phy_change_channel(ITS_CHANNEL_MHZ(ch), 1, 0, 0) == 0) ? ESP_OK : ESP_FAIL;
#else
        return false; /* no 5 GHz radio on this chip; this mode is never selected */
#endif
    } else {
        //The secondary channel is not used: 20 MHz in 2.4 GHz, and the driver picks it itself in 5 GHz
        err = esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "channel %u not set: %s", ch, esp_err_to_name(err));
        return false;
    }
    s_channel = ch;
    return true;
}

//Every retune here, lock retries included, goes through set_channel(), so in ITS-G5 mode this task
//only ever retunes the PHY and never asks the Wi-Fi driver for a channel.
static void channel_hop_task(void *arg)
{
    for (;;) {
        uint32_t wait_ms = s_dwell_ms;

        xSemaphoreTake(s_scan_mutex, portMAX_DELAY);
        if (s_scan_count == 0) {
            wait_ms = 1000; /* nothing to scan; the host can still send a new list */
        } else if (s_scan_count == 1) {
            //A single channel is a lock: tune once, then just wait for the host to change something.
            //Retried every second while the driver refuses it, in case the band mode is still settling.
            if (s_channel != s_scan_list[0]) {
                set_channel(s_scan_list[0]);
            }
            wait_ms = 1000;
        } else {
            //Move to the next channel the driver accepts
            for (size_t tries = 0; tries < s_scan_count; tries++) {
                size_t i = s_scan_idx;
                s_scan_idx = (s_scan_idx + 1) % s_scan_count;
                if (s_scan_refused[i]) {
                    continue;
                }
                if (set_channel(s_scan_list[i])) {
                    break;
                }
                //not allowed by the band mode or the regulatory domain, skip it from now on
                s_scan_refused[i] = true;
            }
        }
        xSemaphoreGive(s_scan_mutex);

        //wakes up early when the host sends a CHANNELS or DWELL command
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(wait_ms));
    }
}

/* ---------------------------------------------------------------------------------------------
 * Initialisation
 * ------------------------------------------------------------------------------------------- */

static void usb_serial_init(void)
{
    //ROM printf (early logs) can mirror its output to the USB port, keep it out of the capture stream
    esp_rom_install_channel_putc(2, NULL);

    usb_serial_jtag_driver_config_t usb_cfg = {
        .tx_buffer_size = CONFIG_SNIFFER_USB_TX_BUF_SIZE,
        .rx_buffer_size = USB_RX_BUF_SIZE,
    };
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&usb_cfg));
}

static void wifi_sniffer_init(void)
{
    //stack configuration initialization, pass cfg to esp_wifi_init function.
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    //NULL mode: receive only. (The Arduino sketch used AP mode, which also broadcasts beacons.)
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_NULL));
    ESP_ERROR_CHECK(esp_wifi_start());

#if CONFIG_SOC_WIFI_SUPPORT_5G
    //Changing the band mode restarts the driver, so it is done before promiscuous mode is enabled
#if CONFIG_SNIFFER_BAND_DUAL
    wifi_band_mode_t wanted_band_mode = WIFI_BAND_MODE_AUTO;
#elif CONFIG_SNIFFER_BAND_5G
    wifi_band_mode_t wanted_band_mode = WIFI_BAND_MODE_5G_ONLY;
#else
    wifi_band_mode_t wanted_band_mode = WIFI_BAND_MODE_2G_ONLY;
#endif
    if (s_mode == SNIFFER_MODE_ITS) {
        //Both bands whatever menuconfig chose for Wi-Fi: a 2.4 GHz only band mode would refuse the
        //5 GHz channel its_phy_start() puts the driver on, and AUTO is the band mode the receivers
        //this mode follows run in.
        wanted_band_mode = WIFI_BAND_MODE_AUTO;
    }
    wifi_band_mode_t band_mode;
    if (esp_wifi_get_band_mode(&band_mode) != ESP_OK || band_mode != wanted_band_mode) {
        ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_set_band_mode(wanted_band_mode));
    }
#endif

    //With the default AUTO policy the driver lets a sniffer tune to every channel. A MANUAL policy left
    //in NVS by other firmware would restrict the hop list to that country's channels.
    wifi_country_t country;
    if (esp_wifi_get_country(&country) == ESP_OK && country.policy != WIFI_COUNTRY_POLICY_AUTO) {
        ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_set_country_code("01", true));
    }

#if CONFIG_SOC_WIFI_SUPPORT_5G
    if (s_mode == SNIFFER_MODE_ITS) {
        its_phy_start();
    }
#endif
    wifi_promiscuous_start();
}

#if CONFIG_SOC_WIFI_SUPPORT_5G
//Move the Wi-Fi radio, started with both bands allowed, to 802.11p on the first ITS channel. The
//order is the one the receivers this follows use (see the ITS-G5 section): the driver onto a 5 GHz
//channel first, then the PHY alone to 802.11p and on to 5.9 GHz. Promiscuous mode comes after.
static void its_phy_start(void)
{
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_set_channel(ITS_DRIVER_CHANNEL, WIFI_SECOND_CHAN_NONE));
    phy_11p_set(1, 0);
    //This leaves s_channel at 180, the head of the default list, so the hop task finds nothing to do
    set_channel(DEFAULT_ITS_CHANNEL);
    ESP_LOGI(TAG, "802.11p on, channel %u (%u MHz), receive only", s_channel, ITS_CHANNEL_MHZ(s_channel));
}
#endif

static void wifi_promiscuous_start(void)
{
    //Management and data frames, aggregated ones included.
    //Not asked for: MISC frames, of which the driver only reports the length and no usable payload, and
    //FCS failed frames, whose bytes are corrupt by definition. Neither can become a valid PCAP record,
    //and sniff_out() drops them anyway should the driver deliver them. The one exception is the NGV
    //detector in ITS-G5 mode, which asks for both while a host's START has it on (ngv_set_filter()).
    wifi_promiscuous_filter_t filter = {
        .filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT | WIFI_PROMIS_FILTER_MASK_DATA |
                       WIFI_PROMIS_FILTER_MASK_DATA_MPDU | WIFI_PROMIS_FILTER_MASK_DATA_AMPDU,
    };
#if CONFIG_SNIFFER_CAPTURE_CTRL_FRAMES
    filter.filter_mask |= WIFI_PROMIS_FILTER_MASK_CTRL;
    //Control frames are filtered a second time by subtype, and that filter lets nothing through by
    //default, so ACK, RTS, CTS, Block Ack, PS-Poll and CF-End all have to be asked for explicitly.
    const wifi_promiscuous_filter_t ctrl_filter = {
        .filter_mask = WIFI_PROMIS_CTRL_FILTER_MASK_ALL,
    };
    ESP_ERROR_CHECK(esp_wifi_set_promiscuous_ctrl_filter(&ctrl_filter));
#endif
#if NGV_SUPPORTED
    //The NGV detector (ITS-G5 mode, a host's START) widens both filters; this is what leaving it puts back
    if (esp_wifi_get_promiscuous_ctrl_filter(&s_ctrl_filter_off) != ESP_OK) {
        s_ctrl_filter_off.filter_mask = 0;
    }
#endif
    ESP_ERROR_CHECK(esp_wifi_set_promiscuous_filter(&filter));

    //setting promiscuous mode here
    ESP_ERROR_CHECK(esp_wifi_set_promiscuous_rx_cb(sniff_out));
    ESP_ERROR_CHECK(esp_wifi_set_promiscuous(true));
}

#if CONFIG_SOC_IEEE802154_SUPPORTED
static void sniffer_154_init(void)
{
    ESP_ERROR_CHECK(esp_ieee802154_enable());
    ESP_ERROR_CHECK(esp_ieee802154_set_promiscuous(true)); /* every frame, not just ours */
    ESP_ERROR_CHECK(esp_ieee802154_set_coordinator(false));
    ESP_ERROR_CHECK(esp_ieee802154_set_rx_when_idle(true)); /* keep listening between frames */
    ESP_ERROR_CHECK(esp_ieee802154_set_channel(DEFAULT_154_CHANNEL));
    ESP_ERROR_CHECK(esp_ieee802154_receive());
}
#endif

//Start listening. There is deliberately no channel argument.
//
//NimBLE offers ble_gap_set_scan_chan(), which would restrict the scan to one advertising channel,
//and its own header says it is "currently supported only for ESP32C2". That is accurate: on the
//ESP32-C5 the controller answers the vendor command with BLE_ERR_UNKNOWN_HCI_CMD. So the scan
//covers all three advertising channels and there is nothing to tune.
//
//The controller does not say which channel a packet arrived on either -- no HCI advertising
//report carries one, legacy or extended -- so the pseudo-header reports 37 for every packet. See
//sniff_ble(), where that is spelled out rather than quietly assumed.
static bool ble_start_scan(void)
{
    const struct ble_gap_disc_params params = {
        .itvl = 0,               /* let the controller choose; it then listens continuously */
        .window = 0,
        .filter_policy = 0,      /* everything, not just a white list */
        .limited = 0,
        .passive = 1,            /* never transmit: a sniffer that sends scan requests is not a sniffer */
        .filter_duplicates = 0,  /* every packet, not one report per device */
    };
    int rc = ble_gap_disc(BLE_OWN_ADDR_PUBLIC, BLE_HS_FOREVER, &params, ble_gap_event, NULL);
    if (rc != 0 && rc != BLE_HS_EALREADY) {
        ESP_LOGW(TAG, "Bluetooth scan did not start: rc=%d", rc);
        return false;
    }
    return true;
}

//NimBLE calls this once the controller is up; nothing can be asked of the radio before it does
static void ble_on_sync(void)
{
    ESP_LOGI(TAG, "Bluetooth controller ready, scanning all three advertising channels");
    ble_start_scan();
}

static void ble_host_task(void *param)
{
    nimble_port_run(); /* returns only when the host is stopped */
    nimble_port_freertos_deinit();
}

static void sniffer_ble_init(void)
{
    ESP_ERROR_CHECK(nimble_port_init());
    ble_hs_cfg.sync_cb = ble_on_sync;
    nimble_port_freertos_init(ble_host_task);
}

//The radio to use on the next boot. A board that has never been told reports Wi-Fi, so firmware
//flashed onto a fresh board comes up as a Wi-Fi sniffer without anyone having to ask.
static sniffer_mode_t load_mode(void)
{
    nvs_handle_t nvs;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) != ESP_OK) {
        return SNIFFER_MODE_WIFI; /* nothing has ever been stored */
    }
    uint8_t stored = SNIFFER_MODE_WIFI;
    esp_err_t err = nvs_get_u8(nvs, NVS_KEY_MODE, &stored);
    nvs_close(nvs);
    if (err != ESP_OK || stored > SNIFFER_MODE_MAX) {
        return SNIFFER_MODE_WIFI;
    }
#if !CONFIG_SOC_IEEE802154_SUPPORTED
    if (stored == SNIFFER_MODE_154) {
        //An NVS image carried over from a chip that has the 802.15.4 radio; this one does not.
        return SNIFFER_MODE_WIFI;
    }
#endif
#if !CONFIG_SOC_WIFI_SUPPORT_5G
    if (stored == SNIFFER_MODE_ITS) {
        //The same for ITS-G5, which needs the 5 GHz radio
        return SNIFFER_MODE_WIFI;
    }
#endif
    return (sniffer_mode_t)stored;
}

static void save_mode(sniffer_mode_t mode)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "cannot open NVS to remember the mode: %s", esp_err_to_name(err));
        return;
    }
    err = nvs_set_u8(nvs, NVS_KEY_MODE, (uint8_t)mode);
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }
    nvs_close(nvs);
    if (err != ESP_OK) {
        //Worth saying out loud: the reboot would otherwise come up in the old mode and look like a hang
        ESP_LOGE(TAG, "cannot remember the mode: %s", esp_err_to_name(err));
    }
}

void app_main(void)
{
    usb_serial_init();

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    //Everything below depends on which radio this boot belongs to: the default channel list, the
    //link type in the PCAP header a host reads first, and which driver is started.
    s_mode = load_mode();
    switch (s_mode) {
    case SNIFFER_MODE_154: s_pcap_global_hdr.network = PCAP_NETWORK_154; break;
    case SNIFFER_MODE_BLE: s_pcap_global_hdr.network = PCAP_NETWORK_BLE; break;
    case SNIFFER_MODE_ITS: s_pcap_global_hdr.network = PCAP_NETWORK_ITS; break;
    default:               s_pcap_global_hdr.network = PCAP_NETWORK; break;
    }

    s_ringbuf = xRingbufferCreate(CONFIG_SNIFFER_RINGBUF_SIZE, RINGBUF_TYPE_NOSPLIT);
    s_start_queue = xQueueCreate(1, sizeof(start_req_t));
    s_scan_mutex = xSemaphoreCreateMutex();
    if (s_ringbuf == NULL || s_start_queue == NULL || s_scan_mutex == NULL) {
        ESP_LOGE(TAG, "out of memory");
        abort();
    }

    uint8_t list[MAX_SCAN_CHANNELS];
    size_t count;
    build_default_list(list, &count);
    set_scan_list(list, count); /* before the hop task exists, so it starts on the right channel */

    //The writer sends the start marker and the PCAP global header before the first frame can arrive
    xTaskCreate(serial_writer_task, "serial_writer", 4096, NULL, 6, NULL);
    //Only the radio this boot is for. The other drivers are never initialised, which is the whole
    //point: nothing can hand the antenna over, so nothing can leave it wedged.
    switch (s_mode) {
#if CONFIG_SOC_IEEE802154_SUPPORTED
    case SNIFFER_MODE_154: sniffer_154_init(); break;
#endif
    case SNIFFER_MODE_BLE: sniffer_ble_init(); break;
    default:               wifi_sniffer_init(); break; /* ITS-G5 as well: it is the Wi-Fi radio */
    }
    xTaskCreate(channel_hop_task, "channel_hop", 4096, NULL, 4, &s_hop_task);
    xTaskCreate(command_task, "command", 4096, NULL, 5, NULL);

    const char *radio = mode_radio_name(s_mode);
    ESP_LOGI(TAG, "capturing with the %s radio", radio);

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(10000));
        ESP_LOGI(TAG, "%s ch %3u of %u (%" PRIu32 " ms) | captured %" PRIu32
                      " | dropped: buffer %" PRIu32 ", usb %" PRIu32 ", oversize %" PRIu32,
                 radio, s_channel, (unsigned)s_scan_count, s_dwell_ms, s_captured, s_dropped_ringbuf,
                 s_dropped_usb, s_oversize);
#if NGV_SUPPORTED
        ngv_mode_t ngv = s_ngv_mode;
        if (ngv != NGV_OFF) {
            ESP_LOGI(TAG, "NGV %s since START: seen %" PRIu32 " (errored %" PRIu32 ", misc %" PRIu32
                          ", candidates %" PRIu32 ") | passed on %" PRIu32 " | rate-limited %" PRIu32
                          ", buffer full %" PRIu32 ", truncated %" PRIu32 " | last: rx_state 0x%02x rate 0x%02x"
                          " format %u type %u sig_len %u dump_len %u block %u | filter 0x%08" PRIx32,
                     ngv_mode_name(ngv), s_ngv_seen, s_ngv_errored, s_ngv_misc, s_ngv_candidates,
                     s_ngv_forwarded, s_ngv_rate_limited, s_ngv_ring_full, s_ngv_truncated,
                     s_ngv_last_rx_state, s_ngv_last_rate, s_ngv_last_bb_format, s_ngv_last_type,
                     s_ngv_last_sig_len, s_ngv_last_dump_len, s_ngv_last_block, filter_readback());
        }
#endif
    }
}
