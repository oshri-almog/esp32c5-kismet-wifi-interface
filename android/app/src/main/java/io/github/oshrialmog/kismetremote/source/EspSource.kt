package io.github.oshrialmog.kismetremote.source

import android.content.Context
import io.github.oshrialmog.kismetremote.AppLog
import io.github.oshrialmog.kismetremote.BuildConfig
import io.github.oshrialmog.kismetremote.EspConfig
import io.github.oshrialmog.kismetremote.esp.BoardLink
import io.github.oshrialmog.kismetremote.esp.Channels
import io.github.oshrialmog.kismetremote.esp.HalowRegion
import io.github.oshrialmog.kismetremote.esp.HalowRegions
import io.github.oshrialmog.kismetremote.esp.NgvMode
import io.github.oshrialmog.kismetremote.esp.PcapRecord
import io.github.oshrialmog.kismetremote.esp.Radio
import io.github.oshrialmog.kismetremote.esp.Records
import io.github.oshrialmog.kismetremote.gps.PhoneGps
import io.github.oshrialmog.kismetremote.kismet.KismetSession
import io.github.oshrialmog.kismetremote.kismet.KismetV3
import io.github.oshrialmog.kismetremote.kismet.SourceProtocol
import kotlin.math.max

/**
 * One ESP32 board on one radio, as an esp32c5 source of a remote Kismet. A port of the Python
 * helper's Connection (remote.py), with the same answers to Kismet and the same messages, and the
 * same uuid for the same board and radio (E5C5000M-0000-0000-0000-<MAC>), so a board moved from a
 * Pi to the phone is the source Kismet already knows.
 *
 * [knownS3]: the flasher found the board to be an ESP32-S3, which has no V2X: its START never asks
 * for the NGV detector.
 */
class EspSource(
    private val context: Context,
    val mac: String,
    config: EspConfig,
    nodeName: String,
    private val useGps: Boolean,
    knownS3: Boolean = false,
) : SourceProtocol {
    val radio: Radio = config.radio
    /** The NGV (802.11bd) detector the board's START asks for: the board's setting on V2X, else OFF */
    val ngv: NgvMode = NgvMode.forBoard(radio, config.ngv, knownS3)
    /** HaLow only: the regulatory region whose plan the channel numbers belong to (null otherwise). */
    private val halowRegion: HalowRegion? = if (radio == Radio.HALOW) config.region else null
    /** HaLow "All regions": the board sweeps the cross-region union (sent as CHANNELS *). */
    private val halowAll: Boolean = halowRegion == HalowRegion.ALL
    private val macHex = mac.replace(":", "").uppercase()
    val id = "esp:$mac"
    val name: String = config.name.ifBlank { "$nodeName-${macHex.takeLast(4).lowercase()}" }
    /** The channels the board's channel field names, which Kismet is to hop; none: those of [channels] */
    private val namedChannels: List<Int> = when {
        // HaLow "All regions": the whole cross-region union, advertised to Kismet by number (the
        // board itself sweeps it via CHANNELS *, since union numbers collide across regions).
        radio == Radio.HALOW && halowAll -> HalowRegions.numbers(HalowRegion.ALL).distinct()
        // HaLow self-hops a set natively; with nothing configured it defaults to the region's
        // 8 MHz channels (US 12/28/44 and the like), the chosen default scan.
        radio == Radio.HALOW -> config.channels.trim().let {
            if (it.isEmpty()) HalowRegions.defaultNumbers(config.region) else Channels.parseSpec(it, radio)
        }
        // Bluetooth LE has nothing to hop (its card has no channel field): a list left from
        // another radio is no reason to refuse it
        config.channels.trim().isEmpty() || radio == Radio.BTLE -> emptyList()
        else -> Channels.parseSpec(config.channels.trim(), radio)
    }
    /** The same, written out: Kismet's channels= knows no ranges like 1-13 */
    private val channelList: String = namedChannels.joinToString(",")

    override val sourceType = "esp32c5"
    override val uuid = "E5C5000${radio.uuidDigit}-0000-0000-0000-$macHex"
    override val definition: String = buildString {
        append("esp32c5${radio.nameWord}-$macHex:name=$name,mode=${radio.kismetMode}")
        // A list in double quotes, or Kismet keeps only its first item
        if (channelList.isNotEmpty()) append(",channels=\"$channelList\"")
        // The helpers' option, for Kismet's list of sources: the app itself sends it with START
        if (ngv != NgvMode.OFF) append(",ngv=${ngv.key}")
    }

    // The channels advertised to Kismet (its hop/lock list): for HaLow the active region's channel
    // numbers (the union's for "All regions"); for the other radios every channel of the radio.
    private val channels: List<String> = when {
        radio == Radio.HALOW ->
            HalowRegions.numbers(if (halowAll) HalowRegion.ALL else config.region).distinct().map { it.toString() }
        else -> Channels.offered(radio, namedChannels).map { it.toString() }
    }
    private val hardware = "Espressif USB-Serial-JTAG ($mac)"

    @Volatile private var link: BoardLink? = null
    @Volatile private var hopper: Hopper? = null
    @Volatile private var channel: String? = null
    private var hopSettings = HopSettings()
    @Volatile private var unsyncedSince: Long? = null
    @Volatile private var session: KismetSession? = null
    /**
     * Held while the board or a hopper is started or stopped, so that a request from Kismet and
     * the end of the connection or of the source never cross. Never taken by the board's or the
     * hopper's own threads (tune, onPacket, onStatus), which stopBoard waits for.
     */
    private val life = Object()
    /** The source has ended (shutdown): no OPENREQ or hop list starts anything any more */
    @Volatile private var dead = false
    private var malformed = 0
    private var droppedBtle = 0
    private var btleFixups = 0
    private var state: String? = null
    private val errors = HashMap<String, LongArray>()  // text -> [when last told, times since]

    private data class HopSettings(var rate: Double = 0.0, var shuffle: Boolean = false, var skip: Int = Hopper.HOP_SHUFFLE_SPACING, var offset: Int = 0)

    init {
        CaptureState.put(SourceStatus(id, "$name · ${radio.label} · $mac", owner = this))
    }

    /** Changes this source's card, not one a newer source for the same board has put since */
    private fun status(f: (SourceStatus) -> SourceStatus) = CaptureState.edit(id, this, f)

    // --- requests from Kismet ---

    override fun onOpen(session: KismetSession, seqno: Long, definition: String) {
        // Under [life], and only while this connection and this source are still wanted: an
        // OPENREQ that comes as the board is switched off must not open it again after onClosed
        // or shutdown() has let it go
        val l = synchronized(life) {
            if (session.isClosed || dead) {
                null
            } else {
                this.session = session
                stopBoard()  // a second OPENREQ replaces the first
                // HaLow self-hops a channel set in firmware; start it on its default set (8 MHz
                // 12/28/44 unless the config names others) rather than a single pinned channel.
                val startChannels = if (radio == Radio.HALOW) namedChannels else listOf(radio.initialChannel)
                val startDwell = if (radio == Radio.HALOW) Channels.DEFAULT_HALOW_DWELL_MS else 250
                channel = when {
                    radio == Radio.HALOW && halowAll -> "all regions (${startChannels.size} channels)"
                    radio == Radio.HALOW && startChannels.size > 1 -> "hopping ${startChannels.size} channels"
                    else -> (startChannels.firstOrNull() ?: radio.initialChannel).toString()
                }
                // HaLow: the board gets REGION <code> and, for "All regions", a CHANNELS * sweep of
                // the whole union (its numbers collide, so they cannot be listed).
                BoardLink(
                    context, mac, radio, startChannels, startDwell, name, ::onPacket, ::onStatus, ngv,
                    halowRegion?.code, if (halowAll) "*" else null,
                ).also {
                    link = it
                    it.start()
                }
            }
        } ?: return
        AppLog.i("$name: opening board $mac for ${radio.kismetMode}" + if (ngv != NgvMode.OFF) ", NGV detector ${ngv.key}" else "")
        // The answer says whether the board could be opened, as the C helper's open callback does
        l.awaitFirstAttempt(FIRST_OPEN_WAIT_MS)
        l.openError?.let { e ->
            val error = e.message ?: e.javaClass.simpleName
            synchronized(life) { if (link === l) stopBoard() }
            session.send(KismetV3.openreport(seqno, false, error, 0, VERSION))
            session.close("could not open $mac: $error")
            return
        }
        unsyncedSince = System.nanoTime()
        status { it.copy(kismet = "open in Kismet", channel = channel ?: "") }
        // HaLow hops its set in firmware: report a hop block over the default set (so Kismet starts
        // hopping those, not the full advertised list) and no single locked channel. Other radios
        // report their current channel and let Kismet hop the advertised list as before.
        val halowHop = if (radio == Radio.HALOW && namedChannels.isNotEmpty())
            KismetV3.Hop(namedChannels.map { it.toString() }, 1000.0 / Channels.DEFAULT_HALOW_DWELL_MS, false, 0, 0)
        else null
        session.send(
            KismetV3.openreport(
                seqno, true, "", radio.kismetDlt, VERSION, uuid, "usb:$mac", hardware,
                channel = if (halowHop != null) null else channel, channels = channels, hop = halowHop,
            ),
        )
    }

    override fun onProbe(session: KismetSession, seqno: Long, definition: String) {
        session.send(KismetV3.probereport(seqno, true, "", "usb:$mac", hardware, radio.initialChannel.toString(), channels))
    }

    override fun onConfigure(session: KismetSession, seqno: Long, request: KismetV3.ConfigRequest) {
        when (request) {
            is KismetV3.ConfigRequest.Channel -> {
                cancelHop()  // a single channel cancels hopping, one that is refused as well
                val value = request.channel
                val number = channelNumber(value)
                if (number == null) {
                    say("unable to parse channel '$value'; esp32c5 channels are plain numbers")
                    session.send(KismetV3.configreport(seqno, true, null, channel = channel))
                    return
                }
                if (!tunable(value)) {
                    // Refused the way Kismet's own helpers refuse one: the capture goes on where it was
                    val error = "$name cannot tune to channel $number in ${radio.kismetMode} mode"
                    say(error, KismetV3.MSG_ERROR)
                    session.send(KismetV3.configreport(seqno, true, error, channel = channel))
                    return
                }
                tune(value)
                channel = if (radio == Radio.BTLE) Records.BTLE_CHANNEL else value
                status { it.copy(channel = channel ?: "") }
                session.send(KismetV3.configreport(seqno, true, null, channel = channel))
            }
            is KismetV3.ConfigRequest.Hop -> {
                val h = request.hop
                h.rate?.let { hopSettings.rate = it }
                h.shuffle?.let { hopSettings.shuffle = it }
                h.skip?.let { hopSettings.skip = it }
                h.offset?.let { hopSettings.offset = it }
                var list = h.channels.filter { tunable(it) }
                val dropped = h.channels.filter { it !in list }
                if (list.isEmpty()) {
                    val error = "none of the channels ${dropped.joinToString(",")} can be tuned in ${radio.kismetMode} mode"
                    session.send(KismetV3.configreport(seqno, false, error, channel = channel))
                    session.close(error)
                    return
                }
                if (radio == Radio.HALOW) {
                    // Firmware-side hop: hand the whole set to the board in one CHANNELS write and
                    // let it sweep natively. A host Hopper retunes per tick, and a HaLow retune
                    // reboots the transceiver (~1-2 s) — far too slow for Kismet's hop rate. The
                    // rate becomes the per-channel dwell (dwell ms = 1000 / rate).
                    val nums = list.mapNotNull { channelNumber(it)?.toInt() }.distinct()
                    val dwell = hopSettings.rate.takeIf { it > 0.0 }?.let { (1000.0 / it).toInt() }
                        ?.coerceIn(50, BoardLink.MAX_DWELL_MS) ?: Channels.DEFAULT_HALOW_DWELL_MS
                    val lk = synchronized(life) {
                        if (session.isClosed || dead) return
                        cancelHop()  // no host hopper for HaLow, but drop any left from another radio
                        link
                    }
                    channel = when {
                        halowAll -> "all regions (${nums.size} channels)"
                        nums.distinct().size == 1 -> nums[0].toString()
                        else -> "hopping ${nums.size} channels"
                    }
                    try {
                        // "All regions": sweep the whole union (CHANNELS *), not the collision-prone
                        // numbers Kismet hands back from the advertised list.
                        if (halowAll) lk?.setChannelsRaw("*") else lk?.setChannels(nums)
                        lk?.setDwell(dwell)
                    } catch (e: IllegalArgumentException) {
                        AppLog.w("$name: ${e.message}")
                    }
                    status { it.copy(channel = channel ?: "") }
                    session.send(
                        KismetV3.configreport(
                            seqno, true, null,
                            hop = KismetV3.Hop(nums.map { it.toString() }, hopSettings.rate, hopSettings.shuffle, hopSettings.offset, hopSettings.skip),
                        ),
                    )
                    if (dropped.isNotEmpty()) {
                        session.message(
                            "Removed ${dropped.size} channels from the channel list because the source could not tune to them: " +
                                dropped.joinToString(", "),
                            KismetV3.MSG_ERROR,
                        )
                    }
                    return
                }
                if (radio == Radio.BTLE) list = list.map { Records.BTLE_CHANNEL }
                // A hop list that comes as the board is switched off starts no hopper after it
                val hp = synchronized(life) {
                    if (session.isClosed || dead) return
                    cancelHop()
                    Hopper(list, hopSettings.rate, hopSettings.shuffle, hopSettings.skip, hopSettings.offset, ::tune).also {
                        hopSettings.skip = it.skip
                        hopper = it
                        it.start()
                    }
                }
                // A list of one channel is no hopping: V2X's 180 alone, as Kismet hands it back by
                // default, or Bluetooth LE's 37
                status { it.copy(channel = if (list.distinct().size == 1) list[0] else "hopping ${list.size} channels") }
                session.send(KismetV3.configreport(seqno, true, null, hop = hp.report()))
                if (dropped.isNotEmpty()) {
                    session.message(
                        "Removed ${dropped.size} channels from the channel list because the source could not tune to them: " +
                            dropped.joinToString(", "),
                        KismetV3.MSG_ERROR,
                    )
                }
            }
        }
    }

    private fun tunable(value: String): Boolean {
        val n = channelNumber(value) ?: return false
        return if (radio == Radio.BTLE) n in 37..39 else Channels.isValid(n.toInt(), radio)
    }

    private fun tune(value: String) {
        if (radio == Radio.BTLE) return  // the controller scans 37, 38 and 39 together
        val n = channelNumber(value) ?: return
        channel = n.toString()
        try {
            link?.setChannels(listOf(n.toInt()))
        } catch (e: IllegalArgumentException) {
            AppLog.w("$name: ${e.message}")
        }
    }

    private fun cancelHop() {
        val h = hopper
        hopper = null
        h?.cancel()
        h?.join(2000)  // a hop already under way must not land after the channel that replaces it
    }

    private fun stopBoard() {
        cancelHop()
        val l = link
        link = null
        l?.shutdown()
        l?.join(3000)
    }

    override fun onWatchdog(session: KismetSession) {
        val l = link
        if (l == null || l.capturing) {
            unsyncedSince = null
        } else {
            val since = unsyncedSince
            if (since == null) {
                unsyncedSince = System.nanoTime()
            } else if (System.nanoTime() - since > SYNC_TIMEOUT_NS) {
                val other = l.answeredIn
                if (radio == Radio.ITS && other != null) {
                    // Not a question here: a board that answers V2X in another link type lacks the mode
                    session.fail(
                        "$name: no capture from the board $mac for ${SYNC_TIMEOUT_NS / 1_000_000_000} seconds: " +
                            "it answers in link type $other, not ${radio.linktype}; ${BoardLink.NO_ITS_MODE}",
                    )
                } else {
                    val last = l.lastStatus?.let { " (last: $it)" } ?: ""
                    session.fail(
                        "$name: no capture from the board $mac for ${SYNC_TIMEOUT_NS / 1_000_000_000} seconds$last; " +
                            "is it flashed with the esp32c5 sniffer firmware?",
                    )
                }
            }
        }
        status { it.copy(dropped = session.dropped.get()) }
    }

    override fun onClosed(session: KismetSession) {
        synchronized(life) {
            stopBoard()
            if (this.session === session) this.session = null
        }
    }

    /** The source's end: nothing opens the board again after this. */
    fun shutdown() {
        synchronized(life) {
            dead = true
            stopBoard()
        }
        CaptureState.remove(id, this)
    }

    // --- from the board's thread ---

    private fun onPacket(r: PcapRecord) {
        val s = session ?: return
        val gps = if (useGps) PhoneGps.current() else null
        when (radio) {
            Radio.BTLE -> {
                val fixed = Records.fixBtle(r.payload)
                if (fixed == null) {
                    droppedBtle++
                    if (droppedBtle == 1 || droppedBtle % 1000 == 0) say("$name: $droppedBtle BTLE records of impossible length dropped")
                    return
                }
                if (fixed.second) {
                    btleFixups++
                    if (btleFixups == 1) {
                        say(
                            "$name: the board's firmware does not mark BTLE packets as CRC checked, so Kismet would drop them; " +
                                "the app fills in the CRC and the flags. Flashing current firmware makes this unnecessary",
                        )
                    }
                }
                s.send(KismetV3.datareport(s.nextSeqno(), radio.kismetDlt, r.tsSec, r.tsUsec, r.origLen, fixed.first, freqKhz = Records.BTLE_FREQ_KHZ, gps = gps))
            }
            Radio.WIFI, Radio.ITS, Radio.HALOW -> s.send(radiotapReport(s.nextSeqno(), radio, r, gps))
            Radio.ZIGBEE -> {
                val tap = Records.rewrapTap(r.payload)
                if (tap == null) {
                    malformed++
                    if (malformed == 1 || malformed % 1000 == 0) say("$name: $malformed 802.15.4 frames with a malformed TAP header dropped")
                    return
                }
                s.send(
                    KismetV3.datareport(
                        s.nextSeqno(), radio.kismetDlt, r.tsSec, r.tsUsec, max(r.origLen - tap.headerLen, tap.frame.size), tap.frame,
                        channel = tap.channel.toString(), dbm = tap.rss?.let { Records.cRound(it) } ?: 0,
                        freqKhz = Records.zigbeeFreqKhz(tap.channel), gps = gps,
                    ),
                )
            }
        }
        val now = System.currentTimeMillis()
        val count = link?.packets ?: 0
        // The screen needs no more than an update a second
        if (now - lastUiUpdate > 1000) {
            lastUiUpdate = now
            status { it.copy(packets = count, lastPacketAt = now) }
        }
    }

    @Volatile private var lastUiUpdate = 0L

    private fun say(text: String, level: Int = KismetV3.MSG_INFO) {
        if (level >= KismetV3.MSG_ERROR) AppLog.w(text) else AppLog.i(text)
        session?.message(text, level)  // Kismet shows it as "<source name> - <text>"
    }

    /**
     * The board's status, to the log and to Kismet's messages without flooding them: opened,
     * capturing and lost sync once per change between them; the same error at most once every
     * [STATUS_REPEAT_MS], with how often it came meanwhile. The NGV detector's go as the board's
     * link gives them, as remote.py passes them on: "ngv" (said once per link) as an error, on the
     * card's warning line, and "ngv-stats" (which the link paces itself) as a message.
     */
    private fun onStatus(text: String, kind: String) {
        val short = text.removePrefix("$name: ").removePrefix(name).trim()
        if (kind == "ngv") {
            status { it.copy(warning = short) }
            say(text, KismetV3.MSG_ERROR)
            return
        }
        status { it.copy(device = short) }
        if (kind == "ngv-stats") {
            say(text)
            return
        }
        val now = System.currentTimeMillis()
        var told = text
        synchronized(errors) {
            if (kind == "opened" || kind == "capturing" || kind == "lost") {
                if (kind == state) {
                    AppLog.d(text)
                    return
                }
                state = kind
            } else {
                val seen = errors[text]
                if (seen != null && now - seen[0] < STATUS_REPEAT_MS) {
                    seen[1]++
                    AppLog.d(text)
                    return
                }
                if (seen != null && seen[1] > 0) told = "$text (${seen[1]} more times in the last ${(now - seen[0]) / 1000} s)"
                errors[text] = longArrayOf(now, 0)
            }
        }
        AppLog.i(told)
        session?.message(told)
    }

    companion object {
        val VERSION = "kismet-remote-android-${BuildConfig.VERSION_NAME}"
        const val FIRST_OPEN_WAIT_MS = 2000L
        val SYNC_TIMEOUT_NS = 15_000_000_000L
        const val STATUS_REPEAT_MS = 10_000L

        /**
         * A radiotap record, of Wi-Fi or of V2X, as Kismet takes it: the record as the board sent
         * it, in the radio's link type for Kismet, with the frequency of its Channel field in the
         * signal block (none without one). V2X goes as radiotap's 127, the board's 147 having only
         * told its records from those of firmware that stayed on Wi-Fi, and with its channel as
         * well, "180" and the like.
         */
        fun radiotapReport(seqno: Long, radio: Radio, r: PcapRecord, gps: KismetV3.GpsFix?): ByteArray {
            val freq = Records.radiotapFreqKhz(r.payload)
            val channel = if (radio == Radio.ITS) Records.itsChannel(freq) else null
            return KismetV3.datareport(seqno, radio.kismetDlt, r.tsSec, r.tsUsec, r.origLen, r.payload, channel = channel, freqKhz = freq, gps = gps)
        }

        /**
         * The number a channel starts with, read as the C helper reads it (sscanf "%u"): after any
         * white space and a sign, so Kismet's Wi-Fi name 6HT40 is 6. null when it starts with none.
         */
        fun channelNumber(text: String): Long? {
            val m = Regex("^[ \\t\\n\\u000B\\f\\r]*([+-]?)([0-9]+)").find(text) ?: return null
            val digits = m.groupValues[2].trimStart('0').ifEmpty { "0" }
            val number = if (digits.length > 18) Long.MAX_VALUE else digits.toLong()
            return (if (m.groupValues[1] == "-") -number else number) and 0xFFFFFFFFL
        }
    }
}
