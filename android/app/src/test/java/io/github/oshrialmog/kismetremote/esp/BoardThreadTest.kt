package io.github.oshrialmog.kismetremote.esp

import android.hardware.usb.FakeUsb
import android.hardware.usb.SimulatedBoard
import io.github.oshrialmog.kismetremote.EspConfig
import io.github.oshrialmog.kismetremote.kismet.KismetEndpoint
import io.github.oshrialmog.kismetremote.kismet.KismetSession
import io.github.oshrialmog.kismetremote.source.EspSource
import okhttp3.OkHttpClient
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.util.Collections

/**
 * A board's own thread, run, on a board that does what the sniffer firmware does: the port it
 * opens, MODE on its own and first, CHANNELS and START after MODE's 800 ms, a hop while the board
 * reboots, a board that panics, one that is pulled out and plugged back in elsewhere on the bus,
 * and one without V2X. RetuneTest calls the same steps by name, one at a time.
 */
class BoardThreadTest {

    private val mac = "02:00:00:00:44:01"

    private class Rig(radio: Radio, val usb: FakeUsb, mac: String) {
        val statuses: MutableList<String> = Collections.synchronizedList(mutableListOf())
        val link = BoardLink(usb.context, mac, radio, listOf(radio.initialChannel), 250, "t", {}, { s, k -> statuses += "$k: $s" })

        fun stop() {
            link.shutdown()
            link.join(5000)
            assertFalse("the board's thread ends", link.isAlive)
        }
    }

    private fun waitFor(what: String, ms: Long = 10_000, cond: () -> Boolean) {
        val end = System.currentTimeMillis() + ms
        while (!cond()) {
            if (System.currentTimeMillis() > end) throw AssertionError("timed out waiting for $what")
            Thread.sleep(5)
        }
    }

    /** The lines the board heard from [from] on, a START without its time and nonce */
    private fun SimulatedBoard.texts(from: Int = 0): List<String> =
        heard().drop(from).map { (if (it.deaf) "(deaf) " else "") + if (it.text.startsWith("START ")) "START" else it.text }

    @Test fun aV2xBoardThroughItsThread() {
        val usb = FakeUsb()
        val board = SimulatedBoard(hasIts = true, mode = "WIFI")
        usb.plug("/dev/bus/usb/001/004", mac, board)
        val r = Rig(Radio.ITS, usb, mac)
        r.link.start()
        try {
            // The port opens, and MODE goes first, on its own; the board reboots onto V2X
            waitFor("MODE") { board.heard().isNotEmpty() }
            assertEquals("t: /dev/bus/usb/001/004 opened", r.link.lastStatus)
            // A hop while it reboots: lost on the board, and said again with START
            r.link.setChannels(listOf(176))
            waitFor("capturing") { r.link.capturing }
            assertEquals(listOf("MODE ITS", "(deaf) CHANNELS 176", "CHANNELS 176", "DWELL 250", "START"), board.texts())
            val heard = board.heard()
            assertTrue("START waits for MODE's 800 ms: ${heard}", heard[2].atMs - heard[0].atMs >= 790)
            assertEquals("ITS", board.mode)
            assertEquals(listOf(176), board.channels)
            assertEquals("t capturing (its)", r.link.lastStatus)
            waitFor("packets") { r.link.packets >= 5 }

            // Kismet's hops of the channel it is on go no further
            repeat(5) { r.link.setChannels(listOf(176)) }
            assertEquals(5, board.heard().size)

            // A panic: the boot messages lose sync, and the START at once is lost on a deaf board;
            // the one 2 s later says the channel the app was on, not the board's first
            board.panic()
            waitFor("capturing after the panic") { board.streaming && r.link.capturing }
            assertEquals(1L, r.link.syncLosses)
            assertTrue(r.statuses.toString(), r.statuses.any { it.startsWith("lost: t: lost sync (") && "V2X" !in it })
            assertEquals(listOf("(deaf) CHANNELS 176", "(deaf) DWELL 250", "(deaf) START", "CHANNELS 176", "DWELL 250", "START"), board.texts(5))
            assertEquals(listOf(176), board.channels)
            repeat(3) { r.link.setChannels(listOf(176)) }
            assertEquals(11, board.heard().size)

            // Pulled out: the read that gets nothing finds it gone from USB; a hop meanwhile has
            // nothing to go to
            usb.unplug("/dev/bus/usb/001/004")
            waitFor("gone") { r.statuses.contains("error: t: the board is gone from USB, reconnecting") }
            assertFalse(r.link.capturing)
            r.link.setChannels(listOf(180))
            assertEquals(11, board.heard().size)
            waitFor("waiting for it") { r.link.lastStatus == "t: board $mac is not plugged in (waiting for it)" }

            // Back elsewhere on the bus, after a power cycle onto its stored V2X mode: found by
            // its MAC, and on the new port it is told MODE (which it ignores), then 180 with START
            val again = SimulatedBoard(hasIts = true, mode = "ITS")
            usb.plug("/dev/bus/usb/002/007", mac, again)
            waitFor("capturing again") { again.streaming && r.link.capturing }
            assertTrue(r.statuses.toString(), r.statuses.contains("opened: t: /dev/bus/usb/002/007 opened"))
            assertEquals(listOf("MODE ITS", "CHANNELS 180", "DWELL 250", "START"), again.texts())
            repeat(3) { r.link.setChannels(listOf(180)) }
            r.link.setChannels(listOf(172))
            assertEquals(listOf("CHANNELS 172"), again.texts(4))
            assertEquals(listOf(172), again.channels)
        } finally {
            r.stop()
        }
    }

    /**
     * A board without V2X, left on Bluetooth LE: it ignores MODE ITS and answers START in 256. The
     * card and Kismet say so in the C helper's and board.py's words, once however often it is
     * asked again, and the watchdog gives the source up with what the board lacks.
     */
    @Test fun aBoardWithoutTheModeSaysSo() {
        val usb = FakeUsb()
        val board = SimulatedBoard(hasIts = false, mode = "BLE")
        usb.plug("/dev/bus/usb/001/005", mac, board)
        val r = Rig(Radio.ITS, usb, mac)
        val source = EspSource(usb.context, mac, EspConfig(Radio.ITS), "s10", false)
        val session = KismetSession(OkHttpClient(), KismetEndpoint("127.0.0.1", 1), source, "test")
        EspSource::class.java.getDeclaredField("link").apply { isAccessible = true }.set(source, r.link)
        r.link.start()
        try {
            waitFor("two answers") { board.heard().count { it.text.startsWith("START ") } >= 2 && r.link.syncLosses >= 2 }
            val lost = "t: lost sync (the board sends link type 256, not 147); " +
                "its firmware has no V2X (ITS-G5) mode: flash the current sniffer firmware, on an ESP32-C5 (an ESP32-S3 has no 5 GHz radio)"
            assertEquals(lost, r.link.lastStatus)
            assertEquals(1, r.statuses.count { it == "lost: $lost" })
            assertEquals(256, r.link.answeredIn)
            assertFalse(r.link.capturing)
            assertEquals("BLE", board.mode)
            assertEquals(listOf("MODE ITS", "CHANNELS 180", "DWELL 250", "START", "MODE ITS"), board.texts().take(5))

            EspSource::class.java.getDeclaredField("unsyncedSince").apply { isAccessible = true }
                .set(source, System.nanoTime() - 16_000_000_000L)
            source.onWatchdog(session)
            assertEquals(
                "s10-4401: no capture from the board $mac for 15 seconds: it answers in link type 256, not 147; " + BoardLink.NO_ITS_MODE,
                session.reason,
            )
        } finally {
            source.shutdown()
            r.stop()
        }
    }
}
