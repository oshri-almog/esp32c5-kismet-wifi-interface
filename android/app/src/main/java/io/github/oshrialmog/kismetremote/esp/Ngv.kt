package io.github.oshrialmog.kismetremote.esp

import java.nio.ByteBuffer
import java.nio.ByteOrder

/**
 * The 802.11bd (NGV) detector of a V2X board, board.py's ngv= ("The NGV detector" in the C
 * helper). An NGV PPDU starts with the legacy preamble an 802.11p receiver locks on to; the board,
 * which cannot decode the rest, hears an FCS-failed frame whose first octets are the NGV signal
 * fields, and Kismet's ITSG5 phy tells an NGV PPDU by them. The board passes such frames on only
 * when START asks for it: [CAND] adds NGV=CAND (errored frames at 3 Mb/s with at least 7 octets),
 * [ALL] NGV=ALL (every errored frame, and metadata-only ones); [OFF], the default, leaves START as
 * it always was. V2X only, and only an ESP32-C5 has it: an ESP32-S3 answers NGV=NO.
 *
 * [key] is the helpers' ngv= word (off, on, all), which the settings store.
 */
enum class NgvMode(val key: String, val label: String, val startWord: String) {
    OFF("off", "Off", ""),
    CAND("on", "Candidates", " NGV=CAND"),
    ALL("all", "All", " NGV=ALL");

    companion object {
        fun fromKey(key: String?): NgvMode? = entries.firstOrNull { it.key == key }

        /**
         * What a board's START asks for: its setting on V2X, nothing on another radio (board.py
         * ignores ngv= there) or on a board the flasher found to be an ESP32-S3, which has no V2X.
         */
        fun forBoard(radio: Radio, setting: NgvMode, knownS3: Boolean = false): NgvMode =
            if (radio == Radio.ITS && !knownS3) setting else OFF
    }
}

/** The detector's answers after the marker's nonce, " NGV=<word>" (board.py's NGV_ANSWERS). */
val NGV_ANSWERS = listOf("OFF", "CAND", "ALL", "NO")

/**
 * The NGV detector's counters, from the stats record it sends every 5 seconds: radiotap vendor
 * type 3, 80 bytes. Never a packet: a status ("ngv-stats"). board.py's ngv_stats().
 */
data class NgvStats(
    /** 1 CAND, 2 ALL */
    val mode: Int,
    val uptimeMs: Long,
    val seen: Long,
    val errored: Long,
    val misc: Long,
    val candidates: Long,
    val forwarded: Long,
    val rateLimited: Long,
    val ringFull: Long,
    val truncated: Long,
) {
    /** The stats status, in the C helper's and board.py's words */
    fun text(name: String): String =
        "$name: NGV detector ${if (mode == 2) "all" else "on"}: the board heard $seen frames with errors " +
            "($misc metadata only, $candidates at 3 Mb/s), passed on $forwarded, dropped $rateLimited over the rate limit " +
            "and $ringFull for a full buffer"

    companion object {
        const val LEN = 80
        /** After the first of a stream, a stats status goes when it changed, at most this often */
        const val EVERY_MS = 60_000L
        private val HEAD = hex("000050006e0000104000")
        private val MID = hex("40418080")
        private val TLV = hex("1e003c0002e5c50003000000")

        private fun hex(s: String) = s.chunked(2).map { it.toInt(16).toByte() }.toByteArray()

        private fun matches(r: ByteArray, at: Int, want: ByteArray): Boolean {
            for (i in want.indices) if (r[at + i] != want[i]) return false
            return true
        }

        /**
         * The counters of a stats record, null for any other record. Matched on all its fixed bytes
         * but the frequency (10-11): no 802.11 record of the board can be one, their radiotap
         * headers are 16 bytes long.
         */
        fun parse(r: ByteArray): NgvStats? {
            if (r.size != LEN || !matches(r, 0, HEAD) || !matches(r, 12, MID) || !matches(r, 16, TLV) || r[28].toInt() != 1) {
                return null
            }
            val b = ByteBuffer.wrap(r).order(ByteOrder.LITTLE_ENDIAN)
            fun u32(at: Int) = b.getInt(28 + at).toLong() and 0xFFFFFFFFL
            return NgvStats(
                mode = r[29].toInt() and 0xFF,
                uptimeMs = u32(4),
                seen = u32(8),
                errored = u32(12),
                misc = u32(16),
                candidates = u32(20),
                forwarded = u32(24),
                rateLimited = u32(28),
                ringFull = u32(32),
                truncated = u32(36),
            )
        }
    }
}
