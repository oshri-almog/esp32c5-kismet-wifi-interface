package io.github.oshrialmog.kismetremote

import android.content.Context
import android.content.SharedPreferences
import android.os.Build
import io.github.oshrialmog.kismetremote.esp.HalowRegion
import io.github.oshrialmog.kismetremote.esp.NgvMode
import io.github.oshrialmog.kismetremote.esp.Radio
import io.github.oshrialmog.kismetremote.kismet.KismetEndpoint
import io.github.oshrialmog.kismetremote.rtl.RtlMode
import io.github.oshrialmog.kismetremote.source.RtlSource
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import org.json.JSONObject

/** Where to send, and as whom. */
data class AppSettings(
    val host: String = "",
    val port: Int = 2501,
    val tls: Boolean = false,
    /** "apikey" or "login" */
    val auth: String = "apikey",
    val apiKey: String = "",
    val user: String = "",
    val password: String = "",
    /** Starts every source's name, so that Kismet tells this phone's sources from others' */
    val nodeName: String = defaultNodeName(),
    val useGps: Boolean = true,
    val debugLog: Boolean = false,
) {
    fun endpoint() = KismetEndpoint(
        host.trim(), port, tls,
        apiKey = if (auth == "apikey") apiKey.trim() else null,
        user = if (auth == "login") user else null,
        password = if (auth == "login") password else null,
    )

    val configured: Boolean get() = host.isNotBlank() && (if (auth == "apikey") apiKey.isNotBlank() else user.isNotBlank())

    companion object {
        fun defaultNodeName(): String =
            (Build.MODEL ?: "phone").lowercase().replace(Regex("[^a-z0-9]+"), "-").trim('-').ifEmpty { "phone" }
    }
}

/**
 * What one ESP32 board does: capture or not ([enabled], the board's switch on the Capture tab),
 * and with which radio, which it keeps while it is off. [ngv] is the 802.11bd (NGV) detector of
 * the V2X radio, kept, and of no effect, while the board is on another one; stored as the
 * helpers' ngv= word.
 */
data class EspConfig(
    val radio: Radio = Radio.WIFI,
    val enabled: Boolean = true,
    val channels: String = "",
    val name: String = "",
    val ngv: NgvMode = NgvMode.OFF,
    /** HaLow only: the regulatory region whose channel plan [channels] refer to (ALL = every
     * region's channels, a cross-region sweep). Of no effect on the other radios. */
    val region: HalowRegion = HalowRegion.US,
) {
    fun toJson(): JSONObject =
        JSONObject().put("radio", radio.kismetMode).put("enabled", enabled).put("channels", channels).put("name", name)
            .put("ngv", ngv.key).put("region", region.code)

    companion object {
        /**
         * The stored form. Before the switch, a board that did not capture was stored as radio
         * "off": it reads as off, on Wi-Fi.
         */
        fun fromJson(o: JSONObject): EspConfig {
            val word = o.optString("radio", "wifi")
            return EspConfig(
                radio = Radio.fromKismetMode(word) ?: Radio.WIFI,
                enabled = o.optBoolean("enabled", word != "off"),
                channels = o.optString("channels", ""),
                name = o.optString("name", ""),
                ngv = NgvMode.fromKey(o.optString("ngv", "off")) ?: NgvMode.OFF,
                region = HalowRegion.fromCode(o.optString("region", "US")) ?: HalowRegion.US,
            )
        }
    }
}

/** What one RTL-SDR dongle does. */
data class RtlConfig(
    val enabled: Boolean = true,
    val frequency: String = "433.92M",
    val sampleRate: String = "1024k",
    /**
     * The tuner gain in dB, or "auto". Not rtl_433's default, the tuner's own automatic gain,
     * which on an R820T next to a phone and a hub ran the ADC into clipping on a tenth of the
     * samples, and decoded nothing; 40 dB, which left it clean, is what Mayhem uses too.
     */
    val gain: String = DEFAULT_GAIN,
    /** The extra options of the mode the dongle is on: rtl_433's, or kr-sonde's, or -p for ADS-B and UAT */
    val extraArgs: String = "",
    val name: String = "",
    /**
     * The decoder (RtlMode.key); empty, as stored before there were decoder presets: by the
     * frequency, 1090 MHz ADS-B and anything else rtl_433. For radiosondes, [frequency] holds the
     * windows' centres, "404.85M,402.94M".
     */
    val mode: String = "",
    /**
     * Debug builds only: a recording of 8-bit I/Q, at the mode's sample rate, played to the
     * decoder in place of the dongle's samples (a path, or a name in the app's external files
     * directory, where adb push can put it). Empty: the dongle.
     */
    val playback: String = "",
    /**
     * Radiosondes: also send each sonde as an rtl_433 record (RFSENSOR in Kismet), for a Kismet
     * without the RADIOSONDE phy: its name, temperature and humidity, at the phone's position.
     */
    val rfsensor: Boolean = false,
    /**
     * The extra options of the modes the dongle is not on, by RtlMode.key, kept for when it
     * comes back to one: they mean something else to each program ([withMode]).
     */
    val modeArgs: Map<String, String> = emptyMap(),
    /**
     * Radiosondes: the windows the dongle had when it left the radiosonde mode, which it gets
     * back when it returns (RtlPresets.apply), as its options; empty while it is on radiosondes
     * (they are [frequency] then) or never was.
     */
    val sondeWindows: String = "",
) {
    /** The gain in dB, or null for the tuner's automatic gain. */
    val gainDb: Double? get() = if (gain.trim().equals("auto", ignoreCase = true)) null else gain.trim().toDoubleOrNull()

    /** What the dongle does: its stored mode, or the one its frequency means (settings from before modes). */
    val rtlMode: RtlMode get() = RtlMode.fromKey(mode) ?: RtlMode.forFrequency(RtlSource.parseHz(frequency))

    /**
     * This dongle on [next] (a preset, or a custom frequency) at [frequency]: the extra options
     * become the ones [next] had when the dongle was last on it, and this mode's are kept for when
     * it comes back. The options never go from one program to another, as each takes its own
     * (rtl_433's -R or -Y make kr-sonde exit, kr-sonde's --snr rtl_433); only the dongle's
     * frequency correction, -p <ppm>, goes over to a mode that has no options of its own yet.
     */
    fun withMode(next: RtlMode, frequency: String): RtlConfig {
        val from = rtlMode
        if (next == from) return copy(mode = next.key, frequency = frequency)
        val kept = modeArgs.toMutableMap()
        if (extraArgs.isNotBlank()) kept[from.key] = extraArgs else kept.remove(from.key)
        val args = kept.remove(next.key) ?: ppmOption(extraArgs) ?: ""
        // A radiosonde dongle's windows are its frequency field: kept like its options for the
        // way back (two dongles split between the windows keep their split)
        val windows = when {
            from == RtlMode.RADIOSONDE -> this.frequency
            next == RtlMode.RADIOSONDE -> ""
            else -> sondeWindows
        }
        return copy(mode = next.key, frequency = frequency, extraArgs = args, modeArgs = kept, sondeWindows = windows)
    }

    fun toJson(): JSONObject = JSONObject().put("enabled", enabled).put("frequency", frequency)
        .put("sampleRate", sampleRate).put("gain", gain).put("extraArgs", extraArgs).put("name", name)
        .put("mode", mode).put("playback", playback).put("rfsensor", rfsensor)
        .put("modeArgs", JSONObject(modeArgs)).put("sondeWindows", sondeWindows)

    companion object {
        const val DEFAULT_GAIN = "40"

        fun fromJson(o: JSONObject) = RtlConfig(
            enabled = o.optBoolean("enabled", true),
            frequency = o.optString("frequency", "433.92M"),
            sampleRate = o.optString("sampleRate", "1024k"),
            gain = o.optString("gain", DEFAULT_GAIN),
            extraArgs = o.optString("extraArgs", ""),
            name = o.optString("name", ""),
            mode = o.optString("mode", ""),
            playback = o.optString("playback", ""),
            rfsensor = o.optBoolean("rfsensor", false),
            modeArgs = o.optJSONObject("modeArgs")?.let { m -> m.keys().asSequence().associateWith { m.optString(it) } } ?: emptyMap(),
            sondeWindows = o.optString("sondeWindows", ""),
        )

        /** "-p <ppm>" of extra options (the last, as the programs read them), or null */
        fun ppmOption(extraArgs: String): String? {
            val args = RtlSource.splitArgs(extraArgs)
            val i = args.lastIndexOf("-p")
            return if (i >= 0 && i + 1 < args.size) "-p ${args[i + 1]}" else null
        }
    }
}

object Settings {
    private lateinit var prefs: SharedPreferences
    private val _app = MutableStateFlow(AppSettings())
    val app: StateFlow<AppSettings> = _app
    private val _esp = MutableStateFlow<Map<String, EspConfig>>(emptyMap())
    val esp: StateFlow<Map<String, EspConfig>> = _esp
    private val _rtl = MutableStateFlow<Map<String, RtlConfig>>(emptyMap())
    val rtl: StateFlow<Map<String, RtlConfig>> = _rtl

    fun init(context: Context) {
        prefs = context.getSharedPreferences("settings", Context.MODE_PRIVATE)
        _app.value = AppSettings(
            host = prefs.getString("host", "") ?: "",
            port = prefs.getInt("port", 2501),
            tls = prefs.getBoolean("tls", false),
            auth = prefs.getString("auth", "apikey") ?: "apikey",
            apiKey = prefs.getString("apiKey", "") ?: "",
            user = prefs.getString("user", "") ?: "",
            password = prefs.getString("password", "") ?: "",
            nodeName = prefs.getString("nodeName", null) ?: AppSettings.defaultNodeName(),
            useGps = prefs.getBoolean("useGps", true),
            debugLog = prefs.getBoolean("debugLog", false),
        )
        AppLog.debug = _app.value.debugLog
        _esp.value = readMap("esp") { o -> EspConfig.fromJson(o) }
        _rtl.value = readMap("rtl") { o -> RtlConfig.fromJson(o) }
    }

    private fun <T> readMap(key: String, parse: (JSONObject) -> T): Map<String, T> {
        val text = prefs.getString(key, null) ?: return emptyMap()
        return try {
            val o = JSONObject(text)
            o.keys().asSequence().associateWith { parse(o.getJSONObject(it)) }
        } catch (e: Exception) {
            AppLog.e("settings: cannot read $key", e)
            emptyMap()
        }
    }

    fun update(s: AppSettings) {
        _app.value = s
        AppLog.debug = s.debugLog
        prefs.edit()
            .putString("host", s.host).putInt("port", s.port).putBoolean("tls", s.tls)
            .putString("auth", s.auth).putString("apiKey", s.apiKey).putString("user", s.user)
            .putString("password", s.password).putString("nodeName", s.nodeName)
            .putBoolean("useGps", s.useGps).putBoolean("debugLog", s.debugLog)
            .apply()
    }

    fun espConfig(mac: String): EspConfig = _esp.value[mac] ?: EspConfig()
    fun rtlConfig(serial: String): RtlConfig = _rtl.value[serial] ?: RtlConfig()

    fun setEsp(mac: String, c: EspConfig) {
        _esp.value = _esp.value + (mac to c)
        val o = JSONObject()
        _esp.value.forEach { (k, v) -> o.put(k, v.toJson()) }
        prefs.edit().putString("esp", o.toString()).apply()
    }

    fun setRtl(serial: String, c: RtlConfig) {
        _rtl.value = _rtl.value + (serial to c)
        val o = JSONObject()
        _rtl.value.forEach { (k, v) -> o.put(k, v.toJson()) }
        prefs.edit().putString("rtl", o.toString()).apply()
    }
}
