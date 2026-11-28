package io.github.oshrialmog.kismetremote.source

import java.io.File
import java.io.IOException
import java.util.concurrent.TimeUnit

/**
 * kr-sonde on one dongle, under the decoder-process framework ([DecoderProcess]), and the window
 * the dongle is on.
 *
 * kr-sonde asks for each window it moves to ({"kr":"tune"}); the dongle is retuned, and [window]
 * follows it once the dongle took it. Each start, the first and every one after kr-sonde exited
 * (a crash, Android's process killers), first puts the dongle on [window] again and tells
 * kr-sonde that is where it is (--center). A kr-sonde started again after a move so knows the
 * dongle is on that window, not the first: its sondes' frequencies, and the iMet-4s' names made
 * of them, stay right. A dongle that did not take a retune ends kr-sonde, which then starts again
 * on the window the dongle was last put on; the end says why ([watchdog]), and the card is told
 * that, not the window the dongle did not take.
 *
 * kr-sonde's status 2 is a configuration error (an option or a program: native/krsonde.c), which
 * no restart cures: [watchdog] says so ([Ended.fatal]) and does not start it again; so is a status
 * 0 before its start line (options that only answer, such as --help). [check] asks kr-sonde the
 * same of its options before the dongle is opened (RtlSource.openSondes).
 *
 * kr-sonde's other lines go to [onOut] through [adapter].
 */
class SondeRunner(
    name: String,
    /** libkrsonde.so */
    private val exe: String,
    /** Where the decoders are, lib<name>.so: the app's native library directory */
    private val bin: String,
    private val rate: Int,
    /** The windows' centres, Hz; the dongle starts on the first */
    private val windows: List<Long>,
    /** kr-sonde's own options, from the card */
    private val options: List<String>,
    private val feed: IqFeed,
    private val adapter: SondeAdapter,
    workDir: File? = null,
    restartDelayMs: Long = 3000,
    private val log: (String) -> Unit = {},
    private val onOut: (SondeAdapter.Out) -> Unit,
) {
    init {
        require(windows.isNotEmpty()) { "no radiosonde windows" }
    }

    /** Where the dongle is: the window kr-sonde last moved it to, and which it took */
    @Volatile var window: Long = windows.first(); private set

    /** This run of kr-sonde asked for a window the dongle did not take: it is being ended */
    @Volatile private var refused = false

    /** This run of kr-sonde got as far as its start ({"kr":"start"}): its options and programs were good */
    @Volatile private var begun = false

    val process = DecoderProcess("$name kr-sonde", { prepare() }, feed, workDir, restartDelayMs, log) { onLine(it) }

    /** kr-sonde's command for the dongle on [at] */
    fun command(at: Long = window): List<String> = command(exe, bin, rate, windows, at, options)

    /** Before each start: the dongle on the window kr-sonde will be told it is on */
    private fun prepare(): List<String> {
        val at = window
        refused = false
        begun = false
        feed.tune(at)  // a recording cannot be retuned: it has one window, and the first is its
        return command(at)
    }

    private fun onLine(line: String) {
        if (!begun && line.startsWith(START_LINE)) begun = true
        for (out in adapter.adapt(line)) {
            // Ending: only what it decoded goes on, not what it says of a window the dongle is not on
            if (refused && out !is SondeAdapter.Record) continue
            if (out is SondeAdapter.Tune) {
                if (feed.tune(out.hz)) {
                    window = out.hz
                } else {
                    val why = "the dongle did not take ${SondeAdapter.mhz(out.hz)} MHz"
                    refused = true
                    process.kill(why)
                    onOut(SondeAdapter.Status("$why; kr-sonde starts again on ${SondeAdapter.mhz(window)} MHz"))
                    continue
                }
            }
            onOut(out)
        }
    }

    fun start() = process.start()

    /** kr-sonde ended: [why], for Kismet's messages and the card; [fatal]: it is not started again */
    data class Ended(val why: String, val fatal: Boolean)

    /**
     * The decoder-process framework's watchdog ([DecoderProcess.watchdog]): kr-sonde ended, and
     * why, once; null while it runs or waits to start again. A configuration error (status 2), or
     * a status 0 before its start line, is fatal: kr-sonde is not started again, and the source
     * should fail with [Ended.why].
     */
    fun watchdog(): Ended? {
        val why = process.watchdog() ?: return null
        if (process.lastExit == CONFIG_ERROR) {
            process.stop()
            return Ended("$why: a configuration error, which starting it again does not cure", fatal = true)
        }
        // Status 0 before its start line: kr-sonde did not run, but only answered its options
        // (--help, --check), as it will at every start. Every line it printed was handed on
        // before the watchdog said it ended, its start line among them had there been one.
        if (process.lastExit == 0 && !begun) {
            process.stop()
            return Ended("$why, before it read a sample: its options end it at once (--help or --check?), which starting it again does not cure", fatal = true)
        }
        return Ended(why, fatal = false)
    }

    fun stop() = process.stop()

    /**
     * Why kr-sonde --check did not pass ([check]). [rejected]: kr-sonde said no (status 2: an
     * option, a value or a program); else it could not be asked (not started, no answer in time,
     * killed), and the options may well be good.
     */
    data class Refusal(val why: String, val rejected: Boolean) {
        /** For the card and Kismet's open report */
        val message: String get() = if (rejected) "kr-sonde does not take the radiosonde options: $why" else "kr-sonde's options could not be checked: $why"
    }

    companion object {
        /** kr-sonde's exit status for a configuration error: an option, a value or a program */
        const val CONFIG_ERROR = 2

        /** How kr-sonde's first line of a run starts (native/krsonde.c), once its options and programs are good */
        const val START_LINE = "{\"kr\":\"start\""

        /** kr-sonde's command: [exe] (libkrsonde.so), its decoders in [bin], the dongle on [at] of [windows] */
        fun command(exe: String, bin: String, rate: Int, windows: List<Long>, at: Long, options: List<String>): List<String> = listOf(
            exe, "--bin", bin, "--rate", rate.toString(), "--windows", windows.joinToString(","), "--center", at.toString(),
        ) + options

        /**
         * Asks kr-sonde whether it takes [command]'s options and finds its programs (--check,
         * which reads no samples): null if so, else why ([Refusal]), as kr-sonde says it (its
         * last line) when it refused them. The app asks before it opens the dongle, so that a
         * typo in the card's options is named there, once, instead of a kr-sonde that exits and
         * is started again for ever. A check that could not be made (kr-sonde not started, no
         * answer in time on a loaded phone, killed) is told apart: the options are not to blame.
         */
        fun check(command: List<String>, timeoutMs: Long = 5000): Refusal? {
            // --check first: an option at the end that lacks its value must not take it as one.
            // stderr with stdout, in the order written: kr-sonde's last line is its reason
            val args = command.take(1) + "--check" + command.drop(1)
            val pb = ProcessBuilder(args).redirectInput(ProcessBuilder.Redirect.from(File("/dev/null"))).redirectErrorStream(true)
            val p = try {
                pb.start()
            } catch (e: IOException) {
                return Refusal("kr-sonde cannot be started: ${e.message}", rejected = false)
            }
            val lines = mutableListOf<String>()
            val reader = Thread({
                try {
                    p.inputStream.bufferedReader().forEachLine { synchronized(lines) { lines += it } }
                } catch (_: IOException) {
                }
            }, "kr-sonde-check").apply {
                isDaemon = true
                start()
            }
            if (!p.waitFor(timeoutMs, TimeUnit.MILLISECONDS)) {
                p.destroyForcibly()
                val wait = if (timeoutMs % 1000 == 0L) "${timeoutMs / 1000} s" else "$timeoutMs ms"
                return Refusal("kr-sonde did not answer --check in $wait", rejected = false)
            }
            reader.join(1000)
            val status = p.exitValue()
            if (status == 0) return null
            val last = synchronized(lines) { lines.lastOrNull { it.isNotBlank() } }?.trim()
            val why = when {
                last == null -> "kr-sonde --check ended with status $status"
                status == CONFIG_ERROR -> last
                else -> "$last (status $status)"
            }
            return Refusal(why, rejected = status == CONFIG_ERROR)
        }

        /** kr-sonde and every program it runs (native/krsonde.c's SONDES), as the APK installs them */
        val PROGRAMS: List<String> = listOf(
            "libkrsonde.so", "libdft_detect.so", "librs41mod.so", "libdfm09mod.so", "libm10m20mod.so",
            "libimet4iq.so", "libimet54mod.so", "libmts01mod.so",
        )

        /**
         * Those of [PROGRAMS] that are not in [dir] as programs that can be run. kr-sonde checks the
         * same at its start; checked first here, the card names them instead of a restart loop.
         */
        fun missingPrograms(dir: File): List<String> = PROGRAMS.filter { !File(dir, it).let { f -> f.isFile && f.canExecute() } }
    }
}
