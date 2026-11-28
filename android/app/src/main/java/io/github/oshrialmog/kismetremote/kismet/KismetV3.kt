package io.github.oshrialmog.kismetremote.kismet

import java.nio.ByteBuffer
import java.nio.ByteOrder

/**
 * Kismet's external capture protocol, version 3: frames, and the messages a remote capture helper
 * exchanges with the server. A port of the Python helper's esp32c5_kismet/kismet_v3.py, with the
 * same fields in the same order and the same msgpack types, so the bytes are the ones Kismet's own
 * capture_framework.c sends. The numbers come from Kismet's kis_external_packet.h (master cfe4270).
 *
 * A frame is a 20 byte header in network byte order and a msgpack map keyed by small integers:
 *
 *     signature 0xDECAFBAD | sentinel 0xA9A9 | version 3 | map length | packet type | code | seqno
 *       (u32)                (u16)            (u16)       (u32)        (u16)         (u16)  (u32)
 *
 * Over the websocket each binary message holds exactly one frame.
 */
object KismetV3 {
    const val PROTO_SIG = 0xDECAFBADL
    const val V2_SIG = 0xABCD
    const val V3_SIG = 0xA9A9
    const val V3_VERSION = 3
    const val HEADER_LEN = 20
    private const val V2_HEADER_LEN = 4 + 2 + 2 + 4 + 32 + 4
    private const val MAX_FRAME_LEN = 16 shl 20

    // Packet types
    const val CMD_REGISTER = 1
    const val CMD_PING = 2
    const val CMD_PONG = 3
    const val CMD_SHUTDOWN = 4
    const val CMD_MESSAGE = 5
    const val CMD_ERROR = 6
    const val KDS_PROBEREQ = 10
    const val KDS_PROBEREPORT = 11
    const val KDS_OPENREQ = 12
    const val KDS_OPENREPORT = 13
    const val KDS_LISTREQ = 14
    const val KDS_LISTREPORT = 15
    const val KDS_PACKET = 16
    const val KDS_CONFIGREQ = 17
    const val KDS_CONFIGREPORT = 18
    const val KDS_NEWSOURCE = 19

    val PACKET_NAMES = mapOf(
        1 to "REGISTER", 2 to "PING", 3 to "PONG", 4 to "SHUTDOWN", 5 to "MESSAGE", 6 to "ERROR",
        10 to "PROBEREQ", 11 to "PROBEREPORT", 12 to "OPENREQ", 13 to "OPENREPORT", 14 to "LISTREQ",
        15 to "LISTREPORT", 16 to "PACKET", 17 to "CONFIGREQ", 18 to "CONFIGREPORT", 19 to "NEWSOURCE",
    )

    // Message levels
    const val MSG_DEBUG = 1
    const val MSG_INFO = 2
    const val MSG_ERROR = 4
    const val MSG_ALERT = 8
    const val MSG_FATAL = 16

    // Field ids, one group per packet type or sub-block
    const val SHUTDOWN_FIELD_REASON = 1
    const val MESSAGE_FIELD_TYPE = 1
    const val MESSAGE_FIELD_STRING = 2
    const val ERROR_FIELD_STRING = 1

    const val CHANHOP_FIELD_RATE = 1
    const val CHANHOP_FIELD_SHUFFLE = 2
    const val CHANHOP_FIELD_SKIP = 3
    const val CHANHOP_FIELD_OFFSET = 4
    const val CHANHOP_FIELD_CHAN_LIST = 5
    const val CHANHOP_FIELD_ENABLED = 6

    const val INTERFACE_FIELD_IFACE = 1
    const val INTERFACE_FIELD_FLAGS = 2
    const val INTERFACE_FIELD_HW = 3
    const val INTERFACE_FIELD_CAPIFACE = 4
    const val INTERFACE_FIELD_CHANNEL = 5
    const val INTERFACE_FIELD_CHAN_LIST = 6

    const val GPS_FIELD_LAT = 1
    const val GPS_FIELD_LON = 2
    const val GPS_FIELD_ALT = 3
    const val GPS_FIELD_FIX = 4
    const val GPS_FIELD_SPEED = 5
    const val GPS_FIELD_HEADING = 6
    const val GPS_FIELD_PRECISION = 7
    const val GPS_FIELD_TS_S = 8
    const val GPS_FIELD_TS_US = 9
    const val GPS_FIELD_TYPE = 10
    const val GPS_FIELD_NAME = 11

    const val SIGNAL_FIELD_SIGNAL_DBM = 1
    const val SIGNAL_FIELD_FREQ_KHZ = 5
    const val SIGNAL_FIELD_CHANNEL = 7

    const val PACKET_FIELD_DLT = 1
    const val PACKET_FIELD_TS_S = 2
    const val PACKET_FIELD_TS_US = 3
    const val PACKET_FIELD_LENGTH = 4
    const val PACKET_FIELD_CONTENT = 6

    const val JSON_FIELD_TYPE = 1
    const val JSON_FIELD_TS_S = 2
    const val JSON_FIELD_TS_US = 3
    const val JSON_FIELD_JSON = 4

    const val DATAREPORT_FIELD_GPSBLOCK = 1
    const val DATAREPORT_FIELD_SIGNALBLOCK = 2
    const val DATAREPORT_FIELD_PACKETBLOCK = 4
    const val DATAREPORT_FIELD_JSONBLOCK = 5

    const val PROBEREQ_FIELD_DEFINITION = 1
    const val PROBEREPORT_FIELD_SEQNO = 1
    const val PROBEREPORT_FIELD_INTERFACE = 2
    const val PROBEREPORT_FIELD_MSG = 3
    const val OPENREQ_FIELD_DEFINITION = 1

    const val OPENREPORT_FIELD_SEQNO = 1
    const val OPENREPORT_FIELD_DLT = 2
    const val OPENREPORT_FIELD_CAPIF = 3
    const val OPENREPORT_FIELD_CHAN_LIST = 4
    const val OPENREPORT_FIELD_CHANNEL = 5
    const val OPENREPORT_FIELD_CHANHOPBLOCK = 6
    const val OPENREPORT_FIELD_HARDWARE = 7
    const val OPENREPORT_FIELD_UUID = 8
    const val OPENREPORT_FIELD_MSG = 9
    const val OPENREPORT_FIELD_VERSION = 10

    const val CONFIGREQ_FIELD_CHANNEL = 1
    const val CONFIGREQ_FIELD_CHANHOPBLOCK = 2
    const val CONFIGREPORT_FIELD_SEQNO = 1
    const val CONFIGREPORT_FIELD_CHANNEL = 2
    const val CONFIGREPORT_FIELD_CHANHOPBLOCK = 3
    const val CONFIGREPORT_FIELD_MSG = 4
    const val NEWSOURCE_FIELD_DEFINITION = 1
    const val NEWSOURCE_FIELD_SOURCETYPE = 2
    const val NEWSOURCE_FIELD_UUID = 3

    class ProtocolError(message: String) : Exception(message)

    /** A received frame. Map keys are Long, as msgpack reads them; [get] looks one up by its id. */
    class Frame(val type: Int, val code: Int, val seqno: Long, val fields: Map<Any?, Any?>) {
        operator fun get(id: Int): Any? = fields[id.toLong()]
        val name: String get() = PACKET_NAMES[type] ?: type.toString()
    }

    // ------------------------------------------------------------------------------------------
    // Frames
    // ------------------------------------------------------------------------------------------

    /** One frame as cf_prepare_packet() lays it out. fields == null: no content at all, as a PONG. */
    fun frame(type: Int, seqno: Long, code: Int = 0, fields: Map<Int, Any?>? = null): ByteArray {
        val data = if (fields != null) MsgPack.pack(fields) else ByteArray(0)
        val bb = ByteBuffer.allocate(HEADER_LEN + data.size).order(ByteOrder.BIG_ENDIAN)
        bb.putInt(PROTO_SIG.toInt())
        bb.putShort(V3_SIG.toShort())
        bb.putShort(V3_VERSION.toShort())
        bb.putInt(data.size)
        bb.putShort(type.toShort())
        bb.putShort(code.toShort())
        bb.putInt(seqno.toInt())
        bb.put(data)
        return bb.array()
    }

    /** The packet type of a frame this side built, for logging. */
    fun typeOf(frame: ByteArray): Int =
        ((frame[12].toInt() and 0xFF) shl 8) or (frame[13].toInt() and 0xFF)

    /**
     * A websocket message, which holds exactly one whole frame. A legacy v2 PING is answered like a
     * v3 one, as capture_framework.c does: Kismet uses it to learn which protocol a helper speaks.
     */
    fun decode(message: ByteArray): Frame {
        if (message.size < 12) throw ProtocolError("truncated frame (${message.size} bytes)")
        val bb = ByteBuffer.wrap(message).order(ByteOrder.BIG_ENDIAN)
        val signature = bb.getInt(0).toLong() and 0xFFFFFFFFL
        val sentinel = bb.getShort(4).toInt() and 0xFFFF
        val version = bb.getShort(6).toInt() and 0xFFFF
        val length = bb.getInt(8).toLong() and 0xFFFFFFFFL
        if (signature != PROTO_SIG) throw ProtocolError("not a Kismet frame (signature %08X)".format(signature))
        if (length > MAX_FRAME_LEN) throw ProtocolError("frame of $length bytes is too large")
        if (sentinel == V2_SIG) {
            if (message.size < V2_HEADER_LEN + length) throw ProtocolError("truncated v2 frame")
            val command = String(message, 12, 32, Charsets.US_ASCII).substringBefore('\u0000')
            if (!command.equals("PING", ignoreCase = true)) {
                throw ProtocolError("Kismet speaks the older v2 protocol; it needs upgrading")
            }
            return Frame(CMD_PING, 0, bb.getInt(44).toLong() and 0xFFFFFFFFL, emptyMap())
        }
        if (sentinel != V3_SIG) throw ProtocolError("unknown Kismet protocol (sentinel %04X, version %d)".format(sentinel, version))
        if (message.size < HEADER_LEN + length) throw ProtocolError("truncated frame (${message.size} bytes)")
        val type = bb.getShort(12).toInt() and 0xFFFF
        val code = bb.getShort(14).toInt() and 0xFFFF
        val seqno = bb.getInt(16).toLong() and 0xFFFFFFFFL
        val fields: Map<Any?, Any?> = if (length == 0L) emptyMap() else {
            val v = try {
                MsgPack.unpack(message, HEADER_LEN, length.toInt())
            } catch (e: MsgPack.FormatException) {
                throw ProtocolError("unreadable msgpack content: ${e.message}")
            }
            @Suppress("UNCHECKED_CAST")
            v as? Map<Any?, Any?> ?: throw ProtocolError("frame content is not a map")
        }
        return Frame(type, code, seqno, fields)
    }

    // ------------------------------------------------------------------------------------------
    // What the helper sends (capture_framework.c's cf_send_* functions, field for field)
    // ------------------------------------------------------------------------------------------

    /** cf_send_pong: the PING's own sequence number, code 0, and no content, not even an empty map. */
    fun pong(pingSeqno: Long) = frame(CMD_PONG, pingSeqno)

    fun message(seqno: Long, text: String, level: Int = MSG_INFO) =
        frame(CMD_MESSAGE, seqno, 0, linkedMapOf(MESSAGE_FIELD_TYPE to level, MESSAGE_FIELD_STRING to text))

    /** cf_send_error: seqno is the request that failed or 0, and the header code is always 1. */
    fun error(seqno: Long, text: String?) =
        frame(CMD_ERROR, seqno, 1, if (text != null) linkedMapOf(ERROR_FIELD_STRING to text) else linkedMapOf())

    /**
     * Not in capture_framework.c. Kismet's handle_packet_shutdown_v3 reads the reason and puts the
     * source into error with it, which an ERROR packet does not do.
     */
    fun shutdown(seqno: Long, reason: String) =
        frame(CMD_SHUTDOWN, seqno, 0, linkedMapOf(SHUTDOWN_FIELD_REASON to reason))

    fun newsource(seqno: Long, definition: String, sourceType: String, uuid: String) =
        frame(KDS_NEWSOURCE, seqno, 0, linkedMapOf(
            NEWSOURCE_FIELD_DEFINITION to definition,
            NEWSOURCE_FIELD_SOURCETYPE to sourceType,
            NEWSOURCE_FIELD_UUID to uuid,
        ))

    /** A hop list, as a hop block reports it. */
    data class Hop(val channels: List<String>, val rate: Double, val shuffle: Boolean, val offset: Int, val skip: Int)

    private fun hopBlock(hop: Hop, enabled: Any): Map<Int, Any?> {
        val block = linkedMapOf<Int, Any?>()
        if (hop.channels.isNotEmpty()) block[CHANHOP_FIELD_CHAN_LIST] = hop.channels
        block[CHANHOP_FIELD_RATE] = hop.rate.toFloat()
        block[CHANHOP_FIELD_SHUFFLE] = hop.shuffle
        block[CHANHOP_FIELD_OFFSET] = hop.offset
        block[CHANHOP_FIELD_SKIP] = hop.skip
        block[CHANHOP_FIELD_ENABLED] = enabled
        return block
    }

    /** cf_send_proberesp. The header code is the success flag, 1 or 0. */
    fun probereport(
        seqno: Long, success: Boolean, msg: String?, capif: String? = null, hardware: String? = null,
        channel: String? = null, channels: List<String> = emptyList(),
    ): ByteArray {
        val fields = linkedMapOf<Int, Any?>()
        if (msg != null) fields[PROBEREPORT_FIELD_MSG] = msg
        fields[PROBEREPORT_FIELD_SEQNO] = seqno
        if (capif != null) {
            val iface = linkedMapOf<Int, Any?>(INTERFACE_FIELD_CAPIFACE to capif)
            if (hardware != null) iface[INTERFACE_FIELD_HW] = hardware
            if (channel != null) iface[INTERFACE_FIELD_CHANNEL] = channel
            if (channels.isNotEmpty()) iface[INTERFACE_FIELD_CHAN_LIST] = channels
            fields[PROBEREPORT_FIELD_INTERFACE] = iface
        }
        return frame(KDS_PROBEREPORT, seqno, if (success) 1 else 0, fields)
    }

    /**
     * cf_send_openresp. hopping=false adds a hop block without a rate: the only thing that makes
     * Kismet mark a source as not hopping (see kismet_v3.openreport in the Python helper).
     */
    fun openreport(
        seqno: Long, success: Boolean, msg: String?, dlt: Int, version: String, uuid: String? = null,
        capif: String? = null, hardware: String? = null, channel: String? = null,
        channels: List<String> = emptyList(), hop: Hop? = null, hopping: Boolean = true,
    ): ByteArray {
        val fields = linkedMapOf<Int, Any?>()
        if (msg != null) fields[OPENREPORT_FIELD_MSG] = msg
        fields[OPENREPORT_FIELD_SEQNO] = seqno
        fields[OPENREPORT_FIELD_DLT] = dlt
        fields[OPENREPORT_FIELD_VERSION] = version
        if (uuid != null) fields[OPENREPORT_FIELD_UUID] = uuid
        if (capif != null) fields[OPENREPORT_FIELD_CAPIF] = capif
        if (hardware != null) fields[OPENREPORT_FIELD_HARDWARE] = hardware
        if (channel != null) fields[OPENREPORT_FIELD_CHANNEL] = channel
        if (channels.isNotEmpty()) fields[OPENREPORT_FIELD_CHAN_LIST] = channels
        if (hop != null) {
            fields[OPENREPORT_FIELD_CHANHOPBLOCK] = hopBlock(hop, true)
        } else if (!hopping) {
            fields[OPENREPORT_FIELD_CHANHOPBLOCK] = linkedMapOf(CHANHOP_FIELD_ENABLED to false)
        }
        return frame(KDS_OPENREPORT, seqno, if (success) 1 else 0, fields)
    }

    /** cf_send_configresp. Its hop block says "enabled" with an integer 1, as the C does. */
    fun configreport(seqno: Long, success: Boolean, msg: String?, channel: String? = null, hop: Hop? = null): ByteArray {
        val fields = linkedMapOf<Int, Any?>()
        if (msg != null) fields[CONFIGREPORT_FIELD_MSG] = msg
        fields[CONFIGREPORT_FIELD_SEQNO] = seqno
        if (hop != null) {
            fields[CONFIGREPORT_FIELD_CHANHOPBLOCK] = hopBlock(hop, 1)
        } else if (channel != null) {
            fields[CONFIGREPORT_FIELD_CHANNEL] = channel
        }
        return frame(KDS_CONFIGREPORT, seqno, if (success) 1 else 0, fields)
    }

    /** Where the phone was, for the GPS block of a data report (cf_params_gps). */
    data class GpsFix(
        val lat: Double, val lon: Double, val alt: Float, val fix: Int, val speed: Float, val heading: Float,
        val precision: Float, val tsSec: Long, val tsUsec: Long, val name: String?,
    )

    /**
     * The GPS block as capture_framework.c's cf_send_json writes it: lat and lon as doubles, the rest
     * as floats and integers. Kismet's handle_sub_gps reads TS_S and TS_US unconditionally, so they
     * are always there. TYPE and NAME are read by nobody in Kismet; they say where the fix is from.
     */
    private fun gpsBlock(g: GpsFix): Map<Int, Any?> = linkedMapOf(
        GPS_FIELD_LAT to g.lat,
        GPS_FIELD_LON to g.lon,
        GPS_FIELD_ALT to g.alt,
        GPS_FIELD_FIX to g.fix,
        GPS_FIELD_SPEED to g.speed,
        GPS_FIELD_HEADING to g.heading,
        GPS_FIELD_PRECISION to g.precision,
        GPS_FIELD_TS_S to g.tsSec,
        GPS_FIELD_TS_US to g.tsUsec,
        GPS_FIELD_TYPE to "android",
    ).also { if (g.name != null) it[GPS_FIELD_NAME] = g.name }

    /**
     * cf_send_data: an optional GPS block, an optional signal block, then the packet block.
     *
     * Kismet reads signal_dbm with mpack_node_u32(), which refuses a negative msgpack integer, and
     * the C framework writes the int32 with mpack_write_u32(), so -60 dBm travels as 0xFFFFFFC4. As
     * in the C, a zero dBm or frequency is left out.
     */
    fun datareport(
        seqno: Long, dlt: Int, tsSec: Long, tsUsec: Long, origLen: Int, content: ByteArray,
        channel: String? = null, dbm: Int = 0, freqKhz: Long = 0, gps: GpsFix? = null,
    ): ByteArray {
        val fields = linkedMapOf<Int, Any?>()
        if (gps != null) fields[DATAREPORT_FIELD_GPSBLOCK] = gpsBlock(gps)
        if (channel != null || dbm != 0 || freqKhz != 0L) {
            val sig = linkedMapOf<Int, Any?>()
            if (channel != null) sig[SIGNAL_FIELD_CHANNEL] = channel
            if (dbm != 0) sig[SIGNAL_FIELD_SIGNAL_DBM] = dbm.toLong() and 0xFFFFFFFFL
            if (freqKhz != 0L) sig[SIGNAL_FIELD_FREQ_KHZ] = freqKhz
            fields[DATAREPORT_FIELD_SIGNALBLOCK] = sig
        }
        fields[DATAREPORT_FIELD_PACKETBLOCK] = linkedMapOf<Int, Any?>(
            PACKET_FIELD_DLT to dlt,
            PACKET_FIELD_TS_S to tsSec,
            PACKET_FIELD_TS_US to tsUsec,
            PACKET_FIELD_LENGTH to origLen,
            PACKET_FIELD_CONTENT to content,
        )
        return frame(KDS_PACKET, seqno, 0, fields)
    }

    /**
     * cf_send_json: a data report that carries a JSON record instead of a packet, as Kismet's
     * rtl433 helper sends each line of rtl_433's output, with the type "RTL433" that Kismet's
     * rtl433 phy looks for.
     */
    fun jsonreport(seqno: Long, type: String, tsSec: Long, tsUsec: Long, json: String, gps: GpsFix? = null): ByteArray {
        val fields = linkedMapOf<Int, Any?>()
        if (gps != null) fields[DATAREPORT_FIELD_GPSBLOCK] = gpsBlock(gps)
        fields[DATAREPORT_FIELD_JSONBLOCK] = linkedMapOf<Int, Any?>(
            JSON_FIELD_TYPE to type,
            JSON_FIELD_TS_S to tsSec,
            JSON_FIELD_TS_US to tsUsec,
            JSON_FIELD_JSON to json,
        )
        return frame(KDS_PACKET, seqno, 0, fields)
    }

    // ------------------------------------------------------------------------------------------
    // What the helper receives
    // ------------------------------------------------------------------------------------------

    private fun text(fr: Frame, key: Int, what: String): String =
        fr[key] as? String ?: throw ProtocolError("missing or malformed $what")

    /** The source definition of an OPENREQ or PROBEREQ (both use field 1). */
    fun parseDefinition(fr: Frame): String = text(fr, OPENREQ_FIELD_DEFINITION, "source definition")

    data class HopRequest(val channels: List<String>, val rate: Double?, val shuffle: Boolean?, val skip: Int?, val offset: Int?)

    sealed class ConfigRequest {
        data class Channel(val channel: String) : ConfigRequest()
        data class Hop(val hop: HopRequest) : ConfigRequest()
    }

    /**
     * A channel wins over a hop block, as in capture_framework.c; a hop field Kismet left out is
     * null, and the helper keeps its value. null when the request asks for neither.
     */
    fun parseConfigreq(fr: Frame): ConfigRequest? {
        if (fr[CONFIGREQ_FIELD_CHANNEL] != null) return ConfigRequest.Channel(text(fr, CONFIGREQ_FIELD_CHANNEL, "channel"))
        val hop = fr[CONFIGREQ_FIELD_CHANHOPBLOCK] ?: return null
        if (hop !is Map<*, *>) throw ProtocolError("malformed channel hop block")
        fun field(id: Int) = hop[id.toLong()]
        val channels = field(CHANHOP_FIELD_CHAN_LIST)
        if (channels !is List<*> || channels.isEmpty() || !channels.all { it is String }) {
            throw ProtocolError("channel hop block without a channel list")
        }
        val rate = when (val r = field(CHANHOP_FIELD_RATE)) {
            null -> null
            is Float -> r.toDouble()
            is Double -> r
            is Long -> r.toDouble()
            else -> throw ProtocolError("malformed hop rate")
        }
        val shuffle = when (val s = field(CHANHOP_FIELD_SHUFFLE)) {
            null -> null
            is Boolean -> s
            else -> throw ProtocolError("malformed hop shuffle flag")
        }
        fun u16(id: Int): Int? = when (val v = field(id)) {
            null -> null
            is Long -> if (v in 0..0xFFFF) v.toInt() else throw ProtocolError("malformed hop skip or offset")
            else -> throw ProtocolError("malformed hop skip or offset")
        }
        @Suppress("UNCHECKED_CAST")
        return ConfigRequest.Hop(HopRequest(channels as List<String>, rate, shuffle, u16(CHANHOP_FIELD_SKIP), u16(CHANHOP_FIELD_OFFSET)))
    }

    /** The string of a MESSAGE, ERROR or SHUTDOWN, or "" when there is none. */
    fun parseText(fr: Frame, key: Int): String = fr[key] as? String ?: ""
}
