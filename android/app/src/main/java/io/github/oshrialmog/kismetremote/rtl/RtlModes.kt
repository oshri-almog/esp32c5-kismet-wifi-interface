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
 *   records are of the JSON type "uat978", which needs Kismet's ADS-B phy extended (K2).
 * - [RADIOSONDE]: radiosondes on 400-406 MHz: kr-sonde, a program of its own fed the dongle's
 *   samples (the decoder-process framework), runs rs1729's decoders; an rtl433 source whose
 *   records are of the JSON type "RADIOSONDE", which needs Kismet's RADIOSONDE phy (K3).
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
    /** The JSON record type Kismet gets */
    val jsonType: String,
    /** The sample rate the dongle runs at, S/s; 0: the card's (rtl_433's -s) */
    val sampleRate: Int,
) {
    RTL433("rtl433", "rtl_433", "rtl433", "rtl433", "kismet_cap_sdr_rtl433", "RTL433", 0),
    ADSB("adsb", "ADS-B (aircraft)", "rtladsb", "adsb", "kismet_cap_sdr_rtladsb", "adsb", 2_000_000),
    UAT978("uat978", "UAT 978 MHz (aircraft, US only)", "rtladsb", "uat", "kismet_cap_sdr_rtladsb", "uat978", 2_083_334),
    RADIOSONDE("radiosonde", "Radiosondes", "rtl433", "sonde", "kismet_cap_sdr_rtl433", "RADIOSONDE", 2_400_000),
    ;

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
    )

    /** The preset a dongle is on; null for a custom frequency. Decoder presets go by their mode. */
    fun of(cfg: RtlConfig): RtlPreset? {
        val mode = cfg.rtlMode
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

    fun mhz(hz: Long): String = String.format(Locale.US, "%.3f", hz / 1e6)
}
