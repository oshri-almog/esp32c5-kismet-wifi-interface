package io.github.oshrialmog.kismetremote.source

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Test
import java.io.File

/**
 * kr-aero under the decoder-process framework (AeroRunner): its command, the card's options it
 * takes, its own word on them (--check), and its ends, with stand-in kr-aeros (shell scripts) and,
 * where native/test/run-native-tests.sh built it, the real one.
 */
class AeroRunnerTest {
    private val shell = File("/bin/sh").canExecute()

    /** Samples from nowhere: the program's stdin is a pipe nobody writes */
    private class NoFeed : IqFeed {
        override val description = "no samples"
        override fun start(pb: ProcessBuilder): Process = pb.redirectInput(ProcessBuilder.Redirect.PIPE).start()
        override fun stop() {}
        override fun stats() = LongArray(8)
        override fun close() {}
    }

    private fun script(body: String) = File.createTempFile("fake-kraero", ".sh").apply {
        deleteOnExit()
        writeText("#!/bin/sh\n$body\n")
        setExecutable(true)
    }

    private fun untilNotNull(seconds: Int, f: () -> String?): String? {
        val until = System.currentTimeMillis() + seconds * 1000L
        while (System.currentTimeMillis() < until) {
            f()?.let { return it }
            Thread.sleep(20)
        }
        return null
    }

    @Test fun theCommandIsKrAerosWithTheDongleItIsOn() {
        val r = AeroRunner("t", "/lib/libkraero.so", 1_536_000, 1_545_600_000L, listOf("--search", "5000"), NoFeed(), AeroAdapter()) { }
        assertEquals(
            listOf("/lib/libkraero.so", "--rate", "1536000", "--center", "1545600000", "--search", "5000"),
            r.command(),
        )
    }

    /**
     * The card's extra options: the dongle's own (-p, -g, -T) are the app's, and so are kr-aero's
     * --rate and --center, which would place every channel wrong; --audio is its test mode, which
     * reads no dongle. The rest is kr-aero's.
     */
    @Test fun theCardsOptionsThatAreKrAeros() {
        val card = listOf("-T", "-p", "1", "--search", "5000", "-g", "38", "--rate", "2048000", "--center", "1545.6M", "--no-10500", "--audio", "48000:600")
        assertEquals(listOf("--search", "5000", "--no-10500"), AeroRunner.aeroOptions(card))
        assertEquals(listOf("--rate", "2048000", "--center", "1545.6M", "--audio", "48000:600"), AeroRunner.leftOut(card))
        assertEquals(emptyList<String>(), AeroRunner.aeroOptions(listOf("-T")))
        // an option at the end without its value takes nothing with it
        assertEquals(listOf("--threads"), AeroRunner.aeroOptions(listOf("-g", "30", "--threads")))
    }

    /** Status 2 is a configuration error: said once, as fatal, and kr-aero is not started again */
    @Test fun aConfigurationErrorIsFatalNotARestartLoop() {
        assumeTrue(shell)
        val exe = script("echo '{\"kr\":\"error\",\"message\":\"--threads takes 1 to 8\"}'\necho 'kr-aero: --threads takes 1 to 8' >&2\nexit 2")
        val problems = mutableListOf<String>()
        val r = AeroRunner("test", exe.path, 1_536_000, 1_545_600_000L, listOf("--threads", "9"), NoFeed(), AeroAdapter(), restartDelayMs = 50) {
            if (it is AeroAdapter.Problem) synchronized(problems) { problems += it.text }
        }
        r.start()
        val end = untilNotNull(5) { r.watchdog()?.let { if (it.fatal) "fatal: ${it.why}" else "not fatal: ${it.why}" } }
        assertNotNull(end)
        assertTrue(end!!, end.startsWith("fatal:") && end.contains("status 2") && end.contains("configuration error"))
        Thread.sleep(200)
        assertEquals(null, r.watchdog())
        assertEquals(1, r.process.starts)
        untilNotNull(5) { synchronized(problems) { problems.firstOrNull() } }
        assertEquals(listOf("kr-aero: --threads takes 1 to 8"), synchronized(problems) { problems.toList() })
        // any other end is started again
        val crash = AeroRunner("test", script("echo 'kr-aero: out of memory' >&2\nexit 1").path, 1_536_000, 1_545_600_000L, emptyList(), NoFeed(), AeroAdapter(), restartDelayMs = 50) { }
        crash.start()
        val e = untilNotNull(5) { crash.watchdog()?.let { if (it.fatal) "fatal" else it.why } }
        assertTrue(e!!, e.contains("status 1"))
        Thread.sleep(150)
        crash.watchdog()
        assertTrue(crash.process.starts >= 2)
        crash.stop()
    }

    /** One that exits 0 before its start line did not run (its options only answer): fatal, once */
    @Test fun anEndBeforeTheStartIsFatal() {
        assumeTrue(shell)
        val r = AeroRunner("test", script("echo 'usage' >&2\nexit 0").path, 1_536_000, 1_545_600_000L, emptyList(), NoFeed(), AeroAdapter(), restartDelayMs = 50) { }
        r.start()
        val end = untilNotNull(5) { r.watchdog()?.let { if (it.fatal) "fatal: ${it.why}" else "not fatal: ${it.why}" } }
        assertTrue(end!!, end.startsWith("fatal: ") && end.contains("before it read a sample"))
        assertEquals(1, r.process.starts)
        // started, then at the end of its input: started again
        val ended = AeroRunner(
            "test", script("echo '{\"kr\":\"start\",\"center_hz\":1545600000,\"rate\":1536000,\"channels\":18,\"search_hz\":3000}'\nexit 0").path,
            1_536_000, 1_545_600_000L, emptyList(), NoFeed(), AeroAdapter(), restartDelayMs = 50,
        ) { }
        ended.start()
        val e = untilNotNull(5) { ended.watchdog()?.let { if (it.fatal) "fatal: ${it.why}" else it.why } }
        assertEquals("test kr-aero exited with status 0", e)
        ended.stop()
    }

    @Test fun aCheckNotMadeIsNotARejection() {
        assumeTrue(shell)
        val gone = AeroRunner.check(listOf("/nonexistent/libkraero.so"))!!
        assertFalse(gone.rejected)
        assertTrue(gone.message, gone.message.startsWith("kr-aero's options could not be checked: kr-aero cannot be started"))
        assertEquals(AeroRunner.Refusal("kr-aero did not answer --check in 0.3 s", rejected = false), AeroRunner.check(listOf(script("exec sleep 30").path), timeoutMs = 300))
        assertEquals(AeroRunner.Refusal("kr-aero --check ended with status 137", rejected = false), AeroRunner.check(listOf(script("kill -9 $$").path)))
        assertEquals(AeroRunner.Refusal("out of memory (status 1)", rejected = false), AeroRunner.check(listOf(script("echo 'kr-aero: out of memory' >&2; exit 1").path)))
    }

    /** The source's open acts on the check as its flag says: a refusal fails it, a check not made only warns */
    @Test fun aCheckNotMadeStillStartsKrAero() {
        val warned = mutableListOf<String>()
        assertEquals(null, AeroRunner.openFailure(null) { warned += it })
        assertEquals(
            "kr-aero does not take the Inmarsat Aero options: --threads takes 1 to 8",
            AeroRunner.openFailure(AeroRunner.Refusal("--threads takes 1 to 8", rejected = true)) { warned += it },
        )
        assertEquals(emptyList<String>(), warned)
        for (r in listOf(
            AeroRunner.Refusal("kr-aero did not answer --check in 5.0 s", rejected = false),
            AeroRunner.Refusal("kr-aero --check ended with status 137", rejected = false),
            AeroRunner.Refusal("out of memory (status 1)", rejected = false),
        )) {
            assertEquals(null, AeroRunner.openFailure(r) { warned += it })
        }
        assertEquals(
            listOf(
                "kr-aero's options could not be checked: kr-aero did not answer --check in 5.0 s; starting it anyway",
                "kr-aero's options could not be checked: kr-aero --check ended with status 137; starting it anyway",
                "kr-aero's options could not be checked: out of memory (status 1); starting it anyway",
            ),
            warned,
        )
        // and as the check gives them: a kr-aero that does not answer in time is started all the same
        if (shell) assertEquals(null, AeroRunner.openFailure(AeroRunner.check(listOf(script("exec sleep 30").path), timeoutMs = 300)) {})
    }

    /**
     * A kr-aero that crashes at every start (a signal, which its status does not call fatal) is
     * started again four times, and the fifth quick end in a row fails the source (RtlSource).
     */
    @Test fun aCrashAtEveryStartStopsTheSource() {
        assumeTrue(shell)
        val r = AeroRunner("test", script("kill -SEGV $$").path, 1_536_000, 1_545_600_000L, emptyList(), NoFeed(), AeroAdapter(), restartDelayMs = 10) { }
        val q = RtlSource.QuickExits()
        r.start()
        val actions = mutableListOf<RtlSource.EndAction>()
        val until = System.currentTimeMillis() + 10_000
        while (actions.size < RtlSource.QuickExits.LIMIT && System.currentTimeMillis() < until) {
            val end = r.watchdog()
            if (end != null) {
                assertFalse(end.why, end.fatal)
                assertTrue(end.why, end.why.startsWith("test kr-aero exited with status 139"))
                actions += RtlSource.endAction(end.fatal, playback = false, ranMs = (System.nanoTime() - r.process.startedAt) / 1_000_000, quick = q)
            }
            Thread.sleep(5)
        }
        r.stop()
        assertEquals(List(RtlSource.QuickExits.LIMIT - 1) { RtlSource.EndAction.RESTART } + RtlSource.EndAction.QUICK_FAIL, actions)
    }

    /** kr-aero's own word on its options, the real one (built for the PC by run-native-tests.sh) */
    @Test fun theOptionsAreCheckedByKrAeroItself() {
        val bin = System.getProperty("kr.hostdir")?.let { File(it, "bin") }?.takeIf { File(it, "libkraero.so").canExecute() }
        assumeTrue("no PC build of kr-aero (kr.hostdir)", bin != null)
        val exe = File(bin, "libkraero.so").path
        fun cmd(options: List<String>) = AeroRunner.command(exe, 1_536_000, 1_545_600_000L, options)
        fun rejected(options: List<String>): String {
            val r = AeroRunner.check(cmd(options))
            assertNotNull("kr-aero --check took $options", r)
            assertTrue(r.toString(), r!!.rejected)
            return r.why
        }
        assertEquals(null, AeroRunner.check(cmd(emptyList())))
        assertEquals(null, AeroRunner.check(cmd(listOf("--search", "20000", "--no-10500", "--threads", "2"))))
        assertEquals("--channels: 8400 bps channels are C-channel voice, which kr-aero never decodes", rejected(listOf("--channels", "1546137300:8400")))
        assertTrue(rejected(listOf("--channels", "1547000000:600")).contains("outside what the dongle"))
        assertEquals("unknown option --bogus (kr-aero --help)", rejected(listOf("--bogus")))
        assertEquals("--help only prints kr-aero's options and ends it", rejected(listOf("--help")))
        assertEquals("--check twice: every run would end at once", rejected(listOf("--check")))
        assertEquals("kr-aero does not take the Inmarsat Aero options: --threads takes 1 to 8", AeroRunner.check(cmd(listOf("--threads", "9")))!!.message)
        // the dongle at another centre: the plan's channels outside its band
        assertTrue(AeroRunner.check(AeroRunner.command(exe, 1_536_000, 1_530_000_000L, emptyList()))!!.why.contains("outside what the dongle"))
    }
}
