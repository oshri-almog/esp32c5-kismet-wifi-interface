package io.github.oshrialmog.kismetremote.source

import io.github.oshrialmog.kismetremote.rtl.IqReader
import io.github.oshrialmog.kismetremote.rtl.IqSource
import java.io.File
import java.io.FileInputStream
import java.io.FileNotFoundException
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream

/**
 * Where a decoder program's samples come from, as its stdin: the native I/Q writer
 * ([DongleFeed]), fed by a dongle or, in a debug build, by a recording played in its place
 * ([io.github.oshrialmog.kismetremote.rtl.IqReader.openFile]); or, in the PC tests, a recording
 * written straight to the program ([FileFeed]). [DecoderProcess] starts the program through the
 * feed, and tells it when the program has ended, before it starts the next.
 */
interface IqFeed : AutoCloseable {
    /** What the samples are, for the log and the card. */
    val description: String

    /** Starts the program with the samples on its stdin. */
    fun start(pb: ProcessBuilder): Process

    /** The program ended, or is being stopped: no more samples to it. */
    fun stop()

    /** Retunes, where it can (a dongle): false for a recording. */
    fun tune(hz: Long): Boolean = false

    /** Bytes of samples in, bytes to the program, bytes dropped, the last read error, bytes clipped, sum of squares. */
    fun stats(): LongArray

    override fun close() = stop()
}

/**
 * Plays a recording of 8-bit I/Q to [sink] on a thread of its own: at [bytesPerSecond] when
 * [paced] (as a dongle would deliver it, for the phone's CPU figures), or as fast as the sink takes
 * it; [loops] times, 0 for ever. Measures the samples as the native side measures a dongle's.
 * [onEnd] runs once it has stopped, whether by the end of the recording, a sink that failed, or
 * [stop]. A recording shorter than [MIN_RECORDING] (one dongle buffer) ends it at once, with
 * [error] set: a pass of a few bytes would otherwise open and read the file again for every few
 * bytes, for ever, on a core of its own and far below the sample rate. So does one that is cut
 * short, or goes away, while it plays.
 */
class FilePump(
    private val file: File,
    private val bytesPerSecond: Long,
    private val paced: Boolean = true,
    private val loops: Int = 0,
    private val sink: (ByteArray, Int) -> Unit,
    private val onEnd: () -> Unit = {},
) {
    @Volatile private var running = true
    private var thread: Thread? = null
    @Volatile var bytes = 0L; private set
    @Volatile var clipped = 0L; private set
    @Volatile var sumsq = 0L; private set
    /** How the pump ended, for the log: null while it runs or when it was stopped */
    @Volatile var error: String? = null; private set

    fun start(): FilePump {
        thread = Thread({ play() }, "iq-playback").apply {
            isDaemon = true
            start()
        }
        return this
    }

    private fun play() {
        // A twentieth of a second at a time, in whole I/Q pairs
        val chunk = (bytesPerSecond / 20).coerceIn(4096L, 1L shl 20).toInt() and 1.inv()
        val buf = ByteArray(chunk)
        val t0 = System.nanoTime()
        var sent = 0L
        var played = 0
        try {
            while (running && (loops == 0 || played < loops)) {
                var pass = 0L
                FileInputStream(file).use { input ->
                    while (running) {
                        val n = readFull(input, buf)
                        if (n <= 0) break
                        measure(buf, n)
                        sink(buf, n)
                        bytes += n
                        sent += n
                        pass += n
                        if (paced) {
                            val due = t0 + dueNanos(sent, bytesPerSecond)
                            val wait = due - System.nanoTime()
                            if (wait > 0) Thread.sleep(wait / 1_000_000, (wait % 1_000_000).toInt())
                        }
                    }
                }
                if (pass < MIN_RECORDING && running) {
                    error = tooShort(file.name, file.length())
                    break
                }
                played++
            }
        } catch (_: InterruptedException) {
        } catch (e: IOException) {
            if (running) error = e.message ?: e.javaClass.simpleName
        } finally {
            onEnd()
        }
    }

    private fun readFull(input: InputStream, buf: ByteArray): Int {
        var got = 0
        while (got < buf.size) {
            val n = input.read(buf, got, buf.size - got)
            if (n < 0) break
            got += n
        }
        return got and 1.inv()
    }

    private fun measure(buf: ByteArray, n: Int) {
        var c = 0L
        var s = 0L
        for (i in 0 until n) {
            val b = buf[i].toInt() and 0xFF
            if (b == 0 || b == 255) c++
            val v = b - 127
            s += v * v
        }
        clipped += c
        sumsq += s
    }

    /** Stops it; returns once its thread has ended (up to 2 s). */
    fun stop() {
        running = false
        thread?.let {
            it.interrupt()
            it.join(2000)
        }
        thread = null
    }

    fun stats(): LongArray = longArrayOf(bytes, bytes, 0, 0, clipped, sumsq)

    companion object {
        /**
         * The shortest recording a playback takes, in bytes: one dongle buffer (128 KiB, 27 ms at
         * 2.4 MS/s), as native/iqsrc.c's MIN_RECORDING.
         */
        const val MIN_RECORDING = 128 * 1024

        /** Why a recording of [bytes] cannot be played back */
        fun tooShort(name: String, bytes: Long): String =
            "the recording $name holds too few samples to play back ($bytes bytes; it needs $MIN_RECORDING)"

        /**
         * When [sent] bytes are due, in ns from the start, at [bytesPerSecond]: whole seconds and
         * the rest apart, as sent * 10^9 would overflow a Long after 9.2 GB (32 min at 4.8 MB/s),
         * and the pump would then never wait again.
         */
        fun dueNanos(sent: Long, bytesPerSecond: Long): Long =
            sent / bytesPerSecond * 1_000_000_000L + sent % bytesPerSecond * 1_000_000_000L / bytesPerSecond
    }
}

/**
 * A recording written straight to the program's stdin, for the PC tests: each start plays it
 * from its beginning, [loops] times (0: for ever, until the program stops). Not paced, it runs as
 * fast as the program reads. It does not behave like a dongle: its pipe blocks instead of
 * dropping, so it never loses samples nor counts any as dropped, and it has no ring, redirect or
 * retune. The app's own playback goes through the native I/Q writer instead, as a dongle does
 * ([DongleFeed] over [io.github.oshrialmog.kismetremote.rtl.IqReader.openFile]).
 */
class FileFeed(
    private val file: File,
    private val bytesPerSecond: Long,
    private val paced: Boolean = true,
    private val loops: Int = 0,
) : IqFeed {
    @Volatile private var pump: FilePump? = null
    private var total = LongArray(6)

    override val description: String
        get() = "the recording ${file.name}" + if (paced) "" else " (not paced)"

    override fun start(pb: ProcessBuilder): Process {
        stop()
        val p = pb.redirectInput(ProcessBuilder.Redirect.PIPE).start()
        val stdin: OutputStream = p.outputStream
        pump = FilePump(file, bytesPerSecond, paced, loops, { b, n -> stdin.write(b, 0, n) }) {
            try {
                stdin.close()  // the end of the recording: EOF, and the program ends by itself
            } catch (_: IOException) {
            }
        }.start()
        return p
    }

    @Synchronized
    override fun stop() {
        val p = pump ?: return
        p.stop()
        val s = p.stats()
        for (i in total.indices) total[i] += s[i]
        pump = null
    }

    @Synchronized
    override fun stats(): LongArray {
        val s = pump?.stats() ?: LongArray(6)
        return LongArray(6) { total[it] + s[it] }
    }
}

/**
 * A dongle's samples (the native I/Q writer, [IqReader]) as the program's stdin. The writer's
 * pipe is handed to the program through ProcessBuilder: its stdin redirected from
 * /proc/self/fd/<read end>, which the app opens and the program inherits. Should that not work on
 * some phone, the app writes the samples to the program itself (a pump), and says so once.
 *
 * Only the redirect's own failure, the app not being let open /proc/self/fd/<read end> (a
 * FileNotFoundException, before any fork), means the phone does not allow it, and switches to the
 * pump for good, if a plain pipe then works. Any other failure (the program missing, a fork or an
 * exec that failed for want of memory or processes, even once) is the program's: it is thrown,
 * and the next start tries the pipe again.
 *
 * [what] names the samples: "the dongle", or a recording the native side plays in its place.
 */
class DongleFeed(
    private val reader: IqSource,
    private val what: String = "the dongle",
    private val log: (String) -> Unit = {},
) : IqFeed {
    @Volatile private var pumping = false
    @Volatile private var pumpThread: Thread? = null
    @Volatile private var pumpRunning = false

    /** The app passes the samples on itself, from now on: this phone does not allow the redirect */
    val pumped: Boolean get() = pumping

    override val description: String
        get() = if (pumping) "$what (through the app)" else what

    override fun start(pb: ProcessBuilder): Process {
        stop()
        if (!pumping) {
            val fd = reader.newPipe()
            if (fd < 0) {
                // No pipe now (out of descriptors?): through the app this time, the pipe next time
                log("no pipe for the decoder this time; the app passes the samples on itself")
                return startPumped(pb)
            }
            val redirectFailed: IOException = try {
                return pb.redirectInput(ProcessBuilder.Redirect.from(File("/proc/self/fd/$fd"))).start()
            } catch (e: IOException) {
                // ProcessBuilder wraps every failure in an IOException of its own: the redirect's
                // open is a FileNotFoundException in its causes, a fork's or an exec's is not
                if (!redirectRefused(e)) throw e
                e
            } finally {
                reader.closeFd(fd)  // the program has its own, or none
            }
            val p = try {
                startPumped(pb)
            } catch (e: IOException) {
                e.addSuppressed(redirectFailed)
                throw e  // not the redirect: the program cannot be started at all
            }
            pumping = true
            log("the dongle's pipe could not be handed to the decoder (${redirectFailed.message}); the app passes the samples on itself")
            return p
        }
        return startPumped(pb)
    }

    /** The program with a plain pipe as its stdin, which a thread of the app's fills from the dongle */
    private fun startPumped(pb: ProcessBuilder): Process {
        reader.detach()
        val p = pb.redirectInput(ProcessBuilder.Redirect.PIPE).start()
        val out = p.outputStream
        pumpRunning = true
        pumpThread = Thread({
            val buf = ByteArray(256 * 1024)
            try {
                while (pumpRunning) {
                    val n = reader.read(buf)
                    if (n < 0) break
                    if (n > 0) out.write(buf, 0, n)
                }
            } catch (_: IOException) {
                // the program ended
            } finally {
                try {
                    out.close()
                } catch (_: IOException) {
                }
            }
        }, "iq-pump").apply {
            isDaemon = true
            start()
        }
        return p
    }

    override fun stop() {
        pumpRunning = false
        pumpThread?.join(1000)
        pumpThread = null
        reader.detach()
    }

    override fun tune(hz: Long): Boolean = reader.tune(hz)

    override fun stats(): LongArray = reader.stats()

    override fun close() {
        stop()
        reader.close()
    }

    companion object {
        /** The start failed because /proc/self/fd/<n> could not be opened, not the program */
        fun redirectRefused(e: Throwable): Boolean = generateSequence(e) { it.cause }.take(8).any { it is FileNotFoundException }
    }
}
