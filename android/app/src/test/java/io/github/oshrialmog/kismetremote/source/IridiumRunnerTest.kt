package io.github.oshrialmog.kismetremote.source

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Test
import java.io.File
import java.util.Collections

/**
 * iridium-sniffer under the decoder-process framework (IridiumRunner): its command, the card's
 * options it takes and those it refuses, and its ends, with a stand-in iridium-sniffer (a shell
 * script) that exits before its start line (its options refused: not started again), or after it
 * (a crash: started again), and that is given HOME for its FFTW plans.
 */
class IridiumRunnerTest {
    private val shell = File("/bin/sh").canExecute()

    private class Feed : IqFeed {
        override val description = "a stand-in dongle"
        override fun start(pb: ProcessBuilder): Process = pb.redirectInput(ProcessBuilder.Redirect.PIPE).start()
        override fun stop() {}
        override fun stats() = LongArray(8)
    }

    private fun script(body: String): File {
        val f = File.createTempFile("fake-iridium", ".sh")
        f.deleteOnExit()
        f.writeText("#!/bin/sh\n" + body.trimIndent() + "\n")
        f.setExecutable(true)
        return f
    }

    @Test fun theCommand() {
        assertEquals(
            listOf("/lib/libiridium_sniffer.so", "-f", "-", "--format=cu8", "-r", "2400000", "-c", "1625500000", "--kr-json", "-d", "18"),
            IridiumRunner.command("/lib/libiridium_sniffer.so", 1_625_500_000L, 2_400_000, listOf("-d", "18")),
        )
    }

    @Test fun theCardsOptions() {
        // the dongle's are the app's; the threshold, workers and SIMD choices go to iridium-sniffer
        val o = IridiumRunner.options(RtlSource.splitArgs("-p 12 -g 49.6 -T -d 18 --workers 3 --no-simd --threshold=20 --no-gardner"))
        assertNull(o.problem)
        assertEquals(listOf("-d", "18", "--workers", "3", "--no-simd", "--threshold=20", "--no-gardner"), o.own)
        assertEquals(emptyList<String>(), IridiumRunner.options(emptyList()).own)
        // every output that would carry content, and the samples' source, rate and centre, refused by name
        for (bad in listOf(
            "--acars-json", "--acars", "--parsed", "--voice", "--web", "--web=8888", "--position=1,2", "--gsmtap", "--feed=udp://h:1",
            "--save-bursts=x", "--zmq", "--basestation", "--diagnostic", "--station=X", "-f x.cu8", "-r 2000000", "-c 1626000000",
            "-v", "--chase", "-l", "-i rtlsdr",
        )) {
            val r = IridiumRunner.options(RtlSource.splitArgs("-d 18 $bad"))
            assertNotNull(bad, r.problem)
            assertTrue(r.problem!!, r.problem!!.contains(bad.split(' ').first()))
            assertTrue(r.own.isEmpty())
        }
        // a flag that takes no value given one, and one that needs a value without it
        assertNotNull(IridiumRunner.options(listOf("--no-simd=1")).problem)
        assertEquals("-d in the extra options has no value", IridiumRunner.options(listOf("-d")).problem)
    }

    @Test fun anExitBeforeItsStartLineIsNotRestarted() {
        assumeTrue(shell)
        for (status in listOf(0, 1, 2)) {
            val exe = script("echo 'iridium-sniffer: --kr-json cannot be used with --web' >&2; exit $status")
            val r = IridiumRunner("test", exe.path, 1_625_500_000L, 2_400_000, emptyList(), Feed(), IridiumAdapter(), restartDelayMs = 0) { }
            r.start()
            var end: IridiumRunner.Ended? = null
            val until = System.currentTimeMillis() + 10_000
            while (end == null && System.currentTimeMillis() < until) {
                end = r.watchdog()
                Thread.sleep(20)
            }
            assertNotNull(end)
            assertTrue("status $status", end!!.fatal)
            assertTrue(end.why, end.why.contains("cannot be used with --web"))
            // not started again
            Thread.sleep(100)
            assertNull(r.watchdog())
            assertEquals(1, r.process.starts)
            r.stop()
        }
    }

    @Test fun anExitAfterItStartedIsRestartedAndItsPendingRecordsSent() {
        assumeTrue(shell)
        val home = File.createTempFile("iridium-home", "").apply { delete(); mkdirs(); deleteOnExit() }
        val exe = script(
            """
            echo '{"kr":"start","center_hz":1625500000,"rate":2400000,"threshold_db":16.0}'
            echo '{"kr":"ibc","t_ms":1,"freq_hz":1625354120,"mag_db":-20.5,"sat":121,"beam":23}'
            echo '{"kr":"ibc","t_ms":2,"freq_hz":1625354120,"mag_db":-20.5,"sat":121,"beam":23}'
            echo "${'$'}HOME" > "${'$'}0.home"
            exit 139
            """,
        )
        File(exe.path + ".home").deleteOnExit()
        val out = Collections.synchronizedList(mutableListOf<SondeAdapter.Out>())
        val r = IridiumRunner("test", exe.path, 1_625_500_000L, 2_400_000, emptyList(), Feed(), IridiumAdapter(), home, restartDelayMs = 0) { out += it }
        r.start()
        var end: IridiumRunner.Ended? = null
        val until = System.currentTimeMillis() + 10_000
        while (end == null && System.currentTimeMillis() < until) {
            end = r.watchdog()
            Thread.sleep(20)
        }
        assertNotNull(end)
        assertFalse(end!!.fatal)
        assertTrue(end.why, end.why.contains("status 139"))
        // HOME is where it keeps its FFTW plans: the app's files directory
        assertEquals(home.path, File(exe.path + ".home").readText().trim())
        // the first frame went at once, the second was pending, and went when it ended
        val sats = out.filterIsInstance<SondeAdapter.Record>().filter { it.jsonType == IridiumAdapter.SAT_TYPE }
        assertEquals(2, sats.size)
        assertTrue(sats[1].json, sats[1].json.contains("\"frames\":1"))
        // started again
        val again = System.currentTimeMillis() + 10_000
        while (r.process.starts < 2 && System.currentTimeMillis() < again) {
            r.watchdog()
            Thread.sleep(20)
        }
        assertEquals(2, r.process.starts)
        r.stop()
    }
}
