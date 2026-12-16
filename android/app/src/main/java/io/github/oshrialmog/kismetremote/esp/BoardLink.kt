package io.github.oshrialmog.kismetremote.esp

import android.content.Context
import io.github.oshrialmog.kismetremote.AppLog
import io.github.oshrialmog.kismetremote.usb.CdcAcmPort
import io.github.oshrialmog.kismetremote.usb.DeviceKind
import io.github.oshrialmog.kismetremote.usb.UsbDevices
import java.io.IOException
import java.security.SecureRandom
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit

/**
 * Keeps one board capturing and passes every frame to [onPacket]. A port of board.py's BoardLink:
 * the same handshake (MODE, then CHANNELS and START with a fresh nonce), the same stream rules,
 * the same timings, and the same words in [onStatus]: "<name> capturing (<radio>)",
 * "<name>: lost sync (<why>)" (on V2X followed by "; " and [NO_ITS_MODE] when the board answers in
 * another link type), "<name>: <why>, reconnecting". kind is "opened", "capturing", "lost",
 * "error" or "info", or for the NGV detector "ngv" (an error, said once) and "ngv-stats".
 *
 * [ngv] is the NGV (802.11bd) detector of a V2X board (NgvMode; OFF on another radio). Not OFF,
 * START asks for it, and the board's answer is judged once capturing, as board.py judges it:
 * "<name> capturing (its, NGV detector on)"; an answer without the word is firmware without the
 * detector, and NO (or OFF) a refusal, each said once per link as an "ngv" status. The detector's
 * stats records are no packets: each stream's first one, and then one that changed at most every
 * [NgvStats.EVERY_MS], is an "ngv-stats" status.
 *
 * The board is the one with this [mac]: Android names a device by its place on the bus, which
 * changes when it is plugged in elsewhere or comes back after a reboot, and the MAC (the board's
 * USB serial number) does not. A board that is gone is waited for.
 */
class BoardLink(
    private val context: Context,
    val mac: String,
    val radio: Radio,
    channels: List<Int>,
    dwellMs: Int,
    private val name: String,
    private val onPacket: (PcapRecord) -> Unit,
    private val onStatus: (String, String) -> Unit,
    ngv: NgvMode = NgvMode.OFF,
    /**
     * HaLow only: the regulatory region sent to the board (REGION <code>) with every START, so the
     * board's channel numbers resolve in that region's plan; null (the other radios) sends no REGION.
     * "ALL" is the cross-region union, which the board sweeps when the channel field is "*".
     */
    private val region: String? = null,
    halowSpec: String? = null,
) : Thread("board-$mac") {

    /**
     * HaLow only: the exact CHANNELS field to send (e.g. "*" for the whole active region/union, or a
     * number list), overriding the one built from [channels]. null uses [channels]. Set by
     * [setChannelsRaw]; cleared by [setChannels]. Under [lock].
     */
    @Volatile private var halowSpec: String? = halowSpec

    /** The NGV detector START asks for: OFF but on V2X */
    val ngv: NgvMode = if (radio == Radio.ITS) ngv else NgvMode.OFF
    /** The NGV detector's answer in this stream's marker, "CAND" ...; null for none */
    @Volatile var ngvAnswer: String? = null
        private set
    /** The NGV detector's last counters (its stats records) */
    @Volatile var ngvStats: NgvStats? = null
        private set
    /** When (ms) and what the last stats status of this stream said; null for none yet. Capture loop only. */
    private var ngvStatsSaid: Pair<Long, String>? = null
    /** The NGV errors said on this link: "oldfw", "refused". Capture loop only. */
    private val ngvSaid = HashSet<String>()
    /** The clock the stats statuses go by, in ms (the tests give their own) */
    internal var clockMs: () -> Long = { System.nanoTime() / 1_000_000 }

    @Volatile var channels: List<Int> = channels.toList()
        private set
    @Volatile var dwellMs: Int = dwellMs
        private set
    @Volatile var packets = 0L
        private set
    @Volatile var syncLosses = 0L
        private set
    @Volatile var synced = false
        private set
    @Volatile var capturing = false
        private set
    @Volatile var lastStatus: String? = null
        private set
    /**
     * The link type the board last answered START in instead of the radio's, until it answers in
     * the radio's or is gone: what a board whose firmware lacks the radio does. null otherwise.
     */
    @Volatile var answeredIn: Int? = null
        private set

    /** Set after the first attempt to open the board, with [openError] if it failed. */
    val firstAttempt = CountDownLatch(1)
    @Volatile var openError: Exception? = null
        private set

    @Volatile private var port: CdcAcmPort? = null
    private val lock = Object()  // one writer at a time: the capture loop and whoever retunes
    @Volatile private var stopping = false
    /**
     * The channels the board was last told on the port open now, by a START or by a CHANNELS
     * since. null before the first, and again after a MODE, a lost sync or a port that is gone,
     * any of which may mean a board that rebooted onto other channels. Under [lock].
     */
    private var told: List<Int>? = null

    init { isDaemon = true }

    // --- called from other threads ---

    fun setChannels(list: List<Int>) {
        require(list.isNotEmpty() && list.all { Channels.isValid(it, radio) }) { "channel list not valid for this radio" }
        synchronized(lock) {
            channels = list.toList()
            halowSpec = null  // explicit numbers now, not a raw spec like "*"
            // V2X: the channels the board is on already are not sent again. Kismet hops a source
            // through the one channel it offers as through many, five times a second by default,
            // and the firmware can retune its radio for every CHANNELS, time in which it may hear
            // nothing (chancontrol_callback in the C helper, _tune in remote.py). The board is
            // told its channels with every START all the same.
            if (radio == Radio.ITS && told == channels) return
            told = if (writeLocked("CHANNELS ${Channels.formatSpec(list, radio)}\n")) channels else null
        }
    }

    /**
     * HaLow only: send a raw CHANNELS field (e.g. "*" = every channel of the active region/union)
     * and keep sending it with each START. The number list a channel spec cannot name — the
     * cross-region union, whose numbers collide — is addressed this way (the board sweeps it all).
     */
    fun setChannelsRaw(spec: String) {
        synchronized(lock) {
            halowSpec = spec
            told = null
            writeLocked("CHANNELS $spec\n")
        }
    }

    fun setDwell(ms: Int) {
        require(ms in MIN_DWELL_MS..MAX_DWELL_MS) { "dwell must be between $MIN_DWELL_MS and $MAX_DWELL_MS ms" }
        synchronized(lock) {
            dwellMs = ms
            writeLocked("DWELL $ms\n")
        }
    }

    fun shutdown() {
        stopping = true
        interrupt()
    }

    /** Best effort: a port that is gone is noticed and reopened by the capture loop. True when written. */
    private fun writeLocked(text: String): Boolean {
        val p = port ?: return false  // sent with the next START
        return try {
            p.write(text.toByteArray(Charsets.US_ASCII))
            true
        } catch (_: IOException) {
            false
        }
    }

    // --- the capture loop ---

    private fun sendMode(p: CdcAcmPort) {
        // MODE goes on its own, and first: it decides the link type. A board already on this radio
        // ignores it; another reboots and hears nothing for about half a second.
        synchronized(lock) {
            told = null
            p.write("MODE ${radio.modeCommand}\n".toByteArray(Charsets.US_ASCII))
        }
        AppLog.d("$name: -> MODE ${radio.modeCommand}")
    }

    private fun sendStart(p: CdcAcmPort): String {
        val nonce = ByteArray(4).also { random.nextBytes(it) }.joinToString("") { "%02x".format(it) }
        synchronized(lock) {
            val list = channels
            val cmd = startCommand(list, radio, dwellMs, System.currentTimeMillis() * 1000, nonce, ngv, region, halowSpec)
            told = null
            p.write(cmd.toByteArray(Charsets.US_ASCII))
            told = list
        }
        AppLog.d("$name: -> START, nonce $nonce${ngv.startWord}, after $bytesIn bytes in")
        return nonce
    }

    /** Bytes read since the port was opened, for the debug log. */
    @Volatile private var bytesIn = 0L

    /** What a marker in the stream says, for the debug log while not synced. */
    private fun traceMarkers(data: ByteArray) {
        if (!AppLog.debug) return
        val text = String(data, Charsets.ISO_8859_1)
        if (bytesIn < 4096) {
            AppLog.d("$name: <- ${data.size} bytes: " + text.take(96).map { c -> if (c.code in 0x20..0x7e) c else '.' }.joinToString("") +
                " | " + data.take(24).joinToString(" ") { "%02x".format(it) })
        }
        var i = text.indexOf("<<START>>")
        while (i >= 0) {
            val line = text.substring(i, minOf(text.length, i + 30)).substringBefore('\n')
            AppLog.d("$name: <- marker '$line'")
            i = text.indexOf("<<START>>", i + 1)
        }
    }

    override fun run() {
        val scanner = MarkerScanner()
        val framer = PcapFramer(radio.linktype)
        val buf = ByteArray(CdcAcmPort.MAX_TRANSFER)
        // nonce: of the last START; null until one has gone out on this port, and no marker is ours then
        var nonce: String? = null
        var lastStart: Long? = null  // null: none sent since the last answer, so one goes out at once
        var lastByte = now()
        var modeSent: Long? = null
        var lastPresenceCheck = now()
        while (!stopping) {
            var n: Int
            try {
                if (port == null) {
                    val p = try {
                        open()
                    } catch (e: Exception) {
                        if (firstAttempt.count > 0) openError = e
                        throw e
                    } finally {
                        firstAttempt.countDown()
                    }
                    synchronized(lock) {
                        port = p
                        told = null
                    }
                    status("$name: ${p.device.deviceName} opened", "opened")
                    nonce = null; lastStart = null; modeSent = null; lastByte = now(); bytesIn = 0
                }
                n = port!!.read(buf, READ_TIMEOUT_MS)
                if (n == 0 && now() - lastPresenceCheck > PRESENCE_CHECK_NS) {
                    // A read that gets nothing says nothing either way: ask whether the board is still there
                    lastPresenceCheck = now()
                    if (!UsbDevices.isAttached(context, port!!.device)) throw IOException("the board is gone from USB")
                }
            } catch (e: Exception) {
                if (stopping) break
                disconnected(e, scanner, framer)
                continue
            }

            if (n > 0) {
                lastByte = now()
                bytesIn += n
                if (!synced) traceMarkers(buf.copyOf(n))
                if (consume(buf.copyOf(n), scanner, framer, nonce)) {
                    lastStart = null; modeSent = null  // only a fresh START brings a marker with our nonce
                }
            }

            if (capturing) {
                // The board sends its stream in 64-byte USB packets, and a read ends at the first
                // short one, so reading as fast as possible means a read for every few hundred bytes.
                // A pause after a small read lets the board's 32 KiB transmit buffer gather more for
                // the next: far fewer reads for the same bytes, a few ms of latency, nothing lost.
                if (n in 1 until SMALL_READ) {
                    try {
                        sleep(SMALL_READ_PAUSE_MS)
                    } catch (_: InterruptedException) {
                    }
                }
                continue
            }
            val t = now()
            try {
                val p = port ?: continue
                val ms = modeSent
                if (ms != null) {
                    if (t - ms >= MODE_SETTLE_NS) {
                        modeSent = null
                        nonce = sendStart(p)
                    }
                } else if (lastStart.let { it == null || t - it > START_RETRY_NS }) {
                    lastStart = t
                    if (framer.rightLinktype == true) {
                        // the board is on our radio already: a resync need not wait for a MODE it would ignore
                        nonce = sendStart(p)
                    } else {
                        sendMode(p)
                        modeSent = t
                    }
                }
                if (t - lastByte > STALL_TIMEOUT_NS) throw IOException("no answer")
            } catch (e: Exception) {
                if (stopping) break
                disconnected(e, scanner, framer)
            }
        }
        synchronized(lock) {
            port?.close()
            port = null
        }
    }

    private fun open(): CdcAcmPort {
        val device = UsbDevices.find(context, DeviceKind.ESP, mac)
            ?: throw IOException("board $mac is not plugged in (waiting for it)")
        if (!UsbDevices.manager(context).hasPermission(device)) {
            if (!UsbDevices.requestPermission(context, device, 60)) {
                throw IOException("no permission to use board $mac (allow it in the dialog, or tick \"always\")")
            }
        }
        return CdcAcmPort.open(context, device)
    }

    /** Find our marker, then pass on whole records. True when sync was lost on the way. */
    private fun consume(input: ByteArray, scanner: MarkerScanner, framer: PcapFramer, nonce: String?): Boolean {
        var data = input
        var lost = false
        while (true) {
            if (!synced) {
                if (nonce == null) return lost  // nothing asked on this port yet: no marker can be the answer
                data = scanner.feed(data, nonce) ?: return lost
                synced = true
                ngvAnswer = scanner.ngvAnswer
                ngvStatsSaid = null
            }
            val records = framer.feed(data)
            if (!capturing && !framer.needGlobalHeader) {
                // Only now, not at the marker: a board whose firmware lacks this radio answers START
                // too, with a header in another link type
                capturing = true
                answeredIn = null
                capturingStatus()
            }
            for (r in records) {
                if (radio == Radio.ITS) {
                    val stats = NgvStats.parse(r.payload)
                    if (stats != null) {
                        ngvStatsStatus(stats)
                        continue
                    }
                }
                packets++
                onPacket(r)
            }
            val why = framer.syncLost ?: return lost
            syncLosses++
            synchronized(lock) { told = null }  // a board that rebooted lost its channels with the stream
            framer.lostLinktype?.let { answeredIn = it }
            status("$name: ${lostSync(radio, why, framer.lostLinktype)}", "lost")
            synced = false
            capturing = false
            lost = true
            data = framer.resync()
        }
    }

    /** "<name> capturing (<radio>)", and the NGV detector's answer judged: board.py's _capturing_status() */
    private fun capturingStatus() {
        val mode = radio.kismetMode
        val answer = ngvAnswer
        if (ngv == NgvMode.OFF) {
            status("$name capturing ($mode)", "capturing")
            return
        }
        if (answer == "CAND" || answer == "ALL") {
            status("$name capturing ($mode, NGV detector ${if (answer == "ALL") "all" else "on"})", "capturing")
            return
        }
        status("$name capturing ($mode)", "capturing")
        if (answer == null) {
            if (ngvSaid.add("oldfw")) {
                onStatus(
                    "$name: the board's firmware has no NGV (802.11bd) detector, so ngv=${ngv.key} does nothing: " +
                        "flash the current sniffer firmware",
                    "ngv",
                )
            }
        } else if (ngvSaid.add("refused")) {
            // on its V2X radio, since this runs only once the stream has that link type
            onStatus(
                "$name: the board refused the NGV detector (NGV=${if (answer == "OFF") "OFF" else "NO"}) although it is on " +
                    "its ITS-G5 radio: see its UART0 log, or flash the current sniffer firmware",
                "ngv",
            )
        }
    }

    /** A stats record: said when it is the stream's first, or changed and [NgvStats.EVERY_MS] after the last said */
    private fun ngvStatsStatus(stats: NgvStats) {
        ngvStats = stats
        val text = stats.text(name)
        val now = clockMs()
        val said = ngvStatsSaid
        if (said == null || (text != said.second && now - said.first >= NgvStats.EVERY_MS)) {
            ngvStatsSaid = now to text
            onStatus(text, "ngv-stats")
        }
    }

    private fun disconnected(error: Exception, scanner: MarkerScanner, framer: PcapFramer) {
        val p: CdcAcmPort?
        synchronized(lock) {
            p = port
            port = null
            told = null
        }
        if (p != null) {
            p.close()
            synced = false
            capturing = false
            framer.resync()
            scanner.buf.clear()
            status("$name: ${error.message ?: error.javaClass.simpleName}, reconnecting", "error")
        } else {
            status("$name: ${error.message ?: error.javaClass.simpleName}", "error")
        }
        framer.rightLinktype = null  // what comes back may have rebooted into anything
        answeredIn = null
        try {
            sleep(1000)
        } catch (_: InterruptedException) {
        }
    }

    /** Passes a status on when it changes, not once a second while a board stays unplugged. */
    private fun status(text: String, kind: String) {
        if (text != lastStatus) {
            lastStatus = text
            onStatus(text, kind)
        }
    }

    fun awaitFirstAttempt(ms: Long) = firstAttempt.await(ms, TimeUnit.MILLISECONDS)

    companion object {
        const val MIN_DWELL_MS = 20
        const val MAX_DWELL_MS = 60000
        private const val READ_TIMEOUT_MS = 100
        private const val SMALL_READ = 2048
        private const val SMALL_READ_PAUSE_MS = 8L
        private val START_RETRY_NS = TimeUnit.MILLISECONDS.toNanos(2000)
        private val STALL_TIMEOUT_NS = TimeUnit.MILLISECONDS.toNanos(6000)
        private val MODE_SETTLE_NS = TimeUnit.MILLISECONDS.toNanos(800)
        private val PRESENCE_CHECK_NS = TimeUnit.MILLISECONDS.toNanos(1000)
        private val random = SecureRandom()
        private fun now() = System.nanoTime()

        /**
         * What a board that answers MODE ITS in another link type lacks: firmware from before the
         * V2X mode ignores the word, and an ESP32-S3, which has no 5 GHz radio, refuses it; both go
         * on with the radio they are on. For the board's card and for Kismet.
         */
        const val NO_ITS_MODE =
            "its firmware has no V2X (ITS-G5) mode: flash the current sniffer firmware, on an ESP32-C5 (an ESP32-S3 has no 5 GHz radio)"

        /**
         * The lost sync status after the name: "lost sync (<why>)", why in the stream's words, and
         * on V2X, after the brackets, what a header in another link type means, as the C helper
         * and board.py say it. On the other radios such a header is a board still on another radio
         * as often as one whose firmware lacks this one, so nothing is added there.
         */
        fun lostSync(radio: Radio, why: String, otherLinktype: Int?): String =
            "lost sync ($why)" + if (radio == Radio.ITS && otherLinktype != null) "; $NO_ITS_MODE" else ""

        /**
         * What the board is sent to start a stream, in one write: its channels, its dwell, and
         * START with this machine's time in microseconds and the nonce, then on V2X the NGV
         * detector's word, " NGV=CAND" or " NGV=ALL" ([NgvMode.startWord]; nothing when OFF, and
         * nothing on another radio whatever [ngv] is). Byte for byte what board.py's _send_start()
         * writes.
         */
        fun startCommand(
            channels: List<Int>,
            radio: Radio,
            dwellMs: Int,
            timeUs: Long,
            nonce: String,
            ngv: NgvMode,
            region: String? = null,
            halowSpec: String? = null,
        ): String {
            val channelField = if (radio == Radio.HALOW && halowSpec != null) halowSpec else Channels.formatSpec(channels, radio)
            // HaLow: REGION first, so the board switches its regulatory plan before the channel
            // numbers are resolved against it. Both are no-ops on the board when unchanged, so
            // re-sending them with every START (as a resync does) costs nothing.
            return (if (region != null) "REGION $region\n" else "") +
                "CHANNELS $channelField\n" +
                "DWELL $dwellMs\n" +
                "START $timeUs $nonce${NgvMode.forBoard(radio, ngv).startWord}\n"
        }
    }
}
