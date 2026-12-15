package io.github.oshrialmog.kismetremote.kismet

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.net.ServerSocket
import java.net.Socket
import java.util.concurrent.atomic.AtomicInteger

/**
 * A source that has stopped for good ([SourceProtocol.stoppedFor]: a decoder that crashed at
 * every start, options it refuses) is not offered to Kismet again: the runner does not reconnect
 * after the connection it failed on, which would open it again and start the same crash afresh.
 * A source that has not stopped is connected again after the backoff, as before.
 *
 * Kismet is a closed port: each connection ends at once, which is all the runner's loop needs
 * (but for the last test, whose Kismet takes the connection and never answers).
 */
class SourceRunnerTest {

    private class Source(private val stopAfter: Int?) : SourceProtocol {
        val connects = AtomicInteger()
        /** Each onStopping: whether its session was still open then */
        val stopping = mutableListOf<Boolean>()
        override fun onStopping(session: KismetSession) {
            synchronized(stopping) { stopping += !session.isClosed }
        }
        override val definition = "test:type=test"
        override val sourceType = "test"
        override val uuid = "00000000-0000-0000-0000-000000000000"
        override fun onOpen(session: KismetSession, seqno: Long, definition: String) {}
        override fun onProbe(session: KismetSession, seqno: Long, definition: String) {}
        override fun onConfigure(session: KismetSession, seqno: Long, request: KismetV3.ConfigRequest) {}
        override val stoppedFor: String?
            get() = if (stopAfter != null && connects.get() >= stopAfter) "test: decoder ended 5 times in a row" else null
    }

    private fun runner(source: Source, states: MutableList<String>) =
        SourceRunner("test", { source.connects.incrementAndGet(); KismetEndpoint("127.0.0.1", 1) }, source) {
            synchronized(states) { states += it }
        }

    @Test fun aSourceStoppedForGoodIsNotConnectedAgain() {
        val source = Source(stopAfter = 1)
        val states = mutableListOf<String>()
        val r = runner(source, states)
        r.start()
        // a reconnect would come RECONNECT_BACKOFF_MS later; the runner ends long before that
        r.join(SourceRunner.RECONNECT_BACKOFF_MS - 1000)
        assertFalse("the runner still runs", r.isAlive)
        assertEquals(1, source.connects.get())
        assertEquals("stopped: test: decoder ended 5 times in a row", synchronized(states) { states.last() })
        r.shutdown("test over")  // harmless after the end
    }

    @Test fun aSourceNotStoppedIsConnectedAgain() {
        val source = Source(stopAfter = null)
        val states = mutableListOf<String>()
        val r = runner(source, states)
        r.start()
        r.join(SourceRunner.RECONNECT_BACKOFF_MS + 2000)
        assertTrue("the runner ended", r.isAlive)
        assertTrue("connected ${source.connects.get()} times", source.connects.get() >= 2)
        r.shutdown("test over")
        r.join(5000)
        assertFalse(r.isAlive)
    }

    /**
     * A stop from the phone lets the source send what it has pending (Iridium's partial counts)
     * while its connection is still open, before the SHUTDOWN closes it. Kismet here is a port
     * that takes the connection and never answers, so the session stays open until the stop.
     */
    @Test fun aStopFromThePhoneLetsThePendingGoFirst() {
        ServerSocket(0).use { server ->
            val held = mutableListOf<Socket>()
            val acceptor = Thread {
                try {
                    while (true) server.accept().also { synchronized(held) { held += it } }
                } catch (_: Exception) {
                }
            }.apply { isDaemon = true; start() }
            val source = Source(stopAfter = null)
            val r = SourceRunner("test", { KismetEndpoint("127.0.0.1", server.localPort) }, source) {}
            r.start()
            val until = System.currentTimeMillis() + 5000
            while (synchronized(held) { held.isEmpty() } && System.currentTimeMillis() < until) Thread.sleep(10)
            assertTrue("no connection", synchronized(held) { held.isNotEmpty() })
            r.shutdown("test over")
            r.join(5000)
            assertFalse(r.isAlive)
            assertEquals(listOf(true), synchronized(source.stopping) { source.stopping.toList() })
            synchronized(held) { held.forEach { it.close() } }
            server.close()
            acceptor.join(1000)
        }
    }
}
