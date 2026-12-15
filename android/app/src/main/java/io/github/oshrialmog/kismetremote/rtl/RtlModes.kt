package io.github.oshrialmog.kismetremote.rtl

import io.github.oshrialmog.kismetremote.RtlConfig
import io.github.oshrialmog.kismetremote.source.RtlSource
import java.util.Locale

/**
 * What a dongle does: its decoder, and the kind of Kismet source it is. A preset picks one, with
 * its frequency: rtl_433's presets and a custom frequency are [RTL433] (1090 MHz excepted, which
 * has always meant ADS-B), the others are a decoder of their own.
 *
 * - [RTL433]: rtl_433, a program of its own fed by the app's rtl_tcp server; an rtl433 source.
 * - [ADSB]: Mode S on 1090 MHz, demodulated in the app (native/adsb.c); an rtladsb source.
 * - [UAT978]: UAT on 978 MHz, decoded in the app (native/uat.c: dump978); an rtladsb source whose
 *   records are of the JSON type "uat978", which needs this project's ADS-B extension
 *   (kismet/phy_adsb_ext.cc).
 * - [FLARM]: the FLARM band (868 MHz in Europe, or 916.2 MHz in the 902-928 MHz band), decoded
 *   in the app (native/flarm.c): ADS-L, OGNTP and the FLARM clear header on up to four channels at
 *   once; an rtladsb source whose records are of the JSON types "adsl", "ogn" and "flarm" (the
 *   record's "protocol"), which need this project's ADS-B extension (kismet/phy_adsb_ext.cc).
 *   [jsonType] is "flarm" for the mode; each record goes as its own.
 * - [RADIOSONDE]: radiosondes on 400-406 MHz: kr-sonde, a program of its own fed the dongle's
 *   samples (the decoder-process framework), runs rs1729's decoders; an rtl433 source whose
 *   records are of the JSON type "RADIOSONDE", which needs this project's RADIOSONDE phy
 *   (kismet/phy_radiosonde.cc).
 * - [VDL2]: VDL Mode 2 on 136.650-136.975 MHz: dumpvdl2, a program of its own fed the dongle's
 *   samples (the decoder-process framework); an rtladsb source whose records are of the JSON
 *   type "vdl2", which needs this project's ADS-B extension (kismet/phy_adsb_ext.cc).
 * - [ACARS]: VHF ACARS on 129-132 MHz: acarsdec, likewise; JSON type "acars", on an rtladsb source.
 * - [HFDL]: HFDL, aircraft's HF data link (2-22 MHz): dumphfdl (libdumphfdl.so), a program of its
 *   own fed the dongle's samples at 250 kS/s, decodes every HFDL channel of the window at once;
 *   an rtladsb source whose records are of the JSON types "hfdl" (aircraft) and "hfdl_gs" (ground
 *   stations), which need this project's ADS-B extension (kismet/phy_adsb_ext.cc). HF: an RTL-SDR
 *   Blog V4 (R828D) or V4 Lite (an R820T, known by its USB strings) through its upconverter,
 *   which librtlsdr switches in below 28.8 MHz; a Blog V3 (R820T) by direct sampling on the Q
 *   branch, which native/iqsrc.c turns on below 24 MHz; a generic R820T dongle without the
 *   Q-branch input hears nothing there.
 * - [IRIDIUM]: Iridium's satellites and the ACARS of aircraft that use it, 1625.5 MHz +-1.2 MHz:
 *   iridium-sniffer, a program of its own fed the dongle's samples (the decoder-process
 *   framework); an rtladsb source whose records are of the JSON types "satcom" (this project's
 *   ADS-B extension), "iridium_sat" and "iridium_activity" (this project's IRIDIUM phy,
 *   kismet/phy_iridium.cc).
 * - [AERO]: Inmarsat Aero on 1545 MHz: kr-aero, a program of its own fed the dongle's samples
 *   (the decoder-process framework), runs JAERO's demodulators on every channel of the plan; an
 *   rtladsb source whose records are of the JSON type "satcom", which needs this project's
 *   ADS-B extension (kismet/phy_adsb_ext.cc).
 */
enum class RtlMode(
    /** As RtlConfig stores it */
    val key: String,
    /** The card's line next to the switch */
    val label: String,
    /** Kismet's source type */
    val sourceType: String,
    /** In the source's automatic name, <node>-<tag>-<serial> */
    val tag: String,
    /** The Kismet capture helper whose uuid the source takes, for the same dongle */
    val helper: String,
    /**
     * The JSON record type Kismet gets; of a mode that sends several, its main one (Iridium's
     * "satcom": IridiumAdapter.TYPES has all three)
     */
    val jsonType: String,
    /** The sample rate the dongle runs at, S/s; 0: the card's (rtl_433's -s) */
    val sampleRate: Int,
) {
    RTL433("rtl433", "rtl_433", "rtl433", "rtl433", "kismet_cap_sdr_rtl433", "RTL433", 0),
    ADSB("adsb", "ADS-B (aircraft)", "rtladsb", "adsb", "kismet_cap_sdr_rtladsb", "adsb", 2_000_000),
    UAT978("uat978", "UAT 978 MHz (aircraft, US only)", "rtladsb", "uat", "kismet_cap_sdr_rtladsb", "uat978", 2_083_334),
    RADIOSONDE("radiosonde", "Radiosondes", "rtl433", "sonde", "kismet_cap_sdr_rtl433", "RADIOSONDE", 2_400_000),
    // dumpvdl2 takes 105 kS/s a channel times its oversampling (10); acarsdec 12 kS/s times 80
    VDL2("vdl2", "VDL Mode 2 (aircraft datalink)", "rtladsb", "vdl2", "kismet_cap_sdr_rtladsb", "vdl2", 1_050_000),
    ACARS("acars", "VHF ACARS (aircraft datalink)", "rtladsb", "acars", "kismet_cap_sdr_rtladsb", "acars", 960_000),
    FLARM("flarm", "FLARM/OGN/ADS-L (aircraft)", "rtladsb", "flarm", "kismet_cap_sdr_rtladsb", "flarm", 2_000_000),
    HFDL("hfdl", "HFDL (aircraft, HF data link)", "rtladsb", "hfdl", "kismet_cap_sdr_rtladsb", "hfdl", 250_000),
    IRIDIUM("iridium", "Iridium (satellites, aircraft ACARS)", "rtladsb", "iridium", "kismet_cap_sdr_rtladsb", "satcom", 2_400_000),
    AERO("aero", "Inmarsat Aero (aircraft via satellite)", "rtladsb", "aero", "kismet_cap_sdr_rtladsb", "satcom", 1_536_000),
    ;

    /** A datalink mode: a list of channels in the frequency field, decoded by a program of its own */
    val airband: Boolean get() = this == VDL2 || this == ACARS

    /** Decoded in the app's own process (InProcessDecoder), its records polled */
    val inProcess: Boolean get() = this == ADSB || this == UAT978 || this == FLARM

    companion object {
        fun fromKey(key: String?): RtlMode? = entries.firstOrNull { it.key == key }

        /** A plain frequency's mode: 1090 MHz is ADS-B, as it was before there were modes; the rest rtl_433 */
        fun forFrequency(hz: Long?): RtlMode = if (hz == RtlSource.ADSB_FREQ_HZ) ADSB else RTL433
    }
}

/** A preset of the dongle's card: its label, its mode and the frequency (or windows) it sets. */
data class RtlPreset(val label: String, val mode: RtlMode, val frequency: String)

object RtlPresets {
    const val ADSB_FREQUENCY = "1090M"
    const val UAT_FREQUENCY = "978M"

    /**
     * The HFDL preset's window: 250 kS/s centred on 8901 kHz, which takes the 15 HFDL frequencies
     * of 8825-8977 kHz at once (dumphfdl's system table 52). 8901 kHz is not one: the dongle's DC
     * spike is 7 kHz from the nearest (8894).
     */
    const val HFDL_FREQUENCY = "8901k"

    /**
     * Where an HFDL window's centre may be: HFDL's frequencies, 2.9-22 MHz, and a window's half
     * width either side. A centre further out holds no HFDL channel, and a typo (89010k) is
     * named on the card instead of tuning the dongle somewhere else.
     */
    val HFDL_CENTRES: LongRange = 2_800_000L..22_200_000L

    /**
     * Other HFDL bands, a window each (250 kS/s, the channels within +-115 kHz of the centre): for
     * the card's hint and the docs, each centre at least 3 kHz from every channel's signal (the
     * dongle's DC spike). Which band is best depends on the time of day and the distance.
     */
    val HFDL_BANDS: List<Pair<String, String>> = listOf(
        "3 MHz" to "2980k", "4.7 MHz" to "4670k", "5.6 MHz" to "5610k", "6.6 MHz" to "6610k", "8.9 MHz" to HFDL_FREQUENCY,
        "10 MHz" to "10050k", "11.3 MHz" to "11290k", "13.3 MHz" to "13295k", "17.9 MHz" to "17945k", "21.9 MHz" to "21965k",
    )

    /** An HFDL window's centre, Hz: a frequency parseHz takes within [HFDL_CENTRES]; null when it is not */
    fun hfdlCentre(text: String): Long? = RtlSource.parseHz(text)?.takeIf { it in HFDL_CENTRES }

    /**
     * The Iridium preset's centre: at 2.4 MS/s the dongle hears 1624.3-1626.7 MHz, all of which
     * iridium-sniffer searches. That holds the whole simplex band, 1626.0-1626.5 MHz
     * (the ring alerts on 1626.270833 MHz and the pager channels), with the satellites' Doppler
     * shift (+-36 kHz), and the top 1.5 MHz of the duplex band, 1624.4-1626.0 MHz, where the
     * broadcasts and some of the aircraft's and handsets' bursts are. The dongle's own DC spike is
     * on the centre, 1625.5 MHz, which is a duplex channel's edge, not a simplex frequency.
     */
    const val IRIDIUM_FREQUENCY = "1625.5M"

    /** Where an Iridium centre may be: the band, 1616-1626.5 MHz, and 1 MHz either side */
    val IRIDIUM_CENTRES: LongRange = 1_615_000_000L..1_627_500_000L

    /**
     * The Inmarsat Aero preset's centre: Alphasat's (25E) channels, 1545.005-1546.178 MHz, all
     * within the 1.536 MS/s around it (as SDRReceiver's plan for that satellite tunes), and none
     * on the dongle's DC at the centre. Another satellite takes another centre, and kr-aero's
     * --channels in the extra options.
     */
    const val AERO_FREQUENCY = "1545.6M"

    /**
     * Where the Aero preset's centre may be: Inmarsat's L-band forward links, 1525-1559 MHz. A
     * centre further out hears no Aero channel, and a typo such as 15456M is named on the card.
     */
    val AERO_CENTRES: LongRange = 1_525_000_000L..1_559_000_000L

    /**
     * The radiosonde preset's windows, 2.4 MS/s each, of which +-0.95 MHz is usable: together
     * 401.99-405.80 MHz, the band sondes are heard on locally. The first, 403.90-405.80 MHz, holds
     * Bet Dagan's RS41 on 405.3 and the iMet-4s on 404.0, 405.0 and up to 405.8; the second,
     * 401.99-403.89 MHz, Cyprus's RS41 on 403.0 and the iMet-4s on 401.99 and 402.1, with the RTL's
     * spur at 403.20 MHz inside it, which is never scanned (403.19-403.21). Neither centre is a
     * frequency a sonde was seen on (each centre's +-1.8 kHz is not searched). Not covered: the
     * 10 kHz between the windows, 403.89-403.90 MHz, and the band's ends, 400.15-401.99 and
     * 405.80-406.00 MHz, which would need a third window.
     */
    const val SONDE_WINDOWS = "404.85M,402.94M"

    /**
     * VDL Mode 2 in Europe: the common signalling channel 136.975 MHz and the four others in use,
     * 136.725-136.875 MHz. One dongle at 1.05 MS/s holds all five (a 250 kHz span).
     */
    const val VDL2_EUROPE = "136.725M,136.775M,136.825M,136.875M,136.975M"

    /** VDL Mode 2 in North America: 136.650, 136.700, 136.800 and the common 136.975 MHz */
    const val VDL2_NORTH_AMERICA = "136.65M,136.7M,136.8M,136.975M"

    /**
     * VHF ACARS in Europe: the busy 131.525, 131.725 and 131.825 MHz and the quieter 131.550 and
     * 131.850, on a dongle of their own at 960 kS/s (a 325 kHz span). North America's ACARS
     * channels (129.125-131.550 MHz) span 2.4 MHz: more than one dongle takes.
     */
    const val ACARS_EUROPE = "131.525M,131.55M,131.725M,131.825M,131.85M"

    /**
     * The FLARM-band presets' channels. 916.2 MHz: one channel, a frequency FLARM and OGN use in
     * the 902-928 MHz band. Europe: ADS-L's M-band and FLARM/OGN on 868.2 and 868.4 MHz, and
     * ADS-L's O-band low-rate channel on 869.525 MHz, all three from one dongle at 2 MS/s.
     */
    const val FLARM_916 = "916.2M"
    const val FLARM_EUROPE = "868.2M,868.4M,869.525M"

    val ALL: List<RtlPreset> = listOf(
        RtlPreset("315 MHz", RtlMode.RTL433, "315M"),
        RtlPreset("345 MHz", RtlMode.RTL433, "345M"),
        RtlPreset("433.92 MHz", RtlMode.RTL433, "433.92M"),
        RtlPreset("868.3 MHz", RtlMode.RTL433, "868.3M"),
        RtlPreset("915 MHz", RtlMode.RTL433, "915M"),
        // Not rtl_433: decoders of the app's, each its own kind of Kismet source
        RtlPreset("ADS-B 1090 MHz (aircraft)", RtlMode.ADSB, ADSB_FREQUENCY),
        RtlPreset("UAT 978 MHz (aircraft, US only)", RtlMode.UAT978, UAT_FREQUENCY),
        RtlPreset("Radiosondes 400-406 MHz", RtlMode.RADIOSONDE, SONDE_WINDOWS),
        RtlPreset("VDL2 Europe 136.725-136.975 MHz", RtlMode.VDL2, VDL2_EUROPE),
        RtlPreset("VDL2 North America 136.650-136.975 MHz", RtlMode.VDL2, VDL2_NORTH_AMERICA),
        RtlPreset("VHF ACARS Europe 131.525-131.850 MHz", RtlMode.ACARS, ACARS_EUROPE),
        RtlPreset("FLARM/OGN/ADS-L 916.2 MHz", RtlMode.FLARM, FLARM_916),
        RtlPreset("FLARM/OGN/ADS-L Europe 868 MHz", RtlMode.FLARM, FLARM_EUROPE),
        RtlPreset("HFDL 8.9 MHz (aircraft, HF)", RtlMode.HFDL, HFDL_FREQUENCY),
        RtlPreset("Iridium 1626 MHz (satellites, ACARS)", RtlMode.IRIDIUM, IRIDIUM_FREQUENCY),
        RtlPreset("Inmarsat Aero 1545 MHz (aircraft via satellite)", RtlMode.AERO, AERO_FREQUENCY),
    )

    /**
     * The preset a dongle is on; null for a custom frequency. Decoder presets go by their mode;
     * a datalink mode's and the FLARM band's by their channels too, and HFDL's and Inmarsat
     * Aero's by their centre: null for channels or a centre of the card's own (no preset chip is
     * then selected, or the card's Custom for the FLARM band, and each preset can be tapped to go
     * back to it).
     */
    fun of(cfg: RtlConfig): RtlPreset? {
        val mode = cfg.rtlMode
        if (mode.airband) {
            val mine = channels(mode, cfg.frequency) ?: return null
            return ALL.firstOrNull { it.mode == mode && channels(mode, it.frequency) == mine }
        }
        if (mode == RtlMode.FLARM) {
            val mine = flarmChannels(cfg.frequency) ?: return null
            return ALL.firstOrNull { it.mode == mode && flarmChannels(it.frequency) == mine }
        }
        if (mode == RtlMode.HFDL || mode == RtlMode.AERO) {
            // By its centre: one of the user's own leaves no chip selected, and the preset's chip
            // gives the preset's centre back
            val hz = RtlSource.parseHz(cfg.frequency) ?: return null
            return ALL.firstOrNull { it.mode == mode && RtlSource.parseHz(it.frequency) == hz }
        }
        if (mode != RtlMode.RTL433) return ALL.firstOrNull { it.mode == mode }
        val hz = RtlSource.parseHz(cfg.frequency) ?: return null
        return ALL.firstOrNull { it.mode == RtlMode.RTL433 && RtlSource.parseHz(it.frequency) == hz }
    }

    /**
     * The settings a preset gives a dongle: its mode and frequency, and the extra options that
     * mode had last (RtlConfig.withMode); the rest kept. The radiosonde preset gives back the
     * windows the dongle had when it last left radiosondes (RtlConfig.sondeWindows), else its own.
     */
    fun apply(cfg: RtlConfig, p: RtlPreset): RtlConfig {
        val own = cfg.sondeWindows.takeIf { p.mode == RtlMode.RADIOSONDE && cfg.rtlMode != RtlMode.RADIOSONDE && windows(it) != null }
        return cfg.withMode(p.mode, own ?: p.frequency)
    }

    /**
     * Where a window's centre may be: the radiosonde band, 400.15-406 MHz, and 5 MHz either side.
     * A centre further out searches no sonde's frequency (+-0.95 MHz), and a typo such as
     * 4404.85M for 404.85M is named on the card instead of tuning the dongle somewhere else.
     */
    val SONDE_CENTRES: LongRange = 395_000_000L..411_000_000L

    /**
     * Radiosonde windows, "404.85M,402.94M": their centres in Hz, each a frequency parseHz takes
     * within [SONDE_CENTRES]; null when one is not, or there are none. At most 8, as kr-sonde takes.
     */
    fun windows(text: String): List<Long>? {
        val parts = text.split(',').map { it.trim() }.filter { it.isNotEmpty() }
        if (parts.isEmpty() || parts.size > 8) return null
        return parts.map { part -> RtlSource.parseHz(part)?.takeIf { it in SONDE_CENTRES } ?: return null }
    }

    /** Where a datalink channel may be: the aeronautical VHF band, 118-137 MHz */
    val AIRBAND: LongRange = 118_000_000L..137_000_000L

    /** At most this many channels a dongle: as many as the phone's CPU can be expected to keep up with */
    const val MAX_CHANNELS = 8

    /**
     * How far each channel must be from the dongle's centre, Hz: [dcGuard] at least, clear of the
     * dongle's DC spike and its LO; [reach] at most, inside the decoder's band: dumpvdl2 takes
     * channels within the rate less 4 symbol rates (2 x 10.5 kHz a side), acarsdec within the
     * rate less 4 x 12 kHz.
     */
    const val DC_GUARD = 20_000L

    fun reach(mode: RtlMode): Long = when (mode) {
        RtlMode.VDL2 -> mode.sampleRate / 2L - 2 * 10_500L
        RtlMode.ACARS -> mode.sampleRate / 2L - 2 * 12_000L
        else -> 0L
    }

    /**
     * A datalink mode's channels, "136.725M,136.975M": their frequencies in Hz, sorted, each one
     * parseHz takes within [AIRBAND] on the 5 kHz grid, no two the same, at most [MAX_CHANNELS],
     * and one dongle able to hold them all ([centre]); null when not.
     */
    fun channels(mode: RtlMode, text: String): List<Long>? {
        if (!mode.airband) return null
        val parts = text.split(',').map { it.trim() }.filter { it.isNotEmpty() }
        if (parts.isEmpty() || parts.size > MAX_CHANNELS) return null
        val hz = parts.map { p -> RtlSource.parseHz(p)?.takeIf { it in AIRBAND && it % 5_000L == 0L } ?: return null }.sorted()
        if (hz.toSet().size != hz.size) return null
        return hz.takeIf { centre(mode, it) != null }
    }

    /**
     * The dongle's centre for [channels]: the middle of their span, or the nearest to it, in
     * 2.5 kHz steps up to 200 kHz either way, that keeps every channel at least [DC_GUARD] from
     * it and within [reach]; null when there is none (the span is wider than one dongle holds).
     * The decoder is told the same centre (dumpvdl2 --centerfreq, acarsdec -c).
     */
    fun centre(mode: RtlMode, channels: List<Long>): Long? {
        if (channels.isEmpty()) return null
        val reach = reach(mode)
        val mid = (channels.min() + channels.max()) / 2 / 500 * 500
        for (k in 0..160) {
            val c = mid + (if (k % 2 == 0) 1 else -1) * ((k + 1) / 2) * 2_500L
            if (channels.all { Math.abs(it - c) in DC_GUARD..reach }) return c
        }
        return null
    }

    /** The FLARM bands: SRD-860 (Europe) and 902-928 MHz (the Americas, Australia and elsewhere) */
    val FLARM_BANDS: List<LongRange> = listOf(863_000_000L..870_000_000L, 902_000_000L..928_000_000L)

    /** The most channels the FLARM-band decoder takes, and how far apart they may be (the dongle's 2 MS/s) */
    const val FLARM_MAX_CHANNELS = 4
    const val FLARM_MAX_SPAN = 1_600_000L

    /**
     * How close two FLARM-band channels may be: the decoder takes a packet up to 60 kHz off its
     * channel, so channels nearer than 120 kHz would each decode the same packet and Kismet would
     * get it twice; 200 kHz is the bands' own spacing (868.2/868.4 MHz). native/flarm.c refuses
     * closer ones too.
     */
    const val FLARM_MIN_SPACING = 200_000L

    /**
     * FLARM-band channels, "868.2M,868.4M,869.525M": in Hz, each a frequency parseHz takes, in
     * whole kHz, within one of [FLARM_BANDS], at most [FLARM_MAX_CHANNELS], at least
     * [FLARM_MIN_SPACING] apart, all within [FLARM_MAX_SPAN] of each other; sorted. Null when one
     * is not, or there are none.
     */
    fun flarmChannels(text: String): List<Long>? {
        val parts = text.split(',').map { it.trim() }.filter { it.isNotEmpty() }
        if (parts.isEmpty() || parts.size > FLARM_MAX_CHANNELS) return null
        val hz = parts.map { part ->
            RtlSource.parseHz(part)?.takeIf { f -> f % 1000 == 0L && FLARM_BANDS.any { f in it } } ?: return null
        }.sorted()
        if (hz.zipWithNext().any { (a, b) -> b - a < FLARM_MIN_SPACING } || hz.last() - hz.first() > FLARM_MAX_SPAN) return null
        if (FLARM_BANDS.none { b -> hz.all { it in b } }) return null
        return hz
    }

    /**
     * Where the dongle is tuned for FLARM-band [channels] (flarmChannels): every channel 250-800
     * kHz from it, so that none is on the dongle's DC spike and each is within the 2 MS/s the
     * decoder mixes it down from. One channel: 400 kHz above it. Several: their midpoint, moved
     * in 50 kHz steps (up first) until no channel is within 250 kHz of it. Null when there is no such
     * centre (the channels too far apart, or around one that is too close).
     */
    fun flarmCentre(channels: List<Long>): Long? {
        if (channels.isEmpty()) return null
        fun fits(c: Long) = channels.all { kotlin.math.abs(it - c) in 250_000L..800_000L }
        if (channels.size == 1) return channels[0] + 400_000L
        val mid = (channels.first() + channels.last()) / 2 / 500 * 500
        for (step in 0..16) {
            for (c in listOf(mid + step * 50_000L, mid - step * 50_000L)) if (fits(c)) return c
        }
        return null
    }

    fun mhz(hz: Long): String = String.format(Locale.US, "%.3f", hz / 1e6)
}
