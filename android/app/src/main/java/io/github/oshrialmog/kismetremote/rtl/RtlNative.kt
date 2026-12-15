package io.github.oshrialmog.kismetremote.rtl

import java.io.IOException

/**
 * The native rtl_tcp server (native/krnative.c): it opens an RTL-SDR dongle from the file
 * descriptor of a UsbDeviceConnection and serves its samples on 127.0.0.1, where rtl_433 takes
 * them with "-d rtl_tcp:127.0.0.1:<port>". Every app on the phone can reach 127.0.0.1, so each
 * start of rtl_433 gets a port of its own ([listen]), which takes one connection and closes.
 *
 * Every method holds the object's lock, so that none uses the native handle while [close] frees
 * it, from whichever threads they are called; after close they say so instead.
 */
class RtlNative private constructor(private var handle: Long) : AutoCloseable {
    /** The port of the last [listen]; 0 before one */
    val port: Int @Synchronized get() = nativePort(live())
    val tunerType: Int @Synchronized get() = nativeTunerType(live())
    val tunerName: String get() = tunerName(tunerType)

    private fun live(): Long = if (handle != 0L) handle else throw IOException("the dongle is closed")

    /**
     * A new port on 127.0.0.1 for the next start of rtl_433: it takes one connection and closes.
     * The last one's is closed, and a connection still served let go: it is not rtl_433's, which
     * has exited.
     */
    @Synchronized
    fun listen(): Int {
        val p = nativeListen(live())
        if (p <= 0) throw IOException(nativeLastError().ifEmpty { "cannot listen on 127.0.0.1" })
        return p
    }

    /**
     * Bytes of samples sent, clients served, whether one is connected now, the last read error,
     * bytes clipped, sum of squares, connections let go at a [listen], requests for the bias-T
     * refused; zeros once closed.
     */
    @Synchronized
    fun stats(): LongArray = if (handle == 0L) LongArray(8) else nativeStats(handle)

    @Synchronized
    override fun close() {
        val h = handle
        handle = 0
        if (h != 0L) nativeClose(h)
    }

    companion object {
        init {
            System.loadLibrary("krnative")
        }

        private val TUNERS = listOf("unknown", "E4000", "FC0012", "FC0013", "FC2580", "R820T", "R828D")
        fun tunerName(type: Int) = TUNERS.getOrElse(type) { "unknown" }

        /**
         * Opens the dongle; the descriptor stays the caller's, to close after [close]. [biasTee]:
         * a client may turn the bias-T on (rtl_433's -t biastee=1 in the dongle's options); else
         * the server refuses it, so that no other app reaching 127.0.0.1 can power the antenna port.
         */
        fun open(fd: Int, biasTee: Boolean): RtlNative {
            val h = nativeOpen(fd, biasTee)
            if (h == 0L) throw IOException(nativeLastError().ifEmpty { "cannot open the dongle" })
            return RtlNative(h)
        }

        @JvmStatic private external fun nativeOpen(fd: Int, biasTee: Boolean): Long
        @JvmStatic private external fun nativeListen(h: Long): Int
        @JvmStatic private external fun nativeLastError(): String
        @JvmStatic private external fun nativePort(h: Long): Int
        @JvmStatic private external fun nativeTunerType(h: Long): Int
        @JvmStatic private external fun nativeStats(h: Long): LongArray
        @JvmStatic private external fun nativeClose(h: Long)

        // native/adsb.c. Not internal: Kotlin would give them other names, which the library lacks.
        @JvmStatic external fun nativeOpenAdsb(fd: Int, gain: Int, ppm: Int): Long
        @JvmStatic external fun nativeAdsbOpenPlayback(): Long
        @JvmStatic external fun nativeAdsbFeed(h: Long, buf: ByteArray, len: Int)
        @JvmStatic external fun nativeAdsbLastError(): String
        @JvmStatic external fun nativeAdsbTunerType(h: Long): Int
        @JvmStatic external fun nativeAdsbPoll(h: Long): Array<String>?
        @JvmStatic external fun nativeAdsbStats(h: Long): LongArray
        @JvmStatic external fun nativeAdsbClose(h: Long)

        // native/uat.c
        @JvmStatic external fun nativeOpenUat(fd: Int, gain: Int, ppm: Int): Long
        @JvmStatic external fun nativeUatOpenPlayback(): Long
        @JvmStatic external fun nativeUatFeed(h: Long, buf: ByteArray, len: Int)
        @JvmStatic external fun nativeUatLastError(): String
        @JvmStatic external fun nativeUatTunerType(h: Long): Int
        @JvmStatic external fun nativeUatPoll(h: Long): Array<String>?
        @JvmStatic external fun nativeUatStats(h: Long): LongArray
        @JvmStatic external fun nativeUatClose(h: Long)

        // native/flarm.c
        @JvmStatic external fun nativeOpenFlarm(fd: Int, gain: Int, ppm: Int, centre: Long, channels: LongArray): Long
        @JvmStatic external fun nativeFlarmOpenPlayback(centre: Long, channels: LongArray): Long
        @JvmStatic external fun nativeFlarmFeed(h: Long, buf: ByteArray, len: Int)
        @JvmStatic external fun nativeFlarmLastError(): String
        @JvmStatic external fun nativeFlarmTunerType(h: Long): Int
        @JvmStatic external fun nativeFlarmPoll(h: Long): Array<String>?
        @JvmStatic external fun nativeFlarmStats(h: Long): LongArray
        @JvmStatic external fun nativeFlarmClose(h: Long)

        // native/iqsrc.c
        @JvmStatic external fun nativeIqOpen(fd: Int, freq: Long, rate: Int, gain: Int, ppm: Int, bias: Boolean): Long
        @JvmStatic external fun nativeIqOpenFile(path: String, rate: Int): Long
        @JvmStatic external fun nativeIqLastError(): String
        @JvmStatic external fun nativeIqTunerType(h: Long): Int
        @JvmStatic external fun nativeIqPipe(h: Long): Int
        @JvmStatic external fun nativeIqDetach(h: Long)
        @JvmStatic external fun nativeCloseFd(fd: Int)
        @JvmStatic external fun nativeIqRead(h: Long, buf: ByteArray): Int
        @JvmStatic external fun nativeIqTune(h: Long, freq: Long): Boolean
        @JvmStatic external fun nativeIqStats(h: Long): LongArray
        @JvmStatic external fun nativeIqClose(h: Long)
    }
}

/**
 * Something the app's native library decodes in the app's own process, fed by a dongle or, in a
 * debug build, by a recording ([feed]): ADS-B, UAT and the FLARM band. Each record as the native side made it.
 */
interface InProcessDecoder : AutoCloseable {
    val tunerName: String
    /** The records since the last poll, oldest first. */
    fun poll(): Array<String>
    /** Bytes of samples, records, records dropped, the last read error, bytes clipped, sum of squares (and more). */
    fun stats(): LongArray
    /** Recorded samples, in place of a dongle's: only on one opened for playback. */
    fun feed(buf: ByteArray, len: Int)
}

/**
 * Raw 8-bit I/Q for a decoder program ([io.github.oshrialmog.kismetremote.source.DongleFeed]):
 * [IqReader] on a dongle, or a stand-in in a test.
 */
interface IqSource : AutoCloseable {
    /** A new pipe for the next program: the read end's descriptor, -1 on failure. */
    fun newPipe(): Int

    /** Closes a descriptor of the app's: the read end, once the program has its own. */
    fun closeFd(fd: Int)

    /** No pipe from now on: the program ended, or the app takes the samples itself. */
    fun detach()

    /** Samples into buf: the byte count, 0 when none came within 200 ms, -1 once closed. */
    fun read(buf: ByteArray): Int

    /** Retunes the dongle; false if it did not take the frequency. */
    fun tune(hz: Long): Boolean

    /**
     * Bytes from the dongle, bytes to the program, bytes dropped (the program fell behind), the
     * last read error, bytes clipped, sum of squares, retunes, bytes discarded (retunes, restarts).
     */
    fun stats(): LongArray
}

/**
 * The dongle as raw 8-bit I/Q for a decoder that runs as a program of its own (native/iqsrc.c):
 * read into a ring, and written into a pipe that is the program's stdin ([newPipe]), or, where
 * that cannot be handed over, taken by the app ([read]) and written to the program itself. In a
 * debug build a recording can stand in for the dongle ([openFile]): the native side plays it into
 * the same ring at the sample rate, so the program gets it as it would a dongle's samples.
 *
 * Calls may come from several threads at once (the native side has its own locks); only [close]
 * waits for them all, which none blocks for more than 200 ms.
 */
class IqReader private constructor(private var handle: Long) : IqSource {
    private val lock = java.util.concurrent.locks.ReentrantReadWriteLock()

    private inline fun <T> live(closed: T, f: (Long) -> T): T {
        lock.readLock().lock()
        try {
            return if (handle == 0L) closed else f(handle)
        } finally {
            lock.readLock().unlock()
        }
    }

    val tunerName: String get() = live("closed") { RtlNative.tunerName(RtlNative.nativeIqTunerType(it)) }

    override fun newPipe(): Int = live(-1) { RtlNative.nativeIqPipe(it) }

    override fun closeFd(fd: Int) = RtlNative.nativeCloseFd(fd)

    override fun detach() = live(Unit) { RtlNative.nativeIqDetach(it) }

    override fun read(buf: ByteArray): Int = live(-1) { RtlNative.nativeIqRead(it, buf) }

    /** Retunes the dongle; what it still delivers of the old frequency is discarded. */
    override fun tune(hz: Long): Boolean = live(false) { RtlNative.nativeIqTune(it, hz) }

    override fun stats(): LongArray = live(LongArray(8)) { RtlNative.nativeIqStats(it) }

    override fun close() {
        lock.writeLock().lock()
        try {
            val h = handle
            handle = 0
            if (h != 0L) RtlNative.nativeIqClose(h)
        } finally {
            lock.writeLock().unlock()
        }
    }

    companion object {
        /** gainTenths: the tuner gain in tenths of a dB, or [AdsbReceiver.AUTO_GAIN]. */
        fun open(fd: Int, freqHz: Long, rate: Int, gainTenths: Int, ppm: Int, biasTee: Boolean): IqReader {
            val h = RtlNative.nativeIqOpen(fd, freqHz, rate, gainTenths, ppm, biasTee)
            if (h == 0L) throw IOException(RtlNative.nativeIqLastError().ifEmpty { "cannot open the dongle" })
            return IqReader(h)
        }

        /**
         * A recording of 8-bit I/Q at [rate] S/s in place of a dongle (a debug build's playback),
         * looped until closed: through the same ring, pipe and drop counts as a dongle's. It cannot
         * be retuned. IOException if it cannot be read, or holds fewer than
         * [io.github.oshrialmog.kismetremote.source.FilePump.MIN_RECORDING] bytes (one dongle buffer).
         */
        fun openFile(path: String, rate: Int): IqReader {
            val h = RtlNative.nativeIqOpenFile(path, rate)
            if (h == 0L) throw IOException(RtlNative.nativeIqLastError().ifEmpty { "cannot play back $path" })
            return IqReader(h)
        }
    }
}

/**
 * A dongle on 978 MHz with the native UAT decoder (native/uat.c: dump978's demodulator and
 * decoder): one "uat978" JSON record a downlink frame. Locked as [RtlNative] is.
 */
class UatReceiver private constructor(private var handle: Long) : InProcessDecoder {
    override val tunerName: String
        @Synchronized get() = if (handle == 0L) "closed" else RtlNative.tunerName(RtlNative.nativeUatTunerType(handle))

    @Synchronized
    override fun poll(): Array<String> = if (handle == 0L) emptyArray() else RtlNative.nativeUatPoll(handle) ?: emptyArray()

    /** Bytes of samples, records, records dropped, the last read error, bytes clipped, sum of squares, uplink frames dropped. */
    @Synchronized
    override fun stats(): LongArray = if (handle == 0L) LongArray(7) else RtlNative.nativeUatStats(handle)

    @Synchronized
    override fun feed(buf: ByteArray, len: Int) {
        if (handle != 0L) RtlNative.nativeUatFeed(handle, buf, len)
    }

    @Synchronized
    override fun close() {
        val h = handle
        handle = 0
        if (h != 0L) RtlNative.nativeUatClose(h)
    }

    companion object {
        const val RATE = 2_083_334

        fun open(fd: Int, gainTenths: Int = AdsbReceiver.AUTO_GAIN, ppm: Int = 0): UatReceiver {
            val h = RtlNative.nativeOpenUat(fd, gainTenths, ppm)
            if (h == 0L) throw IOException(RtlNative.nativeUatLastError().ifEmpty { "cannot open the dongle" })
            return UatReceiver(h)
        }

        /** No dongle: [feed] gives the samples (a debug build's playback). */
        fun openPlayback(): UatReceiver {
            val h = RtlNative.nativeUatOpenPlayback()
            if (h == 0L) throw IOException(RtlNative.nativeUatLastError().ifEmpty { "cannot start the UAT decoder" })
            return UatReceiver(h)
        }
    }
}

/**
 * A dongle in the FLARM band with the native decoder (native/flarm.c): ADS-L (M-band and O-band
 * LDR), OGNTP and the FLARM clear header, on up to four channels within 800 kHz of [centre]. One
 * JSON record a packet, its "protocol" "adsl", "ogn" or "flarm"; what may not be sent (NoTrack,
 * encrypted, FLARM positions) never leaves the native side. Locked as [RtlNative] is.
 */
class FlarmReceiver private constructor(private var handle: Long) : InProcessDecoder {
    override val tunerName: String
        @Synchronized get() = if (handle == 0L) "closed" else RtlNative.tunerName(RtlNative.nativeFlarmTunerType(handle))

    @Synchronized
    override fun poll(): Array<String> = if (handle == 0L) emptyArray() else RtlNative.nativeFlarmPoll(handle) ?: emptyArray()

    /**
     * Bytes of samples, records, records dropped, the last read error, bytes clipped, sum of
     * squares, packets withheld (privacy), OGN packets left unverified (no LDPC in the app), CRC failures.
     */
    @Synchronized
    override fun stats(): LongArray = if (handle == 0L) LongArray(STATS) else RtlNative.nativeFlarmStats(handle)

    @Synchronized
    override fun feed(buf: ByteArray, len: Int) {
        if (handle != 0L) RtlNative.nativeFlarmFeed(handle, buf, len)
    }

    @Synchronized
    override fun close() {
        val h = handle
        handle = 0
        if (h != 0L) RtlNative.nativeFlarmClose(h)
    }

    companion object {
        const val RATE = 2_000_000
        const val STATS = 9

        /** [centre] and [channels] in Hz, as [RtlPresets.flarmCentre] and [RtlPresets.flarmChannels] give them. */
        fun open(fd: Int, centre: Long, channels: LongArray, gainTenths: Int = AdsbReceiver.AUTO_GAIN, ppm: Int = 0): FlarmReceiver {
            val h = RtlNative.nativeOpenFlarm(fd, gainTenths, ppm, centre, channels)
            if (h == 0L) throw IOException(RtlNative.nativeFlarmLastError().ifEmpty { "cannot open the dongle" })
            return FlarmReceiver(h)
        }

        /** No dongle: [feed] gives the samples (a debug build's playback), recorded at [centre]. */
        fun openPlayback(centre: Long, channels: LongArray): FlarmReceiver {
            val h = RtlNative.nativeFlarmOpenPlayback(centre, channels)
            if (h == 0L) throw IOException(RtlNative.nativeFlarmLastError().ifEmpty { "cannot start the FLARM-band decoder" })
            return FlarmReceiver(h)
        }
    }
}

/**
 * A dongle on 1090 MHz with the native ADS-B demodulator (native/adsb.c, Kismet's rtladsb
 * helper's): Mode S frames whose CRC checks out, as "*<hex>;". Locked as [RtlNative] is.
 */
class AdsbReceiver private constructor(private var handle: Long) : InProcessDecoder {
    override val tunerName: String
        @Synchronized get() = if (handle == 0L) "closed" else RtlNative.tunerName(RtlNative.nativeAdsbTunerType(handle))

    /** The frames since the last poll, oldest first. */
    @Synchronized
    override fun poll(): Array<String> = if (handle == 0L) emptyArray() else RtlNative.nativeAdsbPoll(handle) ?: emptyArray()

    /** Bytes of samples, frames decoded, frames dropped, the last read error, bytes clipped, sum of squares. */
    @Synchronized
    override fun stats(): LongArray = if (handle == 0L) LongArray(6) else RtlNative.nativeAdsbStats(handle)

    @Synchronized
    override fun feed(buf: ByteArray, len: Int) {
        if (handle != 0L) RtlNative.nativeAdsbFeed(handle, buf, len)
    }

    @Synchronized
    override fun close() {
        val h = handle
        handle = 0
        if (h != 0L) RtlNative.nativeAdsbClose(h)
    }

    companion object {
        const val AUTO_GAIN = -100
        const val RATE = 2_000_000

        /** gainTenths: the tuner gain in tenths of a dB, or [AUTO_GAIN]. */
        fun open(fd: Int, gainTenths: Int = AUTO_GAIN, ppm: Int = 0): AdsbReceiver {
            val h = RtlNative.nativeOpenAdsb(fd, gainTenths, ppm)
            if (h == 0L) throw IOException(RtlNative.nativeAdsbLastError().ifEmpty { "cannot open the dongle" })
            return AdsbReceiver(h)
        }

        /** No dongle: [feed] gives the samples (a debug build's playback). */
        fun openPlayback(): AdsbReceiver {
            val h = RtlNative.nativeAdsbOpenPlayback()
            if (h == 0L) throw IOException(RtlNative.nativeAdsbLastError().ifEmpty { "cannot start the ADS-B demodulator" })
            return AdsbReceiver(h)
        }
    }
}
