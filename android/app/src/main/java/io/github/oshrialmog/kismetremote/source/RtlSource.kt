package io.github.oshrialmog.kismetremote.source

import android.content.Context
import android.hardware.usb.UsbDeviceConnection
import io.github.oshrialmog.kismetremote.AppLog
import io.github.oshrialmog.kismetremote.BuildConfig
import io.github.oshrialmog.kismetremote.RtlConfig
import io.github.oshrialmog.kismetremote.gps.PhoneGps
import io.github.oshrialmog.kismetremote.kismet.KismetSession
import io.github.oshrialmog.kismetremote.kismet.KismetV3
import io.github.oshrialmog.kismetremote.kismet.SourceProtocol
import io.github.oshrialmog.kismetremote.rtl.AdsbReceiver
import io.github.oshrialmog.kismetremote.rtl.InProcessDecoder
import io.github.oshrialmog.kismetremote.rtl.IqReader
import io.github.oshrialmog.kismetremote.rtl.RtlMode
import io.github.oshrialmog.kismetremote.rtl.RtlNative
import io.github.oshrialmog.kismetremote.rtl.RtlPresets
import io.github.oshrialmog.kismetremote.rtl.UatReceiver
import io.github.oshrialmog.kismetremote.rtl.FlarmReceiver
import io.github.oshrialmog.kismetremote.usb.DeviceKind
import io.github.oshrialmog.kismetremote.usb.UsbDevices
import org.json.JSONException
import org.json.JSONObject
import java.io.File
import java.io.IOException
import java.util.Locale
import java.util.concurrent.TimeUnit
import java.util.zip.Adler32
import kotlin.math.roundToInt
import kotlin.math.sqrt

/**
 * One RTL-SDR dongle as a source of a remote Kismet, by its mode (RtlMode, the card's preset):
 *
 * - **rtl_433** (any frequency but 1090 MHz): an rtl433 source, the way Kismet's own rtl433 helper
 *   (capture_sdr_rtl433_v2.c) feeds it: every line rtl_433 prints with -F json goes to Kismet as a
 *   JSON record of type "RTL433", which Kismet's rtl433 phy turns into devices. The app holds the
 *   dongle (RtlNative, an rtl_tcp server on 127.0.0.1) and runs rtl_433, built for Android and
 *   installed with the app as librtl_433.so, as a process of its own that reads it.
 * - **ADS-B** (1090 MHz): an rtladsb source, as Kismet's rtladsb helper (capture_sdr_rtladsb_v2.c)
 *   feeds it: its demodulator, in the app's native library (AdsbReceiver), finds the Mode S frames,
 *   and each goes to Kismet as {"adsb": "*<hex>;"}, of type "adsb", which Kismet's ADSB phy decodes
 *   into aircraft.
 * - **UAT 978** (978 MHz, US only): an rtladsb source too, its records of type "uat978" from the
 *   app's UAT decoder (UatReceiver: dump978 in the native library), downlink only. Kismet shows
 *   them with this project's ADS-B extension.
 * - **FLARM band** (868 MHz in Europe, or 916.2 MHz in the 902-928 MHz band): an rtladsb source
 *   too, its records of the types "adsl", "ogn" and "flarm" from the app's FLARM-band decoder
 *   (FlarmReceiver: native/flarm.c), up to four channels from one dongle; FlarmAdapter checks each
 *   against the contract; the card counts what the decoder kept back. Kismet shows them with this
 *   project's ADS-B extension.
 * - **Radiosondes** (400-406 MHz, in windows): an rtl433 source whose records are of type
 *   "RADIOSONDE": the dongle's samples (IqReader, at 2.4 MS/s) feed kr-sonde (libkrsonde.so), a
 *   program of its own through the decoder-process framework (DecoderProcess), which finds the
 *   sondes and runs rs1729's decoders; SondeAdapter turns its lines into records, and its requests
 *   for the next window into retunes. Kismet shows them once it has the RADIOSONDE phy; meanwhile
 *   the card's RFSENSOR option sends each also as an rtl_433 record.
 * - **VDL Mode 2** (136.650-136.975 MHz) and **VHF ACARS** (129-132 MHz): rtladsb sources whose
 *   records are of type "vdl2" and "acars": the dongle's samples (IqReader, at 1.05 MS/s and
 *   960 kS/s, on a centre between the card's channels) feed dumpvdl2 (libdumpvdl2.so) or acarsdec
 *   (libacarsdec.so), programs of their own through the decoder-process framework; Vdl2Adapter and
 *   AcarsAdapter make records of their JSON lines, with identifiers, the channel, levels and the
 *   positions the aircraft gave only, never a message's text. Kismet shows them with this project's
 *   ADS-B extension, on the same aircraft as their ADS-B.
 * - **HFDL** (aircraft's HF data link, a window of 250 kHz in 2.8-22.2 MHz): an rtladsb source
 *   whose records are of types "hfdl" (aircraft) and "hfdl_gs" (ground stations): the dongle's
 *   samples (IqReader, at 250 kS/s) feed dumphfdl (libdumphfdl.so), a program of its own through
 *   the decoder-process framework, on every HFDL channel of the system table in the window at
 *   once; HfdlAdapter makes its JSON lines into records, with no message content. Kismet shows
 *   them with this project's ADS-B extension. HF: a Blog V4 (R828D) or V4 Lite (an R820T) is
 *   upconverted by librtlsdr; on any other R820T, IqReader's native side (iqsrc.c) samples below
 *   24 MHz directly on the Q branch (a Blog V3; a generic R820T without that input hears nothing
 *   on HF).
 * - **Iridium** (1625.5 MHz +-1.2 MHz): an rtladsb source whose records are of types "satcom" (an
 *   aircraft's ACARS over Iridium), "iridium_sat" (a satellite and its beam) and
 *   "iridium_activity" (bursts heard, by direction): the dongle's samples (IqReader, 2.4 MS/s) feed
 *   iridium-sniffer (libiridium_sniffer.so, GPL-3.0-or-later) through the same framework
 *   (IridiumRunner), and IridiumAdapter keeps of its lines the contract's identifiers, positions
 *   and levels alone: never a message's text, voice, pages, SBD payloads or a handset's TMSI.
 *   Kismet shows them with this project's ADS-B extension and IRIDIUM phy.
 * - **Inmarsat Aero** (1545 MHz): an rtladsb source whose records are of type "satcom": the
 *   dongle's samples (IqReader, at 1.536 MS/s) feed kr-aero (libkraero.so), a program of its own
 *   through the decoder-process framework (AeroRunner), which runs JAERO's demodulators on every
 *   channel of the satellite's plan; AeroAdapter turns its lines into records, identifiers only,
 *   never a message's text. Kismet shows them with this project's ADS-B extension.
 *
 * A debug build can play a recording of 8-bit I/Q in place of the dongle (RtlConfig.playback),
 * for every mode: rtl_433 reads it itself (-r), the in-process decoders get it at the mode's
 * sample rate (FilePump), and kr-sonde, dumpvdl2, acarsdec, dumphfdl, iridium-sniffer and kr-aero
 * through the native I/Q writer, at the sample rate, by the same ring, pipe and drop counts as a
 * dongle's samples. The dongle is then not opened.
 *
 * The uuid is the one Kismet's helper of the source's type makes for the same dongle, from its USB
 * strings, so Kismet sees the same source wherever the dongle is plugged in.
 *
 * Opening the dongle and letting it go happen under [life], with the source's end ([dead]) and
 * the connection's ([KismetSession.isClosed]) checked inside: an OPENREQ that arrives as the dongle
 * is switched off, or one still opening when it is, cannot leave the dongle held by nobody.
 */
class RtlSource(
    private val context: Context,
    val serial: String,
    private val config: RtlConfig,
    nodeName: String,
    private val useGps: Boolean,
) : SourceProtocol {
    val id = "rtl:$serial"
    val mode: RtlMode = config.rtlMode
    /** Radiosondes: the windows' centres; the first is where the dongle starts */
    private val windows: List<Long> = if (mode == RtlMode.RADIOSONDE) {
        RtlPresets.windows(config.frequency) ?: throw IllegalArgumentException(
            "'${config.frequency}' are not radiosonde windows: use ${RtlPresets.SONDE_WINDOWS}",
        )
    } else {
        emptyList()
    }
    /** VDL2 and ACARS: the channels the decoder listens to, all within reach of the dongle's centre */
    private val channels: List<Long> = if (mode.airband) {
        RtlPresets.channels(mode, config.frequency) ?: throw IllegalArgumentException(
            "'${config.frequency}' are not ${mode.label} channels: up to ${RtlPresets.MAX_CHANNELS} frequencies in " +
                "118-137 MHz on the 5 kHz grid, at most ${RtlPresets.mhz(2 * RtlPresets.reach(mode))} MHz apart",
        )
    } else {
        emptyList()
    }
    /** The FLARM band: the channels decoded, and where the dongle is tuned for them */
    private val flarmChannels: List<Long> = if (mode == RtlMode.FLARM) {
        RtlPresets.flarmChannels(config.frequency) ?: throw IllegalArgumentException(
            "'${config.frequency}' are not FLARM-band channels: use ${RtlPresets.FLARM_EUROPE} or ${RtlPresets.FLARM_916} " +
                "(at most ${RtlPresets.FLARM_MAX_CHANNELS}, whole kHz, 0.2-1.6 MHz apart)",
        )
    } else {
        emptyList()
    }
    private val flarmCentre: Long = if (mode == RtlMode.FLARM) {
        RtlPresets.flarmCentre(flarmChannels) ?: throw IllegalArgumentException(
            "'${config.frequency}': no tuning of the dongle has every channel 250-800 kHz from it",
        )
    } else {
        0L
    }
    private val freqHz: Long = windows.firstOrNull() ?: (if (mode.airband) RtlPresets.centre(mode, channels) else null)
        ?: flarmChannels.firstOrNull() ?: if (mode == RtlMode.HFDL) {
            RtlPresets.hfdlCentre(config.frequency) ?: throw IllegalArgumentException(
                "'${config.frequency}' is not an HFDL window's centre (2.8-22.2 MHz): use ${RtlPresets.HFDL_FREQUENCY}",
            )
        } else {
            parseHz(config.frequency) ?: throw IllegalArgumentException(
                "'${config.frequency}' is not a frequency: use 433.92M, 315000000 or 868.3MHz",
            )
        }

    init {
        if (mode == RtlMode.IRIDIUM && freqHz !in RtlPresets.IRIDIUM_CENTRES) {
            throw IllegalArgumentException("'${config.frequency}' is not in the Iridium band: use ${RtlPresets.IRIDIUM_FREQUENCY}")
        }
        if (mode == RtlMode.AERO && freqHz !in RtlPresets.AERO_CENTRES) {
            throw IllegalArgumentException(
                "${RtlPresets.mhz(freqHz)} MHz is no Inmarsat Aero centre: use ${RtlPresets.AERO_FREQUENCY} (Alphasat), or one in 1525-1559 MHz",
            )
        }
    }
    /** ADS-B instead of rtl_433: the dongle is on 1090 MHz */
    val adsb: Boolean = mode == RtlMode.ADSB
    /** Decoded in the app's own process (ADS-B, UAT, the FLARM band), its records polled */
    private val inProcess: Boolean = mode.inProcess
    private val kind = mode.sourceType
    val name: String = sourceName(config, nodeName, serial)
    // What Kismet's helpers report as the channel: "1090MHz" for ADS-B, "%4.6fMHz" for rtl_433
    private val channelName = channelName(mode, freqHz)
    /** A -g of the extra options, which rtl_433 takes over the card's gain (the last -g wins) */
    private val gainOpt: String? = option("-g")
    /** The gain in effect: the extra options' -g if there is one ("auto" and 0 are automatic), else the card's */
    private val gainDb: Double? = gainOpt?.toDoubleOrNull()?.takeIf { it != 0.0 }
        ?: if (gainOpt != null) null else config.gainDb
    private val gainText: String = when {
        gainOpt == null -> config.gainDb?.let { "gain ${fmt(it)} dB" } ?: "automatic gain"
        gainOpt.equals("auto", true) || gainOpt.toDoubleOrNull() == 0.0 -> "automatic gain (extra options)"
        gainOpt.toDoubleOrNull() != null -> "gain $gainOpt dB (extra options)"
        else -> "gain $gainOpt (extra options)"
    }
    /** Debug builds: the recording played in place of the dongle */
    private val playback: File? = playbackFile()

    override val sourceType = kind
    override val definition = definition(mode, serial, name)
    override val uuid: String

    @Volatile private var session: KismetSession? = null
    @Volatile private var native: RtlNative? = null
    @Volatile private var receiver: InProcessDecoder? = null
    @Volatile private var feed: IqFeed? = null
    @Volatile private var sondes: SondeRunner? = null
    /** VDL2 and ACARS: dumpvdl2 or acarsdec on the dongle's samples */
    @Volatile private var airband: DecoderProcess? = null
    /** VDL2 and ACARS: frames with nothing for Kismet (between ground stations), since the open */
    @Volatile private var skipped = 0L
    /** VDL2, ACARS, HFDL, Iridium and Aero: the decoder's runs that ended soon after their start, in a row */
    private val quickExits = QuickExits()
    /**
     * Why a decoder program stopped the source for good ([decoderEnded]: its options, or
     * [QuickExits.LIMIT] quick ends in a row): no reconnect opens it again, and its quick-exit
     * count is not started afresh by one. New settings or a new capture make a new source.
     */
    @Volatile override var stoppedFor: String? = null
        private set
    /** HFDL: dumphfdl, under the decoder-process framework */
    @Volatile private var hfdl: DecoderProcess? = null
    /** HFDL: why dumphfdl last ended, for the card's warning until it has run a while again */
    @Volatile private var hfdlProblem: String? = null
    @Volatile private var iridium: IridiumRunner? = null
    @Volatile private var aero: AeroRunner? = null
    @Volatile private var pump: FilePump? = null
    @Volatile private var usb: UsbDeviceConnection? = null
    @Volatile private var process: Process? = null
    @Volatile private var poller: Thread? = null
    @Volatile private var opened = false
    @Volatile private var nextStart = 0L
    /** The dongle's USB node when it was opened: another one (or none) means it was unplugged */
    @Volatile private var openedName: String? = null
    private var presenceAt = 0L
    @Volatile private var tunerName = ""
    /** Radiosondes, Iridium and Aero: what the decoder program says it does, and its last error while recent */
    private val sondeCard = SondeCard()
    /** Radiosondes, Iridium and Aero: why the decoder program last ended, for the card's warning until it has run a while again */
    @Volatile private var sondeProblem: String? = null
    /** kr-sonde's last error sent to Kismet, and when: the same one is not sent again within a minute */
    @Volatile private var lastProblem = ""
    @Volatile private var lastProblemAt = 0L
    /** Held while the dongle, rtl_433 or the poller is started or stopped */
    private val life = Object()
    /** The source has ended (shutdown): nothing opens the dongle any more */
    @Volatile private var dead = false
    private var lines = 0L
    private var lastUi = 0L
    private val stderrTail = ArrayDeque<String>()

    init {
        val device = UsbDevices.find(context, DeviceKind.RTL, serial)
        val manuf = device?.manufacturerName ?: ""
        val product = device?.productName ?: ""
        uuid = kismetUuid(manuf, product, serial, mode.helper)
        val what = when (mode) {
            RtlMode.RTL433 -> "rtl_433"
            RtlMode.ADSB -> "ADS-B, aircraft"
            RtlMode.UAT978 -> "UAT, aircraft"
            RtlMode.RADIOSONDE -> "radiosondes"
            RtlMode.VDL2 -> "VDL2, aircraft"
            RtlMode.ACARS -> "ACARS, aircraft"
            RtlMode.FLARM -> "FLARM/OGN/ADS-L, aircraft"
            RtlMode.HFDL -> "HFDL, aircraft"
            RtlMode.IRIDIUM -> "Iridium, satellites and ACARS"
            RtlMode.AERO -> "Inmarsat Aero, aircraft"
        }
        CaptureState.put(SourceStatus(id, "$name · $what · $channelName" + (if (playback != null) " · playback" else ""), owner = this))
    }

    /** Changes this source's card, not one a newer source for the same dongle has put since */
    private fun status(f: (SourceStatus) -> SourceStatus) = CaptureState.edit(id, this, f)

    override fun onOpen(session: KismetSession, seqno: Long, definition: String) {
        if (session.isClosed || dead) return
        this.session = session
        stoppedFor?.let { why ->
            // SourceRunner does not connect again once this is set; an OPENREQ on the connection
            // the source failed on, if one still came, is refused with the same reason
            session.send(KismetV3.openreport(seqno, false, why, 0, EspSource.VERSION))
            session.close(why)
            return
        }
        val error: String? = try {
            // The permission dialog, if it comes, is waited for outside the lock. A recording
            // played in its place leaves the dongle alone.
            val conn = if (playback == null) openConnection() else null
            synchronized(life) {
                if (session.isClosed || dead) {
                    conn?.close()
                    return
                }
                stopAll()  // a second OPENREQ replaces the first
                try {
                    if (playback != null) playbackProblem(playback)?.let { throw IOException(it) }
                    when (mode) {
                        RtlMode.RTL433 -> {
                            if (conn != null) openDongle(conn)
                            startRtl433()
                        }
                        RtlMode.ADSB, RtlMode.UAT978, RtlMode.FLARM -> openInProcess(conn)
                        RtlMode.RADIOSONDE -> openSondes(conn)
                        RtlMode.VDL2, RtlMode.ACARS -> openAirband(conn)
                        RtlMode.HFDL -> openHfdl(conn)
                        RtlMode.IRIDIUM -> openIridium(conn)
                        RtlMode.AERO -> openAero(conn)
                    }
                    opened = true
                    if (inProcess) startPoller()
                    null
                } catch (e: Throwable) {
                    stopAll()
                    e.message ?: e.javaClass.simpleName
                }
            }
        } catch (e: Throwable) {
            e.message ?: e.javaClass.simpleName
        }
        if (error != null) {
            session.send(KismetV3.openreport(seqno, false, error, 0, EspSource.VERSION))
            session.close("could not open $serial: $error")
            return
        }
        status { it.copy(kismet = "open in Kismet", channel = channelName) }
        session.send(
            KismetV3.openreport(
                seqno, true, "", 0, EspSource.VERSION, uuid, "$kind-$serial", "rtlsdr", channelName, listOf(channelName),
            ),
        )
    }

    override fun onProbe(session: KismetSession, seqno: Long, definition: String) {
        session.send(KismetV3.probereport(seqno, true, "", "$kind-$serial", "rtlsdr", channelName, listOf(channelName)))
    }

    override fun onConfigure(session: KismetSession, seqno: Long, request: KismetV3.ConfigRequest) {
        // Kismet's rtl433 and rtladsb sources cannot tune or hop; the frequency is the app's
        session.send(KismetV3.configreport(seqno, true, null, channel = channelName))
    }

    private fun openConnection(): UsbDeviceConnection {
        val device = UsbDevices.find(context, DeviceKind.RTL, serial)
            ?: throw IOException("dongle $serial is not plugged in")
        if (!UsbDevices.requestPermission(context, device, 60)) throw IOException("no permission to use dongle $serial")
        val conn = UsbDevices.manager(context).openDevice(device) ?: throw IOException("cannot open dongle $serial")
        openedName = device.deviceName
        return conn
    }

    /**
     * Under [life]. The connection is the source's from here on: stopAll closes it. The rtl_tcp
     * server lets a client turn the bias-T on only when rtl_433's options ask for it.
     */
    private fun openDongle(conn: UsbDeviceConnection) {
        usb = conn
        val bias = rtl433BiasTee(splitArgs(config.extraArgs))
        val n = RtlNative.open(conn.fileDescriptor, bias)
        native = n
        // a new server, whose counts start at 0: what the last one let go or refused is not its
        serverWatch = ServerWatch()
        tunerName = n.tunerName
        status { it.copy(device = "${n.tunerName} tuner, $gainText") }
        AppLog.i("$name: dongle $serial open, ${n.tunerName} tuner, for rtl_433 by rtl_tcp" + if (bias) ", the bias-T as its options ask" else "")
    }

    /**
     * The rtl_tcp server's counts of connections let go (stats 6) and bias-T requests refused
     * (stats 7), as last told: [news] says each once when it grows. One per server: a new
     * RtlNative (each open, after a reconnect too) counts from 0 again.
     */
    class ServerWatch {
        private var letGo = 0L
        private var biasRefused = 0L

        fun news(st: LongArray): List<String> {
            val out = mutableListOf<String>()
            if (st[6] > letGo) {
                letGo = st[6]
                out += "a connection that was not rtl_433's held the dongle's rtl_tcp server (another app on the phone?): let go"
            }
            if (st[7] > biasRefused) {
                biasRefused = st[7]
                out += "an rtl_tcp client asked for the bias-T, which the dongle's options do not (rtl_433's -t biastee=1): refused"
            }
            return out
        }
    }

    /** What this open's rtl_tcp server let go or refused, as last told: one per [RtlNative] ([openDongle]) */
    @Volatile private var serverWatch = ServerWatch()

    /** Says what the rtl_tcp server did that another app on the phone may have caused. */
    private fun noteServer(n: RtlNative) {
        for (w in serverWatch.news(n.stats())) AppLog.w("$name: $w")
    }

    /** -g <dB> and -p <ppm> of the extra options, which mean the same for ADS-B as for rtl_433. */
    private fun option(flag: String): String? {
        val args = splitArgs(config.extraArgs)
        val i = args.lastIndexOf(flag)  // as rtl_433 reads them: the last one wins
        return if (i >= 0 && i + 1 < args.size) args[i + 1] else null
    }

    private fun gainTenths(): Int = gainDb?.let { (it * 10).roundToInt() } ?: AdsbReceiver.AUTO_GAIN

    /** The recording of a debug build's playback: a path, or a name in the app's external files directory. */
    private fun playbackFile(): File? {
        if (!BuildConfig.DEBUG) return null
        val p = config.playback.trim()
        if (p.isEmpty()) return null
        val f = File(p)
        return if (f.isAbsolute) f else File(context.getExternalFilesDir(null) ?: context.filesDir, p)
    }

    /** ADS-B, UAT or the FLARM band, decoded in the app: from the dongle, or from a recording. Under [life]. */
    private fun openInProcess(conn: UsbDeviceConnection?) {
        // -p and -g as the app reads them, or refused before the dongle opens (the card and
        // Kismet's open report say why), not a 0 ppm or an automatic gain the card does not show
        val opts = dongleOptions(splitArgs(config.extraArgs), sonde = false)
        opts.problem?.let { throw IOException(it) }
        val gain = gainTenths()
        val ppm = opts.ppm
        val channels = flarmChannels.toLongArray()
        val r: InProcessDecoder = if (conn != null) {
            usb = conn
            when (mode) {
                RtlMode.ADSB -> AdsbReceiver.open(conn.fileDescriptor, gain, ppm)
                RtlMode.FLARM -> FlarmReceiver.open(conn.fileDescriptor, flarmCentre, channels, gain, ppm)
                else -> UatReceiver.open(conn.fileDescriptor, gain, ppm)
            }
        } else {
            when (mode) {
                RtlMode.ADSB -> AdsbReceiver.openPlayback()
                RtlMode.FLARM -> FlarmReceiver.openPlayback(flarmCentre, channels)
                else -> UatReceiver.openPlayback()
            }
        }
        receiver = r
        val flarmBand = flarmChannels.joinToString(", ") { RtlPresets.mhz(it) } + " MHz"
        val what = when (mode) {
            RtlMode.ADSB -> "ADS-B on 1090 MHz at 2 MS/s"
            RtlMode.FLARM -> "the FLARM band on $flarmBand (tuned to ${RtlPresets.mhz(flarmCentre)} MHz) at 2 MS/s"
            else -> "UAT on 978 MHz at 2.083334 MS/s"
        }
        val band = when (mode) {
            RtlMode.ADSB -> "1090 MHz"
            RtlMode.FLARM -> flarmBand
            else -> "978 MHz"
        }
        if (conn == null) {
            val file = playback!!
            tunerName = "playback"
            pump = FilePump(file, mode.sampleRate * 2L, paced = true, loops = 0, sink = { b, n -> r.feed(b, n) }).start()
            status { it.copy(device = "playing back ${file.name} on $band (debug)") }
            AppLog.i("$name: playing back $file for $what (debug), in place of dongle $serial")
        } else {
            tunerName = r.tunerName
            status { it.copy(device = "${r.tunerName} tuner on $band, $gainText") }
            AppLog.i("$name: dongle $serial open for $what, ${r.tunerName} tuner, $gainText, $ppm ppm")
        }
        // UAT and ADS-B take -p and -g alone: any other option is named, in the log and on the card
        if (opts.unused.isNotEmpty()) {
            val note = "extra options ${opts.unused.joinToString(" ")}: not used for ${decoderName(mode)}, " +
                "which takes -p <ppm> and -g <dB|auto> only; left out"
            AppLog.w("$name: $note")
            sondeCard.take(SondeAdapter.Problem(note), System.currentTimeMillis())
        }
    }

    /**
     * Radiosondes: the dongle's samples, or a recording, to kr-sonde (SondeRunner, which keeps
     * kr-sonde and the dongle on the same window across restarts). A recording plays through the
     * native I/Q writer as a dongle's samples do (the same ring, pipe and drop counts), at the
     * sample rate; it is at one centre, so kr-sonde gets the first window alone then. Under [life].
     */
    private fun openSondes(conn: UsbDeviceConnection?) {
        usb = conn  // the source's from here on, whatever fails below: stopAll closes it
        val lib = context.applicationInfo.nativeLibraryDir
        // kr-sonde and every decoder it runs, before the dongle: a missing one is named here, once
        val missing = SondeRunner.missingPrograms(File(lib))
        if (missing.isNotEmpty()) throw IOException("the radiosonde programs ${missing.joinToString()} are missing from the app ($lib)")
        val exe = File(lib, "libkrsonde.so")
        val args = splitArgs(config.extraArgs)
        val opts = dongleOptions(args, sonde = true)
        opts.problem?.let { throw IOException(it) }  // as a kr-sonde option it refuses, below
        val ppm = opts.ppm
        val bias = "-T" in args
        val own = sondeOptions(args)
        if ("--nodrop" in args) AppLog.w("$name: --nodrop is for recordings read on a PC; the app leaves it out")
        appOwnedSondeOptions(args).takeIf { it.isNotEmpty() }?.let {
            AppLog.w("$name: ${it.joinToString(" ")}: the app sets these itself (the windows are the frequency field); left out")
        }
        val wins = if (conn == null) listOf(freqHz) else windows
        // kr-sonde's own word on its options, before the dongle: a typo is named on the card and
        // in Kismet's open report, once, not a kr-sonde that exits and is started again for ever
        SondeRunner.check(SondeRunner.command(exe.path, lib, mode.sampleRate, wins, wins.first(), own))?.let {
            throw IOException(it.message)  // a rejection names the option; a check not made says so
        }
        val f: IqFeed = if (conn != null) {
            val r = IqReader.open(conn.fileDescriptor, freqHz, mode.sampleRate, gainTenths(), ppm, bias)
            tunerName = r.tunerName
            DongleFeed(r) { AppLog.w("$name: $it") }
        } else {
            tunerName = "playback"
            val file = playback!!
            DongleFeed(IqReader.openFile(file.path, mode.sampleRate), "the recording ${file.name}") { AppLog.w("$name: $it") }
        }
        feed = f
        // The iMet-4s' names: the app's one table, kept across reconnects and changes on the card
        val adapter = SondeAdapter(config.rfsensor, SondeAdapter.ImetNames.app)
        val r = SondeRunner(
            name, exe.path, lib, mode.sampleRate, wins, own, f, adapter, context.filesDir, log = { AppLog.d(it) },
        ) { onSondeOut(it, adapter) }
        AppLog.i("$name: " + r.command().joinToString(" ") { if (it == exe.path) "kr-sonde" else it } + " on ${f.description}, ${if (conn != null) "$tunerName tuner, $gainText" else "debug"}")
        r.start()
        sondes = r
        sondeCard.reset("scanning ${RtlPresets.mhz(freqHz)} MHz")
        sondeProblem = null
        status { it.copy(device = if (conn != null) "$tunerName tuner, $gainText, radiosondes" else "playing back ${playback?.name} (debug)") }
    }

    /**
     * HFDL: the dongle's samples at 250 kS/s, or a recording, to dumphfdl, on every HFDL frequency
     * of the system table within the window (HfdlSystemTable.channels). The system table is the
     * APK's (assets/hfdl/systable.conf), copied where dumphfdl can read it. Under [life].
     */
    private fun openHfdl(conn: UsbDeviceConnection?) {
        usb = conn  // the source's from here on, whatever fails below: stopAll closes it
        val lib = context.applicationInfo.nativeLibraryDir
        val exe = File(lib, HfdlProgram.PROGRAM)
        if (!exe.isFile || !exe.canExecute()) throw IOException("the HFDL decoder ${HfdlProgram.PROGRAM} is missing from the app ($lib)")
        val opts = dongleOptions(splitArgs(config.extraArgs), sonde = false)
        opts.problem?.let { throw IOException(it) }
        val tableFile = HfdlProgram.systemTable(context)
        val table = HfdlSystemTable.read(tableFile)
        val channels = table.channels(freqHz, mode.sampleRate)
        if (channels.isEmpty()) {
            throw IOException("no HFDL frequency within ${mode.sampleRate / 2000 - 10} kHz of ${HfdlSystemTable.khz(freqHz)} kHz: try ${RtlPresets.HFDL_FREQUENCY}")
        }
        val cmd = HfdlProgram.command(exe.path, freqHz, mode.sampleRate, tableFile.path, channels)
        // dumphfdl's own word on the command, before the dongle: a program that cannot run here,
        // or a table or channel it refuses, is named on the card and in Kismet's open report, once
        HfdlProgram.check(cmd)?.let {
            if (it.rejected) throw IOException("dumphfdl does not take the HFDL command: ${it.why}")
            AppLog.w("$name: dumphfdl's command could not be checked: ${it.why}; starting it anyway")
        }
        val f: IqFeed = if (conn != null) {
            val r = IqReader.open(conn.fileDescriptor, freqHz, mode.sampleRate, gainTenths(), opts.ppm, false)
            tunerName = r.tunerName
            DongleFeed(r) { AppLog.w("$name: $it") }
        } else {
            tunerName = "playback"
            val file = playback!!
            DongleFeed(IqReader.openFile(file.path, mode.sampleRate), "the recording ${file.name}") { AppLog.w("$name: $it") }
        }
        feed = f
        val adapter = HfdlAdapter(table)
        val d = DecoderProcess("$name dumphfdl", cmd, f, context.filesDir, log = { AppLog.d(it) }) { line -> onHfdlOut(adapter.adapt(line), adapter) }
        AppLog.i(
            "$name: dumphfdl on ${channels.size} HFDL frequencies, ${channels.first()}-${channels.last()} kHz, around ${HfdlSystemTable.khz(freqHz)} kHz " +
                "(system table ${table.version}), on ${f.description}, ${if (conn != null) "$tunerName tuner, $gainText, ${opts.ppm} ppm" else "debug"}",
        )
        // The card afresh before anything is taken: the note below stays on its warning line
        sondeCard.reset("")
        if (opts.unused.isNotEmpty()) {
            val note = "extra options ${opts.unused.joinToString(" ")}: not used for HFDL, which takes -p <ppm> and -g <dB|auto> only; left out"
            AppLog.w("$name: $note")
            sondeCard.take(SondeAdapter.Problem(note), System.currentTimeMillis())
        }
        d.start()
        hfdl = d
        hfdlProblem = null
        quickExits.reset()
        status { it.copy(device = if (conn != null) "$tunerName tuner, $gainText, HFDL ${channels.size} channels" else "playing back ${playback?.name} (debug)") }
    }

    /** What dumphfdl's line made: records to Kismet; a problem (a record outside the contract) to the card and Kismet */
    private fun onHfdlOut(outs: List<SondeAdapter.Out>, adapter: HfdlAdapter) {
        for (out in outs) {
            when (out) {
                is SondeAdapter.Record -> {
                    val s = session ?: return
                    val now = System.currentTimeMillis()
                    s.send(KismetV3.jsonreport(s.nextSeqno(), out.jsonType, now / 1000, (now % 1000) * 1000, out.json, if (useGps) PhoneGps.current() else null))
                    lines++
                    adapter.lastAircraft?.let { lastDecode = it }
                    if (now - lastUi > 1000) {
                        lastUi = now
                        val count = lines
                        status { it.copy(packets = count, lastPacketAt = now) }
                    }
                }
                // never a decoder line itself: the adapter's words only
                is SondeAdapter.Log -> AppLog.d("$name: ${out.text}")
                is SondeAdapter.Problem -> {
                    val now = System.currentTimeMillis()
                    sondeCard.take(out, now)
                    if (out.text != lastProblem || now - lastProblemAt > 60_000) {
                        lastProblem = out.text
                        lastProblemAt = now
                        AppLog.w("$name: ${out.text}")
                        session?.message("$name: ${out.text}", KismetV3.MSG_ERROR)
                    }
                }
                else -> {}
            }
        }
    }

    /** What kr-sonde's line said: records to Kismet, the rest to the card (SondeRunner retuned the dongle). */
    private fun onSondeOut(out: SondeAdapter.Out, adapter: SondeAdapter) {
        when (out) {
            is SondeAdapter.Record -> {
                val s = session ?: return
                val now = System.currentTimeMillis()
                s.send(KismetV3.jsonreport(s.nextSeqno(), out.jsonType, now / 1000, (now % 1000) * 1000, out.json, if (useGps) PhoneGps.current() else null))
                if (out.jsonType == SondeAdapter.JSON_TYPE) {
                    lines++
                    adapter.lastSonde?.let { lastDecode = it }
                    if (now - lastUi > 1000) {
                        lastUi = now
                        val count = lines
                        status { it.copy(packets = count, lastPacketAt = now) }
                    }
                }
            }
            is SondeAdapter.Tune -> AppLog.d("$name: the dongle to ${RtlPresets.mhz(out.hz)} MHz")
            is SondeAdapter.Status -> sondeCard.take(out, System.currentTimeMillis())
            is SondeAdapter.Log -> AppLog.d("$name: ${out.text}")
            is SondeAdapter.Problem -> {
                // a decoder kr-sonde could not start, or frames outside the contract's
                // frequencies, not sent: the card's warning line while recent, and
                // Kismet's messages, once a minute at most
                val now = System.currentTimeMillis()
                sondeCard.take(out, now)
                if (out.text != lastProblem || now - lastProblemAt > 60_000) {
                    lastProblem = out.text
                    lastProblemAt = now
                    AppLog.w("$name: ${out.text}")
                    session?.message("$name: ${out.text}", KismetV3.MSG_ERROR)
                }
            }
        }
    }

    /**
     * VDL2 or ACARS: the dongle's samples, or a recording, to dumpvdl2 or acarsdec (a
     * [DecoderProcess]), the dongle on [freqHz], a centre between the channels that keeps each off
     * its DC spike and within the decoder's reach. The program prints a JSON line a frame, which
     * [onAirbandLine] makes a record of. The dongle takes -p and -g of the extra options, and -T
     * (its bias-T, for an LNA); the decoder's options are the app's own. Under [life].
     */
    private fun openAirband(conn: UsbDeviceConnection?) {
        usb = conn  // the source's from here on, whatever fails below: stopAll closes it
        val lib = context.applicationInfo.nativeLibraryDir
        val program = airbandProgram(mode)
        val exe = File(lib, program)
        if (!exe.isFile || !exe.canExecute()) throw IOException("the ${mode.label} decoder $program is missing from the app ($lib)")
        val args = splitArgs(config.extraArgs)
        val opts = dongleOptions(args, sonde = false)
        opts.problem?.let { throw IOException(it) }
        val bias = "-T" in args
        val f: IqFeed = if (conn != null) {
            val r = IqReader.open(conn.fileDescriptor, freqHz, mode.sampleRate, gainTenths(), opts.ppm, bias)
            tunerName = r.tunerName
            DongleFeed(r) { AppLog.w("$name: $it") }
        } else {
            tunerName = "playback"
            val file = playback!!
            DongleFeed(IqReader.openFile(file.path, mode.sampleRate), "the recording ${file.name}") { AppLog.w("$name: $it") }
        }
        feed = f
        val cmd = airbandCommand(mode, exe.path, freqHz, channels)
        val tool = program.removePrefix("lib").removeSuffix(".so")
        val d = DecoderProcess("$name $tool", cmd, f, context.filesDir, log = { AppLog.d(it) }) { onAirbandLine(it) }
        AppLog.i("$name: " + cmd.joinToString(" ") { if (it == exe.path) tool else it } + " on ${f.description}, " +
            (if (conn != null) "$tunerName tuner, $gainText, ${opts.ppm} ppm" else "debug"))
        val unused = opts.unused.filter { it != "-T" }
        if (unused.isNotEmpty()) {
            val note = "extra options ${unused.joinToString(" ")}: not used for ${mode.label}, which takes -p <ppm>, " +
                "-g <dB|auto> and -T (the bias-T) only; left out"
            AppLog.w("$name: $note")
            sondeCard.take(SondeAdapter.Problem(note), System.currentTimeMillis())
        }
        skipped = 0
        quickExits.reset()
        d.start()
        airband = d
        sondeProblem = null
        val band = channels.joinToString(", ") { RtlPresets.mhz(it) } + " MHz"
        status { it.copy(device = if (conn != null) "$tunerName tuner, $gainText, $band" else "playing back ${playback?.name} (debug)") }
    }

    /**
     * A line of dumpvdl2 or acarsdec: a record to Kismet; a frame with nothing for Kismet counted;
     * a line the adapter refused (outside the contract) on the card, and to Kismet once a minute.
     */
    private fun onAirbandLine(line: String) {
        val now = System.currentTimeMillis()
        // an adapter that fails on a line refuses it: that line is lost, not the decoder's reader.
        // Exception, not RuntimeException: Android's org.json.JSONException is a checked one
        val adapted = try {
            adaptAirband(mode, line, now)
        } catch (e: Exception) {
            Datalink.Refused("a ${decoderName(mode)} line the app could not read (${e.javaClass.simpleName})")
        }
        when (val out = adapted) {
            is Datalink.Record -> {
                val s = session ?: return
                s.send(KismetV3.jsonreport(s.nextSeqno(), out.jsonType, now / 1000, (now % 1000) * 1000, out.json, if (useGps) PhoneGps.current() else null))
                lines++
                lastDecode = out.summary
                if (now - lastUi > 1000) {
                    lastUi = now
                    val count = lines
                    status { it.copy(packets = count, lastPacketAt = now) }
                }
            }
            is Datalink.Skipped -> skipped++
            is Datalink.Refused -> {
                val text = out.why
                sondeCard.take(SondeAdapter.Problem(text), now)
                if (text != lastProblem || now - lastProblemAt > 60_000) {
                    lastProblem = text
                    lastProblemAt = now
                    AppLog.w("$name: $text")
                    session?.message("$name: $text", KismetV3.MSG_ERROR)
                }
            }
        }
    }

    /**
     * Iridium: the dongle's samples, or a recording, to iridium-sniffer (IridiumRunner), whose
     * lines IridiumAdapter turns into the contract's records. Under [life].
     */
    private fun openIridium(conn: UsbDeviceConnection?) {
        usb = conn  // the source's from here on, whatever fails below: stopAll closes it
        val lib = context.applicationInfo.nativeLibraryDir
        if (IridiumRunner.missing(File(lib))) throw IOException("the Iridium decoder ${IridiumRunner.PROGRAM} is missing from the app ($lib)")
        val exe = File(lib, IridiumRunner.PROGRAM)
        val args = splitArgs(config.extraArgs)
        val opts = dongleOptions(args, sonde = true)
        opts.problem?.let { throw IOException(it) }
        // iridium-sniffer's own options, or the ones refused, before the dongle: named on the card
        // and in Kismet's open report, not an iridium-sniffer that exits at every start
        val own = IridiumRunner.options(args)
        own.problem?.let { throw IOException(it) }
        val bias = "-T" in args
        val f: IqFeed = if (conn != null) {
            val r = IqReader.open(conn.fileDescriptor, freqHz, mode.sampleRate, gainTenths(), opts.ppm, bias)
            tunerName = r.tunerName
            DongleFeed(r) { AppLog.w("$name: $it") }
        } else {
            tunerName = "playback"
            val file = playback!!
            DongleFeed(IqReader.openFile(file.path, mode.sampleRate), "the recording ${file.name}") { AppLog.w("$name: $it") }
        }
        feed = f
        val adapter = IridiumAdapter()
        val r = IridiumRunner(
            name, exe.path, freqHz, mode.sampleRate, own.own, f, adapter, context.filesDir, log = { AppLog.d(it) },
        ) { onIridiumOut(it, adapter) }
        AppLog.i("$name: " + r.command().joinToString(" ") { if (it == exe.path) "iridium-sniffer" else it } + " on ${f.description}, ${if (conn != null) "$tunerName tuner, $gainText" else "debug"}")
        r.start()
        iridium = r
        quickExits.reset()
        sondeCard.reset("listening at ${RtlPresets.mhz(freqHz)} MHz")
        sondeProblem = null
        status { it.copy(device = if (conn != null) "$tunerName tuner, $gainText, Iridium" else "playing back ${playback?.name} (debug)") }
    }

    /** What iridium-sniffer's line came to: records to Kismet, the rest to the card and the log. */
    private fun onIridiumOut(out: SondeAdapter.Out, adapter: IridiumAdapter) {
        when (out) {
            is SondeAdapter.Record -> {
                val s = session ?: return
                val now = System.currentTimeMillis()
                s.send(KismetV3.jsonreport(s.nextSeqno(), out.jsonType, now / 1000, (now % 1000) * 1000, out.json, if (useGps) PhoneGps.current() else null))
                if (out.jsonType != IridiumAdapter.ACTIVITY_TYPE) {
                    lines++
                    adapter.last?.let { lastDecode = it }
                    if (now - lastUi > 1000) {
                        lastUi = now
                        val count = lines
                        status { it.copy(packets = count, lastPacketAt = now) }
                    }
                }
            }
            is SondeAdapter.Status -> sondeCard.take(out, System.currentTimeMillis())
            is SondeAdapter.Log -> AppLog.d("$name: ${out.text}")
            is SondeAdapter.Problem -> {
                // records outside the contract, not sent: the card's warning line while recent,
                // and Kismet's messages, once a minute at most
                val now = System.currentTimeMillis()
                sondeCard.take(out, now)
                if (out.text != lastProblem || now - lastProblemAt > 60_000) {
                    lastProblem = out.text
                    lastProblemAt = now
                    AppLog.w("$name: ${out.text}")
                    session?.message("$name: ${out.text}", KismetV3.MSG_ERROR)
                }
            }
            is SondeAdapter.Tune -> {}  // iridium-sniffer does not move the dongle
        }
    }

    /**
     * Inmarsat Aero: the dongle's samples, or a recording, to kr-aero (AeroRunner), at 1.536 MS/s
     * on the card's centre, the bias-T on with -T (an active L-band antenna's LNA). A recording
     * plays through the native I/Q writer as a dongle's samples do. Under [life].
     */
    private fun openAero(conn: UsbDeviceConnection?) {
        usb = conn  // the source's from here on, whatever fails below: stopAll closes it
        val lib = context.applicationInfo.nativeLibraryDir
        val exe = File(lib, AeroRunner.PROGRAM)
        if (!exe.let { it.isFile && it.canExecute() }) throw IOException("the Inmarsat Aero program ${AeroRunner.PROGRAM} is missing from the app ($lib)")
        val args = splitArgs(config.extraArgs)
        val opts = dongleOptions(args, sonde = true)  // the other options are kr-aero's, which it checks
        opts.problem?.let { throw IOException(it) }
        val bias = "-T" in args
        val own = AeroRunner.aeroOptions(args)
        AeroRunner.leftOut(args).takeIf { it.isNotEmpty() }?.let {
            AppLog.w("$name: ${it.joinToString(" ")}: the app sets the rate and centre itself (the centre is the frequency field), and --audio is a test mode; left out")
        }
        // kr-aero's own word on its options, before the dongle: a refusal fails the open with it; a
        // check that could not be made (no answer in time on a busy phone, killed) is only logged
        AeroRunner.openFailure(AeroRunner.check(AeroRunner.command(exe.path, mode.sampleRate, freqHz, own))) { AppLog.w("$name: $it") }
            ?.let { throw IOException(it) }
        val f: IqFeed = if (conn != null) {
            val r = IqReader.open(conn.fileDescriptor, freqHz, mode.sampleRate, gainTenths(), opts.ppm, bias)
            tunerName = r.tunerName
            DongleFeed(r) { AppLog.w("$name: $it") }
        } else {
            tunerName = "playback"
            val file = playback!!
            DongleFeed(IqReader.openFile(file.path, mode.sampleRate), "the recording ${file.name}") { AppLog.w("$name: $it") }
        }
        feed = f
        val adapter = AeroAdapter()
        val r = AeroRunner(name, exe.path, mode.sampleRate, freqHz, own, f, adapter, context.filesDir, log = { AppLog.d(it) }) { onAeroOut(it, adapter) }
        AppLog.i("$name: " + r.command().joinToString(" ") { if (it == exe.path) "kr-aero" else it } + " on ${f.description}, ${if (conn != null) "$tunerName tuner, $gainText" + (if (bias) ", bias-T on" else "") else "debug"}")
        r.start()
        aero = r
        quickExits.reset()
        sondeCard.reset("listening on ${RtlPresets.mhz(freqHz)} MHz")
        sondeProblem = null
        status { it.copy(device = if (conn != null) "$tunerName tuner, $gainText, Inmarsat Aero" else "playing back ${playback?.name} (debug)") }
    }

    /** What kr-aero's line said: records to Kismet, the rest to the card. */
    private fun onAeroOut(out: AeroAdapter.Out, adapter: AeroAdapter) {
        val now = System.currentTimeMillis()
        when (out) {
            is AeroAdapter.Record -> {
                val s = session ?: return
                s.send(KismetV3.jsonreport(s.nextSeqno(), AeroAdapter.JSON_TYPE, now / 1000, (now % 1000) * 1000, out.json, if (useGps) PhoneGps.current() else null))
                lines++
                adapter.last?.let { lastDecode = it }
                if (now - lastUi > 1000) {
                    lastUi = now
                    val count = lines
                    status { it.copy(packets = count, lastPacketAt = now) }
                }
            }
            is AeroAdapter.Status -> sondeCard.take(SondeAdapter.Status(out.text), now)
            is AeroAdapter.Log -> AppLog.d("$name: ${out.text}")
            is AeroAdapter.Problem -> {
                // kr-aero's error, or a message outside the contract, not sent: the card's
                // warning line while recent, and Kismet's messages, once a minute at most
                sondeCard.take(SondeAdapter.Problem(out.text), now)
                if (out.text != lastProblem || now - lastProblemAt > 60_000) {
                    lastProblem = out.text
                    lastProblemAt = now
                    AppLog.w("$name: ${out.text}")
                    session?.message("$name: ${out.text}", KismetV3.MSG_ERROR)
                }
            }
        }
    }

    /** UAT or FLARM-band records the contract does not allow, which the poller kept from Kismet: on the card and to Kismet */
    private val refusals = Refusals(sondeCard, decoderName(mode), contractName(mode))

    /** Hands the in-process decoder's records to Kismet, ten times a second. Under [life]. */
    private fun startPoller() {
        val t = Thread({
            while (opened) {
                try {
                    Thread.sleep(100)
                } catch (_: InterruptedException) {
                    break
                }
                val r = receiver ?: break
                val s = session ?: break
                val frames = r.poll()
                if (frames.isEmpty()) continue
                val now = System.currentTimeMillis()
                val gps = if (useGps) PhoneGps.current() else null
                val send = sendable(mode, frames.asList()) { f, why ->
                    // kept from Kismet, and said why: on the card's warning line while recent, and
                    // in the log and Kismet's messages, once a minute at most
                    refusals.refuse(why, now)?.let {
                        AppLog.w("$name: $it: $f")
                        s.message("$name: $it", KismetV3.MSG_ERROR)
                    }
                }
                for (f in send) {
                    if (mode == RtlMode.ADSB) {
                        // capture_sdr_rtladsb_v2.c's record, byte for byte
                        s.send(KismetV3.jsonreport(s.nextSeqno(), "adsb", now / 1000, (now % 1000) * 1000, "{\"adsb\": \"$f\"}", gps))
                    } else {
                        s.send(KismetV3.jsonreport(s.nextSeqno(), jsonType(mode, f), now / 1000, (now % 1000) * 1000, f, gps))
                    }
                }
                // the card's "last:" and its time: of what Kismet got, not of a record kept from it
                if (send.isEmpty()) continue
                lines += send.size
                lastSummary(mode, send)?.let { lastDecode = it }
                if (now - lastUi > 1000) {
                    lastUi = now
                    val count = lines
                    status { it.copy(packets = count, lastPacketAt = now) }
                }
            }
        }, "${mode.tag}-$serial")
        t.isDaemon = true
        poller = t
        t.start()
    }

    /** Under [life]. */
    private fun startRtl433() {
        val exe = File(context.applicationInfo.nativeLibraryDir, "librtl_433.so")
        if (!exe.canExecute()) throw IOException("rtl_433 is missing from the app ($exe)")
        // A recording in place of the dongle: rtl_433 reads it itself, at its own speed, and ends;
        // the watchdog starts it again, so it loops
        val input = playback?.let { listOf("-r", it.path) } ?: run {
            val n = native ?: throw IOException("the dongle is not open")
            // a port of its own for this start of rtl_433, which takes its connection alone
            val port = n.listen()
            noteServer(n)
            status { it.copy(device = "$tunerName tuner, $gainText, serving rtl_433 on 127.0.0.1:$port") }
            listOf("-d", "rtl_tcp:127.0.0.1:$port")
        }
        val cmd = mutableListOf(exe.path)
        cmd += input
        cmd += listOf(
            "-f", freqHz.toString(), "-s", config.sampleRate.trim().ifEmpty { "1024k" },
            // -F log: rtl_433's own messages, which -F json alone keeps quiet, as text lines between the JSON
            "-F", "json", "-F", "log", "-M", "level", "-M", "protocol",
        )
        config.gainDb?.let { cmd += listOf("-g", fmt(it)) }  // a -g of the extra options, after it, wins
        // rtl_433's own decoders, and next to them (-X adds, it does not replace) the app's for the
        // fast Princeton remotes
        cmd += listOf("-X", PRINCETON_FLEX)
        cmd += splitArgs(config.extraArgs)  // last, so that the user's options win
        AppLog.i("$name: " + cmd.joinToString(" ") { if (it == exe.path) "rtl_433" else it })
        synchronized(stderrTail) { stderrTail.clear() }  // why this run ends is in its own lines
        val p = ProcessBuilder(cmd).directory(context.filesDir).start()
        process = p
        Thread({ readJson(p) }, "rtl433-out-$serial").apply { isDaemon = true }.start()
        Thread({ readStderr(p) }, "rtl433-err-$serial").apply { isDaemon = true }.start()
    }

    private fun readJson(p: Process) {
        try {
            p.inputStream.bufferedReader().forEachLine { line ->
                val l = line.trim()
                if (!l.startsWith("{")) {
                    logLine(l)
                    return@forEachLine
                }
                val s = session ?: return@forEachLine
                val now = System.currentTimeMillis()
                val record = withPrincetonId(l)
                s.send(KismetV3.jsonreport(s.nextSeqno(), "RTL433", now / 1000, (now % 1000) * 1000, record, if (useGps) PhoneGps.current() else null))
                lines++
                lastDecode = summary(record)
                if (now - lastUi > 1000) {
                    lastUi = now
                    val count = lines
                    status { it.copy(packets = count, lastPacketAt = now) }
                }
            }
        } catch (_: IOException) {
        }
    }

    /** "model id" of a decode, for the screen. */
    private fun summary(json: String): String {
        val model = Regex("\"model\"\\s*:\\s*\"([^\"]*)\"").find(json)?.groupValues?.get(1) ?: return "decoded"
        val devId = Regex("\"id\"\\s*:\\s*\"?([^,\"}]*)").find(json)?.groupValues?.get(1)?.trim()
        return "last: $model" + (devId?.let { " id $it" } ?: "")
    }

    private fun readStderr(p: Process) {
        try {
            p.errorStream.bufferedReader().forEachLine { logLine(it) }
        } catch (_: IOException) {
        }
    }

    /** A line of rtl_433's own: to the debug log, and kept for saying why it exited. */
    private fun logLine(raw: String) {
        // rtl_433 colours its log lines; the log screen shows plain text
        val line = raw.replace(Regex("\u001B\\[[0-9;]*m"), "").trim()
        if (line.isEmpty() || line.startsWith("Use \"-F log\"")) return
        synchronized(stderrTail) {
            stderrTail.addLast(line)
            while (stderrTail.size > 20) stderrTail.removeFirst()
        }
        AppLog.d("$name rtl_433: $line")
    }

    /** The sample rate and the signal level, measured, and what was decoded last, for the screen. */
    // Only the watchdog's thread reads and writes these
    private var statsAt = 0L
    private var statsLast = LongArray(6)
    /** The RtlNative, receiver or feed statsLast came from: a dongle opened again counts from 0 */
    private var statsSrc: Any? = null
    @Volatile private var lastDecode = ""

    private fun currentStats(): Pair<Any, LongArray>? {
        receiver?.let { return it to it.stats() }
        native?.let { return it to it.stats() }
        feed?.let { return it to it.stats() }
        pump?.let { return it to it.stats() }
        return null
    }

    private fun updateRate() {
        val now = System.currentTimeMillis()
        if (now - statsAt < 2000) return
        val (src, st) = currentStats() ?: return
        // A new baseline, not a rate, after the dongle was opened again (a reconnect) or closed under us
        if (src !== statsSrc || st[0] < statsLast[0]) {
            statsSrc = src
            statsAt = now
            statsLast = st
            return
        }
        val bytes = st[0] - statsLast[0]
        // A decoder program's feed: the rate is what reached the program, of what the dongle gave
        val fed = src is IqFeed && st.size > 2
        val delivered = if (fed) st[1] - statsLast[1] else bytes
        // 8-bit I and Q: two bytes a sample
        val ksps = delivered / 2.0 / ((now - statsAt) / 1000.0) / 1000.0
        val level = level(bytes, st[4] - statsLast[4], st[5] - statsLast[5])
        val behind = if (fed) dropWarning(bytes, st[2] - statsLast[2], mode) else null
        val decoded = when {
            mode == RtlMode.RADIOSONDE -> listOf(sondeCard.state, lastDecode).filter { it.isNotEmpty() }.joinToString(", ").ifEmpty { "scanning" }
            mode == RtlMode.IRIDIUM -> listOf(sondeCard.state, lastDecode).filter { it.isNotEmpty() }.joinToString(", ").ifEmpty { "nothing heard yet" }
            mode == RtlMode.AERO -> listOf(sondeCard.state, lastDecode).filter { it.isNotEmpty() }.joinToString(", ").ifEmpty { "listening" }
            lastDecode.isNotEmpty() -> lastDecode
            mode.airband && skipped > 0 -> "$skipped ground station frames, no aircraft yet"
            inProcess || mode.airband || mode == RtlMode.HFDL -> "no aircraft heard yet"
            else -> "nothing decoded yet"
        }
        val gain = if (playback != null) "debug" else gainText
        val rate = if (fed) "%.0f kS/s to ${decoderName(mode)}" else "%.0f kS/s"
        // the FLARM band: what the decoder kept back, so far (the bench reads it off the card)
        val kept = if (mode == RtlMode.FLARM) flarmKeptBack(st)?.let { "; $it" } ?: "" else ""
        val text = String.format(Locale.US, "%s tuner, %s, $rate%s, %s", tunerName, gain, ksps, level?.text ?: "", decoded) + kept
        // why the decoder program (kr-sonde, dumpvdl2, acarsdec, iridium-sniffer, kr-aero) last ended, until it has run 10 s again
        (sondes?.process ?: airband ?: iridium?.process ?: aero?.process)?.let { d ->
            if (sondeProblem != null && d.alive && System.nanoTime() - d.startedAt > 10_000_000_000L) sondeProblem = null
        }
        hfdl?.let { d ->
            if (hfdlProblem != null && d.alive && System.nanoTime() - d.startedAt > 10_000_000_000L) hfdlProblem = null
        }
        val warning = cardWarning(sondeProblem ?: hfdlProblem, sondeCard.error(now), behind, level, playback != null)
        status { it.copy(device = text, warning = warning) }
        statsAt = now
        statsLast = st
    }

    /**
     * The dongle stopped giving samples (librtlsdr's read failed) or left the bus, even for a
     * moment (its USB node changed): the connection fails, so that the reconnect opens the dongle
     * afresh once it is back, instead of rtl_433 being restarted against a handle that is dead.
     */
    private fun lost(session: KismetSession): Boolean {
        if (playback != null) {
            // no dongle in use; but a playback that stopped (its recording cut short, removed or
            // unreadable) says so, rather than a card at 0 kS/s and nothing heard
            val why = playbackStopped(playback, pump?.error, feed?.stats()?.get(3) ?: 0L) ?: return false
            iridium?.flush()  // Iridium's partial counts, while the connection is open
            session.fail("$name: $why")
            return true
        }
        val err = (receiver?.stats() ?: native?.stats() ?: feed?.stats())?.get(3) ?: 0L
        val now = System.currentTimeMillis()
        var gone = false
        if (now - presenceAt >= 1000) {
            presenceAt = now
            gone = UsbDevices.find(context, DeviceKind.RTL, serial)?.deviceName != openedName
        }
        if (err == 0L && !gone) return false
        iridium?.flush()  // Iridium's partial counts, while the connection is open
        session.fail(
            "$name: the dongle stopped delivering samples" + (if (err != 0L) " (librtlsdr error $err)" else "") +
                "; is it still plugged in?",
        )
        return true
    }

    override fun onWatchdog(session: KismetSession) {
        if (!opened) return
        updateRate()
        if (lost(session) || inProcess) return
        if (mode == RtlMode.RADIOSONDE) {
            val d = sondes ?: return
            try {
                val end = synchronized(life) { if (opened && !dead && !session.isClosed) d.watchdog() else null }
                if (end != null && end.fatal) {
                    session.fail("$name: ${end.why}")  // its options or programs: no restart cures that
                } else if (end != null) {
                    AppLog.w(end.why)
                    session.message("${end.why}; starting it again", KismetV3.MSG_ERROR)
                    // the card says why until kr-sonde has run a while again, and not what the
                    // last run said it did
                    sondeProblem = end.why
                    sondeCard.state = "kr-sonde exited, restarting"
                    status { it.copy(device = "kr-sonde exited, restarting", warning = end.why) }
                }
            } catch (e: IOException) {
                session.fail("$name: cannot start kr-sonde again: ${e.message}")
            }
            return
        }
        if (mode.airband) {
            val d = airband ?: return
            val tool = decoderName(mode)
            try {
                val why = synchronized(life) { if (opened && !dead && !session.isClosed) d.watchdog() else null } ?: return
                if (decoderEnded(session, d, tool, why, fatal = false)) {
                    sondeProblem = why
                    status { it.copy(device = "$tool exited, restarting", warning = why) }
                }
            } catch (e: IOException) {
                session.fail("$name: cannot start $tool again: ${e.message}")
            }
            return
        }
        if (mode == RtlMode.HFDL) {
            val d = hfdl ?: return
            try {
                val why = synchronized(life) { if (opened && !dead && !session.isClosed) d.watchdog() else null } ?: return
                if (decoderEnded(session, d, "dumphfdl", why, fatal = false)) {
                    hfdlProblem = why
                    status { it.copy(device = "dumphfdl exited, restarting", warning = why) }
                }
            } catch (e: IOException) {
                session.fail("$name: cannot start dumphfdl again: ${e.message}")
            }
            return
        }
        if (mode == RtlMode.IRIDIUM) {
            val d = iridium ?: return
            try {
                val end = synchronized(life) { if (opened && !dead && !session.isClosed) d.watchdog() else null } ?: return
                if (decoderEnded(session, d.process, "iridium-sniffer", end.why, end.fatal)) {
                    sondeProblem = end.why
                    sondeCard.state = "iridium-sniffer exited, restarting"
                    status { it.copy(device = "iridium-sniffer exited, restarting", warning = end.why) }
                }
            } catch (e: IOException) {
                session.fail("$name: cannot start iridium-sniffer again: ${e.message}")
            }
            return
        }
        if (mode == RtlMode.AERO) {
            val d = aero ?: return
            try {
                val end = synchronized(life) { if (opened && !dead && !session.isClosed) d.watchdog() else null } ?: return
                if (decoderEnded(session, d.process, "kr-aero", end.why, end.fatal)) {
                    sondeProblem = end.why
                    sondeCard.state = "kr-aero exited, restarting"
                    status { it.copy(device = "kr-aero exited, restarting", warning = end.why) }
                }
            } catch (e: IOException) {
                session.fail("$name: cannot start kr-aero again: ${e.message}")
            }
            return
        }
        native?.let { noteServer(it) }
        val p = process ?: return
        if (p.isAlive) return
        val now = System.nanoTime()
        if (nextStart == 0L) {
            val lines = synchronized(stderrTail) { stderrTail.toList() }
            val tail = lines.takeLast(3).joinToString(" | ")
            val why = "$name: rtl_433 exited with status ${p.exitValue()}" + if (tail.isNotEmpty()) " ($tail)" else ""
            if (playback != null) {
                AppLog.d("$why (the end of the recording)")  // which plays again: but see below
            } else {
                AppLog.w(why)
                session.message("$why; starting it again", KismetV3.MSG_ERROR)
                status { it.copy(device = "rtl_433 exited, restarting") }
            }
            nextStart = now + TimeUnit.SECONDS.toNanos(3)
            return
        }
        if (now < nextStart) return
        nextStart = 0L
        if (playback != null) {
            // A recording gone, cut short or that rtl_433 could not open fails the source, with
            // why, not an rtl_433 started again every 3 s: looked at now, 3 s after the exit, when
            // all that rtl_433 printed has been read
            val lines = synchronized(stderrTail) { stderrTail.toList() }
            rtl433PlaybackStopped(playback, lines, p.exitValue())?.let {
                AppLog.w("$name: $it")
                session.fail("$name: $it")
                return
            }
        }
        try {
            synchronized(life) {
                if (opened && !dead && !session.isClosed) startRtl433()
            }
        } catch (e: Exception) {
            session.fail("$name: cannot start rtl_433 again: ${e.message}")
        }
    }

    /**
     * A decoder program ([d], [tool]) ended, for [why] ([fatal]: its options, which no restart
     * cures): the source fails; the end of a debug playback's recording is only logged, and the
     * program plays it again; [QuickExits.LIMIT] quick ends in a row fail the source (a program
     * that cannot run on the phone, which a restart every 3 s, each with a Kismet error, would
     * only repeat). Either failure stops the source for good ([stoppedFor]): SourceRunner does
     * not connect it again, so a reopen cannot start the same program afresh with its count at 0.
     * True when it is started again after an end Kismet and the card are told of.
     */
    private fun decoderEnded(session: KismetSession, d: DecoderProcess, tool: String, why: String, fatal: Boolean): Boolean =
        when (endAction(fatal, playback != null, (System.nanoTime() - d.startedAt) / 1_000_000, quickExits)) {
            EndAction.FAIL -> {
                d.stop()
                stopFor(session, "$name: $why")
                false
            }
            EndAction.QUICK_FAIL -> {
                d.stop()
                stopFor(session, "$name: $tool ended ${quickExits.inARow} times in a row, each within " +
                    "${QuickExits.QUICK_MS / 1000} s of its start; the last: $why")
                false
            }
            EndAction.PLAYBACK -> {
                AppLog.d("$why (the end of the recording?)")
                false
            }
            EndAction.RESTART -> {
                AppLog.w(why)
                session.message("$why; starting it again", KismetV3.MSG_ERROR)
                true
            }
        }

    /**
     * Stopped from the phone, the connection still open: iridium-sniffer stops here, so that its
     * pending frames and the partial interval's iridium_activity reach Kismet before the
     * SHUTDOWN (stopAll, after the connection has closed, could no longer send them).
     */
    override fun onStopping(session: KismetSession) {
        synchronized(life) {
            iridium?.let {
                iridium = null
                it.stop()
            }
        }
    }

    /** The source stops for good, for [why]: set before the session fails, so that SourceRunner sees it when the connection ends */
    private fun stopFor(session: KismetSession, why: String) {
        stoppedFor = why
        status { it.copy(warning = why) }
        session.fail(why)
    }

    override fun onClosed(session: KismetSession) {
        synchronized(life) {
            stopAll()
            if (this.session === session) this.session = null
        }
    }

    /** Lets everything go: the decoders, the poller, the dongle and its USB connection. Under [life]. */
    private fun stopAll() = synchronized(life) {
        opened = false
        nextStart = 0L
        poller?.let {
            it.interrupt()
            it.join(1000)
        }
        poller = null
        process?.let { p ->
            p.destroy()  // SIGTERM: rtl_433 ends cleanly
            if (!p.waitFor(2, TimeUnit.SECONDS)) p.destroyForcibly()
        }
        process = null
        sondes?.stop()  // SIGTERM: kr-sonde stops its decoders
        sondes = null
        airband?.stop()
        airband = null
        hfdl?.stop()
        hfdl = null
        iridium?.stop()  // SIGTERM: iridium-sniffer ends cleanly, and keeps its FFTW plans
        iridium = null
        aero?.stop()
        aero = null
        pump?.stop()
        pump = null
        feed?.close()
        feed = null
        native?.close()
        native = null
        receiver?.close()
        receiver = null
        usb?.close()
        usb = null
    }

    /** The source's end: nothing opens the dongle again after this. */
    fun shutdown() {
        synchronized(life) {
            dead = true
            stopAll()
        }
        CaptureState.remove(id, this)
    }

    /**
     * What the card says of kr-sonde: what it does (its last status), and its last error while
     * that is recent. kr-sonde prints an error (dft_detect or a decoder it could not start: a fork
     * or pipe that failed, a program exec refused) and scans on, and its scan line, a fraction of a
     * millisecond later, is a status of its own: the card, which looks every 2 s, would never show
     * the error, only a peak that is never decoded. So the error stays on the warning line for
     * [keepMs], whatever kr-sonde says next, until a new start.
     */
    class SondeCard(private val keepMs: Long = 60_000) {
        @Volatile var state: String = ""
        @Volatile private var error: String? = null
        @Volatile private var errorAt = 0L

        fun take(out: SondeAdapter.Out, now: Long) {
            when (out) {
                is SondeAdapter.Status -> state = out.text
                is SondeAdapter.Problem -> {
                    error = out.text
                    errorAt = now
                }
                else -> {}
            }
        }

        /** kr-sonde's last error, while it is under [keepMs] old */
        fun error(now: Long): String? = error?.takeIf { now - errorAt < keepMs }

        /** A new start: what it does, and no error yet */
        fun reset(state: String) {
            this.state = state
            error = null
        }
    }

    /**
     * Records of an in-process decoder that its adapter refused (UAT: outside the uat978 contract,
     * the FLARM band: outside its contract), as the radiosondes' Problem is told: each on [card]'s
     * warning line while recent, with the count so far; and, at most once every [everyMs], the
     * text for the log and Kismet. [what] names the records ("UAT"), [contract] the contract.
     */
    class Refusals(
        private val card: SondeCard,
        private val what: String = "UAT",
        private val contract: String = "the uat978 contract",
        private val everyMs: Long = 60_000,
    ) {
        @Volatile var count = 0L
            private set
        private var saidAt: Long? = null

        /** A record refused for [why] at [now]: the text to tell the log and Kismet, or null within [everyMs] of the last. */
        fun refuse(why: String, now: Long): String? {
            count++
            val text = "$count $what record${if (count == 1L) "" else "s"} not sent (outside $contract): $why"
            card.take(SondeAdapter.Problem(text), now)
            saidAt?.let { if (now - it < everyMs) return null }
            saidAt = now
            return text
        }
    }

    /**
     * -p and -g of the extra options as the app's own decoders take them (radiosondes, UAT,
     * ADS-B): [ppm] in effect; [problem], why they are refused (null: none); [unused], the other
     * options, which UAT and ADS-B do not take (none for radiosondes: those are kr-sonde's).
     */
    class DongleOptions(val ppm: Int, val problem: String?, val unused: List<String>)

    /** The level of the samples a dongle gave over a while, and what to say of it. */
    class Level(val rms: Double, val clippedPercent: Double) {
        val text: String get() = String.format(Locale.US, ", level %.0f, clipping %.1f%%", rms, clippedPercent)
        val warning: String?
            get() = when {
                clippedPercent > 1.0 -> "The signal clips: lower the gain"
                rms < 3.0 -> "The signal is very weak: raise the gain"
                else -> null
            }
    }

    /**
     * A decoder's runs that ended within [QUICK_MS] of their start, in a row: [LIMIT] of them
     * and the source fails (a program that cannot run on the phone, or a configuration it
     * refuses, which a restart every 3 s would only repeat, with a Kismet message each time).
     * A run that lasted longer starts the count again.
     */
    class QuickExits {
        @Volatile var inARow = 0; private set

        fun reset() { inARow = 0 }

        /** A run that lasted [ranMs] ended: true when it makes [LIMIT] quick ones in a row */
        fun ended(ranMs: Long): Boolean {
            inARow = if (ranMs < QUICK_MS) inARow + 1 else 0
            return inARow >= LIMIT
        }

        companion object {
            const val QUICK_MS = 10_000L
            const val LIMIT = 5
        }
    }

    /** What the watchdog does about a decoder program's end ([endAction]) */
    enum class EndAction { FAIL, QUICK_FAIL, PLAYBACK, RESTART }

    companion object {
        const val ADSB_FREQ_HZ = 1_090_000_000L

        /**
         * A decoder program's run of [ranMs] ended: [fatal] (its options) fails the source; in a
         * debug [playback] it is the end of the recording, played again, and not counted; else
         * [quick] counts it, and the [QuickExits.LIMIT]th quick end in a row fails the source.
         */
        fun endAction(fatal: Boolean, playback: Boolean, ranMs: Long, quick: QuickExits): EndAction = when {
            fatal -> EndAction.FAIL
            playback -> EndAction.PLAYBACK
            quick.ended(ranMs) -> EndAction.QUICK_FAIL
            else -> EndAction.RESTART
        }

        /** The source's name in Kismet: the card's, or <node>-<mode's tag>-<serial> */
        fun sourceName(config: RtlConfig, nodeName: String, serial: String): String =
            config.name.ifBlank { "$nodeName-${config.rtlMode.tag}-$serial" }

        /**
         * Why a recording cannot be played back, for the card; null when it can. One shorter than
         * a dongle buffer ([FilePump.MIN_RECORDING]) has too few samples to pace: it would be read
         * again for every few bytes.
         */
        fun playbackProblem(file: File): String? = when {
            !file.isFile -> "the recording $file is not there"
            file.length() < FilePump.MIN_RECORDING -> FilePump.tooShort(file.path, file.length())
            else -> null
        }

        /**
         * Why a debug playback stopped while it ran, or null while it plays: its recording cut
         * short, removed or unreadable. [pumpError]: the in-process playback's (ADS-B, UAT, a
         * [FilePump]); [nativeError]: the native I/Q writer's last error (radiosondes: a negative
         * errno), 0 for none.
         */
        fun playbackStopped(file: File, pumpError: String?, nativeError: Long): String? {
            if (pumpError == null && nativeError == 0L) return null
            val why = playbackProblem(file) ?: pumpError ?: "it could not be read (error ${-nativeError})"
            return "the playback of ${file.name} stopped: $why"
        }

        /**
         * Why an rtl_433 that played a debug playback's recording (-r) ended, when it cannot play
         * again: the recording gone or too short now, one rtl_433 could not open (unreadable: it
         * logs "Opening file ... failed!" and still exits 0) or whose format, read from its name,
         * it cannot take ("Input format invalid", and exit 0 too), or an rtl_433 that exited with
         * an error (1-127: an option it refuses, -R 999), which a restart does not cure; null for
         * the end of a recording, which plays again, and for a signal (128 and up: killed).
         * [lines]: what that rtl_433 printed of its own; [status]: its exit status.
         */
        fun rtl433PlaybackStopped(file: File, lines: List<String>, status: Int = 0): String? {
            val why = playbackProblem(file)
                ?: lines.lastOrNull { it.contains("Opening file") && it.contains("failed") }?.let { "rtl_433 could not read it ($it)" }
                ?: lines.lastOrNull { it.contains("Input format invalid") }?.let { "rtl_433 cannot read its format, as its name gives it ($it)" }
                ?: if (status in 1..127) {
                    "rtl_433 exited with status $status" + lines.takeLast(3).joinToString(" | ").let { if (it.isEmpty()) "" else " ($it)" }
                } else {
                    return null
                }
            return "the playback of ${file.name} stopped: $why"
        }

        /**
         * Of the in-process decoder's records ([frames], ADS-B, UAT or the FLARM band), those
         * Kismet is sent: for UAT and the FLARM band, those their contract allows; each other one
         * is told to [refuse] with why.
         */
        fun sendable(mode: RtlMode, frames: List<String>, refuse: (String, String) -> Unit): List<String> {
            if (mode == RtlMode.ADSB) return frames
            val problem: (String) -> String? = if (mode == RtlMode.FLARM) FlarmAdapter::problem else UatAdapter::problem
            return frames.filter { f -> problem(f)?.let { refuse(f, it); false } ?: true }
        }

        /** The JSON type Kismet gets an in-process decoder's record as: the FLARM band's, the record's "protocol" */
        fun jsonType(mode: RtlMode, record: String): String =
            if (mode == RtlMode.FLARM) FlarmAdapter.jsonType(record) ?: mode.jsonType else mode.jsonType

        /** The card's "last:" line for the records sent in one poll: of the last one sent. */
        fun lastSummary(mode: RtlMode, sent: List<String>): String? {
            val last = sent.lastOrNull() ?: return null
            return when (mode) {
                RtlMode.ADSB -> adsbSummary(last)
                RtlMode.FLARM -> FlarmAdapter.summary(last)
                else -> UatAdapter.summary(last)
            }
        }

        /**
         * The decoder's name, for the card and the log: the in-process decoder's (ADS-B, UAT, the
         * FLARM band), or the program a decoder-process mode runs
         */
        fun decoderName(mode: RtlMode): String = when (mode) {
            RtlMode.RTL433 -> "rtl_433"
            RtlMode.ADSB -> "ADS-B"
            RtlMode.UAT978 -> "UAT"
            RtlMode.FLARM -> "FLARM-band"
            RtlMode.RADIOSONDE -> "kr-sonde"
            RtlMode.VDL2 -> "dumpvdl2"
            RtlMode.ACARS -> "acarsdec"
            RtlMode.HFDL -> "dumphfdl"
            RtlMode.IRIDIUM -> "iridium-sniffer"
            RtlMode.AERO -> "kr-aero"
        }

        private fun contractName(mode: RtlMode): String =
            if (mode == RtlMode.FLARM) "the FLARM-band contract" else "the uat978 contract"

        /**
         * The card's warning line: why kr-sonde last ended, its last error while recent, samples
         * lost, and the level's advice on the gain; not that one for a debug playback, which has
         * no gain to change (the level is the recording's).
         */
        fun cardWarning(ended: String?, error: String?, behind: String?, level: Level?, playback: Boolean): String =
            listOfNotNull(ended, error, behind, if (playback) null else level?.warning).joinToString("; ")

        /** VDL2's and ACARS's program in the app's native library directory */
        fun airbandProgram(mode: RtlMode): String = "lib${decoderName(mode)}.so"

        /**
         * The command line of dumpvdl2 (VDL2) or acarsdec (ACARS) at [exe]: the dongle's 8-bit I/Q
         * on stdin at the mode's sample rate, centred on [centreHz]; [channels] the frequencies;
         * a JSON line a frame on stdout. dumpvdl2's 1.05 MS/s is 10 times its 105 kS/s; acarsdec
         * opens its input by a path, so it is given its stdin's as /proc/self/fd/0 (Android need
         * not have /dev/stdin; the app opens its pipes for the decoders the same way, IqFeed), and
         * needs -T to stamp each frame with the time.
         */
        fun airbandCommand(mode: RtlMode, exe: String, centreHz: Long, channels: List<Long>): List<String> {
            fun mhz(hz: Long) = String.format(Locale.US, "%.6f", hz / 1e6)
            return when (mode) {
                RtlMode.VDL2 -> listOf(
                    exe, "--iq-file", "-", "--sample-format", "U8", "--oversample", "10",
                    "--centerfreq", centreHz.toString(), "--output", "decoded:json:file:path=-",
                ) + channels.map { it.toString() }
                RtlMode.ACARS -> listOf(
                    exe, "-T", "--output", "json:file:path=-",
                    "--iqfile", "file=/proc/self/fd/0,sr=${mode.sampleRate},format=U8", "-c", mhz(centreHz),
                ) + channels.map { mhz(it) }
                else -> throw IllegalArgumentException("$mode has no airband decoder")
            }
        }

        /** What a line of [mode]'s decoder gives Kismet: a record, a frame with nothing for it, or why not */
        fun adaptAirband(mode: RtlMode, line: String, now: Long): Datalink.Out =
            if (mode == RtlMode.VDL2) Vdl2Adapter.adapt(line) else AcarsAdapter.adapt(line, now)

        /** The source definition offered to Kismet, as its own helpers write it */
        fun definition(mode: RtlMode, serial: String, name: String): String = "${mode.sourceType}-$serial:name=$name"

        /** The channel Kismet shows: "1090MHz", "978MHz", or the frequency as "%4.6fMHz" (a radiosonde dongle's first window) */
        fun channelName(mode: RtlMode, hz: Long): String = when (mode) {
            RtlMode.ADSB -> "1090MHz"
            RtlMode.UAT978 -> "978MHz"
            else -> String.format(Locale.US, "%4.6fMHz", hz / 1e6)
        }

        /**
         * A flex decoder for the Princeton PT2262 and EV1527 remotes whose oscillator runs faster
         * than rtl_433's own "Generic Remote" decoder takes (464 and 1404 us, give or take 200):
         * 350 and 1045 us pulses, 25 bits with the sync, short pulse 0 (invert). Measured from a
         * remote Mayhem decodes as "Princeton", which rtl_433 alone did not decode at all.
         */
        const val PRINCETON_MODEL = "Princeton"
        const val PRINCETON_FLEX = "n=$PRINCETON_MODEL,m=OOK_PWM,s=350,l=1045,r=5000,g=1300,t=200,bits>=24,invert"

        /**
         * A Princeton decode of the flex decoder, as Kismet's rtl433 phy needs it: Kismet tells
         * devices apart by "model" and "id", and a flex decoder gives no id. An EV1527's 20-bit
         * address is its id (as Mayhem shows it, e.g. 42A98), and the 4 bits after it the button.
         * A PT2262 sends trits as bit pairs (0 = 00, 1 = 11, float = 01, never 10): its first 8
         * trits (16 bits) are the address, the 4 after them (8 bits) the buttons, which would
         * otherwise reach into a 20-bit id and make each button a device of its own. The first
         * 16 bits are the same for every button of either chip, so a remote is always read the
         * same way. Other records are passed on as they are.
         */
        fun withPrincetonId(json: String): String {
            if (!json.contains(PRINCETON_MODEL)) return json
            return try {
                val o = JSONObject(json)
                if (o.optString("model") != PRINCETON_MODEL || o.has("id")) return json
                // The first row that holds a whole frame: a stray pulse before the frame makes a
                // row of its own (0 or 1 bits) ahead of it, and one just before it glues a bit to
                // its front (26 bits, all shifted), which must not give an id
                val rows = o.optJSONArray("rows") ?: return json
                val row = (0 until rows.length()).mapNotNull { rows.optJSONObject(it) }
                    .firstOrNull { it.optInt("len") in 24..25 && it.optString("data").length >= 6 } ?: return json
                val data = row.optString("data")
                val address = data.substring(0, 4).toInt(16)
                val pt2262 = (0 until 8).none { (address shr (14 - 2 * it)) and 3 == 2 }
                if (pt2262) {
                    o.put("id", data.substring(0, 4).uppercase(Locale.US))
                    o.put("button", data.substring(4, 6).toInt(16))
                } else {
                    o.put("id", data.substring(0, 5).uppercase(Locale.US))
                    o.put("button", data.substring(5, 6).toInt(16))
                }
                o.toString()
            } catch (e: JSONException) {
                json
            } catch (e: NumberFormatException) {
                json
            }
        }

        /**
         * kr-sonde's options that the app sets itself, each with its value: where its programs
         * are, the dongle's rate, the windows (the card's frequency field) and the window the
         * dongle is on. Given again on the card, kr-sonde would take the card's (the last one
         * wins): told a window the dongle is not on, every frequency, and every iMet-4 name made
         * of one, would be wrong; at another rate nothing would decode.
         */
        val APP_OWNED_SONDE_OPTIONS = setOf("--bin", "--rate", "--windows", "--center")

        /**
         * kr-sonde's options of the card's extra options: all but the dongle's own, -p <ppm>,
         * -g <gain> and -T (the bias-T), but those the app sets itself ([APP_OWNED_SONDE_OPTIONS]),
         * and but --nodrop. That one is for recordings read as fast as kr-sonde reads them (the PC
         * tests); in the app the samples come at the dongle's pace, a playback's too, and a
         * kr-sonde that waited for a slow decoder would only make the I/Q ring overflow, and wait
         * up to --stall s for a decoder that stopped reading.
         */
        fun sondeOptions(args: List<String>): List<String> {
            val own = mutableListOf<String>()
            var i = 0
            while (i < args.size) {
                when (args[i]) {
                    "-p", "-g" -> i++
                    in APP_OWNED_SONDE_OPTIONS -> i++
                    "-T", "--nodrop" -> {}
                    else -> own += args[i]
                }
                i++
            }
            return own
        }

        /**
         * -p <ppm> and -g <dB|auto> of [args] as the app's own decoders read them, the last of each
         * as rtl_433 does. A -p that is not a whole number of ppm (rtl_433's atoi takes 12 of
         * "12.5"; librtlsdr's correction is whole ppm), a -g that is neither a number of dB nor
         * "auto", or either one with no value, is refused: the dongle is not opened on a correction
         * or gain other than the card says. [sonde]: radiosondes, whose other options are kr-sonde's
         * (it checks them); else UAT or ADS-B, which take no others ([DongleOptions.unused]).
         */
        fun dongleOptions(args: List<String>, sonde: Boolean): DongleOptions {
            var ppm: String? = null
            var gain: String? = null
            val problems = mutableListOf<String>()
            val unused = mutableListOf<String>()
            var i = 0
            while (i < args.size) {
                val a = args[i]
                when {
                    a == "-p" || a == "-g" -> {
                        if (i + 1 < args.size) {
                            if (a == "-p") ppm = args[i + 1] else gain = args[i + 1]
                            i++
                        } else {
                            problems += "$a in the extra options has no value"
                        }
                    }
                    sonde -> {}  // kr-sonde's, or the app's own (sondeOptions, appOwnedSondeOptions)
                    else -> unused += a
                }
                i++
            }
            val p = ppm?.toIntOrNull()
            if (ppm != null && p == null) problems += "-p $ppm in the extra options: the frequency correction is a whole number of ppm (-p 12)"
            gain?.let { v ->
                val d = v.toDoubleOrNull()
                if (!v.equals("auto", true) && (d == null || !d.isFinite() || d < 0)) {
                    problems += "-g $v in the extra options: the gain is a number of dB (-g 40), or auto"
                }
            }
            return DongleOptions(p ?: 0, problems.takeIf { it.isNotEmpty() }?.joinToString("; "), unused)
        }

        /** The options of [args] that [sondeOptions] leaves out because the app sets them itself, with their values */
        fun appOwnedSondeOptions(args: List<String>): List<String> {
            val left = mutableListOf<String>()
            var i = 0
            while (i < args.size) {
                if (args[i] in APP_OWNED_SONDE_OPTIONS) {
                    left += args[i]
                    if (i + 1 < args.size) left += args[i + 1]
                    i++
                }
                i++
            }
            return left
        }

        /**
         * What to say of the samples a decoder program lost over a while, because it fell behind
         * (the I/Q ring was full: the phone too slow for it), of [bytesIn] from the dongle; null for
         * none worth saying. Samples thrown away on purpose (a retune) are not counted in [dropped].
         */
        fun dropWarning(bytesIn: Long, dropped: Long, mode: RtlMode = RtlMode.RADIOSONDE): String? {
            if (bytesIn <= 0 || dropped <= 0) return null
            val percent = 100.0 * dropped / bytesIn
            if (percent < 0.1) return null
            val cure = when (mode) {
                RtlMode.RADIOSONDE -> "fewer channels at once (--max-channels 2) or a faster phone"
                RtlMode.VDL2, RtlMode.ACARS -> "fewer channels or a faster phone"
                RtlMode.IRIDIUM -> "a higher threshold (-d 20) or a faster phone"
                RtlMode.AERO -> "fewer channels (--no-10500, or a shorter --channels) or a faster phone"
                else -> "a faster phone"
            }
            return String.format(Locale.US, "%s falls behind: %.1f%% of the samples dropped; %s", decoderName(mode), percent, cure)
        }

        /** The level from the bytes, the clipped bytes and the sum of squares of a while; null without samples. */
        fun level(bytes: Long, clipped: Long, sumsq: Long): Level? =
            if (bytes <= 0) null else Level(sqrt(sumsq.toDouble() / bytes), 100.0 * clipped / bytes)

        private fun fmt(db: Double): String = if (db == Math.floor(db)) db.toLong().toString() else db.toString()

        /**
         * Kismet's SDR helpers' uuid: "%08X-0000-0000-0000-0000%08X" from the Adler-32 of the
         * helper's name and of the dongle's manufacturer, product and serial strings.
         */
        fun kismetUuid(manufacturer: String, product: String, serial: String, helper: String = "kismet_cap_sdr_rtl433"): String {
            fun adler(s: String) = Adler32().apply { update(s.toByteArray(Charsets.UTF_8)) }.value
            return String.format(Locale.US, "%08X-0000-0000-0000-0000%08X", adler(helper), adler(manufacturer + product + serial))
        }

        /** 433.92M, 433920000, 868.3MHz, 315000k: Hz, or null. */
        fun parseHz(text: String): Long? {
            val m = Regex("^\\s*([0-9]+(?:\\.[0-9]+)?)\\s*([kKmMgG]?)(?:[hH][zZ])?\\s*$").find(text) ?: return null
            val v = m.groupValues[1].toDouble()
            val mult = when (m.groupValues[2].lowercase()) { "k" -> 1e3; "m" -> 1e6; "g" -> 1e9; else -> 1.0 }
            val hz = Math.round(v * mult)
            return if (hz in 1_000_000L..6_000_000_000L) hz else null
        }

        /**
         * Whether rtl_433's options turn the bias-T on: its -t settings (the last -t, as rtl_433
         * takes them) have a biastee that turns it on, read as rtl_433 reads it (sdr.c
         * kwargs_match, atobv(val, 1)): the key exactly, "biastee" alone is on, a value of
         * true/yes/on/enable or a non-zero number is on, anything else (0, off, no) is off, and
         * the last biastee is the one that stays. Only then may the app's rtl_tcp server turn it on.
         */
        fun rtl433BiasTee(args: List<String>): Boolean {
            var settings: String? = null
            var i = 0
            while (i < args.size) {
                val a = args[i]
                if (a == "-t" && i + 1 < args.size) settings = args[++i]
                else if (a.startsWith("-t") && a.length > 2) settings = a.substring(2)
                i++
            }
            val items = settings?.split(',') ?: return false
            var on = false
            for ((n, item) in items.withIndex()) {
                val t = item.trimStart(' ', '\t')
                if (!t.startsWith("biastee")) continue
                val after = t.substring("biastee".length).trimStart(' ', '\t')
                on = when {
                    after.isEmpty() -> true
                    // rtl_433's value runs to the end of the settings, the other settings too
                    after.startsWith("=") -> atobv((listOf(after.substring(1)) + items.drop(n + 1)).joinToString(","))
                    else -> continue  // another key (biasteeX): rtl_433 does not take it as biastee
                }
            }
            return on
        }

        /** rtl_433's atobv(arg, 1) for a value that is there: true/yes/on/enable, else C's atoi != 0. */
        private fun atobv(v: String): Boolean {
            if (listOf("true", "yes", "on", "enable").any { it.equals(v, ignoreCase = true) }) return true
            val m = Regex("^[ \t\n\r\u000b\u000c]*([+-]?)0*([0-9]*)").find(v) ?: return false
            return m.groupValues[2].isNotEmpty()  // atoi: digits after the leading zeros, so not 0
        }

        /** Extra rtl_433 arguments, split at white space, with "double quoted" words kept together. */
        fun splitArgs(text: String): List<String> =
            Regex("\"([^\"]*)\"|(\\S+)").findAll(text).map { it.groupValues[1].ifEmpty { it.groupValues[2] } }.toList()

        /**
         * "DF17 ICAO 4X1234" of an ADS-B frame "*8d...;", for the screen; null for a frame whose
         * address is not in the clear (only DF11, 17 and 18 carry it).
         */
        fun adsbSummary(frame: String): String? {
            val hex = frame.trim('*', ';')
            if (hex.length < 8) return null
            val df = (hex.substring(0, 2).toIntOrNull(16) ?: return null) shr 3
            if (df != 11 && df != 17 && df != 18) return null
            return "last: DF$df ICAO ${hex.substring(2, 8).uppercase()}"
        }

        /**
         * What the FLARM-band decoder kept from Kismet since the dongle opened, from its stats
         * (FlarmReceiver.stats: 6 packets withheld, 7 OGN packets unverified, 8 CRC or FEC
         * failures), for the card: "kept back: 90 withheld (NoTrack, encrypted, other kinds), 150 OGN
         * unverified, 3 failed CRC"; null while there is none.
         */
        fun flarmKeptBack(stats: LongArray): String? {
            if (stats.size < FlarmReceiver.STATS) return null
            val parts = listOfNotNull(
                stats[6].takeIf { it > 0 }?.let { "$it withheld (NoTrack, encrypted, other kinds)" },
                stats[7].takeIf { it > 0 }?.let { "$it OGN unverified (not sent)" },
                stats[8].takeIf { it > 0 }?.let { "$it failed CRC" },
            )
            return if (parts.isEmpty()) null else "kept back: " + parts.joinToString(", ")
        }
    }
}
