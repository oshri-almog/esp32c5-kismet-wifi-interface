package io.github.oshrialmog.kismetremote.esp

import android.content.ContextWrapper
import android.hardware.usb.RecordingConnection
import io.github.oshrialmog.kismetremote.EspConfig
import io.github.oshrialmog.kismetremote.kismet.KismetEndpoint
import io.github.oshrialmog.kismetremote.kismet.KismetSession
import io.github.oshrialmog.kismetremote.kismet.KismetV3
import io.github.oshrialmog.kismetremote.source.CaptureState
import io.github.oshrialmog.kismetremote.source.EspSource
import io.github.oshrialmog.kismetremote.source.Hopper
import io.github.oshrialmog.kismetremote.usb.CdcAcmPort
import okhttp3.OkHttpClient
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.IOException
import java.nio.ByteBuffer
import java.nio.ByteOrder

/**
 * What a board is told of its channels when Kismet hops it, and what its card says. On V2X a
 * board is never sent the channels it is on already: Kismet hops a source through the one channel
 * it offers, 180, as through many, five times a second, and the C helper and remote.py skip that
 * retune too. A START always says the channels, and after a MODE, a lost sync or a port that is
 * gone the board may have rebooted, so the next channels go out again. The other radios are told
 * every channel, as before.
 *
 * The board is a port that keeps what the app writes. Its thread is not run: what that thread
 * does on a START, a MODE, a lost sync and a port that is gone is called by name. BoardThreadTest
 * runs it, on a board that answers as the firmware does.
 */
class RetuneTest {

    private class Board(val radio: Radio, channel: Int) {
        private val conn = RecordingConnection()
        val link = BoardLink(ContextWrapper(null), "02:00:00:00:0${radio.uuidDigit}:01", radio, listOf(channel), 250, "t", {}, { _, _ -> })
        private val scanner = MarkerScanner()
        private val framer = PcapFramer(radio.linktype)
        private var port = newPort()

        init { plug() }

        private fun newPort(): CdcAcmPort {
            val c = CdcAcmPort::class.java.declaredConstructors.single { it.parameterCount == 6 }
            c.isAccessible = true
            return c.newInstance(null, conn, null, null, null, null) as CdcAcmPort
        }

        private fun call(method: String, vararg args: Any?): Any? {
            val m = BoardLink::class.java.declaredMethods.single { it.name == method }
            m.isAccessible = true
            return m.invoke(link, *args)
        }

        private fun setPort(p: CdcAcmPort?) = BoardLink::class.java.getDeclaredField("port").apply { isAccessible = true }.set(link, p)

        /** The board's thread has opened the board's port: a new one each time */
        fun plug() {
            port = newPort()
            setPort(port)
        }

        /** The board's thread has found the port gone (it waits a second, as it does) */
        fun unplug() {
            call("disconnected", IOException("the board is gone from USB"), scanner, framer)
        }

        /** The handshake's START, with its nonce */
        fun start(): String = call("sendStart", port) as String

        fun mode() {
            call("sendMode", port)
        }

        /** The board answers the START of [nonce], then sends a damaged record */
        fun loseSync(nonce: String): Boolean {
            val header = ByteBuffer.allocate(24).order(ByteOrder.LITTLE_ENDIAN)
                .putInt(0xA1B2C3D4.toInt()).putShort(2).putShort(4).putInt(0).putInt(0).putInt(65535).putInt(radio.linktype).array()
            val bad = ByteBuffer.allocate(16).order(ByteOrder.LITTLE_ENDIAN).putInt(1).putInt(2_000_000).putInt(10).putInt(10).array()
            return call("consume", "\n<<START>> $nonce\n".toByteArray() + header + bad, scanner, framer, nonce) as Boolean
        }

        /** What was written since the last call, a string for each write */
        fun written(): List<String> = synchronized(conn.writes) { conn.writes.toList().also { conn.writes.clear() } }
    }

    private val nothing = emptyList<String>()

    @Test fun v2xIsNotToldTheChannelItIsOn() {
        val b = Board(Radio.ITS, 180)
        // Before any START the board has not been told: the first CHANNELS goes out
        b.link.setChannels(listOf(180))
        b.link.setChannels(listOf(180))
        assertEquals(listOf("CHANNELS 180\n"), b.written())

        b.start()
        assertTrue(b.written().single().startsWith("CHANNELS 180\nDWELL 250\nSTART "))
        repeat(5) { b.link.setChannels(listOf(180)) }
        assertEquals(nothing, b.written())

        // Another channel goes out, once
        b.link.setChannels(listOf(176))
        b.link.setChannels(listOf(176))
        b.link.setChannels(listOf(180))
        assertEquals(listOf("CHANNELS 176\n", "CHANNELS 180\n"), b.written())
        assertEquals(listOf(180), b.link.channels)
    }

    @Test fun v2xIsToldItsChannelAgainWhenTheBoardMayHaveRebooted() {
        val b = Board(Radio.ITS, 180)

        // A MODE reboots a board on another radio
        b.start()
        b.mode()
        assertEquals("MODE ITS\n", b.written().last())
        b.link.setChannels(listOf(180))
        assertEquals(listOf("CHANNELS 180\n"), b.written())

        // A lost sync may be a board that rebooted
        val nonce = b.start()
        b.written()
        b.link.setChannels(listOf(180))
        assertEquals(nothing, b.written())
        assertTrue(b.loseSync(nonce))
        assertEquals(1L, b.link.syncLosses)
        b.link.setChannels(listOf(180))
        assertEquals(listOf("CHANNELS 180\n"), b.written())

        // A port that is gone: the board on the port opened next is told again
        b.start()
        b.written()
        b.unplug()
        b.plug()
        b.link.setChannels(listOf(180))
        assertEquals(listOf("CHANNELS 180\n"), b.written())

        // Channels set while the port is gone have nothing to go to; the next START says them
        b.unplug()
        b.link.setChannels(listOf(176))
        assertEquals(nothing, b.written())
        b.plug()
        b.start()
        assertTrue(b.written().single().startsWith("CHANNELS 176\n"))
        b.link.setChannels(listOf(176))
        assertEquals(nothing, b.written())
    }

    @Test fun theOtherRadiosAreToldEveryChannel() {
        for ((radio, channel) in listOf(Radio.WIFI to 6, Radio.ZIGBEE to 15)) {
            val b = Board(radio, channel)
            b.start()
            b.written()
            repeat(3) { b.link.setChannels(listOf(channel)) }
            assertEquals(radio.label, List(3) { "CHANNELS $channel\n" }, b.written())
        }
    }

    private fun hop(channels: List<String>, rate: Double = 20.0) =
        KismetV3.ConfigRequest.Hop(KismetV3.HopRequest(channels, rate, false, null, null))

    private fun session(source: EspSource) = KismetSession(OkHttpClient(), KismetEndpoint("127.0.0.1", 1), source, "test")

    private fun card(source: EspSource) = CaptureState.sources.value[source.id]?.channel

    /**
     * Waits until the source's hopper has tuned at least [n] times. Each tune of a list of one
     * channel is a lap of it, counted as the tune begins, so a count above [n] is [n] tunes done.
     */
    private fun awaitTunes(source: EspSource, n: Int) {
        val hopper = EspSource::class.java.getDeclaredField("hopper").apply { isAccessible = true }.get(source) as Hopper
        assertEquals(1, hopper.channels.size)
        val laps = Hopper::class.java.getDeclaredField("laps").apply { isAccessible = true }
        val end = System.currentTimeMillis() + 10_000
        while ((laps.get(hopper) as Int) <= n) {
            if (System.currentTimeMillis() > end) throw AssertionError("the hopper did not tune $n times in 10 s")
            Thread.sleep(5)
        }
    }

    /** Kismet's hop list of V2X's one channel, through the source and its hopper, at 20 a second */
    @Test fun aV2xHopOfOneChannel() {
        val b = Board(Radio.ITS, 180)
        val source = EspSource(ContextWrapper(null), b.link.mac, EspConfig(Radio.ITS), "s10", false)
        EspSource::class.java.getDeclaredField("link").apply { isAccessible = true }.set(source, b.link)
        val s = session(source)
        try {
            b.start()
            b.written()
            source.onConfigure(s, 1, hop(listOf("180")))
            awaitTunes(source, 5)
            assertEquals(nothing, b.written())
            assertEquals("180", card(source))

            source.onConfigure(s, 2, hop(listOf("176")))
            awaitTunes(source, 5)
            assertEquals(listOf("CHANNELS 176\n"), b.written())
            assertEquals("176", card(source))
        } finally {
            source.shutdown()
        }
    }

    /** A hop list of one channel shows as that channel, not as hopping */
    @Test fun theCardOfAHop() {
        fun cardAfter(radio: Radio, channels: List<String>): String? {
            val source = EspSource(ContextWrapper(null), "02:00:00:00:1${radio.uuidDigit}:01", EspConfig(radio), "s10", false)
            try {
                source.onConfigure(session(source), 1, hop(channels))
                return card(source)
            } finally {
                source.shutdown()
            }
        }
        assertEquals("180", cardAfter(Radio.ITS, listOf("180")))
        assertEquals("6", cardAfter(Radio.WIFI, listOf("6")))
        assertEquals("hopping 3 channels", cardAfter(Radio.WIFI, listOf("1", "6", "11")))
        assertEquals("hopping 2 channels", cardAfter(Radio.ITS, listOf("176", "180")))
        // Bluetooth LE's controller scans all three together: 37 alone, as a channel set shows it
        assertEquals("37", cardAfter(Radio.BTLE, listOf("37", "38", "39")))
    }
}
