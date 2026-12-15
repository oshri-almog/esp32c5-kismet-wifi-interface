package io.github.oshrialmog.kismetremote.source

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Test
import java.io.File
import java.util.Collections

/**
 * The decoder-process framework's stop (DecoderProcess.stop), with a feed that stands in for the
 * native I/Q writer: one whose stop waits while the program it feeds is alive and holds its stdin
 * unread, as the writer's did (DongleFeedTest runs the real one). RtlSource stops every source
 * under its lock, and the capture service on its one worker thread: a stop that waited for good
 * would hold every later start and stop of every device.
 */
class DecoderProcessTest {
    private val shell = File("/bin/sh").canExecute()

    /** A feed whose stop returns only once the program is gone (or after 10 s) */
    private class HeldFeed : IqFeed {
        @Volatile var program: Process? = null
        val events: MutableList<String> = Collections.synchronizedList(mutableListOf<String>())
        override val description = "a feed held by its program"
        override fun start(pb: ProcessBuilder): Process = pb.redirectInput(ProcessBuilder.Redirect.PIPE).start().also { program = it }
        override fun stop() {
            val p = program ?: return
            val until = System.currentTimeMillis() + 10_000
            while (p.isAlive && System.currentTimeMillis() < until) Thread.sleep(20)
            events += if (p.isAlive) "stop waited 10 s for the program" else "stop after the program ended"
        }
        override fun stats() = LongArray(8)
    }

    @Test fun aProgramThatStopsReadingDoesNotHoldUpTheStop() {
        assumeTrue(shell)
        val feed = HeldFeed()
        // alive, its stdin never read: hung, or kr-sonde waiting on a child
        val d = DecoderProcess("test", listOf("/bin/sh", "-c", "exec sleep 600"), feed) { }
        d.start()
        Thread.sleep(300)
        assertTrue(d.alive)
        val t0 = System.nanoTime()
        val stopper = Thread { d.stop() }.apply { start() }
        stopper.join(15_000)
        val took = (System.nanoTime() - t0) / 1e9
        assertFalse("stop() has not returned", stopper.isAlive)
        assertTrue("stop() took $took s", took < 5)
        // the program first, then its feed
        assertEquals(listOf("stop after the program ended"), feed.events.toList())
        assertFalse(feed.program!!.isAlive)
        assertFalse(d.alive)
    }

    /** A program the app ended (a dongle that did not take a retune) says why, not a bare status */
    @Test fun aProgramTheAppEndedSaysWhy() {
        assumeTrue(shell)
        val d = DecoderProcess("test", listOf("/bin/sh", "-c", "exec sleep 600"), HeldFeed(), restartDelayMs = 50) { }
        d.start()
        Thread.sleep(200)
        d.kill("the dongle did not take 402.150 MHz")
        var why: String? = null
        val until = System.currentTimeMillis() + 5000
        while (why == null && System.currentTimeMillis() < until) {
            why = d.watchdog()
            Thread.sleep(20)
        }
        assertEquals("test was ended (status 143): the dongle did not take 402.150 MHz", why)
        assertEquals(143, d.lastExit)
        Thread.sleep(100)
        d.watchdog()
        assertEquals(2, d.starts)
        // the next end, its own: no reason left over from the last
        d.kill()
        why = null
        while (why == null && System.currentTimeMillis() < until + 5000) {
            why = d.watchdog()
            Thread.sleep(20)
        }
        assertEquals("test exited with status 143", why)
        d.stop()
    }

    /**
     * Each end's reason holds its own run's stderr alone: a run that says nothing (ended by
     * Android's process killer, say) is not given the last run's "out of memory" as its reason.
     */
    @Test fun eachEndSaysItsOwnRunsLastWords() {
        assumeTrue(shell)
        var run = 0
        val d = DecoderProcess(
            "test",
            {
                run++
                if (run == 1) listOf("/bin/sh", "-c", "echo 'kr-sonde: out of memory' >&2; exit 1") else listOf("/bin/sh", "-c", "exec sleep 600")
            },
            HeldFeed(), restartDelayMs = 50,
        ) { }
        fun end(seconds: Int): String? {
            val until = System.currentTimeMillis() + seconds * 1000L
            while (System.currentTimeMillis() < until) {
                d.watchdog()?.let { return it }
                Thread.sleep(20)
            }
            return null
        }
        d.start()
        assertEquals("test exited with status 1 (kr-sonde: out of memory)", end(5))
        Thread.sleep(100)
        d.watchdog()
        assertEquals(2, d.starts)
        Thread.sleep(200)
        assertEquals(emptyList<String>(), d.stderr())
        d.kill()
        assertEquals("test exited with status 143", end(5))
        d.stop()
    }

    @Test fun aStoppedProgramIsNotStartedAgain() {
        assumeTrue(shell)
        val feed = HeldFeed()
        val d = DecoderProcess("test", listOf("/bin/sh", "-c", "exec cat > /dev/null"), feed, restartDelayMs = 0) { }
        d.start()
        d.stop()
        assertEquals(null, d.watchdog())
        assertEquals(null, d.watchdog(System.nanoTime() + 10_000_000_000L))
        assertEquals(1, d.starts)
    }

    /** A line its handler fails on is that line's loss: the lines after it still arrive, and the program is not held on a full pipe */
    @Test fun aLineTheHandlerFailsOnIsLeftOut() {
        assumeTrue(shell)
        val got = Collections.synchronizedList(mutableListOf<String>())
        val logged = Collections.synchronizedList(mutableListOf<String>())
        val d = DecoderProcess(
            "test", listOf("/bin/sh", "-c", "echo one; echo bad; echo three; exec sleep 600"), HeldFeed(), log = { logged += it },
        ) { line ->
            // a checked exception, as Android's org.json.JSONException is (the JVM org.json's is a RuntimeException)
            if (line == "bad") throw AdapterFailure("Forbidden numeric value: NaN")
            got += line
        }
        d.start()
        val until = System.currentTimeMillis() + 5000
        while (got.size < 2 && System.currentTimeMillis() < until) Thread.sleep(20)
        assertEquals(listOf("one", "three"), got.toList())
        assertTrue(logged.toString(), logged.any { it.contains("AdapterFailure") && !it.contains("bad") })
        d.stop()
    }
}

/** A checked exception (Exception, not RuntimeException), like Android's org.json.JSONException */
private class AdapterFailure(message: String) : Exception(message)
