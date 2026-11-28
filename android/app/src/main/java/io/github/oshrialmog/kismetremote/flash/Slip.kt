package io.github.oshrialmog.kismetremote.flash

import java.io.ByteArrayOutputStream

/** SLIP framing, as the ESP ROM bootloader speaks it: 0xC0 around each packet, 0xC0 and 0xDB escaped. */
object Slip {
    private const val END = 0xC0
    private const val ESC = 0xDB
    private const val ESC_END = 0xDC
    private const val ESC_ESC = 0xDD

    fun encode(packet: ByteArray): ByteArray {
        val out = ByteArrayOutputStream(packet.size + 16)
        out.write(END)
        for (b in packet) {
            when (b.toInt() and 0xFF) {
                END -> { out.write(ESC); out.write(ESC_END) }
                ESC -> { out.write(ESC); out.write(ESC_ESC) }
                else -> out.write(b.toInt())
            }
        }
        out.write(END)
        return out.toByteArray()
    }

    /** Collects packets from a byte stream; what comes outside a packet (boot text) is passed over. */
    class Decoder {
        private val cur = ByteArrayOutputStream()
        private var inPacket = false
        private var escaped = false

        fun feed(data: ByteArray, len: Int = data.size, out: MutableList<ByteArray>) {
            for (i in 0 until len) {
                val b = data[i].toInt() and 0xFF
                if (!inPacket) {
                    if (b == END) {
                        inPacket = true
                        cur.reset()
                    }
                    continue
                }
                when {
                    escaped -> {
                        escaped = false
                        cur.write(
                            when (b) {
                                ESC_END -> END
                                ESC_ESC -> ESC
                                else -> b  // not valid SLIP; kept as it came
                            },
                        )
                    }
                    b == ESC -> escaped = true
                    b == END -> {
                        // Two ENDs in a row: an empty packet, or the start of the next one
                        if (cur.size() > 0) {
                            out.add(cur.toByteArray())
                            inPacket = false
                        }
                        cur.reset()
                    }
                    else -> cur.write(b)
                }
            }
        }

        fun reset() {
            cur.reset()
            inPacket = false
            escaped = false
        }
    }
}
