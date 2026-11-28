package io.github.oshrialmog.kismetremote.source

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Test
import java.io.File
import java.io.OutputStream
import java.util.Collections

/**
 * kr-sonde and the dongle on the same window across restarts (SondeRunner), with a stand-in
 * kr-sonde: a shell script that prints the --center it was given, asks once for the second window,
 * and then exits (as kr-sonde killed by Android would) or stays.
 */
class SondeRunnerTest {

    private val shell = File("/bin/sh").canExecute()

    /** A dongle that remembers what was done to it, in order; [takes]: whether it takes a retune */
    private class Dongle(private val takes: (Long) -> Boolean = { true }) : IqFeed {
        val events: MutableList<String> = Collections.synchronizedList(mutableListOf<String>())
        private val stdins = mutableListOf<OutputStream>()
        override val description = "a stand-in dongle"
        override fun start(pb: ProcessBuilder): Process {
            events += "start"
            return pb.redirectInput(ProcessBuilder.Redirect.PIPE).start().also { stdins += it.outputStream }
        }
        override fun stop() {}
        override fun tune(hz: Long): Boolean {
            events += "tune $hz"
            return takes(hz)
        }
        override fun stats() = LongArray(8)
    }

    private fun fakeKrSonde(): File {
        val f = File.createTempFile("fake-krsonde", ".sh")
        f.deleteOnExit()
        File(f.path + ".started").deleteOnExit()
        f.writeText(
            """
            #!/bin/sh
            center=""; stay=0; prev=""
            for a in "$@"; do
                [ "${'$'}prev" = "--center" ] && center=${'$'}a
                [ "${'$'}a" = "--stay" ] && stay=1
                prev=${'$'}a
            done
            echo "{\"kr\":\"start\",\"window_hz\":${'$'}center}"
            if [ ! -f "${'$'}0.started" ]; then
                touch "${'$'}0.started"
                echo '{"kr":"tune","freq_hz":402150000,"t":5.00}'
                [ ${'$'}stay = 1 ] || exit 9
            fi
            exec cat > /dev/null
            """.trimIndent() + "\n",
        )
        f.setExecutable(true)
        return f
    }

    private fun center(cmd: List<String>): Long = cmd[cmd.indexOf("--center") + 1].toLong()

    private fun untilNotNull(seconds: Int, f: () -> String?): String? {
        val until = System.currentTimeMillis() + seconds * 1000L
        while (System.currentTimeMillis() < until) {
            f()?.let { return it }
            Thread.sleep(20)
        }
        return null
    }

    @Test fun aRestartedKrSondeIsToldTheWindowTheDongleIsOn() {
        assumeTrue(shell)
        val dongle = Dongle()
        val outs = Collections.synchronizedList(mutableListOf<SondeAdapter.Out>())
        val r = SondeRunner(
            "test", fakeKrSonde().path, "/nonexistent", 2_400_000, listOf(404_500_000, 402_150_000), listOf("--snr", "8"),
            dongle, SondeAdapter(), restartDelayMs = 100,
        ) { outs += it }
        r.start()
        assertEquals(404_500_000L, center(r.process.lastCommand))
        assertEquals(listOf("--snr", "8"), r.process.lastCommand.takeLast(2))
        // it moves the dongle, then dies
        val why = untilNotNull(5) { r.watchdog()?.why }
        assertNotNull(why)
        assertTrue(why!!, why.contains("status 9"))
        assertEquals(402_150_000L, r.window)
        Thread.sleep(150)
        r.watchdog()
        assertEquals(2, r.process.starts)
        // started again on the window the dongle is on, not the first: and the dongle put there first
        assertEquals(402_150_000L, center(r.process.lastCommand))
        untilNotNull(5) { outs.filterIsInstance<SondeAdapter.Log>().firstOrNull { "402150000" in it.text && "start" in it.text }?.text }
        assertEquals(listOf("tune 404500000", "start", "tune 402150000", "tune 402150000", "start"), dongle.events.toList())
        assertTrue(outs.any { it is SondeAdapter.Tune && it.hz == 402_150_000L })
        r.stop()
    }

    @Test fun aRetuneTheDongleDidNotTakeStartsKrSondeAgainWhereTheDongleWas() {
        assumeTrue(shell)
        val dongle = Dongle(takes = { it != 402_150_000L })
        val outs = Collections.synchronizedList(mutableListOf<SondeAdapter.Out>())
        val r = SondeRunner(
            "test", fakeKrSonde().path, "/nonexistent", 2_400_000, listOf(404_500_000, 402_150_000), listOf("--stay"),
            dongle, SondeAdapter(), restartDelayMs = 100,
        ) { outs += it }
        r.start()
        // kr-sonde asked for 402.15 MHz, which the dongle did not take: it is ended, and the end
        // says why (for Kismet's messages and the log's warnings, not a bare exit status)...
        val why = untilNotNull(5) { r.watchdog()?.why }
        assertNotNull(why)
        assertTrue(why!!, why.startsWith("test kr-sonde was ended (status ") && why.contains("): the dongle did not take 402.150 MHz"))
        assertEquals(404_500_000L, r.window)
        // ...and the card is told so, not that kr-sonde scans the window the dongle is not on
        val said = outs.toList()
        assertTrue(said.toString(), SondeAdapter.Status("the dongle did not take 402.150 MHz; kr-sonde starts again on 404.500 MHz") in said)
        assertFalse(said.toString(), SondeAdapter.Status("scanning 402.150 MHz") in said)
        assertFalse(said.toString(), said.any { it is SondeAdapter.Tune })
        Thread.sleep(150)
        r.watchdog()
        // ...and started again, told the dongle is where it was
        assertEquals(404_500_000L, center(r.process.lastCommand))
        assertEquals(listOf("tune 404500000", "start", "tune 402150000", "tune 404500000", "start"), dongle.events.toList())
        r.stop()
    }

    /** A stand-in kr-sonde that exits with [status] at once, [message] on stderr */
    private fun exits(status: Int, message: String): File {
        val f = File.createTempFile("fake-krsonde-exit", ".sh")
        f.deleteOnExit()
        f.writeText("#!/bin/sh\necho '$message' >&2\nexit $status\n")
        f.setExecutable(true)
        return f
    }

    /**
     * kr-sonde's status 2 is a configuration error (an option it does not know, a value, a
     * program missing): started again, it would only exit again, every 3 s for ever, the card
     * saying nothing. The watchdog says so, as fatal, once, and does not start it again.
     */
    @Test fun aConfigurationErrorIsFatalNotARestartLoop() {
        assumeTrue(shell)
        val r = SondeRunner(
            "test", exits(2, "kr-sonde: unknown option --snr8 (kr-sonde --help lists the options)").path, "/nonexistent", 2_400_000,
            listOf(404_850_000), emptyList(), Dongle(), SondeAdapter(), restartDelayMs = 50,
        ) { }
        r.start()
        var end: SondeRunner.Ended? = null
        val until = System.currentTimeMillis() + 5000
        while (end == null && System.currentTimeMillis() < until) {
            end = r.watchdog()
            Thread.sleep(20)
        }
        assertNotNull(end)
        assertTrue(end!!.fatal)
        assertTrue(end.why, end.why.contains("status 2") && end.why.contains("unknown option --snr8") && end.why.contains("configuration error"))
        Thread.sleep(200)
        assertEquals(null, r.watchdog())
        assertEquals(1, r.process.starts)
        // any other end is started again, as before
        val crash = SondeRunner(
            "test", exits(1, "kr-sonde: out of memory").path, "/nonexistent", 2_400_000, listOf(404_850_000), emptyList(), Dongle(),
            SondeAdapter(), restartDelayMs = 50,
        ) { }
        crash.start()
        val e = untilNotNull(5) { crash.watchdog()?.let { if (it.fatal) "fatal" else it.why } }
        assertTrue(e!!, e.contains("status 1"))
        Thread.sleep(100)
        crash.watchdog()
        assertEquals(2, crash.process.starts)
        crash.stop()
    }

    /** kr-sonde's own word on its options (--check), before the dongle is opened */
    @Test fun theOptionsAreCheckedByKrSondeItself() {
        assumeTrue(shell)
        val f = File.createTempFile("fake-krsonde-check", ".sh")
        f.deleteOnExit()
        // exits 2 for --bad, as kr-sonde does (its JSON error on stdout, then its line on stderr);
        // else 0, if it was asked to --check first (an option at the end may lack its value, and
        // must not take --check for it)
        f.writeText(
            """
            #!/bin/sh
            [ "${'$'}1" = --check ] || exit 9
            for a in "$@"; do
                if [ "${'$'}a" = --bad ]; then
                    echo '{"kr":"error","message":"x"}'
                    echo 'kr-sonde: unknown option --bad' >&2
                    exit 2
                fi
            done
            exit 0
            """.trimIndent() + "\n",
        )
        f.setExecutable(true)
        assertEquals(null, SondeRunner.check(listOf(f.path, "--snr", "8")))
        assertEquals(SondeRunner.Refusal("kr-sonde: unknown option --bad", rejected = true), SondeRunner.check(listOf(f.path, "--bad")))
        assertEquals("kr-sonde does not take the radiosonde options: kr-sonde: unknown option --bad", SondeRunner.check(listOf(f.path, "--bad"))!!.message)
        // the real one, built for the PC by native/test/run-native-tests.sh
        val host = System.getProperty("kr.hostdir")?.let { File(it, "bin") }?.takeIf { File(it, "libkrsonde.so").canExecute() }
        assumeTrue("no PC build of kr-sonde (kr.hostdir)", host != null)
        val exe = File(host, "libkrsonde.so").path
        fun cmd(bin: String, options: List<String>) = SondeRunner.command(exe, bin, 2_400_000, listOf(404_850_000, 402_940_000), 404_850_000, options)
        fun rejected(bin: String, options: List<String>): String {
            val r = SondeRunner.check(cmd(bin, options))
            assertNotNull("kr-sonde --check took $options", r)
            assertTrue(r.toString(), r!!.rejected)
            return r.why
        }
        assertEquals(null, SondeRunner.check(cmd(host!!.path, listOf("--snr", "8", "--max-channels", "2", "--never", "404.1M"))))
        assertEquals("kr-sonde: unknown option --snr8 (kr-sonde --help lists the options)", rejected(host.path, listOf("--snr8", "8")))
        assertTrue(rejected(host.path, listOf("--snr")).contains("--snr needs a value"))
        assertTrue(rejected("/nonexistent", emptyList()).contains("libdft_detect.so is missing"))
        // options with which every run would end at once, status 0, before a sample (and be
        // started again for ever): the card's --help, -h, or a --check of its own
        assertEquals("kr-sonde: --help lists kr-sonde's options; it is not one to run it with", rejected(host.path, listOf("--snr", "8", "--help")))
        assertEquals("kr-sonde: -h lists kr-sonde's options; it is not one to run it with", rejected(host.path, listOf("-h")))
        assertTrue(rejected(host.path, listOf("--check")).contains("--check is not an option to run kr-sonde with"))
        // a typo in a value is named, not read as 0 or as its first digits
        assertEquals("kr-sonde: --max-channels \"two\": not a whole number (kr-sonde --help lists the options)", rejected(host.path, listOf("--max-channels", "two")))
        assertTrue(rejected(host.path, listOf("--timeout", "2m")).contains("--timeout \"2m\": not a number"))
        assertTrue(rejected(host.path, listOf("--snr", "eight")).contains("--snr \"eight\": not a number"))
        assertTrue(rejected(host.path, listOf("--usable", "950")).contains("must be from 18750 to 1200000 Hz"))
    }

    /**
     * A check that could not be made is not kr-sonde refusing the options: not started, no answer
     * in time (a loaded phone), or killed. The card says so, not "does not take the options".
     */
    @Test fun aCheckNotMadeIsNotARejection() {
        assumeTrue(shell)
        val gone = SondeRunner.check(listOf("/nonexistent/kr-sonde"))!!
        assertFalse(gone.rejected)
        assertTrue(gone.message, gone.message.startsWith("kr-sonde's options could not be checked: kr-sonde cannot be started"))
        fun script(body: String) = File.createTempFile("fake-krsonde-check", ".sh").apply {
            deleteOnExit()
            writeText("#!/bin/sh\n$body\n")
            setExecutable(true)
        }
        val slow = SondeRunner.check(listOf(script("exec sleep 30").path), timeoutMs = 300)!!
        assertEquals(SondeRunner.Refusal("kr-sonde did not answer --check in 300 ms", rejected = false), slow)
        assertEquals("kr-sonde's options could not be checked: kr-sonde did not answer --check in 300 ms", slow.message)
        val killed = SondeRunner.check(listOf(script("kill -9 $$").path))!!
        assertEquals(SondeRunner.Refusal("kr-sonde --check ended with status 137", rejected = false), killed)
        val crashed = SondeRunner.check(listOf(script("echo 'kr-sonde: out of memory' >&2; exit 1").path))!!
        assertEquals(SondeRunner.Refusal("kr-sonde: out of memory (status 1)", rejected = false), crashed)
    }

    /**
     * A kr-sonde that exits 0 before its start line did not run: its options only answer (--help,
     * --check), as they will at every start. Fatal, once, not a restart every 3 s for ever. One
     * that started and then ended with 0 (the end of its input) is started again.
     */
    @Test fun anEndBeforeTheStartIsFatal() {
        assumeTrue(shell)
        val r = SondeRunner(
            "test", exits(0, "usage: kr-sonde [options] < iq.cu8").path, "/nonexistent", 2_400_000, listOf(404_850_000), listOf("--help"),
            Dongle(), SondeAdapter(), restartDelayMs = 50,
        ) { }
        r.start()
        val end = untilNotNull(5) { r.watchdog()?.let { if (it.fatal) "fatal: ${it.why}" else "not fatal: ${it.why}" } }
        assertTrue(end!!, end.startsWith("fatal: test kr-sonde exited with status 0 (usage: kr-sonde [options] < iq.cu8), before it read a sample"))
        Thread.sleep(200)
        assertEquals(null, r.watchdog())
        assertEquals(1, r.process.starts)
        // started, then ended with 0: started again
        val f = File.createTempFile("fake-krsonde-end", ".sh")
        f.deleteOnExit()
        f.writeText("#!/bin/sh\necho '{\"kr\":\"start\",\"rate\":2400000,\"window_hz\":404850000}'\necho '{\"kr\":\"end\",\"frames\":0,\"t\":0.00}'\nexit 0\n")
        f.setExecutable(true)
        val ended = SondeRunner("test", f.path, "/nonexistent", 2_400_000, listOf(404_850_000), emptyList(), Dongle(), SondeAdapter(), restartDelayMs = 50) { }
        ended.start()
        val e = untilNotNull(5) { ended.watchdog()?.let { if (it.fatal) "fatal: ${it.why}" else it.why } }
        assertEquals("test kr-sonde exited with status 0", e)
        Thread.sleep(100)
        ended.watchdog()
        assertEquals(2, ended.process.starts)
        ended.stop()
    }

    @Test fun theCommandIsKrSondes() {
        val r = SondeRunner("t", "/lib/libkrsonde.so", "/lib", 2_400_000, listOf(404_500_000, 402_150_000), listOf("--snr", "8"), Dongle(), SondeAdapter()) { }
        assertEquals(
            listOf(
                "/lib/libkrsonde.so", "--bin", "/lib", "--rate", "2400000", "--windows", "404500000,402150000",
                "--center", "404500000", "--snr", "8",
            ),
            r.command(),
        )
        assertEquals("402150000", r.command(402_150_000).let { it[it.indexOf("--center") + 1] })
    }

    /**
     * kr-sonde and every program it runs, checked before the dongle is opened: one that is not
     * there, or cannot be run, is named, instead of a dft_detect whose exec failed looking like
     * "no radiosonde" (or kr-sonde exiting and starting again for ever)
     */
    @Test fun theProgramsKrSondeRunsAreThere() {
        // the same programs as kr-sonde's own list (native/krsonde.c's SONDES, and dft_detect)
        assertEquals(
            listOf("krsonde", "dft_detect", "rs41mod", "dfm09mod", "m10m20mod", "imet4iq", "imet54mod", "mts01mod"),
            SondeRunner.PROGRAMS.map { it.removePrefix("lib").removeSuffix(".so") },
        )
        val dir = java.nio.file.Files.createTempDirectory("kr-lib").toFile()
        try {
            assertEquals(SondeRunner.PROGRAMS, SondeRunner.missingPrograms(dir))
            for (p in SondeRunner.PROGRAMS) File(dir, p).apply { writeText("#!/bin/sh\n") }.setExecutable(true)
            assertEquals(emptyList<String>(), SondeRunner.missingPrograms(dir))
            File(dir, "libm10m20mod.so").setExecutable(false)
            File(dir, "librs41mod.so").delete()
            assertEquals(listOf("librs41mod.so", "libm10m20mod.so"), SondeRunner.missingPrograms(dir))
        } finally {
            dir.deleteRecursively()
        }
    }
}
