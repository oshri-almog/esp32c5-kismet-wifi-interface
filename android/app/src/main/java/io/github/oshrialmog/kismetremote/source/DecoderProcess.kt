package io.github.oshrialmog.kismetremote.source

import java.io.File
import java.io.IOException
import java.util.concurrent.TimeUnit

/**
 * A decoder that runs as a program of its own, one a dongle: the app's decoder-process framework.
 *
 * The program is started as rtl_433 is (RtlSource): with ProcessBuilder, from the app's native
 * library directory, where Android installed it with the app (lib<name>.so). Its stdin is the
 * dongle's 8-bit I/Q, from an [IqFeed]: the native I/Q writer's pipe, fed by the dongle or, in a
 * debug build, by a recording played in its place (or, in the PC tests, a recording written to
 * it by [FileFeed]). Each line it prints goes to [onLine], on the thread that reads them; a per-decoder
 * adapter turns them into Kismet's records. Its stderr is kept, its last lines, to say why it
 * ended. A program of its own keeps its licence apart from the app's library (GPL-3.0 decoders),
 * and its crashes and exit() away from the app.
 *
 * [watchdog], called every so often (RtlSource.onWatchdog: every 250 ms), notices a program that
 * ended, says why, and starts it again [restartDelayMs] later, with a new pipe from the feed.
 *
 * [command] is asked for at each start, so that a program started again is told how things are
 * then (kr-sonde: the window the dongle is on now, not the first); it may also put the dongle
 * where the command says it is. Before a restart, every line the old program printed has been
 * handed to [onLine], so that nothing it asked for lands after the new command was made.
 */
class DecoderProcess(
    /** For the log: "<source name> kr-sonde" */
    val name: String,
    private val command: () -> List<String>,
    private val feed: IqFeed,
    private val workDir: File? = null,
    private val restartDelayMs: Long = 3000,
    private val log: (String) -> Unit = {},
    /** Set in the program's environment at each start (iridium-sniffer: HOME, where it keeps its FFTW plans) */
    private val env: Map<String, String> = emptyMap(),
    private val onLine: (String) -> Unit,
) {
    /** A program whose command is the same at every start */
    constructor(
        name: String,
        command: List<String>,
        feed: IqFeed,
        workDir: File? = null,
        restartDelayMs: Long = 3000,
        log: (String) -> Unit = {},
        onLine: (String) -> Unit,
    ) : this(name, { command }, feed, workDir, restartDelayMs, log, onLine = onLine)

    @Volatile private var process: Process? = null
    @Volatile private var stopped = false
    private var nextStart = 0L
    private val stderrTail = ArrayDeque<String>()
    @Volatile private var outThread: Thread? = null
    @Volatile private var errThread: Thread? = null
    /** How often it was started: 1 after the first start */
    @Volatile var starts = 0; private set
    /** The command of the last start */
    @Volatile var lastCommand: List<String> = emptyList(); private set
    /** The exit status of the last run, once [watchdog] saw it end; null before */
    @Volatile var lastExit: Int? = null; private set
    /** When it was last started, System.nanoTime() */
    @Volatile var startedAt = 0L; private set
    /** Why the app ended this run ([kill]), for the watchdog to say */
    @Volatile private var killedFor: String? = null

    val alive: Boolean get() = process?.isAlive == true

    /** Starts the program; IOException if it cannot be. */
    @Synchronized
    fun start() {
        stopped = false
        nextStart = 0L
        val cmd = command()
        val pb = ProcessBuilder(cmd)
        workDir?.let { pb.directory(it) }
        pb.environment().putAll(env)
        val p = feed.start(pb)
        killedFor = null
        // this run's stderr alone says why it ends: not the last run's lines (an "out of memory"
        // of before, given as the reason of a run Android's process killer ended)
        synchronized(stderrTail) { stderrTail.clear() }
        process = p
        lastCommand = cmd
        startedAt = System.nanoTime()
        starts++
        outThread = Thread({ readLines(p) }, "$name-out").apply {
            isDaemon = true
            start()
        }
        errThread = Thread({ readStderr(p) }, "$name-err").apply {
            isDaemon = true
            start()
        }
    }

    private fun readLines(p: Process) {
        try {
            p.inputStream.bufferedReader().forEachLine { line ->
                if (process !== p) return@forEachLine
                // a line the adapter fails on is that line's loss: not this thread's end, which
                // would leave the program blocked on a full pipe (or, uncaught, end the app).
                // Exception, not RuntimeException: Android's org.json.JSONException is a checked one
                try {
                    onLine(line)
                } catch (e: Exception) {
                    // not the line itself: a decoder's line may hold message text, which the app keeps nowhere
                    log("$name: a line its handler failed on, left out (${e.javaClass.simpleName}: ${e.message?.take(80)})")
                }
            }
        } catch (_: IOException) {
        }
    }

    private fun readStderr(p: Process) {
        try {
            p.errorStream.bufferedReader().forEachLine { raw ->
                val line = raw.trim()
                if (line.isEmpty()) return@forEachLine
                synchronized(stderrTail) {
                    // an old run's last words, read after the next run started, are not the new one's
                    if (process === p) {
                        stderrTail.addLast(line)
                        while (stderrTail.size > 20) stderrTail.removeFirst()
                    }
                }
                log("$name: $line")
            }
        } catch (_: IOException) {
        }
    }

    /** The last lines this run (the last started) wrote to stderr, newest last */
    fun stderr(n: Int = 3): List<String> = synchronized(stderrTail) { stderrTail.takeLast(n) }

    /**
     * A program that ended is started again: the first call after it ended returns why (for
     * Kismet's messages and the card), and the one [restartDelayMs] later starts it. Null while it
     * runs, and while it waits. IOException when it cannot be started again.
     */
    @Synchronized
    fun watchdog(now: Long = System.nanoTime()): String? {
        if (stopped) return null
        val p = process ?: return null
        if (p.isAlive) return null
        if (nextStart == 0L) {
            feed.stop()
            outThread?.join(1000)  // the lines it printed last, each handed on before the next start
            errThread?.join(500)  // its last words, which may still be in the pipe
            val tail = stderr().joinToString(" | ")
            nextStart = now + TimeUnit.MILLISECONDS.toNanos(restartDelayMs)
            lastExit = p.exitValue()
            val reason = killedFor
            return (if (reason != null) "$name was ended (status ${p.exitValue()}): $reason" else "$name exited with status ${p.exitValue()}") +
                if (tail.isNotEmpty()) " ($tail)" else ""
        }
        if (now < nextStart) return null
        start()
        return null
    }

    /**
     * Ends the program as it runs (SIGTERM); the watchdog then starts it again as after any end,
     * and says [why]. For a program whose world changed under it, such as a dongle that did not
     * take a retune.
     */
    fun kill(why: String? = null) {
        killedFor = why
        process?.destroy()
    }

    /**
     * Stops the program (SIGTERM, then SIGKILL after 2 s), then its samples; it is not started
     * again. The program goes first: one that has stopped reading its stdin (hung, or waiting on
     * a child) would hold the feed's writer, and a feed stopped first would wait on it. Once the
     * program is gone, a write to it fails at once (EPIPE), and the feed stops.
     */
    @Synchronized
    fun stop() {
        stopped = true
        nextStart = 0L
        val p = process
        process = null
        if (p != null) {
            p.destroy()
            try {
                if (!p.waitFor(2, TimeUnit.SECONDS)) {
                    p.destroyForcibly()
                    p.waitFor(2, TimeUnit.SECONDS)
                }
            } catch (_: InterruptedException) {
                p.destroyForcibly()
                Thread.currentThread().interrupt()
            }
        }
        feed.stop()
    }
}
