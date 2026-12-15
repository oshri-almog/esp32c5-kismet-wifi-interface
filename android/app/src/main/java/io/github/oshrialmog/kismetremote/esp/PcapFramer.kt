package io.github.oshrialmog.kismetremote.esp

/**
 * Reading the board's stream, by the same rules as board.py (and kismet/capture_esp32c5/
 * capture_esp32c5.c), step for step, so that all three make the same of the same bytes. The wiki's
 * Firmware-Protocol page ("Syncing on the stream") has the rules.
 */

private val START_MARKER = "<<START>>".toByteArray(Charsets.US_ASCII)
private val PCAP_MAGIC_VER = byteArrayOf(0xD4.toByte(), 0xC3.toByte(), 0xB2.toByte(), 0xA1.toByte(), 2, 0, 4, 0)
// "<<START>> " + 16 nonce characters + " NGV=CAND" + "\r\n", less one: kept between reads, a marker may be split
private const val MARKER_TAIL = 9 + 1 + 16 + 9 + 2 - 1
private val NGV_WORD = " NGV=".toByteArray(Charsets.US_ASCII)

const val PCAP_GLOBAL_HDR_LEN = 24
const val PCAP_REC_HDR_LEN = 16
const val MAX_RECORD_LEN = 16384

private fun isNonceByte(b: Int) = b in '0'.code..'9'.code || b in 'A'.code..'Z'.code || b in 'a'.code..'z'.code

/** A growable byte buffer with cheap removal from the front. */
class ByteQueue {
    var data = ByteArray(65536)
        private set
    var start = 0
        private set
    var end = 0
        private set
    val size get() = end - start

    operator fun get(i: Int): Int = data[start + i].toInt() and 0xFF

    fun append(src: ByteArray, off: Int = 0, len: Int = src.size - off) {
        if (end + len > data.size) {
            if (size + len <= data.size / 2) {
                System.arraycopy(data, start, data, 0, size)
            } else {
                val bigger = ByteArray(maxOf(data.size * 2, size + len))
                System.arraycopy(data, start, bigger, 0, size)
                data = bigger
            }
            end -= start
            start = 0
        }
        System.arraycopy(src, off, data, end, len)
        end += len
    }

    fun drop(n: Int) {
        start += minOf(n, size)
        if (start == end) { start = 0; end = 0 }
    }

    fun clear() { start = 0; end = 0 }

    fun copy(from: Int, to: Int): ByteArray = data.copyOfRange(start + from, start + to)

    fun startsWith(prefix: ByteArray, at: Int): Boolean {
        if (at + prefix.size > size) return false
        for (k in prefix.indices) if (this[at + k] != (prefix[k].toInt() and 0xFF)) return false
        return true
    }

    fun u32(at: Int): Long =
        (this[at].toLong()) or (this[at + 1].toLong() shl 8) or (this[at + 2].toLong() shl 16) or (this[at + 3].toLong() shl 24)

    fun u16(at: Int): Int = this[at] or (this[at + 1] shl 8)

    fun takeAll(): ByteArray = copy(0, size).also { clear() }
}

/**
 * Finds the start marker in a stream that may hold boot messages or stale capture data. A marker
 * may end with the NGV detector's answer ([ngvAnswer]); any other word after the nonce makes it
 * no marker.
 */
class MarkerScanner {
    val buf = ByteQueue()
    /** The NGV detector's answer in the last marker found: "CAND" ..., null for none */
    var ngvAnswer: String? = null
        private set

    /** The bytes after the marker line, or null. With a nonce only that marker is accepted. */
    fun feed(data: ByteArray, nonce: String?): ByteArray? {
        buf.append(data)
        var pos = 0
        while (true) {
            val m = findMarker(pos) ?: break
            if (nonce == null || m.nonce == nonce) {
                val rest = buf.copy(m.end, buf.size)
                ngvAnswer = m.ngv
                buf.clear()
                return rest
            }
            pos = m.end
        }
        buf.drop(maxOf(pos, buf.size - MARKER_TAIL))
        return null
    }

    private class Match(val nonce: String?, val ngv: String?, val end: Int)

    /** The regex <<START>>(?: ([0-9A-Za-z]{1,16})(?: NGV=(OFF|CAND|ALL|NO))?)?\r?\n, from pos on (board.py's MARKER_RE). */
    private fun findMarker(from: Int): Match? {
        var at = from
        while (at + START_MARKER.size <= buf.size) {
            if (!buf.startsWith(START_MARKER, at)) { at++; continue }
            var q = at + START_MARKER.size
            var nonce: String? = null
            var ngv: String? = null
            if (q < buf.size && buf[q] == 0x20) {
                var n = q + 1
                while (n < buf.size && n - (q + 1) < 16 && isNonceByte(buf[n])) n++
                if (n > q + 1) {
                    nonce = String(buf.copy(q + 1, n), Charsets.US_ASCII)
                    q = n
                    // " NGV=" and one of the answers, or nothing of it
                    if (buf.startsWith(NGV_WORD, q)) {
                        val w = q + NGV_WORD.size
                        NGV_ANSWERS.firstOrNull { buf.startsWith(it.toByteArray(Charsets.US_ASCII), w) }?.let {
                            ngv = it
                            q = w + it.length
                        }
                    }
                }
            }
            if (q < buf.size && buf[q] == 0x0D) q++
            if (q < buf.size && buf[q] == 0x0A) return Match(nonce, ngv, q + 1)
            // a nonce that did not end in a line end: the regex tries the marker without one
            if (nonce != null) {
                var q2 = at + START_MARKER.size
                if (q2 < buf.size && buf[q2] == 0x0D) q2++
                if (q2 < buf.size && buf[q2] == 0x0A) return Match(null, null, q2 + 1)
            }
            at++
        }
        return null
    }
}

/**
 * The NGV detector's answer at [at], where a marker's nonce ends: (offset after it, answer) for
 * " NGV=" and OFF, CAND, ALL or NO, (at, null) for none; (0, null) when another word is there, so no
 * marker; (-1, null) when the buffer ends while it still could be one. board.py's ngv_answer_at()
 * and the C helper's.
 */
fun ngvAnswerAt(buf: ByteQueue, at: Int): Pair<Int, String?> {
    val n = buf.size
    if (at >= n) return -1 to null
    if (buf[at] != 0x20) return at to null
    var q = at
    for (c in NGV_WORD) {
        if (q >= n) return -1 to null
        if (buf[q] != c.toInt()) return 0 to null
        q++
    }
    var end = q
    while (end < n && buf[end] in 0x41..0x5A) end++  // A-Z: the word runs to the line end
    if (end >= n) return (if (end - q <= 4) -1 else 0) to null
    val word = String(buf.copy(q, end), Charsets.US_ASCII)
    return if (word in NGV_ANSWERS) end to word else 0 to null
}

/**
 * Does a new stream start at [at]: "<<START>>", optionally " " and 1 to 16 letters or digits (and
 * then optionally the NGV detector's answer, " NGV=" and OFF, CAND, ALL or NO), optionally "\r",
 * then "\n" and the first 8 bytes of a PCAP global header? 1 if it does, 0 if not, -1 when the
 * buffer ends while it still could.
 */
fun signatureAt(buf: ByteQueue, at: Int): Int {
    val n = buf.size
    var q = at
    for (c in START_MARKER) {
        if (q >= n) return -1
        if (buf[q] != c.toInt()) return 0
        q++
    }
    if (q >= n) return -1
    if (buf[q] == 0x20) {
        q++
        var count = 0
        while (count < 16 && q < n && isNonceByte(buf[q])) { q++; count++ }
        if (q >= n) return -1
        if (count == 0) return 0
        val after = ngvAnswerAt(buf, q).first
        if (after <= 0) return if (after < 0) -1 else 0
        q = after
        if (q >= n) return -1
    }
    if (buf[q] == 0x0D) {
        q++
        if (q >= n) return -1
    }
    if (buf[q] != 0x0A) return 0
    q++
    for (c in PCAP_MAGIC_VER) {
        if (q >= n) return -1
        if (buf[q] != (c.toInt() and 0xFF)) return 0
        q++
    }
    return 1
}

/** The first offset in [start, end) where signatureAt() is not 0, or null. */
fun findSignature(buf: ByteQueue, start: Int, end: Int): Int? {
    val stop = minOf(end, buf.size)
    for (at in start until stop) {
        if (buf[at] == '<'.code && signatureAt(buf, at) != 0) return at
    }
    return null
}

/** One record: the PCAP record header's time and length, and the frame. */
class PcapRecord(val tsSec: Long, val tsUsec: Long, val origLen: Int, val payload: ByteArray)

/**
 * Cuts the stream into the global header and whole records and notices when it stops making
 * sense (board.py's PcapFramer, whose comment has the rules). Nothing inside a record is ever read
 * as part of the stream: anyone on the air chooses what is in the frames.
 */
class PcapFramer(var linktype: Int? = null) {
    val buf = ByteQueue()
    var records = 0L
        private set
    var needGlobalHeader = true
        private set
    private var kept = 0
    /** Whether the last global header had the expected link type; null before one came. */
    var rightLinktype: Boolean? = null
    /** Why sync was lost, set by feed(). */
    var syncLost: String? = null
        private set
    /**
     * The link type of the global header that lost sync, when that was why; null otherwise. What
     * a board whose firmware lacks the radio answers in: the one it stayed on.
     */
    var lostLinktype: Int? = null
        private set

    /** Sync was lost: the next marker is followed by a new global header. Returns the unparsed bytes. */
    fun resync(): ByteArray {
        val rest = buf.takeAll()
        needGlobalHeader = true
        kept = 0
        syncLost = null
        lostLinktype = null
        return rest
    }

    fun feed(data: ByteArray): List<PcapRecord> {
        buf.append(data)
        val out = mutableListOf<PcapRecord>()
        var pos = kept
        var prev: Int? = if (kept != 0) 0 else null
        var lost: String? = null
        if (needGlobalHeader) {
            if (buf.size < PCAP_GLOBAL_HDR_LEN) return out
            val magic = buf.u32(0)
            val major = buf.u16(4)
            val minor = buf.u16(6)
            val network = buf.u32(20).toInt()
            val want = linktype
            if (magic != 0xA1B2C3D4L || major != 2 || minor != 4) {
                lost = "bad PCAP global header"
            } else if (want != null && network != want) {
                rightLinktype = false
                lostLinktype = network
                lost = "the board sends link type $network, not $want"
            } else {
                if (want == null) linktype = network
                rightLinktype = true
                pos = PCAP_GLOBAL_HDR_LEN
                needGlobalHeader = false
            }
        }
        while (lost == null && buf.size - pos >= PCAP_REC_HDR_LEN) {
            if (buf.startsWith(START_MARKER, pos) || (buf[pos] == 0x0A && buf.startsWith(START_MARKER, pos + 1))) {
                lost = "the board restarted the stream"
                break
            }
            val tsSec = buf.u32(pos)
            val tsUsec = buf.u32(pos + 4)
            val inclLen = buf.u32(pos + 8)
            val origLen = buf.u32(pos + 12)
            if (tsUsec >= 1_000_000 || inclLen > origLen || inclLen <= 0 || inclLen > MAX_RECORD_LEN) {
                lost = "damaged PCAP record"
                val at = findSignature(buf, prev ?: pos, pos + PCAP_REC_HDR_LEN)
                if (at != null) pos = at
                break
            }
            val end = pos + PCAP_REC_HDR_LEN + inclLen.toInt()
            if (end > buf.size) break
            out.add(PcapRecord(tsSec, tsUsec, origLen.toInt(), buf.copy(pos + PCAP_REC_HDR_LEN, end)))
            records++
            prev = pos
            pos = end
        }
        if (lost != null) {
            buf.drop(pos)
            kept = 0
            syncLost = lost
            return out
        }
        // keep the last record passed on for rule 2c, drop what came before it
        val keepFrom = prev ?: pos
        buf.drop(keepFrom)
        kept = pos - keepFrom
        return out
    }
}
