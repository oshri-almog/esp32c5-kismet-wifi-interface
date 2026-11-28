package io.github.oshrialmog.kismetremote.esp

import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.math.abs
import kotlin.math.floor
import kotlin.math.sign

/**
 * What the board's records need before Kismet takes them, as the Python helper (remote.py) and
 * the C helper do it: the 802.15.4 TAP header unwrapped, the frequency of a Wi-Fi record (and the
 * channel of a V2X one), and the CRC flags of a Bluetooth LE record from older firmware.
 */
object Records {

    // ------------------------------------------------------------------------------------------
    // 802.15.4: the board's TAP header in, a plain frame and a signal block out
    // ------------------------------------------------------------------------------------------

    private const val TAP_TLV_RSS = 1
    private const val TAP_TLV_CHANNEL = 3

    class Tap(val frame: ByteArray, val channel: Int, val rss: Float?, val headerLen: Int)

    /**
     * Splits an 802.15.4 TAP record (link type 283) into the MAC frame, the channel, the RSS in dBm
     * and the header's length. Kismet's TAP parser assumes a fixed 28 byte header and would misread
     * the board's, so the frame goes to Kismet as 802.15.4 without FCS (230) and the two TLVs it
     * needs go into the signal block. null when the header does not hold together.
     */
    fun rewrapTap(record: ByteArray): Tap? {
        if (record.size < 4) return null
        val bb = ByteBuffer.wrap(record).order(ByteOrder.LITTLE_ENDIAN)
        val version = record[0].toInt() and 0xFF
        val hdrLen = bb.getShort(2).toInt() and 0xFFFF
        if (version != 0 || hdrLen < 4 || hdrLen % 4 != 0 || hdrLen >= record.size) return null
        var channel: Int? = null
        var rss: Float? = null
        var pos = 4
        while (pos < hdrLen) {
            if (pos + 4 > hdrLen) return null
            val type = bb.getShort(pos).toInt() and 0xFFFF
            val len = bb.getShort(pos + 2).toInt() and 0xFFFF
            val value = pos + 4
            pos = pos + 4 + (len + 3) / 4 * 4
            if (pos > hdrLen) return null
            when (type) {
                TAP_TLV_RSS -> {
                    if (len != 4) return null
                    val v = bb.getFloat(value)
                    if (v.isNaN() || v.isInfinite()) return null
                    rss = v
                }
                TAP_TLV_CHANNEL -> {
                    if (len != 3) return null  // u16 channel, u8 page
                    channel = bb.getShort(value).toInt() and 0xFFFF
                }
            }
        }
        if (channel == null || channel !in 11..26) return null
        return Tap(record.copyOfRange(hdrLen, record.size), channel, rss, hdrLen)
    }

    fun zigbeeFreqKhz(channel: Int): Long = (2405L + 5 * (channel - 11)) * 1000

    /** Half away from zero, like C's round(), which the C helper uses. */
    fun cRound(x: Float): Int {
        val d = x.toDouble()
        return (sign(d) * floor(abs(d) + 0.5)).toInt()
    }

    // ------------------------------------------------------------------------------------------
    // Wi-Fi: the frequency in the radiotap header
    // ------------------------------------------------------------------------------------------

    private const val RADIOTAP_TSFT = 0
    private const val RADIOTAP_FLAGS = 1
    private const val RADIOTAP_RATE = 2
    private const val RADIOTAP_CHANNEL = 3
    private const val RADIOTAP_EXT = 31

    /** The frequency of a radiotap header's Channel field, in kHz; 0 when there is none. */
    fun radiotapFreqKhz(record: ByteArray): Long {
        if (record.size < 8) return 0
        val bb = ByteBuffer.wrap(record).order(ByteOrder.LITTLE_ENDIAN)
        val version = record[0].toInt() and 0xFF
        val length = bb.getShort(2).toInt() and 0xFFFF
        val present = bb.getInt(4).toLong() and 0xFFFFFFFFL
        if (version != 0 || length < 8 || length > record.size || present and (1L shl RADIOTAP_CHANNEL) == 0L) return 0
        var pos = 8
        var word = present
        while (word and (1L shl RADIOTAP_EXT) != 0L) {
            if (pos + 4 > length) return 0
            word = bb.getInt(pos).toLong() and 0xFFFFFFFFL
            pos += 4
        }
        if (present and (1L shl RADIOTAP_TSFT) != 0L) pos = (pos + 7) / 8 * 8 + 8
        if (present and (1L shl RADIOTAP_FLAGS) != 0L) pos += 1
        if (present and (1L shl RADIOTAP_RATE) != 0L) pos += 1
        pos += pos % 2
        if (pos + 4 > length) return 0
        return (bb.getShort(pos).toLong() and 0xFFFF) * 1000
    }

    // ------------------------------------------------------------------------------------------
    // V2X (ITS-G5): the Wi-Fi radiotap records, and the channel of their frequency
    // ------------------------------------------------------------------------------------------

    /**
     * The V2X channel of a radiotap frequency, as the signal block names it: "180" for 5900 MHz
     * (channel N is at 5000 + 5 N MHz). The firmware writes the channel it tuned, not the one the
     * Wi-Fi driver reports in this mode (140). null for a frequency that is no V2X channel's: such
     * a record goes to Kismet with its frequency alone, as a Wi-Fi record does.
     */
    fun itsChannel(freqKhz: Long): String? {
        if (freqKhz <= 0 || freqKhz % 5000 != 0L) return null
        val ch = (freqKhz / 1000 - 5000) / 5
        return if (ch in 1..Channels.MAX_CHANNEL && Channels.isValid(ch.toInt(), Radio.ITS)) ch.toString() else null
    }

    // ------------------------------------------------------------------------------------------
    // Bluetooth LE: the CRC flags Kismet needs
    // ------------------------------------------------------------------------------------------

    private const val BTLE_PHDR_LEN = 10
    private const val BTLE_AA_LEN = 4
    private const val BTLE_CRC_LEN = 3
    private const val BTLE_MIN_RECORD = BTLE_PHDR_LEN + BTLE_AA_LEN + 2 + BTLE_CRC_LEN
    private const val BTLE_MAX_RECORD = BTLE_PHDR_LEN + BTLE_AA_LEN + 2 + 255 + BTLE_CRC_LEN
    private const val BTLE_FLAG_CRC_CHECKED = 0x0400
    private const val BTLE_FLAG_CRC_VALID = 0x0800

    /** The advertising channel CRC, shifted in least significant bit first from 0x555555 (0xAAAAAA reflected). */
    fun btleAdvCrc(pdu: ByteArray, from: Int = 0, to: Int = pdu.size): Int {
        var state = 0xAAAAAA
        for (i in from until to) {
            var cur = pdu[i].toInt() and 0xFF
            repeat(8) {
                val feedback = (state xor cur) and 1
                cur = cur ushr 1
                state = state ushr 1
                if (feedback != 0) {
                    state = state or (1 shl 23)
                    state = state xor 0x5A6000
                }
            }
        }
        return state
    }

    /**
     * A BTLE record as Kismet takes it: the record and whether it was changed, or null when it is
     * too short (or, needing the fix, too long) to be one. Older firmware leaves "CRC checked" and
     * "CRC valid" clear and the CRC zeroed, and Kismet would drop every packet; such a record gets
     * the CRC of its PDU and both flags.
     */
    fun fixBtle(record: ByteArray): Pair<ByteArray, Boolean>? {
        if (record.size < BTLE_MIN_RECORD) return null
        val flags = (record[8].toInt() and 0xFF) or ((record[9].toInt() and 0xFF) shl 8)
        if (flags and BTLE_FLAG_CRC_CHECKED != 0) return record to false
        if (record.size > BTLE_MAX_RECORD) return null
        val fixed = record.copyOf()
        val crc = btleAdvCrc(fixed, BTLE_PHDR_LEN + BTLE_AA_LEN, fixed.size - BTLE_CRC_LEN)
        fixed[fixed.size - 3] = (crc and 0xFF).toByte()
        fixed[fixed.size - 2] = ((crc ushr 8) and 0xFF).toByte()
        fixed[fixed.size - 1] = ((crc ushr 16) and 0xFF).toByte()
        val newFlags = flags or BTLE_FLAG_CRC_CHECKED or BTLE_FLAG_CRC_VALID
        fixed[8] = (newFlags and 0xFF).toByte()
        fixed[9] = ((newFlags ushr 8) and 0xFF).toByte()
        return fixed to true
    }

    const val BTLE_FREQ_KHZ = 2402000L
    const val BTLE_CHANNEL = "37"
}
