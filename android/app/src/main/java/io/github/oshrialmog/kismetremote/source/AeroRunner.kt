package io.github.oshrialmog.kismetremote.source

import java.io.File
import java.io.IOException
import java.util.concurrent.TimeUnit

/**
 * kr-aero on one dongle, under the decoder-process framework ([DecoderProcess]).
 *
 * kr-aero (native/kraero.cpp) needs no retune: the dongle stays on the centre the card gives,
 * and every channel of the plan is within the band it passes. Its lines go to [onOut] through
 * [adapter].
 *
 * kr-aero's status 2 is a configuration error (an option, a value, a channel), which no restart
 * cures: [watchdog] says so ([Ended.fatal]) and does not start it again; so is a status 0 before
 * its start line (options that only answer, such as --help). [check] asks kr-aero the same of its
 * options before the dongle is opened (RtlSource.openAero).
 */
class AeroRunner(
    name: String,
    /** libkraero.so */
    private val exe: String,
    private val rate: Int,
    /** The frequency the dongle is on, Hz */
    private val center: Long,
    /** kr-aero's own options, from the card */
    private val options: List<String>,
    feed: IqFeed,
    private val adapter: AeroAdapter,
    workDir: File? = null,
    restartDelayMs: Long = 3000,
    log: (String) -> Unit = {},
    private val onOut: (AeroAdapter.Out) -> Unit,
) {
    /** This run of kr-aero got as far as its start ({"kr":"start"}): its options were good */
    @Volatile private var begun = false

    val process = DecoderProcess("$name kr-aero", { begun = false; command() }, feed, workDir, restartDelayMs, log) { onLine(it) }

    fun command(): List<String> = command(exe, rate, center, options)

    private fun onLine(line: String) {
        if (!begun && line.startsWith(START_LINE)) begun = true
        for (out in adapter.adapt(line)) onOut(out)
    }

    fun start() = process.start()

    /**
     * Why kr-aero --check did not pass ([check]). [rejected]: kr-aero said no (status 2: an
     * option, a value or a channel); else it could not be asked (not started, no answer in time,
     * killed), and the options may well be good.
     */
    data class Refusal(val why: String, val rejected: Boolean) {
        /** For the card and Kismet's open report */
        val message: String get() = if (rejected) "kr-aero does not take the Inmarsat Aero options: $why" else "kr-aero's options could not be checked: $why"
    }

    /** kr-aero ended: [why], for Kismet's messages and the card; [fatal]: it is not started again */
    data class Ended(val why: String, val fatal: Boolean)

    /** As [SondeRunner.watchdog]: kr-aero ended, and why, once; null while it runs or waits to start again. */
    fun watchdog(): Ended? {
        val why = process.watchdog() ?: return null
        if (process.lastExit == CONFIG_ERROR) {
            process.stop()
            return Ended("$why: a configuration error, which starting it again does not cure", fatal = true)
        }
        if (process.lastExit == 0 && !begun) {
            process.stop()
            return Ended("$why, before it read a sample: its options end it at once (--help or --check?), which starting it again does not cure", fatal = true)
        }
        return Ended(why, fatal = false)
    }

    fun stop() = process.stop()

    companion object {
        /** kr-aero's exit status for a configuration error: an option, a value or a channel */
        const val CONFIG_ERROR = 2

        /** How kr-aero's first line of a run starts, once its options are good */
        const val START_LINE = "{\"kr\":\"start\""

        /** The program, as the APK installs it */
        const val PROGRAM = "libkraero.so"

        /**
         * kr-aero's options that the app sets itself, each with its value: the dongle's rate and
         * centre. Given again on the card, kr-aero would take the card's (the last one wins) and
         * place every channel wrong.
         */
        val APP_OWNED_OPTIONS = setOf("--rate", "--center")

        /** kr-aero's command: [exe] (libkraero.so), the dongle at [rate] on [center] */
        fun command(exe: String, rate: Int, center: Long, options: List<String>): List<String> =
            listOf(exe, "--rate", rate.toString(), "--center", center.toString()) + options

        /**
         * kr-aero's options of the card's extra options: all but the dongle's own, -p <ppm>,
         * -g <gain> and -T (the bias-T), and but those the app sets itself ([APP_OWNED_OPTIONS]),
         * and --audio, kr-aero's test mode, which reads no dongle.
         */
        fun aeroOptions(args: List<String>): List<String> {
            val own = mutableListOf<String>()
            var i = 0
            while (i < args.size) {
                when (args[i]) {
                    "-p", "-g", "--audio" -> i++
                    in APP_OWNED_OPTIONS -> i++
                    "-T" -> {}
                    else -> own += args[i]
                }
                i++
            }
            return own
        }

        /** The options of [args] that [aeroOptions] leaves out because the app sets them itself (or they are not for the app), with their values */
        fun leftOut(args: List<String>): List<String> {
            val left = mutableListOf<String>()
            var i = 0
            while (i < args.size) {
                if (args[i] in APP_OWNED_OPTIONS || args[i] == "--audio") {
                    left += args[i]
                    if (i + 1 < args.size) left += args[i + 1]
                    i++
                }
                i++
            }
            return left
        }

        /**
         * What [check]'s answer [r] means for the source's open: the reason it fails, when kr-aero
         * refused the options ([Refusal.rejected]); null when they passed, and when the check could
         * not be made (no answer in time on a busy phone, killed by Android's low-memory killer),
         * which is only [warn]ed of: kr-aero is started, and the watchdog sees to a kr-aero that
         * cannot run.
         */
        fun openFailure(r: Refusal?, warn: (String) -> Unit): String? {
            if (r == null) return null
            if (r.rejected) return r.message
            warn("${r.message}; starting it anyway")
            return null
        }

        /**
         * Asks kr-aero whether it takes [command]'s options (--check, which reads no samples):
         * null if so, else why, as kr-aero says it (its last line) ([Refusal]).
         */
        fun check(command: List<String>, timeoutMs: Long = 5000): Refusal? {
            val args = command.take(1) + "--check" + command.drop(1)
            val pb = ProcessBuilder(args).redirectInput(ProcessBuilder.Redirect.from(File("/dev/null"))).redirectErrorStream(true)
            val p = try {
                pb.start()
            } catch (e: IOException) {
                return Refusal("kr-aero cannot be started: ${e.message}", rejected = false)
            }
            val lines = mutableListOf<String>()
            val reader = Thread({
                try {
                    p.inputStream.bufferedReader().forEachLine { synchronized(lines) { lines += it } }
                } catch (_: IOException) {
                }
            }, "kr-aero-check").apply {
                isDaemon = true
                start()
            }
            if (!p.waitFor(timeoutMs, TimeUnit.MILLISECONDS)) {
                p.destroyForcibly()
                return Refusal("kr-aero did not answer --check in ${timeoutMs / 1000.0} s", rejected = false)
            }
            reader.join(1000)
            val status = p.exitValue()
            if (status == 0) return null
            // its last line on stderr is the plain message; the JSON one before it says the same
            val last = synchronized(lines) { lines.lastOrNull { it.isNotBlank() } }?.trim()?.removePrefix("kr-aero: ")
            val why = when {
                last == null -> "kr-aero --check ended with status $status"
                status == CONFIG_ERROR -> last
                else -> "$last (status $status)"
            }
            return Refusal(why, rejected = status == CONFIG_ERROR)
        }
    }
}
