package io.github.oshrialmog.kismetremote.source

import java.io.File

/**
 * iridium-sniffer on one dongle, under the decoder-process framework ([DecoderProcess]): the
 * dongle's 8-bit I/Q on its stdin (-f - --format=cu8), its --kr-json lines through [adapter] to
 * [onOut].
 *
 * iridium-sniffer is GPL-3.0-or-later, built as a program of its own (libiridium_sniffer.so) with
 * the app's patch (native/patches/iridium-sniffer-kr.patch), which adds --kr-json: one JSON line
 * per burst, ring alert, broadcast and ACARS block, of identifiers, positions and levels alone,
 * and which refuses every output that would carry more (voice, pages, SBD payloads, the web map,
 * the feeds). Its voice codec is never built.
 *
 * An end before its start line ({"kr":"start"}) with a status of its own (0-127) is its options
 * refusing it (iridium-sniffer exits 1 for one it does not take, 2 for an output --kr-json
 * refuses, 0 for --help): no restart cures that, and [watchdog] says so ([Ended.fatal]). Any
 * other end (a crash, Android's process killers) starts it again.
 *
 * Its FFTW plans are measured at its first start (some seconds on a phone) and kept in [home]
 * (FFTW's wisdom, $HOME/.iridium-sniffer-fftw-wisdom), so that the next starts are quick.
 */
class IridiumRunner(
    name: String,
    /** libiridium_sniffer.so */
    private val exe: String,
    /** The dongle's centre, Hz */
    private val center: Long,
    private val rate: Int,
    /** iridium-sniffer's own options, from the card ([options]) */
    private val options: List<String>,
    feed: IqFeed,
    private val adapter: IridiumAdapter,
    home: File? = null,
    restartDelayMs: Long = 3000,
    log: (String) -> Unit = {},
    private val onOut: (SondeAdapter.Out) -> Unit,
) {
    /** This run got as far as its start line: its options were good */
    @Volatile private var begun = false

    val process = DecoderProcess(
        "$name iridium-sniffer", { begun = false; command() }, feed, home, restartDelayMs, log,
        env = home?.let { mapOf("HOME" to it.path) } ?: emptyMap(),
    ) { onLine(it) }

    fun command(): List<String> = command(exe, center, rate, options)

    private fun onLine(line: String) {
        if (!begun && line.startsWith(START_LINE)) begun = true
        for (out in adapter.adapt(line)) onOut(out)
    }

    fun start() = process.start()

    /** iridium-sniffer ended: [why], for Kismet's messages and the card; [fatal]: it is not started again */
    data class Ended(val why: String, val fatal: Boolean)

    /**
     * The decoder-process framework's watchdog ([DecoderProcess.watchdog]): iridium-sniffer
     * ended, and why, once; null while it runs or waits to start again. What it had not yet sent
     * (a satellite's frames, the activity so far) goes to [onOut] first.
     */
    fun watchdog(): Ended? {
        val why = process.watchdog() ?: return null
        for (out in adapter.flush()) onOut(out)
        val status = process.lastExit
        if (!begun && status != null && status in 0..127) {
            process.stop()
            return Ended("$why, before it read a sample: its options end it at once, which starting it again does not cure", fatal = true)
        }
        return Ended(why, fatal = false)
    }

    /** iridium-sniffer stops; what it had not yet sent (a satellite's frames, the activity so far) goes to [onOut] */
    fun stop() {
        process.stop()
        flush()
    }

    /** What is pending (each satellite's frames not yet sent, the activity so far) to [onOut], now */
    fun flush() {
        for (out in adapter.flush()) onOut(out)
    }

    /** The card's extra options for Iridium: iridium-sniffer's own ([own]), or why they are refused ([problem]) */
    class Options(val own: List<String>, val problem: String?)

    companion object {
        /** How iridium-sniffer's first line of a run starts (--kr-json), once its options are good */
        const val START_LINE = "{\"kr\":\"start\""

        /** The program, as the APK installs it */
        const val PROGRAM = "libiridium_sniffer.so"

        /** iridium-sniffer's command: the dongle's samples on stdin, at [center] and [rate], --kr-json */
        fun command(exe: String, center: Long, rate: Int, options: List<String>): List<String> = listOf(
            exe, "-f", "-", "--format=cu8", "-r", rate.toString(), "-c", center.toString(), "--kr-json",
        ) + options

        /** Options of iridium-sniffer's that the card may give, each with whether it takes a value */
        private val ALLOWED: Map<String, Boolean> = mapOf(
            "-d" to true, "--threshold" to true, "--workers" to true,
            "--no-simd" to false, "--simd" to true, "--gardner" to false, "--no-gardner" to false,
        )

        /**
         * Of the card's extra options, those iridium-sniffer gets: the burst threshold (-d <dB>),
         * --workers <n>, and its SIMD and timing-recovery choices; the dongle's own (-p, -g, -T)
         * are the app's. Any other is refused, named, before the dongle opens: the samples'
         * source, rate and centre are the app's, and every output but --kr-json (the web map,
         * --acars-json, --parsed, the feeds, voice) is one the app does not let out.
         */
        fun options(args: List<String>): Options {
            val own = mutableListOf<String>()
            val refused = mutableListOf<String>()
            var i = 0
            while (i < args.size) {
                val a = args[i]
                val flag = a.substringBefore('=')
                val joined = a.contains('=')
                when {
                    a == "-p" || a == "-g" -> i++
                    a == "-T" -> {}
                    flag in ALLOWED -> {
                        val takesValue = ALLOWED.getValue(flag)
                        when {
                            !takesValue && joined -> refused += a
                            takesValue && !joined && i + 1 >= args.size -> return Options(emptyList(), "$a in the extra options has no value")
                            takesValue && !joined -> {
                                own += a
                                own += args[i + 1]
                                i++
                            }
                            else -> own += a
                        }
                    }
                    else -> refused += a
                }
                i++
            }
            if (refused.isNotEmpty()) {
                return Options(
                    emptyList(),
                    "extra options ${refused.joinToString(" ")}: not for Iridium, which takes -d <dB>, --workers <n>, " +
                        "--no-simd, --simd <mode>, --gardner, --no-gardner, and the dongle's -p <ppm>, -g <dB|auto> and -T",
                )
            }
            return Options(own, null)
        }

        /** Whether iridium-sniffer is in [dir] as a program that can be run */
        fun missing(dir: File): Boolean = !File(dir, PROGRAM).let { it.isFile && it.canExecute() }
    }
}
