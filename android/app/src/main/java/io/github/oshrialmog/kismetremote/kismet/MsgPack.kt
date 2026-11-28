package io.github.oshrialmog.kismetremote.kismet

import java.io.ByteArrayOutputStream

/**
 * As much msgpack as Kismet's v3 frames need.
 *
 * Written the way mpack writes it (and Python's msgpack, which the Python helper uses): every
 * integer in the smallest encoding that holds it, strings as str, byte arrays as bin, Float as
 * float32 and Double as float64. So the frames come out byte for byte as the helpers' do, which the
 * unit tests check against bytes the Python helper made.
 *
 * Reading gives Long for every integer, Float or Double, Boolean, String, ByteArray, List and
 * Map (in the order the map holds its entries); null for nil.
 */
object MsgPack {

    fun pack(value: Any?): ByteArray = Writer().also { it.value(value) }.toByteArray()

    fun unpack(data: ByteArray, offset: Int = 0, length: Int = data.size - offset): Any? {
        val r = Reader(data, offset, offset + length)
        val v = r.value()
        if (r.pos != offset + length) throw FormatException("${offset + length - r.pos} bytes after the value")
        return v
    }

    class FormatException(message: String) : Exception(message)

    class Writer {
        private val out = ByteArrayOutputStream()

        fun toByteArray(): ByteArray = out.toByteArray()

        private fun be(v: Long, bytes: Int) {
            for (i in bytes - 1 downTo 0) out.write(((v ushr (8 * i)) and 0xFF).toInt())
        }

        fun nil() = out.write(0xC0)

        fun bool(v: Boolean) = out.write(if (v) 0xC3 else 0xC2)

        fun int(v: Long) {
            when {
                v >= 0 -> when {
                    v < 0x80 -> out.write(v.toInt())
                    v <= 0xFF -> { out.write(0xCC); be(v, 1) }
                    v <= 0xFFFF -> { out.write(0xCD); be(v, 2) }
                    v <= 0xFFFFFFFFL -> { out.write(0xCE); be(v, 4) }
                    else -> { out.write(0xCF); be(v, 8) }
                }
                v >= -32 -> out.write((v and 0xFF).toInt())
                v >= Byte.MIN_VALUE -> { out.write(0xD0); be(v, 1) }
                v >= Short.MIN_VALUE -> { out.write(0xD1); be(v, 2) }
                v >= Int.MIN_VALUE -> { out.write(0xD2); be(v, 4) }
                else -> { out.write(0xD3); be(v, 8) }
            }
        }

        fun float32(v: Float) {
            out.write(0xCA)
            be(java.lang.Float.floatToIntBits(v).toLong() and 0xFFFFFFFFL, 4)
        }

        fun float64(v: Double) {
            out.write(0xCB)
            be(java.lang.Double.doubleToLongBits(v), 8)
        }

        fun str(s: String) {
            val b = s.toByteArray(Charsets.UTF_8)
            val n = b.size
            when {
                n < 32 -> out.write(0xA0 or n)
                n <= 0xFF -> { out.write(0xD9); be(n.toLong(), 1) }
                n <= 0xFFFF -> { out.write(0xDA); be(n.toLong(), 2) }
                else -> { out.write(0xDB); be(n.toLong(), 4) }
            }
            out.write(b)
        }

        fun bin(b: ByteArray, offset: Int = 0, length: Int = b.size - offset) {
            when {
                length <= 0xFF -> { out.write(0xC4); be(length.toLong(), 1) }
                length <= 0xFFFF -> { out.write(0xC5); be(length.toLong(), 2) }
                else -> { out.write(0xC6); be(length.toLong(), 4) }
            }
            out.write(b, offset, length)
        }

        fun arrayHeader(n: Int) = when {
            n < 16 -> out.write(0x90 or n)
            n <= 0xFFFF -> { out.write(0xDC); be(n.toLong(), 2) }
            else -> { out.write(0xDD); be(n.toLong(), 4) }
        }

        fun mapHeader(n: Int) = when {
            n < 16 -> out.write(0x80 or n)
            n <= 0xFFFF -> { out.write(0xDE); be(n.toLong(), 2) }
            else -> { out.write(0xDF); be(n.toLong(), 4) }
        }

        fun value(v: Any?) {
            when (v) {
                null -> nil()
                is Boolean -> bool(v)
                is Byte -> int(v.toLong())
                is Short -> int(v.toLong())
                is Int -> int(v.toLong())
                is Long -> int(v)
                is UInt -> int(v.toLong())
                is Float -> float32(v)
                is Double -> float64(v)
                is String -> str(v)
                is ByteArray -> bin(v)
                is Collection<*> -> { arrayHeader(v.size); v.forEach { value(it) } }
                is Map<*, *> -> { mapHeader(v.size); v.forEach { (k, x) -> value(k); value(x) } }
                else -> throw IllegalArgumentException("cannot pack ${v::class.java.name}")
            }
        }
    }

    class Reader(private val buf: ByteArray, var pos: Int, private val end: Int) {

        private fun need(n: Int) {
            if (n < 0 || pos + n > end) throw FormatException("truncated value")
        }

        private fun u8(): Int { need(1); return buf[pos++].toInt() and 0xFF }

        private fun be(bytes: Int): Long {
            need(bytes)
            var v = 0L
            repeat(bytes) { v = (v shl 8) or (buf[pos++].toLong() and 0xFF) }
            return v
        }

        private fun signed(bytes: Int): Long {
            val v = be(bytes)
            val shift = 64 - 8 * bytes
            return (v shl shift) shr shift
        }

        private fun string(n: Int): String {
            need(n)
            val s = String(buf, pos, n, Charsets.UTF_8)
            pos += n
            return s
        }

        private fun bytes(n: Int): ByteArray {
            need(n)
            val b = buf.copyOfRange(pos, pos + n)
            pos += n
            return b
        }

        private fun array(n: Long): List<Any?> {
            if (n > end - pos) throw FormatException("array longer than the frame")
            return List(n.toInt()) { value() }
        }

        private fun map(n: Long): Map<Any?, Any?> {
            if (n > end - pos) throw FormatException("map longer than the frame")
            val m = LinkedHashMap<Any?, Any?>()
            repeat(n.toInt()) { val k = value(); m[k] = value() }
            return m
        }

        fun value(): Any? {
            val t = u8()
            return when {
                t <= 0x7F -> t.toLong()
                t in 0x80..0x8F -> map((t and 0x0F).toLong())
                t in 0x90..0x9F -> array((t and 0x0F).toLong())
                t in 0xA0..0xBF -> string(t and 0x1F)
                t >= 0xE0 -> (t - 0x100).toLong()
                else -> when (t) {
                    0xC0 -> null
                    0xC2 -> false
                    0xC3 -> true
                    0xC4 -> bytes(be(1).toInt())
                    0xC5 -> bytes(be(2).toInt())
                    0xC6 -> bytes(checkedLength(be(4)))
                    0xCA -> java.lang.Float.intBitsToFloat(be(4).toInt())
                    0xCB -> java.lang.Double.longBitsToDouble(be(8))
                    0xCC -> be(1)
                    0xCD -> be(2)
                    0xCE -> be(4)
                    0xCF -> be(8) // above Long.MAX_VALUE wraps; Kismet sends no such number
                    0xD0 -> signed(1)
                    0xD1 -> signed(2)
                    0xD2 -> signed(4)
                    0xD3 -> signed(8)
                    0xD9 -> string(be(1).toInt())
                    0xDA -> string(be(2).toInt())
                    0xDB -> string(checkedLength(be(4)))
                    0xDC -> array(be(2))
                    0xDD -> array(be(4))
                    0xDE -> map(be(2))
                    0xDF -> map(be(4))
                    else -> throw FormatException("unsupported msgpack type 0x%02x".format(t))
                }
            }
        }

        private fun checkedLength(n: Long): Int {
            if (n > end - pos) throw FormatException("value longer than the frame")
            return n.toInt()
        }
    }
}
