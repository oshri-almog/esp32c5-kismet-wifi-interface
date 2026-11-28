package io.github.oshrialmog.kismetremote.source

import io.github.oshrialmog.kismetremote.rtl.IqReader
import io.github.oshrialmog.kismetremote.rtl.IqSource
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Assume.assumeTrue
import org.junit.Test
import java.io.File
import java.io.FileNotFoundException
import java.io.IOException
import java.math.BigInteger
import java.util.Collections

/**
 * The dongle's feed of a decoder program (DongleFeed), over a stand-in for the native I/Q writer,
 * and over the real one where the tests have it: native/test/jni_host.c, iqsrc.c built for the PC
 * over a simulated dongle, which Gradle puts on java.library.path (as libkrnative.so) once
 * native/test/run-native-tests.sh built it. And the playback's pacing over long runs.
 */
class DongleFeedTest {

    private val shell = File("/bin/sh").canExecute()

    /** The native I/Q writer for the PC is there: IqReader runs on it, over a simulated dongle */
    private val nativeWriter: Boolean =
        (System.getProperty("java.library.path") ?: "").split(File.pathSeparator).any { File(it, "libkrnative.so").isFile }

    private fun untilTrue(seconds: Int, f: () -> Boolean): Boolean {
        val until = System.currentTimeMillis() + seconds * 1000L
        while (!f() && System.currentTimeMillis() < until) Thread.sleep(20)
        return f()
    }

    /**
     * A decoder alive but no longer reading (hung, or kr-sonde waiting on a child), on the real
     * writer over a simulated dongle: its pipe and the ring fill, and the writer waits on the pipe.
     * Its stop must not wait for it: it used to wait for good (the feed's detach waited for the
     * writer, which held its lock while it waited), and RtlSource stops under its lock, the
     * capture service on its one worker. The feed then serves the next decoder.
     */
    @Test fun aDecoderThatStopsReadingDoesNotHoldUpItsStop() {
        assumeTrue("no PC build of the native I/Q writer", shell && nativeWriter)
        val r = IqReader.open(3, 404_500_000L, 2_400_000, -100, 0, false)
        val feed = DongleFeed(r)
        try {
            val d = DecoderProcess("stuck", listOf("/bin/sh", "-c", "exec sleep 600"), feed) { }
            d.start()
            assertFalse("the redirect works on a PC", feed.pumped)
            Thread.sleep(1500)
            val t0 = System.nanoTime()
            val stopper = Thread { d.stop() }.apply {
                isDaemon = true
                start()
            }
            stopper.join(15_000)
            val took = (System.nanoTime() - t0) / 1e9
            assertFalse("DecoderProcess.stop() has not returned in 15 s", stopper.isAlive)
            assertTrue("stop() took $took s", took < 5)
            val lines = Collections.synchronizedList(mutableListOf<String>())
            val next = DecoderProcess("next", listOf("/bin/sh", "-c", "head -c 1000000 | wc -c"), feed) { lines += it }
            next.start()
            assertTrue(untilTrue(10) { lines.isNotEmpty() })
            assertEquals("1000000", lines.first().trim())
            next.stop()
        } finally {
            feed.close()
        }
    }

    /**
     * The app's playback, a recording in place of the dongle (IqReader.openFile), through the
     * real writer: the same pipe and redirect as a dongle's samples, at the sample rate (1 s of
     * samples takes about 1 s), its counts as a dongle's; a recording cannot be retuned.
     */
    @Test fun thePlaybackGoesThroughTheWriterAsADonglesSamples() {
        assumeTrue("no PC build of the native I/Q writer", shell && nativeWriter)
        val dir = java.nio.file.Files.createTempDirectory("kr-playback").toFile()
        try {
            val f = File(dir, "rec.cu8")
            f.writeBytes(ByteArray(480_000) { (127 + (it * 29 % 51) - 25).toByte() })  // 0.1 s at 2.4 MS/s, looped
            val r = IqReader.openFile(f.path, 2_400_000)
            val feed = DongleFeed(r, "the recording ${f.name}")
            try {
                assertFalse(feed.tune(402_150_000))
                val lines = Collections.synchronizedList(mutableListOf<String>())
                val t0 = System.nanoTime()
                val d = DecoderProcess("playback", listOf("/bin/sh", "-c", "head -c 4800000 | wc -c"), feed) { lines += it }
                d.start()
                assertFalse("the redirect works on a PC", feed.pumped)
                assertEquals("the recording rec.cu8", feed.description)
                assertTrue(untilTrue(10) { lines.isNotEmpty() })
                val took = (System.nanoTime() - t0) / 1e9
                assertEquals("4800000", lines.single().trim())
                assertTrue("1 s of samples in $took s: not at the sample rate", took > 0.8 && took < 3)
                val st = feed.stats()
                assertTrue(st[0] >= 4_800_000L)
                assertEquals("nothing dropped while the decoder kept up", 0L, st[2])
                d.stop()
            } finally {
                feed.close()
            }
            // a recording shorter than a dongle buffer is refused, and says why: down to none
            for (n in listOf(1, FilePump.MIN_RECORDING - 2)) {
                f.writeBytes(ByteArray(n))
                try {
                    IqReader.openFile(f.path, 2_400_000).close()
                    fail("played a recording of $n bytes")
                } catch (e: IOException) {
                    assertTrue(e.message, e.message!!.contains("holds too few samples to play back ($n bytes; it needs 131072)"))
                }
            }
        } finally {
            dir.deleteRecursively()
        }
    }

    /**
     * A recording shorter than a dongle buffer ends the playback at once, with why: one of a few
     * bytes (or none) used to be opened and read again for every few bytes, for ever, on a core of
     * its own and far below the sample rate.
     */
    @Test fun aRecordingWithoutSamplesEndsThePlayback() {
        val dir = java.nio.file.Files.createTempDirectory("kr-pump").toFile()
        try {
            for (size in listOf(0, 1, 2, 3, 4096, FilePump.MIN_RECORDING - 2)) {
                val f = File(dir, "r$size.cu8").apply { writeBytes(ByteArray(size)) }
                val ended = java.util.concurrent.CountDownLatch(1)
                val calls = java.util.concurrent.atomic.AtomicInteger()
                val p = FilePump(f, 4_800_000, paced = true, loops = 0, sink = { _, _ -> calls.incrementAndGet() }) { ended.countDown() }.start()
                assertTrue("a $size-byte recording: the playback did not end", ended.await(2, java.util.concurrent.TimeUnit.SECONDS))
                assertEquals(FilePump.tooShort("r$size.cu8", size.toLong()), p.error)
                assertTrue("a $size-byte recording was played ${calls.get()} times", calls.get() <= 1)
                p.stop()
            }
            // one buffer plays, and goes on
            val f = File(dir, "ok.cu8").apply { writeBytes(ByteArray(FilePump.MIN_RECORDING)) }
            val calls = java.util.concurrent.atomic.AtomicInteger()
            val p = FilePump(f, 4_800_000, paced = true, loops = 0, sink = { _, _ -> calls.incrementAndGet() }).start()
            Thread.sleep(300)
            assertEquals(null, p.error)
            assertTrue(calls.get() >= 5)
            p.stop()
        } finally {
            dir.deleteRecursively()
        }
    }

    /**
     * The native playback (radiosondes) of a recording cut short as it plays: it ends, with an
     * error RtlSource reads (its lost(): the source fails, saying why), rather than reading the few
     * bytes left again and again at 0 kS/s, which nothing reported.
     */
    @Test fun aNativePlaybackCutShortEndsAndSaysWhy() {
        assumeTrue("no PC build of the native I/Q writer", nativeWriter)
        val dir = java.nio.file.Files.createTempDirectory("kr-playback").toFile()
        try {
            val f = File(dir, "rec.cu8").apply { writeBytes(ByteArray(4 * FilePump.MIN_RECORDING) { (127 + it % 7).toByte() }) }
            val r = IqReader.openFile(f.path, 2_400_000)
            try {
                Thread.sleep(200)
                assertEquals(0L, r.stats()[3])
                assertEquals(null, RtlSource.playbackStopped(f, null, r.stats()[3]))
                f.writeBytes(ByteArray(3))
                assertTrue(untilTrue(3) { r.stats()[3] != 0L })
                assertEquals(
                    "the playback of rec.cu8 stopped: the recording $f holds too few samples to play back (3 bytes; it needs 131072)",
                    RtlSource.playbackStopped(f, null, r.stats()[3]),
                )
            } finally {
                r.close()
            }
        } finally {
            dir.deleteRecursively()
        }
    }

    /** The writer's side: [fd] is what newPipe gives, a descriptor of this process's (0: its stdin) or none */
    private class Writer(private val fd: Int) : IqSource {
        val calls: MutableList<String> = Collections.synchronizedList(mutableListOf<String>())
        override fun newPipe(): Int = fd.also { calls += "pipe" }
        override fun closeFd(fd: Int) { calls += "closeFd" }  // never really: fd 0 is the test's own stdin
        override fun detach() { calls += "detach" }
        override fun read(buf: ByteArray): Int {
            Thread.sleep(5)
            return 0
        }
        override fun tune(hz: Long) = true
        override fun stats() = LongArray(8)
        override fun close() {}
    }

    private val cat = listOf("/bin/sh", "-c", "exec cat > /dev/null")
    /** One that does not read its stdin: for a stdin that is the test's own */
    private val sleeper = listOf("/bin/sh", "-c", "exec sleep 30")

    @Test fun aProgramThatCannotStartIsItsFailureNotThePipes() {
        assumeTrue(shell && File("/proc/self/fd/0").exists())
        val logs = mutableListOf<String>()
        val feed = DongleFeed(Writer(0)) { logs += it }
        try {
            feed.start(ProcessBuilder("/nonexistent/kr-sonde"))
            fail("started a program that is not there")
        } catch (_: IOException) {
        }
        // a failed fork or exec says nothing of the pipe: the next start tries it again
        assertFalse(feed.pumped)
        assertEquals("the dongle", feed.description)
        assertTrue(logs.isEmpty())
        val p = feed.start(ProcessBuilder(sleeper))
        assertTrue(p.isAlive)
        assertFalse(feed.pumped)
        p.destroy()
        feed.stop()
    }

    /**
     * A start that fails on the redirect's attempt for the program's own reasons, and would work
     * at once again (a fork or an exec that failed once: EAGAIN, ENOMEM), is the program's failure:
     * thrown, for the watchdog's next start, which takes the pipe. It used to switch the feed to
     * the app's pump for good, blaming the pipe. Here the program cannot be run (EACCES) until the
     * first attempt's pipe is closed.
     */
    @Test fun aProgramThatFailsOnceIsNotThePipesFailure() {
        assumeTrue(shell && File("/proc/self/fd/0").exists())
        val prog = File.createTempFile("kr-later", ".sh")
        prog.deleteOnExit()
        prog.writeText("#!/bin/sh\nexec sleep 30\n")
        prog.setExecutable(false)
        val w = object : IqSource by Writer(0) {
            override fun closeFd(fd: Int) {
                prog.setExecutable(true)
            }
        }
        val logs = mutableListOf<String>()
        val feed = DongleFeed(w) { logs += it }
        try {
            feed.start(ProcessBuilder(prog.path)).destroy()
            fail("a program that could not be run was started through the pump")
        } catch (e: IOException) {
            assertFalse(e.toString(), DongleFeed.redirectRefused(e))
        }
        assertFalse(feed.pumped)
        assertTrue(logs.toString(), logs.isEmpty())
        val p = feed.start(ProcessBuilder(prog.path))
        assertTrue(p.isAlive)
        assertFalse("the next start takes the pipe", feed.pumped)
        p.destroy()
        feed.stop()
    }

    @Test fun onlyTheRedirectsOwnOpenIsTheRedirectRefused() {
        // as ProcessBuilder.start wraps them: the open of /proc/self/fd/<n> is a FileNotFoundException
        assertTrue(DongleFeed.redirectRefused(IOException("Cannot run program \"x\": /proc/self/fd/9", FileNotFoundException("/proc/self/fd/9 (Permission denied)"))))
        assertFalse(DongleFeed.redirectRefused(IOException("Cannot run program \"x\": error=11, Try again", IOException("error=11, Try again"))))
        assertFalse(DongleFeed.redirectRefused(IOException("Cannot run program \"x\": error=12, Out of memory")))
    }

    @Test fun aPhoneThatDoesNotAllowTheRedirectGetsThePump() {
        assumeTrue(shell)
        val logs = mutableListOf<String>()
        val w = Writer(987_654)  // /proc/self/fd/987654 is not there: the redirect fails, a plain pipe works
        val feed = DongleFeed(w) { logs += it }
        val p = feed.start(ProcessBuilder(cat))
        assertTrue(p.isAlive)
        assertTrue(feed.pumped)
        assertEquals("the dongle (through the app)", feed.description)
        assertTrue(logs.single(), logs.single().startsWith("the dongle's pipe could not be handed to the decoder"))
        p.destroy()
        feed.stop()
        // from then on, straight to the pump: no pipe asked for
        val calls = w.calls.size
        val p2 = feed.start(ProcessBuilder(cat))
        assertFalse(w.calls.drop(calls).contains("pipe"))
        p2.destroy()
        feed.stop()
    }

    @Test fun noPipeThisTimeIsThePumpThisTimeOnly() {
        assumeTrue(shell)
        val feed = DongleFeed(Writer(-1))
        val p = feed.start(ProcessBuilder(cat))
        assertTrue(p.isAlive)
        assertFalse(feed.pumped)
        p.destroy()
        feed.stop()
    }

    @Test fun thePacingDeadlineHoldsOverLongRuns() {
        // 4.8 MB/s (radiosondes), 4.17 MB/s (UAT), 4 MB/s (ADS-B): past 9.2 GB, 32 to 38 minutes in,
        // sent * 10^9 overflowed and the deadline went negative, so the pump never waited again
        for (rate in listOf(4_800_000L, 4_166_668L, 4_000_000L)) {
            for (sent in listOf(1L, 4_800_000L, 9_000_000_000L, 9_300_000_000L, 10_000_000_000L, 100_000_000_000L, 3_000_000_000_000L)) {
                val exact = BigInteger.valueOf(sent).multiply(BigInteger.valueOf(1_000_000_000L)).divide(BigInteger.valueOf(rate)).toLong()
                assertEquals("$sent bytes at $rate B/s", exact, FilePump.dueNanos(sent, rate))
            }
        }
        // 10 GB at 4.8 MB/s: 2083.3 s
        assertEquals(2083.333, FilePump.dueNanos(10_000_000_000L, 4_800_000L) / 1e9, 0.001)
        var last = 0L
        for (sent in 9_200_000_000L..9_230_000_000L step 1_000_000L) {
            val d = FilePump.dueNanos(sent, 4_800_000L)
            assertTrue(d > last)
            last = d
        }
    }
}
